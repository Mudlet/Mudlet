/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/

/*
 * Playing from a phone through this Mudlet (TRemoteAccess): the engine protocol a phone app speaks, run against a real
 * profile fed by a telnet stub, and the whole path a phone takes - an introducing server, a WebRTC offer the PC checks
 * the phone's pairing on, the answer the phone checks the PC's certificate on, and the data channel between them.
 *
 * Run with: ctest -R RemoteAccessTest -V
 */

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMutex>
#include <QPushButton>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTimer>
#include <QUdpSocket>
#include <QtTest/QtTest>

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TRemoteAccess.h"
#include "TRemoteEngine.h"
#include "TRemoteIdentity.h"
#include "TRemotePeer.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "dlgRemoteAccess.h"
#include "mudlet.h"

#include <rtc/rtc.hpp>

#include "GroupedTest.h"

using namespace std::chrono_literals;

namespace {

// Stands in for a phone's data channel: keeps every frame the engine writes
class FakeChannel : public TRemoteChannel
{
public:
    void sendFrame(const QByteArray& json) override
    {
        frames.append(QJsonDocument::fromJson(json).object());
        buffered += mHolds ? json.size() : 0;
    }
    qint64 bufferedBytes() const override { return buffered; }
    qsizetype maxFrameBytes() const override { return frameLimit; }
    void close() override { closed = true; }

    QList<QJsonObject> ofType(const QString& type) const
    {
        QList<QJsonObject> result;
        for (const QJsonObject& frame : frames) {
            if (frame.value(qsl("t")).toString() == type) {
                result.append(frame);
            }
        }
        return result;
    }
    QStringList types() const
    {
        QStringList result;
        for (const QJsonObject& frame : frames) {
            result.append(frame.value(qsl("t")).toString());
        }
        return result;
    }
    QStringList lineTexts() const
    {
        QStringList result;
        for (const QJsonObject& frame : ofType(qsl("line"))) {
            result.append(frame.value(qsl("text")).toString());
        }
        return result;
    }
    QStringList statuses(const QString& key) const
    {
        QStringList result;
        for (const QJsonObject& frame : ofType(qsl("status"))) {
            if (frame.value(qsl("key")).toString() == key) {
                result.append(frame.value(qsl("value")).toString());
            }
        }
        return result;
    }
    // A phone whose network is slow: nothing written is sent on until drain()
    void holdWrites(const bool holds) { mHolds = holds; }
    void drain() { buffered = 0; }

    QList<QJsonObject> frames;
    qint64 buffered = 0;
    qsizetype frameLimit = csmDefaultFrameBytes;
    bool closed = false;

private:
    bool mHolds = false;
};

QByteArray json(const QJsonObject& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

// A phone's hello, as the Android app sends it on its first attach
QJsonObject helloFrame(const QJsonObject& extra = {})
{
    QJsonObject message{{qsl("t"), qsl("hello")}, {qsl("v"), TRemoteEngine::csmProtocolVersion}, {qsl("client"), qsl("test")}};
    for (auto it = extra.begin(); it != extra.end(); ++it) {
        message.insert(it.key(), it.value());
    }
    return message;
}

TRemoteAccess::Settings enabledSettings(const QString& server, const quint16 udpPort = 0)
{
    TRemoteAccess::Settings settings;
    settings.enabled = true;
    settings.server = server;
    settings.udpPort = udpPort;
    return settings;
}

QString fingerprintOf(const QString& sdp)
{
    static const QRegularExpression line(qsl("a=fingerprint:sha-256 ([0-9A-Fa-f:]+)"));
    return line.match(sdp).captured(1).toUpper();
}

quint16 freeTcpPort()
{
    QTcpServer server;
    server.listen(QHostAddress::LocalHost, 0);
    return server.serverPort();
}

quint16 freeUdpPort()
{
    QUdpSocket socket;
    socket.bind(QHostAddress::Any, 0);
    return socket.localPort();
}

bool waitForState(const TRemoteAccess& access, const TRemoteAccess::State state, const std::chrono::milliseconds timeout = 10s)
{
    return QTest::qWaitFor(
            [&access, state]() {
                return access.state() == state;
            },
            timeout);
}

// The introducing server, as Mudlet/android's remote-poc/signal/server.mjs is: it keeps each PC's socket by its id,
// passes a phone's offer to it, and the PC's answer or refusal back
class Introducer
{
public:
    explicit Introducer(const quint16 port = 0)
    {
        rtc::WebSocketServer::Configuration config;
        config.port = port;
        config.bindAddress = "127.0.0.1";
        mServer = std::make_unique<rtc::WebSocketServer>(config);
        mServer->onClient([this](std::shared_ptr<rtc::WebSocket> client) {
            client->onMessage([this, weak = std::weak_ptr<rtc::WebSocket>(client)](rtc::message_variant message) {
                const auto socket = weak.lock();
                if (!socket || !std::holds_alternative<std::string>(message)) {
                    return;
                }
                const QByteArray raw = QByteArray::fromStdString(std::get<std::string>(message));
                handle(socket, raw, QJsonDocument::fromJson(raw).object());
            });
            const QMutexLocker lock(&mMutex);
            mClients.push_back(client);
        });
    }
    ~Introducer() { mServer->stop(); }

    quint16 port() const { return mServer->port(); }
    QString url() const { return qsl("http://127.0.0.1:%1").arg(port()); }
    bool pcRegistered(const QString& id)
    {
        const QMutexLocker lock(&mMutex);
        return mPcs.contains(id) && !mPcs.value(id).expired();
    }
    // The exact text, as a server matches it to answer without waking
    int pings()
    {
        const QMutexLocker lock(&mMutex);
        return mPings;
    }
    // Sends a phone's last offer to its PC again, as anyone who saw it pass could
    void replayLastOffer()
    {
        const QMutexLocker lock(&mMutex);
        for (const auto& pc : std::as_const(mPcs)) {
            if (const auto socket = pc.lock()) {
                socket->send(mLastOffer.toStdString());
            }
        }
    }

private:
    void handle(const std::shared_ptr<rtc::WebSocket>& socket, const QByteArray& raw, const QJsonObject& message)
    {
        const QString type = message.value(qsl("t")).toString();
        const QMutexLocker lock(&mMutex);
        if (type == qsl("ping")) {
            mPings += raw == "{\"t\":\"ping\"}" ? 1 : 0;
            socket->send(json({{qsl("t"), qsl("pong")}}).toStdString());
        } else if (type == qsl("register")) {
            mPcs.insert(message.value(qsl("id")).toString(), socket);
            socket->send(json({{qsl("t"), qsl("registered")}}).toStdString());
        } else if (type == qsl("offer")) {
            const auto pc = mPcs.value(message.value(qsl("id")).toString()).lock();
            if (!pc) {
                socket->send(json({{qsl("t"), qsl("error")}, {qsl("reason"), qsl("pc-offline")}}).toStdString());
                return;
            }
            const QString sid = qsl("sid%1").arg(++mLastSid);
            mPhones.insert(sid, socket);
            mLastOffer = json({{qsl("t"), qsl("offer")}, {qsl("sid"), sid}, {qsl("sdp"), message.value(qsl("sdp"))}, {qsl("mac"), message.value(qsl("mac"))}});
            pc->send(mLastOffer.toStdString());
        } else if (type == qsl("answer") || type == qsl("reject")) {
            const auto phone = mPhones.value(message.value(qsl("sid")).toString()).lock();
            if (!phone) {
                return;
            }
            phone->send(type == qsl("answer") ? json({{qsl("t"), qsl("answer")}, {qsl("sdp"), message.value(qsl("sdp"))}}).toStdString()
                                              : json({{qsl("t"), qsl("error")}, {qsl("reason"), message.value(qsl("reason"))}}).toStdString());
        }
    }

    std::unique_ptr<rtc::WebSocketServer> mServer;
    QMutex mMutex;
    std::vector<std::shared_ptr<rtc::WebSocket>> mClients;
    QHash<QString, std::weak_ptr<rtc::WebSocket>> mPcs;
    QHash<QString, std::weak_ptr<rtc::WebSocket>> mPhones;
    int mLastSid = 0;
    int mPings = 0;
    QByteArray mLastOffer;
};

// A phone, as the Android app and the proof of concept's page are: it offers a data channel, signs its fingerprint
// with the pairing secret, and takes only an answer carrying the fingerprint the pairing code gave it
class Phone
{
public:
    Phone(const QString& introducerUrl, const QString& pcId, const QString& pcFingerprint, const QByteArray& secret)
    : mIntroducerUrl(introducerUrl)
    , mPcId(pcId)
    , mPcFingerprint(pcFingerprint)
    , mSecret(secret)
    {
    }
    ~Phone()
    {
        if (mChannel) {
            mChannel->resetCallbacks();
            mChannel->close();
        }
        if (mPeer) {
            mPeer->resetCallbacks();
            mPeer->close();
        }
        if (mSignal) {
            mSignal->resetCallbacks();
            mSignal->close();
        }
    }

    // As an introducer would forge it: an offer whose first fingerprint line is a paired phone's, with that phone's
    // mac, while this phone's own certificate sits in its media section
    void pretendToBe(const QString& pairedFingerprint) { mPretendFingerprint = pairedFingerprint; }

    void connect()
    {
        rtc::Configuration config;
        // Else making the channel starts gathering, which can finish before the callback below is set
        config.disableAutoNegotiation = true;
        mPeer = std::make_shared<rtc::PeerConnection>(config);
        mChannel = mPeer->createDataChannel("mudlet");
        mChannel->onOpen([this]() {
            const QMutexLocker lock(&mMutex);
            mOpen = true;
        });
        mChannel->onMessage([this](rtc::message_variant message) {
            if (std::holds_alternative<std::string>(message)) {
                const QMutexLocker lock(&mMutex);
                mFrames.append(QJsonDocument::fromJson(QByteArray::fromStdString(std::get<std::string>(message))).object());
            }
        });
        mPeer->onGatheringStateChange([this](const rtc::PeerConnection::GatheringState state) {
            if (state != rtc::PeerConnection::GatheringState::Complete) {
                return;
            }
            QString sdp = QString::fromStdString(std::string(*mPeer->localDescription()));
            QString mac = QString::fromLatin1(TRemoteIdentity::macFor(mSecret, fingerprintOf(sdp)));
            if (!mPretendFingerprint.isEmpty()) {
                const QString own = qsl("a=fingerprint:sha-256 %1").arg(fingerprintOf(sdp));
                sdp.remove(own + qsl("\r\n"));
                sdp.replace(qsl("m=application"), qsl("a=fingerprint:sha-256 %1\r\nm=application").arg(mPretendFingerprint));
                sdp.append(own + qsl("\r\n"));
                mac = QString::fromLatin1(TRemoteIdentity::macFor(mSecret, mPretendFingerprint));
            }
            sendOffer(sdp, mac);
        });
        mPeer->setLocalDescription();
    }

    void send(const QJsonObject& frame) { mChannel->send(json(frame).toStdString()); }
    bool open()
    {
        const QMutexLocker lock(&mMutex);
        return mOpen;
    }
    QString refusal()
    {
        const QMutexLocker lock(&mMutex);
        return mRefusal;
    }
    QList<QJsonObject> frames()
    {
        const QMutexLocker lock(&mMutex);
        return mFrames;
    }
    bool hasFrame(const QString& type)
    {
        const QList<QJsonObject> all = frames();
        return std::any_of(all.cbegin(), all.cend(), [&type](const QJsonObject& frame) {
            return frame.value(qsl("t")).toString() == type;
        });
    }
    bool hasLine(const QString& text)
    {
        const QList<QJsonObject> all = frames();
        return std::any_of(all.cbegin(), all.cend(), [&text](const QJsonObject& frame) {
            return frame.value(qsl("t")).toString() == qsl("line") && frame.value(qsl("text")).toString() == text;
        });
    }

private:
    void sendOffer(const QString& sdp, const QString& mac)
    {
        mSignal = std::make_shared<rtc::WebSocket>();
        mSignal->onOpen([this, sdp, mac]() {
            mSignal->send(json({{qsl("t"), qsl("offer")}, {qsl("id"), mPcId}, {qsl("sdp"), sdp}, {qsl("mac"), mac}}).toStdString());
        });
        mSignal->onMessage([this](rtc::message_variant message) {
            if (!std::holds_alternative<std::string>(message)) {
                return;
            }
            const QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromStdString(std::get<std::string>(message))).object();
            if (reply.value(qsl("t")).toString() == qsl("error")) {
                const QMutexLocker lock(&mMutex);
                mRefusal = reply.value(qsl("reason")).toString();
                return;
            }
            const QString answer = reply.value(qsl("sdp")).toString();
            if (fingerprintOf(answer) != mPcFingerprint.toUpper()) {
                const QMutexLocker lock(&mMutex);
                mRefusal = qsl("wrong fingerprint");
                return;
            }
            mPeer->setRemoteDescription(rtc::Description(answer.toStdString(), rtc::Description::Type::Answer));
        });
        mSignal->open(TRemoteAccess::webSocketUrl(mIntroducerUrl).toStdString());
    }

    QString mIntroducerUrl;
    QString mPcId;
    QString mPcFingerprint;
    QByteArray mSecret;
    QString mPretendFingerprint;
    std::shared_ptr<rtc::PeerConnection> mPeer;
    std::shared_ptr<rtc::DataChannel> mChannel;
    std::shared_ptr<rtc::WebSocket> mSignal;
    QMutex mMutex;
    bool mOpen = false;
    QString mRefusal;
    QList<QJsonObject> mFrames;
};

} // namespace

class RemoteAccessTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("Remote-Access-Test-Host");
    const QString mWelcomeMessage = qsl("the server stub says hello");

    TRemoteEngine* mpEngine = nullptr;
    FakeChannel* mpChannel = nullptr;

    void feedLine(const QByteArray& payload)
    {
        QByteArray data = payload + "\r\n";
        mpHost->mTelnet.loopbackTest(data);
        QTest::qWait(50);
        mpEngine->flushNow();
    }

    bool runLua(const QString& script)
    {
        const bool ran = mpHost->getLuaInterpreter()->compileAndExecuteScript(script);
        QTest::qWait(50);
        mpEngine->flushNow();
        return ran;
    }

    void hello(const QJsonObject& extra = {}) { mpEngine->receive(json(helloFrame(extra))); }

    void serverSaysEcho(const char command)
    {
        QByteArray data;
        data.append(TN_IAC).append(command).append(OPT_ECHO);
        mpHost->mTelnet.loopbackTest(data);
        QTest::qWait(50);
        mpEngine->flushNow();
    }

    QList<bool> hiddenInputs() const
    {
        QList<bool> result;
        for (const QJsonObject& frame : mpChannel->ofType(qsl("hiddenInput"))) {
            result.append(frame.value(qsl("wanted")).toBool());
        }
        return result;
    }

    int rowOf(const QString& text) const { return static_cast<int>(mpHost->mainConsoleView()->buffer.lineBuffer.lastIndexOf(text)); }

    qint64 lastLineSeq() const
    {
        const QList<QJsonObject> lines = mpChannel->ofType(qsl("line"));
        return lines.isEmpty() ? 0 : static_cast<qint64>(lines.constLast().value(qsl("seq")).toDouble());
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->setWelcomeMessage(mWelcomeMessage);
        mpServer->start(qsl("localhost"), 0);
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        mpHost = TestProfile::create(mHostname, qsl("localhost"), QString::number(mpServer->serverPort()));
        QVERIFY(mpHost);
        QVERIFY(TestProfile::waitForConnection(mpHost));
        QVERIFY(QTest::qWaitFor(
                [this]() {
                    return mpHost->mainConsoleView()->buffer.lineBuffer.contains(mWelcomeMessage);
                },
                5s));
    }

    void cleanupTestCase()
    {
        delete mpServer;
        mpServer = nullptr;
        mpHost = nullptr;
        if (mudlet::self()) {
            QDir(MudletApp::getMudletPath(enums::profileHomePath, mHostname)).removeRecursively();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        mpEngine = new TRemoteEngine();
        mpChannel = new FakeChannel();
        mpEngine->setFront(mpHost);
        mpEngine->attach(mpChannel);
    }

    void cleanup()
    {
        mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 100)"));
        delete mpEngine;
        mpEngine = nullptr;
        delete mpChannel;
        mpChannel = nullptr;
    }

    void test_identityIsKeptAndProvesPairing()
    {
        QTemporaryDir dir;
        TRemoteIdentity identity;
        QCOMPARE(identity.load(dir.path()), QString());
        QVERIFY(!identity.id().isEmpty());
        QCOMPARE(identity.secret().size(), 32);
        QVERIFY(QRegularExpression(qsl("^([0-9A-F]{2}:){31}[0-9A-F]{2}$")).match(identity.fingerprint()).hasMatch());
#if defined(Q_OS_UNIX)
        QCOMPARE(QFile::permissions(qsl("%1/identity.json").arg(dir.path())) & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
#endif

        TRemoteIdentity again;
        QCOMPARE(again.load(dir.path()), QString());
        QCOMPARE(again.id(), identity.id());
        QCOMPARE(again.fingerprint(), identity.fingerprint());
        QCOMPARE(again.secret(), identity.secret());

        const QString phone = qsl("AA:BB:CC");
        const QByteArray mac = TRemoteIdentity::macFor(identity.secret(), phone);
        QVERIFY(identity.verify(phone, QString::fromLatin1(mac)));
        QVERIFY(identity.verify(phone.toLower(), QString::fromLatin1(mac).toUpper()));
        QVERIFY(!identity.verify(qsl("AA:BB:CD"), QString::fromLatin1(mac)));
        QVERIFY(!identity.verify(phone, QString::fromLatin1(TRemoteIdentity::macFor(QByteArray(32, 'x'), phone))));
        QVERIFY(!identity.verify(phone, QString()));

        QCOMPARE(again.renew(dir.path()), QString());
        QVERIFY(again.id() != identity.id());
        QVERIFY(again.fingerprint() != identity.fingerprint());
        QVERIFY(!again.verify(phone, QString::fromLatin1(mac)));
    }

    void test_theMacIsTheOneThePhonePageMakes()
    {
        QByteArray secret;
        for (char byte = 0; byte < 32; ++byte) {
            secret.append(byte);
        }
        // hex(HMAC-SHA256(secret, "AA:BB:CC:DD")), as phone/index.html computes it for that fingerprint
        QCOMPARE(TRemoteIdentity::macFor(secret, qsl("aa:bb:cc:dd")), QByteArray("15809503df973cb5191a31b0e23d88e8a7863e46bfee6a246d73c342f0d45f2d"));
    }

    void test_aHelloOfAnotherVersionIsRefused()
    {
        hello({{qsl("v"), 1}});
        QCOMPARE(mpChannel->types(), QStringList{qsl("error")});
        QVERIFY(mpChannel->closed);
    }

    void test_aFrameThatIsNotJsonIsAnErrorThenTheEnd()
    {
        hello();
        mpChannel->frames.clear();
        mpEngine->receive("{\"t\": \"send\"");
        QCOMPARE(mpChannel->types(), QStringList{qsl("error")});
        QVERIFY(mpChannel->closed);
    }

    void test_aFrameBeforeHelloIsRefused()
    {
        mpEngine->receive(json({{qsl("t"), qsl("send")}, {qsl("text"), qsl("look")}}));
        QCOMPARE(mpChannel->types(), QStringList{qsl("error")});
        QVERIFY(mpChannel->closed);
    }

    void test_helloReplaysTheConsoleThenTheStateThenSynced()
    {
        hello();
        const QStringList types = mpChannel->types();
        QCOMPARE(types.constFirst(), qsl("hello"));
        QCOMPARE(types.constLast(), qsl("synced"));
        QCOMPARE(mpChannel->frames.constFirst().value(qsl("instance")).toString(), mpEngine->instance());
        QCOMPARE(mpChannel->frames.constFirst().value(qsl("v")).toInt(), TRemoteEngine::csmProtocolVersion);
        QVERIFY(types.indexOf(qsl("line")) < types.indexOf(qsl("tail")));
        QVERIFY(types.indexOf(qsl("tail")) < types.indexOf(qsl("status")));
        QVERIFY(mpChannel->lineTexts().contains(mWelcomeMessage));
        for (const QJsonObject& line : mpChannel->ofType(qsl("line"))) {
            QVERIFY(line.value(qsl("replay")).toBool());
        }
        QCOMPARE(mpChannel->statuses(qsl("connection")), QStringList{qsl("connected")});
        QCOMPARE(mpChannel->statuses(qsl("profile")), QStringList{qsl("%1 loaded").arg(mHostname)});
        QVERIFY(mpChannel->statuses(qsl("consoleColors")).join(QString()).contains(QLatin1Char('#')));
        QCOMPARE(mpChannel->ofType(qsl("synced")).constFirst().value(qsl("seq")).toInteger(), mpEngine->lastSeq());
    }

    void test_gameTextArrivesAsALineWithItsColours()
    {
        hello();
        mpChannel->frames.clear();
        feedLine("\x1b[31mred\x1b[0m and plain");
        const QList<QJsonObject> lines = mpChannel->ofType(qsl("line"));
        QCOMPARE(lines.size(), 1);
        const QJsonObject line = lines.constFirst();
        QCOMPARE(line.value(qsl("text")).toString(), qsl("red and plain"));
        QVERIFY(!line.value(qsl("replay")).toBool());
        const QJsonArray runs = line.value(qsl("runs")).toArray();
        QCOMPARE(runs.size(), 1);
        const QJsonArray red = runs.at(0).toArray();
        QCOMPARE(red.at(0).toInt(), 0);
        QCOMPARE(red.at(1).toInt(), 3);
        const qint64 colour = red.at(2).toInteger();
        QVERIFY(colour & 0x1000000);
        QCOMPARE(QColor::fromRgb(static_cast<QRgb>(colour & 0xFFFFFF)), mpHost->mRed);
    }

    void test_unfinishedTextIsTheTailUntilItsLineEnds()
    {
        hello();
        mpChannel->frames.clear();
        // Text from the game without a newline is ended as a line once telnet stops waiting for the rest, so the
        // open row is a script's
        QVERIFY(runLua(qsl("echo('Name: ')")));
        const QList<QJsonObject> tails = mpChannel->ofType(qsl("tail"));
        QVERIFY(!tails.isEmpty());
        QCOMPARE(tails.constLast().value(qsl("text")).toString(), qsl("Name: "));
        QVERIFY(mpChannel->lineTexts().isEmpty());

        mpChannel->frames.clear();
        QVERIFY(runLua(qsl("echo('Ann\\n')")));
        QCOMPARE(mpChannel->lineTexts(), QStringList{qsl("Name: Ann")});
        QVERIFY(!mpChannel->ofType(qsl("tail")).isEmpty());
        QCOMPARE(mpChannel->ofType(qsl("tail")).constLast().value(qsl("text")).toString(), QString());
    }

    void test_aParagraphMudletWrappedIsOneLine()
    {
        QVERIFY(runLua(qsl("setWindowWrap('main', 20)")));
        hello();
        mpChannel->frames.clear();
        const QString text = qsl("a long line of words that Mudlet wraps into several rows of its console");
        feedLine(text.toUtf8());
        QVERIFY(runLua(qsl("setWindowWrap('main', 100)")));
        QCOMPARE(mpChannel->lineTexts(), QStringList{text});
    }

    void test_aGaggedLineIsNeverSent()
    {
        hello();
        mpChannel->frames.clear();
        QVERIFY(runLua(qsl("remoteGagId = tempTrigger('the secret', [[deleteLine()]])")));
        feedLine("before");
        feedLine("the secret line");
        feedLine("after");
        QVERIFY(runLua(qsl("killTrigger(remoteGagId)")));
        QCOMPARE(mpChannel->lineTexts(), (QStringList{qsl("before"), qsl("after")}));
    }

    void test_aLineAScriptChangesIsUpdated()
    {
        hello();
        mpChannel->frames.clear();
        feedLine("first version");
        feedLine("a line after it");
        const qint64 seq = static_cast<qint64>(mpChannel->ofType(qsl("line")).constFirst().value(qsl("seq")).toDouble());
        const QStringList rows = mpHost->mainConsoleView()->buffer.lineBuffer;
        const int row = static_cast<int>(rows.lastIndexOf(qsl("first version")));
        QVERIFY(row >= 0);
        QVERIFY(runLua(qsl("moveCursor('main', 0, %1); selectCurrentLine('main'); replace('main', 'second version'); moveCursorEnd('main')").arg(row)));
        const QList<QJsonObject> updates = mpChannel->ofType(qsl("lineUpdated"));
        QCOMPARE(updates.size(), 1);
        QCOMPARE(updates.constFirst().value(qsl("seq")).toInteger(), seq);
        QCOMPARE(updates.constFirst().value(qsl("text")).toString(), qsl("second version"));
    }

    void test_sendGoesToTheGameAsTypedInput()
    {
        hello();
        const qsizetype before = mpServer->receivedSoFar().size();
        mpEngine->receive(json({{qsl("t"), qsl("send")}, {qsl("text"), qsl("look at phone")}}));
        QVERIFY(QTest::qWaitFor(
                [this, before]() {
                    return mpServer->receivedSoFar().mid(before).contains("look at phone");
                },
                5s));
    }

    void test_aPasteStaysWithTheProfileItWasTypedFor()
    {
        TelnetServerStub otherServer;
        otherServer.start(qsl("localhost"), 0);
        const QString second = qsl("Remote-Access-Paste-Host");
        Host* pSecond = TestProfile::create(second, qsl("localhost"), QString::number(otherServer.serverPort()));
        QVERIFY(pSecond);
        const auto closeSecond = qScopeGuard([pSecond, second]() {
            pSecond->forceClose();
            mudlet::self()->slot_closeProfileByName(second);
            QTRY_VERIFY(!HostManager::self()->getHost(second));
            QDir(MudletApp::getMudletPath(enums::profileHomePath, second)).removeRecursively();
        });
        QVERIFY(runLua(qsl("setActiveProfile('%1')").arg(mHostname)));
        // As TRemoteAccess has the engine follow the profile in front
        const QMetaObject::Connection following = connect(mudlet::self(), &mudlet::signal_profileActivated, mpEngine, [this](Host* pHost) {
            mpEngine->setFront(pHost);
        });
        const auto stopFollowing = qScopeGuard([following]() {
            disconnect(following);
        });
        QVERIFY(runLua(qsl("tempAlias('^switch games$', [[setActiveProfile('%1')]])").arg(second)));
        hello();
        const qsizetype before = mpServer->receivedSoFar().size();

        mpEngine->receive(json({{qsl("t"), qsl("send")}, {qsl("text"), qsl("switch games\nstill this game")}}));
        QCOMPARE(mpEngine->front(), pSecond);
        QVERIFY(QTest::qWaitFor(
                [this, before]() {
                    return mpServer->receivedSoFar().mid(before).contains("still this game");
                },
                5s));
        QVERIFY(!otherServer.receivedSoFar().contains("still this game"));
    }

    void test_pingIsAnsweredAndAnUnknownRequestIsAnError()
    {
        hello();
        mpChannel->frames.clear();
        mpEngine->receive(json({{qsl("t"), qsl("ping")}, {qsl("id"), 7}}));
        mpEngine->receive(json({{qsl("t"), qsl("findRooms")}, {qsl("text"), qsl("x")}, {qsl("id"), 8}}));
        QCOMPARE(mpChannel->types(), (QStringList{qsl("pong"), qsl("error")}));
        QCOMPARE(mpChannel->frames.at(0).value(qsl("id")).toInt(), 7);
        QCOMPARE(mpChannel->frames.at(1).value(qsl("re")).toInt(), 8);
        QCOMPARE(mpChannel->frames.at(1).value(qsl("message")).toString(), qsl("unknown type findRooms"));
        QVERIFY(!mpChannel->closed);
    }

    void test_hiddenInputGoesToTheGameAndNowhereElse()
    {
        hello();
        mpChannel->frames.clear();
        serverSaysEcho(TN_WILL);
        QCOMPARE(hiddenInputs(), QList<bool>{true});

        FakeChannel fresh;
        mpEngine->detach(mpChannel);
        mpEngine->attach(&fresh);
        hello();
        QVERIFY(std::any_of(fresh.frames.cbegin(), fresh.frames.cend(), [](const QJsonObject& frame) {
            return frame.value(qsl("t")).toString() == qsl("hiddenInput") && frame.value(qsl("wanted")).toBool();
        }));

        QVERIFY(runLua(qsl("remoteAliasId = tempAlias('^hunter2$', [[remoteAliasFired = true]])")));
        const qsizetype before = mpServer->receivedSoFar().size();
        mpEngine->receive(json({{qsl("t"), qsl("sendHidden")}, {qsl("text"), qsl("hun\r\nter2")}}));
        QVERIFY(QTest::qWaitFor(
                [this, before]() {
                    return mpServer->receivedSoFar().mid(before).contains("hunter2");
                },
                5s));
        mpEngine->flushNow();
        QVERIFY(runLua(qsl("killAlias(remoteAliasId)")));
        // Hidden input is not typed input: no alias sees it
        QVERIFY(runLua(qsl("assert(not remoteAliasFired)")));
        for (const QJsonObject& frame : std::as_const(fresh.frames)) {
            QVERIFY2(!json(frame).contains("hunter2"), json(frame).constData());
        }
        QVERIFY(!mpHost->mainConsoleView()->buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("hunter2")));

        fresh.frames.clear();
        mpEngine->receive(json({{qsl("t"), qsl("dismissHidden")}}));
        mpEngine->flushNow();
        QVERIFY(std::any_of(fresh.frames.cbegin(), fresh.frames.cend(), [](const QJsonObject& frame) {
            return frame.value(qsl("t")).toString() == qsl("hiddenInput") && !frame.value(qsl("wanted")).toBool();
        }));

        fresh.frames.clear();
        mpEngine->receive(json({{qsl("t"), qsl("sendHidden")}, {qsl("text"), qsl("secret")}}));
        const QList<QJsonObject> statuses = fresh.ofType(qsl("status"));
        QCOMPARE(statuses.size(), 1);
        QCOMPARE(statuses.constFirst().value(qsl("key")).toString(), qsl("sendError"));
        QVERIFY(!statuses.constFirst().value(qsl("value")).toString().contains(qsl("secret")));

        serverSaysEcho(TN_WONT);
        mpEngine->detach(&fresh);
    }

    void test_aLineDeletedAfterThePhoneHasItIsDeletedThere()
    {
        hello();
        feedLine("keep me");
        feedLine("delete me later");
        feedLine("keep me too");
        const QList<QJsonObject> lines = mpChannel->ofType(qsl("line"));
        const qint64 seq = static_cast<qint64>(lines.at(lines.size() - 2).value(qsl("seq")).toDouble());
        mpChannel->frames.clear();
        QVERIFY(runLua(qsl("moveCursor('main', 0, %1); deleteLine(); moveCursorEnd('main')").arg(rowOf(qsl("delete me later")))));
        const QList<QJsonObject> updates = mpChannel->ofType(qsl("lineUpdated"));
        QCOMPARE(updates.size(), 1);
        QCOMPARE(updates.constFirst().value(qsl("seq")).toInteger(), seq);
        QVERIFY(updates.constFirst().value(qsl("deleted")).toBool());
        QVERIFY(!updates.constFirst().contains(qsl("text")));
        QVERIFY(mpChannel->ofType(qsl("clear")).isEmpty());
    }

    void test_deletingTheFirstRowOfAWrappedLineKeepsTheRest()
    {
        QVERIFY(runLua(qsl("setWindowWrap('main', 20)")));
        hello();
        const QString text = qsl("one two three four five six seven eight nine ten eleven twelve");
        feedLine(text.toUtf8());
        const qint64 seq = lastLineSeq();
        const int row = rowOf(mpHost->mainConsoleView()->buffer.lineBuffer.filter(qsl("one two")).constLast());
        QVERIFY(row >= 0);
        mpChannel->frames.clear();
        QVERIFY(runLua(qsl("moveCursor('main', 0, %1); deleteLine(); moveCursorEnd('main')").arg(row)));
        const QList<QJsonObject> updates = mpChannel->ofType(qsl("lineUpdated"));
        QCOMPARE(updates.size(), 1);
        QCOMPARE(updates.constFirst().value(qsl("seq")).toInteger(), seq);
        QVERIFY(!updates.constFirst().value(qsl("deleted")).toBool());
        QVERIFY(text.endsWith(updates.constFirst().value(qsl("text")).toString()));
        QVERIFY(mpChannel->ofType(qsl("clear")).isEmpty());
        QVERIFY(mpChannel->ofType(qsl("line")).isEmpty());
    }

    void test_whatATrimLeavesOfAWrappedLineIsNoLineOfItsOwn()
    {
        auto& buffer = mpHost->mainConsoleView()->buffer;
        const int savedBatch = buffer.mBatchDeleteSize;
        const int savedLimit = mpHost->getConsoleBufferSize();
        QVERIFY(runLua(qsl("setWindowWrap('main', 20); setConsoleBufferSize('main', 300, 50)")));
        hello();
        mpChannel->frames.clear();
        auto& rows = mpHost->mainConsoleView()->buffer.timeBuffer;
        // Each line wraps to three rows here and each trim drops 50 rows, so a trim soon cuts a line in two
        for (int i = 0; i < 400 && (rows.size() < 300 || rows.at(0) != TBuffer::csmWrappedLineTimeStamp); ++i) {
            QByteArray line = "wrapped line " + QByteArray::number(i) + " with several words to wrap it\r\n";
            mpHost->mTelnet.loopbackTest(line);
        }
        QTest::qWait(100);
        mpEngine->flushNow();
        QCOMPARE(rows.at(0), TBuffer::csmWrappedLineTimeStamp);
        // An edit the console reports without saying which rows it touched, so the engine looks over all of them; no
        // line is added first, as that would trim again
        QVERIFY(runLua(qsl("wrapLine('main', %1)").arg(rows.size() - 2)));
        QCOMPARE(rows.at(0), TBuffer::csmWrappedLineTimeStamp);
        feedLine("after the rewrap");
        QVERIFY(runLua(qsl("setConsoleBufferSize('main', %1, %2)").arg(savedLimit).arg(savedBatch)));
        QVERIFY(mpChannel->ofType(qsl("clear")).isEmpty());
        QCOMPARE(mpChannel->lineTexts().constLast(), qsl("after the rewrap"));
        // The rows left of a line the trim cut into are no line of their own
        for (const QString& text : mpChannel->lineTexts()) {
            QVERIFY2(text.startsWith(qsl("wrapped line ")) || text == qsl("after the rewrap"), qPrintable(text));
        }
    }

    void test_aLineTooLongForOneMessageStillArrives()
    {
        hello();
        mpChannel->frames.clear();
        QByteArray colourful;
        for (int i = 0; i < 4000; ++i) {
            colourful += "\x1b[3" + QByteArray::number(1 + i % 6) + "mab";
        }
        feedLine(colourful + "\x1b[0m");
        feedLine("a short one after it");
        const QList<QJsonObject> lines = mpChannel->ofType(qsl("line"));
        QCOMPARE(lines.size(), 2);
        QVERIFY(json(lines.constFirst()).size() <= TRemoteChannel::csmDefaultFrameBytes);
        QVERIFY(lines.constFirst().value(qsl("text")).toString().startsWith(qsl("abab")));
        QCOMPARE(lines.constLast().value(qsl("seq")).toInteger(), lines.constFirst().value(qsl("seq")).toInteger() + 1);

        mpChannel->frames.clear();
        feedLine(QByteArray(100000, 'x'));
        QVERIFY(json(mpChannel->ofType(qsl("line")).constFirst()).size() <= TRemoteChannel::csmDefaultFrameBytes);

        // A phone may take less in one message than a data channel does by default
        mpChannel->frameLimit = 1000;
        mpChannel->frames.clear();
        feedLine(QByteArray(5000, 'y'));
        const QJsonObject small = mpChannel->ofType(qsl("line")).constFirst();
        QVERIFY(json(small).size() <= 1000);
        QVERIFY(small.value(qsl("text")).toString().startsWith(qsl("yyy")));
    }

    void test_aPhoneThatComesBackGetsOnlyWhatItMissed()
    {
        hello();
        feedLine("seen before leaving");
        const qint64 seen = lastLineSeq();
        mpEngine->detach(mpChannel);
        feedLine("missed while away");

        FakeChannel back;
        mpEngine->attach(&back);
        hello({{qsl("instance"), mpEngine->instance()}, {qsl("lastSeq"), seen}});
        QCOMPARE(back.lineTexts(), QStringList{qsl("missed while away")});
        QVERIFY(!back.types().contains(qsl("clear")));
        mpEngine->detach(&back);
    }

    void test_aClearedConsoleIsClearedOnThePhone()
    {
        hello();
        feedLine("gone soon");
        mpChannel->frames.clear();
        QVERIFY(runLua(qsl("clearWindow('main')")));
        QVERIFY(mpChannel->types().contains(qsl("clear")));
        feedLine("after the clear");
        QCOMPARE(mpChannel->lineTexts(), QStringList{qsl("after the clear")});

        FakeChannel fresh;
        mpEngine->attach(&fresh);
        hello();
        QCOMPARE(fresh.types().at(1), qsl("clear"));
        QCOMPARE(fresh.lineTexts(), QStringList{qsl("after the clear")});
        mpEngine->detach(&fresh);
    }

    void test_aLaggingPhoneCatchesUpOnceItDrains()
    {
        hello();
        mpChannel->frames.clear();
        mpChannel->holdWrites(true);
        mpChannel->buffered = TRemoteEngine::csmHighWaterBytes + 1;
        // The frame that finds the phone behind still goes; the ones after it wait
        feedLine("while lagging one");
        feedLine("while lagging two");
        QCOMPARE(mpChannel->lineTexts(), QStringList{qsl("while lagging one")});

        mpChannel->holdWrites(false);
        mpChannel->drain();
        mpEngine->channelDrained();
        QCOMPARE(mpChannel->lineTexts(), (QStringList{qsl("while lagging one"), qsl("while lagging two")}));
        for (const QJsonObject& line : mpChannel->ofType(qsl("line"))) {
            QVERIFY(!line.value(qsl("replay")).toBool());
        }
    }

    void test_aReplayCutShortByLagSyncsOnlyAsFarAsItWent()
    {
        feedLine("before the phone came back");
        mpChannel->holdWrites(true);
        mpChannel->buffered = TRemoteEngine::csmHighWaterBytes + 1;
        hello();
        const QList<QJsonObject> lines = mpChannel->ofType(qsl("line"));
        QCOMPARE(lines.size(), 1);
        const qint64 sent = lines.constFirst().value(qsl("seq")).toInteger();
        QVERIFY(sent < mpEngine->lastSeq());
        // A phone dropped now says in its next hello that it has had up to this, so the rest is sent then
        QCOMPARE(mpChannel->ofType(qsl("synced")).constFirst().value(qsl("seq")).toInteger(), sent);

        mpChannel->holdWrites(false);
        mpChannel->drain();
        mpEngine->channelDrained();
        QCOMPARE(mpChannel->ofType(qsl("line")).constLast().value(qsl("seq")).toInteger(), mpEngine->lastSeq());
    }

    void test_theConnectionStateFollowsTheGame()
    {
        hello();
        mpChannel->frames.clear();
        mpEngine->receive(json({{qsl("t"), qsl("disconnect")}}));
        QVERIFY(QTest::qWaitFor(
                [this]() {
                    return mpChannel->statuses(qsl("connection")).contains(qsl("disconnected"));
                },
                5s));
        mpEngine->receive(json({{qsl("t"), qsl("connect")}, {qsl("host"), qsl("elsewhere.invalid")}, {qsl("port"), 23}}));
        // The profile's own game, whatever address the phone named: the stub is the only one that can answer
        QVERIFY(TestProfile::waitForConnection(mpHost));
    }

    void test_thePairingCodeCarriesThisComputer()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        TRemoteAccess::Settings settings = enabledSettings(introducer.url() + qsl("/"));
        access.apply(settings);
        const QString url = access.pairingUrl();
        QVERIFY(url.startsWith(qsl("%1/#").arg(introducer.url())));
        const QJsonObject pairing = QJsonDocument::fromJson(QByteArray::fromBase64(url.section(QLatin1Char('#'), 1).toLatin1(), QByteArray::Base64UrlEncoding)).object();
        QCOMPARE(pairing.value(qsl("s")).toString(), qsl("ws://127.0.0.1:%1/ws").arg(introducer.port()));
        QCOMPARE(pairing.value(qsl("id")).toString(), access.identity().id());
        QCOMPARE(pairing.value(qsl("fp")).toString(), access.identity().fingerprint());
        QCOMPARE(QByteArray::fromBase64(pairing.value(qsl("k")).toString().toLatin1(), QByteArray::Base64UrlEncoding), access.identity().secret());
        QVERIFY(!dlgRemoteAccess::qrImage(url, 2).isNull());
        QVERIFY(dlgRemoteAccess::qrImage(QString(5000, QLatin1Char('a')), 2).isNull());

        settings.server = qsl("introducer.example");
        access.apply(settings);
        QCOMPARE(access.state(), TRemoteAccess::State::Failed);
        QVERIFY(access.pairingUrl().isEmpty());
    }

    void test_aRegisteredPcPingsSoTheServerCanTellItIsStillThere()
    {
        QTest::failOnWarning(QRegularExpression(qsl("unknown message type")));
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        access.apply(enabledSettings(introducer.url()));
        QVERIFY2(waitForState(access, TRemoteAccess::State::Waiting), qPrintable(access.error()));
        auto* ping = access.findChild<QTimer*>(qsl("introducerPing"));
        QVERIFY(ping && ping->isActive());
        QCOMPARE(ping->interval(), TRemoteAccess::csmIntroducerPingMs);
        ping->setInterval(10);
        QVERIFY(QTest::qWaitFor(
                [&introducer]() {
                    return introducer.pings() >= 2;
                },
                5s));
        // Answered with a pong, which is no problem to show
        QCOMPARE(access.problem(), QString());

        access.apply(TRemoteAccess::Settings{});
        QVERIFY(!ping->isActive());
    }

    void test_aPairedPhonePlaysOverADirectChannel()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        // The test's machine may reach no STUN server; the two ends find each other on this machine's own addresses
        access.setIceServers({});
        access.apply(enabledSettings(introducer.url(), freeUdpPort()));
        QVERIFY2(waitForState(access, TRemoteAccess::State::Waiting), qPrintable(access.error()));
        QVERIFY(introducer.pcRegistered(access.identity().id()));
        QCOMPARE(access.engine()->front(), mpHost);

        Phone phone(introducer.url(), access.identity().id(), access.identity().fingerprint(), access.identity().secret());
        phone.connect();
        QVERIFY2(QTest::qWaitFor(
                         [&phone]() {
                             return phone.open() || !phone.refusal().isEmpty();
                         },
                         20s),
                 "the phone's channel never opened");
        QCOMPARE(phone.refusal(), QString());
        QVERIFY(waitForState(access, TRemoteAccess::State::PhoneConnected, 5s));
        QVERIFY(!access.path().isEmpty());

        phone.send(helloFrame());
        QVERIFY(QTest::qWaitFor(
                [&phone]() {
                    return phone.hasFrame(qsl("synced"));
                },
                10s));
        QCOMPARE(phone.frames().constFirst().value(qsl("t")).toString(), qsl("hello"));

        QByteArray data = "news for the phone\r\n";
        mpHost->mTelnet.loopbackTest(data);
        QVERIFY(QTest::qWaitFor(
                [&phone]() {
                    return phone.hasLine(qsl("news for the phone"));
                },
                10s));

        const qsizetype before = mpServer->receivedSoFar().size();
        phone.send({{qsl("t"), qsl("send")}, {qsl("text"), qsl("typed on the phone")}});
        QVERIFY(QTest::qWaitFor(
                [this, before]() {
                    return mpServer->receivedSoFar().mid(before).contains("typed on the phone");
                },
                10s));
    }

    void test_aPhoneWithoutTheSecretIsRefused()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        access.setIceServers({});
        access.apply(enabledSettings(introducer.url()));
        QVERIFY(waitForState(access, TRemoteAccess::State::Waiting));

        Phone stranger(introducer.url(), access.identity().id(), access.identity().fingerprint(), QByteArray(32, 'x'));
        stranger.connect();
        QVERIFY(QTest::qWaitFor(
                [&stranger]() {
                    return !stranger.refusal().isEmpty();
                },
                10s));
        QCOMPARE(stranger.refusal(), qsl("not-paired"));
        QVERIFY2(access.problem().contains(qsl("not paired")), qPrintable(access.problem()));
        QVERIFY(!stranger.open());
        QCOMPARE(access.state(), TRemoteAccess::State::Waiting);
    }

    void test_thePhoneFollowsTheProfileInFrontAndOutlivesItClosing()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        access.apply(enabledSettings(introducer.url()));
        QVERIFY(waitForState(access, TRemoteAccess::State::Waiting));
        QCOMPARE(access.engine()->front(), mpHost);
        FakeChannel channel;
        access.engine()->attach(&channel);
        access.engine()->receive(json(helloFrame()));
        channel.frames.clear();

        const QString second = qsl("Remote-Access-Second-Host");
        Host* pSecond = TestProfile::create(second, qsl("localhost"), QString::number(mpServer->serverPort()));
        QVERIFY(pSecond);
        QTRY_COMPARE(access.engine()->front(), pSecond);

        pSecond->forceClose();
        mudlet::self()->slot_closeProfileByName(second);
        QTRY_VERIFY(!HostManager::self()->getHost(second));
        QTRY_COMPARE(access.engine()->front(), mpHost);
        QDir(MudletApp::getMudletPath(enums::profileHomePath, second)).removeRecursively();

        QCOMPARE(channel.statuses(qsl("profile")), (QStringList{qsl("%1 closed").arg(mHostname), qsl("%1 loaded").arg(second), qsl("%1 closed").arg(second), qsl("%1 loaded").arg(mHostname)}));

        channel.frames.clear();
        QByteArray data = "back in front\r\n";
        mpHost->mTelnet.loopbackTest(data);
        QTRY_VERIFY(channel.lineTexts().contains(qsl("back in front")));
        access.engine()->detach(&channel);
    }

    void test_anotherPhoneCanPlayOnceTheFirstHasLeft()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        access.setIceServers({});
        // The fixed port players set, which both phones come through
        access.apply(enabledSettings(introducer.url(), freeUdpPort()));
        QVERIFY2(waitForState(access, TRemoteAccess::State::Waiting), qPrintable(access.error()));
        const TRemoteIdentity& identity = access.identity();

        auto first = std::make_unique<Phone>(introducer.url(), identity.id(), identity.fingerprint(), identity.secret());
        first->connect();
        QVERIFY(QTest::qWaitFor(
                [&first]() {
                    return first->open();
                },
                20s));
        QVERIFY(waitForState(access, TRemoteAccess::State::PhoneConnected, 5s));
        first.reset();
        QVERIFY2(waitForState(access, TRemoteAccess::State::Waiting, 15s), qPrintable(access.problem()));

        Phone second(introducer.url(), identity.id(), identity.fingerprint(), identity.secret());
        second.connect();
        QVERIFY2(QTest::qWaitFor(
                         [&second]() {
                             return second.open() || !second.refusal().isEmpty();
                         },
                         20s),
                 qPrintable(access.problem()));
        QCOMPARE(second.refusal(), QString());
        QVERIFY(waitForState(access, TRemoteAccess::State::PhoneConnected, 5s));
        second.send(helloFrame());
        QVERIFY(QTest::qWaitFor(
                [&second]() {
                    return second.hasFrame(qsl("synced"));
                },
                10s));
    }

    void test_aStunServerThatNeverAnswersDoesNotHoldUpTheAnswer()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        // TEST-NET-1, which no one answers from
        access.setIceServers({qsl("stun:192.0.2.1:3478")});
        access.apply(enabledSettings(introducer.url(), freeUdpPort()));
        QVERIFY2(waitForState(access, TRemoteAccess::State::Waiting), qPrintable(access.error()));

        Phone phone(introducer.url(), access.identity().id(), access.identity().fingerprint(), access.identity().secret());
        QElapsedTimer timer;
        timer.start();
        phone.connect();
        QVERIFY2(QTest::qWaitFor(
                         [&phone]() {
                             return phone.open() || !phone.refusal().isEmpty();
                         },
                         20s),
                 qPrintable(access.problem()));
        QCOMPARE(phone.refusal(), QString());
        QVERIFY2(timer.elapsed() < TRemotePeer::csmGatheringCapMs + 3000, qPrintable(QString::number(timer.elapsed())));
    }

    void test_aPhoneThatLosesItsPlaceIsToldWhy()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        access.setIceServers({});
        access.apply(enabledSettings(introducer.url(), freeUdpPort()));
        QVERIFY2(waitForState(access, TRemoteAccess::State::Waiting), qPrintable(access.error()));
        const TRemoteIdentity& identity = access.identity();

        Phone first(introducer.url(), identity.id(), identity.fingerprint(), identity.secret());
        first.connect();
        QVERIFY(QTest::qWaitFor(
                [&first]() {
                    return first.open();
                },
                20s));
        first.send(helloFrame());
        QVERIFY(QTest::qWaitFor(
                [&first]() {
                    return first.hasFrame(qsl("synced"));
                },
                10s));

        Phone second(introducer.url(), identity.id(), identity.fingerprint(), identity.secret());
        second.connect();
        QVERIFY(QTest::qWaitFor(
                [&second]() {
                    return second.open();
                },
                20s));
        QVERIFY2(QTest::qWaitFor(
                         [&first]() {
                             const QList<QJsonObject> frames = first.frames();
                             return std::any_of(frames.cbegin(), frames.cend(), [](const QJsonObject& frame) {
                                 return frame.value(qsl("t")).toString() == qsl("error") && frame.value(qsl("reason")).toString() == qsl("replaced");
                             });
                         },
                         5s),
                 "the first phone was not told another took its place");
    }

    void test_theDialogHidesTheCodeWhileNoPhoneCanUseIt()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess first(dir.path());
        TRemoteAccess::Settings settings = enabledSettings(introducer.url());
        first.apply(settings);
        QVERIFY(waitForState(first, TRemoteAccess::State::Waiting));
        dlgRemoteAccess dialog(&first);
        auto* pCode = dialog.findChild<QLabel*>(qsl("remoteAccessCode"));
        auto* pCopyLink = dialog.findChild<QPushButton*>(qsl("remoteAccessCopyLink"));
        auto* pStatus = dialog.findChild<QLabel*>(qsl("remoteAccessStatus"));
        QVERIFY(pCode && pCopyLink && pStatus);
        QVERIFY(!pCode->isHidden());
        QVERIFY(pCopyLink->isEnabled());

        // Failing with a usable address and an identity still in memory, which another Mudlet then replaces
        settings.enabled = false;
        first.apply(settings);
        TRemoteAccess second(dir.path());
        settings.enabled = true;
        second.apply(settings);
        QVERIFY(waitForState(second, TRemoteAccess::State::Waiting));
        QVERIFY(second.forgetPairedPhones());
        first.apply(settings);
        QCOMPARE(first.state(), TRemoteAccess::State::Failed);
        QVERIFY(pCode->isHidden());
        QVERIFY(!pCopyLink->isEnabled());
        QVERIFY2(pStatus->text().startsWith(first.error()), qPrintable(pStatus->text()));
    }

    void test_aPairingForgottenElsewhereIsHeededOnTheNextStart()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess first(dir.path());
        TRemoteAccess::Settings settings = enabledSettings(introducer.url());
        first.apply(settings);
        QVERIFY(waitForState(first, TRemoteAccess::State::Waiting));
        settings.enabled = false;
        first.apply(settings);

        TRemoteAccess other(dir.path());
        QVERIFY(other.forgetPairedPhones());
        settings.enabled = true;
        first.apply(settings);
        QVERIFY(waitForState(first, TRemoteAccess::State::Waiting));
        QCOMPARE(first.identity().fingerprint(), other.identity().fingerprint());
    }

    void test_theIntroducerIsReachedOverHttpsUnlessItIsOnThisComputer()
    {
        QCOMPARE(TRemoteAccess::webSocketUrl(qsl(" https://example.org/ ")), qsl("wss://example.org/ws"));
        QCOMPARE(TRemoteAccess::webSocketUrl(qsl("http://127.0.0.1:8080")), qsl("ws://127.0.0.1:8080/ws"));
        QCOMPARE(TRemoteAccess::webSocketUrl(qsl("http://localhost:8080")), qsl("ws://localhost:8080/ws"));
        QCOMPARE(TRemoteAccess::webSocketUrl(qsl("http://[::1]:8080")), qsl("ws://[::1]:8080/ws"));
        QCOMPARE(TRemoteAccess::webSocketUrl(qsl("http://example.org")), QString());
        QCOMPARE(TRemoteAccess::webSocketUrl(qsl("http://192.168.1.5:8080")), QString());
        QCOMPARE(TRemoteAccess::webSocketUrl(qsl("ftp://example.org")), QString());
    }

    void test_onlyOneMudletAtATimeUsesThePairing()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess first(dir.path());
        TRemoteAccess second(dir.path());
        TRemoteAccess::Settings settings = enabledSettings(introducer.url());
        first.apply(settings);
        QVERIFY(waitForState(first, TRemoteAccess::State::Waiting));
        second.apply(settings);
        QCOMPARE(second.state(), TRemoteAccess::State::Failed);
        settings.enabled = false;
        first.apply(settings);
        settings.enabled = true;
        // Applying the same settings again retries a start that failed
        second.apply(settings);
        QVERIFY(waitForState(second, TRemoteAccess::State::Waiting));
    }

    void test_forgettingPhonesWhileSwitchedOffStillShutsThemOut()
    {
        QTemporaryDir dir;
        TRemoteIdentity before;
        QCOMPARE(before.load(dir.path()), QString());
        TRemoteAccess access(dir.path());
        QVERIFY(access.forgetPairedPhones());
        QVERIFY(access.identity().fingerprint() != before.fingerprint());
        TRemoteIdentity after;
        QCOMPARE(after.load(dir.path()), QString());
        QCOMPARE(after.fingerprint(), access.identity().fingerprint());
    }

    void test_phonesAreNotForgottenUnderAMudletStillAnsweringThem()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess running(dir.path());
        running.apply(enabledSettings(introducer.url()));
        QVERIFY(waitForState(running, TRemoteAccess::State::Waiting));
        const QString fingerprint = running.identity().fingerprint();

        TRemoteAccess other(dir.path());
        QVERIFY(!other.forgetPairedPhones());
        QCOMPARE(other.state(), TRemoteAccess::State::Failed);
        TRemoteIdentity onDisk;
        QCOMPARE(onDisk.load(dir.path()), QString());
        QCOMPARE(onDisk.fingerprint(), fingerprint);
    }

    void test_aFailedStartLeavesThePairingToAnotherMudlet()
    {
        Introducer introducer;
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath(qsl("identity.json/unreadable")));
        TRemoteAccess failed(dir.path());
        failed.apply(enabledSettings(introducer.url()));
        QCOMPARE(failed.state(), TRemoteAccess::State::Failed);
        QVERIFY2(failed.error().contains(qsl("pairing details")), qPrintable(failed.error()));

        QVERIFY(QDir(dir.path() + qsl("/identity.json")).removeRecursively());
        TRemoteAccess other(dir.path());
        other.apply(enabledSettings(introducer.url()));
        QVERIFY2(waitForState(other, TRemoteAccess::State::Waiting), qPrintable(other.error()));
    }

    void test_aMudletThatCannotStartShowsNoPairingCode()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess first(dir.path());
        TRemoteAccess::Settings settings = enabledSettings(introducer.url());
        first.apply(settings);
        QVERIFY(waitForState(first, TRemoteAccess::State::Waiting));
        QVERIFY(!first.pairingUrl().isEmpty());
        settings.enabled = false;
        first.apply(settings);

        TRemoteAccess second(dir.path());
        settings.enabled = true;
        second.apply(settings);
        QVERIFY(waitForState(second, TRemoteAccess::State::Waiting));
        QVERIFY(second.forgetPairedPhones());
        first.apply(settings);
        QCOMPARE(first.state(), TRemoteAccess::State::Failed);
        QCOMPARE(first.pairingUrl(), QString());
    }

    void test_forgettingPhonesFailsLoudlyWhenTheOldPairingCannotBeRemoved()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath(qsl("identity.json/in-the-way")));
        TRemoteAccess access(dir.path());
        QVERIFY(!access.forgetPairedPhones());
        QCOMPARE(access.state(), TRemoteAccess::State::Failed);
        QVERIFY2(access.error().contains(qsl("paired before can still connect")), qPrintable(access.error()));
    }

    void test_anIdentityWhoseKeyIsNotItsCertificatesIsReplaced()
    {
        QTemporaryDir dir;
        TRemoteIdentity original;
        QCOMPARE(original.load(dir.path()), QString());
        QTemporaryDir otherDir;
        TRemoteIdentity other;
        QCOMPARE(other.load(otherDir.path()), QString());

        QFile file(dir.path() + qsl("/identity.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        json.insert(qsl("key"), QString::fromLatin1(other.keyPem()));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(QJsonDocument(json).toJson());
        file.close();

        TRemoteIdentity reloaded;
        QCOMPARE(reloaded.load(dir.path()), QString());
        QVERIFY(reloaded.fingerprint() != original.fingerprint());
    }

    void test_anIntroducerCannotSwapInItsOwnCertificate()
    {
        Introducer introducer;
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        access.setIceServers({});
        access.apply(enabledSettings(introducer.url()));
        QVERIFY(waitForState(access, TRemoteAccess::State::Waiting));

        // The mac is a genuine one, as one seen passing for a paired phone would be; the certificate is the forger's
        Phone forger(introducer.url(), access.identity().id(), access.identity().fingerprint(), access.identity().secret());
        forger.pretendToBe(qsl("AB:CD:EF:01:23:45:67:89:AB:CD:EF:01:23:45:67:89:AB:CD:EF:01:23:45:67:89:AB:CD:EF:01:23:45:67:89"));
        forger.connect();
        QVERIFY(QTest::qWaitFor(
                [&forger]() {
                    return forger.open() || !forger.refusal().isEmpty();
                },
                20s));
        QVERIFY(!forger.open());
        QCOMPARE(forger.refusal(), qsl("bad-offer"));
        QVERIFY2(access.problem().contains(qsl("could not be checked")), qPrintable(access.problem()));
    }

    void test_aPhoneStaysConnectedWhileTheIntroducerIsAwayAndAReplayCannotDropIt()
    {
        const quint16 port = freeTcpPort();
        auto introducer = std::make_unique<Introducer>(port);
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        access.setIceServers({});
        access.apply(enabledSettings(introducer->url()));
        QVERIFY(waitForState(access, TRemoteAccess::State::Waiting));

        Phone phone(introducer->url(), access.identity().id(), access.identity().fingerprint(), access.identity().secret());
        phone.connect();
        QVERIFY(waitForState(access, TRemoteAccess::State::PhoneConnected, 20s));
        phone.send(helloFrame());
        QVERIFY(QTest::qWaitFor(
                [&phone]() {
                    return phone.hasFrame(qsl("synced"));
                },
                10s));

        // Whoever saw the offer pass can send it again, but cannot finish the handshake the phone's key signs
        introducer->replayLastOffer();
        QTest::qWait(500);
        QCOMPARE(access.state(), TRemoteAccess::State::PhoneConnected);

        introducer.reset();
        // Past the first retry, which finds no server
        QTest::qWait(4000);
        QCOMPARE(access.state(), TRemoteAccess::State::PhoneConnected);
        introducer = std::make_unique<Introducer>(port);
        QVERIFY(QTest::qWaitFor(
                [&introducer, &access]() {
                    return introducer->pcRegistered(access.identity().id());
                },
                15s));
        QTest::qWait(100);
        QCOMPARE(access.state(), TRemoteAccess::State::PhoneConnected);

        QByteArray data = "still playing\r\n";
        mpHost->mTelnet.loopbackTest(data);
        QVERIFY(QTest::qWaitFor(
                [&phone]() {
                    return phone.hasLine(qsl("still playing"));
                },
                10s));
    }

    void test_theIntroducerIsReachedOnceItIsUpAfterARestartWhileItWasDown()
    {
        const quint16 port = freeTcpPort();
        QTemporaryDir dir;
        TRemoteAccess access(dir.path());
        TRemoteAccess::Settings settings = enabledSettings(qsl("http://127.0.0.1:%1").arg(port));
        access.apply(settings);
        // The first try fails at once and queues a retry
        QTest::qWait(500);
        settings.enabled = false;
        access.apply(settings);
        settings.enabled = true;
        access.apply(settings);
        QTest::qWait(500);
        Introducer introducer(port);
        QVERIFY2(waitForState(access, TRemoteAccess::State::Waiting, 15s), qPrintable(access.problem()));
    }

    // Last: the first go-ahead a profile sees switches its telnet over for good
    void test_aPromptEndedByGoAheadArrivesAsAPrompt()
    {
        hello();
        mpChannel->frames.clear();
        QByteArray prompt("HP:100 > ");
        prompt.append(TN_IAC).append(TN_GA);
        mpHost->mTelnet.loopbackTest(prompt);
        QTest::qWait(50);
        mpEngine->flushNow();
        bool marked = false;
        for (const QJsonObject& frame : mpChannel->frames) {
            const QString type = frame.value(qsl("t")).toString();
            if ((type == qsl("line") || type == qsl("tail") || type == qsl("lineUpdated")) && frame.value(qsl("text")).toString() == qsl("HP:100 > ")) {
                marked = marked || frame.value(qsl("prompt")).toBool();
            }
        }
        QVERIFY2(marked, qPrintable(mpChannel->types().join(QLatin1Char(' '))));
    }
};

#include "RemoteAccessTest.moc"
MUDLET_GROUPED_TEST_MAIN(RemoteAccessTest)

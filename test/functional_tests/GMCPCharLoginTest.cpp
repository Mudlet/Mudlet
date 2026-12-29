/***************************************************************************
 *   Copyright (C) 2026 by Mike Conley - mike.conley@stickmud.com          *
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

// End-to-end coverage of the client side of the GMCP Char.Login v2 sign-in flow
// (see the Char.Login standard). A minimal GMCP-speaking server stub drives a real
// Mudlet profile and asserts on what the client sends back (Char.Login.Credentials /
// Reconnect) and on the messages it prints, so future changes cannot silently break
// authentication.

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <chrono>
#include <QtNetwork/QSslCertificate>
#include <QtNetwork/QSslKey>
#include <QtNetwork/QSslSocket>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <QDesktopServices>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QRegularExpression>
#include <QUrlQuery>
#include <algorithm>
#include <functional>

#include "AutoLoginDelaysTestHelper.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "CredentialManager.h"
#include "GMCPAuthenticator.h"
#include "Host.h"
#include "LoopbackTlsCertificate.h"
#include "HostDialogs.h"
#include "MudletInstanceCoordinator.h"
#include "ctelnet.h"
#include "SignInStoreReconciler.h"
#include "dlgConnectionProfiles.h"
#include "dlgProfilePreferences.h"
#include "mudlet.h"
#include "TMainConsole.h"
#include "TTextEdit.h"
#include "utils.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// Hands out QSslSocket connections when asked to, so the stub can offer an encrypted transport.
class GmcpTcpServer : public QTcpServer
{
    Q_OBJECT

public:
    explicit GmcpTcpServer(QObject* parent = nullptr)
    : QTcpServer(parent)
    {
    }

    void setTls(bool tls) { mTls = tls; }

protected:
    void incomingConnection(qintptr socketDescriptor) override
    {
        if (!mTls) {
            QTcpServer::incomingConnection(socketDescriptor);
            return;
        }
        auto* socket = new QSslSocket(this);
        if (!socket->setSocketDescriptor(socketDescriptor)) {
            delete socket;
            return;
        }
        socket->setLocalCertificate(QSslCertificate(QByteArray(csmLoopbackCertificatePem)));
        socket->setPrivateKey(QSslKey(QByteArray(csmLoopbackPrivateKeyPem), QSsl::Rsa));
        socket->startServerEncryption();
        // QSslSocket buffers writes queued before the handshake, so this behaves like a plain socket.
        addPendingConnection(socket);
    }

private:
    bool mTls = false;
};

// A tiny GMCP-capable server: offers GMCP on connect, parses the telnet stream to
// collect the client's GMCP messages, and can push Char.Login frames on demand.
class GmcpServerStub : public QObject
{
    Q_OBJECT

public:
    explicit GmcpServerStub(QObject* parent = nullptr)
    : QObject(parent)
    {
        connect(&mServer, &QTcpServer::newConnection, this, &GmcpServerStub::onNewConnection);
    }

    // Bind to an ephemeral port (0) so shared CI runners cannot collide on a fixed port; the caller
    // reads the actual port back via serverPort().
    bool start() { return mServer.listen(QHostAddress::LocalHost, 0); }
    quint16 serverPort() const { return mServer.serverPort(); }
    void setTls(bool tls) { mServer.setTls(tls); }

    bool gmcpEnabled() const { return mGmcpEnabled; }
    // So a test asserting on encrypted-transport behaviour cannot silently pass over a plain socket.
    bool clientEncrypted() const
    {
        auto* sslClient = qobject_cast<QSslSocket*>(mClient.data());
        return sslClient && sslClient->isEncrypted();
    }
    QStringList receivedGmcp() const { return mReceivedGmcp; }
    // Client bytes outside telnet sequences - what the timer-driven auto-login types.
    QByteArray receivedText() const { return mReceivedText; }
    void clearReceived()
    {
        mReceivedGmcp.clear();
        mReceivedText.clear();
    }

    // Send one GMCP message as IAC SB GMCP <message> IAC SE.
    void sendGmcp(const QString& message)
    {
        if (!mClient) {
            return;
        }
        QByteArray frame;
        frame.append(TN_IAC);
        frame.append(TN_SB);
        frame.append(static_cast<char>(OPT_GMCP));
        frame.append(message.toUtf8());
        frame.append(TN_IAC);
        frame.append(TN_SE);
        mClient->write(frame);
        mClient->flush();
    }

    int countReceived(const QString& packagePrefix) const
    {
        int n = 0;
        for (const QString& msg : mReceivedGmcp) {
            if (msg.startsWith(packagePrefix)) {
                ++n;
            }
        }
        return n;
    }

    // Number of client connections accepted so far. A reconnect (the client dropping and re-opening the
    // socket after a rejected token) increments this, so a test can wait for the follow-on connection.
    int connectionCount() const { return mConnectionCount; }

signals:
    void gmcpReceived(const QString& message);

private slots:
    void onNewConnection()
    {
        mClient = mServer.nextPendingConnection();
        if (!mClient) {
            return;
        }
        ++mConnectionCount;
        mGmcpEnabled = false; // renegotiated per connection
        connect(mClient, &QTcpSocket::readyRead, this, &GmcpServerStub::onReadyRead);
        connect(mClient, &QTcpSocket::disconnected, mClient, &QObject::deleteLater);
        // Offer GMCP; the client answers IAC DO GMCP and sends Core.Hello + Core.Supports.Set.
        QByteArray offer;
        offer.append(TN_IAC);
        offer.append(TN_WILL);
        offer.append(static_cast<char>(OPT_GMCP));
        mClient->write(offer);
        mClient->flush();
    }

    void onReadyRead()
    {
        mBuffer.append(mClient->readAll());
        parseBuffer();
    }

private:
    // Find the index of the IAC that begins an IAC SE, honouring escaped IAC IAC.
    int findSubnegotiationEnd(int from) const
    {
        int j = from;
        while (j + 1 < mBuffer.size()) {
            if (static_cast<unsigned char>(mBuffer.at(j)) == static_cast<unsigned char>(TN_IAC)) {
                const unsigned char next = static_cast<unsigned char>(mBuffer.at(j + 1));
                if (next == static_cast<unsigned char>(TN_IAC)) {
                    j += 2; // escaped 255 inside the subnegotiation
                    continue;
                }
                if (next == static_cast<unsigned char>(TN_SE)) {
                    return j;
                }
            }
            ++j;
        }
        return -1;
    }

    void parseBuffer()
    {
        int i = 0;
        while (i < mBuffer.size()) {
            if (static_cast<unsigned char>(mBuffer.at(i)) != static_cast<unsigned char>(TN_IAC)) {
                mReceivedText.append(mBuffer.at(i));
                ++i;
                continue;
            }
            if (i + 1 >= mBuffer.size()) {
                break; // incomplete
            }
            const unsigned char cmd = static_cast<unsigned char>(mBuffer.at(i + 1));
            if (cmd == static_cast<unsigned char>(TN_IAC)) {
                i += 2; // escaped literal 255 in the main stream
                continue;
            }
            if (cmd == static_cast<unsigned char>(TN_WILL) || cmd == static_cast<unsigned char>(TN_WONT) || cmd == static_cast<unsigned char>(TN_DO) || cmd == static_cast<unsigned char>(TN_DONT)) {
                if (i + 2 >= mBuffer.size()) {
                    break; // incomplete
                }
                const unsigned char opt = static_cast<unsigned char>(mBuffer.at(i + 2));
                if (cmd == static_cast<unsigned char>(TN_DO) && opt == OPT_GMCP) {
                    mGmcpEnabled = true;
                }
                i += 3;
                continue;
            }
            if (cmd == static_cast<unsigned char>(TN_SB)) {
                const int end = findSubnegotiationEnd(i + 2);
                if (end == -1) {
                    break; // incomplete subnegotiation
                }
                const unsigned char opt = static_cast<unsigned char>(mBuffer.at(i + 2));
                QByteArray payload = mBuffer.mid(i + 3, end - (i + 3));
                payload.replace(QByteArray(2, TN_IAC), QByteArray(1, TN_IAC)); // unescape IAC IAC
                if (opt == OPT_GMCP) {
                    const QString message = QString::fromUtf8(payload);
                    mReceivedGmcp.append(message);
                    emit gmcpReceived(message);
                }
                i = end + 2;
                continue;
            }
            i += 2; // any other 2-byte IAC command
        }
        mBuffer = mBuffer.mid(i);
    }

    GmcpTcpServer mServer;
    QPointer<QTcpSocket> mClient;
    QByteArray mBuffer;
    QStringList mReceivedGmcp;
    QByteArray mReceivedText;
    bool mGmcpEnabled = false;
    int mConnectionCount = 0;
};

// Counts warnings whose text contains a substring for as long as it is in scope, forwarding every
// message on so the ordinary output is unchanged. Installed per case rather than for the binary,
// because Qt Test's own handler is what makes QTest::ignoreMessage() work and other cases here rely
// on it. QTest::failOnWarning() asserts a warning's absence and is the right tool where that is all a
// case needs; this counts them instead, for the cases that assert exactly one arrived - or exactly
// none - over the same run.
class ScopedWarningCounter
{
public:
    explicit ScopedWarningCounter(const QString& substring)
    {
        smSubstring = substring;
        smCount = 0;
        smPrevious = qInstallMessageHandler(&ScopedWarningCounter::handler);
    }

    ~ScopedWarningCounter()
    {
        qInstallMessageHandler(smPrevious);
        smPrevious = nullptr;
        smSubstring.clear();
    }

    int count() const { return smCount; }

private:
    static void handler(QtMsgType type, const QMessageLogContext& context, const QString& message)
    {
        if (type == QtWarningMsg && message.contains(smSubstring)) {
            ++smCount;
        }
        if (smPrevious) {
            smPrevious(type, context, message);
        }
    }

    static QtMessageHandler smPrevious;
    static QString smSubstring;
    static int smCount;
};

QtMessageHandler ScopedWarningCounter::smPrevious = nullptr;
QString ScopedWarningCounter::smSubstring;
int ScopedWarningCounter::smCount = 0;

// Serves a static OpenID Connect discovery document over loopback http, which
// OAuthClientFlow::acceptableEndpointUrl() permits, so no second certificate is needed.
class DiscoveryServerStub : public QObject
{
    Q_OBJECT

public:
    explicit DiscoveryServerStub(QObject* parent = nullptr)
    : QObject(parent)
    {
        connect(&mServer, &QTcpServer::newConnection, this, [this]() {
            while (mServer.hasPendingConnections()) {
                QTcpSocket* socket = mServer.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket]() {
                    mRequests[socket] += socket->readAll();
                    if (!mRequests.value(socket).contains("\r\n\r\n")) {
                        return;
                    }
                    mRequests.remove(socket);
                    const QByteArray body = QJsonDocument(QJsonObject{{qsl("authorization_endpoint"), authorizationEndpoint()}}).toJson(QJsonDocument::Compact);
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
                connect(socket, &QObject::destroyed, this, [this, socket]() {
                    mRequests.remove(socket);
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    bool start() { return mServer.listen(QHostAddress::LocalHost, 0); }
    QString discoveryUrl() const { return qsl("http://127.0.0.1:%1/.well-known/openid-configuration").arg(mServer.serverPort()); }
    QString authorizationEndpoint() const { return qsl("http://127.0.0.1:%1/authorize").arg(mServer.serverPort()); }

private:
    QTcpServer mServer;
    QHash<QTcpSocket*, QByteArray> mRequests;
};

namespace {
// Records the text of every Qt message logged while it is alive, passing each one on to the handler
// it displaced so QtTest still prints it. The malformed-frame diagnostics are the only sign such a
// frame leaves, and the token frames' diagnostics must be seen to leave the token out.
class MessageRecorder
{
public:
    MessageRecorder()
    {
        {
            const QMutexLocker locker(&smMutex);
            smMessages.clear();
        }
        smPrevious = qInstallMessageHandler(record);
    }
    ~MessageRecorder() { qInstallMessageHandler(smPrevious); }
    MessageRecorder(const MessageRecorder&) = delete;
    MessageRecorder& operator=(const MessageRecorder&) = delete;

    int count(const QRegularExpression& pattern) const
    {
        const QMutexLocker locker(&smMutex);
        return static_cast<int>(std::count_if(smMessages.cbegin(), smMessages.cend(), [&pattern](const QString& message) {
            return pattern.match(message).hasMatch();
        }));
    }
    bool waitFor(const QRegularExpression& pattern, int timeoutMs = 4000) const
    {
        return QTest::qWaitFor(
                [&]() {
                    return count(pattern) > 0;
                },
                timeoutMs);
    }
    bool anyContains(const QString& text) const
    {
        const QMutexLocker locker(&smMutex);
        return std::any_of(smMessages.cbegin(), smMessages.cend(), [&text](const QString& message) {
            return message.contains(text);
        });
    }

private:
    static void record(QtMsgType type, const QMessageLogContext& context, const QString& message)
    {
        {
            const QMutexLocker locker(&smMutex);
            smMessages.append(message);
        }
        if (smPrevious) {
            smPrevious(type, context, message);
        }
    }

    // Qt's network threads may log while the test thread reads.
    static inline QMutex smMutex;
    static inline QStringList smMessages;
    static inline QtMessageHandler smPrevious = nullptr;
};
} // namespace

class GMCPCharLoginTest : public QObject
{
    Q_OBJECT

public slots:
    // Registered as the http/https URL handler so a sign-in address the client auto-opens routes here
    // instead of launching a real browser during the test.
    void captureOpenedUrl(const QUrl& url) { mOpenedUrls.append(url); }

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    GmcpServerStub* mpServer = nullptr;
    DiscoveryServerStub* mpDiscovery = nullptr;
    const QString mHostname = qsl("Test-CharLogin");
    quint16 mPort = 0; // assigned the stub's actual loopback port in init()
    QList<QUrl> mOpenedUrls;
    // The typeless-drop case keeps a window wide enough for a loaded runner to land a burst inside
    // it; cases that only sign in more than once use one that barely holds them up.
    static constexpr std::chrono::milliseconds csShortSignInInterval = 500ms;
    static constexpr std::chrono::milliseconds csQuickSignInInterval = 50ms;

    // Store operations held back by holdStoreOperations(), oldest first.
    struct HeldStoreOperation
    {
        SignInStoreReconciler::Operation op;
        QString payload;
        bool everyCopy;
        SignInStoreReconciler::Done done;
    };
    std::vector<HeldStoreOperation> mHeldStoreOperations;

    // Credential reads held back by holdStoreReads(), oldest first.
    struct HeldStoreRead
    {
        QString key;
        GMCPAuthenticator::StoreReadDone done;
    };
    std::vector<HeldStoreRead> mHeldStoreReads;

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own. Sharing the developer's
        // ~/.config/mudlet means sharing a profile list, so a second copy of
        // this test running at the same time is told the name it types is
        // already in use and never gets an enabled Connect button. Since #9712
        // the opt-in that makes setupConfig() adopt a directory is
        // $XDG_CONFIG_HOME/mudlet/profiles, not the mudlet directory alone.
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        // Intercept browser opens so an auto-opened Char.Login.URL does not launch a real browser.
        QDesktopServices::setUrlHandler(qsl("http"), this, "captureOpenedUrl");
        QDesktopServices::setUrlHandler(qsl("https"), this, "captureOpenedUrl");
        // Force CredentialManager to use its deterministic encrypted-file backend rather than the
        // system keychain, so reconnect-token storage/retrieval is synchronous and observable in tests.
        qputenv("MUDLET_TEST_MODE", "1");
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new GmcpServerStub(qApp);
        QVERIFY2(mpServer->start(), "GmcpServerStub failed to bind a loopback port");
        mPort = mpServer->serverPort();
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        mOpenedUrls.clear();
        // Start each test from a clean credential state so a reconnect token saved by an earlier test
        // cannot leak into one that expects none (which would make the client replay it instead).
        // Clearing the blocking directory here as well as in cleanup() is what makes a hard death - a CI
        // timeout, a sanitizer abort - survivable: the credential store lives under AppConfigLocation,
        // which follows XDG_CONFIG_HOME only on Linux, so on macOS and Windows it outlives this run's
        // temporary config directory, and removeCredential below cannot delete a directory.
        removeBlockingCredentialDirectory();
        CredentialManager::removeCredential(mHostname, qsl("reconnect"));
        // Where the record lives now, as well as the store a sign-in saved before it moved
        MudletApp::writeProfileData(mHostname, qsl("reconnect"), QString());
        QFile::remove(MudletApp::getMudletPath(enums::profileDataItemPath, mHostname, qsl("reconnect")));
        CredentialManager::removeCredential(mHostname, qsl("reconnect-token"));
        deleteProfileDirectory(mHostname);
    }

    void cleanup()
    {
        // A test that blocked the credential store with a directory must not leave it standing, even
        // when it failed part way through: every later test's save would be blocked too.
        removeBlockingCredentialDirectory();
        mHeldStoreOperations.clear();
        mHeldStoreReads.clear();
        delete mpServer;
        mpServer = nullptr;
        delete mpDiscovery;
        mpDiscovery = nullptr;
        delete mudlet::self();
        deleteProfileDirectory(mHostname);
    }

    // A game reads these versions to decide what it may send: Client.Media 2 placement, Char.Login 2 sign-in
    void testSupportsAdvertisesTheVersionsMudletSpeaks()
    {
        QVERIFY(connectAndNegotiate());
        QString supports;
        QVERIFY2(QTest::qWaitFor(
                         [this, &supports]() {
                             for (const QString& message : mpServer->receivedGmcp()) {
                                 if (message.startsWith(qsl("Core.Supports.Set"))) {
                                     supports = message;
                                     return true;
                                 }
                             }
                             return false;
                         },
                         5000),
                 "the client never sent Core.Supports.Set");
        QVERIFY2(supports.contains(qsl(R"("Client.Media 2")")), qPrintable(supports));
        QVERIFY2(supports.contains(qsl(R"("Char.Login 2")")), qPrintable(supports));
    }

    QStringList gmcpLinkCommands(Host* host)
    {
        QByteArray link("\x1b]8;;gmcp:IRE.Target.Set%20%22rat%22\x1b\\GMCP_LINK\x1b]8;;\x1b\\\r\n");
        host->mTelnet.loopbackTest(link);
        TMainConsole* console = host->mainConsoleView();
        int linkId = 0;
        for (int line = console->buffer.getLastLineNumber(); line >= 0 && linkId == 0; --line) {
            linkId = console->buffer.getLinkIndexAt(line, 0);
        }
        return linkId ? console->getLinkStore().getLinksConst(linkId) : QStringList();
    }

    // Prints the link and presses Return on it, the way a keyboard player activates one
    void activateGmcpLink(Host* host, QByteArray link, const int times)
    {
        host->mTelnet.loopbackTest(link);
        TMainConsole* console = host->mainConsoleView();
        for (int line = console->buffer.getLastLineNumber(); line >= 0; --line) {
            if (console->buffer.getLinkIndexAt(line, 0)) {
                host->setCaretEnabled(true);
                console->mUpperPane->setCaretPosition(line, 0);
                for (int i = 0; i < times; ++i) {
                    QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                    QApplication::sendEvent(console->mUpperPane, &activate);
                }
                host->setCaretEnabled(false);
                return;
            }
        }
    }

    void testAGmcpSelectionLinkTellsTheGameItsState()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        activateGmcpLink(host,
                         QByteArray("\x1b]8;;gmcp:Game.Pref.Set%20%7B%22pref%22%3A%22hints%22%7D?config={\"selection\":{\"group\":\"prefs\",\"value\":\"hints\",\"exclusive\":false}}\x1b\\GMCP_"
                                    "LINK\x1b]8;;\x1b\\\r\n"),
                         2);

        const QString selected = qsl(R"(Game.Pref.Set {"pref":"hints","selected":true})");
        const QString cleared = qsl(R"(Game.Pref.Set {"pref":"hints","selected":false})");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->receivedGmcp().contains(cleared);
                         },
                         3000),
                 qPrintable(mpServer->receivedGmcp().join(QChar::LineFeed)));
        QCOMPARE(mpServer->receivedGmcp().count(selected), 1);
        QVERIFY(mpServer->receivedGmcp().indexOf(selected) < mpServer->receivedGmcp().indexOf(cleared));
    }

    // Once a link has a menu its own URI is not used, so its selection has no callback to send
    void testAOneItemMenuOnAGmcpSelectionLinkSendsTheItem()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        activateGmcpLink(
                host,
                QByteArray("\x1b]8;;gmcp:Game.Base?config={\"selection\":{\"group\":\"oneItem\",\"value\":\"v\"},\"menu\":[{\"Pick\":\"gmcp:Game.Chosen\"}]}\x1b\\GMCP_LINK\x1b]8;;\x1b\\\r\n"),
                1);

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->receivedGmcp().contains(qsl("Game.Chosen"));
                         },
                         3000),
                 "the item was not sent");
        QTest::qWait(100);
        for (const QString& message : mpServer->receivedGmcp()) {
            QVERIFY2(!message.startsWith(qsl("Game.Base")), qPrintable(message));
        }
    }

    void testAGmcpLinkSendsOneMessageAndTypesNothing()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        const QStringList commands = gmcpLinkCommands(host);
        QCOMPARE(commands.size(), 1);

        host->mLuaInterpreter.compileAndExecuteScript(commands.first());
        const auto sent = [this]() {
            return mpServer->receivedGmcp().count(qsl("IRE.Target.Set \"rat\""));
        };
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return sent() > 0;
                         },
                         3000),
                 "the message never reached the game");
        QTest::qWait(100);
        QCOMPARE(sent(), 1);
        QVERIFY2(!mpServer->receivedText().contains("IRE.Target"), "the message was typed at the game");
    }

    // Runs the link's command as a script could, not as a click: with GMCP off the message has nowhere to go, and it
    // must not be typed at the game instead. gmcpCannotSend() stops a click before this; see the next two tests.
    void testAGmcpLinkSendsNothingWhileGmcpIsOff()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        const QStringList commands = gmcpLinkCommands(host);
        QCOMPARE(commands.size(), 1);

        host->mEnableGMCP = false;
        const int connections = mpServer->connectionCount();
        host->mTelnet.reconnect();
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return mpServer->connectionCount() > connections;
                },
                5000));
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return host->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState;
                },
                5000));
        QTest::qWait(200);
        QVERIFY(!host->mTelnet.isGMCPEnabled());
        host->mLuaInterpreter.compileAndExecuteScript(commands.first());
        QTest::qWait(200);
        QCOMPARE(mpServer->receivedGmcp().count(qsl("IRE.Target.Set \"rat\"")), 0);
        QVERIFY2(!mpServer->receivedText().contains("IRE.Target"), "the message was typed at the game");
    }

    // The game never hears of the click, so the link must not look chosen or followed, and the player is told why
    void testAGmcpLinkClickedWhileGmcpIsOffChangesNothingAndSaysWhy()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->mEnableGMCP = false;
        const int connections = mpServer->connectionCount();
        host->mTelnet.reconnect();
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return mpServer->connectionCount() > connections;
                },
                5000));
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return host->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState;
                },
                5000));
        QTest::qWait(200);
        QVERIFY(!host->mTelnet.isGMCPEnabled());

        activateGmcpLink(host,
                         QByteArray("\x1b]8;;gmcp:Game.Pref.Set%20%7B%22pref%22%3A%22hints%22%7D?config={\"selection\":{\"group\":\"offPrefs\",\"value\":\"hints\",\"exclusive\":false}}\x1b\\GMCP_"
                                    "LINK\x1b]8;;\x1b\\\r\n"),
                         1);
        TMainConsole* console = host->mainConsoleView();
        int linkId = 0;
        for (int line = console->buffer.getLastLineNumber(); line >= 0 && linkId == 0; --line) {
            linkId = console->buffer.getLinkIndexAt(line, 0);
        }
        QVERIFY(linkId);
        QVERIFY2(!console->buffer.isLinkVisited(linkId), "the link was marked followed");
        QVERIFY2(!console->getHyperlinkSelectionManager().isSelected(qsl("offPrefs"), qsl("hints")), "the link was shown as chosen");
        const auto told = [console]() {
            for (int line = console->buffer.getLastLineNumber(); line >= 0; --line) {
                if (console->buffer.lineBuffer.value(line).contains(qsl("GMCP is off for this profile"))) {
                    return true;
                }
            }
            return false;
        };
        QVERIFY2(QTest::qWaitFor(told, 3000), "the player was not told why nothing happened");
    }

    // With no connection sendGMCP() sends nothing, as with GMCP off, so a click must change nothing there either
    void testAGmcpLinkClickedWhileDisconnectedChangesNothingAndSaysWhy()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->mTelnet.disconnectIt();
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return host->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState;
                },
                5000));

        activateGmcpLink(host,
                         QByteArray("\x1b]8;;gmcp:Game.Pref.Set%20%7B%22pref%22%3A%22hints%22%7D?config={\"selection\":{\"group\":\"offlinePrefs\",\"value\":\"hints\",\"exclusive\":false}}\x1b\\GMCP_"
                                    "LINK\x1b]8;;\x1b\\\r\n"),
                         1);
        TMainConsole* console = host->mainConsoleView();
        int linkId = 0;
        for (int line = console->buffer.getLastLineNumber(); line >= 0 && linkId == 0; --line) {
            linkId = console->buffer.getLinkIndexAt(line, 0);
        }
        QVERIFY(linkId);
        QVERIFY2(!console->buffer.isLinkVisited(linkId), "the link was marked followed");
        QVERIFY2(!console->getHyperlinkSelectionManager().isSelected(qsl("offlinePrefs"), qsl("hints")), "the link was shown as chosen");
        const auto told = [console]() {
            for (int line = console->buffer.getLastLineNumber(); line >= 0; --line) {
                if (console->buffer.lineBuffer.value(line).contains(qsl("can only reach the game while connected"))) {
                    return true;
                }
            }
            return false;
        };
        QVERIFY2(QTest::qWaitFor(told, 3000), "the player was not told why nothing happened");
    }

    // ---- Char.Login.Credentials / hand-off ---------------------------------

    void testStoredCredentialsAutofillWithVersionEcho()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send Char.Login.Credentials");
        QCOMPARE(sent.value(qsl("account")).toString(), qsl("player"));
        QCOMPARE(sent.value(qsl("password")).toString(), qsl("secret"));
        QCOMPARE(sent.value(qsl("version")).toInt(), 2);
        // A real JSON boolean, not the string "true": Qt can serialise one, so the leniency the
        // standard allows for driver-limited peers is not ours to spend.
        QCOMPARE(sent.value(qsl("token_storage")), QJsonValue(true));
    }

    void testAnotherGameIsNotSentTheSavedSignIn_data()
    {
        QTest::addColumn<QString>("login");
        QTest::newRow("saved name and password") << qsl("player");
        QTest::newRow("saved token") << QString();
    }

    void testAnotherGameIsNotSentTheSavedSignIn()
    {
        QFETCH(QString, login);
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        markSignInOffered(host);
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"own-token\"}"));
        QVERIFY(waitForStoredToken(host, qsl("own-token")));
        const int connections = mpServer->connectionCount();
        host->mTelnet.reconnect();
        QVERIFY(waitForNegotiatedConnection(connections));

        host->setLogin(login);
        host->setPass(login);
        // Leaves the connection to a game that is not the profile's
        host->setPort(mPort - 1);
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\", \"oauth\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not hand off with Char.Login.Credentials");
        QVERIFY2(!sent.contains(qsl("account")) && !sent.contains(qsl("password")), qPrintable(describe(sent)));
        QCOMPARE(sent.value(qsl("token_storage")), QJsonValue(false));
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:other\", \"token\": \"other-token\"}"));
        QVERIFY2(waitForGmcpProcessed(host), "the token never reached the client");
        QVERIFY(waitForStoreSettled(host));
        QVERIFY2(waitForStoredToken(host, qsl("own-token")), "another game's token replaced the profile's own");
    }

    // GMCP is UTF-8 whatever the game's text encoding, so a Latin-1 profile must not send Latin-1
    // bytes, or a substitute for what Latin-1 cannot hold, inside the JSON
    void testCredentialsStayUtf8OnALatin1Game()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY(host->mTelnet.setEncoding(QByteArrayLiteral("ISO 8859-1"), false).first);
        host->setLogin(qsl("joão"));
        host->setPass(qsl("sécret€"));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send Char.Login.Credentials");
        QCOMPARE(sent.value(qsl("account")).toString(), qsl("joão"));
        QCOMPARE(sent.value(qsl("password")).toString(), qsl("sécret€"));
    }

    void testAbsentServerVersionEchoesVersionOne()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        mpServer->clearReceived();
        // No "version" field: the client must treat the session as version 1.
        mpServer->sendGmcp(qsl("Char.Login.Default {\"type\": [\"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send Char.Login.Credentials");
        QCOMPARE(sent.value(qsl("account")).toString(), qsl("player"));
        QCOMPARE(sent.value(qsl("version")).toInt(), 1);
        QCOMPARE(sent.value(qsl("token_storage")), QJsonValue(true));
    }

    void testStringifiedServerVersionIsUnderstood_data()
    {
        QTest::addColumn<QString>("versionLiteral");
        QTest::addColumn<int>("expectedVersion");
        QTest::addColumn<bool>("expectWarning");

        // The standard asks servers to accept a stringified version from a client, and a client should
        // cope with the same shape coming the other way: a driver with no JSON number type sends it.
        // Read as a plain int this yielded the default, so a version 2 server was answered as version 1.
        QTest::newRow("a number, as most servers send it") << qsl("2") << 2 << false;
        QTest::newRow("stringified by a driver with no number type") << qsl("\"2\"") << 2 << false;
        QTest::newRow("stringified with padding") << qsl("\" 2 \"") << 2 << false;
        QTest::newRow("newer than this client implements") << qsl("\"3\"") << 2 << false;
        // Out of spec (the version is a positive, non-zero integer) but unambiguous: the clamp answers
        // it as version 1 without comment, as it always has.
        QTest::newRow("non-positive") << qsl("\"0\"") << 1 << false;
        // Unreadable shapes all act as version 1, which changes the hand-off - a version 1 client sends
        // a bare {} with no token_storage, so a game may conclude it cannot offer "remember me". Saying
        // so is the difference between a server author finding that in a log and never finding it.
        QTest::newRow("not a number at all") << qsl("\"abc\"") << 1 << true;
        QTest::newRow("a decimal string") << qsl("\"2.0\"") << 1 << true;
        QTest::newRow("v-prefixed") << qsl("\"v2\"") << 1 << true;
        QTest::newRow("empty string") << qsl("\"\"") << 1 << true;
        QTest::newRow("a boolean") << qsl("true") << 1 << true;
        QTest::newRow("a fraction") << qsl("2.5") << 1 << true;
    }

    void testStringifiedServerVersionIsUnderstood()
    {
        QFETCH(QString, versionLiteral);
        QFETCH(int, expectedVersion);
        QFETCH(bool, expectWarning);

        ScopedWarningCounter warnings(qsl("'version' value of type"));

        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": %1, \"type\": [\"password-credentials\"]}").arg(versionLiteral));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send Char.Login.Credentials");
        QCOMPARE(sent.value(qsl("version")).toInt(), expectedVersion);
        QCOMPARE(warnings.count(), expectWarning ? 1 : 0);
    }

    void testAnAbsentNonceRequiredIsNotReportedAsMalformed()
    {
        // A conformant server simply omits nonce_required. Read through a non-const QJsonObject's
        // operator[], a missing key is INSERTED as Null rather than answering Undefined, so the guard
        // meant to stay quiet about an absent field never fired: every such server was told its value
        // was malformed, by a message that also claims the sign-in will carry no nonce.
        // Matched on the quoted key alone rather than on the sentence around it: an absence assertion
        // tied to today's wording stops asserting anything the moment the message is reworded, and the
        // bug it guards - a missing key INSERTED as Null by a non-const operator[] - would come back
        // unnoticed.
        ScopedWarningCounter warnings(qsl("'nonce_required'"));

        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not reach the sign-in hand-off");
        QCOMPARE(warnings.count(), 0);
    }

    void testAMalformedNonceRequiredIsStillReported()
    {
        // The complement of the absent case: reading through value() must not silence the diagnostic
        // for a value the server really did send in a shape the standard does not permit.
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());

        // ignoreMessage fails the test if the message never arrives, so this asserts the diagnostic.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("'nonce_required' value of type .* is not a boolean")));
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"], \"nonce_required\": \"perhaps\"}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not reach the sign-in hand-off");
    }

    void testNoCredentialsHandsOffToTheGamesSignInScreen()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not hand off with Char.Login.Credentials");
        QVERIFY2(isVersionTwoHandoff(sent), qPrintable(qsl("expected the version 2 hand-off, got %1").arg(describe(sent))));
    }

    void testVersionOneHandoffStaysABareEmptyObject()
    {
        // Keeping the bare {} on a version 1 exchange is a compatibility choice, not a protocol rule:
        // the empty hand-off is itself a version 2 addition, so no version 1 server was specified to
        // expect one. Mudlet has sent {} to such servers since before the standard, and some may have
        // been written against that, so this pins the behaviour rather than the standard.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not hand off with Char.Login.Credentials");
        QVERIFY2(sent.isEmpty(), qPrintable(qsl("a version 1 hand-off must stay the bare {} object, got %1").arg(describe(sent))));
    }

    void testDefaultWithoutAuthTypesLeavesTimerAutoLoginAlone_data()
    {
        QTest::addColumn<QString>("frame");
        // Federation 2 sends the first of these.
        QTest::newRow("no type key") << qsl("Char.Login.Default {}");
        QTest::newRow("empty type array") << qsl("Char.Login.Default {\"type\": []}");
        QTest::newRow("every type entry malformed") << qsl("Char.Login.Default {\"type\": [\"\", 5, null]}");
        QTest::newRow("unparseable payload") << qsl("Char.Login.Default {");
    }

    void testDefaultWithoutAuthTypesLeavesTimerAutoLoginAlone()
    {
        // A Char.Login.Default naming no usable method cannot be driven over GMCP, so the timer-driven
        // auto-login has to survive the frame and type the credentials itself.
        QFETCH(QString, frame);
        // mTimerLogin is already running by now - it starts when the socket connects - so this budget
        // has to cover the GMCP round trip below as well.
        ScopedAutoLoginDelays delays(1500, 200);

        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        // Without this the assertions below would also pass on a runner slow enough that the timer beat
        // the frame, which would prove nothing about how the frame was handled.
        QVERIFY2(!mpServer->receivedText().contains("player\r\n"), "the auto-login fired before the test frame was sent");

        mpServer->clearReceived();
        mpServer->sendGmcp(frame);

        // Wait for whichever comes first: the hand-off a build that drives this frame sends (which
        // arrives in milliseconds), or the name the timer types. That way a regression fails on the
        // line below rather than after the full timeout.
        const bool typedName = QTest::qWaitFor(
                [this]() {
                    return mpServer->countReceived(qsl("Char.Login.Credentials")) > 0 || mpServer->receivedText().contains("player\r\n");
                },
                8s);
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Credentials")), 0);
        QVERIFY2(typedName, "the timer auto-login did not send the character name");
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return mpServer->receivedText().contains("secret\r\n");
                         },
                         4s),
                 "the timer auto-login did not send the password");
        const QByteArray typed = mpServer->receivedText();
        QVERIFY2(typed.indexOf("player\r\n") < typed.indexOf("secret\r\n"), "the password was typed before the character name");
    }

    void testPartialCredentialsAreNotSent()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(QString()); // password missing - a partial pair must never be sent

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not respond");
        QVERIFY2(isVersionTwoHandoff(sent), qPrintable(qsl("a partial credential pair must not be autofilled, got %1").arg(describe(sent))));
    }

    void testClientDrivenOAuthFieldsIgnoredOnCleartext()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());

        mpServer->clearReceived();
        // location/client_id must be ignored on a cleartext connection, so the client
        // hands off interactively rather than starting the client-driven OAuth flow.
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"], "
                               "\"location\": \"https://example.com/.well-known/openid-configuration\", \"client_id\": \"abc\"}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not hand off");
        QVERIFY2(isVersionTwoHandoff(sent), qPrintable(qsl("client-driven OAuth fields must be ignored on cleartext, yielding a hand-off, got %1").arg(describe(sent))));
    }

    // ---- Char.Login.URL safety ---------------------------------------------

    void testAuthUrlWithUnsupportedSchemeIsRejected()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        mpServer->sendGmcp(qsl("Char.Login.URL {\"url\": \"file:///etc/passwd\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("invalid sign-in link")), "an unsupported-scheme sign-in URL should be rejected");
    }

    void testUnpromptedAuthUrlIsOfferedNotOpened()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        // On a fresh connection the user has sent no input, so the client must not
        // auto-open the browser; it offers the link to open deliberately instead.
        QVERIFY2(!host->userSentInputThisConnection(), "precondition: no user input yet");
        mpServer->sendGmcp(qsl("Char.Login.URL {\"url\": \"https://example.com/signin\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("To sign in, open this link")), "an unprompted URL should be offered as a link");
    }

    // ---- Char.Login.Token ---------------------------------------------------

    void testTokenIsPersistedAndAnnounced()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"opaque-token\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("signed in automatically next time")), "saving a reconnect token should be announced once");
        // Asserted separately rather than as one sentence, which the console wraps across lines. The page
        // name is pinned because it can silently drift away from where the "Forget saved sign-in" control
        // actually lives - which is exactly how the notice came to name the wrong page before.
        QVERIFY2(waitForConsoleContainsUnwrapped(host, qsl("Manage this under Preferences, Privacy and security.")), "the notice should name the preferences page that manages the saved sign-in");
        QVERIFY2(waitForStoredReconnect(host,
                                        [](const QJsonObject& entry) {
                                            return entry.value(qsl("account")).toString() == qsl("acct:char");
                                        }),
                 "the reconnect metadata should be persisted with the announced account");
        QVERIFY2(waitForStoredToken(host, qsl("opaque-token")), "the token should be persisted under its own key");

        // A server may mint repeatedly on one sign-in; the player only needs telling once.
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"second-token\"}"));
        QVERIFY2(waitForStoredToken(host, qsl("second-token")), "the second token should overwrite the first");
        QCOMPARE(consoleOccurrences(host, qsl("signed in automatically next time")), 1);
    }

    // No script or package may read a reconnect token from gmcp. The event still fires, so a script can tell the game sent one.
    void testATokenNeverReachesTheGmcpTable()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);
        host->mLuaInterpreter.compileAndExecuteScript(qsl("registerAnonymousEventHandler('gmcp.Char.Login.Token', function() "
                                                          "echo(next(gmcp.Char.Login.Token) == nil and 'TOKEN_UNREADABLE\\n' or 'TOKEN_READABLE\\n') end)"));
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"opaque-token\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("TOKEN_")), "the gmcp.Char.Login.Token event did not fire");
        QVERIFY2(consoleContains(host, qsl("TOKEN_UNREADABLE")), "a script could read the reconnect token from gmcp");
        QVERIFY2(waitForStoredToken(host, qsl("opaque-token")), "the token should still be stored for the next sign-in");
    }

    // A token is kept only from a game that offered Char.Login on this connection: from any other,
    // nothing would ever replay it, so keeping it - and promising an automatic sign-in - would put a
    // value of the server's choosing in the profile's store for nothing (#10963).
    void testATokenIsKeptOnlyWhenThisConnectionOfferedASignIn_data()
    {
        QTest::addColumn<QString>("offer");
        QTest::addColumn<bool>("offerOnAnEarlierConnection");

        QTest::newRow("no Char.Login.Default") << QString() << false;
        QTest::newRow("a Default naming no way to sign in") << qsl("Char.Login.Default {\"version\": 2, \"type\": []}") << false;
        QTest::newRow("an offer made on an earlier connection") << qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}") << true;
    }

    void testATokenIsKeptOnlyWhenThisConnectionOfferedASignIn()
    {
        QFETCH(QString, offer);
        QFETCH(bool, offerOnAnEarlierConnection);

        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        if (!offer.isEmpty()) {
            mpServer->sendGmcp(offer);
            QVERIFY2(waitForGmcpProcessed(host), "the offer never reached the client");
        }
        if (offerOnAnEarlierConnection) {
            const int connections = mpServer->connectionCount();
            host->mTelnet.reconnect();
            QVERIFY(waitForNegotiatedConnection(connections));
        }

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"unsolicited-token\"}"));
        QVERIFY2(waitForGmcpProcessed(host), "the token never reached the client");
        QVERIFY(waitForStoreSettled(host));

        QVERIFY2(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")).isEmpty(), "a token no sign-in on this connection asked for was kept");
        QVERIFY2(!consoleContains(host, qsl("signed in automatically next time")), "a token that will never be replayed was promised as an automatic sign-in");
    }

    // The offer already told the game token_storage: true, so a later Default naming no way to sign in
    // must not drop the token that follows - least of all a rotated one, or the stale one is replayed.
    void testATokenIsKeptAfterALaterDefaultNamingNoWayToSignIn_data()
    {
        QTest::addColumn<QString>("laterDefault");
        QTest::addColumn<QString>("earlierToken");

        QTest::newRow("no type") << qsl("Char.Login.Default {\"version\": 2}") << QString();
        QTest::newRow("an empty type") << qsl("Char.Login.Default {\"version\": 2, \"type\": []}") << QString();
        QTest::newRow("JSON that does not parse") << qsl("Char.Login.Default {\"version\": 2, \"type\": [") << QString();
        QTest::newRow("a rotated token") << qsl("Char.Login.Default {\"version\": 2}") << qsl("token-A");
    }

    void testATokenIsKeptAfterALaterDefaultNamingNoWayToSignIn()
    {
        QFETCH(QString, laterDefault);
        QFETCH(QString, earlierToken);

        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        if (!earlierToken.isEmpty()) {
            QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"secure_only\": false}"), earlierToken));
        }
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));
        if (earlierToken.isEmpty()) {
            QVERIFY2(waitForGmcpProcessed(host), "the offer never reached the client");
            mpServer->sendGmcp(laterDefault);
            QVERIFY2(waitForGmcpProcessed(host), "the later Default never reached the client");
        } else {
            // A rotation arrives while the replay is under way, which the marker waitForGmcpProcessed() sends
            // would end, so the game's messages follow the replay with nothing between them
            QJsonObject replayed;
            QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), replayed), "the earlier token was not replayed");
            QCOMPARE(replayed.value(qsl("token")).toString(), earlierToken);
            mpServer->sendGmcp(laterDefault);
        }

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"token-B\", \"secure_only\": false}"));
        QVERIFY2(waitForStoredToken(host, qsl("token-B")), "the token sent after token_storage was promised was dropped");
        QVERIFY(waitForStoreSettled(host));
    }

    // A saved name and password sign the player in ahead of a token, so the token is kept - for when
    // they are removed - but not announced: the player is signed in automatically already, and a game
    // minting on every sign-in would otherwise repeat the promise on every connection (#10963).
    void testATokenIsPromisedOnlyWhenItWillBeTheSignIn_data()
    {
        QTest::addColumn<QString>("savedPassword");
        QTest::addColumn<bool>("announced");

        QTest::newRow("a saved name and password sign in first") << qsl("secret") << false;
        QTest::newRow("a saved name alone does not") << QString() << true;
    }

    void testATokenIsPromisedOnlyWhenItWillBeTheSignIn()
    {
        QFETCH(QString, savedPassword);
        QFETCH(bool, announced);

        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("char"));
        host->setPass(savedPassword);
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));
        QVERIFY2(waitForGmcpProcessed(host), "the offer never reached the client");

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"minted-token\"}"));
        QVERIFY2(waitForStoredToken(host, qsl("minted-token")), "the token should be kept either way");
        QVERIFY(waitForStoreSettled(host));
        QCOMPARE(consoleContains(host, qsl("signed in automatically next time")), announced);
    }

    void testASavedTokenGoesToItsOwnKey()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"opaque-token\"}"));

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")) == qsl("opaque-token");
                         },
                         4s),
                 "the token should be stored under its own key, verbatim");
        const QJsonObject metadata = readStoredReconnect(host);
        QCOMPARE(metadata.value(qsl("account")).toString(), qsl("acct:char"));
        QVERIFY2(!metadata.contains(qsl("token")), "the metadata must not carry the token any more");
        QCOMPARE(metadata.value(qsl("secure_only")), QJsonValue(false));
    }

    void testATornSaveLeavesAResumeHintAndNoPromise()
    {
        // Block only the token key's file. The metadata write still lands, so what survives is a resume
        // hint - a state the read path already handles - and the player is told the save failed rather
        // than promised an automatic sign-in that could never happen.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);
        mpServer->sendGmcp(qsl("Char.Login.URL {\"url\": \"https://example.com/signin\", \"provider\": \"discord\"}"));
        QVERIFY(waitForConsoleContains(host, qsl("To sign in, open this link")));

        const QString tokenPath = reconnectCredentialPath(host->getName(), qsl("reconnect-token"));
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect-token"), qsl("seed")));
        QVERIFY2(QFileInfo::exists(tokenPath), qPrintable(qsl("the credential store no longer files entries at %1").arg(tokenPath)));
        QVERIFY(CredentialManager::removeCredential(host->getName(), qsl("reconnect-token")));
        QVERIFY(QDir().mkpath(tokenPath));

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"opaque-token\"}"));

        QVERIFY2(waitForConsoleContains(host, qsl("Could not save your sign-in")), "a torn save should be reported to the player");
        QVERIFY(waitForStoreSettled(host));
        QVERIFY2(!consoleContains(host, qsl("signed in automatically next time")), "a torn save must not promise an automatic sign-in");
        QVERIFY2(waitForStoredReconnect(host,
                                        [](const QJsonObject& entry) {
                                            return entry.value(qsl("account")).toString() == qsl("acct:char") && entry.value(qsl("provider")).toString() == qsl("discord")
                                                   && !entry.contains(qsl("token"));
                                        }),
                 "the metadata write should have landed, leaving a resume hint");
    }

    void testATokenMintedOverTlsIsAnnounced()
    {
        // The ordinary encrypted sign-in: secure_only defaults to true from the transport, and this
        // connection satisfies it, so the promise holds and is worth making. This is the case that
        // pins the transport half of worthAnnouncing - drop it and reduce the test to the cleartext
        // ones and the notice could stop appearing on TLS entirely without anything noticing.
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        markSignInOffered(host);
        QVERIFY2(host->mTelnet.currentlySecure(), "precondition: this connection is encrypted");

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"opaque-token\"}"));

        QVERIFY2(waitForStoredReconnect(host,
                                        [](const QJsonObject& entry) {
                                            return entry.value(qsl("secure_only")) == QJsonValue(true);
                                        }),
                 "a token minted over TLS should be stored as encrypted-only");
        QVERIFY2(waitForConsoleContains(host, qsl("signed in automatically next time")), "a token this connection is able to replay should be announced");
    }

    void testATokenThisTransportCannotReplayIsNotAnnounced()
    {
        // Minted in the clear but scoped by the server to an encrypted transport. Every later connect
        // on this transport refuses it (see sendReconnect), so promising an automatic sign-in would be
        // knowably false at the moment it was written. The token is still stored: the requirement may
        // be met by some future connection.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);
        QVERIFY2(!host->mTelnet.currentlySecure(), "precondition: this connection is unencrypted");

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"opaque-token\", \"secure_only\": true}"));

        QVERIFY2(waitForStoredToken(host, qsl("opaque-token")), "the token should still be stored under its own key");
        QVERIFY2(waitForStoredReconnect(host,
                                        [](const QJsonObject& entry) {
                                            return entry.value(qsl("secure_only")) == QJsonValue(true);
                                        }),
                 "the metadata should carry the requirement the server set");
        QVERIFY(waitForStoreSettled(host));
        QVERIFY2(!consoleContains(host, qsl("signed in automatically next time")), "a token this transport cannot replay must not be announced as one that will be");
    }

    void testAFailedSaveIsNotAnnouncedAsASuccess()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);

        // Block the save by putting a directory exactly where the credential file has to be written -
        // surgical, removed again by cleanup(), and behaves the same on every platform, unlike revoking
        // write permission, which is a no-op for root in a container and for an Administrator on Windows.
        // Seeding a real credential first proves the computed path is the one
        // actually in use, so a change to the storage scheme fails this test rather than quietly
        // blocking nothing and letting it pass for the wrong reason.
        // The record is the profile's own data now, so that is the write to block; the token it
        // describes still goes to the credential store, and the save fails before reaching it.
        const QString recordPath = MudletApp::getMudletPath(enums::profileDataItemPath, host->getName(), qsl("reconnect"));
        QVERIFY(MudletApp::writeProfileData(host->getName(), qsl("reconnect"), qsl("seed")).first);
        QVERIFY2(QFileInfo::exists(recordPath), qPrintable(qsl("the profile no longer files its saved sign-in at %1").arg(recordPath)));
        QVERIFY(QFile::remove(recordPath));
        QVERIFY(QDir().mkpath(recordPath));

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"opaque-token\"}"));

        QVERIFY2(waitForConsoleContains(host, qsl("Could not save your sign-in")), "a save that failed should be reported to the player");
        // Waits for the store to go idle rather than sampling straight away: the file-backed store
        // resolving inline is an implementation detail of MUDLET_TEST_MODE, and this assertion should not
        // quietly become a race if that ever changes.
        QVERIFY(waitForStoreSettled(host));
        QVERIFY2(!consoleContains(host, qsl("signed in automatically next time")), "a failed save must not also be announced as a success");
    }

    void testTokenMintedInTheClearIsReplayedInTheClear()
    {
        // Issue #10585 end to end: remember-me was unusable on a plain telnet game, because a token
        // the server had explicitly marked replayable on either transport was stored and then refused
        // on every later connection. secure_only arrives as a JSON string here because the server that
        // found this (LDMud) has no JSON boolean to send.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);
        QVERIFY2(!host->mTelnet.currentlySecure(), "precondition: this connection is unencrypted");
        host->setLogin(QString());
        host->setPass(QString());

        mpServer->sendGmcp(qsl("Char.Login.Token {\"secure_only\": \"false\", \"token\": \"opaque-token\", \"account\": \"acct:char\"}"));
        QVERIFY2(waitForStoredReconnect(host,
                                        [](const QJsonObject& entry) {
                                            return entry.value(qsl("secure_only")) == QJsonValue(false);
                                        }),
                 "the token's transport requirement should be stored in the metadata");
        QVERIFY2(waitForStoredToken(host, qsl("opaque-token")), "the token should be stored under its own key");

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "a token the server marked replayable in the clear should be replayed");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("opaque-token"));
    }

    void testAbsentSecureOnlyInheritsTheIssuingTransport_data()
    {
        QTest::addColumn<bool>("encrypted");
        QTest::newRow("minted in the clear") << false;
        QTest::newRow("minted over TLS") << true;
    }

    void testAbsentSecureOnlyInheritsTheIssuingTransport()
    {
        QFETCH(bool, encrypted);
        Host* host = connectAndNegotiate(encrypted);
        QVERIFY(host);
        markSignInOffered(host);
        QCOMPARE(host->mTelnet.currentlySecure(), encrypted);

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"opaque-token\"}"));
        QVERIFY2(waitForStoredReconnect(host,
                                        [encrypted](const QJsonObject& entry) {
                                            return entry.value(qsl("secure_only")) == QJsonValue(encrypted);
                                        }),
                 "an absent secure_only should be defaulted from the transport the token arrived on");
        QVERIFY2(waitForStoredToken(host, qsl("opaque-token")), "the token should be stored under its own key");
    }

    void testSecureOnlyIsDecodedInEveryFormTheStandardAllows_data()
    {
        QTest::addColumn<bool>("encrypted");
        QTest::newRow("minted over TLS") << true;
        QTest::newRow("minted in the clear") << false;
    }

    void testSecureOnlyIsDecodedInEveryFormTheStandardAllows()
    {
        QFETCH(bool, encrypted);

        struct Form
        {
            const char* name;
            QString literal;
            bool encrypted;
            bool secureOnly;
            bool decodable;
        };
        // Every form is minted on the transport whose inherited default is the OPPOSITE of what it
        // expects, so no form can pass unless the value was really decoded. Run them all over TLS and the
        // true-expecting forms would pass against a decoder that always returned "undecodable".
        const Form forms[] = {
                // Decodable false, minted over TLS, where an undecoded value would have inherited true:
                {"JSON false", qsl("false"), true, false, true},
                {"string false", qsl("\"false\""), true, false, true},
                {"string FALSE", qsl("\"FALSE\""), true, false, true},
                {"string zero", qsl("\"0\""), true, false, true},
                {"number zero", qsl("0"), true, false, true},
                // Decodable true, minted in the clear, where an undecoded value would have inherited false:
                {"JSON true", qsl("true"), false, true, true},
                {"string true", qsl("\"true\""), false, true, true},
                {"padded string True", qsl("\" True \""), false, true, true},
                {"number one", qsl("1"), false, true, true},
                // Undecodable is absent, never a guess: each of these must land on the transport's own
                // default, which is only demonstrated by pinning it in both directions.
                {"unrecognised string", qsl("\"maybe\""), true, true, false},
                {"null", qsl("null"), true, true, false},
                {"array", qsl("[false]"), true, true, false},
                {"out-of-range number", qsl("2"), false, false, false},
                {"fractional number", qsl("1.5"), false, false, false},
                {"object", qsl("{}"), false, false, false},
        };

        // One connection per transport rather than per form: decoding is all that differs between forms,
        // and a fresh Mudlet and profile was nearly all of what each form cost.
        Host* host = connectAndNegotiate(encrypted);
        QVERIFY(host);
        markSignInOffered(host);
        QCOMPARE(host->mTelnet.currentlySecure(), encrypted);

        int sent = 0;
        for (const auto& form : forms) {
            if (form.encrypted != encrypted) {
                continue;
            }
            // Each form starts from an empty store, as it would have on a connection of its own, and saves
            // under an account and token of its own, so what is read back below cannot be an earlier
            // form's.
            ++sent;
            const QString account = qsl("acct:form%1").arg(sent);
            const QString token = qsl("token-%1").arg(sent);
            QVERIFY(CredentialManager::removeCredential(host->getName(), qsl("reconnect")));
            QVERIFY(CredentialManager::removeCredential(host->getName(), qsl("reconnect-token")));
            if (!form.decodable) {
                // ignoreMessage fails the test if the message never arrives, so this asserts the diagnostic
                // rather than merely silencing it: a value no conformant client can read is the one thing
                // the server operator needs told, and nothing else would tell them.
                QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("'secure_only' value of type .* is not a boolean")));
            }

            mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"%1\", \"token\": \"%2\", \"secure_only\": %3}").arg(account, token, form.literal));
            QJsonObject entry;
            QVERIFY2(QTest::qWaitFor(
                             [&]() {
                                 if (host->mpAuth->mpStoreReconciler->inFlight()) {
                                     return false;
                                 }
                                 entry = readStoredReconnect(host);
                                 return entry.value(qsl("account")).toString() == account && CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")) == token;
                             },
                             4s),
                     qPrintable(qsl("%1: the token was never saved; the store holds %2").arg(QLatin1String(form.name), describe(entry))));
            QVERIFY2(entry.value(qsl("secure_only")) == QJsonValue(form.secureOnly),
                     qPrintable(qsl("%1: secure_only %2 should have been stored as %3, got %4")
                                        .arg(QLatin1String(form.name), form.literal, form.secureOnly ? qsl("true") : qsl("false"), describe(entry))));
        }
        QCOMPARE(sent, encrypted ? 8 : 7);
    }

    // ---- Char.Login.Reconnect ----------------------------------------------

    void testSavedTokenIsReplayedOnReconnect()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        // Pre-seed a saved token as if a previous sign-in had stored one.
        const QString tokenJson = qsl("{\"account\": \"acct:char\", \"token\": \"saved-token\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        QCOMPARE(sent.value(qsl("account")).toString(), qsl("acct:char"));
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("saved-token"));
        QCOMPARE(sent.value(qsl("version")).toInt(), 2);
        QCOMPARE(sent.value(qsl("token_storage")), QJsonValue(true));

        // A token arriving on a connection that signed in by replaying one is a silent rotation, not a
        // fresh opt-in, so it is saved without telling the player they will be remembered next time -
        // they already were.
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"rotated-token\"}"));
        QVERIFY2(waitForStoredToken(host, qsl("rotated-token")), "the rotated token should still be persisted");
        QVERIFY(waitForStoreSettled(host));
        QVERIFY2(!consoleContains(host, qsl("signed in automatically next time")), "a silent rotation must not be announced as a new opt-in");
    }

    void testReconnectAccountStaysUtf8OnALatin1Game()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        QVERIFY(host->mTelnet.setEncoding(QByteArrayLiteral("ISO 8859-1"), false).first);
        host->setLogin(QString());
        host->setPass(QString());
        const QString tokenJson = qsl("{\"account\": \"joão€\", \"token\": \"saved-token\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        QCOMPARE(sent.value(qsl("account")).toString(), qsl("joão€"));
    }

    void testSavedTokenIsReplayedWhenOauthIsNotAdvertised()
    {
        // The standard verifies a reconnect token ahead of the advertised methods rather than as one
        // of them, so a game offering only password-credentials can still mint one and honour it.
        // Gating the replay on oauth left such a player typing a password on every connect while the
        // token Mudlet had saved for them sat unused.
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        // Emptied so the stored-credentials rung above the token cannot answer first.
        host->setLogin(QString());
        host->setPass(QString());
        const QString tokenJson = qsl("{\"account\": \"acct:char\", \"token\": \"saved-token\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "a saved token should be replayed even when the server does not advertise oauth");
        QCOMPARE(sent.value(qsl("account")).toString(), qsl("acct:char"));
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("saved-token"));
    }

    void testTokenStoredUnderItsOwnKeyIsReplayed()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"secure_only\": true}"), qsl("split-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "a token stored under its own key should be replayed");
        QCOMPARE(sent.value(qsl("account")).toString(), qsl("acct:char"));
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("split-token"));
    }

    void testInlineTokenWinsOverTheTokenKey()
    {
        // Only a Mudlet from before the split writes an inline token, and every split-format save
        // rewrites the metadata without one - so an inline token found beside a token key means that
        // instance rotated more recently, and its token is the live one.
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        // The credential store, where a Mudlet from before the split wrote it. It stays there: the
        // record moved into the profile, but this one carries the token inside it and the profile is
        // no place for a secret.
        const QString inlineRecord = qsl("{\"account\": \"acct:char\", \"token\": \"inline-token\", \"secure_only\": true}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), inlineRecord));
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect-token"), qsl("stale-key-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay a token");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("inline-token"));

        // Reading it must not have copied it anywhere: this is the one record the move leaves alone,
        // and writing it to the profile would put an OAuth token in a plain file on disk.
        QVERIFY2(MudletApp::readProfileData(host->getName(), qsl("reconnect")).isEmpty(),
                 qPrintable(qsl("a record carrying an inline token was written to the profile: %1").arg(MudletApp::readProfileData(host->getName(), qsl("reconnect")))));
        QVERIFY2(!CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")).isEmpty(), "the inline-token record was cleared from the store it still has to be read from");
    }

    void testMetadataWithoutATokenSendsTheResumeForm()
    {
        // A metadata entry with no token key at all is a resume hint, exactly as a token-less inline
        // entry has always been.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\"}")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send the resume form");
        QCOMPARE(sent.value(qsl("provider")).toString(), qsl("discord"));
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
    }

    void testResumeAccountStaysUtf8OnALatin1Game()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY(host->mTelnet.setEncoding(QByteArrayLiteral("ISO 8859-1"), false).first);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"joão€\", \"provider\": \"discord\"}")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send the resume form");
        QCOMPARE(sent.value(qsl("account")).toString(), qsl("joão€"));
    }

    void testResumeHintIsNotSentToAServerThatDoesNotOfferOauth()
    {
        // Replaying a reconnect token is not OAuth-scoped, so that rung is deliberately ungated - but a
        // resume asks the game to restart a provider's browser sign-in, which a game offering only
        // password-credentials cannot do. Sending it there would spend the one sign-in attempt on a
        // frame the game cannot answer, after attemptReconnect() has already cancelled the login
        // timers, and tell the player a browser sign-in was resuming that never will. The hand-off is
        // what that player needs instead.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\"}")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not hand off to the game's own sign-in screen");
        // A resume carries both; the hand-off is identified by carrying neither.
        QVERIFY2(!sent.contains(qsl("provider")), "the resume form was sent to a game that never offered oauth");
        QVERIFY2(!sent.contains(qsl("account")), "a hand-off is identified by the absence of account");
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
    }

    void testASkippedResumeLeavesNoProviderOnTheNextToken()
    {
        // The stored provider is copied onto the connection so a resume can use it. Where the game
        // offers no oauth that resume is skipped, the player signs in another way, and a token minted
        // by that sign-in must not be filed under a provider this connection never used: a later
        // connection to a game that does offer oauth would then resume a browser sign-in the player
        // never chose.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\"}")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not hand off to the game's own sign-in screen");

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:other\", \"token\": \"password-earned\"}"));
        QVERIFY2(waitForStoredToken(host, qsl("password-earned")), "the token from the hand-off sign-in should be persisted");
        const QJsonObject stored = readStoredReconnect(host);
        QCOMPARE(stored.value(qsl("account")).toString(), qsl("acct:other"));
        QVERIFY2(stored.value(qsl("provider")).toString().isEmpty(), "a provider the skipped resume never used was filed with the new token");
    }

    void testAGameThatNeverAnswersAReconnectStillHandsOff()
    {
        // The token replay is deliberately ungated, so it now reaches games that never implemented
        // Char.Login.Reconnect - and a profile's stored entry is not bound to a server, so it can also
        // reach a game that never issued it. Such a game drops the frame and says nothing. Since
        // attemptReconnect() cancels the auto-login timers before replaying, nothing else is coming:
        // without a deadline the player watches a sign-in that never happens and is told nothing.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        host->mpAuth->mReconnectResultTimeout = 250ms;
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"secure_only\": false}"), qsl("ignored-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));
        QJsonObject replay;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), replay), "the saved token should still be replayed");

        // The game answers nothing at all.
        QJsonObject handoff;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), handoff), "the sign-in never fell through to the hand-off");
    }

    void testReconnectAcceptedAsTheIntegerOneKeepsTheToken_data()
    {
        QTest::addColumn<QString>("successLiteral");
        // Issue #10622: the standard declares success boolean and permits all three encodings. Reading
        // only a JSON true or the string "true" made an integer 1 a failure - and a failed reconnect
        // runs the recovery, which tells the player their sign-in expired and deletes a token the
        // server had just accepted. The drivers that send 1 are the ones with no JSON boolean, which is
        // the same limitation that motivated secure_only's string form.
        QTest::newRow("integer one") << qsl("1");
        QTest::newRow("string one") << qsl("\"1\"");
        QTest::newRow("string TRUE") << qsl("\"TRUE\"");
        QTest::newRow("JSON true") << qsl("true");
    }

    void testReconnectAcceptedAsTheIntegerOneKeepsTheToken()
    {
        QFETCH(QString, successLiteral);
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"secure_only\": true}"), qsl("saved-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": %1}").arg(successLiteral));
        QVERIFY2(waitForGmcpProcessed(host), "the result never reached the client");

        // A rejection latches synchronously, before the recovery's read that ends in the expiry notice,
        // so checking the latch once the result has been handled needs no wait for that notice.
        QVERIFY2(!host->mpAuth->mReconnectRejected, "an accepted reconnect must not be treated as a rejection");
        QVERIFY2(!consoleContains(host, qsl("saved sign-in has expired")), "an accepted reconnect must not be reported as expired");
        QVERIFY2(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")) == qsl("saved-token"), "an accepted reconnect must not destroy the token the server just accepted");
    }

    void testSuccessIsDecodedOnTheOrdinarySignInPath_data()
    {
        QTest::addColumn<QString>("successLiteral");
        // The #10622 fix routes success through decodeWireBool for every Char.Login.Result, not only the
        // one answering a reconnect - but only the reconnect branch was covered. On this branch a
        // success read as failure is worse than losing a token: Mudlet tells a player whose sign-in the
        // server just accepted that their login details are wrong, and calls setDontReconnect() so the
        // session will not come back on its own.
        QTest::newRow("integer one") << qsl("1");
        QTest::newRow("string one") << qsl("\"1\"");
        QTest::newRow("string TRUE") << qsl("\"TRUE\"");
        QTest::newRow("JSON true") << qsl("true");
    }

    void testSuccessIsDecodedOnTheOrdinarySignInPath()
    {
        QFETCH(QString, successLiteral);
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));
        QJsonObject sent;
        // No saved sign-in was seeded and no Char.Login.Reconnect went out, so the result below answers
        // this credentials send - the branch of handleAuthResult that the reconnect tests never reach.
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send its stored credentials");
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);

        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": %1}").arg(successLiteral));
        // A failed login is reported while its result is being handled, so there is nothing to wait for
        // once a later frame has been.
        QVERIFY2(waitForGmcpProcessed(host), "the result never reached the client");
        QVERIFY2(!consoleContains(host, qsl("Could not log in to the game")), "an accepted sign-in must not be reported as a failed login");
    }

    void testSavedTokenIsNotReplayedOverCleartext()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY2(!host->mTelnet.currentlySecure(), "precondition: this connection is unencrypted");
        host->setLogin(QString());
        host->setPass(QString());
        const QString tokenJson = qsl("{\"account\": \"acct:char\", \"token\": \"saved-token\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "the sign-in should fall back to the interactive hand-off");
        QVERIFY2(isVersionTwoHandoff(sent), qPrintable(qsl("the fall-back must be the hand-off, got %1").arg(describe(sent))));
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
        QVERIFY2(waitForConsoleContains(host, qsl("not encrypted")), "the user should be told why their saved sign-in was not used");
        QVERIFY2(!CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")).isEmpty(), "refusing to send the token must not destroy it");

        // Nothing awaits a reconnect result, so an ordinary failed sign-in must not be mistaken for a
        // rejected token - that would rewrite or delete the stored entry the player still needs.
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Invalid credentials\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("Could not log in to the game")), "a failed interactive sign-in should be reported as one");
        QVERIFY2(!CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")).isEmpty(), "the stored sign-in must survive an unrelated login failure");
    }

    void testStoredTransportRequirementGatesReplay_data()
    {
        QTest::addColumn<QString>("entry");
        QTest::addColumn<bool>("replayed");
        QTest::newRow("replayable in the clear") << qsl("{\"account\": \"acct:char\", \"token\": \"saved-token\", \"secure_only\": false}") << true;
        QTest::newRow("encrypted only") << qsl("{\"account\": \"acct:char\", \"token\": \"saved-token\", \"secure_only\": true}") << false;
        // Written by a Mudlet from before the requirement was stored: keep the strict reading, so
        // upgrading never widens the exposure of a token already on disk. It gains the field on the
        // next rotation.
        QTest::newRow("no requirement stored") << qsl("{\"account\": \"acct:char\", \"token\": \"saved-token\"}") << false;
    }

    void testStoredTransportRequirementGatesReplay()
    {
        QFETCH(QString, entry);
        QFETCH(bool, replayed);
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY2(!host->mTelnet.currentlySecure(), "precondition: this connection is unencrypted");
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), entry));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        if (replayed) {
            QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "a token this transport is allowed to carry should have been replayed");
            QCOMPARE(sent.value(qsl("token")).toString(), qsl("saved-token"));
            return;
        }
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "a token this transport may not carry should fall through to the hand-off");
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
        QVERIFY2(waitForConsoleContains(host, qsl("not encrypted")), "the user should be told why their saved sign-in was not used");
        QVERIFY2(!CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")).isEmpty(), "a token refused on this transport must not be destroyed");
    }

    void testCleartextTokenFallsBackToProviderResume()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        const QString tokenJson = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"saved-token\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send the resume form");
        QCOMPARE(sent.value(qsl("provider")).toString(), qsl("discord"));
        QVERIFY2(!sent.contains(qsl("token")), "the resume form must not carry the token");
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
    }

    void testARejectedTokenOnAPasswordOnlyGameHandsOffRatherThanResumes()
    {
        // The whole cycle a rejection puts the connection through, on the kind of game this PR newly
        // sends tokens to. The rejection keeps {account, provider} as a resume hint, and the next
        // sign-in attempt reads it with the token rung disabled - so the provider is present, a token
        // is not, and the only thing standing between the player and a resume frame the game cannot
        // answer is the oauth gate.
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("dead-token")));

        const int firstConnection = mpServer->connectionCount();
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));
        QJsonObject replay;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), replay), "the saved token should be replayed");

        // The rejection rewrites the entry as a resume hint and reconnects to sign in cleanly.
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->connectionCount() > firstConnection && mpServer->gmcpEnabled();
                         },
                         8s),
                 "client did not reconnect and renegotiate GMCP after the rejection");
        QVERIFY2(waitForStoredReconnect(host,
                                        [](const QJsonObject& entry) {
                                            return entry.value(qsl("provider")).toString() == qsl("discord") && !entry.contains(qsl("token"));
                                        }),
                 "the rejection should leave an {account, provider} resume hint behind");

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not hand off to the game's own sign-in screen");
        QVERIFY2(!sent.contains(qsl("provider")), "the resume form was sent to a game that never offered oauth");
        QVERIFY2(!sent.contains(qsl("account")), "a hand-off is identified by the absence of account");
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
    }

    void testRejectedReconnectTokenIsDiscarded()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        // No provider in the entry: with nothing to resume, rejection removes the entry entirely.
        const QString tokenJson = qsl("{\"account\": \"acct:char\", \"token\": \"stale-token\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        // The server rejects the reconnect; the client must discard the token and say so.
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("saved sign-in has expired")), "a rejected reconnect should be reported");
        QVERIFY2(waitForNoStoredReconnect(host), "a rejected token with no resume hint should be removed from storage");
    }

    // A removal the client makes on its own - here, the token the game just rejected - is one the game
    // can set off as often as it likes, so it stays where the storage preference files the sign-in;
    // only the player's own forget reaches past it, to the keychain copy an earlier preference left.
    // The standard bounds a client's store work by the player's actions, never by the frames a server
    // sends, and has the local forget clear all of it.
    void testOnlyTheForgetReachesPastWhereThePreferenceKeepsTheSignIn()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"token\": \"stale-token\"}")));
        holdStoreOperations(host);

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        // Token then metadata: with no provider to resume, the whole entry goes
        for (int step = 0; step < 2; ++step) {
            QVERIFY2(waitForHeldStoreOperations(1), "the rejected token was never dropped");
            QVERIFY2(!mHeldStoreOperations.front().everyCopy,
                     qPrintable(qsl("dropping a rejected token reached past the preferred store at %1").arg(QVariant::fromValue(mHeldStoreOperations.front().op).toString())));
            releaseHeldStoreOperation(host);
        }

        bool reported = false;
        host->mpAuth->forgetSavedSignIn([&](bool) {
            reported = true;
        });
        for (int step = 0; step < 2; ++step) {
            QVERIFY2(waitForHeldStoreOperations(1), "the forget never reached the store");
            QVERIFY2(mHeldStoreOperations.front().everyCopy,
                     qPrintable(qsl("the forget left a copy where the preference no longer looks at %1").arg(QVariant::fromValue(mHeldStoreOperations.front().op).toString())));
            releaseHeldStoreOperation(host);
        }
        QVERIFY(reported);
    }

    void testRejectedReconnectKeepsResumeHint()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        // Provider present: rejection must drop only the token, keeping {account, provider} so the
        // next sign-in can resume the same provider without a menu.
        const QString tokenJson = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"stale-token\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("saved sign-in has expired")), "a rejected reconnect should be reported");
        QVERIFY2(waitForStoredReconnect(host,
                                        [](const QJsonObject& entry) {
                                            return entry.value(qsl("account")).toString() == qsl("acct:char") && entry.value(qsl("provider")).toString() == qsl("discord")
                                                   && !entry.contains(qsl("token"));
                                        }),
                 "rejection should rewrite the entry as an {account, provider} resume hint with no leftover token");
    }

    void testDroppingADeadTokenRemovesTheTokenKey()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": true}"), qsl("dead-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")).isEmpty();
                         },
                         4s),
                 "a dead token must not survive under its own key");
        QVERIFY2(waitForStoredReconnect(host,
                                        [](const QJsonObject& entry) {
                                            return entry.value(qsl("provider")).toString() == qsl("discord") && !entry.contains(qsl("token"));
                                        }),
                 "the resume hint should remain");
    }

    void testForgettingTheSavedSignInRemovesBothKeys()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("forget-me")));

        bool reported = false;
        bool removed = false;
        host->mpAuth->forgetSavedSignIn([&](bool success) {
            reported = true;
            removed = success;
        });

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return reported;
                         },
                         4s),
                 "forgetSavedSignIn never reported an outcome");
        QVERIFY2(removed, "forgetting a saved sign-in should report success");
        QVERIFY2(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")).isEmpty(), "the token key should be gone");
        QVERIFY2(MudletApp::readProfileData(host->getName(), qsl("reconnect")).isEmpty(), "the metadata key should be gone");
        QVERIFY2(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")).isEmpty(),
                 "a copy the credential store held from before the record moved survived the forget, and the next connect would move it back");
    }

    // A record saved before it moved into the profile is still in the credential store, and
    // forgetting has to reach it: left there, the next connect reads it, writes it to the profile,
    // and offers the player the sign-in they just discarded.
    void testForgettingClearsTheCopyTheStoreStillHolds()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\"}")));
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect-token"), qsl("forget-me")));

        bool reported = false;
        bool removed = false;
        host->mpAuth->forgetSavedSignIn([&](bool success) {
            reported = true;
            removed = success;
        });

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return reported;
                         },
                         4s),
                 "forgetSavedSignIn never reported an outcome");
        QVERIFY2(removed, "forgetting a saved sign-in should report success");
        QVERIFY2(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")).isEmpty(), "the record the store held was left behind");
        QVERIFY2(MudletApp::readProfileData(host->getName(), qsl("reconnect")).isEmpty(), "the forget put the record into the profile instead of removing it");
    }

    // A forget that cannot clear the store's copy has not forgotten anything: the next connect
    // reads that copy, writes it to the profile and offers the sign-in again. Reporting success
    // there tells the player it is gone while Mudlet is about to bring it back.
    void testForgettingSaysSoWhenTheStoresCopyCannotBeCleared()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\"}")));
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect-token"), qsl("forget-me")));

        // A directory where the store files that entry, so removing it fails - the same trick the
        // blocked-write cases use, and cleanup() clears it
        const QString storedRecordPath = reconnectCredentialPath(host->getName(), qsl("reconnect"));
        QVERIFY(QFile::remove(storedRecordPath));
        QVERIFY(QDir().mkpath(storedRecordPath));

        bool reported = false;
        bool removed = true;
        host->mpAuth->forgetSavedSignIn([&](bool success) {
            reported = true;
            removed = success;
        });

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return reported;
                         },
                         4s),
                 "forgetSavedSignIn never reported an outcome");
        QVERIFY2(!removed, "a forget that left the store's copy behind was reported as done, and the next connect would offer the sign-in again");
    }

    // The one-time move: a record saved before this lived in the profile is read from the store
    // once, written where it belongs, and cleared from the store so no later read asks for it - on
    // macOS, so no later read prompts for it.
    void testARecordSavedInTheStoreMovesIntoTheProfile()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        const QString record = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), record));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "the record in the store was not read at all");

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return !MudletApp::readProfileData(host->getName(), qsl("reconnect")).isEmpty();
                         },
                         4s),
                 "the record was read from the store but never written to the profile");
        QCOMPARE(QJsonDocument::fromJson(MudletApp::readProfileData(host->getName(), qsl("reconnect")).toUtf8()).object().value(qsl("provider")).toString(), qsl("discord"));
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")).isEmpty();
                         },
                         4s),
                 "the store's copy was left behind, so every later read still asks the store for it");
    }

    // A record from before the token had a key of its own carries the token inside it, so a read
    // leaves it in the store. Once that token is dead, rewriting only the profile would leave it live
    // there for an older Mudlet sharing the store to replay - so the save overwrites that record too
    // (raised in review of #11033).
    void testDroppingAnInlineTokenAlsoClearsItFromTheStore()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"token-A\"}")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("saved sign-in has expired")), "a rejected reconnect should be reported");

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             const QJsonObject record = QJsonDocument::fromJson(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")).toUtf8()).object();
                             return record.value(qsl("provider")).toString() == qsl("discord") && !record.contains(qsl("token"));
                         },
                         4s),
                 qPrintable(qsl("the dead token is still in the store's record: %1").arg(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")))));
        QVERIFY2(!MudletApp::readProfileData(host->getName(), qsl("reconnect")).contains(qsl("token")), "a token was written into the profile");
    }

    // A record that will not parse cannot be proved to hold no token - a truncated one may be cut
    // off inside it - so it is not moved into a plain profile file (raised in review of #11033).
    void testAnUnreadableRecordStaysInTheStore()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        const QString truncated = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"trunc");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), truncated));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "the connection was never handed a way to sign in");

        QVERIFY2(MudletApp::readProfileData(host->getName(), qsl("reconnect")).isEmpty(), "a record that does not parse was moved into the profile");
        QCOMPARE(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")), truncated);
    }

    // When the profile cannot take the record, the store keeps it: clearing the store's copy anyway
    // would leave the sign-in in neither place (raised in review of #11033).
    void testARecordTheProfileCannotTakeStaysInTheStore()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        const QString record = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), record));
        // A directory where the record's file would go; removeBlockingCredentialDirectory() clears it
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileDataItemPath, host->getName(), qsl("reconnect"))));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "the record in the store was not read at all");

        // Long enough for the store's copy to be removed, were it going to be
        QTest::qWait(1s);
        QCOMPARE(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect")), record);
    }

    void testForgettingBeatsARotationOfTheReplayedToken()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": true}"), qsl("replayed-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        bool reported = false;
        bool removed = false;
        host->mpAuth->forgetSavedSignIn([&](bool success) {
            reported = true;
            removed = success;
        });
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return reported;
                         },
                         4s),
                 "forgetSavedSignIn never reported an outcome");
        QVERIFY2(removed, "forgetting a saved sign-in should report success");

        // The server rotates the token the player has just discarded. Storing the replacement would put
        // the sign-in straight back under a fresh value, with nothing on screen to say so.
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"rotated-after-forget\"}"));
        // The marker is sent last because it is not inert: it ends the replay this rotation belongs to.
        QVERIFY2(waitForGmcpProcessed(host), "the rotation never reached the client");
        QVERIFY(waitForStoreSettled(host));
        QVERIFY2(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")) != qsl("rotated-after-forget"), "a rotation of a forgotten token must not be stored");
        QVERIFY2(MudletApp::readProfileData(host->getName(), qsl("reconnect")).isEmpty(), "the forgotten metadata must not come back with the rotation");
    }

    void testForgettingBeatsARejectedTokensResumeHint()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": true}"), qsl("stale-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        bool reported = false;
        bool removed = false;
        host->mpAuth->forgetSavedSignIn([&](bool success) {
            reported = true;
            removed = success;
        });
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return reported;
                         },
                         4s),
                 "forgetSavedSignIn never reported an outcome");
        QVERIFY2(removed, "forgetting a saved sign-in should report success");

        // Only now does the server answer the reconnect, rejecting it. The recovery normally rewrites
        // the entry as an {account, provider} resume hint from the account and provider it captured
        // before its read - which would restore, after the removal, the very entry preferences keys
        // "Forget saved sign-in" on.
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("saved sign-in has expired")), "a rejected reconnect should still be reported after a forget");
        // The recovery decides whether to write the hint before it posts that notice.
        QVERIFY(waitForStoreSettled(host));
        QVERIFY2(readStoredReconnect(host).isEmpty(), "a rejection recovery must not write a resume hint back over a sign-in the player forgot");
    }

    void testASignInAfterAForgetIsStoredAgain()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": true}"), qsl("replayed-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        bool reported = false;
        bool removed = false;
        host->mpAuth->forgetSavedSignIn([&](bool success) {
            reported = true;
            removed = success;
        });
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return reported;
                         },
                         4s),
                 "forgetSavedSignIn never reported an outcome");
        QVERIFY2(removed, "forgetting a saved sign-in should report success");

        // The forget has to stop a rotation of the token it discarded, but no more than that. Here the
        // game starts a fresh browser sign-in on this same connection - no Char.Login.Default, so
        // nothing resets the per-connection state - and the token that sign-in earns is the player's
        // new choice to be remembered, not a rotation of the one they threw away.
        mpServer->sendGmcp(qsl("Char.Login.URL {\"url\": \"https://example.com/signin-after-forget\", \"provider\": \"discord\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("To sign in, open this link")), "the game's fresh sign-in link should reach the player");

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:new\", \"token\": \"earned-after-forget\"}"));
        QVERIFY2(waitForStoredToken(host, qsl("earned-after-forget")), "a token earned after a forget is a new sign-in, not a rotation of the forgotten one");
        QVERIFY2(waitForConsoleContainsUnwrapped(host, qsl("You'll be signed in automatically next time")), "the new sign-in is a first-time save for this connection and should be announced");
    }

    void testAFailedTokenRemovalKeepsTheWholeEntry()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("forget-me")));

        // Block the token key's own file so its removal cannot succeed. Removing the metadata anyway
        // would strand the token: preferences only offers "Forget saved sign-in" when the metadata key
        // exists, so the entry has to survive whole for the player to be able to try again.
        const QString tokenPath = reconnectCredentialPath(host->getName(), qsl("reconnect-token"));
        QVERIFY2(QFileInfo::exists(tokenPath), qPrintable(qsl("the credential store no longer files entries at %1").arg(tokenPath)));
        QVERIFY(CredentialManager::removeCredential(host->getName(), qsl("reconnect-token")));
        QVERIFY(QDir().mkpath(tokenPath));

        bool reported = false;
        bool removed = true;
        host->mpAuth->forgetSavedSignIn([&](bool success) {
            reported = true;
            removed = success;
        });

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return reported;
                         },
                         4s),
                 "forgetSavedSignIn never reported an outcome");
        QVERIFY2(!removed, "a failed token removal must not be reported as a success");
        QVERIFY2(!MudletApp::readProfileData(host->getName(), qsl("reconnect")).isEmpty(),
                 "the metadata must survive a failed token removal, or preferences can never offer to remove the token again");
    }

    void testResumeSentWhenTokenAbsentButProviderRemembered()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        // A resume hint left behind by an earlier rejection: no token, provider remembered.
        const QString hintJson = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), hintJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send the resume form");
        QCOMPARE(sent.value(qsl("account")).toString(), qsl("acct:char"));
        QCOMPARE(sent.value(qsl("provider")).toString(), qsl("discord"));
        QVERIFY2(!sent.contains(qsl("password")), "the resume form must not carry a password");
        QCOMPARE(sent.value(qsl("version")).toInt(), 2);
        QCOMPARE(sent.value(qsl("token_storage")), QJsonValue(true));
    }

    void testProviderFromUrlIsPersistedWithToken()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);
        // The provider named on Char.Login.URL must be remembered and stored with the token that
        // follows, so a later connection can resume this provider's sign-in.
        mpServer->sendGmcp(qsl("Char.Login.URL {\"url\": \"https://example.com/signin\", \"provider\": \"discord\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("To sign in, open this link")), "the unprompted URL should be offered as a link");
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"opaque-token\"}"));
        QVERIFY2(waitForStoredReconnect(host,
                                        [](const QJsonObject& entry) {
                                            return entry.value(qsl("account")).toString() == qsl("acct:char") && entry.value(qsl("provider")).toString() == qsl("discord");
                                        }),
                 "the metadata should be persisted together with the provider learned from Char.Login.URL");
        QVERIFY2(waitForStoredToken(host, qsl("opaque-token")), "the token should be persisted under its own key");
    }

    void testRotatedTokenIsReplayedNotDiscarded()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        const QString tokenJson = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"token-A\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("token-A"));

        // Another running instance sharing this profile's store rotates the (single-use) token while
        // ours is in flight; our replay of token-A is therefore rejected.
        const QString rotatedJson = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"token-B\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), rotatedJson));
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));

        // The client must notice the store changed and replay the fresh token instead of destroying it.
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the rotated token");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("token-B"));
        const QJsonObject stored = readStoredReconnectFromStore(host);
        QCOMPARE(stored.value(qsl("token")).toString(), qsl("token-B"));
        QCOMPARE(stored.value(qsl("provider")).toString(), qsl("discord"));
        QCOMPARE(stored.value(qsl("account")).toString(), qsl("acct:char"));

        // Reject token-B too. The one-shot retriedRotatedToken guard allows at most one rotation retry
        // per connection, so this second rejection must NOT trigger a third Char.Login.Reconnect - the
        // token is dropped (rewritten to a resume hint) and the client re-signs-in instead.
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("saved sign-in has expired")), "the second rejection should be reported, not retried");
        QTest::qWait(300ms);
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
    }

    void testRotatedTokenIsReplayedInTheClearWhenTheServerAllowsIt()
    {
        // The rotation path reads the stored requirement for itself. On a plain-telnet game that mints
        // replayable-in-the-clear tokens - the configuration issue #10585 was reported from - a second
        // Mudlet instance sharing the store rotates the single-use token, and the retry has to honour
        // that stored false rather than refuse on transport grounds.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY2(!host->mTelnet.currentlySecure(), "precondition: this connection is unencrypted");
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"token\": \"token-A\", \"secure_only\": false}")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("token-A"));

        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"token-B\", \"secure_only\": false}")));
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));

        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "the rotated token should be replayed on a transport its requirement allows");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("token-B"));
    }

    void testRotationIsDetectedWhenTheRotatedTokenIsUnderItsOwnKey()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": true}"), qsl("token-A")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("token-A"));

        // Another instance sharing the store rotates the single-use token, in split format.
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": true}"), qsl("token-B")));
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));

        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "the rotated token under its own key should be replayed, not discarded");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("token-B"));
    }

    void testRotatedTokenRefusedOnTransportGroundsIsLeftAlone_data()
    {
        QTest::addColumn<QString>("rotatedEntry");
        QTest::newRow("explicitly encrypted-only") << qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"token-B\", \"secure_only\": true}");
        // An instance running an older Mudlet shares the store and writes no requirement at all. The
        // rotation path has to read that strictly for itself, exactly as readStoredSignIn does.
        QTest::newRow("written by a Mudlet that stored no requirement") << qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"token-B\"}");
    }

    void testRotatedTokenRefusedOnTransportGroundsIsLeftAlone()
    {
        QFETCH(QString, rotatedEntry);
        // The mirror of the case above: the other instance's fresh token requires encryption that this
        // connection does not have. It must not be replayed, and - because it is another instance's live
        // token, not a dead one - must not be destroyed either.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY2(!host->mTelnet.currentlySecure(), "precondition: this connection is unencrypted");
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"token\": \"token-A\", \"secure_only\": false}")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("token-A"));

        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), rotatedEntry));
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));

        QVERIFY2(waitForConsoleContains(host, qsl("not encrypted")), "the user should be told why the rotated token was not used");
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
        QCOMPARE(readStoredReconnectFromStore(host).value(qsl("token")).toString(), qsl("token-B"));
    }

    void testRotationReplayClearsTheRejectionLatch()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->mpAuth->mSignInAttemptInterval = csQuickSignInInterval;
        host->setLogin(QString());
        host->setPass(QString());
        const QString tokenJson = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"token-A\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("token-A"));

        // Another instance rotates the token, so our replay of token-A is rejected and the client replays
        // the fresh token-B rather than discarding it.
        const QString rotatedJson = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"token-B\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), rotatedJson));
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the rotated token");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("token-B"));

        // Replaying a rotated token is an ordinary sign-in, not a recovery from a dead one, so the
        // rejection latch must have been released again: a following Char.Login.Default may replay the
        // stored token. Were the latch left set, this would come back as the token-less resume form and
        // the player would face a browser sign-in despite holding a good token.
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "the rejection latch leaked past the rotation replay");
        QCOMPARE(sent.value(qsl("token")).toString(), qsl("token-B"));
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Credentials")), 0);
    }

    void testCorruptStoredEntryFallsThroughToHandoff()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        // A corrupt (non-JSON) reconnect entry must not stall the sign-in: the client cannot read a
        // token or provider from it, so it falls through to the interactive hand-off.
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("this is not valid json {")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "a corrupt stored entry should fall through to the hand-off");
        QVERIFY2(isVersionTwoHandoff(sent), qPrintable(qsl("the fall-through must be the hand-off, not a reconnect or a partial replay, got %1").arg(describe(sent))));
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
    }

    // ---- Version negotiation clamp -----------------------------------------

    void testTooHighServerVersionIsClampedToTwo()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        mpServer->clearReceived();
        // A server claiming a version above what this client implements must be clamped to 2, not echoed
        // verbatim - the client must never claim to speak a version it does not implement.
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 5, \"type\": [\"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send credentials");
        QCOMPARE(sent.value(qsl("version")).toInt(), 2);
    }

    void testNonPositiveServerVersionIsTreatedAsOne()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 0, \"type\": [\"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send credentials");
        QCOMPARE(sent.value(qsl("version")).toInt(), 1);
    }

    // ---- Precedence: stored credentials outrank a saved token --------------

    void testStoredCredentialsOutrankSavedToken()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        // Both a saved reconnect token AND stored character name/password are present. The player's
        // typed credentials name the exact character, so they must win: the client sends
        // Char.Login.Credentials and never replays the token.
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));
        const QString tokenJson = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"saved-token\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not autofill stored credentials");
        QCOMPARE(sent.value(qsl("account")).toString(), qsl("player"));
        QCOMPARE(sent.value(qsl("password")).toString(), qsl("secret"));
        QTest::qWait(300ms);
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
    }

    // ---- Char.Login.URL positive auto-open ---------------------------------

    void testPromptedAuthUrlIsAutoOpened()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        // Simulate the player having acted on the game's sign-in screen this connection; an unsolicited
        // Char.Login.URL is then a consequence of their input and must be auto-opened in the browser.
        host->setUserSentInputThisConnection(true);
        mOpenedUrls.clear();
        mpServer->sendGmcp(qsl("Char.Login.URL {\"url\": \"https://example.com/signin\", \"provider\": \"discord\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("Opening your browser to sign in with Discord")), "a prompted URL should be auto-opened with a provider-labelled handoff");
        QCOMPARE(mOpenedUrls, QList<QUrl>{QUrl(qsl("https://example.com/signin"))});
    }

    void testRepeatedAuthUrlsOpenOneBrowserPerUserAction()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setUserSentInputThisConnection(true);
        mOpenedUrls.clear();

        for (int i = 1; i <= 5; ++i) {
            mpServer->sendGmcp(qsl("Char.Login.URL {\"url\": \"https://example.com/signin%1\"}").arg(i));
        }
        // GMCP frames are handled in order, so a reply to this one proves all five were processed.
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not work through the pushed sign-in addresses");
        QCOMPARE(mOpenedUrls, QList<QUrl>{QUrl(qsl("https://example.com/signin1"))});

        // A further player action re-arms it: a rate limit, not a one-per-connection cap.
        host->setUserSentInputThisConnection(true);
        mpServer->sendGmcp(qsl("Char.Login.URL {\"url\": \"https://example.com/signin6\"}"));
        QTRY_COMPARE(mOpenedUrls.size(), 2);
        QCOMPARE(mOpenedUrls.at(1), QUrl(qsl("https://example.com/signin6")));
    }

    // ---- Post-rejection loop guard (allowToken == false) -------------------

    void testReconnectAfterRejectionDoesNotReplayToken()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        const QString tokenJson = qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"stale-token\"}");
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), tokenJson));

        const int firstConnection = mpServer->connectionCount();
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        // Reject the token. The client rewrites the entry to a resume hint and reconnects. On that
        // follow-on connection the mReconnectRejected latch makes readStoredSignIn(false) run - it must
        // NOT replay a token (even though the async rewrite may not have landed yet), or a rejected
        // reconnect could loop. It sends the resume form instead.
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->connectionCount() > firstConnection && mpServer->gmcpEnabled();
                         },
                         8s),
                 "client did not reconnect and renegotiate GMCP after the rejection");

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "the post-rejection connection should send the resume form");
        QCOMPARE(sent.value(qsl("provider")).toString(), qsl("discord"));
        QVERIFY2(!sent.contains(qsl("password")), "the resume form carries no password");
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
    }

    // NOTE: the superseded-callback (mAuthAttemptGeneration) path in readStoredSignIn and
    // retryOrDropRejectedToken - taken when a newer Char.Login.Default arrives before the reconnect-token
    // keychain read resolves - is intentionally NOT covered here. It is not deterministically testable
    // with the current harness: in test/portable mode CredentialManager reads credentials synchronously
    // and inline (see CredentialManager::retrievePassword), so a read always completes before any
    // superseding Char.Login.Default can arrive, and the race never occurs. Exercising it would require an
    // injectable, genuinely-asynchronous credential manager.
    //
    // Worth the seam if anyone revisits this: in readStoredSignIn the path is a bare early return, but in
    // retryOrDropRejectedToken it decides whether to rewrite the stored entry and whether to re-arm
    // mReconnectRejected. Getting either wrong loses a player's freshly saved token or lets a rejected one
    // be replayed, and neither failure is reachable by hand.

    // ---- Client-driven OAuth (Char.Login.AuthCode) -------------------------

    void testClientDrivenOAuthOpensOneBrowserPerConnection()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->mpAuth->mSignInAttemptInterval = csQuickSignInInterval;
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY2(!host->userSentInputThisConnection(), "precondition: no user input yet");
        startDiscoveryServer();
        mOpenedUrls.clear();

        // Connecting is itself the request, so the first offer opens the browser with nothing typed.
        mpServer->sendGmcp(clientDrivenDefault());
        QTRY_COMPARE(mOpenedUrls.size(), 1);

        for (int i = 0; i < 4; ++i) {
            mpServer->sendGmcp(clientDrivenDefault());
        }
        QVERIFY2(waitForConsoleContains(host, qsl("To sign in, open this link")), "a re-offered client-driven sign-in should be offered as a link");
        QCOMPARE(mOpenedUrls.size(), 1);
    }

    void testAuthCodeCarriesTheNonceTheServerAskedFor()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        startDiscoveryServer();
        mOpenedUrls.clear();
        mpServer->clearReceived();

        mpServer->sendGmcp(clientDrivenDefault());
        QTRY_VERIFY(!mOpenedUrls.isEmpty());
        const QUrlQuery authorizationQuery(mOpenedUrls.first());
        const QString nonce = authorizationQuery.queryItemValue(qsl("nonce"));
        QVERIFY2(!nonce.isEmpty(), "the authorization request should carry a nonce when the server asked for one");

        // Play the identity provider: send the browser's redirect back to the loopback listener.
        const QUrl redirectUri(authorizationQuery.queryItemValue(qsl("redirect_uri"), QUrl::FullyDecoded));
        QTcpSocket browser;
        browser.connectToHost(redirectUri.host(), static_cast<quint16>(redirectUri.port()));
        QVERIFY(browser.waitForConnected(3000));
        browser.write("GET /?code=test-auth-code&state=" + authorizationQuery.queryItemValue(qsl("state")).toLatin1() + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.AuthCode"), sent), "client did not complete the client-driven sign-in");
        QCOMPARE(sent.value(qsl("code")).toString(), qsl("test-auth-code"));
        QVERIFY(!sent.value(qsl("code_verifier")).toString().isEmpty());
        QCOMPARE(sent.value(qsl("redirect_uri")).toString(), redirectUri.toString());
        QCOMPARE(sent.value(qsl("nonce")).toString(), nonce);
        // The common fields ride on AuthCode too. Asserted here because this is the only test that
        // completes a client-driven sign-in, and so the only place the message's shape is observable.
        QCOMPARE(sent.value(qsl("version")).toInt(), 2);
        QCOMPARE(sent.value(qsl("token_storage")), QJsonValue(true));
    }

    void testTheLegacyNonceKeyStillRequestsANonce()
    {
        // Issue #10623: Mudlet read "nonce" where the standard's field is "nonce_required". The code
        // now reads the standard's name, but a server written against the old behaviour must keep
        // working, so the old key is still honoured when the standard's is absent.
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        startDiscoveryServer();
        mOpenedUrls.clear();

        mpServer->sendGmcp(clientDrivenDefaultWithLegacyNonceKey());
        QTRY_VERIFY(!mOpenedUrls.isEmpty());

        const QUrlQuery authorizationQuery(mOpenedUrls.first());
        QVERIFY2(!authorizationQuery.queryItemValue(qsl("nonce")).isEmpty(), "the legacy nonce key should still request a nonce");
    }

    void testNonceRequiredIsDecodedInEveryFormTheStandardAllows_data()
    {
        QTest::addColumn<QString>("nonceRequiredLiteral");
        // nonce_required is a wire boolean like secure_only and success, and the servers that send it as
        // a string or a number are the same driver-limited ones the leniency exists for. Reading only a
        // JSON boolean here reinstates #10623 silently: the authorization request goes out with no
        // nonce, the server cannot bind the ID token to it, and nothing in the log names a nonce - the
        // one message that would is itself gated on the flag that was misread.
        QTest::newRow("JSON true") << qsl("true");
        QTest::newRow("integer one") << qsl("1");
        QTest::newRow("string true") << qsl("\"true\"");
        QTest::newRow("padded mixed case") << qsl("\" True \"");
    }

    void testNonceRequiredIsDecodedInEveryFormTheStandardAllows()
    {
        QFETCH(QString, nonceRequiredLiteral);
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        startDiscoveryServer();
        mOpenedUrls.clear();
        mpServer->clearReceived();

        mpServer->sendGmcp(clientDrivenDefaultWithNonceLiteral(nonceRequiredLiteral));
        QTRY_VERIFY(!mOpenedUrls.isEmpty());
        const QUrlQuery authorizationQuery(mOpenedUrls.first());
        QVERIFY2(!authorizationQuery.queryItemValue(qsl("nonce")).isEmpty(), qPrintable(qsl("a nonce_required of %1 should put a nonce in the authorization request").arg(nonceRequiredLiteral)));
    }

    void testAuthCodeOmitsTheNonceWhenTheServerDidNotAskForIt()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        startDiscoveryServer();
        mOpenedUrls.clear();
        mpServer->clearReceived();

        mpServer->sendGmcp(clientDrivenDefault(false));
        QTRY_VERIFY(!mOpenedUrls.isEmpty());
        const QUrlQuery authorizationQuery(mOpenedUrls.first());
        QVERIFY2(!authorizationQuery.hasQueryItem(qsl("nonce")), "no nonce should be requested from the provider either");

        const QUrl redirectUri(authorizationQuery.queryItemValue(qsl("redirect_uri"), QUrl::FullyDecoded));
        QTcpSocket browser;
        browser.connectToHost(redirectUri.host(), static_cast<quint16>(redirectUri.port()));
        QVERIFY(browser.waitForConnected(3000));
        browser.write("GET /?code=test-auth-code&state=" + authorizationQuery.queryItemValue(qsl("state")).toLatin1() + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.AuthCode"), sent), "client did not complete the client-driven sign-in");
        QVERIFY2(!sent.contains(qsl("nonce")), "an empty nonce must be left out rather than sent as an empty string");
    }

    // ---- Malformed frames ---------------------------------------------------

    void testMalformedFrameIsDroppedWithADiagnostic_data()
    {
        QTest::addColumn<QString>("frame");
        QTest::addColumn<QString>("diagnostic");
        QTest::newRow("Default that is an array") << qsl("Char.Login.Default [\"oauth\"]") << qsl("Char\\.Login\\.Default - Expected JSON object but got array");
        QTest::newRow("URL that does not parse") << qsl("Char.Login.URL {\"url\": ") << qsl("Char\\.Login\\.URL - Failed to parse JSON");
        QTest::newRow("URL that is an array") << qsl("Char.Login.URL [\"https://example.com/signin\"]") << qsl("Char\\.Login\\.URL - Expected JSON object but got array");
        QTest::newRow("URL without a url") << qsl("Char.Login.URL {\"provider\": \"discord\"}") << qsl("Char\\.Login\\.URL - Missing 'url' field");
        QTest::newRow("Result that does not parse") << qsl("Char.Login.Result {\"success\": ") << qsl("Char\\.Login\\.Result - Failed to parse JSON");
        QTest::newRow("Result that is an array") << qsl("Char.Login.Result [false]") << qsl("Char\\.Login\\.Result - Expected JSON object but got array");
        QTest::newRow("Token that does not parse") << qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"leaky-token\"")
                                                   << qsl("Char\\.Login\\.Token - Failed to parse JSON.*withholding \\d+-character payload");
        QTest::newRow("Token that is an array") << qsl("Char.Login.Token [\"acct:char\", \"leaky-token\"]") << qsl("Char\\.Login\\.Token - Expected JSON object but got array");
        QTest::newRow("Token without an account") << qsl("Char.Login.Token {\"token\": \"leaky-token\"}") << qsl("Char\\.Login\\.Token - Missing 'account' or 'token' field");
        QTest::newRow("Token without a token") << qsl("Char.Login.Token {\"account\": \"acct:char\"}") << qsl("Char\\.Login\\.Token - Missing 'account' or 'token' field");
    }

    void testMalformedFrameIsDroppedWithADiagnostic()
    {
        // A frame the client cannot read must leave no trace but its diagnostic: no sign-in link
        // offered, no login reported failed, nothing sent back and nothing saved. The token frames
        // carry a bearer secret, so their diagnostics must never quote it.
        QFETCH(QString, frame);
        QFETCH(QString, diagnostic);
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        // Otherwise a token is ignored before it is parsed, so its parse diagnostics never show
        if (frame.startsWith(qsl("Char.Login.Token"))) {
            mpServer->clearReceived();
            mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));
            // With nothing saved the offer ends in a hand-off, sent after an asynchronous store read, so
            // it must be in before the frame or it counts as the client answering the frame
            QJsonObject handOff;
            QVERIFY2(waitForClientGmcp(qsl("Char.Login"), handOff), "the offer was never answered with a hand-off");
        }
        const QStringList traces{qsl("sign in"), qsl("sign-in"), qsl("Could not log in")};
        QHash<QString, int> tracesBefore;
        for (const auto& text : traces) {
            tracesBefore.insert(text, consoleOccurrences(host, text));
        }

        MessageRecorder recorder;
        mpServer->clearReceived();
        mpServer->sendGmcp(frame);

        QVERIFY2(recorder.waitFor(QRegularExpression(diagnostic)), qPrintable(qsl("no diagnostic matching \"%1\" was logged").arg(diagnostic)));
        // Waited on rather than checked once, as elsewhere in this file, so that a trace left by
        // deferred work - a throttled sign-in attempt, a queued store - still fails the test.
        const auto trace = [&]() -> QString {
            for (const auto& text : traces) {
                if (consoleOccurrences(host, text) > tracesBefore.value(text)) {
                    return qsl("the console shows \"%1\"").arg(text);
                }
            }
            if (mpServer->countReceived(qsl("Char.Login")) > 0) {
                return qsl("the client answered with a Char.Login message");
            }
            for (const auto& key : {qsl("reconnect"), qsl("reconnect-token")}) {
                if (!CredentialManager::retrieveCredential(host->getName(), key).isEmpty()) {
                    return qsl("a credential was stored under \"%1\"").arg(key);
                }
            }
            return QString();
        };
        QVERIFY2(!QTest::qWaitFor(
                         [&]() {
                             return !trace().isEmpty();
                         },
                         500),
                 qPrintable(trace()));
        QVERIFY2(!recorder.anyContains(qsl("leaky-token")), "a logged message quoted the token from a malformed Char.Login.Token");
    }

    void testAnUnlistedProviderIsNamedWithAnInitialCapital()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setUserSentInputThisConnection(true);
        mOpenedUrls.clear();
        mpServer->sendGmcp(qsl("Char.Login.URL {\"url\": \"https://example.com/signin\", \"provider\": \"gitea\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("Opening your browser to sign in with Gitea.")), "a provider with no brand name should be shown with its first letter capitalized");
    }

    void testMalformedOAuthScopesAreLeftOutOfTheAuthorizationRequest()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        startDiscoveryServer();
        mOpenedUrls.clear();

        MessageRecorder recorder;
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"], \"location\": \"%1\", \"client_id\": \"test-client\", "
                               "\"scopes\": [\"openid\", \"\", 7, \"profile\"]}")
                                   .arg(mpDiscovery->discoveryUrl()));
        QTRY_VERIFY(!mOpenedUrls.isEmpty());
        QCOMPARE(QUrlQuery(mOpenedUrls.first()).queryItemValue(qsl("scope"), QUrl::FullyDecoded), qsl("openid profile"));
        QCOMPARE(recorder.count(QRegularExpression(qsl("ignoring a malformed \\(non-string or empty\\) OAuth scope entry"))), 2);
    }

    // ---- Char.Login.Default flood ------------------------------------------

    void testDefaultFloodIsThrottled()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY2(host->mpAuth->mSignInAttemptInterval == 1s, "sign-in attempts are no longer throttled to one a second");

        mpServer->clearReceived();
        for (int i = 0; i < 200; ++i) {
            mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\", \"password-credentials\"]}"));
        }

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "the first frame should still be answered straight away");

        // Cost is bounded by wall clock, not by how much the server sent: one immediate attempt plus
        // one when the window closes, not 200. A range, so a loaded runner slipping into the next
        // window does not flake, and a lower bound because a re-offer must still be answered.
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return mpServer->countReceived(qsl("Char.Login.Credentials")) >= 2;
                         },
                         8s),
                 "a throttled burst must still be answered when the window closes");
        QTest::qWait(host->mpAuth->mSignInAttemptInterval * 3 / 2);
        const int attempts = mpServer->countReceived(qsl("Char.Login.Credentials"));
        QVERIFY2(attempts >= 2, qPrintable(qsl("a throttled burst must still be answered, saw %1 attempts").arg(attempts)));
        QVERIFY2(attempts <= 4, qPrintable(qsl("200 frames should not buy 200 sign-in attempts, saw %1").arg(attempts)));
    }

    void testTypelessDefaultDropsAnAlreadyArmedAttempt()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));
        host->mpAuth->mSignInAttemptInterval = csShortSignInInterval;

        mpServer->clearReceived();
        // One burst: the first frame is answered straight away, the second falls inside the throttle
        // window and arms an attempt for when it closes, and the third leaves no capabilities for that
        // attempt to act on.
        const auto typed = qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}");
        mpServer->sendGmcp(typed);
        mpServer->sendGmcp(typed);
        mpServer->sendGmcp(qsl("Char.Login.Default {}"));

        QTest::qWait(csShortSignInInterval * 5 / 2);
        const int attempts = mpServer->countReceived(qsl("Char.Login.Credentials"));
        QCOMPARE(attempts, 1);
    }

    // ---- Char.Login.Result --------------------------------------------------

    void testFailedResultReportsError()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send credentials");

        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Invalid credentials\"}"));
        QVERIFY2(waitForConsoleContains(host, qsl("Could not log in to the game")), "a failed result should be reported to the user");
    }

    void testForgetIsOfferedForATokenLeftWithoutItsMetadata()
    {
        // Mudlet 5.0.1 keeps the whole sign-in under the metadata key, so its Forget removes only that
        // and leaves this build's token key behind. Nothing reads a token without its metadata, so
        // preferences is the only way left to remove it.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect-token"), qsl("left-behind")));

        mudlet::self()->showOptionsDialog(qsl("tab_general"), host);
        auto* preferences = HostDialogs::of(host).mpDlgProfilePreferences.data();
        QVERIFY2(preferences, "Preferences dialog was not created");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return !preferences->pushButton_forgetSavedSignIn->isHidden();
                         },
                         4s),
                 "a token stored without its metadata should still be offered for removal");
        delete preferences;
    }

    void testATokenAllowedInTheClearNeverWidensTheTokenItReplaces()
    {
        // A rotation arriving over plain telnet may be replayable in the clear while the token it
        // replaces is limited to encrypted connections. Until the new token lands, the metadata beside
        // the old one must keep saying so - both while the save is part way through and after it fails.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": true}"), qsl("encrypted-only-token")));
        holdStoreOperations(host);

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"cleartext-token\", \"secure_only\": false}"));
        QVERIFY2(waitForHeldStoreOperations(1), "the save never reached the store");
        releaseHeldStoreOperation(host);
        QVERIFY2(readStoredReconnect(host).value(qsl("secure_only")) == QJsonValue(true),
                 qPrintable(qsl("metadata written ahead of its token allowed the old token in the clear: %1").arg(describe(readStoredReconnect(host)))));
        QCOMPARE(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")), qsl("encrypted-only-token"));

        // The token write fails, and so does removing the token it was meant to replace.
        QVERIFY(waitForHeldStoreOperations(1));
        QCOMPARE(mHeldStoreOperations.front().op, SignInStoreReconciler::Operation::WriteToken);
        releaseHeldStoreOperation(host, false);
        QVERIFY(waitForHeldStoreOperations(1));
        QCOMPARE(mHeldStoreOperations.front().op, SignInStoreReconciler::Operation::RemoveToken);
        releaseHeldStoreOperation(host, false);

        QVERIFY2(waitForConsoleContains(host, qsl("Could not save your sign-in")), "the failed save should be reported");
        QVERIFY(mHeldStoreOperations.empty());
        QVERIFY2(readStoredReconnect(host).value(qsl("secure_only")) == QJsonValue(true),
                 qPrintable(qsl("a failed save left the old token replayable in the clear: %1").arg(describe(readStoredReconnect(host)))));
        QCOMPARE(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")), qsl("encrypted-only-token"));
    }

    void testASignInReadWaitsForAForgetStillRemovingIt()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("being-forgotten")));
        holdStoreOperations(host);

        bool reported = false;
        bool removed = false;
        host->mpAuth->forgetSavedSignIn([&](bool success) {
            reported = true;
            removed = success;
        });
        QVERIFY2(waitForHeldStoreOperations(1), "the forget never reached the store");

        // The removal has not answered, so the store still holds everything if this read looks now.
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QVERIFY2(waitForGmcpProcessed(host), "the sign-in offer never reached the client");
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);

        releaseAllHeldStoreOperations(host);
        QVERIFY(reported);
        QVERIFY(removed);
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "the connection should still be handed a way to sign in");
        QVERIFY2(isVersionTwoHandoff(sent), qPrintable(qsl("a forgotten sign-in should not be resumed either: %1").arg(describe(sent))));
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
    }

    void testASignInForgottenDuringItsReadIsNotReplayed()
    {
        // The forget waits for the read, so the read returns everything it is about to remove.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("being-forgotten")));
        holdStoreReads(host);

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QVERIFY2(waitForHeldStoreReads(1), "the sign-in offer never read the store");

        bool reported = false;
        bool removed = false;
        host->mpAuth->forgetSavedSignIn([&](bool success) {
            reported = true;
            removed = success;
        });
        QVERIFY2(!reported, "a forget must not remove the sign-in while a read of it is in progress");

        releaseAllHeldStoreReads(host);
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "the connection should still be handed a way to sign in");
        QVERIFY2(isVersionTwoHandoff(sent), qPrintable(qsl("a sign-in forgotten during the read should not be resumed: %1").arg(describe(sent))));
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);
        QVERIFY(reported);
        QVERIFY(removed);
    }

    void testARecoveryDoesNotOverwriteASaveRequestedDuringItsRead()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": true}"), qsl("rejected-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        holdStoreReads(host);

        // The rejection's recovery reads the store; while it does, a fresh token arrives.
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY2(waitForHeldStoreReads(1), "the recovery never read the store");
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"fresh-token\"}"));
        QVERIFY2(waitForGmcpProcessed(host), "the token never reached the client");
        QCOMPARE(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")), qsl("rejected-token"));

        // What the read returns still shows the rejected token, but the drop it would lead to must not
        // replace the save that is waiting for it.
        releaseAllHeldStoreReads(host);
        QVERIFY2(waitForStoredToken(host, qsl("fresh-token")), "a recovery must not overwrite a token saved while it was reading");
    }

    void testAForgetOvertakenByANewSignInReportsFailure()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("forget-me")));
        holdStoreOperations(host);

        bool reported = false;
        bool removed = true;
        host->mpAuth->forgetSavedSignIn([&](bool success) {
            reported = true;
            removed = success;
        });
        QVERIFY(waitForHeldStoreOperations(1));

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"newer-sign-in\", \"secure_only\": false}"));
        QVERIFY2(waitForGmcpProcessed(host), "the token never reached the client");
        releaseAllHeldStoreOperations(host);

        QVERIFY2(reported, "forgetSavedSignIn never reported an outcome");
        QVERIFY2(!removed, "a forget that never finished removing the sign-in must not report success");
        QCOMPARE(CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")), qsl("newer-sign-in"));
    }

    void testAnOvertakenSaveIsNotReportedAsAFailure()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        markSignInOffered(host);
        holdStoreOperations(host);

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"first-token\", \"secure_only\": false}"));
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"second-token\", \"secure_only\": false}"));
        QVERIFY2(waitForGmcpProcessed(host), "the tokens never reached the client");
        releaseAllHeldStoreOperations(host);

        QVERIFY(waitForStoredToken(host, qsl("second-token")));
        QVERIFY(waitForStoreSettled(host));
        QVERIFY2(!consoleContains(host, qsl("Could not save your sign-in")), "a save a newer one replaced did not fail");
        QCOMPARE(consoleOccurrences(host, qsl("signed in automatically next time")), 1);
    }

    void testAnOvertakenResumeHintDoesNotDiscardTheNewerToken()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("rejected-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        holdStoreOperations(host);

        // The rejection's recovery starts rewriting the entry as a resume hint, and reconnects.
        const int connections = mpServer->connectionCount();
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY(waitForConsoleContains(host, qsl("saved sign-in has expired")));
        QVERIFY2(waitForHeldStoreOperations(1), "the resume hint never reached the store");
        QVERIFY(waitForNegotiatedConnection(connections));
        // The new connection's Char.Login.Default, which a token needs before it is kept
        markSignInOffered(host);

        // A fresh token arrives before the hint has finished, and takes over from it.
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"fresh-token\", \"secure_only\": false}"));
        QVERIFY2(waitForGmcpProcessed(host), "the token never reached the client");
        releaseAllHeldStoreOperations(host);

        QVERIFY2(waitForStoredToken(host, qsl("fresh-token")), "a resume hint a newer token replaced must not fall back to discarding that token");
    }

    void testAReplayAfterAnEarlierForgetStillStoresItsRotation()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());

        bool reported = false;
        host->mpAuth->forgetSavedSignIn([&](bool) {
            reported = true;
        });
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return reported;
                },
                4s));

        // Saved after that forget, so a rotation of it has nothing to do with what was forgotten.
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("saved-after-forget")));
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"rotated-after-replay\", \"secure_only\": false}"));
        QVERIFY2(waitForStoredToken(host, qsl("rotated-after-replay")), "a rotation of a token saved after the last forget should be stored");
    }

    // The token another instance rotated in meanwhile may be the one stored, live, and removing it would
    // cost a browser sign-in; only a read that answers decides
    void testARecoveryThatCannotReadTheTokenLeavesItInPlace()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("dead-token")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        // Make the token unreadable, so the recovery cannot tell whether another instance rotated it.
        const QString tokenPath = reconnectCredentialPath(host->getName(), qsl("reconnect-token"));
        QVERIFY2(QFileInfo::exists(tokenPath), qPrintable(qsl("the credential store no longer files entries at %1").arg(tokenPath)));
        QVERIFY(CredentialManager::removeCredential(host->getName(), qsl("reconnect-token")));
        QVERIFY(QDir().mkpath(tokenPath));

        holdStoreOperations(host);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("could not read the saved token back after a rejected reconnect")));
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY(waitForConsoleContains(host, qsl("saved sign-in has expired")));
        QVERIFY2(mHeldStoreOperations.empty(), "a token that could not be read back was removed anyway");
    }

    // Left stored because it could not be read back, the rejected token must not be replayed again once
    // the store answers - not just on the sign-in right after the reconnect, which the latch covers
    void testARejectedTokenLeftInPlaceIsNotReplayedAgain()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->mpAuth->mSignInAttemptInterval = csQuickSignInInterval;
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("dead-token")));
        const auto signIn = [this](const QString& expected) {
            mpServer->clearReceived();
            mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
            QJsonObject sent;
            return waitForClientGmcp(expected, sent);
        };
        QVERIFY2(signIn(qsl("Char.Login.Reconnect")), "client did not replay the saved token");

        const QString tokenPath = reconnectCredentialPath(host->getName(), qsl("reconnect-token"));
        QVERIFY(CredentialManager::removeCredential(host->getName(), qsl("reconnect-token")));
        QVERIFY(QDir().mkpath(tokenPath));
        const int firstConnection = mpServer->connectionCount();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("could not read the saved token back after a rejected reconnect")));
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->connectionCount() > firstConnection && mpServer->gmcpEnabled();
                         },
                         8s),
                 "client did not reconnect and renegotiate GMCP after the rejection");

        QVERIFY(QDir(tokenPath).removeRecursively());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect-token"), qsl("dead-token")));
        QVERIFY2(signIn(qsl("Char.Login.Credentials")), "the sign-in right after the reconnect did not resume the provider");
        QVERIFY2(signIn(qsl("Char.Login.Credentials")), "the token the game already rejected was replayed again");
        QCOMPARE(mpServer->countReceived(qsl("Char.Login.Reconnect")), 0);

        // A token the game hands out again after a sign-in is replayed, even the same string: saving it
        // is what lifts the fingerprint
        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:char\", \"token\": \"dead-token\", \"secure_only\": false}"));
        QVERIFY2(QTest::qWaitFor(
                         [&host]() {
                             return MudletApp::readProfileData(host->getName(), qsl("reconnect-rejected")).isEmpty();
                         },
                         4s),
                 "saving the token again did not lift its fingerprint");
        QVERIFY2(signIn(qsl("Char.Login.Reconnect")), "a token the game handed out again was not replayed");
    }

    // The same when the record is what cannot be read: one saved before the token had a key of its own
    // is read from the store, with the token inside it
    void testARecoveryThatCannotReadTheRecordLeavesItInPlace()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"dead-token\"}")));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");

        const QString recordPath = reconnectCredentialPath(host->getName(), qsl("reconnect"));
        QVERIFY2(QFileInfo::exists(recordPath), qPrintable(qsl("the credential store no longer files entries at %1").arg(recordPath)));
        QVERIFY(CredentialManager::removeCredential(host->getName(), qsl("reconnect")));
        QVERIFY(QDir().mkpath(recordPath));

        holdStoreOperations(host);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("could not read the saved token back after a rejected reconnect")));
        mpServer->sendGmcp(qsl("Char.Login.Result {\"success\": false, \"message\": \"Reconnect token expired\"}"));
        QVERIFY(waitForConsoleContains(host, qsl("saved sign-in has expired")));
        QVERIFY2(mHeldStoreOperations.empty(), "a sign-in whose record could not be read back was removed anyway");
    }

    // A store that can't be asked fails every read, and the record of a current sign-in is read from the
    // profile, so the token's read is the one that fails on each connect
    void testAStoreThatCannotBeReadWarnsOnceUntilItAnswers()
    {
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->mpAuth->mSignInAttemptInterval = csQuickSignInInterval;
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("locked-away")));
        const QString tokenPath = reconnectCredentialPath(host->getName(), qsl("reconnect-token"));
        QVERIFY(CredentialManager::removeCredential(host->getName(), qsl("reconnect-token")));
        QVERIFY(QDir().mkpath(tokenPath));

        const QRegularExpression warning(qsl("could not read the saved token"));
        QTest::ignoreMessage(QtWarningMsg, warning);
        QTest::failOnWarning(warning);
        for (int connect = 0; connect < 2; ++connect) {
            mpServer->clearReceived();
            mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
            QJsonObject sent;
            QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not resume the saved provider");
        }

        // A read that works makes the next failure news again
        QVERIFY(QDir(tokenPath).removeRecursively());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect-token"), qsl("readable-again")));
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject replayed;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), replayed), "client did not replay the token once it could be read");

        QVERIFY(CredentialManager::removeCredential(host->getName(), qsl("reconnect-token")));
        QVERIFY(QDir().mkpath(tokenPath));
        QTest::ignoreMessage(QtWarningMsg, warning);
        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject resumed;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), resumed), "client did not resume the saved provider after the store failed again");
    }

    // A sign-in saved before the record moved into the profile is read from the store itself, so that
    // read working also makes the next failure news again
    void testAStoreRecordReadThatWorksEndsTheQuiet()
    {
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        host->mpAuth->mSignInAttemptInterval = csQuickSignInInterval;
        host->setLogin(QString());
        host->setPass(QString());
        const QString recordPath = reconnectCredentialPath(host->getName(), qsl("reconnect"));
        const QRegularExpression warning(qsl("could not read the stored sign-in"));
        const auto connectExpecting = [this](const QString& message) {
            mpServer->clearReceived();
            mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
            QJsonObject sent;
            return waitForClientGmcp(message, sent);
        };

        QVERIFY(QDir().mkpath(recordPath));
        QTest::ignoreMessage(QtWarningMsg, warning);
        QVERIFY2(connectExpecting(qsl("Char.Login.Credentials")), "client did not hand off when the store could not be read");

        QVERIFY(QDir(recordPath).removeRecursively());
        QVERIFY(CredentialManager::storeCredential(host->getName(), qsl("reconnect"), qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"token\": \"inline-token\"}")));
        QVERIFY2(connectExpecting(qsl("Char.Login.Reconnect")), "client did not replay the record once the store could be read");

        QVERIFY(CredentialManager::removeCredential(host->getName(), qsl("reconnect")));
        QVERIFY(QDir().mkpath(recordPath));
        QTest::ignoreMessage(QtWarningMsg, warning);
        QVERIFY2(connectExpecting(qsl("Char.Login.Credentials")), "client did not hand off when the store failed again");
    }

    void testASignInWithNothingStoredDoesNotWarn_data()
    {
        QTest::addColumn<QString>("record");
        QTest::newRow("no sign-in saved") << QString();
        QTest::newRow("a resume hint with no token") << qsl("{\"account\": \"acct:char\", \"provider\": \"discord\", \"secure_only\": false}");
    }

    // Nothing stored is an answer, not a failure, so it must not warn on every connect
    void testASignInWithNothingStoredDoesNotWarn()
    {
        QFETCH(QString, record);
        QTest::failOnWarning(QRegularExpression(qsl("could not read the (stored sign-in|saved token)")));
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(QString());
        host->setPass(QString());
        if (!record.isEmpty()) {
            QVERIFY(MudletApp::writeProfileData(host->getName(), qsl("reconnect"), record).first);
        }

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not hand off or resume with Char.Login.Credentials");
    }

    void testASignInReadWhileASaveIsPartWayThroughReplaysTheNewToken()
    {
        // A save replacing one account's sign-in with another's lands its metadata before its token. A
        // read in between must not pair the new account with the old account's token.
        Host* host = connectAndNegotiate(true);
        QVERIFY(host);
        markSignInOffered(host);
        host->setLogin(QString());
        host->setPass(QString());
        QVERIFY(seedSplitSignIn(host->getName(), qsl("{\"account\": \"acct:old\", \"provider\": \"discord\", \"secure_only\": false}"), qsl("old-account-token")));
        holdStoreOperations(host);

        mpServer->sendGmcp(qsl("Char.Login.Token {\"account\": \"acct:new\", \"token\": \"new-account-token\", \"secure_only\": false}"));
        QVERIFY2(waitForHeldStoreOperations(1), "the save never reached the store");
        releaseHeldStoreOperation(host);

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"oauth\"]}"));
        QVERIFY2(waitForGmcpProcessed(host), "the sign-in offer never reached the client");
        releaseAllHeldStoreOperations(host);

        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Reconnect"), sent), "client did not replay the saved token");
        QVERIFY2(sent.value(qsl("account")).toString() == qsl("acct:new") && sent.value(qsl("token")).toString() == qsl("new-account-token"),
                 qPrintable(qsl("a read part way through a save replayed a mismatched sign-in: %1").arg(describe(sent))));
    }

    void testAResultWithoutSuccessIsAFailedLogin()
    {
        // success is required; a server that leaves it out has not said the sign-in worked.
        Host* host = connectAndNegotiate();
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        mpServer->clearReceived();
        mpServer->sendGmcp(qsl("Char.Login.Default {\"version\": 2, \"type\": [\"password-credentials\"]}"));
        QJsonObject sent;
        QVERIFY2(waitForClientGmcp(qsl("Char.Login.Credentials"), sent), "client did not send credentials");

        mpServer->sendGmcp(qsl("Char.Login.Result {}"));
        QVERIFY2(waitForConsoleContains(host, qsl("Could not log in to the game")), "a result that does not say it succeeded should be reported as a failed login");
    }

private:
    // Swaps the authenticator's reconciler for one whose store operations wait in mHeldStoreOperations
    // until released. The file-backed store completes each operation inline, so this is the only way
    // to act while a sequence is part way through.
    void holdStoreOperations(Host* host)
    {
        host->mpAuth->mpStoreReconciler.reset(new SignInStoreReconciler([this](SignInStoreReconciler::Operation op, QString payload, bool everyCopy, SignInStoreReconciler::Done done) {
            mHeldStoreOperations.push_back({op, std::move(payload), everyCopy, std::move(done)});
        }));
    }

    // Swaps the authenticator's credential reader for one whose reads wait in mHeldStoreReads until
    // released, for the same reason as holdStoreOperations().
    void holdStoreReads(Host* host)
    {
        host->mpAuth->mStoreReader = [this](const QString& key, GMCPAuthenticator::StoreReadDone done) {
            mHeldStoreReads.push_back({key, std::move(done)});
        };
    }

    bool waitForHeldStoreReads(std::size_t count)
    {
        return QTest::qWaitFor(
                [&]() {
                    return mHeldStoreReads.size() >= count;
                },
                4s);
    }

    void releaseAllHeldStoreReads(Host* host)
    {
        while (!mHeldStoreReads.empty()) {
            auto held = std::move(mHeldStoreReads.front());
            mHeldStoreReads.erase(mHeldStoreReads.begin());
            host->mpAuth->readStoreKey(held.key, std::move(held.done));
        }
    }

    bool waitForHeldStoreOperations(std::size_t count)
    {
        return QTest::qWaitFor(
                [&]() {
                    return mHeldStoreOperations.size() >= count;
                },
                4s);
    }

    // Completes the oldest held operation: against the real store, or as a failure without touching it.
    void releaseHeldStoreOperation(Host* host, bool succeed = true)
    {
        auto held = std::move(mHeldStoreOperations.front());
        mHeldStoreOperations.erase(mHeldStoreOperations.begin());
        if (succeed) {
            host->mpAuth->performStoreOperation(held.op, std::move(held.payload), held.everyCopy, std::move(held.done));
        } else {
            held.done(false, qsl("held store operation failed by the test"));
        }
    }

    void releaseAllHeldStoreOperations(Host* host)
    {
        while (!mHeldStoreOperations.empty()) {
            releaseHeldStoreOperation(host);
        }
    }

    // Frames are handled in the order they arrive, so once a sign-in link sent after the frames under
    // test has been shown, those frames have been handled too.
    bool waitForGmcpProcessed(Host* host)
    {
        const int linksBefore = consoleOccurrences(host, qsl("To sign in, open this link"));
        mpServer->sendGmcp(qsl("Char.Login.URL {\"url\": \"https://example.com/processed-marker\"}"));
        return QTest::qWaitFor(
                [&]() {
                    return consoleOccurrences(host, qsl("To sign in, open this link")) > linksBefore;
                },
                4s);
    }

    // The reconciler reports a request's outcome in the same call that leaves it idle, and a read lease
    // is released before the reader's callback can request a change, so once it is idle everything a
    // save already set in motion - the write, the announcement, the failure notice - has happened. That
    // lets a "must not happen" assertion check once instead of sleeping through a timeout, but only
    // after something has proven the request in question was made.
    bool waitForStoreSettled(Host* host)
    {
        return QTest::qWaitFor(
                [host]() {
                    return !host->mpAuth->mpStoreReconciler->inFlight();
                },
                4s);
    }

    void startDiscoveryServer()
    {
        mpDiscovery = new DiscoveryServerStub();
        QVERIFY(mpDiscovery->start());
    }

    // Advertises the client-driven OAuth capability, which the client only honours over TLS. The field
    // is nonce_required, deliberately named apart from the string nonce that Char.Login.URL and
    // Char.Login.AuthCode carry.
    QString clientDrivenDefault(bool requestNonce = true) const { return clientDrivenDefaultWithNonceLiteral(requestNonce ? qsl("true") : qsl("false")); }

    // nonce_required goes through decodeWireBool like every other wire boolean, so the tests have to be
    // able to send the forms a driver with no JSON boolean would.
    QString clientDrivenDefaultWithNonceLiteral(const QString& nonceRequiredLiteral) const
    {
        return qsl(R"(Char.Login.Default {"version": 2, "type": ["oauth"], "location": "%1", "client_id": "test-client", "nonce_required": %2})")
                .arg(mpDiscovery->discoveryUrl(), nonceRequiredLiteral);
    }

    // The key Mudlet read before issue #10623. Still honoured so a server written against the old
    // behaviour keeps working.
    QString clientDrivenDefaultWithLegacyNonceKey() const
    {
        return qsl(R"(Char.Login.Default {"version": 2, "type": ["oauth"], "location": "%1", "client_id": "test-client", "nonce": true})").arg(mpDiscovery->discoveryUrl());
    }

    // Drive the GUI to create/connect a profile, then wait for GMCP to negotiate. Reaching TLS by
    // reconnecting rather than creating the profile encrypted is what makes this deterministic:
    // mSslTsl and mSslIgnoreAll are set on a live Host, before the attempt that reads them starts.
    // These tests are about what becomes of a token, not how the connection got there. A game sends
    // Char.Login.Default before any token, and only then is one kept; this stands in for it without
    // starting the sign-in a real Default would.
    void markSignInOffered(Host* host) { host->mpAuth->mSignInOffered = true; }

    Host* connectAndNegotiate(bool secure = false)
    {
        Host* host = createProfileAndConnect();
        if (!host || !secure) {
            return host;
        }
        host->mSslTsl = true;
        host->mSslIgnoreAll = true; // the stub's certificate is self-signed
        mpServer->setTls(true);
        const int plainConnection = mpServer->connectionCount();
        host->mTelnet.reconnect();
        if (!waitForNegotiatedConnection(plainConnection)) {
            return nullptr;
        }
        if (!mpServer->clientEncrypted()) {
            qWarning("The connection did not complete a TLS handshake");
            return nullptr;
        }
        return host;
    }

    Host* createProfileAndConnect()
    {
        const QString port = QString::number(mPort);
        // A fresh mudlet and profile per test on an instrumented, loaded runner is slow.
        Host* host = TestProfile::create(mHostname, qsl("localhost"), port, 20s);
        if (!host) {
            qWarning("No active host");
            return nullptr;
        }
        return waitForNegotiatedConnection(0) ? host : nullptr;
    }

    // Also waits for the client to answer our GMCP offer, so frames pushed afterwards are processed.
    bool waitForNegotiatedConnection(int afterConnectionCount)
    {
        const bool connected = QTest::qWaitFor(
                [this, afterConnectionCount]() {
                    return mpServer->connectionCount() > afterConnectionCount && mpServer->gmcpEnabled();
                },
                15s);
        if (!connected) {
            qWarning("Could not connect to the stub, or GMCP was not negotiated");
        }
        return connected;
    }

    // Wait until the client sends a GMCP message whose package matches, returning its JSON body.
    bool waitForClientGmcp(const QString& packagePrefix, QJsonObject& out, int timeoutMs = 5000)
    {
        QString match;
        const bool ok = QTest::qWaitFor(
                [this, &packagePrefix, &match]() {
                    for (const QString& msg : mpServer->receivedGmcp()) {
                        if (msg.startsWith(packagePrefix)) {
                            match = msg;
                            return true;
                        }
                    }
                    return false;
                },
                timeoutMs);
        if (!ok) {
            qWarning() << "waitForClientGmcp timed out waiting for" << packagePrefix << "- received so far:" << mpServer->receivedGmcp();
            return false;
        }
        const int space = match.indexOf(QChar::Space);
        const QString body = (space == -1) ? QString() : match.mid(space + 1).trimmed();
        out = QJsonDocument::fromJson(body.toUtf8()).object();
        return true;
    }

    static int consoleOccurrences(Host* host, const QString& substring)
    {
        if (!host || !host->mainConsoleView()) {
            return 0;
        }
        auto& buffer = host->mainConsoleView()->buffer;
        int seen = 0;
        for (int i = 0; i <= buffer.getLastLineNumber(); ++i) {
            if (buffer.line(i).contains(substring)) {
                ++seen;
            }
        }
        return seen;
    }

    static bool consoleContains(Host* host, const QString& substring)
    {
        if (!host || !host->mainConsoleView()) {
            return false;
        }
        auto& buffer = host->mainConsoleView()->buffer;
        QString all;
        for (int i = 0; i <= buffer.getLastLineNumber(); ++i) {
            all.append(buffer.line(i));
            all.append(QChar::Space);
        }
        return all.contains(substring);
    }

    // Matches ignoring every space and line break on both sides, so an assertion on a whole sentence does
    // not depend on where the console happened to wrap it. Use it only where the wording itself is the
    // thing under test; waitForConsoleContains is the right tool for a short distinctive phrase.
    bool waitForConsoleContainsUnwrapped(Host* host, const QString& sentence, int timeoutMs = 4000)
    {
        static const QRegularExpression whitespace(qsl("\\s+"));
        const QString needle = QString(sentence).remove(whitespace);
        return QTest::qWaitFor(
                [&]() {
                    if (!host || !host->mainConsoleView()) {
                        return false;
                    }
                    auto& buffer = host->mainConsoleView()->buffer;
                    QString all;
                    for (int i = 0; i <= buffer.getLastLineNumber(); ++i) {
                        all.append(buffer.line(i));
                    }
                    return all.remove(whitespace).contains(needle);
                },
                timeoutMs);
    }

    bool waitForConsoleContains(Host* host, const QString& substring, int timeoutMs = 4000)
    {
        return QTest::qWaitFor(
                [&]() {
                    return consoleContains(host, substring);
                },
                timeoutMs);
    }

    void removeBlockingCredentialDirectory()
    {
        for (const auto& key : {qsl("reconnect"), qsl("reconnect-token")}) {
            QDir blockedCredential(reconnectCredentialPath(mHostname, key));
            if (blockedCredential.exists()) {
                blockedCredential.removeRecursively();
            }
        }
        // The saved sign-in's own record is blocked in the profile rather than in the store, so a
        // case that blocked it leaves a directory there instead
        QDir blockedRecord(MudletApp::getMudletPath(enums::profileDataItemPath, mHostname, qsl("reconnect")));
        if (blockedRecord.exists()) {
            blockedRecord.removeRecursively();
        }
    }

    // Where the file-backed credential store files this profile's entry under the given key. Blocking
    // that exact path is how a test makes a save fail; see testAFailedSaveIsNotAnnouncedAsASuccess and
    // testATornSaveLeavesAResumeHintAndNoPromise.
    static QString reconnectCredentialPath(const QString& profileName, const QString& key)
    {
        return qsl("%1/profiles/%2/passwords/%3").arg(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation), MudletApp::sanitizeForPath(profileName), MudletApp::sanitizeForPath(key));
    }

    // Seeds the split storage format: metadata under "reconnect", the token under its own key. The
    // inline-JSON seeds elsewhere in this file are the legacy format on purpose - they are what a
    // Mudlet from before the split wrote, and the read path still has to understand them.
    static bool seedSplitSignIn(const QString& profileName, const QString& metadataJson, const QString& token)
    {
        return MudletApp::writeProfileData(profileName, qsl("reconnect"), metadataJson).first && CredentialManager::storeCredential(profileName, qsl("reconnect-token"), token);
    }

    static QString describe(const QJsonObject& obj) { return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)); }

    // The version 2 interactive hand-off is identified by the absence of account, not by the payload
    // being literally {}: the common fields ride on it, and token_storage riding there is the whole
    // point - it reaches the game before the game writes a line of its sign-in screen.
    static bool isVersionTwoHandoff(const QJsonObject& sent)
    {
        return !sent.contains(qsl("account")) && !sent.contains(qsl("password")) && sent.value(qsl("version")).toInt() == 2 && sent.value(qsl("token_storage")) == QJsonValue(true);
    }

    // Parse the stored reconnect entry as JSON so tests can assert its exact shape rather than
    // matching loose substrings (a rewritten or malformed entry could otherwise pass).
    // The saved sign-in's own record - an account name, the provider, and whether the token may
    // only travel over a secure transport - is the profile's data rather than a credential, so it
    // is read from the profile. The token it describes is still in the credential store, which
    // waitForStoredToken() below reads.
    static QJsonObject readStoredReconnect(Host* host)
    {
        const QString stored = MudletApp::readProfileData(host->getName(), qsl("reconnect"));
        return QJsonDocument::fromJson(stored.toUtf8()).object();
    }

    // The entry as the credential store holds it: what a Mudlet from before the record moved into
    // the profile wrote, and what another instance sharing this profile's store writes today. Read
    // apart from readStoredReconnect() because the two are now different places.
    static QJsonObject readStoredReconnectFromStore(Host* host)
    {
        const QString stored = CredentialManager::retrieveCredential(host->getName(), qsl("reconnect"));
        return QJsonDocument::fromJson(stored.toUtf8()).object();
    }

    // Wait until the parsed reconnect entry satisfies the predicate.
    bool waitForStoredReconnect(Host* host, const std::function<bool(const QJsonObject&)>& predicate, int timeoutMs = 4000)
    {
        if (!host) {
            return false;
        }
        return QTest::qWaitFor(
                [&]() {
                    return predicate(readStoredReconnect(host));
                },
                timeoutMs);
    }

    // Wait until the token key holds exactly this value. The token has its own key now (see
    // storeReconnectToken), so a test asserting on a freshly-saved token's value checks this rather than
    // the metadata read above.
    bool waitForStoredToken(Host* host, const QString& expected, int timeoutMs = 4000)
    {
        if (!host) {
            return false;
        }
        return QTest::qWaitFor(
                [&]() {
                    return CredentialManager::retrieveCredential(host->getName(), qsl("reconnect-token")) == expected;
                },
                timeoutMs);
    }

    // Wait until the reconnect entry has been removed from storage entirely.
    bool waitForNoStoredReconnect(Host* host, int timeoutMs = 4000)
    {
        if (!host) {
            return false;
        }
        return QTest::qWaitFor(
                [&]() {
                    return MudletApp::readProfileData(host->getName(), qsl("reconnect")).isEmpty();
                },
                timeoutMs);
    }

    void deleteProfileDirectory(const QString& profileName) { TestProfile::removeProfileDirectory(profileName); }
};

#include "GMCPCharLoginTest.moc"
MUDLET_GROUPED_TEST_MAIN(GMCPCharLoginTest)

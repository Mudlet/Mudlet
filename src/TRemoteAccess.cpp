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

#include "TRemoteAccess.h"

#include "TRemoteEngine.h"
#include "TRemotePeer.h"
#include "mudlet.h"
#include "utils.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSettings>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QTimer>
#include <QUrl>

#include <rtc/rtc.hpp>

#include <chrono>

namespace {

constexpr int csmFirstRetryMs = 3000;
constexpr int csmLongestRetryMs = 60000;
constexpr int csmReplacedGraceMs = 1000;
constexpr auto csmBase64Url = QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;

QString keyOf(const char* name)
{
    return qsl("remoteAccess/%1").arg(QLatin1String(name));
}

QString withoutTrailingSlashes(const QString& server)
{
    QString url = server.trimmed();
    while (url.endsWith(QLatin1Char('/'))) {
        url.chop(1);
    }
    return url;
}

} // namespace

const QStringList& TRemoteAccess::defaultIceServers()
{
    // Public STUN servers, which only tell this PC the address the internet sees it at; no game text passes them
    static const QStringList csmServers{qsl("stun:stun.l.google.com:19302"), qsl("stun:stun1.l.google.com:19302")};
    return csmServers;
}

TRemoteAccess::TRemoteAccess(const QString& dir, QObject* parent)
: QObject(parent)
, mDir(dir)
{
    static const bool csmLoggerReady = []() {
        // Into Mudlet's own log, not straight to standard output, where nobody would see it
        rtc::InitLogger(rtc::LogLevel::Warning, [](const rtc::LogLevel, const std::string& message) {
            qWarning().noquote() << "libdatachannel:" << QString::fromStdString(message);
        });
        return true;
    }();
    Q_UNUSED(csmLoggerReady)
    mpIntroducerPing = new QTimer(this);
    mpIntroducerPing->setObjectName(qsl("introducerPing"));
    mpIntroducerPing->setInterval(csmIntroducerPingMs);
    connect(mpIntroducerPing, &QTimer::timeout, this, [this]() {
        sendToIntroducer({{qsl("t"), qsl("ping")}});
    });

    if (mudlet* pMudlet = mudlet::self()) {
        connect(pMudlet, &mudlet::signal_profileActivated, this, &TRemoteAccess::followActiveProfile);
        connect(pMudlet, &mudlet::signal_hostCreated, this, &TRemoteAccess::followActiveProfile);
        connect(pMudlet, &mudlet::signal_hostDestroyed, this, [this](Host* pHost) {
            // Still whole here, so what it wrote last reaches the phone; the next profile in front is chosen once
            // this one has gone
            if (mpEngine && mpEngine->front() == pHost) {
                mpEngine->setFront(nullptr);
            }
            QTimer::singleShot(0, this, &TRemoteAccess::followActiveProfile);
        });
    }
}

TRemoteAccess::~TRemoteAccess()
{
    mAlive.reset();
    stop();
}

TRemoteAccess::Settings TRemoteAccess::readSettings(const QSettings& settings)
{
    Settings result;
    result.enabled = settings.value(keyOf("enabled"), false).toBool();
    result.server = settings.value(keyOf("server")).toString();
    const int port = settings.value(keyOf("udpPort"), csmDefaultUdpPort).toInt();
    result.udpPort = port >= 0 && port <= 65535 ? static_cast<quint16>(port) : csmDefaultUdpPort;
    return result;
}

void TRemoteAccess::writeSettings(QSettings& settings, const Settings& values)
{
    settings.setValue(keyOf("enabled"), values.enabled);
    settings.setValue(keyOf("server"), values.server);
    settings.setValue(keyOf("udpPort"), values.udpPort);
}

QString TRemoteAccess::webSocketUrl(const QString& server)
{
    const QString url = withoutTrailingSlashes(server);
    if (url.startsWith(qsl("https://"), Qt::CaseInsensitive)) {
        return qsl("wss://%1/ws").arg(url.mid(8));
    }
    // Over plain HTTP whoever can change the page the pairing link opens could read the secret in it
    if (url.startsWith(qsl("http://"), Qt::CaseInsensitive)) {
        const QString host = QUrl(url).host();
        if (host.compare(qsl("localhost"), Qt::CaseInsensitive) == 0 || QHostAddress(host).isLoopback()) {
            return qsl("ws://%1/ws").arg(url.mid(7));
        }
    }
    return {};
}

void TRemoteAccess::apply(const Settings& values)
{
    // Applying the same settings again is how a failed start is retried
    if (values == mSettings && mState != State::Failed) {
        return;
    }
    mSettings = values;
    stop();
    if (mSettings.enabled) {
        start();
    }
}

void TRemoteAccess::start()
{
    const QString webSocket = webSocketUrl(mSettings.server);
    if (webSocket.isEmpty()) {
        //: Why playing from a phone cannot start: the introducing server's address is missing, is not an https:// address, or is an http:// one for a server on another computer
        fail(tr("The introducing server's address has to start with https:// (or http:// for a server on this computer)."));
        return;
    }
    if (!QDir().mkpath(mDir)) {
        //: Why playing from a phone cannot start: the folder for this computer's pairing details could not be made; %1 is the folder
        fail(tr("The folder %1 could not be made.").arg(QDir::toNativeSeparators(mDir)));
        return;
    }
    // A second Mudlet with the same pairing would take this one's place at the introducing server, and this one would
    // take it back
    mpRunningLock = std::make_unique<QLockFile>(qsl("%1/running.lock").arg(mDir));
    if (!mpRunningLock->tryLock(0)) {
        //: Why playing from a phone cannot start: another Mudlet already does it with the same pairing
        fail(tr("Another Mudlet on this computer is already letting phones play through it."));
        return;
    }
    // Read afresh: another Mudlet may have forgotten the paired phones since this one last ran
    if (const QString error = mIdentity.load(mDir); !error.isEmpty()) {
        //: Why playing from a phone cannot start: this PC's pairing identity could not be read or made; %1 says why, in English
        fail(tr("This computer's pairing details could not be set up: %1").arg(error));
        return;
    }
    // libdatachannel checks no server certificate on Windows at all, so there the introducing server is taken on trust
#if !defined(Q_OS_WIN)
    if (webSocket.startsWith(qsl("wss:"))) {
        mAuthorities = certificateAuthorities();
    }
#endif
    mpEngine = new TRemoteEngine(this);
    followActiveProfile();
    mRetryMs = csmFirstRetryMs;
    connectIntroducer();
}

void TRemoteAccess::stop()
{
    ++mGeneration;
    delete mpPendingPeer;
    if (mpPeer) {
        if (mpEngine) {
            mpEngine->detach(mpPeer);
        }
        delete mpPeer;
    }
    closeIntroducer();
    delete mpEngine;
    mpEngine = nullptr;
    mPath.clear();
    mProblem.clear();
    mRetryQueued = false;
    mpRunningLock.reset();
    if (mAlive) {
        setState(State::Off);
    }
}

void TRemoteAccess::fail(const QString& why)
{
    stop();
    setState(State::Failed, why);
}

void TRemoteAccess::setState(const State state, const QString& error)
{
    if (state == mState && error == mError) {
        return;
    }
    mState = state;
    mError = error;
    if (state == State::Failed) {
        qWarning().noquote() << "TRemoteAccess:" << error;
    }
    emit signal_stateChanged();
}

void TRemoteAccess::setProblem(const QString& problem)
{
    if (problem == mProblem) {
        return;
    }
    if (!problem.isEmpty()) {
        qInfo().noquote() << "TRemoteAccess:" << problem;
    }
    mProblem = problem;
    emit signal_stateChanged();
}

void TRemoteAccess::setIntroducerState(const State state)
{
    if (mState != State::PhoneConnected) {
        setState(state);
    }
}

void TRemoteAccess::connectIntroducer()
{
    setIntroducerState(State::Connecting);
    const int generation = mGeneration;
    // Taken here on the main thread; the callbacks run on libdatachannel's
    const std::weak_ptr<int> alive = mAlive;
    auto onMain = [this, alive, generation](std::function<void()> fn) {
        QMetaObject::invokeMethod(
                qApp,
                [this, alive, generation, fn = std::move(fn)]() {
                    if (alive.lock() && generation == mGeneration) {
                        fn();
                    }
                },
                Qt::QueuedConnection);
    };

    rtc::WebSocket::Configuration config;
    config.pingInterval = std::chrono::seconds(20);
    if (!mAuthorities.isEmpty()) {
        // Despite the name, PEM text is taken as the certificates themselves
        config.caCertificatePemFile = mAuthorities.toStdString();
    }
    mIntroducer = std::make_shared<rtc::WebSocket>(config);
    mIntroducer->onOpen([this, onMain]() {
        onMain([this]() {
            sendToIntroducer({{qsl("t"), qsl("register")}, {qsl("id"), mIdentity.id()}});
        });
    });
    mIntroducer->onClosed([this, onMain]() {
        onMain([this]() {
            retryIntroducer();
        });
    });
    mIntroducer->onError([this, onMain](const std::string& error) {
        const QString why = QString::fromStdString(error);
        onMain([this, why]() {
            //: Shown in the phone pairing dialog when the introducing server cannot be reached; %1 is libdatachannel's reason, in English, such as "TLS connection failed"
            setProblem(tr("The introducing server could not be reached: %1").arg(why));
        });
    });
    mIntroducer->onMessage([this, onMain](rtc::message_variant message) {
        if (!std::holds_alternative<std::string>(message)) {
            return;
        }
        const QJsonObject json = QJsonDocument::fromJson(QByteArray::fromStdString(std::get<std::string>(message))).object();
        onMain([this, json]() {
            if (json.isEmpty()) {
                qWarning() << "TRemoteAccess: the introducing server sent something that is not a JSON object";
                return;
            }
            introducerMessage(json);
        });
    });
    try {
        mIntroducer->open(webSocketUrl(mSettings.server).toStdString());
    } catch (const std::exception& e) {
        // An address libdatachannel cannot open now it will not open on a retry either
        //: Why playing from a phone cannot start: the introducing server's address could not be used; %1 is libdatachannel's reason, in English
        fail(tr("The introducing server's address cannot be used: %1").arg(QString::fromUtf8(e.what())));
    }
}

QByteArray TRemoteAccess::certificateAuthorities()
{
    // OpenSSL's own default store is empty where Mudlet bundles OpenSSL, as on macOS, while Qt finds the system's
    QByteArray pem;
    for (const QSslCertificate& authority : QSslConfiguration::systemCaCertificates()) {
        pem += authority.toPem();
    }
    return pem;
}

void TRemoteAccess::closeIntroducer()
{
    mpIntroducerPing->stop();
    if (mIntroducer) {
        mIntroducer->resetCallbacks();
        mIntroducer->close();
        mIntroducer.reset();
    }
}

void TRemoteAccess::retryIntroducer()
{
    if (mRetryQueued || !mSettings.enabled) {
        return;
    }
    mRetryQueued = true;
    setIntroducerState(State::Connecting);
    const int generation = mGeneration;
    QTimer::singleShot(mRetryMs, this, [this, generation]() {
        // A retry queued before a stop must not clear the flag of one queued after it
        if (generation != mGeneration) {
            return;
        }
        mRetryQueued = false;
        closeIntroducer();
        connectIntroducer();
    });
    mRetryMs = std::min(mRetryMs * 2, csmLongestRetryMs);
}

bool TRemoteAccess::sendToIntroducer(const QJsonObject& message)
{
    if (!mIntroducer || !mIntroducer->isOpen()) {
        return false;
    }
    try {
        // False only means queued behind what is still going out; a failure throws
        mIntroducer->send(QJsonDocument(message).toJson(QJsonDocument::Compact).toStdString());
        return true;
    } catch (const std::exception& e) {
        qWarning() << "TRemoteAccess: cannot send to the introducing server:" << e.what();
        return false;
    }
}

void TRemoteAccess::introducerMessage(const QJsonObject& message)
{
    const QString type = message.value(qsl("t")).toString();
    if (type == qsl("registered")) {
        // Only once registered, so a server that takes the socket and then drops it is not hammered
        mRetryMs = csmFirstRetryMs;
        setProblem({});
        setIntroducerState(State::Waiting);
        mpIntroducerPing->start();
        return;
    }
    if (type == qsl("pong")) {
        return;
    }
    if (type == qsl("offer")) {
        answerOffer(message.value(qsl("sid")).toString(), message.value(qsl("sdp")).toString(), message.value(qsl("mac")).toString());
        return;
    }
    if (type == qsl("error")) {
        //: Shown in the phone pairing dialog when the introducing server refuses this computer; %1 is the server's reason, in English
        setProblem(tr("The introducing server refused this computer: %1").arg(message.value(qsl("reason")).toString()));
        return;
    }
    qWarning().noquote() << "TRemoteAccess: the introducing server sent an unknown message type" << type;
}

void TRemoteAccess::answerOffer(const QString& sid, const QString& sdp, const QString& mac)
{
    // The fingerprint DTLS will hold the phone to, as libdatachannel reads it, so a server cannot have the pairing
    // checked on one line and the handshake on another
    const QString phoneFingerprint = TRemotePeer::offerFingerprint(sdp);
    if (phoneFingerprint.isEmpty()) {
        // Not "not-paired", which would have the phone scan the code again to no avail
        sendToIntroducer({{qsl("t"), qsl("reject")}, {qsl("sid"), sid}, {qsl("reason"), qsl("bad-offer")}});
        qWarning() << "TRemoteAccess: refused an offer without exactly one sha-256 fingerprint in it";
        //: Shown in the phone pairing dialog when a request to connect cannot be checked against the pairing, as with one from an outdated phone app or one forged by the introducing server
        setProblem(tr("A request to connect was refused because it could not be checked against this computer's pairing code. If it came from your phone, update the app there."));
        return;
    }
    if (!mIdentity.verify(phoneFingerprint, mac)) {
        sendToIntroducer({{qsl("t"), qsl("reject")}, {qsl("sid"), sid}, {qsl("reason"), qsl("not-paired")}});
        //: Shown in the phone pairing dialog when a phone that has not scanned this computer's current code tries to connect
        setProblem(tr("A phone that is not paired with this computer tried to connect. Scan the code above with it to pair it."));
        return;
    }
    // The phone playing keeps its place until a newer one has opened its channel: an offer replayed by whoever saw it
    // pass carries a genuine mac, but only the phone's own key can finish its handshake
    delete mpPendingPeer;
    auto* pPeer = new TRemotePeer(mIdentity, mIceServers, mSettings.udpPort, this);
    mpPendingPeer = pPeer;
    connect(pPeer, &TRemotePeer::opened, this, [this, pPeer]() {
        peerOpened(pPeer);
    });
    connect(pPeer, &TRemotePeer::finished, this, [this, pPeer](const QString& why) {
        peerFinished(pPeer, why);
    });
    connect(pPeer, &TRemotePeer::frameReceived, this, [this, pPeer](const QByteArray& json) {
        if (mpPeer == pPeer && mpEngine) {
            mpEngine->receive(json);
        }
    });
    connect(pPeer, &TRemotePeer::drained, this, [this, pPeer]() {
        if (mpPeer == pPeer && mpEngine) {
            mpEngine->channelDrained();
        }
    });
    const QPointer<TRemotePeer> peer = pPeer;
    const bool started = pPeer->start(sdp, [this, sid, peer](const QString& answer) {
        if (!sendToIntroducer({{qsl("t"), qsl("answer")}, {qsl("sid"), sid}, {qsl("sdp"), answer}}) && peer) {
            //: Why a phone could not connect to this Mudlet: the answer to it could not be passed on. It ends a longer sentence, so it starts in lower case and has no final full stop
            peer->finish(tr("the introducing server was out of reach when answering the phone"));
        }
    });
    if (!started) {
        sendToIntroducer({{qsl("t"), qsl("reject")}, {qsl("sid"), sid}, {qsl("reason"), qsl("pc-error")}});
    }
}

void TRemoteAccess::peerOpened(TRemotePeer* pPeer)
{
    if (mpPendingPeer != pPeer || !mpEngine) {
        return;
    }
    mpPendingPeer = nullptr;
    // One phone at a time, as the protocol has one UI on each channel: the newest takes over
    if (mpPeer) {
        mpEngine->detach(mpPeer);
        // Told why, so that its app stops taking the game back; deleted a moment later, as a closed connection no longer
        // resends what the network lost
        const QJsonObject replaced{{qsl("t"), qsl("error")}, {qsl("message"), qsl("another phone took over")}, {qsl("reason"), qsl("replaced")}};
        mpPeer->sendFrame(QJsonDocument(replaced).toJson(QJsonDocument::Compact));
        QTimer::singleShot(csmReplacedGraceMs, mpPeer, &QObject::deleteLater);
    }
    mpPeer = pPeer;
    mpEngine->attach(pPeer);
    mPath = pPeer->path();
    setProblem({});
    setState(State::PhoneConnected);
}

void TRemoteAccess::peerFinished(TRemotePeer* pPeer, const QString& why)
{
    if (mpEngine) {
        mpEngine->detach(pPeer);
    }
    pPeer->deleteLater();
    if (pPeer == mpPendingPeer) {
        mpPendingPeer = nullptr;
        //: Shown in the phone pairing dialog after a phone could not connect; %1 says why, such as "no direct route to the phone was found within 30 seconds"
        setProblem(tr("A phone could not connect: %1.").arg(why));
        return;
    }
    if (pPeer != mpPeer) {
        return;
    }
    mpPeer = nullptr;
    mPath.clear();
    //: Shown in the phone pairing dialog after a phone's connection ended; %1 says why, such as "the phone left"
    setProblem(tr("The last phone connection ended: %1.").arg(why));
    setState(mIntroducer && mIntroducer->isOpen() ? State::Waiting : State::Connecting);
}

void TRemoteAccess::followActiveProfile()
{
    if (!mpEngine) {
        return;
    }
    if (mudlet* pMudlet = mudlet::self()) {
        mpEngine->setFront(pMudlet->getActiveHost());
    }
}

QString TRemoteAccess::pairingUrl() const
{
    const QString webSocket = webSocketUrl(mSettings.server);
    // Only while running: once stopped or failed, the identity in memory may be one another Mudlet has since replaced
    const bool running = mState == State::Connecting || mState == State::Waiting || mState == State::PhoneConnected;
    if (!running || webSocket.isEmpty() || !mIdentity.loaded()) {
        return {};
    }
    // As the phone page and app read it: the introducing server, this PC's id, its fingerprint and the secret
    const QJsonObject pairing{{qsl("s"), webSocket}, {qsl("id"), mIdentity.id()}, {qsl("fp"), mIdentity.fingerprint()}, {qsl("k"), QString::fromLatin1(mIdentity.secret().toBase64(csmBase64Url))}};
    return qsl("%1/#%2").arg(withoutTrailingSlashes(mSettings.server), QString::fromLatin1(QJsonDocument(pairing).toJson(QJsonDocument::Compact).toBase64(csmBase64Url)));
}

bool TRemoteAccess::forgetPairedPhones()
{
    const bool running = mSettings.enabled;
    stop();
    // A Mudlet still answering with the old pairing would go on letting the forgotten phones in until it restarted
    QLockFile runningLock(qsl("%1/running.lock").arg(mDir));
    QDir().mkpath(mDir);
    if (!runningLock.tryLock(0)) {
        if (runningLock.error() == QLockFile::LockFailedError) {
            //: Why the phones paired with this computer could not be forgotten: another Mudlet is using the pairing right now
            fail(tr("Another Mudlet on this computer is letting phones play through it: forget the paired phones there."));
        } else {
            //: Why the phones paired with this computer could not be forgotten: the folder holding the pairing cannot be written to; %1 is the folder
            fail(tr("The folder %1 cannot be written to, so the paired phones are not forgotten.").arg(QDir::toNativeSeparators(mDir)));
        }
        return false;
    }
    const QString error = mIdentity.renew(mDir);
    runningLock.unlock();
    if (!error.isEmpty() || !mIdentity.loaded()) {
        //: Why the phones paired with this computer could not be forgotten; %1 says why, in English
        fail(tr("New pairing details could not be made: %1").arg(error));
        return false;
    }
    if (running) {
        start();
    }
    return true;
}

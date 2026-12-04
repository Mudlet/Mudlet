/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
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

// A connection attempt that is refused never reaches the connected state, and Qt only signals a
// disconnection for a socket that did reach it. These connect a real profile to a port nothing is
// listening on and assert that the player is told, that scripts hear about it, and that a profile
// set to reconnect automatically tries again.

#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <QtNetwork/QHostInfo>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#if !defined(QT_NO_SSL)
#include <QtNetwork/QSslCertificate>
#include <QtNetwork/QSslKey>
#include <QtNetwork/QSslSocket>
#endif
#include <chrono>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "THyperlinkCompactManager.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

#include "GroupedTest.h"
#if !defined(QT_NO_SSL)
#include "LoopbackTlsCertificate.h"
#endif

using namespace std::chrono_literals;

// Answers with TLS when asked to, presenting the self-signed loopback certificate.
class LoopbackServer : public QTcpServer
{
    Q_OBJECT

public:
    using QTcpServer::QTcpServer;
    void setTls(bool tls) { mTls = tls; }

protected:
    void incomingConnection(qintptr socketDescriptor) override
    {
#if !defined(QT_NO_SSL)
        if (mTls) {
            auto* socket = new QSslSocket(this);
            if (!socket->setSocketDescriptor(socketDescriptor)) {
                delete socket;
                return;
            }
            socket->setLocalCertificate(QSslCertificate(QByteArray(csmLoopbackCertificatePem)));
            socket->setPrivateKey(QSslKey(QByteArray(csmLoopbackPrivateKeyPem), QSsl::Rsa));
            socket->startServerEncryption();
            addPendingConnection(socket);
            return;
        }
#endif
        QTcpServer::incomingConnection(socketDescriptor);
    }

private:
    bool mTls = false;
};

// A game that says nothing and only counts who arrives. It can be taken off the air and put back
// on the same port, which is how a game that is down and then comes back is played out here.
class SilentGameServer : public QObject
{
    Q_OBJECT

public:
    explicit SilentGameServer(QObject* parent = nullptr)
    : QObject(parent)
    {
        connect(&mServer, &QTcpServer::newConnection, this, &SilentGameServer::onNewConnection);
    }

    // Ephemeral port so parallel worktree runs never collide. The port is kept because close()
    // forgets it and restart() needs it.
    bool start()
    {
        const bool listening = mServer.listen(QHostAddress::LocalHost, 0);
        mPort = mServer.serverPort();
        return listening;
    }
    // The same port again, so a connection that was refused can be retried into a game that is up.
    // Retried for a moment because a connection closed on that port can hold it in TIME_WAIT,
    // which Windows - unlike the platforms that set SO_REUSEADDR - refuses to bind over.
    bool restart()
    {
        QElapsedTimer waited;
        waited.start();
        while (!mServer.listen(QHostAddress::LocalHost, mPort)) {
            if (waited.durationElapsed() > 5s) {
                return false;
            }
            QTest::qWait(100ms);
        }
        return true;
    }
    void stop() { mServer.close(); }

    quint16 serverPort() const { return mPort; }
    int connectionCount() const { return mConnectionCount; }

    // Bytes to answer the next connection with. Plain text where TLS is expected is what fails a
    // secure handshake outright, rather than leaving it waiting.
    void setGreeting(const QByteArray& greeting) { mGreeting = greeting; }
    void setTls(bool tls) { mServer.setTls(tls); }

    // Plain text sent after the client has already started its handshake, so a test can act before it fails.
    void sendToClient(const QByteArray& bytes)
    {
        if (mClient) {
            mClient->write(bytes);
            mClient->flush();
        }
    }

    // The game dropping the player, which is how most disconnections actually happen.
    void dropClient()
    {
        if (mClient) {
            mClient->disconnectFromHost();
        }
    }

private slots:
    void onNewConnection()
    {
        QTcpSocket* client = mServer.nextPendingConnection();
        if (!client) {
            return;
        }
        ++mConnectionCount;
        mClient = client;
        connect(client, &QTcpSocket::disconnected, client, &QObject::deleteLater);
        if (!mGreeting.isEmpty()) {
            client->write(mGreeting);
            client->flush();
        }
    }

private:
    LoopbackServer mServer;
    QPointer<QTcpSocket> mClient;
    QByteArray mGreeting;
    quint16 mPort = 0;
    int mConnectionCount = 0;
};

class TelnetConnectFailureTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    SilentGameServer* mpServer = nullptr;
    const QString mHostname = qsl("Test-TelnetConnectFailure");
    const QString mLocalhost = qsl("localhost");
    const QString mUnknownServer = qsl("no-such-game.invalid");
    quint16 mPort = 0;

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
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new SilentGameServer(qApp);
        QVERIFY2(mpServer->start(), "SilentGameServer failed to bind a loopback port");
        mPort = mpServer->serverPort();
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        // These assert on messages Mudlet writes, so they have to be the English ones whatever
        // the machine running them is set to.
        mudlet::self()->setInterfaceLanguage(qsl("en_US"));
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mHostname);
    }

    void cleanup()
    {
        delete mpServer;
        mpServer = nullptr;
        delete mudlet::self();
        deleteProfileDirectory(mHostname);
    }

    // The control for the two below: unless a connection that is made puts its own text on screen
    // and raises its own event where this test can see them, their absence proves nothing.
    void test_aConnectionThatIsMadeIsReportedAndRaisesItsEvent()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(recordEvents(host));

        // Connected again because the profile's first connection was made before there was any
        // script listening for the event it raised.
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        host->mTelnet.reconnect();
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->connectionCount() > 1;
                         },
                         8s),
                 "the profile did not connect to the stub a second time");

        QVERIFY2(waitForTextInBuffer(host, qsl("connection made")), "a connection that was made put nothing on screen, so this test cannot see connection messages at all");
        QVERIFY2(waitForRecordedEvent(host, qsl("sysConnectionEvent")), "sysConnectionEvent was not seen, so this test cannot see connection events at all");
    }

    // Nothing is listening, so the player is left looking at "Attempting an open connection..."
    // with no idea that it is never going to happen.
    void test_aRefusedConnectionIsReported()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(bufferContains(host, qsl("connection made")), "the control text is missing, so an absent failure message would prove nothing");

        const quint16 deadPort = connectToADeadPort(host);
        QVERIFY(deadPort);

        QVERIFY2(waitForTextInBuffer(host, qsl("Unable to connect")), "the failed connection attempt was never reported to the player");

        // On that line and not merely somewhere in the buffer: the message announcing the attempt
        // named the same port a moment earlier, and would answer for this on its own.
        QVERIFY2(lineContaining(host, qsl("Unable to connect")).contains(QString::number(deadPort)), "the failure message does not say which server could not be reached");
    }

    // A refusal means the game is down or the port is wrong, and blaming the internet connection
    // sends a new player looking in the wrong place.
    void test_aRefusedConnectionSaysTheGameIsNotAcceptingConnections()
    {
        Host* host = startProfile();
        QVERIFY(host);

        const quint16 deadPort = connectToADeadPort(host);
        QVERIFY(deadPort);

        QVERIFY2(waitForTextInBuffer(host, qsl("Unable to connect")), "the failed connection attempt was never reported to the player");
        QVERIFY2(bufferContains(host, qsl("isn't accepting connections on port %1").arg(deadPort)), "a refused connection did not say the game is not accepting connections on that port");
        QVERIFY2(!bufferContains(host, qsl("Check your internet connection")), "a refused connection was blamed on the internet connection");
    }

    void test_anUnknownServerNameSaysNoSuchServerCouldBeFound()
    {
        if (!resolverReportsUnknownServerAsNotFound()) {
            QSKIP("this machine's resolver does not report a .invalid name as not found");
        }
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");

        host->mTelnet.connectIt(mUnknownServer, mPort);

        QVERIFY2(waitForTextInBuffer(host, qsl("Unable to connect")), "the failed name lookup was never reported to the player");
        QVERIFY2(lineContaining(host, qsl("Unable to connect")).contains(qsl("no server by that name could be found")), "the main console did not say the server name could not be found");
        QVERIFY2(bufferContains(host, qsl("Check the spelling of the server address")), "the player was not pointed at the spelling of the server address");
    }

#if !defined(QT_NO_SSL)
    // A game that takes the connection but never answers the secure handshake: nothing times that
    // out, so the player is pointed at the setting rather than told to wait.
    void test_aConnectionLeftUnansweredIsNoticedOnce()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        QVERIFY2(host->mTelnet.mConnectionUnansweredNoticeDelay == 15s, "an unanswered connection is no longer noticed after 15s");
        host->mTelnet.mConnectionUnansweredNoticeDelay = 300ms;

        host->mSslTsl = true;
        host->mTelnet.connectIt(mLocalhost, mPort);

        QVERIFY2(waitForTextInBuffer(host, qsl("answered, but the secure connection has not been set up yet")), "a secure handshake left unanswered was never noticed");
        QVERIFY2(!bufferContains(host, qsl("Still waiting for")), "a game that answered was said to be keeping the player waiting");
        QTest::qWait(1s);
        QCOMPARE(countLines(host, qsl("answered, but")), 1);
    }
#endif

    // With both address families dialled, the one that fails last must not hide a refusal by the
    // other: a game refusing on IPv4 behind a broken IPv6 route is a game that is down, not an
    // internet connection to check. Both failures come from one socket here, so loopback can play it.
    void test_aRefusalIsNotHiddenByTheOtherAddressFamilyFailingLater()
    {
        if (!resolverReportsUnknownServerAsNotFound()) {
            QSKIP("this machine's resolver does not report a .invalid name as not found");
        }
        Host* host = startProfile();
        QVERIFY(host);
        const quint16 deadPort = connectToADeadPort(host);
        QVERIFY(deadPort);
        QVERIFY2(waitForTextInBuffer(host, qsl("Unable to connect")), "the control refusal was never reported");
        const int failuresBefore = countLines(host, qsl("Unable to connect"));

        cTelnet& telnet = host->mTelnet;
        telnet.mPendingConnectionAttempts = 2;
        telnet.mConnectError = QAbstractSocket::UnknownSocketError;
        telnet.mConnectErrorString.clear();
        telnet.mSocket_ipV4.connectToHost(QHostAddress::LocalHost, deadPort);
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return telnet.mPendingConnectionAttempts == 1;
                         },
                         8s),
                 "the first address family's refusal was never counted");
        telnet.mSocket_ipV4.connectToHost(mUnknownServer, deadPort);

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("Unable to connect")) > failuresBefore;
                         },
                         20s),
                 "the attempt's failure was never reported");
        QCOMPARE(countLines(host, qsl("isn't accepting connections on port %1").arg(deadPort)), 2);
        QVERIFY2(!bufferContains(host, qsl("No server called")), "the later failure hid the refusal");
    }

#if !defined(QT_NO_SSL)
    // Disconnect cannot stop a dial Qt has already started, so the attempt runs on and only its
    // cancelled notice keeps the player from being told Mudlet is still waiting on it.
    void test_aDisconnectDuringAStuckAttemptCallsTheNoticeOff()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        host->mTelnet.mConnectionUnansweredNoticeDelay = 300ms;
        const int connectionsBefore = mpServer->connectionCount();

        host->mSslTsl = true;
        host->mTelnet.connectIt(mLocalhost, mPort);
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->connectionCount() > connectionsBefore;
                         },
                         8s),
                 "the stub was never reached");
        host->mTelnet.disconnectIt();
        QVERIFY2(host->mTelnet.mPendingConnectionAttempts > 0, "the attempt ended with the disconnect, so this proves nothing about the notice");

        QTest::qWait(1s);
        QVERIFY2(!bufferContains(host, qsl("Still waiting for")), "an attempt the player disconnected from was noticed as still waiting");
        QVERIFY2(!bufferContains(host, qsl("answered, but")), "an attempt the player disconnected from was noticed as still waiting");
    }
#endif

    // Loopback can refuse but not time out or lose its route, so this advice is asked for directly.
    void test_aTimeoutOrLostNetworkPointsAtTheInternetConnection()
    {
        Host* host = startProfile();
        QVERIFY(host);
        for (const auto error : {QAbstractSocket::SocketTimeoutError, QAbstractSocket::NetworkError}) {
            const QString advice = host->mTelnet.connectionFailureAdvice(error);
            QVERIFY2(advice.contains(qsl("Check your internet connection. If it is working")), qPrintable(advice));
            QVERIFY2(!advice.contains(qsl("isn't accepting connections")), qPrintable(advice));
        }
        QVERIFY(host->mTelnet.connectionFailureAdvice(QAbstractSocket::ConnectionRefusedError).contains(qsl("isn't accepting connections")));
    }

    // Behind a proxy the local lookup says nothing about the spelling: the proxy may know the name.
    void test_anUnknownServerNameViaAProxyIsNotBlamedOnTheSpelling()
    {
        if (!resolverReportsUnknownServerAsNotFound()) {
            QSKIP("this machine's resolver does not report a .invalid name as not found");
        }
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        host->mUseProxy = true;
        host->mProxyAddress = qsl("127.0.0.1");
        host->mProxyPort = mPort;

        host->mTelnet.connectIt(mUnknownServer, mPort);

        QVERIFY2(waitForTextInBuffer(host, qsl("Unable to connect")), "the failed name lookup was never reported to the player");
        QVERIFY2(host->mTelnet.mConnectViaProxy, "the profile did not dial through the proxy, so this proves nothing");
        QVERIFY2(!bufferContains(host, qsl("no server by that name")), "a name looked up for a proxied connection was blamed on its spelling");
    }

    // The notice is for an attempt still underway, so one that ended either way calls it off.
    void test_aConnectionThatEndsIsNotNoticedAsUnanswered()
    {
        Host* host = startProfile();
        QVERIFY(host);
        // Counted from where each attempt ends, as Windows takes a second or two to refuse a loopback port
        host->mTelnet.mConnectionUnansweredNoticeDelay = 300ms;

        QVERIFY(connectToADeadPort(host));
        QVERIFY2(waitForTextInBuffer(host, qsl("Unable to connect")), "the connection attempt did not fail");
        QVERIFY2(!host->mTelnet.mTimerConnectionUnanswered->isActive(), "a connection attempt that failed left its notice to come");
        const int noticesAfterTheFailure = countLines(host, qsl("Still waiting for"));
        QTest::qWait(1s);
        QCOMPARE(countLines(host, qsl("Still waiting for")), noticesAfterTheFailure);

        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        const int connectionsBefore = countLines(host, qsl("connection made"));
        host->mTelnet.connectIt(mLocalhost, mPort);
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("connection made")) > connectionsBefore;
                         },
                         8s),
                 "the profile never reconnected to the stub");
        QVERIFY2(!host->mTelnet.mTimerConnectionUnanswered->isActive(), "a connection that was made left its notice to come");
        const int noticesAfterTheConnection = countLines(host, qsl("Still waiting for"));
        QTest::qWait(1s);
        QCOMPARE(countLines(host, qsl("Still waiting for")), noticesAfterTheConnection);
    }

    // Scripts learn that the profile is offline from sysDisconnectionEvent, and a connection that
    // was never made leaves them just as offline as one that was lost.
    void test_aRefusedConnectionRaisesTheDisconnectionEvent()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(recordEvents(host));

        QVERIFY(connectToADeadPort(host));

        QVERIFY2(waitForRecordedEvent(host, qsl("sysDisconnectionEvent")), "a connection attempt that failed raised no event, so scripts never hear about it");
    }

    // A game that is down refuses every connection instantly. Without noticing that, "Reconnect
    // automatically" gets one attempt and then gives up for good.
    void test_reconnectAutomaticallyTriesAgainAfterARefusedConnection()
    {
        Host* host = startProfile();
        QVERIFY(host);
        host->mTelnet.setAutoReconnect(true);
        QVERIFY2(host->mTelnet.mFailedConnectionRetryDelay == 5s, "a profile that reconnects automatically no longer waits 5s before its first retry");
        host->mTelnet.mFailedConnectionRetryDelay = 200ms;

        const int connectionsBefore = mpServer->connectionCount();
        // The game goes down, and the profile's attempt to reach it is refused.
        mpServer->stop();
        const quint16 deadPort = connectToADeadPort(host, mpServer->serverPort());
        QVERIFY(deadPort);
        QVERIFY2(waitForTextInBuffer(host, qsl("Unable to connect")), "the connection attempt did not fail, so a retry proves nothing");
        QVERIFY2(waitForTextInBuffer(host, qsl("Trying again")), "no retry was announced to the player");

        // The game comes back up, and nothing in this test asks for another connection.
        QVERIFY2(mpServer->restart(), "the stub could not take its port back");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->connectionCount() > connectionsBefore;
                         },
                         30s),
                 "the profile never tried the game again, so reconnecting automatically is a single attempt");
    }

    // Reconnecting automatically is for a game that comes back, not for one the player has just
    // walked away from.
    void test_aDisconnectDuringTheRetryWaitCallsTheRetryOff()
    {
        Host* host = startProfile();
        QVERIFY(host);
        host->mTelnet.setAutoReconnect(true);

        mpServer->stop();
        QVERIFY(connectToADeadPort(host, mpServer->serverPort()));
        QVERIFY2(waitForTextInBuffer(host, qsl("Trying again")), "no retry was scheduled, so calling one off proves nothing");
        QVERIFY(host->mTelnet.mTimerFailedConnectionRetry && host->mTelnet.mTimerFailedConnectionRetry->isActive());
        const std::chrono::milliseconds retryDueIn = host->mTelnet.mTimerFailedConnectionRetry->remainingTimeAsDuration();
        QElapsedTimer sinceRetryScheduled;
        sinceRetryScheduled.start();

        host->mTelnet.disconnectIt();

        // An attempt already under way cannot be called off - neither a name lookup nor a connect
        // in progress can be taken back - so it is given time to run out while the port is still
        // dead. Without this it is that attempt, and not a retry, that reaches the game below.
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return host->mTelnet.getConnectionState() == QAbstractSocket::UnconnectedState;
                         },
                         20s),
                 "the profile was still trying to connect long after the disconnect");
        QTest::qWait(3s);

        const int connectionsBefore = mpServer->connectionCount();
        QVERIFY2(mpServer->restart(), "the stub could not take its port back");
        const auto sinceScheduled = std::chrono::duration_cast<std::chrono::milliseconds>(sinceRetryScheduled.durationElapsed());
        QVERIFY2(sinceScheduled < retryDueIn, "the game came back after the retry was due, so a retry left running would have missed it");
        QTest::qWait(retryDueIn - sinceScheduled + host->mTelnet.mFailedConnectionRetryDelay);
        QCOMPARE(mpServer->connectionCount(), connectionsBefore);
    }

    // A script that reconnects from sysDisconnectionEvent starts its attempt before the failure it
    // was told of decides whether to retry, and that decision is still the player's to make.
    void test_aCalledOffAttemptIsNotRetriedWhenAScriptReconnectsFromItsEvent()
    {
        Host* host = startProfile();
        QVERIFY(host);
        host->mTelnet.setAutoReconnect(true);
        host->mTelnet.mFailedConnectionRetryDelay = 200ms;

        QVERIFY(disconnectAndWait(host));
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("local handler\n"
                                                                       "handler = registerAnonymousEventHandler(\"sysDisconnectionEvent\", function()\n"
                                                                       "  killAnonymousEventHandler(handler)\n"
                                                                       "  connectToServer(\"127.0.0.1\", %1)\n"
                                                                       "end)")
                                                                           .arg(mpServer->serverPort())));
        const int connectionsBefore = mpServer->connectionCount();
        // A refused local dial fails inside connectToHost(), too fast to call off, so this sets up
        // what a Disconnect during a slower dial leaves behind and then ends that dial
        host->mTelnet.mDontReconnect = true;
        host->mTelnet.handleFailedConnection();

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->connectionCount() > connectionsBefore;
                         },
                         10s),
                 "the script's own connection never reached the game");
        QTest::qWait(2s);
        QVERIFY2(!bufferContains(host, qsl("Trying again")), "the attempt the player called off was scheduled to be tried again");
        QCOMPARE(mpServer->connectionCount(), connectionsBefore + 1);
        QCOMPARE(host->mTelnet.getConnectionState(), QAbstractSocket::ConnectedState);
    }

    // A script that answers a failure by calling disconnect() and then connecting again leaves no
    // flag for the failure to read, so it has to see the new attempt itself before arming a retry
    void test_aFailureIsNotRetriedWhenAScriptHasAlreadyDialledAgain()
    {
        Host* host = startProfile();
        QVERIFY(host);
        host->mTelnet.setAutoReconnect(true);
        host->mTelnet.mFailedConnectionRetryDelay = 200ms;

        const quint16 deadPort = connectToADeadPort(host);
        QVERIFY(deadPort);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("local handler\n"
                                                                       "handler = registerAnonymousEventHandler(\"sysDisconnectionEvent\", function()\n"
                                                                       "  killAnonymousEventHandler(handler)\n"
                                                                       "  disconnect()\n"
                                                                       "  connectToServer(\"127.0.0.1\", %1)\n"
                                                                       "end)")
                                                                           .arg(mpServer->serverPort())));
        const int connectionsBefore = mpServer->connectionCount();
        QVERIFY2(waitForTextInBuffer(host, qsl("Unable to connect")), "the connection attempt did not fail");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->connectionCount() > connectionsBefore;
                         },
                         10s),
                 "the script's own connection never reached the game");
        QTest::qWait(2s);
        QVERIFY2(!bufferContains(host, qsl("Trying again")), "a retry was scheduled on top of the script's own attempt");
        QCOMPARE(mpServer->connectionCount(), connectionsBefore + 1);
        QCOMPARE(host->mTelnet.getConnectionState(), QAbstractSocket::ConnectedState);
    }

    // Every ordinary disconnection reaches the new error handling as well, because Qt reports the
    // remote host closing as a socket error before it signals the disconnection. Those already
    // have their own message and their own event, and must not collect a second of either.
    void test_aGameDroppingTheConnectionIsNotReportedAsAFailureToConnect()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(recordEvents(host));

        mpServer->dropClient();
        QVERIFY2(waitForTextInBuffer(host, qsl("- Disconnected")), "the profile never noticed the game dropping the connection");

        QTest::qWait(1s);
        QVERIFY2(!bufferContains(host, qsl("Unable to connect")), "a connection the game dropped was reported as a failure to connect as well");
        QCOMPARE(recordedEventCount(host, qsl("sysDisconnectionEvent")), 1);
    }

    // After the first five seconds, which blame a close on the login being rejected
    void test_aGameClosingAnEstablishedConnectionSaysSoAndHowToReconnect()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QTest::qWait(5500ms);

        const int closedBefore = countLines(host, qsl("Disconnected - the game closed the connection."));
        const int hintsBefore = countLines(host, qsl("Games ▸ Reconnect"));
        const int endingsBefore = countLines(host, qsl("Connection time:"));
        mpServer->dropClient();
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("Connection time:")) > endingsBefore;
                         },
                         20s),
                 "the profile never noticed the game dropping the connection");
        QVERIFY2(countLines(host, qsl("Disconnected - the game closed the connection.")) == closedBefore + 1, qPrintable(lineContaining(host, qsl("- Disconnected"))));
        QVERIFY2(!bufferContains(host, qsl("remote host closed")), "the socket's own wording was shown as well");
        QVERIFY2(countLines(host, qsl("Games ▸ Reconnect")) == hintsBefore + 1, "the player was not told how to connect again");
    }

    void test_noReconnectHintWhileMudletIsAlreadyReconnecting()
    {
        Host* host = startProfile();
        QVERIFY(host);
        const auto dropAndWaitForTheEnding = [&]() {
            const int endingsBefore = countLines(host, qsl("Connection time:"));
            mpServer->dropClient();
            return QTest::qWaitFor(
                    [&]() {
                        return countLines(host, qsl("Connection time:")) > endingsBefore;
                    },
                    20s);
        };
        const auto waitForAConnection = [&](const int connectionsBefore) {
            return QTest::qWaitFor(
                    [&]() {
                        return mpServer->connectionCount() > connectionsBefore && host->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState;
                    },
                    20s);
        };
        const int hintsBefore = countLines(host, qsl("Games ▸ Reconnect"));

        int connectionsBefore = mpServer->connectionCount();
        const int endingsBefore = countLines(host, qsl("Connection time:"));
        host->mTelnet.reconnect();
        QVERIFY2(waitForAConnection(connectionsBefore), "reconnecting never reached the game");
        QVERIFY2(countLines(host, qsl("Connection time:")) > endingsBefore, "reconnecting did not end the connection it replaced, so this proves nothing");
        QVERIFY2(countLines(host, qsl("Games ▸ Reconnect")) == hintsBefore, "the player was told to reconnect while reconnecting");

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("local handler\n"
                                                                       "handler = registerAnonymousEventHandler(\"sysDisconnectionEvent\", function()\n"
                                                                       "  killAnonymousEventHandler(handler)\n"
                                                                       "  connectToServer(\"127.0.0.1\", %1)\n"
                                                                       "end)")
                                                                           .arg(mpServer->serverPort())));
        connectionsBefore = mpServer->connectionCount();
        QVERIFY2(dropAndWaitForTheEnding(), "the profile never noticed the game dropping the connection");
        QVERIFY2(waitForAConnection(connectionsBefore), "the script's own connection never reached the game");
        QVERIFY2(countLines(host, qsl("Games ▸ Reconnect")) == hintsBefore, "the player was told to reconnect while a script already was");

        host->mTelnet.setAutoReconnect(true);
        QTest::qWait(5500ms);
        connectionsBefore = mpServer->connectionCount();
        QVERIFY2(dropAndWaitForTheEnding(), "the profile never noticed the game dropping the connection");
        QVERIFY2(waitForAConnection(connectionsBefore), "the automatic reconnection never reached the game");
        host->mTelnet.setAutoReconnect(false);
        QVERIFY2(countLines(host, qsl("Games ▸ Reconnect")) == hintsBefore, "the player was told to reconnect while Mudlet already was");
    }

    void test_aScriptReconnectingFromItsEventKeepsTheReasonAndIsNotDialledOver()
    {
        Host* host = startProfile();
        QVERIFY(host);
        host->mTelnet.setAutoReconnect(true);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("local handler\n"
                                                                       "handler = registerAnonymousEventHandler(\"sysDisconnectionEvent\", function()\n"
                                                                       "  killAnonymousEventHandler(handler)\n"
                                                                       "  reconnect()\n"
                                                                       "end)")));
        QTest::qWait(5500ms);

        QSignalSpy dials(&host->mTelnet, &cTelnet::signal_connecting);
        const int connectionsBefore = mpServer->connectionCount();
        const int closedBefore = countLines(host, qsl("Disconnected - the game closed the connection."));
        const int endingsBefore = countLines(host, qsl("Connection time:"));
        // A dial made before the connection time is shown is the handler's; the automatic reconnect comes after it
        bool dialledByTheScript = false;
        QObject dialWatch;
        connect(&host->mTelnet, &cTelnet::signal_connecting, &dialWatch, [&]() {
            dialledByTheScript = countLines(host, qsl("Connection time:")) == endingsBefore;
        });
        mpServer->dropClient();
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->connectionCount() > connectionsBefore && host->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState;
                         },
                         20s),
                 "the script's own connection never reached the game");
        host->mTelnet.setAutoReconnect(false);
        QVERIFY2(countLines(host, qsl("Disconnected - the game closed the connection.")) == closedBefore + 1, qPrintable(lineContaining(host, qsl("- Disconnected"))));
        QVERIFY2(!bufferContains(host, qsl("rejected by server")), "a connection of over five seconds was reported as a rejected login");
        QCOMPARE(dials.count(), 1);
        QVERIFY2(dialledByTheScript, "the one dial was the automatic reconnect, not the script's");
    }

    // The failure path must stay out of the way of a disconnect the player asked for, which
    // already has its own messages.
    void test_aDisconnectTheUserAskedForIsNotReportedAsAFailureToConnect()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(recordEvents(host));

        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        QVERIFY2(waitForTextInBuffer(host, qsl("Disconnected, as requested")), "the disconnect the user asked for was not reported as such");

        QTest::qWait(1s);
        QVERIFY2(!bufferContains(host, qsl("Unable to connect")), "a disconnect the user asked for was reported as a failure to connect as well");
        QCOMPARE(recordedEventCount(host, qsl("sysDisconnectionEvent")), 1);
    }

    // A connection of 24 hours or more must keep its whole days rather than wrap at 24 hours
    void test_aConnectionTimeOfADayOrMoreKeepsItsDays()
    {
        QCOMPARE(cTelnet::connectionTimeText(std::chrono::milliseconds(23h + 59min + 59s + 999ms).count()), QTime(23, 59, 59, 999).toString(cTelnet::tr("hh:mm:ss.zzz")));
        QCOMPARE(cTelnet::connectionTimeText(std::chrono::milliseconds(25h + 2s).count()), cTelnet::tr("%n day(s), %1", nullptr, 1).arg(QTime(1, 0, 2).toString(cTelnet::tr("hh:mm:ss.zzz"))));
        QCOMPARE(cTelnet::connectionTimeText(std::chrono::milliseconds(24h * 40).count()), cTelnet::tr("%n day(s), %1", nullptr, 40).arg(QTime(0, 0).toString(cTelnet::tr("hh:mm:ss.zzz"))));
    }

    void test_osc8PresetsEndWithTheConnection()
    {
        Host* host = startProfile();
        QVERIFY(host);
        THyperlinkCompactManager& compact = host->mainConsoleView()->getHyperlinkCompactManager();

        QByteArray definition = "\x1b]8;;preset:danger?config=%7B%22s%22%3A%7B%22c%22%3A%22red%22%7D%7D\x1b\\\x1b]8;;\x1b\\\r\n";
        host->mTelnet.loopbackTest(definition);
        QTRY_VERIFY2(compact.hasPreset(qsl("danger")), "the preset was never defined, so its absence later would prove nothing");

        QByteArray link = "\x1b]8;;send:look?preset=danger\x1b\\PRINTED_LINK\x1b]8;;\x1b\\\r\n";
        host->mTelnet.loopbackTest(link);
        TBuffer& buffer = host->mainConsoleView()->buffer;
        int printedLine = -1;
        QTRY_VERIFY2(([&]() {
                         for (int line = buffer.getLastLineNumber(); line >= 0 && printedLine < 0; --line) {
                             if (buffer.line(line).contains(qsl("PRINTED_LINK"))) {
                                 printedLine = line;
                             }
                         }
                         return printedLine >= 0;
                     }()),
                     "the link using the preset was never printed");
        const QColor printedColor = buffer.buffer.at(printedLine).at(0).foreground();
        QCOMPARE(printedColor, QColor(Qt::red));

        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        QVERIFY2(!compact.hasPreset(qsl("danger")), "the preset outlived the connection that defined it");
        QCOMPARE(buffer.buffer.at(printedLine).at(0).foreground(), printedColor);
    }

#if !defined(QT_NO_SSL)
    // A secure connection to a game that speaks plain telnet on that port does reach the game, so
    // Qt signals the disconnection that follows the failed handshake and that is what reports it.
    // The error the handshake raises must not be taken for a connection that was never made.
    void test_aFailedSecureHandshakeIsReportedOnlyOnce()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(recordEvents(host));
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");

        // Counted, not looked for: the disconnect above has already put that text on screen once.
        const int disconnectsBefore = countLines(host, qsl("- Disconnected"));

        // Plain telnet where the client is expecting TLS, which is what fails the handshake.
        mpServer->setGreeting(QByteArray("Welcome to the game.\r\n"));
        host->mSslTsl = true;
        host->getLuaInterpreter()->compileAndExecuteScript(qsl("recordedEvents = {}"));
        host->mTelnet.connectIt(mLocalhost, mPort);

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                         },
                         20s),
                 "the failed handshake was not reported by the disconnection path");
        QTest::qWait(1s);
        QVERIFY2(!bufferContains(host, qsl("Unable to connect")), "a failed handshake was reported as a failure to connect as well");
        QCOMPARE(recordedEventCount(host, qsl("sysDisconnectionEvent")), 1);
    }

    // A game answering in plain text did not reject the login: the secure option is on for a port
    // without it. Connected openly first, as a player who has just switched the option on was.
    void test_aFailedSecureHandshakeSuggestsTurningTheOptionOff()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        const int disconnectsBefore = countLines(host, qsl("- Disconnected"));

        mpServer->setGreeting(QByteArray("Welcome to the game.\r\n"));
        host->mSslTsl = true;
        host->mTelnet.connectIt(mLocalhost, mPort);

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                         },
                         20s),
                 "the failed handshake was not reported by the disconnection path");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return bufferContains(host, qsl("Secure handshake failed; this game may not support secure connections on this port"));
                         },
                         2s),
                 "a failed handshake was not explained as the game not offering secure connections on that port");
        QVERIFY2(!bufferContains(host, qsl("rejected by server")), "a failed handshake was reported as the game rejecting the login");
        QVERIFY2(!bufferContains(host, qsl("Secure connection made")), "a secure connection was announced before its handshake had succeeded");
    }

    // A connection that was never made did not last long enough to be worth reconnecting
    // automatically, however long ago the last one that was made began.
    void test_aFailedSecureHandshakeIsNotRetriedStraightAway()
    {
        Host* host = startProfile();
        QVERIFY(host);
        host->mTelnet.setAutoReconnect(true);
        // Past the 5s a connection has to last before its loss sets off an automatic reconnect
        QTest::qWait(5500ms);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        const int disconnectsBefore = countLines(host, qsl("- Disconnected"));

        mpServer->setGreeting(QByteArray("Welcome to the game.\r\n"));
        host->mSslTsl = true;
        host->mTelnet.connectIt(mLocalhost, mPort);

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                         },
                         20s),
                 "the failed handshake was not reported by the disconnection path");
        QTest::qWait(3s);
        QCOMPARE(countLines(host, qsl("Attempting a secure connection")), 1);
    }

    // Mudlet, not the game, ended a connection whose certificate it would not accept
    void test_aRefusedCertificateIsNotReportedAsTheGameRejectingTheLogin()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        const int disconnectsBefore = countLines(host, qsl("- Disconnected"));

        mpServer->setTls(true);
        host->mSslTsl = true;
        host->mSslIgnoreSelfSigned = false;
        host->mSslIgnoreExpired = false;
        host->mSslIgnoreAll = false;
        host->mTelnet.connectIt(mLocalhost, mPort);

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                         },
                         20s),
                 "the refused certificate was not reported by the disconnection path");
        // The control: without a certificate error there was nothing for Mudlet to refuse
        const QList<QSslError> sslErrors = host->mTelnet.getSslErrors();
        QVERIFY2(!sslErrors.isEmpty(), "the stub's certificate raised no error, so nothing was refused");
        for (const auto& sslError : sslErrors) {
            QVERIFY2(bufferContains(host, sslError.errorString()), qPrintable(qsl("the player was not told \"%1\"").arg(sslError.errorString())));
        }
        QVERIFY2(!bufferContains(host, qsl("rejected by server")), "a certificate Mudlet refused was reported as the game rejecting the login");
    }

    void test_aQuickDropAfterAcceptingASelfSignedCertificateIsStillReportedAsARejection() { checkQuickDropAfterAnAcceptedCertificateIsReportedAsARejection(false); }

    // "Ignore all" accepts a certificate whose errors are still on record
    void test_aQuickDropAfterIgnoringAllCertificateErrorsIsStillReportedAsARejection() { checkQuickDropAfterAnAcceptedCertificateIsReportedAsARejection(true); }

    // A handshake one address family fails, the other, to the same game and certificate, would
    // fail too, so it is called off and the failure is reported once, straight away
    void test_aFailedSecureHandshakeCallsOffTheOtherAddressFamily()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QTcpServer otherAddress;
        int disconnectsBefore = 0;
        startSecureAttemptBesideTheOtherAddressFamily(host, otherAddress, disconnectsBefore);
        if (QTest::currentTestFailed()) {
            return;
        }

        mpServer->sendToClient(QByteArray("Welcome to the game.\r\n"));
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                         },
                         8s),
                 "the failed handshake was not reported while the other address family was still trying");
        QVERIFY2(bufferContains(host, qsl("Secure handshake failed")), "the failed handshake was not explained");
        QCOMPARE(host->mTelnet.mSocket_ipV6.state(), QAbstractSocket::UnconnectedState);
        QTest::qWait(500ms);
        QCOMPARE(countLines(host, qsl("- Disconnected")), disconnectsBefore + 1);
        QCOMPARE(recordedEventCount(host, qsl("sysDisconnectionEvent")), 1);
    }

    // A connection dropped mid-handshake can be particular to one network path, so the other
    // address family's attempt is left to run
    void test_aSecureAttemptDroppedMidHandshakeLeavesTheOtherAddressFamilyTrying()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QTcpServer otherAddress;
        int disconnectsBefore = 0;
        startSecureAttemptBesideTheOtherAddressFamily(host, otherAddress, disconnectsBefore);
        if (QTest::currentTestFailed()) {
            return;
        }

        mpServer->dropClient();
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                         },
                         8s),
                 "the dropped attempt was never reported");
        QCOMPARE(host->mTelnet.mSocket_ipV6.state(), QAbstractSocket::ConnectedState);
        host->mTelnet.mSocket_ipV6.abort();
    }
#endif

#if !defined(QT_NO_SSL)
    // The family still in its handshake is what the player is waiting on, so its notice must survive the other's drop
    void test_theAddressFamilyLeftTryingIsStillNoticed()
    {
        Host* host = startProfile();
        QVERIFY(host);
        host->mTelnet.mConnectionUnansweredNoticeDelay = 2s;
        QTcpServer otherAddress;
        int disconnectsBefore = 0;
        startSecureAttemptBesideTheOtherAddressFamily(host, otherAddress, disconnectsBefore);
        if (QTest::currentTestFailed()) {
            return;
        }

        mpServer->dropClient();
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                         },
                         8s),
                 "the dropped attempt was never reported");
        QVERIFY2(!bufferContains(host, qsl("answered, but")), "the notice came before the drop, so this proves nothing about the drop calling it off");
        QCOMPARE(host->mTelnet.mSocket_ipV6.state(), QAbstractSocket::ConnectedState);

        QVERIFY2(waitForTextInBuffer(host, qsl("answered, but the secure connection has not been set up yet")), "the attempt left trying was never noticed");
        host->mTelnet.mSocket_ipV6.abort();
    }
#endif

    // Loopback cannot play a host that drops connection attempts, so the attempt is left pending by hand
    void test_aConnectionStillDiallingIsNoticedOnce()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        cTelnet& telnet = host->mTelnet;
        telnet.mHostUrl = qsl("127.0.0.1");
        telnet.mHostPort = mPort;
        telnet.mDontReconnect = false;
        telnet.mPendingConnectionAttempts = 1;
        telnet.mConnectionUnansweredNoticeDelay = 200ms;
        telnet.mTimerConnectionUnanswered->start(telnet.mConnectionUnansweredNoticeDelay);

        QVERIFY2(waitForTextInBuffer(host, qsl("Still waiting for 127.0.0.1:%1 to answer").arg(mPort)), "a connection still dialling was never noticed");
        QTest::qWait(1s);
        QCOMPARE(countLines(host, qsl("Still waiting for")), 1);
        telnet.mPendingConnectionAttempts = 0;
    }

    // connectToServer() can save an address the open profile is not using, which is the one a game's
    // link is matched to and asked about, so that is the one dialled
    void test_aGameLinkDialsTheAddressItAskedAbout()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        host->setUrl(qsl("unreachable.invalid"));

        mudlet::self()->mConfirmGameLink = [](const QString&) {
            return true;
        };
        const auto unhook = qScopeGuard([] {
            mudlet::self()->mConfirmGameLink = nullptr;
        });
        QSignalSpy connected(&host->mTelnet, &cTelnet::signal_connected);
        mudlet::self()->connectFromGameLink(qsl("telnet://%1:%2").arg(mLocalhost).arg(mPort));
        QVERIFY2(connected.wait(3s), "the link dialled the open profile's address, not the one it asked about");
    }

#if !defined(QT_NO_SSL)
    // A game's telnets:// link to a saved profile connects it with TLS, which this plain game fails,
    // without saving TLS to the profile; a telnet:// link afterwards connects it without
    void test_aGameLinkToASavedProfileUsesTlsOnlyWhenItSaysSo()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        const QString savedTls = MudletApp::readProfileData(mHostname, qsl("ssl_tsl"));
        const int disconnectsBefore = countLines(host, qsl("- Disconnected"));
        mpServer->setGreeting(QByteArray("Welcome to the game.\r\n"));

        QString asked;
        mudlet::self()->mConfirmGameLink = [&asked](const QString& question) {
            asked = question;
            return true;
        };
        const auto unhook = qScopeGuard([] {
            mudlet::self()->mConfirmGameLink = nullptr;
        });
        mudlet::self()->connectFromGameLink(qsl("telnets://%1:%2").arg(mLocalhost).arg(mPort));
        QCOMPARE(asked, qsl("Connect to %1:%2 with your profile %3? It will log in with your saved details.").arg(mLocalhost).arg(mPort).arg(mHostname));
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                         },
                         20s),
                 "the telnets:// link did not connect with TLS");
        QVERIFY(!host->mSslTsl);
        QCOMPARE(MudletApp::readProfileData(mHostname, qsl("ssl_tsl")), savedTls);

        const int disconnectsAfterTls = countLines(host, qsl("- Disconnected"));
        QSignalSpy connected(&host->mTelnet, &cTelnet::signal_connected);
        mudlet::self()->connectFromGameLink(qsl("telnet://%1:%2").arg(mLocalhost).arg(mPort));
        QVERIFY2(connected.wait(3s), "the telnet:// link did not connect");
        QTest::qWait(1s);
        QCOMPARE(countLines(host, qsl("- Disconnected")), disconnectsAfterTls);
        QVERIFY(!host->mUseTlsThisSession);
    }

    // A telnets:// link's TLS is for the address the player agreed to, not one a script dials afterwards
    void test_aScriptsConnectionAfterAGameLinkDoesNotInheritItsTls()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        const int disconnectsBefore = countLines(host, qsl("- Disconnected"));
        mpServer->setGreeting(QByteArray("Welcome to the game.\r\n"));

        mudlet::self()->mConfirmGameLink = [](const QString&) {
            return true;
        };
        const auto unhook = qScopeGuard([] {
            mudlet::self()->mConfirmGameLink = nullptr;
        });
        mudlet::self()->connectFromGameLink(qsl("telnets://%1:%2").arg(mLocalhost).arg(mPort));
        QVERIFY(host->mUseTlsThisSession);
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                         },
                         20s),
                 "the telnets:// link did not connect with TLS");

        QSignalSpy connected(&host->mTelnet, &cTelnet::signal_connected);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("connectToServer('%1', %2)").arg(mLocalhost).arg(mPort)));
        QVERIFY2(connected.wait(3s), "the script's connection did not connect");
        QVERIFY(!host->mUseTlsThisSession);
    }
#endif

private:
    // Starts a secure attempt on the stub, then has the profile's IPv6 socket wait on a game that
    // says nothing, standing in for the other address family's attempt as this machine may lack IPv6
    void startSecureAttemptBesideTheOtherAddressFamily(Host* host, QTcpServer& otherAddress, int& disconnectsBefore)
    {
        QVERIFY(recordEvents(host));
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        disconnectsBefore = countLines(host, qsl("- Disconnected"));
        const int connectionsBefore = mpServer->connectionCount();

        host->mSslTsl = true;
        host->getLuaInterpreter()->compileAndExecuteScript(qsl("recordedEvents = {}"));
        host->mTelnet.connectIt(mLocalhost, mPort);
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return mpServer->connectionCount() > connectionsBefore;
                         },
                         8s),
                 "the secure attempt never reached the stub");
        QCOMPARE(host->mTelnet.mPendingConnectionAttempts, 1);

        QVERIFY(otherAddress.listen(QHostAddress::LocalHost, 0));
        host->mTelnet.mSocket_ipV6.connectToHost(QHostAddress::LocalHost, otherAddress.serverPort());
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return host->mTelnet.mSocket_ipV6.state() == QAbstractSocket::ConnectedState;
                         },
                         8s),
                 "the stand-in for the other address family's attempt never got under way");
        // As slot_socketHostFound() would have counted them for a game with both address families
        host->mTelnet.mPendingConnectionAttempts = 2;
    }

    // Takes a port that nothing is listening on - by binding one and letting it go - and points
    // the profile at it. Answers the port, or 0 if one could not be had.
    quint16 connectToADeadPort(Host* host, const quint16 knownDeadPort = 0)
    {
        quint16 deadPort = knownDeadPort;
        if (!deadPort) {
            QTcpServer reserver;
            if (!reserver.listen(QHostAddress::LocalHost, 0)) {
                qWarning("could not bind a port to then abandon");
                return 0;
            }
            deadPort = reserver.serverPort();
            reserver.close();
        }

        // A port let go is not a port nobody else can take, and a test asking about a connection
        // that failed has to know that this one does.
        QTcpSocket probe;
        probe.connectToHost(QHostAddress::LocalHost, deadPort);
        if (probe.waitForConnected(2000)) {
            qWarning("something is listening on the port picked to be refused");
            return 0;
        }

        if (!disconnectAndWait(host)) {
            qWarning("the profile never noticed its own disconnect");
            return 0;
        }
        // That disconnect raised a sysDisconnectionEvent of its own, and left behind it would be
        // taken for the one the failure below is being asked for.
        host->getLuaInterpreter()->compileAndExecuteScript(qsl("recordedEvents = {}"));
        host->mTelnet.connectIt(qsl("127.0.0.1"), deadPort);
        return deadPort;
    }

#if !defined(QT_NO_SSL)
    void checkQuickDropAfterAnAcceptedCertificateIsReportedAsARejection(const bool ignoreAll)
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY2(disconnectAndWait(host), "the profile never noticed its own disconnect");
        const int connectionsBefore = countLines(host, qsl("Secure connection made"));
        const int disconnectsBefore = countLines(host, qsl("- Disconnected"));

        mpServer->setTls(true);
        host->mSslTsl = true;
        host->mSslIgnoreSelfSigned = !ignoreAll;
        host->mSslIgnoreExpired = false;
        host->mSslIgnoreAll = ignoreAll;
        host->mTelnet.connectIt(mLocalhost, mPort);
        QTest::qWaitFor(
                [&]() {
                    return countLines(host, qsl("Secure connection made")) > connectionsBefore || countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                },
                20s);
        if (countLines(host, qsl("Secure connection made")) == connectionsBefore) {
            // macOS's TLS backend can object to the stub's 100-year, CA-flagged certificate on more than its being
            // self-signed; OpenSSL raises only that, so anything more there is a regression rather than the stub
            if (!ignoreAll && QSslSocket::activeBackend() != qsl("openssl")) {
                QStringList otherErrors;
                for (const auto& sslError : host->mTelnet.getSslErrors()) {
                    if (sslError.error() != QSslError::SelfSignedCertificate) {
                        otherErrors << sslError.errorString();
                    }
                }
                if (!otherErrors.isEmpty()) {
                    QSKIP(qPrintable(qsl("this TLS backend raises more than a self-signed error for the stub's certificate: %1").arg(otherErrors.join(qsl("; ")))));
                }
            }
            QFAIL("the stub's certificate was not accepted");
        }
        // The control: with no certificate error there was nothing accepted that could be mistaken for a refusal
        QVERIFY2(!host->mTelnet.getSslErrors().isEmpty(), "the stub's certificate raised no error to accept");

        mpServer->dropClient();
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return countLines(host, qsl("- Disconnected")) > disconnectsBefore;
                         },
                         20s),
                 "the profile never noticed the game dropping the connection");
        QVERIFY2(bufferContains(host, qsl("rejected by server")), "a game dropping the player straight after an accepted certificate was not reported as a rejection");
        for (const auto& sslError : host->mTelnet.getSslErrors()) {
            QVERIFY2(!bufferContains(host, sslError.errorString()), qPrintable(qsl("an accepted certificate error was reported: \"%1\"").arg(sslError.errorString())));
        }
    }
#endif

    [[nodiscard]] bool disconnectAndWait(Host* host)
    {
        if (host->mTelnet.getConnectionState() == QAbstractSocket::UnconnectedState) {
            return true;
        }
        QSignalSpy disconnected(&host->mTelnet, &cTelnet::signal_disconnected);
        host->mTelnet.disconnectIt();
        return QTest::qWaitFor(
                [&]() {
                    return !disconnected.isEmpty();
                },
                8s);
    }

    // Events are only visible to a script, so one is asked to count every event it hears. Counted
    // rather than noted, because "reported twice" is as much a failure here as "not reported".
    [[nodiscard]] bool recordEvents(Host* host)
    {
        return host->getLuaInterpreter()->compileAndExecuteScript(qsl("recordedEvents = {}\n"
                                                                      "function recordEvent(event) recordedEvents[event] = (recordedEvents[event] or 0) + 1 end\n"
                                                                      "registerAnonymousEventHandler(\"sysConnectionEvent\", \"recordEvent\")\n"
                                                                      "registerAnonymousEventHandler(\"sysDisconnectionEvent\", \"recordEvent\")\n"));
    }

    // compileAndExecuteScript() only answers whether the script ran, so the count is arrived at by
    // asking successively larger yes/no questions about it.
    int recordedEventCount(Host* host, const QString& event)
    {
        int count = 0;
        while (host->getLuaInterpreter()->compileAndExecuteScript(qsl("assert((recordedEvents[\"%1\"] or 0) > %2)").arg(event, QString::number(count)))) {
            ++count;
        }
        return count;
    }

    bool waitForRecordedEvent(Host* host, const QString& event)
    {
        return QTest::qWaitFor(
                [&]() {
                    return recordedEventCount(host, event) > 0;
                },
                8s);
    }

    bool resolverReportsUnknownServerAsNotFound() const { return QHostInfo::fromName(mUnknownServer).error() == QHostInfo::HostNotFound; }

    // Case-insensitively, because the message for a connection that was made reads "Open
    // connection made" or "Connection made" depending on whether the build can do TLS.
    bool bufferContains(Host* host, const QString& text)
    {
        TBuffer& buffer = host->mainConsoleView()->buffer;
        for (int i = 0; i <= buffer.getLastLineNumber(); ++i) {
            if (buffer.line(i).contains(text, Qt::CaseInsensitive)) {
                return true;
            }
        }
        return false;
    }

    int countLines(Host* host, const QString& text)
    {
        int found = 0;
        TBuffer& buffer = host->mainConsoleView()->buffer;
        for (int i = 0; i <= buffer.getLastLineNumber(); ++i) {
            if (buffer.line(i).contains(text, Qt::CaseInsensitive)) {
                ++found;
            }
        }
        return found;
    }

    QString lineContaining(Host* host, const QString& text)
    {
        TBuffer& buffer = host->mainConsoleView()->buffer;
        for (int i = 0; i <= buffer.getLastLineNumber(); ++i) {
            if (buffer.line(i).contains(text, Qt::CaseInsensitive)) {
                return buffer.line(i);
            }
        }
        return QString();
    }

    bool waitForTextInBuffer(Host* host, const QString& text)
    {
        return QTest::qWaitFor(
                [&]() {
                    return bufferContains(host, text);
                },
                20s);
    }

    // Mirrors the helper the other functional tests use.
    Host* startProfile()
    {
        const QString port = QString::number(mPort);
        Host* host = TestProfile::create(mHostname, mLocalhost, port);
        if (!host) {
            qWarning("no active host available for the test");
            return nullptr;
        }
        if (!TestProfile::waitForConnection(host)) {
            qWarning("could not connect to the stub");
            return nullptr;
        }
        // The profile can see its connection made before the stub has accepted it, and an accept that
        // came later would be counted among the connections a test makes after this
        if (!QTest::qWaitFor(
                    [this]() {
                        return mpServer->connectionCount() > 0;
                    },
                    8s)) {
            qWarning("the stub never saw the profile connect");
            return nullptr;
        }
        return host;
    }

    void deleteProfileDirectory(const QString& profileName) { TestProfile::removeProfileDirectory(profileName); }
};

#include "TelnetConnectFailureTest.moc"
MUDLET_GROUPED_TEST_MAIN(TelnetConnectFailureTest)

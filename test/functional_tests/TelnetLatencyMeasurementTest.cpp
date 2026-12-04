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

/*
 * Tests what getNetworkLatency() - the 'N:' figure in the status bar - is
 * allowed to report - https://github.com/Mudlet/Mudlet/issues/10106
 *
 * Over a direct TCP connection the figure is the operating system's own
 * round-trip time for it, which telnet's unmatched commands and replies cannot
 * mislead (#7859). Where there is none - through a proxy or an app's
 * transport - a command is timed to its reply instead.
 *
 * That reading is the wall time between writing a command and reading the
 * game's reply, so it only measures the network for as long as Mudlet is there
 * to notice the reply arriving. A client that freezes right across that
 * arrival reads the reply late and used to publish its own freeze as the ping:
 * on a link whose real round trip was 0.14s, three seconds of blocked Lua came
 * back as 2.999s. Two more faults sat in the same code: a reply that carried no
 * GA could stop every later command being measured, and a command the game
 * never answered left whatever it sent next timed as that command's reply.
 *
 * Both need a controlled socket round trip and a blocked event loop, which a
 * Lua spec cannot arrange, so this runs over a real TCP socket via
 * TelnetServerStub with the game's replies and Mudlet's stalls placed by hand.
 * Loopback always has the operating system's figure, so the methods timing
 * commands to their replies switch it off for their connection.
 *
 * Run with: ctest -R TelnetLatencyMeasurementTest -V
 */

#include <QEventLoop>
#include <QLineEdit>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QtTest/QtTest>
#include <chrono>

#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TMainConsole.h"
#include "TcpRoundTripTime.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

namespace {
const QByteArray csGoAhead = QByteArrayLiteral("\xff\xf9"); // IAC GA
const QByteArray csReply = QByteArrayLiteral("You are in a well lit room.\r\n");
const QByteArray csUnprompted = QByteArrayLiteral("A cold wind blows through the room.\r\n");
} // namespace

class TelnetLatencyMeasurementTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("Network-Latency-Measurement-Test-Host");
    QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
    const QString mLocalhost = qsl("localhost");

    double latency() const { return mpHost->mTelnet.networkLatencyTime; }

    // What networkLatencyTime should hold where the operating system times the connection
    double kernelRoundTrip() const
    {
        const auto roundTrip = tcpRoundTripTime(mpHost->mTelnet.mpSocket ? mpHost->mTelnet.mpSocket->socketDescriptor() : -1);
        return roundTrip ? std::chrono::duration<double>(*roundTrip).count() : -1.0;
    }

    QString latencyBoxText() const { return mpHost->mainConsoleView()->mpLineEdit_networkLatency->text(); }

    // A connection of its own for each method. Without the operating system's figure commands are timed to their
    // replies instead, which only happens for a game that drives GA, so goAhead has the stub send one.
    bool connectAfresh(const bool kernelFigure, const bool goAhead)
    {
        mpHost->mTelnet.mKernelNetworkLatencyAllowed = kernelFigure;
        mpHost->mTelnet.disconnectIt();
        if (!QTest::qWaitFor(
                    [this]() {
                        return mpHost->mTelnet.getConnectionState() == QAbstractSocket::UnconnectedState;
                    },
                    5s)) {
            return false;
        }
        QSignalSpy connectedSpy(&(mpHost->mTelnet), &cTelnet::signal_connected);
        mpHost->mTelnet.connectIt(mLocalhost, mPort.toInt());
        if (!connectedSpy.wait(5s)) {
            return false;
        }
        // The stub's welcome, which is no reply to anything a method sends
        runEventLoop(300ms);
        if (!goAhead) {
            return true;
        }
        mpServer->sendRaw(QByteArrayLiteral("Welcome.\r\n") + csGoAhead);
        return QTest::qWaitFor(
                [this]() {
                    return mpHost->mTelnet.mGA_Driver;
                },
                5s);
    }

    // Runs the event loop for real, so the dispatcher parks in its poll and
    // delivers timers. QTest::qWait() would do neither cleanly: it alternates
    // processEvents() with a 10ms sleep, so the harness would be injecting
    // unresponsiveness of its own into the very thing being measured.
    static void runEventLoop(const std::chrono::milliseconds duration)
    {
        QEventLoop loop;
        QTimer::singleShot(duration, &loop, &QEventLoop::quit);
        loop.exec();
    }

    // A client stall: the thread is held without the event loop running, so
    // nothing is read from the socket and no timer is delivered - the same
    // shape as a script that blocks, without burning a runner's CPU to do it.
    static void freezeMudlet(const std::chrono::milliseconds duration) { QThread::sleep(duration); }

    void sendCommand()
    {
        QString command = qsl("look");
        mpHost->mTelnet.sendData(command, false, true);
    }

    void replyFromServer() { mpServer->sendRaw(csReply + csGoAhead); }

    // Sends a command whose reply comes back after 'flightTime' with the event
    // loop running throughout, which is the measurement working normally.
    void measureQuietRoundTrip(const std::chrono::milliseconds flightTime)
    {
        sendCommand();
        QTimer::singleShot(flightTime, this, [this]() {
            replyFromServer();
        });
        runEventLoop(flightTime + 400ms);
    }

    // A ~0.3s quiet round trip, for a method to start from or to check. A reading
    // is dropped when the event loop misses a beat, and an oversubscribed runner
    // can delay one on its own; that is worth a retry, not a failure.
    double measureRoughlyAThirdOfASecond()
    {
        double measured = 0.0;
        for (int attempt = 0; attempt < 3 && !(measured > 0.2 && measured < 0.6); ++attempt) {
            measureQuietRoundTrip(300ms);
            measured = latency();
        }
        return measured;
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own, so a second copy of this test
        // running at the same time is not told the profile name it types is
        // already in use - see TelnetStringSequenceRecoveryTest.
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0); // ephemeral OS-assigned port avoids collisions across concurrent test runs
        QVERIFY2(mpServer->isListening(), "TelnetServerStub failed to bind a loopback port");
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        const QString path = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
        QDir(path).removeRecursively();

        mpHost = TestProfile::create(mHostname, mLocalhost, mPort);
        if (!mpHost) {
            QFAIL("No active host available for the test.");
        }

        if (!TestProfile::waitForConnection(mpHost)) {
            QFAIL("Could not connect with the host.");
        }
    }

    // The reading persists across methods, and so does anything the stub still
    // has in flight - either would let a method pass on the method before it
    // rather than on what it does itself.
    void init()
    {
        runEventLoop(300ms);
        mpHost->mTelnet.networkLatencyTime = 0.0;
    }

    // A game that never ends its prompts with GA or EOR still has its round trip
    // reported, and the latency box shows it rather than "<no GA>".
    void reportsTheKernelsRoundTripForAGameWithoutGoAhead()
    {
        QVERIFY(connectAfresh(true, false));
        QVERIFY2(mpHost->mTelnet.mNetworkLatencyFromKernel, "The operating system had no round-trip time for a direct loopback connection");
        QVERIFY(!mpHost->mTelnet.mGA_Driver);
        QVERIFY(mpHost->mTelnet.networkLatencyKnown());

        mpHost->mTelnet.networkLatencyTime = -1.0;
        sendCommand();
        QTimer::singleShot(100ms, this, [this]() {
            mpServer->sendRaw(csReply);
        });
        runEventLoop(400ms);

        QVERIFY2(latency() >= 0.0 && latency() < 0.35, qPrintable(qsl("A loopback round trip was reported as %1s").arg(latency())));
        QCOMPARE(latency(), kernelRoundTrip());
        QTRY_VERIFY2_WITH_TIMEOUT(latencyBoxText().startsWith(qsl("N:")), qPrintable(latencyBoxText()), 5000);
    }

    // A game that sends nothing until the player types still has its round trip
    // in the latency box, rather than what the box held before the connection
    void theLatencyBoxShowsTheKernelsRoundTripBeforeTheGameSendsAnything()
    {
        const auto restoreWelcome = qScopeGuard([this]() {
            mpServer->setSendsWelcome(true);
        });
        mpServer->setSendsWelcome(false);
        mpHost->mTelnet.mKernelNetworkLatencyAllowed = true;
        mpHost->mTelnet.disconnectIt();
        QVERIFY(QTest::qWaitFor(
                [this]() {
                    return mpHost->mTelnet.getConnectionState() == QAbstractSocket::UnconnectedState;
                },
                5s));
        // The disconnect posts what was left of the old connection's text, which refreshes the box too, so that
        // refresh has to be over before the box is cleared
        runEventLoop(300ms);
        mpHost->mainConsoleView()->mpLineEdit_networkLatency->clear();

        QSignalSpy connectedSpy(&(mpHost->mTelnet), &cTelnet::signal_connected);
        mpHost->mTelnet.connectIt(mLocalhost, mPort.toInt());
        QVERIFY2(connectedSpy.wait(5s), "The profile did not reconnect to the stub");
        QVERIFY2(mpHost->mTelnet.mNetworkLatencyFromKernel, "The operating system had no round-trip time for a direct loopback connection");
        static const QRegularExpression boxText(qsl(R"(^N:\d+\.\d{3} S:\d+\.\d{3}$)"));
        QTRY_VERIFY2_WITH_TIMEOUT(boxText.match(latencyBoxText()).hasMatch(), qPrintable(latencyBoxText()), 5000);
    }

    // The time a game takes to answer is the game's, not the network's: the
    // operating system's figure does not take in a reply held back 0.7s, where a
    // command timed to its reply would read as all of it.
    void aReplyTheGameHoldsBackIsNotTakenForTheRoundTrip()
    {
        // With GA, so that commands would be timed to their replies if anything still did that
        QVERIFY(connectAfresh(true, true));
        mpHost->mTelnet.networkLatencyTime = -1.0;

        sendCommand();
        QVERIFY2(!mpHost->mTelnet.mWaitingForResponse, "A command is being timed to its reply although the operating system has a figure");
        QTimer::singleShot(700ms, this, [this]() {
            replyFromServer();
        });
        runEventLoop(1100ms);

        QVERIFY2(latency() >= 0.0 && latency() < 0.35, qPrintable(qsl("The 0.7s the game held its reply back was reported as network latency: %1s").arg(latency())));
        QCOMPARE(latency(), kernelRoundTrip());
    }

    // #7859: telnet does not say which reply answers which command, so with
    // commands overlapping and the game speaking unprompted, a command timed to
    // the next line read gets an unrelated line's timing. The operating system's
    // figure follows neither.
    void overlappingCommandsAndUnpromptedLinesDoNotMoveTheFigure()
    {
        QVERIFY(connectAfresh(true, true));

        sendCommand();
        sendCommand();
        sendCommand();
        QTimer::singleShot(100ms, this, [this]() {
            mpServer->sendRaw(csUnprompted);
        });
        runEventLoop(300ms);
        // A command timed to the next line read would be 0.1s here
        QCOMPARE(latency(), kernelRoundTrip());

        // Another before the first three are answered, and their replies all at once
        sendCommand();
        QTimer::singleShot(150ms, this, [this]() {
            mpServer->sendRaw(csUnprompted);
        });
        QTimer::singleShot(600ms, this, [this]() {
            mpServer->sendRaw(csReply + csReply + csReply + csReply + csGoAhead);
        });
        runEventLoop(900ms);

        QVERIFY2(latency() >= 0.0 && latency() < 0.35, qPrintable(qsl("Overlapping commands were reported as a %1s round trip").arg(latency())));
        QCOMPARE(latency(), kernelRoundTrip());
    }

    // Whether there is a figure from the operating system belongs to the
    // connection: it goes with it, and the next one takes its own as it is made,
    // before the game has sent anything.
    void aReconnectTakesTheFigureAfresh()
    {
        QVERIFY(connectAfresh(true, false));
        QVERIFY(mpHost->mTelnet.networkLatencyKnown());

        mpHost->mTelnet.disconnectIt();
        QVERIFY(QTest::qWaitFor(
                [this]() {
                    return mpHost->mTelnet.getConnectionState() == QAbstractSocket::UnconnectedState;
                },
                5s));
        QVERIFY2(!mpHost->mTelnet.networkLatencyKnown(), "The connection that ended still has a round-trip time");

        mpHost->mTelnet.networkLatencyTime = -1.0;
        QSignalSpy connectedSpy(&(mpHost->mTelnet), &cTelnet::signal_connected);
        mpHost->mTelnet.connectIt(mLocalhost, mPort.toInt());
        QVERIFY2(connectedSpy.wait(5s), "The profile did not reconnect to the stub");
        QVERIFY(mpHost->mTelnet.networkLatencyKnown());
        QVERIFY2(latency() >= 0.0, "The round trip the connection's handshake gave was not taken as it was made");
    }

    // Where the operating system has no figure - through a proxy or an app's
    // transport - a game that never sends GA leaves the latency unknown, and the
    // latency box says so.
    void aGameWithoutGoAheadHasNoLatencyWithoutTheKernelsFigure()
    {
        QVERIFY(connectAfresh(false, false));
        QVERIFY(!mpHost->mTelnet.networkLatencyKnown());

        mpHost->mTelnet.networkLatencyTime = -1.0;
        sendCommand();
        QTimer::singleShot(100ms, this, [this]() {
            mpServer->sendRaw(csReply);
        });
        runEventLoop(400ms);

        QCOMPARE(latency(), -1.0);
        QTRY_VERIFY2_WITH_TIMEOUT(latencyBoxText().startsWith(qsl("<no GA>")), qPrintable(latencyBoxText()), 5000);
    }

    // A round trip Mudlet was awake for is reported. Without this the fix could
    // pass the rest of the file by never publishing a reading at all.
    void reportsRoundTripMeasuredWhileResponsive()
    {
        QVERIFY(connectAfresh(false, true));
        const double measured = measureRoughlyAThirdOfASecond();
        QVERIFY2(measured > 0.2 && measured < 0.6, qPrintable(qsl("A 0.3s round trip taken with the event loop running should be reported as roughly that, got %1s").arg(measured)));
    }

    // The reported bug: with the reply already sitting in the socket, the time
    // Mudlet then spends frozen before reading it is the client's, not the
    // network's, and must not be published as the ping.
    void dropsRoundTripMeasuredAcrossAStall()
    {
        QVERIFY(connectAfresh(false, true));
        const double beforeStall = measureRoughlyAThirdOfASecond();
        QVERIFY2(beforeStall > 0.2 && beforeStall < 0.6, qPrintable(qsl("Setup failed: expected a ~0.3s reading to start from, got %1s").arg(beforeStall)));

        sendCommand();
        runEventLoop(150ms);  // the command reaches the wire...
        replyFromServer();    // ...the game answers, so the reply waits in the socket...
        freezeMudlet(1200ms); // ...and Mudlet is frozen right across its arrival
        runEventLoop(400ms);  // only now is it read

        QVERIFY2(latency() < 1.0, qPrintable(qsl("The 1.2s freeze was reported as network latency: %1s").arg(latency())));
        QCOMPARE(latency(), beforeStall);

        // ...and dropping that reading did not put the measurement out of
        // action: the next quiet round trip is measured, and measured afresh.
        measureQuietRoundTrip(600ms);
        QVERIFY2(latency() > 0.5 && latency() < 0.9, qPrintable(qsl("A 0.6s round trip after the stall should have been reported as roughly that, got %1s").arg(latency())));
    }

    // A command the game never answers must not leave whatever it sends next -
    // however long afterwards - being timed as that command's reply.
    void abandonsAMeasurementTheGameNeverAnswers()
    {
        QVERIFY(connectAfresh(false, true));
        const double beforeSilence = measureRoughlyAThirdOfASecond();
        QVERIFY2(beforeSilence > 0.2 && beforeSilence < 0.6, qPrintable(qsl("Setup failed: expected a ~0.3s reading to start from, got %1s").arg(beforeSilence)));

        QVERIFY2(mpHost->mTelnet.mNetworkLatencyTimeout == 10s, "an unanswered command is no longer given 10s before its measurement is abandoned");
        // Well past the 0.7s round trip measured below
        const auto restoreTimeout = qScopeGuard([this, timeout = mpHost->mTelnet.mNetworkLatencyTimeout]() {
            mpHost->mTelnet.mNetworkLatencyTimeout = timeout;
        });
        mpHost->mTelnet.mNetworkLatencyTimeout = 1500ms;
        sendCommand();
        runEventLoop(mpHost->mTelnet.mNetworkLatencyTimeout + 500ms);
        replyFromServer(); // so this is a line of its own, not that command's reply
        runEventLoop(400ms);

        QCOMPARE(latency(), beforeSilence);

        // ...and it was abandoned rather than merely left unpublished: an
        // abandoned measurement lets the next command start one of its own,
        // while one still outstanding would swallow this round trip too
        measureQuietRoundTrip(700ms);
        QVERIFY2(latency() > 0.5 && latency() < 1.0, qPrintable(qsl("The command sent after the unanswered one was not measured on its own, got %1s").arg(latency())));
    }

    // A reply that carries no GA must not stop the commands after it being
    // measured, leaving one reading to stand in silently for all of them.
    void measuresCommandsAfterAReplyWithoutGoAhead()
    {
        QVERIFY(connectAfresh(false, true));
        sendCommand();
        QTimer::singleShot(200ms, this, [this]() {
            mpServer->sendRaw(QByteArrayLiteral("Nothing happens.\r\n"));
        });
        runEventLoop(600ms);
        const double afterUnprompted = latency();
        QVERIFY2(afterUnprompted > 0.1 && afterUnprompted < 0.5, qPrintable(qsl("Setup failed: expected the 0.2s round trip to be the standing reading, got %1s").arg(afterUnprompted)));

        measureQuietRoundTrip(700ms);

        QVERIFY2(latency() > 0.5 && latency() < 1.0, qPrintable(qsl("A 0.7s round trip was not measured on its own after a reply that carried no GA, got %1s").arg(latency())));
    }

    // A measurement outstanding when the connection goes away belongs to that
    // connection: the next one's first packet is not its reply.
    void abandonsAMeasurementWhenTheConnectionGoesAway()
    {
        QVERIFY(connectAfresh(false, true));
        const double beforeReconnect = measureRoughlyAThirdOfASecond();
        QVERIFY2(beforeReconnect > 0.2 && beforeReconnect < 0.6, qPrintable(qsl("Setup failed: expected a ~0.3s reading to start from, got %1s").arg(beforeReconnect)));

        sendCommand();
        runEventLoop(150ms);
        mpHost->mTelnet.disconnectIt();
        QVERIFY(QTest::qWaitFor(
                [this]() {
                    return mpHost->mTelnet.getConnectionState() == QAbstractSocket::UnconnectedState;
                },
                5s));

        QSignalSpy connectedSpy(&(mpHost->mTelnet), &cTelnet::signal_connected);
        mpHost->mTelnet.connectIt(mLocalhost, mPort.toInt());
        QVERIFY2(connectedSpy.wait(5s), "The profile did not reconnect to the stub");
        // Long enough that finishing the old connection's measurement here would
        // read as a round trip several times the one before it
        runEventLoop(800ms);
        replyFromServer();
        runEventLoop(400ms);

        QCOMPARE(latency(), beforeReconnect);
    }

    void cleanupTestCase()
    {
        delete mpServer;
        mpServer = nullptr;
        mpHost = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            const QString path = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
            QDir(path).removeRecursively();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }
};

#include "TelnetLatencyMeasurementTest.moc"
MUDLET_GROUPED_TEST_MAIN(TelnetLatencyMeasurementTest)

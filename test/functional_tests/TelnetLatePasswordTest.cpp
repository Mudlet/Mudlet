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
 * A password that only arrives after the timer-driven auto-login has passed its
 * password step - what an unanswered keychain prompt produces, since the profile
 * now loads and connects without waiting for the answer.
 *
 * cTelnet::sendOutstandingAutoLoginPassword() types it for the player, but only
 * while the game is provably still waiting at that prompt: sent a moment too
 * late it appears unmasked on screen and reaches the game as a command. So a
 * stub game drives a real profile through the login and the cases below place
 * the password against each state the game can be in when it turns up.
 *
 * Run with: ctest -R TelnetLatePasswordTest -V
 */

#include <QSignalSpy>
#include <QPointer>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QtTest/QtTest>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <algorithm>
#include <chrono>
#include <memory>
#if defined(INCLUDE_OWN_QT6_KEYCHAIN)
#include <qtkeychain/keychain.h>
#else
#include <qt6keychain/keychain.h>
#endif

#include "AutoLoginDelaysTestHelper.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "CredentialManager.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "TMainConsole.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

namespace {
const QByteArray csLoginLine = QByteArrayLiteral("player\r\n");
const QByteArray csPasswordLine = QByteArrayLiteral("secret\r\n");
const QByteArray csCommandLine = QByteArrayLiteral("look\r\n");
const QByteArray csPasswordPrompt = QByteArrayLiteral("Password:\r\n");
// IAC WILL ECHO / IAC WONT ECHO - a game masking input, and releasing it again.
const QByteArray csMaskOn = QByteArrayLiteral("\xff\xfb\x01");
const QByteArray csMaskOff = QByteArrayLiteral("\xff\xfc\x01");
// IAC WILL SGA - with ECHO already on, what a character-at-a-time server negotiates up front.
const QByteArray csSgaOn = QByteArrayLiteral("\xff\xfb\x03");
} // namespace

// A game that says nothing unless the test tells it to, and records what the client typed. Only
// the text matters here - the client's telnet negotiation is parsed off so that an IAC DO ECHO
// answering the mask cannot be mistaken for input.
class PasswordPromptServerStub : public QObject
{
    Q_OBJECT

public:
    explicit PasswordPromptServerStub(QObject* parent = nullptr)
    : QObject(parent)
    {
        connect(&mServer, &QTcpServer::newConnection, this, &PasswordPromptServerStub::onNewConnection);
    }

    // An ephemeral port, so concurrent test runs cannot collide on a fixed one.
    bool start() { return mServer.listen(QHostAddress::LocalHost, 0); }
    quint16 serverPort() const { return mServer.serverPort(); }
    QByteArray receivedText() const { return mReceivedText; }
    // Sent the moment a client connects, before it has typed anything - the way a game that
    // negotiates its options up front greets a connection.
    void setGreeting(const QByteArray& greeting) { mGreeting = greeting; }

    void sendRaw(const QByteArray& data)
    {
        if (!mClient) {
            return;
        }
        mClient->write(data);
        mClient->flush();
    }

private slots:
    void onNewConnection()
    {
        mClient = mServer.nextPendingConnection();
        if (!mClient) {
            return;
        }
        connect(mClient, &QTcpSocket::readyRead, this, &PasswordPromptServerStub::onReadyRead);
        if (!mGreeting.isEmpty()) {
            mClient->write(mGreeting);
            mClient->flush();
        }
        connect(mClient, &QTcpSocket::disconnected, mClient, &QObject::deleteLater);
    }

    void onReadyRead()
    {
        mBuffer.append(mClient->readAll());
        parseBuffer();
    }

private:
    // The IAC that begins an IAC SE, honouring an escaped IAC IAC inside the subnegotiation.
    int findSubnegotiationEnd(int from) const
    {
        int j = from;
        while (j + 1 < mBuffer.size()) {
            if (static_cast<unsigned char>(mBuffer.at(j)) == static_cast<unsigned char>(TN_IAC)) {
                const unsigned char next = static_cast<unsigned char>(mBuffer.at(j + 1));
                if (next == static_cast<unsigned char>(TN_IAC)) {
                    j += 2;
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
                i += 3;
                continue;
            }
            if (cmd == static_cast<unsigned char>(TN_SB)) {
                const int end = findSubnegotiationEnd(i + 2);
                if (end == -1) {
                    break; // incomplete subnegotiation
                }
                i = end + 2;
                continue;
            }
            i += 2; // any other 2-byte IAC command
        }
        mBuffer = mBuffer.mid(i);
    }

    QTcpServer mServer;
    QPointer<QTcpSocket> mClient;
    QByteArray mBuffer;
    QByteArray mReceivedText;
    QByteArray mGreeting;
};

class TelnetLatePasswordTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    PasswordPromptServerStub* mpServer = nullptr;
    const QString mHostname = qsl("Test-LatePassword");
    QString mPort; // assigned the stub's actual loopback port in init()
    QList<QPointer<QKeychain::Job>> mHeldReads;

    // Long enough that the login is set on the loaded profile before the username timer reads it,
    // and that a prompt sent after the login line arrives before the password step runs.
    static constexpr int csUsernameDelayMs = 800;
    static constexpr int csPasswordDelayMs = 1000;

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own: sharing the developer's ~/.config/mudlet means
        // sharing a profile list, so a second copy of this test running at the same time is told
        // the name it types is already in use and never gets an enabled Connect button.
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());
        // Belt and braces alongside setStorePasswordsSecurely(false) below: no path this test
        // reaches may put a keychain prompt on the developer's screen.
        qputenv("MUDLET_TEST_MODE", "1");
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new PasswordPromptServerStub(qApp);
        QVERIFY2(mpServer->start(), "PasswordPromptServerStub failed to bind a loopback port");
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mHostname);
    }

    void cleanup()
    {
        answerHeldReads();
        mHeldReads.clear();
        delete mpServer;
        mpServer = nullptr;
        delete mudlet::self();
        deleteProfileDirectory(mHostname);
    }

    // ---- The game is still at its password prompt --------------------------

    // P1: the server is still masking input, so the prompt it printed is still the one waiting.
    void testLatePasswordIsSentWhileTheServerStillMasksInput()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = connectWithLoginAndNoPassword();
        QVERIFY(host);

        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");
        QVERIFY2(waitForThePasswordStep(host), "the auto-login never reached its password step");
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        deliverLatePassword(host);
        QVERIFY2(waitForReceivedText(csLoginLine + csPasswordLine), "the late password was not sent to the still-masked prompt");
        QVERIFY2(host->mTelnet.mTimerPasswordModeTimeout && host->mTelnet.mTimerPasswordModeTimeout->isActive(),
                 "the late password did not start the safety timeout against a game that never releases the mask, as the auto-login password does");
    }

    // P2: the mask is still on, and a command the player's own package turned down never reached
    // the prompt - so nothing has taken it over and the password is still what the game wants.
    void testADeniedCommandLeavesTheLatePasswordArmed()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = connectWithLoginAndNoPassword();
        QVERIFY(host);

        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");
        QVERIFY2(waitForThePasswordStep(host), "the auto-login never reached its password step");
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        QVERIFY2(host->mLuaInterpreter.compileAndExecuteScript(qsl("registerAnonymousEventHandler(\"sysDataSendRequest\", function() denyCurrentSend() end)")),
                 "the denying event handler could not be registered, so this test cannot cover a denied command");
        host->send(qsl("look"));
        // Nothing to wait for, so give a send that should not happen the same margin as one that
        // should before concluding it did not:
        QTest::qWait(500ms);
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        deliverLatePassword(host);
        QVERIFY2(waitForReceivedText(csLoginLine + csPasswordLine), "a command the game never saw disarmed the late password");
    }

    // The password goes out with no sysDataSendRequest, so no handler can mean to deny it
    void testADenyOutsideASendRequestDoesNotDropThePassword()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = connectWithLoginAndNoPassword();
        QVERIFY(host);

        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");
        QVERIFY2(waitForThePasswordStep(host), "the auto-login never reached its password step");

        QVERIFY(host->mLuaInterpreter.compileAndExecuteScript(qsl("denyCurrentSend()")));
        deliverLatePassword(host);
        QVERIFY2(waitForReceivedText(csLoginLine + csPasswordLine), "a denyCurrentSend() made outside a handler dropped the password");
    }

    // P3: a line-mode game that masks its login prompt as well as its password prompt has ECHO
    // and SGA on from its first byte, which is also what a character-at-a-time server looks like.
    // The login line going out under that mask must not start the character-at-a-time verdict:
    // nothing withdrew the mask, and the game is sitting at its password prompt.
    void testLatePasswordIsSentToAGameThatMasksItsLoginPromptToo()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        mpServer->setGreeting(csMaskOn + csSgaOn + QByteArrayLiteral("Name: "));
        Host* host = connectWithLoginAndNoPassword();
        QVERIFY(host);
        QVERIFY2(host->isRemoteEchoingActive(), "the greeting's WILL ECHO did not put the client into masking mode");
        QVERIFY2(host->mTelnet.mServerRequestedSGA, "the greeting's WILL SGA was not recorded");

        mpServer->sendRaw(csPasswordPrompt);
        QVERIFY2(waitForConsoleContains(host, qsl("Password:")), "the prompt never reached the client");
        QVERIFY2(waitForThePasswordStep(host), "the auto-login never reached its password step");
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        QVERIFY2(!host->mTelnet.mTimerCharacterModeDetect || !host->mTelnet.mTimerCharacterModeDetect->isActive(), "the login line started the character-at-a-time detection");
        // Past the detection window (CHARACTER_MODE_DETECT, 3 s), so a verdict the login line had
        // started some other way would have latched by now and refused the password below
        QTest::qWait(3500ms);
        QVERIFY(!host->mTelnet.mCharacterModeDetected);

        deliverLatePassword(host);
        QVERIFY2(waitForReceivedText(csLoginLine + csPasswordLine), "the late password was not sent to the still-masked password prompt");
    }

    // ---- Nothing proves the prompt is still waiting ------------------------

    // N0: no ECHO negotiation at all, so there is no proof the prompt on screen is still the
    // password one - "the server has said nothing since" would fit any question it had asked.
    void testLatePasswordIsNotSentAtAQuietPrompt()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = connectWithLoginAndNoPassword();
        QVERIFY(host);

        mpServer->sendRaw(csPasswordPrompt);
        QVERIFY2(waitForConsoleContains(host, qsl("Password:")), "the prompt never reached the client");
        QVERIFY2(waitForThePasswordStep(host), "the auto-login never reached its password step");
        QCOMPARE(mpServer->receivedText(), csLoginLine);
        QVERIFY(!host->isRemoteEchoingActive());

        deliverLatePassword(host);
        QVERIFY2(waitForConsoleContains(host, qsl("too late for the automatic login")), "the player was not told why the password was not sent");
        QCOMPARE(mpServer->receivedText(), csLoginLine);
    }

    // N1: the mask was released and the game printed something else, so whatever is reading input
    // now is not the password prompt.
    void testLatePasswordIsNotSentAfterTheGameMovedOn()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = connectWithLoginAndNoPassword();
        QVERIFY(host);

        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");
        QVERIFY2(waitForThePasswordStep(host), "the auto-login never reached its password step");
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        mpServer->sendRaw(csMaskOff + QByteArrayLiteral("Timed out.\r\n"));
        QVERIFY2(waitForMasking(host, false), "the client never left password-masking mode");

        deliverLatePassword(host);
        QVERIFY2(waitForConsoleContains(host, qsl("too late for the automatic login")), "the player was not told why the password was not sent");
        QCOMPARE(mpServer->receivedText(), csLoginLine);
    }

    // N6: the mask was released and later put up again. The prompt the password step found is
    // over, and whatever masked question the game is asking now is a different one - a mask is
    // only proof of the prompt it was on for.
    void testLatePasswordIsNotSentToAMaskTheGamePutUpAgain()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = connectWithLoginAndNoPassword();
        QVERIFY(host);

        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");
        QVERIFY2(waitForThePasswordStep(host), "the auto-login never reached its password step");
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        mpServer->sendRaw(csMaskOff + QByteArrayLiteral("Timed out.\r\n"));
        QVERIFY2(waitForMasking(host, false), "the client never left password-masking mode");
        mpServer->sendRaw(QByteArrayLiteral("Delete this character? Enter its password to confirm:\r\n") + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client did not enter password-masking mode for the second prompt");

        deliverLatePassword(host);
        QVERIFY2(waitForConsoleContains(host, qsl("too late for the automatic login")), "the player was not told why the password was not sent");
        QCOMPARE(mpServer->receivedText(), csLoginLine);
    }

    // N2: the player typed at the prompt themselves, so it is their input the game is answering
    // and not a password Mudlet still owes it.
    void testLatePasswordIsNotSentAfterTheUserTookOver()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = connectWithLoginAndNoPassword();
        QVERIFY(host);

        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");
        QVERIFY2(waitForThePasswordStep(host), "the auto-login never reached its password step");
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        host->send(qsl("look"));
        QVERIFY2(waitForReceivedText(csLoginLine + csCommandLine), "the typed command never reached the game");

        deliverLatePassword(host);
        // Nothing to wait for, so give a send that should not happen the same margin as one that
        // should before concluding it did not:
        QTest::qWait(500ms);
        QCOMPARE(mpServer->receivedText(), csLoginLine + csCommandLine);
    }

    // N3: GMCP Char.Login took the login over, which cancels the login timers - the auto-login has
    // no prompt of its own left, so the password goes nowhere and there is nothing to explain.
    void testLatePasswordIsNotSentAfterTheLoginTimersWereCancelled()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = connectWithLoginAndNoPassword();
        QVERIFY(host);

        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");
        QVERIFY2(waitForThePasswordStep(host), "the auto-login never reached its password step");
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        host->mTelnet.cancelLoginTimers();

        deliverLatePassword(host);
        QTest::qWait(500ms);
        QCOMPARE(mpServer->receivedText(), csLoginLine);
        QVERIFY2(!consoleContains(host, qsl("too late for the automatic login")), "a login Mudlet is not driving was told about a password it never owed");
    }

    // N4: a profile with a login and no password at all - nothing is on its way, so the password
    // step is never armed and a password set by hand later has no claim on the prompt.
    void testALoginOnlyProfileNeverArmsThePasswordStep()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = connectWithLoginAndNoPassword(KeychainAnswer::NothingStored);
        QVERIFY(host);

        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");
        waitOutThePasswordStep();
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        deliverLatePassword(host);
        QTest::qWait(500ms);
        QCOMPARE(mpServer->receivedText(), csLoginLine);
        QVERIFY2(!consoleContains(host, qsl("too late for the automatic login")), "a profile that never had a password waiting was told one arrived too late");
    }

    // N7: the keychain did answer after the lookup gave up, but without the password - the player
    // denied the prompt. That answer is as final as any other, so the password step is not armed
    // for a password that is no longer on its way.
    void testALateRefusalLeavesThePasswordStepUnarmed()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = connectWithLoginAndNoPassword(KeychainAnswer::TimedOutThenRefused);
        QVERIFY(host);

        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");
        waitOutThePasswordStep();
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        deliverLatePassword(host);
        QTest::qWait(500ms);
        QCOMPARE(mpServer->receivedText(), csLoginLine);
    }

    // ---- The connection the login was for has gone -------------------------

    void testAPasswordStillDueIsNotSentToTheNextConnection()
    {
        // The next login comes later than the last one's password would have
        const ScopedAutoLoginDelays delays(csPasswordDelayMs + 500, csPasswordDelayMs);
        Host* host = TestProfile::create(mHostname, qsl("localhost"), mPort, 20s);
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));
        QVERIFY2(waitForReceivedText(csLoginLine, 15000), "the auto-login never sent the login line");
        mpServer->sendRaw(csMaskOn);
        QVERIFY2(QTest::qWaitFor([host]() {
                     return host->isRemoteEchoingActive();
                 }),
                 "the mask never reached the client");

        QSignalSpy entryWanted(host, &Host::signal_passwordEntryWantedChanged);
        host->mTelnet.reconnect();
        QVERIFY2(waitForReceivedText(csLoginLine + csLoginLine + csPasswordLine, 10000), "the new connection was not sent exactly one login and password");
        for (const auto& change : std::as_const(entryWanted)) {
            QVERIFY2(!change.constFirst().toBool(), "the player was asked for a password as the connection ended");
        }
    }

    // The saved login is for the profile's own game, so another that a script connects to never sees it
    void testAnotherGameIsNotSentTheSavedLogin()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        PasswordPromptServerStub otherGame;
        QVERIFY(otherGame.start());
        Host* host = TestProfile::create(mHostname, qsl("localhost"), mPort, 20s);
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        QVERIFY(host->mLuaInterpreter.compileAndExecuteScript(qsl("connectToServer('localhost', %1, false)").arg(otherGame.serverPort())));
        QVERIFY2(waitForConsoleContains(host, qsl("Not logging in automatically")), "the player was not told why they were not logged in");
        QTest::qWait(csUsernameDelayMs + csPasswordDelayMs + 500);
        QCOMPARE(otherGame.receivedText(), QByteArray());

        // Saved to the profile, it is the profile's own game
        QVERIFY(host->mLuaInterpreter.compileAndExecuteScript(qsl("connectToServer('localhost', %1, true)").arg(otherGame.serverPort())));
        QVERIFY2(QTest::qWaitFor(
                         [&otherGame]() {
                             return otherGame.receivedText() == csLoginLine + csPasswordLine;
                         },
                         10s),
                 "an address saved to the profile was not logged in to");
    }

    void testAProfileWithNoAddressIsStillLoggedIn()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        PasswordPromptServerStub game;
        QVERIFY(game.start());
        Host* host = TestProfile::create(mHostname, qsl("localhost"), mPort, 20s);
        QVERIFY(host);
        host->setUrl(QString());
        host->setLogin(qsl("player"));
        host->setPass(qsl("secret"));

        QVERIFY(host->mLuaInterpreter.compileAndExecuteScript(qsl("connectToServer('localhost', %1, false)").arg(game.serverPort())));
        QVERIFY2(QTest::qWaitFor(
                         [&game]() {
                             return game.receivedText() == csLoginLine + csPasswordLine;
                         },
                         10s),
                 "the profile was not logged in");
    }

    // ---- The profile's own keychain lookup ---------------------------------

    // K1: Host::loadSecuredPassword()'s lookup, from its start to its late answer, against a
    // keychain that answers only when the test says so. A password is on its way - so the login
    // step arms the password step - while the lookup is out and after its deadline, until the
    // keychain answers; a refusal then is final.
    // Every other test of the storage preference with a main window stands in for it with the testing
    // override, so this is the one that reads it where the running application keeps it: Preferences ->
    // Store passwords in.
    void testTheCredentialManagerFollowsThePlayersStoragePreference()
    {
        CredentialManager::profileStorageOverrideForTesting().reset();

        mudlet::self()->setStorePasswordsSecurely(false);
        QCOMPARE(CredentialManager::profileStoragePreferred(), true);

        mudlet::self()->setStorePasswordsSecurely(true);
        QCOMPARE(CredentialManager::profileStoragePreferred(), false);
    }

    // A saved password the store will not hand over leaves auto-login sending nothing, which the player
    // can only make sense of if told. The connection dialog hands over a typed password only after the
    // profile's own lookup has answered, so it is decided at the password step.
    void testAPasswordTheStoreWontReadIsReported_data()
    {
        QTest::addColumn<bool>("refused");
        QTest::addColumn<QString>("login");
        QTest::addColumn<QString>("typedPassword");
        QTest::addColumn<bool>("reported");

        QTest::newRow("nothing saved") << false << qsl("player") << QString() << false;
        QTest::newRow("the store refused it") << true << qsl("player") << QString() << true;
        QTest::newRow("refused, but typed in the connection dialog") << true << qsl("player") << qsl("typed-in-the-dialog") << false;
        QTest::newRow("refused, with no login to send it after") << true << QString() << QString() << false;
    }

    void testAPasswordTheStoreWontReadIsReported()
    {
        QFETCH(bool, refused);
        QFETCH(QString, login);
        QFETCH(QString, typedPassword);
        QFETCH(bool, reported);

        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = TestProfile::create(mHostname, qsl("localhost"), mPort, 20s);
        QVERIFY(host);
        host->setLogin(login);
        host->setPass(QString());
        const QString passwordFile = CredentialManager::generateFilePath(mHostname, qsl("character"));
        const auto unblock = qScopeGuard([&passwordFile] {
            QDir(passwordFile).removeRecursively();
        });
        if (refused) {
            QVERIFY(QDir().mkpath(passwordFile));
        }
        host->lookUpSecuredPassword(new CredentialManager(host));
        QVERIFY2(QTest::qWaitFor(
                         [host]() {
                             return !host->mSecuredPasswordPending;
                         },
                         2s),
                 "the profile's lookup never answered");
        QCOMPARE(host->mSecuredPasswordUnreadable, refused);
        host->setPass(typedPassword);

        const QString warning = qsl("Could not check for a saved password");
        if (reported) {
            QVERIFY2(waitForConsoleContains(host, warning), "a saved password the store would not hand over was not reported");
        } else {
            QVERIFY2(!waitForConsoleContains(host, warning, csUsernameDelayMs + 1000), "the player was told no password would be sent when that was not why");
        }
    }

    // A lookup still out at the login step arms the password step for its password, so a refusal that
    // comes back before that step is reported there
    void testARefusalAfterTheLoginStepIsReportedAtThePasswordStep()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = TestProfile::create(mHostname, qsl("localhost"), mPort, 20s);
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(QString());
        host->mSecuredPasswordPending = true;
        QVERIFY2(waitForReceivedText(csLoginLine, 15000), "the auto-login never sent the login line");

        const QString warning = qsl("Could not check for a saved password");
        QVERIFY2(!consoleContains(host, warning), "a password still on its way was reported as unreadable");
        host->mSecuredPasswordPending = false;
        host->mSecuredPasswordUnreadable = true;
        QVERIFY2(waitForConsoleContains(host, warning, csPasswordDelayMs + 2000), "a refusal that came back after the login step was never reported");
    }

    void testTheProfilesLookupKeepsAPasswordOnItsWayUntilTheKeychainAnswers()
    {
        Host* host = TestProfile::create(mHostname, qsl("localhost"), mPort, 20s);
        QVERIFY(host);
        host->setLogin(qsl("player"));
        host->setPass(QString());

        auto reads = std::make_shared<QList<QPointer<QKeychain::Job>>>();
        QPointer<CredentialManager> manager = new CredentialManager(host);
        manager->mOperationTimeoutMs = 300;
        // Never started, so nothing reaches the real keychain: the test answers each read itself
        manager->mJobStartHook = [reads](QKeychain::Job* job) {
            reads->append(job);
            return false;
        };
        // The keychain path is the one under test, and two things route CredentialManager away from
        // it: MUDLET_TEST_MODE, and - since saved sign-ins began following the "Store passwords in"
        // preference (#11029) - the preference this class turns off in init() so that no case can
        // reach the real keychain by accident. Both are read as the lookup starts, so both go back
        // immediately afterwards; the job hook above is what actually keeps the reads away from the
        // machine's own store.
        qunsetenv("MUDLET_TEST_MODE");
        mudlet::self()->setStorePasswordsSecurely(true);
        host->lookUpSecuredPassword(manager);
        mudlet::self()->setStorePasswordsSecurely(false);
        qputenv("MUDLET_TEST_MODE", "1");

        QVERIFY2(!reads->isEmpty(), "the lookup never read the keychain, so this test cannot cover it");
        QVERIFY2(host->hasAutoLoginCredentials(), "a password on its way from the keychain does not arm the password step");

        // The lookup gives up at its deadline and the profile deletes its manager
        QVERIFY2(QTest::qWaitFor(
                         [&manager]() {
                             return manager.isNull();
                         },
                         5s),
                 "the lookup never answered at its deadline");
        QVERIFY2(host->hasAutoLoginCredentials(), "a lookup that timed out stopped the password step waiting for the answer it still owes");
        QVERIFY2(!waitForConsoleContains(host, qsl("Could not check for a saved password"), 500), "a lookup still waiting on the keychain told the player it could not check");

        QPointer<QKeychain::Job> read = reads->constFirst();
        QVERIFY2(read, "the read the lookup gave up on was deleted before the keychain answered it");
        read->emitFinishedWithError(QKeychain::AccessDenied, qsl("synthetic: the prompt was denied"));
        QVERIFY2(!host->hasAutoLoginCredentials(), "the keychain refusing the password late left the password step waiting for it");
    }

    // K2: a keychain that never answers - a secret service that hangs - holds the lookup until its deadline, long
    // after the auto-login's password step, while the encrypted file it falls back to then has the password all along.
    // No mask either: a game that never negotiates ECHO is one a late password is never typed at.
    void testAKeychainThatNeverAnswersDoesNotHoldBackTheEncryptedFilesPassword()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = createProfileWithASavedPasswordInTheFile(qsl("secret"));
        QVERIFY(host);
        const auto removeFile = qScopeGuard([this]() {
            CredentialManager::removeCredential(mHostname, qsl("character"));
        });
        QPointer<CredentialManager> manager = lookUpWithASilentKeychain(host);
        QVERIFY2(!mHeldReads.isEmpty(), "the lookup never read the keychain, so this test cannot cover it");

        QVERIFY2(waitForReceivedText(csLoginLine + csPasswordLine, 15000),
                 qPrintable(qsl("the password in the encrypted file was not sent while the keychain was silent - the game has: %1").arg(QString::fromUtf8(mpServer->receivedText()))));
        QVERIFY2(host->mSecuredPasswordPending, "the lookup answered, so this run did not keep the keychain silent");

        answerHeldReads();
        QVERIFY2(std::all_of(mHeldReads.cbegin(),
                             mHeldReads.cend(),
                             [](const QPointer<QKeychain::Job>& read) {
                                 return read.isNull();
                             }),
                 "a keychain read outlived its answer");
        QVERIFY2(QTest::qWaitFor(
                         [&manager]() {
                             return manager.isNull();
                         },
                         5s),
                 "the profile kept its lookup's manager after the lookup ended");
    }

    // K3: the same silent keychain, but the game masks its password prompt, so a password that turns up later can
    // still be typed at it. The keychain's own answer is the one that goes, as the file's copy may be older.
    void testAMaskedPromptWaitsForTheKeychainRatherThanTheEncryptedFilesCopy()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = createProfileWithASavedPasswordInTheFile(qsl("older"));
        QVERIFY(host);
        const auto removeFile = qScopeGuard([this]() {
            CredentialManager::removeCredential(mHostname, qsl("character"));
        });
        lookUpWithASilentKeychain(host);
        QVERIFY2(!mHeldReads.isEmpty(), "the lookup never read the keychain, so this test cannot cover it");
        QVERIFY2(waitForReceivedText(csLoginLine, 15000), "the auto-login never sent the login line");

        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");
        QVERIFY2(waitForThePasswordStep(host),
                 qPrintable(qsl("the password step did not wait for the keychain at a masked prompt - the game has: %1").arg(QString::fromUtf8(mpServer->receivedText()))));
        QCOMPARE(mpServer->receivedText(), csLoginLine);

        deliverLatePassword(host);
        QVERIFY2(waitForReceivedText(csLoginLine + csPasswordLine), "the keychain's password was not typed at the still-masked prompt");
    }

    // K4: the file's copy went out, then the game masked - its prompt arriving after the password step, as on a slow
    // connection - and the lookup's deadline read the same copy again. Nothing goes out twice; the keychain's later,
    // different answer is the one kept, and the player is told why the login may have failed.
    void testTheKeychainsLaterAnswerReplacesTheEncryptedFilesCopyWithoutASecondSend()
    {
        const ScopedAutoLoginDelays delays(csUsernameDelayMs, csPasswordDelayMs);
        Host* host = createProfileWithASavedPasswordInTheFile(qsl("secret"));
        QVERIFY(host);
        const auto removeFile = qScopeGuard([this]() {
            CredentialManager::removeCredential(mHostname, qsl("character"));
        });
        // After the password step, at about 1.8s from the connection
        lookUpWithASilentKeychain(host, 4000);
        QVERIFY2(!mHeldReads.isEmpty(), "the lookup never read the keychain, so this test cannot cover it");

        QVERIFY2(waitForReceivedText(csLoginLine + csPasswordLine, 15000),
                 qPrintable(qsl("the password in the encrypted file was not sent while the keychain was silent - the game has: %1").arg(QString::fromUtf8(mpServer->receivedText()))));
        QVERIFY2(host->mSecuredPasswordPending, "the lookup reached its deadline before the password step, so this run cannot cover what follows it");
        mpServer->sendRaw(csPasswordPrompt + csMaskOn);
        QVERIFY2(waitForMasking(host, true), "the client never entered password-masking mode");

        QVERIFY2(QTest::qWaitFor(
                         [host]() {
                             return !host->mSecuredPasswordPending;
                         },
                         5s),
                 "the lookup never answered at its deadline");
        QTest::qWait(500ms);
        QCOMPARE(mpServer->receivedText(), csLoginLine + csPasswordLine);
        QVERIFY2(!consoleContains(host, qsl("password manager answered")), "the player was told the password was replaced when it was not");

        host->securedPasswordAnswered(true, qsl("newer"), QString(), false);
        QCOMPARE(host->getPass(), qsl("newer"));
        QVERIFY2(waitForConsoleContains(host, qsl("password manager answered")), "the player was not told the login used an older copy of the password than the keychain's");
        QTest::qWait(500ms);
        QCOMPARE(mpServer->receivedText(), csLoginLine + csPasswordLine);
    }

private:
    // How the profile's keychain lookup answered, which is what decides whether the auto-login
    // arms its password step for a password still on its way
    enum class KeychainAnswer {
        // The lookup gave up waiting on the keychain, which may still answer
        TimedOut,
        // ... and the keychain then answered without the password
        TimedOutThenRefused,
        // Nothing is stored anywhere
        NothingStored,
    };

    // Drives the dialog to create and connect the profile, then hands it a login, and answers its
    // keychain lookup as answer says - before the username timer reads the result. Returns with
    // the game's stub holding the login line, which is where each case takes over.
    Host* connectWithLoginAndNoPassword(KeychainAnswer answer = KeychainAnswer::TimedOut)
    {
        Host* host = TestProfile::create(mHostname, qsl("localhost"), mPort, 20s);
        if (!host) {
            qWarning("No active host");
            return nullptr;
        }
        host->setLogin(qsl("player"));
        host->setPass(QString());
        switch (answer) {
        case KeychainAnswer::TimedOut:
            host->securedPasswordAnswered(false, QString(), qsl("Operation timed out"), true);
            break;
        case KeychainAnswer::TimedOutThenRefused:
            host->securedPasswordAnswered(false, QString(), qsl("Operation timed out"), true);
            host->securedPasswordAnswered(false, QString(), qsl("Could not read the keychain: access denied"), false);
            break;
        case KeychainAnswer::NothingStored:
            host->securedPasswordAnswered(false, QString(), qsl("No stored credentials found for profile %1").arg(mHostname), false);
            break;
        }

        if (!waitForReceivedText(csLoginLine, 15000)) {
            qWarning() << "The auto-login never sent the login line - the stub has:" << mpServer->receivedText();
            return nullptr;
        }
        return host;
    }

    // A profile with a login, whose password is in the encrypted file alone
    Host* createProfileWithASavedPasswordInTheFile(const QString& password)
    {
        Host* host = TestProfile::create(mHostname, qsl("localhost"), mPort, 20s);
        if (!host) {
            return nullptr;
        }
        host->setLogin(qsl("player"));
        host->setPass(QString());
        if (!CredentialManager::storeCredential(mHostname, qsl("character"), password)) {
            qWarning("Could not save the password to the encrypted file");
            return nullptr;
        }
        return host;
    }

    // The profile's own lookup against a keychain that never answers - a secret service that hangs. Its reads are
    // never started, and wait in mHeldReads for answerHeldReads().
    QPointer<CredentialManager> lookUpWithASilentKeychain(Host* host, int deadlineMs = CredentialManager::OPERATION_TIMEOUT_MS)
    {
        QPointer<CredentialManager> manager = new CredentialManager(host);
        manager->mOperationTimeoutMs = deadlineMs;
        manager->mJobStartHook = [this](QKeychain::Job* job) {
            mHeldReads.append(job);
            return false;
        };
        // MUDLET_TEST_MODE and the storage preference both keep CredentialManager off the keychain, and both are
        // read as the lookup starts, so both go back straight after
        qunsetenv("MUDLET_TEST_MODE");
        mudlet::self()->setStorePasswordsSecurely(true);
        host->lookUpSecuredPassword(manager);
        mudlet::self()->setStorePasswordsSecurely(false);
        qputenv("MUDLET_TEST_MODE", "1");
        return manager;
    }

    // A lookup still waiting when the run ends keeps its reads and their parent, which the leak check counts
    void answerHeldReads()
    {
        // By index: an answer can start the next read, which the hook appends
        for (qsizetype index = 0; index < mHeldReads.size(); ++index) {
            if (const QPointer<QKeychain::Job> read = mHeldReads.at(index)) {
                read->emitFinishedWithError(QKeychain::EntryNotFound, qsl("synthetic: nothing stored"));
            }
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // With no password in hand the password step marks one as owed, which is what the late
    // password is checked against. Waiting for the mark rather than for the timer keeps a slow run
    // from delivering the password first, where the password step would then send it the usual way.
    static bool waitForThePasswordStep(Host* host)
    {
        return QTest::qWaitFor(
                [host]() {
                    return host->mTelnet.mAutoLoginPasswordOutstanding;
                },
                8s);
    }

    // A password step that was never armed leaves no mark to wait for, so the cases about one wait
    // out its timer instead: long enough for it to have fired, had it been armed.
    static void waitOutThePasswordStep() { QTest::qWait(csPasswordDelayMs + 500); }

    bool waitForReceivedText(const QByteArray& expected, int timeoutMs = 4000)
    {
        return QTest::qWaitFor(
                [this, &expected]() {
                    return mpServer->receivedText() == expected;
                },
                timeoutMs);
    }

    // Whether the game has input masked, which is the client's own record of a password prompt
    // being open - and the state sendOutstandingAutoLoginPassword() reads.
    static bool waitForMasking(Host* host, bool masked, int timeoutMs = 8000)
    {
        return QTest::qWaitFor(
                [host, masked]() {
                    return host->isRemoteEchoingActive() == masked;
                },
                timeoutMs);
    }

    // What the keychain lookup's late answer hands the profile once the prompt is answered
    static void deliverLatePassword(Host* host) { host->securedPasswordAnswered(true, qsl("secret"), QString(), false); }

    // The console wraps a printed line at its width, so the text is stitched back together and its
    // whitespace normalised before matching - a phrase must not stop being found because the line
    // it sits on happened to be broken part way through it.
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
        return all.simplified().contains(substring);
    }

    static bool waitForConsoleContains(Host* host, const QString& substring, int timeoutMs = 4000)
    {
        return QTest::qWaitFor(
                [host, &substring]() {
                    return consoleContains(host, substring);
                },
                timeoutMs);
    }

    void deleteProfileDirectory(const QString& profileName) { TestProfile::removeProfileDirectory(profileName); }
};

#include "TelnetLatePasswordTest.moc"
MUDLET_GROUPED_TEST_MAIN(TelnetLatePasswordTest)

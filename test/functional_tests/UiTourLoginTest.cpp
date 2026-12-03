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
 * The interface tour opens by itself over a new player's first profile. Over a
 * live game it waits for the player's first few lines and a lull in the game's
 * text, and anything typed while it is up closes it and reaches the input line.
 *
 * Run with: ctest -R UiTourLoginTest -V
 */

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "TCommandLine.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TPasswordEntry.h"
#include "TUiTour.h"
#include "TelnetServerStub.h"
#include "mudlet.h"

#include <QtTest/QtTest>

#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>

#include "GroupedTest.h"

using namespace std::chrono_literals;

class UiTourLoginTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mXdgDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpGame = nullptr;

    static TUiTour* openTour()
    {
        for (auto* pTour : mudlet::self()->findChildren<TUiTour*>()) {
            if (pTour->isVisible()) {
                return pTour;
            }
        }
        return nullptr;
    }

    static TCommandLine* commandLine(Host* pHost) { return pHost->mainConsoleView()->mpCommandLine.data(); }

    static TPasswordEntry* passwordBox(Host* pHost) { return pHost->mainConsoleView()->findChild<TPasswordEntry*>(); }

    static bool tourPending(Host* pHost) { return pHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(mudlet.uiTourPending == true)")); }

    // As a new player's first profile is opened, at a game asking who they are
    Host* openAtTheLogin(const QString& name)
    {
        MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1"));
        MudletApp::writeProfileData(name, qsl("port"), QString::number(mpGame->serverPort()));
        mudlet::self()->openProfile(name, true);
        Host* pHost = HostManager::self()->getHost(name);
        if (!pHost) {
            return nullptr;
        }
        if (!QTest::qWaitFor(
                    [pHost]() {
                        return pHost->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState;
                    },
                    5s)) {
            return nullptr;
        }
        return pHost;
    }

    static void sendALine(Host* pHost, const QString& line)
    {
        TCommandLine* pCommandLine = commandLine(pHost);
        QTest::keyClicks(pCommandLine, line);
        QTest::keyClick(pCommandLine, Qt::Key_Return);
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - cannot redirect the config dir for this test");
        }

        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        QVERIFY(mXdgDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mXdgDir.path())));
        qputenv("XDG_CONFIG_HOME", mXdgDir.path().toUtf8());

        mpGame = new TelnetServerStub(qApp);
        mpGame->setWelcomeMessage(qsl("What is your name? "));
        mpGame->start(qsl("127.0.0.1"));
        QVERIFY(mpGame->isListening());

        mudlet::start();
        mudlet::self()->setupConfig();
        QVERIFY(MudletApp::getMudletPath(enums::profilesPath).startsWith(mXdgDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        mudlet::self()->show();
        QVERIFY(QTest::qWaitForWindowExposed(mudlet::self()));
        QVERIFY(QTest::qWaitForWindowActive(mudlet::self()));
    }

    void cleanupTestCase()
    {
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
        delete mudlet::self();
        delete mpGame;
    }

    // Each case starts as if the tour had never been shown
    void init()
    {
        MudletApp::getQSettings()->setValue(qsl("uiTourShown"), false);
        QVERIFY(TUiTour::shouldShowOnFirstProfile());
    }

    void cleanup()
    {
        qDeleteAll(mudlet::self()->findChildren<TUiTour*>(Qt::FindDirectChildrenOnly));
        for (auto pHost : *HostManager::self()) {
            pHost->mTelnet.disconnectIt();
        }
    }

    void test_theTourWaitsOutTheLoginAndThenALullInTheGame()
    {
        Host* pHost = openAtTheLogin(qsl("UiTourLogin-Waits"));
        QVERIFY2(pHost, "the profile did not connect to the game");
        QVERIFY(pHost->getLuaInterpreter()->compileAndExecuteScript(qsl("uiTourFinishedSeen = false registerAnonymousEventHandler('sysUiTourFinished', function() uiTourFinishedSeen = true end)")));

        QTest::qWait(2500);
        QVERIFY2(!openTour(), "the tour opened over the game's login");

        sendALine(pHost, qsl("Newbie"));
        QTRY_VERIFY(mpGame->receivedSoFar().contains("Newbie"));
        mpGame->sendRaw("Password: ");
        sendALine(pHost, qsl("secret"));
        QTRY_VERIFY(mpGame->receivedSoFar().contains("secret"));
        QTest::qWait(5000);
        QVERIFY2(!openTour(), "the tour opened before the player was through the login");

        sendALine(pHost, QString());
        // The game is still talking, so the player is still reading
        for (int line = 0; line < 3; ++line) {
            mpGame->sendRaw("Welcome to the game!\n");
            QTest::qWait(2000);
            QVERIFY2(!openTour(), "the tour opened while the game's text was still arriving");
        }
        QVERIFY2(tourPending(pHost), "the profile was told the tour was over before it had begun");

        QTRY_VERIFY_WITH_TIMEOUT(openTour(), 6000);
        QTest::keyClick(openTour(), Qt::Key_Escape);
        QVERIFY(!openTour());
        QVERIFY2(pHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(mudlet.uiTourPending == false and uiTourFinishedSeen)")), "closing the tour did not tell the profile");
    }

    void test_typingWhileTheTourIsUpClosesItAndReachesTheInputLine()
    {
        Host* pHost = HostManager::self()->getHost(qsl("UiTourLogin-Waits"));
        QVERIFY2(pHost, "needs the profile test_theTourWaitsOutTheLoginAndThenALullInTheGame opens");
        mudlet::self()->dactionUiTour->trigger();
        QPointer<TUiTour> pTour = openTour();
        QVERIFY(pTour);
        QSignalSpy finished(pTour.data(), &TUiTour::signal_tourFinished);
        commandLine(pHost)->clear();

        // Through the window, as a keyboard does, so the letters after the first follow the focus
        for (const char letter : QByteArray("Newbie")) {
            QTest::keyClick(mudlet::self()->windowHandle(), letter);
        }

        QVERIFY2(!openTour(), "the tour stayed up over a player typing");
        QCOMPARE(commandLine(pHost)->toPlainText(), qsl("Newbie"));
        QCOMPARE(finished.count(), 1);
        QVERIFY2(!finished.at(0).at(0).toBool(), "typing past the tour was reported as going through it");
        QVERIFY(pHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(mudlet.uiTourPending == false)")));
        commandLine(pHost)->clear();
    }

    // AltGr arrives as Ctrl+Alt on Windows, and Option as Alt on macOS: an "@" in a name is typed that way
    void test_aCharacterTypedWithAltGrReachesTheInputLine()
    {
        Host* pHost = HostManager::self()->getHost(qsl("UiTourLogin-Waits"));
        QVERIFY2(pHost, "needs the profile test_theTourWaitsOutTheLoginAndThenALullInTheGame opens");
        commandLine(pHost)->clear();
        mudlet::self()->dactionUiTour->trigger();
        QPointer<TUiTour> pTour = openTour();
        QVERIFY(pTour);

        QKeyEvent altGr(QEvent::KeyPress, Qt::Key_Q, Qt::ControlModifier | Qt::AltModifier, qsl("@"));
        QApplication::sendEvent(pTour, &altGr);

        QVERIFY2(!openTour(), "a character typed with AltGr did not close the tour");
        QCOMPARE(commandLine(pHost)->toPlainText(), qsl("@"));
        commandLine(pHost)->clear();
    }

    void test_anInputMethodCommitReachesTheInputLine()
    {
        Host* pHost = HostManager::self()->getHost(qsl("UiTourLogin-Waits"));
        QVERIFY2(pHost, "needs the profile test_theTourWaitsOutTheLoginAndThenALullInTheGame opens");
        commandLine(pHost)->clear();
        mudlet::self()->dactionUiTour->trigger();
        QPointer<TUiTour> pTour = openTour();
        QVERIFY(pTour);

        QInputMethodEvent commit;
        commit.setCommitString(qsl("名前"));
        QApplication::sendEvent(pTour, &commit);

        QVERIFY2(!openTour(), "input method text did not close the tour");
        QCOMPARE(commandLine(pHost)->toPlainText(), qsl("名前"));
        commandLine(pHost)->clear();
    }

    // An input method only composes for a focused text field, and the tour has the focus
    void test_anInputMethodComposesOverTheTourForTheInputLine()
    {
        Host* pHost = HostManager::self()->getHost(qsl("UiTourLogin-Waits"));
        QVERIFY2(pHost, "needs the profile test_theTourWaitsOutTheLoginAndThenALullInTheGame opens");
        commandLine(pHost)->clear();
        mudlet::self()->dactionUiTour->trigger();
        QPointer<TUiTour> pTour = openTour();
        QVERIFY(pTour);

        for (QWidget* pFocusTarget : {static_cast<QWidget*>(pTour.data()), static_cast<QWidget*>(pTour->findChild<QPushButton*>())}) {
            QVERIFY(pFocusTarget);
            QInputMethodQueryEvent query(Qt::ImEnabled);
            QApplication::sendEvent(pFocusTarget, &query);
            QVERIFY2(query.value(Qt::ImEnabled).toBool(), "the input method stays off over the tour");
        }

        QInputMethodEvent composing(qsl("な"), {});
        QApplication::sendEvent(pTour, &composing);
        QVERIFY2(openTour(), "the tour closed mid-composition, which commits or drops what is being composed");

        QInputMethodEvent commit;
        commit.setCommitString(qsl("名前"));
        QApplication::sendEvent(pTour, &commit);
        QVERIFY2(!openTour(), "committed input method text did not close the tour");
        QCOMPARE(commandLine(pHost)->toPlainText(), qsl("名前"));
        QTRY_COMPARE(QApplication::focusWidget(), commandLine(pHost));
        commandLine(pHost)->clear();
    }

    // A game hides a password by taking over the echo, and Mudlet then types it into a box of its own
    void test_aPasswordTypedWhileTheTourIsUpGoesToThePasswordBox()
    {
        Host* pHost = HostManager::self()->getHost(qsl("UiTourLogin-Waits"));
        QVERIFY2(pHost, "needs the profile test_theTourWaitsOutTheLoginAndThenALullInTheGame opens");
        commandLine(pHost)->clear();
        pHost->mTelnet.connectIt(qsl("127.0.0.1"), mpGame->serverPort());
        QTRY_VERIFY(pHost->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState && mpGame->clientConnected());
        mpGame->sendRaw(QByteArray("\xff\xfb\x01Password: "));
        QTRY_VERIFY(passwordBox(pHost) && passwordBox(pHost)->isVisible());
        mudlet::self()->dactionUiTour->trigger();
        QPointer<TUiTour> pTour = openTour();
        QVERIFY(pTour);

        QInputMethodQueryEvent hints(Qt::ImHints);
        QApplication::sendEvent(pTour, &hints);
        QVERIFY2(hints.value(Qt::ImHints).toInt() & Qt::ImhHiddenText, "an input method would show the password");

        // An input method's text first, as the command line does not pass that on to the box itself
        QInputMethodEvent commit;
        commit.setCommitString(qsl("s3"));
        QApplication::sendEvent(pTour, &commit);
        for (const char letter : QByteArray("cret!")) {
            QTest::keyClick(mudlet::self()->windowHandle(), letter);
        }

        QVERIFY2(!openTour(), "typing a password did not close the tour");
        QCOMPARE(passwordBox(pHost)->text(), qsl("s3cret!"));
        QVERIFY2(commandLine(pHost)->toPlainText().isEmpty(), "a password went into the input line, in the clear");
        mpGame->sendRaw(QByteArray("\xff\xfc\x01"));
        QTRY_VERIFY(!passwordBox(pHost) || !passwordBox(pHost)->isVisible());
    }

    void test_theTourKeepsItsOwnKeysWithAProfileOpen()
    {
        Host* pHost = HostManager::self()->getHost(qsl("UiTourLogin-Waits"));
        QVERIFY2(pHost, "needs the profile test_theTourWaitsOutTheLoginAndThenALullInTheGame opens");
        mudlet::self()->dactionUiTour->trigger();
        QPointer<TUiTour> pTour = openTour();
        QVERIFY(pTour);
        auto* pBack = pTour->findChild<QPushButton*>(qsl("uiTourBackButton"));
        QVERIFY(!pBack->isEnabled());

        QTest::keyClick(pTour, Qt::Key_Return);
        QVERIFY2(pBack->isEnabled(), "Enter no longer moves the tour on");
        QTest::keyClick(pTour, Qt::Key_Left);
        QVERIFY2(!pBack->isEnabled(), "the arrow keys no longer move the tour");
        QTest::keyClick(pTour, Qt::Key_Space);
        QVERIFY2(pBack->isEnabled(), "Space no longer moves the tour on");
        QTest::keyClick(pTour, Qt::Key_C, Qt::ControlModifier);
        QVERIFY2(openTour(), "a shortcut closed the tour as typing would");
        QVERIFY(commandLine(pHost)->toPlainText().isEmpty());
        QTest::keyClick(pTour, Qt::Key_Escape);
        QVERIFY(!openTour());
    }

    void test_aLoginTheGameEndsShowsTheTourAtOnce()
    {
        Host* pHost = openAtTheLogin(qsl("UiTourLogin-Dropped"));
        QVERIFY2(pHost, "the profile did not connect to the game");
        QTest::qWait(1500);
        QVERIFY2(!openTour(), "the tour opened over the game's login");

        mpGame->closeClient();

        QTRY_VERIFY_WITH_TIMEOUT(openTour(), 3000);
    }

    // Nothing to log in to, so nothing to wait for
    void test_anOfflineProfileShowsTheTourAsBefore()
    {
        mudlet::self()->openProfile(qsl("UiTourLogin-Offline"), false);

        QTRY_VERIFY_WITH_TIMEOUT(openTour(), 3000);
    }
};

#include "UiTourLoginTest.moc"
MUDLET_GROUPED_TEST_MAIN(UiTourLoginTest)

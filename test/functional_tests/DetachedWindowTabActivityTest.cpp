/***************************************************************************
 *   Copyright (C) 2026 by the Mudlet development team                     *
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
 * A profile that gets new output while another tab is the one on show has its
 * tab marked, and the mark goes when the player switches to it. A detached
 * window has a tab bar of its own, and only the main window's used to be told -
 * so a profile behind another tab of a detached window never showed that it had
 * text waiting.
 *
 * Three profiles, because it takes two to hide one behind the other in a
 * detached window and the main window keeps a tab of its own.
 *
 * What a mark looks like, and which of two marks wins, is TabActivityMarkTest's
 * to cover - this is about the right bar being told.
 *
 * Run with: ctest -R DetachedWindowTabActivityTest -V
 */

#include <QApplication>
#include <QFileInfo>
#include <QLayout>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPointer>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QtTest>
#include <algorithm>
#include <chrono>
#include <string>

#include "MudletApp.h"
#include "PixelTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "HostManager.h"
#include "MudletInstanceCoordinator.h"
#include "TDetachedWindow.h"
#include "TMainConsole.h"
#include "TTabBar.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class DetachedWindowTabActivityTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpFirstHost = nullptr;
    Host* mpSecondHost = nullptr;
    Host* mpThirdHost = nullptr;
    QString mPort;
    const QString mLocalhost = qsl("localhost");
    const QString mFirstHostname = qsl("DetachedWindowTabActivity-First");
    const QString mSecondHostname = qsl("DetachedWindowTabActivity-Second");
    const QString mThirdHostname = qsl("DetachedWindowTabActivity-Third");
    const QString mClosingHostname = qsl("DetachedWindowTabActivity-Closing");
    const QString mOtherClosingHostname = qsl("DetachedWindowTabActivity-OtherClosing");

    // setupConfig() consults portable.txt before the XDG logic
    static bool portableMarkerPresent()
    {
        return QFileInfo::exists(qsl("%1/portable.txt").arg(QCoreApplication::applicationDirPath())) || QFileInfo::exists(qsl("%1/.config/mudlet/portable.txt").arg(QDir::homePath()));
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own. Sharing the developer's
        // ~/.config/mudlet means sharing a profile list, so a second copy of
        // this test running at the same time is told the name it types is
        // already in use and never gets an enabled Connect button. The
        // opt-in that makes setupConfig() adopt a directory is
        // $XDG_CONFIG_HOME/mudlet/profiles, not the mudlet directory alone.
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0); // ephemeral OS-assigned port avoids collisions across concurrent test runs
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        deleteProfileDirectory(mFirstHostname);
        deleteProfileDirectory(mSecondHostname);
        deleteProfileDirectory(mThirdHostname);

        mpFirstHost = startProfile(mFirstHostname);
        if (QTest::currentTestFailed()) {
            return;
        }
        mpSecondHost = startProfile(mSecondHostname);
        if (QTest::currentTestFailed()) {
            return;
        }
        mpThirdHost = startProfile(mThirdHostname);
    }

    void cleanupTestCase()
    {
        delete mpServer;
        mpServer = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            deleteProfileDirectory(mFirstHostname);
            deleteProfileDirectory(mSecondHostname);
            deleteProfileDirectory(mThirdHostname);
            deleteProfileDirectory(mClosingHostname);
            deleteProfileDirectory(mOtherClosingHostname);
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void cleanup()
    {
        // A case that failed part-way can leave its closing profiles open
        for (const QString& closingName : {mClosingHostname, mOtherClosingHostname}) {
            if (Host* pClosing = HostManager::self()->getHost(closingName)) {
                pClosing->forceClose();
                mudlet::self()->slot_closeProfileByName(closingName);
                QTRY_VERIFY(!HostManager::self()->getHost(closingName));
            }
        }
        // Whichever profiles a case left outside, so that each one starts from
        // three tabs in the main window
        const QStringList detachedProfiles = mudlet::self()->getDetachedWindows().keys();
        for (const QString& profileName : detachedProfiles) {
            mudlet::self()->slot_tabReattachRequested(profileName);
        }
        QVERIFY(mudlet::self()->getDetachedWindows().isEmpty());
        QCOMPARE(mudlet::self()->mpTabBar->count(), 3);
    }

    void test_gameTextForAProfileBehindAnotherTabMarksItsTab()
    {
        TDetachedWindow* pWindow = gatherSecondAndThirdIntoOneWindow();
        QVERIFY(pWindow);
        TTabBar* pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);
        QVERIFY2(!pTabBar->tabBold(mSecondHostname), "the tab is marked before any text has arrived, so finding it marked afterwards would prove nothing");

        sendGameText(mpSecondHost);

        QVERIFY2(pTabBar->tabBold(mSecondHostname), "the game sent text to a profile behind another tab of a detached window, and its tab does not say so");
        QVERIFY(!pTabBar->tabItalic(mSecondHostname));
    }

    // cTelnet posts whatever followed the server's last newline a moment after
    // the line itself, and that is usually nothing at all
    void test_anEmptyPostLeavesAHiddenProfilesTabAlone()
    {
        TDetachedWindow* pWindow = gatherSecondAndThirdIntoOneWindow();
        QVERIFY(pWindow);
        TTabBar* pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);
        QVERIFY(!pTabBar->tabBold(mSecondHostname));

        // What cTelnet::slot_timerPosting() posts when nothing was held back
        std::string nothing{"\r"};
        mpSecondHost->printOnDisplay(nothing, true);

        QVERIFY2(!pTabBar->tabBold(mSecondHostname), "a post that added no text marked the tab of a profile behind another one");
    }

    // A chat capture that moves a line elsewhere and gags it leaves the main
    // buffer looking as it did, but the player still has text to read
    void test_aGaggedLineStillMarksAHiddenProfilesTab()
    {
        TDetachedWindow* pWindow = gatherSecondAndThirdIntoOneWindow();
        QVERIFY(pWindow);
        TTabBar* pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);
        QVERIFY(!pTabBar->tabBold(mSecondHostname));
        QVERIFY(mpSecondHost->getLuaInterpreter()->compileAndExecuteScript(qsl("gagTriggerId = tempTrigger('The wind howls.', function() deleteLine() end)")));

        sendGameText(mpSecondHost);
        const bool marked = pTabBar->tabBold(mSecondHostname);
        // Removed ahead of the assertion, which returns on failure
        QVERIFY(mpSecondHost->getLuaInterpreter()->compileAndExecuteScript(qsl("killTrigger(gagTriggerId)")));

        QVERIFY2(marked, "a line a trigger gagged left the hidden profile's tab unmarked");
    }

    void test_gameTextForTheProfileOnShowLeavesItsTabAlone()
    {
        TDetachedWindow* pWindow = gatherSecondAndThirdIntoOneWindow();
        QVERIFY(pWindow);
        TTabBar* pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);

        sendGameText(mpThirdHost);

        QVERIFY2(!pTabBar->tabBold(mThirdHostname), "the profile the detached window is showing was marked as having text the player has not seen");
    }

    void test_switchingToAMarkedTabClearsIt()
    {
        TDetachedWindow* pWindow = gatherSecondAndThirdIntoOneWindow();
        QVERIFY(pWindow);
        TTabBar* pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);
        sendGameText(mpSecondHost);
        QVERIFY(pTabBar->tabBold(mSecondHostname));

        // What a click on the tab comes to
        pTabBar->setCurrentIndex(pTabBar->tabIndex(mSecondHostname));

        QCOMPARE(pWindow->getCurrentProfileName(), mSecondHostname);
        QVERIFY2(!pTabBar->tabBold(mSecondHostname), "the player switched to the profile and its tab still claims text they have not seen");

        // The switch has to move which profile counts as hidden as well, or the
        // tab left behind could never be marked
        sendGameText(mpThirdHost);
        QVERIFY2(pTabBar->tabBold(mThirdHostname), "the profile the player switched away from got text and its tab does not say so");
    }

    // Multiview puts every profile of the main window on show at once, which is
    // why it turns the marks off there. It does nothing of the kind for a
    // detached window, which goes on showing one profile at a time.
    void test_multiviewDoesNotSilenceADetachedWindow()
    {
        TDetachedWindow* pWindow = gatherSecondAndThirdIntoOneWindow();
        QVERIFY(pWindow);
        TTabBar* pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);
        QVERIFY(!pTabBar->tabBold(mSecondHostname));

        mudlet::self()->slot_multiView(true);
        sendGameText(mpSecondHost);
        const bool marked = pTabBar->tabBold(mSecondHostname);
        // Put back ahead of the assertion, which returns on failure
        mudlet::self()->slot_multiView(false);

        QVERIFY2(marked, "with multiview on, text for a profile hidden in a detached window went unmarked");
    }

    // Flagging the main window for a detached profile points the player at the wrong
    // game, and does nothing at all while the main window is the active one
    void test_aDetachedProfileAsksForAttentionFromItsOwnWindow()
    {
        TDetachedWindow* pWindow = gatherSecondAndThirdIntoOneWindow();
        QVERIFY(pWindow);

        QCOMPARE(mudlet::self()->profileWindow(mpSecondHost), pWindow);
        QCOMPARE(mudlet::self()->profileWindow(mpThirdHost), pWindow);
        QCOMPARE(mudlet::self()->profileWindow(mpFirstHost), mudlet::self());
    }

    // The new data alert is armed when the profile's console is hidden by its
    // window being minimised, which for a detached profile is not the main window
    void test_minimisingADetachedWindowArmsItsNewDataAlert()
    {
        TDetachedWindow* pWindow = gatherSecondAndThirdIntoOneWindow();
        QVERIFY(pWindow);
        pWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(pWindow));
        TMainConsole* pConsole = mpThirdHost->mainConsoleView();
        QVERIFY(pConsole);
        QVERIFY(mpThirdHost->mAlertOnNewData);
        QVERIFY2(!pConsole->startIncomingText(), "the alert was armed while the window was on screen");

        pWindow->showMinimized();
        QTRY_VERIFY(pWindow->isMinimized());
        const bool armed = pConsole->startIncomingText();
        pWindow->showNormal();

        QVERIFY2(armed, "minimising the detached window left its profile's new data alert unarmed");
        QTRY_VERIFY(pConsole->isVisible());
        QVERIFY2(!pConsole->startIncomingText(), "the alert stayed armed after the window came back");
    }

    // Multiview puts every main window profile on show, so a tab marked before it
    // was switched on must not go on claiming text the player has not seen
    void test_multiviewClearsTheMainWindowsMarks()
    {
        TTabBar* pTabBar = mudlet::self()->mpTabBar;
        QCOMPARE(pTabBar->count(), 3);
        mudlet::self()->activateProfile(mpFirstHost);
        sendGameText(mpSecondHost);
        QVERIFY2(pTabBar->tabBold(mSecondHostname), "the tab was never marked, so finding it unmarked afterwards would prove nothing");

        mudlet::self()->slot_multiView(true);
        const bool stillMarked = pTabBar->tabBold(mSecondHostname);
        // Put back ahead of the assertion, which returns on failure
        mudlet::self()->slot_multiView(false);

        QVERIFY2(!stillMarked, "multiview put the profile on show and its tab still claims text the player has not seen");
    }

    // The hairline the tabs stand on runs across the whole window, so the bar
    // has to: the first name's inset is the tab's own
    void test_theProfileStripsSpanTheirWindows()
    {
        spansItsParent(mudlet::self()->mpTabBar, qsl("the main window"));
        if (QTest::currentTestFailed()) {
            return;
        }
        TDetachedWindow* pWindow = gatherSecondAndThirdIntoOneWindow();
        QVERIFY(pWindow);
        TTabBar* pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);
        spansItsParent(pTabBar, qsl("a detached window"));
    }

    // A detached window holding one profile names its connection state in its
    // title, which is what the taskbar shows; it has to follow a disconnect, not
    // keep claiming the game is connected until the player next switches tabs.
    void test_aDetachedWindowsTitleFollowsItsConnection()
    {
        deleteProfileDirectory(mClosingHostname);
        Host* pHost = startProfile(mClosingHostname);
        QVERIFY(pHost);
        mudlet::self()->slot_tabDetachRequested(mudlet::self()->mpTabBar->tabIndex(mClosingHostname), QPoint(300, 300));
        TDetachedWindow* pWindow = mudlet::self()->getDetachedWindows().value(mClosingHostname);
        QVERIFY(pWindow);
        QVERIFY2(pWindow->windowTitle().endsWith(QCoreApplication::translate("TDetachedWindow", "Connected to %1").arg(pHost->getUrl())), qPrintable(pWindow->windowTitle()));

        QSignalSpy disconnectionSpy(&pHost->mTelnet, &cTelnet::signal_disconnected);
        pHost->mTelnet.disconnectIt();
        QVERIFY(!disconnectionSpy.isEmpty() || disconnectionSpy.wait(2000));

        QVERIFY2(pWindow->windowTitle().endsWith(QCoreApplication::translate("TDetachedWindow", "Disconnected")), qPrintable(pWindow->windowTitle()));

        QSignalSpy connectingSpy(&pHost->mTelnet, &cTelnet::signal_connecting);
        pHost->mTelnet.connectIt(mLocalhost, mPort.toInt());
        QVERIFY(!connectingSpy.isEmpty() || connectingSpy.wait(2000));
        QVERIFY2(pWindow->windowTitle().endsWith(QCoreApplication::translate("TDetachedWindow", "Connecting...")), qPrintable(pWindow->windowTitle()));

        QSignalSpy calledOffSpy(&pHost->mTelnet, &cTelnet::signal_connectingCalledOff);
        pHost->mTelnet.disconnectIt();
        QVERIFY2(!calledOffSpy.isEmpty(), "disconnecting during the host lookup did not call the connection off");
        QVERIFY2(pWindow->windowTitle().endsWith(QCoreApplication::translate("TDetachedWindow", "Disconnected")), qPrintable(pWindow->windowTitle()));
    }

    // The main window's marks now come from the same two functions as a detached
    // window's, so this is here to see that sharing them cost it nothing
    void test_theMainWindowStillMarksAndClearsItsOwnTabs()
    {
        TTabBar* pTabBar = mudlet::self()->mpTabBar;
        QCOMPARE(pTabBar->count(), 3);
        // Visiting a tab is what clears it, so visit both of the ones under test,
        // which leaves neither carrying a mark from an earlier case
        mudlet::self()->activateProfile(mpSecondHost);
        mudlet::self()->activateProfile(mpFirstHost);
        QVERIFY(!pTabBar->tabBold(mFirstHostname));
        QVERIFY(!pTabBar->tabBold(mSecondHostname));

        sendGameText(mpSecondHost);
        QVERIFY2(pTabBar->tabBold(mSecondHostname), "the game sent text to a profile behind another tab of the main window, and its tab does not say so");

        sendGameText(mpFirstHost);
        QVERIFY2(!pTabBar->tabBold(mFirstHostname), "the profile the main window is showing was marked as having text the player has not seen");

        pTabBar->setCurrentIndex(pTabBar->tabIndex(mSecondHostname));
        QVERIFY2(!pTabBar->tabBold(mSecondHostname), "the player switched to the profile and its tab still claims text they have not seen");
    }

    // mudlet runs an orphan check from a timer, which reattaches any profile it
    // finds in neither the main window nor a detached one. A move that yields to
    // the event loop part way through must not leave the profile in that state,
    // or the check gives it a main window tab as well as its new window.
    void test_aProfileMovingIntoAWindowIsNeverOrphaned()
    {
        mudlet::self()->slot_tabDetachRequested(mudlet::self()->mpTabBar->tabIndex(mSecondHostname), QPoint(200, 200));
        TDetachedWindow* pWindow = mudlet::self()->getDetachedWindows().value(mSecondHostname);
        QVERIFY(pWindow);

        bool checked = false;
        QStringList orphansMidMove;
        QTimer::singleShot(0, mudlet::self(), [&checked, &orphansMidMove]() {
            checked = true;
            orphansMidMove = mudlet::self()->getOrphanedProfiles();
            mudlet::self()->reattachOrphanedProfiles();
        });
        mudlet::self()->slot_profileDetachToWindow(mThirdHostname, pWindow);
        QCoreApplication::processEvents();

        QVERIFY(checked);
        QVERIFY2(orphansMidMove.isEmpty(), qPrintable(qsl("orphaned while moving into a detached window: %1").arg(orphansMidMove.join(qsl(", ")))));
        QCOMPARE(mudlet::self()->getDetachedWindows().value(mThirdHostname), pWindow);
        QCOMPARE(mudlet::self()->mpTabBar->count(), 1);
    }

    // The orphan check can land between a detached profile leaving its window and the queued close
    void test_aProfileClosingFromAWindowIsNeverOrphaned()
    {
        deleteProfileDirectory(mClosingHostname);
        QVERIFY(startProfile(mClosingHostname));
        mudlet::self()->slot_tabDetachRequested(mudlet::self()->mpTabBar->tabIndex(mClosingHostname), QPoint(200, 200));
        TDetachedWindow* pWindow = mudlet::self()->getDetachedWindows().value(mClosingHostname);
        QVERIFY(pWindow);

        // What the window's Close profile action calls
        QVERIFY(QMetaObject::invokeMethod(pWindow, "closeProfile", Qt::DirectConnection));
        QVERIFY2(HostManager::self()->getHost(mClosingHostname), "the profile closed at once, so there was no gap for the orphan check to land in");
        QVERIFY(!mudlet::self()->getDetachedWindows().contains(mClosingHostname));
        QCOMPARE(mudlet::self()->mpTabBar->tabIndex(mClosingHostname), -1);

        const QStringList orphansMidClose = mudlet::self()->getOrphanedProfiles();
        mudlet::self()->reattachOrphanedProfiles();
        QVERIFY2(orphansMidClose.isEmpty(), qPrintable(qsl("orphaned while closing: %1").arg(orphansMidClose.join(qsl(", ")))));

        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return !HostManager::self()->getHost(mClosingHostname);
                         },
                         2000ms),
                 "the closing profile was never closed");
    }

    void test_aProfileWhoseCloseDoesNotGoAheadStaysInItsWindow_data()
    {
        QTest::addColumn<bool>("cancelled");
        QTest::newRow("save question cancelled") << true;
        QTest::newRow("held off by a nested event loop") << false;
    }

    void test_aProfileWhoseCloseDoesNotGoAheadStaysInItsWindow()
    {
        QFETCH(bool, cancelled);
        deleteProfileDirectory(mClosingHostname);
        Host* pHost = startProfile(mClosingHostname);
        QVERIFY(pHost);
        const QPointer<Host> hostGuard(pHost);
        mudlet::self()->slot_tabDetachRequested(mudlet::self()->mpTabBar->tabIndex(mClosingHostname), QPoint(200, 200));
        const QPointer<TDetachedWindow> pWindow = mudlet::self()->getDetachedWindows().value(mClosingHostname);
        QVERIFY(pWindow);
        TTabBar* pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);

        int asked = 0;
        QTimer modalWatch;
        connect(&modalWatch, &QTimer::timeout, this, [&asked]() {
            if (auto pBox = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                ++asked;
                if (auto pCancel = pBox->button(QMessageBox::Cancel)) {
                    pCancel->click();
                } else {
                    pBox->reject();
                }
            }
        });
        modalWatch.start(20);
        if (cancelled) {
            pHost->mFORCE_SAVE_ON_EXIT = false;
        } else {
            pHost->getLuaInterpreter()->enterNestedEventLoop();
        }

        QVERIFY(QMetaObject::invokeMethod(pWindow, "closeProfile", Qt::DirectConnection));
        if (!cancelled) {
            pHost->getLuaInterpreter()->leaveNestedEventLoop();
        }
        // Whatever the close queued, and the orphan check, get their turn
        QTest::qWait(300);
        mudlet::self()->reattachOrphanedProfiles();
        modalWatch.stop();

        QVERIFY2(hostGuard, "the profile closed although its close did not go ahead");
        QCOMPARE(asked, cancelled ? 1 : 0);
        QVERIFY2(pWindow, "the window closed with the profile still open in it");
        QCOMPARE(mudlet::self()->getDetachedWindows().value(mClosingHostname), pWindow);
        QVERIFY2(pTabBar->tabIndex(mClosingHostname) != -1, "the profile left its window");
        QCOMPARE(mudlet::self()->mpTabBar->tabIndex(mClosingHostname), -1);
        QVERIFY(mudlet::self()->getOrphanedProfiles().isEmpty());

        // Asked again, the close goes ahead
        pHost->mFORCE_SAVE_ON_EXIT = true;
        QVERIFY(QMetaObject::invokeMethod(pWindow, "closeProfile", Qt::DirectConnection));
        QVERIFY2(QTest::qWaitFor(
                         [&hostGuard]() {
                             return hostGuard.isNull();
                         },
                         2000ms),
                 "the profile was never closed");
        QVERIFY(!mudlet::self()->getDetachedWindows().contains(mClosingHostname));
    }

    void test_closingAWindowKeepsItOpenForAProfileWhoseCloseDoesNotGoAhead_data()
    {
        QTest::addColumn<bool>("cancelled");
        QTest::addColumn<bool>("keptProfileFirst");
        QTest::newRow("save question cancelled, asked first") << true << true;
        QTest::newRow("save question cancelled, asked last") << true << false;
        QTest::newRow("held off by a nested event loop, first") << false << true;
        QTest::newRow("held off by a nested event loop, last") << false << false;
    }

    // Closing the whole window closes each profile in turn, and one whose close does not
    // go ahead keeps the window open around it while the others close
    void test_closingAWindowKeepsItOpenForAProfileWhoseCloseDoesNotGoAhead()
    {
        QFETCH(bool, cancelled);
        QFETCH(bool, keptProfileFirst);
        // The window closes its profiles in name order
        QVERIFY(mClosingHostname < mOtherClosingHostname);
        const QString keptName = keptProfileFirst ? mClosingHostname : mOtherClosingHostname;
        const QString closedName = keptProfileFirst ? mOtherClosingHostname : mClosingHostname;
        deleteProfileDirectory(keptName);
        deleteProfileDirectory(closedName);
        Host* pKeptHost = startProfile(keptName);
        QVERIFY(pKeptHost);
        const QPointer<Host> keptGuard(pKeptHost);
        Host* pClosedHost = startProfile(closedName);
        QVERIFY(pClosedHost);
        const QPointer<Host> closedGuard(pClosedHost);
        mudlet::self()->slot_tabDetachRequested(mudlet::self()->mpTabBar->tabIndex(keptName), QPoint(200, 200));
        const QPointer<TDetachedWindow> pWindow = mudlet::self()->getDetachedWindows().value(keptName);
        QVERIFY(pWindow);
        mudlet::self()->slot_profileDetachToWindow(closedName, pWindow);
        QCOMPARE(mudlet::self()->getDetachedWindows().value(closedName), pWindow);
        const QPointer<TTabBar> pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);

        int asked = 0;
        QTimer modalWatch;
        connect(&modalWatch, &QTimer::timeout, this, [&asked]() {
            if (auto pBox = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                ++asked;
                pBox->button(QMessageBox::Cancel)->click();
            }
        });
        modalWatch.start(20);
        pClosedHost->mFORCE_SAVE_ON_EXIT = true;
        if (cancelled) {
            pKeptHost->mFORCE_SAVE_ON_EXIT = false;
        } else {
            pKeptHost->getLuaInterpreter()->enterNestedEventLoop();
        }

        pWindow->close();
        if (!cancelled) {
            pKeptHost->getLuaInterpreter()->leaveNestedEventLoop();
        }
        QVERIFY2(QTest::qWaitFor(
                         [&closedGuard]() {
                             return closedGuard.isNull();
                         },
                         2000ms),
                 "the profile that did not ask was never closed");
        // Whatever the close queued, and the orphan check, get their turn
        QTest::qWait(300);
        mudlet::self()->reattachOrphanedProfiles();
        modalWatch.stop();

        QCOMPARE(asked, cancelled ? 1 : 0);
        QVERIFY2(keptGuard, "the profile closed although its close did not go ahead");
        QVERIFY2(pWindow, "the window closed with a profile still open in it");
        QVERIFY(pWindow->isVisible());
        QCOMPARE(mudlet::self()->getDetachedWindows().value(keptName), pWindow);
        QVERIFY(!mudlet::self()->getDetachedWindows().contains(closedName));
        QVERIFY2(pTabBar && pTabBar->tabIndex(keptName) != -1, "the kept profile left its window");
        QCOMPARE(pTabBar->tabIndex(closedName), -1);
        QCOMPARE(pWindow->getCurrentProfileName(), keptName);
        QVERIFY(pKeptHost->mainConsoleView());
        QCOMPARE(pKeptHost->mainConsoleView()->window(), static_cast<QWidget*>(pWindow.data()));
        QCOMPARE(mudlet::self()->mpTabBar->tabIndex(keptName), -1);
        QVERIFY(mudlet::self()->getOrphanedProfiles().isEmpty());

        // Closed again, the window goes with the profile
        pKeptHost->mFORCE_SAVE_ON_EXIT = true;
        pWindow->close();
        QVERIFY2(QTest::qWaitFor(
                         [&keptGuard, &pWindow]() {
                             return keptGuard.isNull() && pWindow.isNull();
                         },
                         2000ms),
                 "the profile and its window were never closed");
        QVERIFY(!mudlet::self()->getDetachedWindows().contains(keptName));
    }

    void test_aProfileClosedDuringASaveWaitClosesWithItsTab_data()
    {
        QTest::addColumn<bool>("closingTheWindow");
        QTest::newRow("its tab closed") << false;
        QTest::newRow("its window closed") << true;
    }

    // A close asked for while a save is being waited out is retried by the window once the wait ends
    void test_aProfileClosedDuringASaveWaitClosesWithItsTab()
    {
        QFETCH(bool, closingTheWindow);
        deleteProfileDirectory(mClosingHostname);
        Host* pHost = startProfile(mClosingHostname);
        QVERIFY(pHost);
        const QPointer<Host> hostGuard(pHost);
        mudlet::self()->slot_tabDetachRequested(mudlet::self()->mpTabBar->tabIndex(mClosingHostname), QPoint(200, 200));
        const QPointer<TDetachedWindow> pWindow = mudlet::self()->getDetachedWindows().value(mClosingHostname);
        QVERIFY(pWindow);
        const QPointer<TTabBar> pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);
        pHost->mFORCE_SAVE_ON_EXIT = true;

        // The save's end is announced from inside waitForProfileSave()
        bool askedDuringWait = false;
        auto connection = connect(pHost, &Host::profileSaveFinished, this, [&askedDuringWait, pHost, pWindow, closingTheWindow]() {
            if (askedDuringWait || !pWindow) {
                return;
            }
            askedDuringWait = pHost->waitingForProfileSave();
            if (closingTheWindow) {
                pWindow->close();
            } else {
                QMetaObject::invokeMethod(pWindow, "closeProfile", Qt::DirectConnection);
            }
        });
        QVERIFY(std::get<0>(pHost->saveProfile()));
        pHost->waitForProfileSave();
        disconnect(connection);
        QVERIFY2(askedDuringWait, "the close was not asked for while the save was being waited out");

        QVERIFY2(QTest::qWaitFor(
                         [&hostGuard]() {
                             return hostGuard.isNull();
                         },
                         3000ms),
                 "the profile was never closed");
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return !mudlet::self()->getDetachedWindows().contains(mClosingHostname);
                         },
                         1000ms),
                 "the closed profile stayed listed in its window");
        QVERIFY2(!pTabBar || pTabBar->tabIndex(mClosingHostname) == -1, "the closed profile's tab stayed in its window");
        QCOMPARE(mudlet::self()->mpTabBar->tabIndex(mClosingHostname), -1);
        QVERIFY2(QTest::qWaitFor(
                         [&pWindow]() {
                             return pWindow.isNull();
                         },
                         1000ms),
                 "the window outlived the last profile in it");
    }

    // A profile closed from outside its window leaves its tab behind there. Reopened and detached
    // again under the same name, it must survive the old window being closed.
    void test_closingAWindowWithAStaleTabLeavesAReopenedProfileAlone()
    {
        deleteProfileDirectory(mClosingHostname);
        Host* pOldHost = startProfile(mClosingHostname);
        QVERIFY(pOldHost);
        const QPointer<Host> oldGuard(pOldHost);
        mudlet::self()->slot_tabDetachRequested(mudlet::self()->mpTabBar->tabIndex(mClosingHostname), QPoint(200, 200));
        const QPointer<TDetachedWindow> pOldWindow = mudlet::self()->getDetachedWindows().value(mClosingHostname);
        QVERIFY(pOldWindow);
        const QPointer<TTabBar> pOldTabBar = tabBarOf(pOldWindow);
        QVERIFY(pOldTabBar);

        pOldHost->mFORCE_SAVE_ON_EXIT = true;
        mudlet::self()->slot_closeProfileByName(mClosingHostname);
        QTRY_VERIFY(oldGuard.isNull());
        QVERIFY(!mudlet::self()->getDetachedWindows().contains(mClosingHostname));
        if (!pOldWindow || !pOldTabBar || pOldTabBar->tabIndex(mClosingHostname) == -1) {
            QSKIP("closing the profile elsewhere took its tab out of the window, so no stale tab is left to test");
        }

        deleteProfileDirectory(mClosingHostname);
        Host* pNewHost = startProfile(mClosingHostname);
        QVERIFY(pNewHost);
        const QPointer<Host> newGuard(pNewHost);
        mudlet::self()->slot_tabDetachRequested(mudlet::self()->mpTabBar->tabIndex(mClosingHostname), QPoint(300, 300));
        const QPointer<TDetachedWindow> pNewWindow = mudlet::self()->getDetachedWindows().value(mClosingHostname);
        QVERIFY(pNewWindow);
        QVERIFY(pNewWindow != pOldWindow);

        pNewHost->mFORCE_SAVE_ON_EXIT = true;
        pOldWindow->close();
        QTest::qWait(300);

        QVERIFY2(newGuard, "closing the old window closed the profile reopened under the same name");
        QVERIFY2(pNewWindow, "closing the old window closed the reopened profile's window");
        QCOMPARE(mudlet::self()->getDetachedWindows().value(mClosingHostname), pNewWindow);
        QVERIFY(mudlet::self()->getOrphanedProfiles().isEmpty());
    }

    // A detached window is not see-through, so its strip stood on the window's own palette before it painted the page
    void test_aDetachedWindowsStripStandsOnThePage()
    {
        TDetachedWindow* pWindow = gatherSecondAndThirdIntoOneWindow();
        QVERIFY(pWindow);
        TTabBar* pTabBar = tabBarOf(pWindow);
        QVERIFY(pTabBar);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        qInfo().noquote() << qsl("  the detached window is %1see-through; its palette's window colour is %2, the page %3")
                                     .arg(pWindow->testAttribute(Qt::WA_TranslucentBackground) ? QString() : qsl("not "), pWindow->palette().color(QPalette::Window).name(), tokens.page.name());
        // theme-fixed: a window colour no appearance has, so only the strip's own paint can make the page
        const QPalette before = pWindow->palette();
        QPalette unlike = before;
        unlike.setColor(QPalette::Window, Qt::magenta);
        pWindow->setPalette(unlike);
        const QImage window = pWindow->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        pWindow->setPalette(before);
        QWidget* pCross = pTabBar->tabButton(0, QTabBar::RightSide);
        QVERIFY(pCross);
        const QRect cross(pCross->mapTo(pWindow, QPoint(0, 0)), pCross->size());
        const QRect bar(pTabBar->mapTo(pWindow, QPoint(0, 0)), pTabBar->size());
        for (const QPoint& at : {QPoint(cross.left() - 2, cross.center().y()), QPoint(bar.right(), bar.top() + 1)}) {
            const QColor read = TestPixels::sampled(window, at);
            QVERIFY2(TestPixels::readsAs(read, tokens.page, 0) && read.alpha() == 255,
                     qPrintable(qsl("at %1,%2 a detached window's strip stands on %3 rather than the page %4")
                                        .arg(QString::number(at.x()), QString::number(at.y()), read.name(QColor::HexArgb), tokens.page.name())));
        }
    }

    // In multi-view each tab stands over its profile's console, through a drag of the splitter's handle, a detach and
    // a resize of the window; last, as it puts the main window on show
    void test_multiviewTabsStandOverTheirConsoles()
    {
        TTabBar* pTabBar = mudlet::self()->mpTabBar;
        QCOMPARE(pTabBar->count(), 3);
        auto* pSplitter = qobject_cast<QSplitter*>(mpFirstHost->mainConsoleView()->parentWidget());
        QVERIFY2(pSplitter, "the main window's consoles do not stand in a splitter");
        const auto putBack = qScopeGuard([]() {
            mudlet::self()->slot_multiView(false);
            mudlet::self()->hide();
        });
        mudlet::self()->show();
        QVERIFY(QTest::qWaitForWindowExposed(mudlet::self()));

        mudlet::self()->slot_multiView(true);
        // The window does not grow to the three consoles' least widths, and a drag of the handle in a narrower one
        // lays them out at those widths, past its edge; with room past them the handle has somewhere to go
        QTRY_VERIFY(pSplitter->width() == pTabBar->width());
        qInfo().noquote() << qsl("  three consoles side by side take at least %1px, in a window that may be %2px wide")
                                     .arg(QString::number(pSplitter->minimumSizeHint().width()), QString::number(mudlet::self()->minimumSizeHint().width()));
        const int roomyWidth = pSplitter->minimumSizeHint().width() + (mudlet::self()->width() - pSplitter->width()) + 300;
        mudlet::self()->resize(roomyWidth, 700);
        // A platform may hold a window to its screen, which three consoles' least widths can overrun
        if (!QTest::qWaitFor([pSplitter, pTabBar, roomyWidth]() {
                return mudlet::self()->width() == roomyWidth && pSplitter->width() == pTabBar->width();
            })) {
            QSKIP(qPrintable(qsl("the main window could not be made %1px wide here, past the three consoles' least widths").arg(QString::number(roomyWidth))));
        }
        QString why;
        QTRY_VERIFY2(tabsStandOverTheirConsoles(pTabBar, pSplitter, &why), qPrintable(why));
        qInfo().noquote() << qsl("  multi-view: %1").arg(why);
        const QPoint barAt = pTabBar->mapTo(mudlet::self(), QPoint(0, 0));
        const QPoint splitterAt = pSplitter->mapTo(mudlet::self(), QPoint(0, 0));
        qInfo().noquote() << qsl("  the tab bar stands at x %1, %2px wide; the splitter at x %3, %4px wide")
                                     .arg(QString::number(barAt.x()), QString::number(pTabBar->width()), QString::number(splitterAt.x()), QString::number(pSplitter->width()));

        // Followed while the handle is held, not only once it is let go
        QSplitterHandle* pHandle = pSplitter->handle(1);
        QVERIFY(pHandle);
        const QPoint grip = pHandle->rect().center();
        const QSignalSpy movedSpy(pSplitter, &QSplitter::splitterMoved);
        const auto sendToHandle = [pHandle](const QEvent::Type type, const Qt::MouseButton button, const Qt::MouseButtons buttons, const QPoint& at) {
            QMouseEvent event(type, QPointF(at), QPointF(pHandle->mapToGlobal(at)), button, buttons, Qt::NoModifier);
            QApplication::sendEvent(pHandle, &event);
        };
        sendToHandle(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, grip);
        sendToHandle(QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, grip + QPoint(40, 0));
        if (pSplitter->opaqueResize()) {
            QVERIFY2(!movedSpy.isEmpty(), "SETUP: dragging the handle did not move the splitter");
            QVERIFY2(tabsStandOverTheirConsoles(pTabBar, pSplitter, &why), qPrintable(qsl("while the handle is dragged: %1").arg(why)));
        }
        sendToHandle(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, grip + QPoint(40, 0));
        QVERIFY2(!movedSpy.isEmpty(), "SETUP: dragging the handle did not move the splitter");
        QVERIFY2(tabsStandOverTheirConsoles(pTabBar, pSplitter, &why), qPrintable(qsl("after the handle was dragged: %1").arg(why)));
        qInfo().noquote() << qsl("  after the drag: %1").arg(why);

        mudlet::self()->slot_tabDetachRequested(pTabBar->tabIndex(mThirdHostname), QPoint(300, 300));
        QVERIFY(mudlet::self()->getDetachedWindows().contains(mThirdHostname));
        QTRY_VERIFY2(tabsStandOverTheirConsoles(pTabBar, pSplitter, &why), qPrintable(qsl("with a profile detached: %1").arg(why)));
        mudlet::self()->slot_tabReattachRequested(mThirdHostname);
        QTRY_VERIFY2(tabsStandOverTheirConsoles(pTabBar, pSplitter, &why), qPrintable(qsl("with the profile back: %1").arg(why)));
        // The consoles follow a moved tab, and the tabs the consoles
        pTabBar->moveTab(0, pTabBar->count() - 1);
        QTRY_VERIFY2(tabsStandOverTheirConsoles(pTabBar, pSplitter, &why), qPrintable(qsl("with a tab moved: %1").arg(why)));

        mudlet::self()->resize(roomyWidth - 100, 700);
        QTRY_VERIFY2(mudlet::self()->width() == roomyWidth - 100 && tabsStandOverTheirConsoles(pTabBar, pSplitter, &why), qPrintable(qsl("in a narrower window: %1").arg(why)));
        qInfo().noquote() << qsl("  in a window %1px wide: %2").arg(QString::number(mudlet::self()->width()), why);

        mudlet::self()->slot_multiView(false);
        QTRY_VERIFY2(shareTheBar(pTabBar, &why), qPrintable(qsl("with multi-view off: %1").arg(why)));
    }

private:
    static QString spans(const QStringList& names, const QList<QRect>& tabs, const QList<QRect>& consoles)
    {
        QStringList described;
        for (qsizetype i = 0; i < names.size(); ++i) {
            described << qsl("%1 tab %2-%3 console %4-%5")
                                 .arg(names.at(i).section(QLatin1Char('-'), -1),
                                      QString::number(tabs.at(i).left()),
                                      QString::number(tabs.at(i).right()),
                                      QString::number(consoles.at(i).left()),
                                      QString::number(consoles.at(i).right()));
        }
        return described.join(qsl("; "));
    }

    // Each tab starting where its own profile's console does, and the last ending where its console does, all read in
    // the window's coordinates
    static bool tabsStandOverTheirConsoles(const TTabBar* pTabBar, const QSplitter* pSplitter, QString* pWhy)
    {
        QStringList names;
        QList<QRect> tabs;
        QList<QRect> consoles;
        for (int i = 0; i < pTabBar->count(); ++i) {
            const QString name = pTabBar->tabData(i).toString();
            const QWidget* pConsole = nullptr;
            for (int j = 0; j < pSplitter->count(); ++j) {
                if (pSplitter->widget(j)->property("HostName").toString() == name) {
                    pConsole = pSplitter->widget(j);
                }
            }
            if (!pConsole) {
                *pWhy = qsl("the main window has a tab for %1 and no console for it").arg(name);
                return false;
            }
            names << name;
            tabs << QRect(pTabBar->mapTo(pTabBar->window(), pTabBar->tabRect(i).topLeft()), pTabBar->tabRect(i).size());
            consoles << QRect(pConsole->mapTo(pConsole->window(), QPoint(0, 0)), pConsole->size());
        }
        *pWhy = spans(names, tabs, consoles);
        for (qsizetype i = 0; i < tabs.size(); ++i) {
            if (tabs.at(i).left() != consoles.at(i).left()) {
                return false;
            }
        }
        return !tabs.isEmpty() && tabs.last().right() == consoles.last().right();
    }

    static bool shareTheBar(const TTabBar* pTabBar, QString* pWhy)
    {
        QStringList widths;
        int narrowest = pTabBar->width();
        int widest = 0;
        for (int i = 0; i < pTabBar->count(); ++i) {
            widths << QString::number(pTabBar->tabRect(i).width());
            narrowest = std::min(narrowest, pTabBar->tabRect(i).width());
            widest = std::max(widest, pTabBar->tabRect(i).width());
        }
        *pWhy = qsl("on a %1px bar the tabs are %2px wide").arg(QString::number(pTabBar->width()), widths.join(qsl(", ")));
        return widest - narrowest <= 1 && pTabBar->tabRect(pTabBar->count() - 1).right() == pTabBar->width() - 1;
    }

    // Leaves the first profile in the main window and puts the other two in one
    // detached window. That window ends up showing the third, since a profile
    // joining a window is switched to - so the second is the one out of sight.
    TDetachedWindow* gatherSecondAndThirdIntoOneWindow()
    {
        mudlet::self()->slot_tabDetachRequested(mudlet::self()->mpTabBar->tabIndex(mSecondHostname), QPoint(200, 200));
        TDetachedWindow* pWindow = mudlet::self()->getDetachedWindows().value(mSecondHostname);
        if (!pWindow) {
            QTest::qFail(qPrintable(qsl("detaching '%1' produced no window for it").arg(mSecondHostname)), __FILE__, __LINE__);
            return nullptr;
        }

        mudlet::self()->slot_profileDetachToWindow(mThirdHostname, pWindow);
        if (mudlet::self()->getDetachedWindows().value(mThirdHostname) != pWindow) {
            QTest::qFail(qPrintable(qsl("'%1' did not join the window '%2' was detached into").arg(mThirdHostname, mSecondHostname)), __FILE__, __LINE__);
            return nullptr;
        }
        if (pWindow->getCurrentProfileName() != mThirdHostname) {
            QTest::qFail(qPrintable(qsl("the detached window is showing '%1', and every case here assumes '%2'").arg(pWindow->getCurrentProfileName(), mThirdHostname)), __FILE__, __LINE__);
            return nullptr;
        }
        return pWindow;
    }

    // The bar is private to the window. The consoles that move in with their
    // profiles bring no tab bars of their own, which is what the count checks.
    TTabBar* tabBarOf(TDetachedWindow* pWindow)
    {
        const QList<TTabBar*> tabBars = pWindow->findChildren<TTabBar*>();
        if (tabBars.size() != 1) {
            QTest::qFail(qPrintable(qsl("expected the detached window to hold one tab bar and found %1").arg(tabBars.size())), __FILE__, __LINE__);
            return nullptr;
        }
        return tabBars.first();
    }

    void spansItsParent(TTabBar* pTabBar, const QString& where)
    {
        QWidget* pParent = pTabBar->parentWidget();
        QVERIFY2(pParent, qPrintable(qsl("the tab bar of %1 has no parent to span").arg(where)));
        // A window that is not on show lays itself out only when asked
        if (QLayout* pLayout = pParent->layout()) {
            pLayout->activate();
        }
        const QRect bar = pTabBar->geometry();
        qInfo().noquote() << qsl("  %1: the tab bar stands at %2,%3 %4x%5 in a %6px wide parent")
                                     .arg(where, QString::number(bar.x()), QString::number(bar.y()), QString::number(bar.width()), QString::number(bar.height()), QString::number(pParent->width()));
        QVERIFY2(bar.left() == 0 && bar.width() == pParent->width(),
                 qPrintable(qsl("the tab bar of %1 runs from %2 to %3 across a %4px wide parent, so the hairline the tabs stand on stops short of the window's edges")
                                    .arg(where, QString::number(bar.left()), QString::number(bar.right()), QString::number(pParent->width()))));
    }

    // The call cTelnet::postData() makes with each batch of text from the game
    void sendGameText(Host* pHost)
    {
        std::string text{"The wind howls.\n"};
        pHost->printOnDisplay(text, true);
    }

    Host* startProfile(const QString& hostname)
    {
        Host* pHost = TestProfile::create(hostname, mLocalhost, mPort);
        if (!pHost) {
            QTest::qFail("No active host available for the test.", __FILE__, __LINE__);
            return nullptr;
        }

        QSignalSpy greetingSpy(pHost->mainConsoleView(), &TMainConsole::signal_newDataAlert);
        if (!TestProfile::waitForConnection(pHost)) {
            QTest::qFail("Could not connect with the host.", __FILE__, __LINE__);
            return nullptr;
        }
        // The stub greets each client a moment after it connects, and that is
        // new text like any other. Left to arrive in its own time it would mark
        // a tab partway through whichever case was running by then.
        if (greetingSpy.isEmpty() && !greetingSpy.wait(2000)) {
            QTest::qFail("The server's greeting never arrived.", __FILE__, __LINE__);
            return nullptr;
        }
        return pHost;
    }

    void deleteProfileDirectory(const QString& profileName)
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, profileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }
};

#include "DetachedWindowTabActivityTest.moc"
MUDLET_GROUPED_TEST_MAIN(DetachedWindowTabActivityTest)

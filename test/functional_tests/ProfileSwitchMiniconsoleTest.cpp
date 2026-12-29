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
 * A miniconsole works out how many columns it has from the width of its pane,
 * and a profile that is not the front tab is not laid out, so a miniconsole in
 * one can come back from a switch holding a column count worked out against a
 * width it no longer has - which is #8273, text cut off down the right hand
 * side. mudlet::setActiveProfile() answers that with a deferred
 * TMainConsole::refreshSubconsoles(), and nothing covered it.
 *
 * What this holds: after a switch, a miniconsole in either profile has columns
 * and rows, and a refresh right now would not change them. The check is not a
 * count this test knows in advance - that would only be the formula written out
 * twice - but whether the switch left anything for a refresh to fix.
 *
 * What this does NOT hold, measured rather than assumed: taking the deferred
 * refreshSubconsoles() call back out of mudlet::setActiveProfile() does not
 * make this fail - five runs each way under bare Xvfb, and five each way under
 * Xvfb with openbox laying out asynchronously, all passed. A miniconsole is
 * resized along with the console it sits in even while its profile is behind
 * another, so its own resize event has recalculated everything the refresh
 * would have by the time anything can look. So this pins the invariant against
 * a future regression; it is not evidence that the deferred refresh is
 * load-bearing, and #8273 itself is not reproduced here.
 *
 * A miniconsole's wrap, unlike its columns, is whatever its scripts last set,
 * and even behind another tab a profile wraps the text it receives at it. So
 * the window being resized has to reach those scripts, opening another
 * profile must not squeeze the one in front, as its scripts would lay out for
 * the squeeze, and a profile's wrap must allow for its own docks, not the
 * front profile's.
 *
 * Run with: ctest -R ProfileSwitchMiniconsoleTest -V
 */

#include <QDataStream>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QtTest/QtTest>
#include <chrono>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "Host.h"
#include "HostManager.h"
#include "MudletInstanceCoordinator.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TTabBar.h"
#include "TTextEdit.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

extern "C" {
#if defined(INCLUDE_VERSIONED_LUA_HEADERS)
#include <lua5.1/lauxlib.h>
#include <lua5.1/lua.h>
#include <lua5.1/lualib.h>
#else
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#endif
}

#include "GroupedTest.h"

using namespace std::chrono_literals;

class ProfileSwitchMiniconsoleTest : public QObject
{
    Q_OBJECT

private:
    static constexpr int csmConnectBudgetMs = 2000;

    TelnetServerStub* mpServer = nullptr;
    Host* mpFirstHost = nullptr;
    Host* mpSecondHost = nullptr;
    QString mPort;
    const QString mLocalhost = qsl("localhost");
    const QString mFirstProfile = qsl("ProfileSwitchMiniconsole-First");
    const QString mSecondProfile = qsl("ProfileSwitchMiniconsole-Second");
    const QString mThirdProfile = qsl("ProfileSwitchMiniconsole-Third");
    const QString mFourthProfile = qsl("ProfileSwitchMiniconsole-Fourth");
    const QString mMiniconsoleName = qsl("switchSpecMiniconsole");
    const QString mWrapMiniconsoleName = qsl("switchSpecWrapMiniconsole");
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdgConfigHome;

    Host* hostFor(const QString& profileName) const { return HostManager::self()->getHost(profileName); }

    bool provisionProfileOnDisk(const QString& profileName) const
    {
        return QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profileName)) && MudletApp::writeProfileData(profileName, qsl("url"), mLocalhost).first
               && MudletApp::writeProfileData(profileName, qsl("port"), mPort).first;
    }

    // Returns the Lua error, or a null QString when the chunk ran
    QString runLua(Host* pHost, const QString& code) const
    {
        lua_State* L = pHost->getLuaInterpreter()->getLuaGlobalState();
        if (luaL_dostring(L, code.toUtf8().constData()) == 0) {
            return QString();
        }
        const char* message = lua_tostring(L, -1);
        const QString error = message ? QString::fromUtf8(message) : qsl("(a Lua error that is not a string)");
        lua_pop(L, 1);
        return error;
    }

    int luaGlobalNumber(Host* pHost, const QString& globalName) const
    {
        lua_State* L = pHost->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, globalName.toUtf8().constData());
        const int value = static_cast<int>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        return value;
    }

    // what a script sees of the miniconsole, which is the half of #8273 a
    // player would notice
    bool readGeyserSize(Host* pHost, int& width, int& height) const
    {
        const QString error = runLua(pHost, qsl("_switchWidth, _switchHeight = _switchMiniconsole:get_width(), _switchMiniconsole:get_height()"));
        if (!error.isNull()) {
            qWarning() << "readGeyserSize:" << error;
            return false;
        }
        width = luaGlobalNumber(pHost, qsl("_switchWidth"));
        height = luaGlobalNumber(pHost, qsl("_switchHeight"));
        return true;
    }

    TConsole* miniconsoleOf(Host* pHost) const { return pHost->mainConsoleView() ? pHost->mainConsoleView()->subConsoleWidget(mMiniconsoleName) : nullptr; }

    bool createMiniconsole(Host* pHost) const
    {
        const QString error = runLua(pHost,
                                     qsl("_switchMiniconsole = Geyser.MiniConsole:new({\n"
                                         "  name = '%1', x = 0, y = 0, width = '50%', height = '50%'\n"
                                         "})\n"
                                         "_switchMiniconsole:echo('a line of text to lose the right hand side of')")
                                             .arg(mMiniconsoleName));
        if (!error.isNull()) {
            qWarning() << "createMiniconsole:" << error;
            return false;
        }
        return true;
    }

    // sized off the main window and wrapped to fit it, as a game's chat window is
    bool createAutoWrapMiniconsole(Host* pHost) const
    {
        const QString error = runLua(pHost,
                                     qsl("if _wrapMiniconsole then return end\n"
                                         "_wrapMiniconsole = Geyser.MiniConsole:new({\n"
                                         "  name = '%1', x = '-40%', y = 0, width = '20%', height = '50%'\n"
                                         "})\n"
                                         "_wrapMiniconsole:enableAutoWrap()")
                                             .arg(mWrapMiniconsoleName));
        if (!error.isNull()) {
            qWarning() << "createAutoWrapMiniconsole:" << error;
            return false;
        }
        return true;
    }

    int autoWrapOf(Host* pHost) const
    {
        // assert(): a missing window answers nil and a message, which would read as a wrap of 0 that matches another
        const QString error = runLua(pHost, qsl("_wrapNow = assert(getWindowWrap('%1'))").arg(mWrapMiniconsoleName));
        if (!error.isNull()) {
            qWarning() << "autoWrapOf:" << error;
            return -1;
        }
        return luaGlobalNumber(pHost, qsl("_wrapNow"));
    }

    // A hidden profile hears of a change in front from a 100 ms single-shot timer, and a runner stalled past the end of
    // a fixed qWait() returns with that timer due but not yet run
    bool hiddenProfileCaughtUp(Host* pHost) const
    {
        const auto* pTimer = pHost->mainConsoleView()->findChild<QTimer*>(qsl("hiddenSyncTimer"), Qt::FindDirectChildrenOnly);
        // qWaitFor() tests before it spins, so an event still queued that would start the timer gets its turn first
        QCoreApplication::processEvents();
        return pTimer
               && QTest::qWaitFor(
                       [pTimer] {
                           return !pTimer->isActive();
                       },
                       5000);
    }

    // A dock opened in a window too small for it grows the window, and is squeezed until shown again with room
    void giveTheDocksRoom()
    {
        mudlet::self()->resize(1600, 900);
        QTest::qWait(200ms);
    }

    // what the toolbar's Map button toggles, for the profile in front
    QDockWidget* openMapDockOf(Host* pHost)
    {
        switchTo(pHost);
        mudlet::self()->slot_showMapperDialog();
        QTest::qWait(300ms);
        QDockWidget* pDock = mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(pHost->getName()));
        return pDock && pDock->isVisible() ? pDock : nullptr;
    }

    void closeMapDockOf(Host* pHost)
    {
        switchTo(pHost);
        if (QDockWidget* pDock = mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(pHost->getName())); pDock && pDock->isVisible()) {
            mudlet::self()->slot_showMapperDialog();
            QTest::qWait(300ms);
        }
    }

    // the tab bar is what setActiveProfile() drives, and what a player clicks
    void switchTo(Host* pHost)
    {
        mudlet::self()->mpTabBar->setCurrentIndex(mudlet::self()->mpTabBar->tabIndex(pHost->getName()));
        // the refresh the switch asks for runs from a zero-timer, so it has not
        // happened yet when setActiveProfile() returns
        QTest::qWait(200ms);
        QCoreApplication::processEvents();
    }

    // Whether a refresh right now would change what the miniconsole thinks it
    // holds. Reading it back after asking for one is the same question the
    // switch had to answer, without this test working the answer out itself.
    void verifyNothingLeftToRefresh(Host* pHost, const char* what)
    {
        TConsole* pMiniconsole = miniconsoleOf(pHost);
        QVERIFY2(pMiniconsole, what);
        QVERIFY(pMiniconsole->mUpperPane);

        const int reportedColumns = pMiniconsole->mUpperPane->getColumnCount();
        const int reportedRows = pMiniconsole->mUpperPane->getRowCount();
        QVERIFY2(reportedColumns > 0, qPrintable(qsl("%1 came back from the switch holding no columns at all").arg(QString::fromUtf8(what))));

        pMiniconsole->refreshView();
        const int refreshedColumns = pMiniconsole->mUpperPane->getColumnCount();
        const int refreshedRows = pMiniconsole->mUpperPane->getRowCount();

        QVERIFY2(reportedColumns == refreshedColumns && reportedRows == refreshedRows,
                 qPrintable(qsl("%1 was left holding %2x%3 by the switch, and a refresh makes that %4x%5")
                                    .arg(QString::fromUtf8(what), QString::number(reportedColumns), QString::number(reportedRows), QString::number(refreshedColumns), QString::number(refreshedRows))));
    }

    // The profile in front shows its map dock and a user window on the same side, so both share its depth. Whether
    // that side keeps its depth once the map dock goes with its profile is Qt's call; the hidden profile must match it.
    void compareAHiddenProfileBesideTheFrontMapDockAndAUserWindow(const bool sideKeepsItsDepth, const bool resizeTheMapDock)
    {
        giveTheDocksRoom();
        switchTo(mpFirstHost);
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        QVERIFY(runLua(mpFirstHost,
                       qsl("if not _hiddenResizeHandler then\n"
                           "  _hiddenResizeHandler = registerAnonymousEventHandler('sysWindowResizeEvent', function() _hiddenResizes = _hiddenResizes + 1 end)\n"
                           "end"))
                        .isNull());
        switchTo(mpSecondHost);
        // Opened before the map dock: one opened beside it is squeezed, and the resizeDocks() that shares the side would stop Qt
        // sizing sides from hints
        QVERIFY(runLua(mpSecondHost, qsl("openUserWindow('_switchDock', false, true, 'right')")).isNull());
        QTest::qWait(300ms);
        QDockWidget* pDock = openMapDockOf(mpSecondHost);
        QVERIFY2(pDock, "the map dock did not open");
        if (resizeTheMapDock) {
            mudlet::self()->resizeDocks({pDock}, {380}, Qt::Horizontal);
            QTest::qWait(300ms);
        }
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        const int frontWidth = mpSecondHost->mainConsoleView()->getMainWindowSize().width();
        const int wrapBehind = autoWrapOf(mpFirstHost);
        const int columnsBehind = mpFirstHost->mScreenWidth;
        QVERIFY(runLua(mpFirstHost, qsl("_widthBehind = getMainWindowSize()")).isNull());
        const int widthBehind = luaGlobalNumber(mpFirstHost, qsl("_widthBehind"));

        QVERIFY(runLua(mpFirstHost, qsl("_hiddenResizes = 0")).isNull());
        switchTo(mpFirstHost);
        QVERIFY(runLua(mpFirstHost, qsl("_widthNow = getMainWindowSize()\n_wrapMiniconsole:resetAutoWrap()")).isNull());
        const int widthNow = luaGlobalNumber(mpFirstHost, qsl("_widthNow"));
        QVERIFY2((widthNow == frontWidth) == sideKeepsItsDepth, qPrintable(qsl("the side is %1 wide now and was %2 behind the map dock").arg(widthNow).arg(frontWidth)));
        QCOMPARE(widthBehind, widthNow);
        QCOMPARE(wrapBehind, autoWrapOf(mpFirstHost));
        QCOMPARE(columnsBehind, mpFirstHost->mScreenWidth);
        QCOMPARE(luaGlobalNumber(mpFirstHost, qsl("_hiddenResizes")), 0);
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - cannot redirect the config dir for this test");
        }
        QVERIFY(mConfigDir.isValid());
        // $XDG_CONFIG_HOME/mudlet/profiles is the opt-in that makes setupConfig()
        // adopt it, so this never opens a profile beside the developer's own
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdgConfigHome = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        QVERIFY2(mpServer->serverPort() != 0, "the telnet stub did not start listening");
        mPort = QString::number(mpServer->serverPort());

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        MudletApp::getQSettings()->setValue(qsl("uiTourShown"), true);
        MudletApp::getQSettings()->sync();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        const QString profileName = mFirstProfile;
        const QString address = mLocalhost;
        const QString port = mPort;
        QTimer::singleShot(0ms, qApp, [profileName, address, port]() {
            mudlet::self()->startAutoLogin({});
            QTest::qWait(100ms);
            QTest::mouseClick(mudlet::self()->mpConnectionDialog->new_profile_button, Qt::LeftButton);
            QTest::qWait(100ms);
            QTest::keyClicks(QApplication::focusWidget(), profileName);
            QTest::qWait(100ms);
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
            QTest::qWait(100ms);
            QTest::keyClicks(QApplication::focusWidget(), address);
            QTest::qWait(100ms);
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
            QTest::qWait(100ms);
            QTest::keyClicks(QApplication::focusWidget(), port);
            QTest::qWait(100ms);
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        });

        QSignalSpy spy(mudlet::self(), &mudlet::signal_profileLoaded);
        QVERIFY2(spy.wait(csmConnectBudgetMs), "the first profile took too long to load");
        mpFirstHost = mudlet::self()->getActiveHost();
        QVERIFY2(mpFirstHost, "no active host after creating the first profile");
        QVERIFY2(mpFirstHost->mFORCE_SAVE_ON_EXIT, "profiles must save without asking, or a close puts up a modal question");

        QVERIFY(provisionProfileOnDisk(mSecondProfile));
        QVERIFY2(runLua(mpFirstHost, qsl("loadProfile('%1', true)").arg(mSecondProfile)).isNull(), "the second profile could not be loaded");
        QTest::qWait(500ms);
        mpSecondHost = hostFor(mSecondProfile);
        QVERIFY2(mpSecondHost, "the second profile did not open");
    }

    void cleanupTestCase()
    {
        delete mpServer;
        mpServer = nullptr;
        mpFirstHost = nullptr;
        mpSecondHost = nullptr;
        delete mudlet::self();
        if (mSavedXdgConfigHome.isEmpty()) {
            qunsetenv("XDG_CONFIG_HOME");
        } else {
            qputenv("XDG_CONFIG_HOME", mSavedXdgConfigHome);
        }
    }

    void test_aMiniconsoleComesBackFromAProfileSwitchLaidOut()
    {
        QVERIFY(createMiniconsole(mpFirstHost));
        QVERIFY(createMiniconsole(mpSecondHost));
        QTest::qWait(200ms);

        int firstWidth = 0;
        int firstHeight = 0;
        QVERIFY(readGeyserSize(mpFirstHost, firstWidth, firstHeight));
        QVERIFY2(firstWidth > 0 && firstHeight > 0, "the miniconsole was created with no size to speak of");

        // The window is resized while the second profile is behind the first,
        // so the console it comes back to is not the one it was laid out for -
        // which is the way a profile switch leaves a miniconsole stale.
        for (int round = 1; round <= 3; ++round) {
            switchTo(mpFirstHost);
            mudlet::self()->resize(1000 + round * 120, 700 + round * 40);
            QTest::qWait(200ms);

            switchTo(mpSecondHost);
            verifyNothingLeftToRefresh(mpSecondHost, "the second profile's miniconsole");

            mudlet::self()->resize(1200 - round * 100, 720 - round * 30);
            QTest::qWait(200ms);

            switchTo(mpFirstHost);
            verifyNothingLeftToRefresh(mpFirstHost, "the first profile's miniconsole");
        }

        // and a script asking the front profile's miniconsole how big it is
        // gets an answer that matches the window it is now in
        int widthAfter = 0;
        int heightAfter = 0;
        QVERIFY(readGeyserSize(mpFirstHost, widthAfter, heightAfter));
        QVERIFY2(widthAfter > 0 && heightAfter > 0, qPrintable(qsl("the miniconsole reports %1x%2 to Lua after the switching").arg(QString::number(widthAfter), QString::number(heightAfter))));
    }

    void test_aWindowResizedBehindAnotherTabReachesItsMiniconsoles()
    {
        switchTo(mpFirstHost);
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        QTest::qWait(200ms);
        const int wrapBefore = autoWrapOf(mpFirstHost);
        QVERIFY2(wrapBefore > 0, "the miniconsole was created with no wrap to speak of");
        switchTo(mpSecondHost);

        mudlet::self()->resize(mudlet::self()->width() - 200, mudlet::self()->height());
        QTest::qWait(200ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");

        // Text arriving now is wrapped at this, so it has to be the wrap for the window the profile comes back to
        const int wrapBehind = autoWrapOf(mpFirstHost);
        QVERIFY(runLua(mpFirstHost, qsl("_wrapMiniconsole:resetAutoWrap()")).isNull());
        const int wrapNeeded = autoWrapOf(mpFirstHost);
        QVERIFY2(wrapNeeded > 0, "the miniconsole has no wrap after resetting it");
        QVERIFY2(wrapNeeded != wrapBefore, "the resize did not change the wrap the window needs, so it tests nothing");
        QCOMPARE(wrapBehind, wrapNeeded);
    }

    // Each profile shows only its own docks, so one behind another tab must keep the room its map dock takes
    void test_aHiddenProfileKeepsRoomForItsOwnMapDock()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            closeMapDockOf(mpFirstHost);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        giveTheDocksRoom();
        QVERIFY2(openMapDockOf(mpFirstHost), "the map dock did not open");
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        QVERIFY(runLua(mpFirstHost, qsl("_wrapMiniconsole:resetAutoWrap()")).isNull());
        const int wrapWithDock = autoWrapOf(mpFirstHost);
        QVERIFY2(wrapWithDock > 0, "the miniconsole has no wrap to compare against");

        switchTo(mpSecondHost);
        QCOMPARE(autoWrapOf(mpFirstHost), wrapWithDock);

        mudlet::self()->resize(mudlet::self()->width() + 200, mudlet::self()->height());
        QTest::qWait(200ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        const int wrapBehind = autoWrapOf(mpFirstHost);
        // what the game is told to wrap at, apart from what the scripts lay out
        const int columnsBehind = mpFirstHost->mScreenWidth;
        switchTo(mpFirstHost);
        QVERIFY(runLua(mpFirstHost, qsl("_wrapMiniconsole:resetAutoWrap()")).isNull());
        const int wrapNeeded = autoWrapOf(mpFirstHost);
        QVERIFY2(wrapNeeded > 0, "the miniconsole has no wrap after resetting it");
        QVERIFY2(wrapNeeded != wrapWithDock, "the resize did not change the wrap the window needs, so it tests nothing");
        QCOMPARE(wrapBehind, wrapNeeded);
        QCOMPARE(columnsBehind, mpFirstHost->mScreenWidth);
    }

    // The profile in front opening its dock narrows only its own share of the window
    void test_aMapDockInFrontLeavesAHiddenProfileAlone()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            closeMapDockOf(mpSecondHost);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        giveTheDocksRoom();
        switchTo(mpFirstHost);
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        QVERIFY(runLua(mpFirstHost, qsl("_wrapMiniconsole:resetAutoWrap()")).isNull());
        const int wrapBefore = autoWrapOf(mpFirstHost);
        QVERIFY2(wrapBefore > 0, "the miniconsole has no wrap to compare against");
        QVERIFY(runLua(mpFirstHost,
                       qsl("if not _hiddenResizeHandler then\n"
                           "  _hiddenResizeHandler = registerAnonymousEventHandler('sysWindowResizeEvent', function() _hiddenResizes = _hiddenResizes + 1 end)\n"
                           "end"))
                        .isNull());
        switchTo(mpSecondHost);
        QVERIFY(runLua(mpFirstHost, qsl("_hiddenResizes = 0")).isNull());

        QVERIFY2(openMapDockOf(mpSecondHost), "the map dock did not open");
        closeMapDockOf(mpSecondHost);
        QVERIFY2(openMapDockOf(mpSecondHost), "the map dock did not open again");
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");

        QCOMPARE(luaGlobalNumber(mpFirstHost, qsl("_hiddenResizes")), 0);
        QCOMPARE(autoWrapOf(mpFirstHost), wrapBefore);
    }

    // A user window stays docked whichever profile is in front, so one docked in front narrows the hidden profile too
    void test_aUserWindowDockedInFrontNarrowsAHiddenProfileToo()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            runLua(mpSecondHost, qsl("hideWindow('_switchDock')"));
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        giveTheDocksRoom();
        switchTo(mpFirstHost);
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        QVERIFY(runLua(mpFirstHost, qsl("_wrapMiniconsole:resetAutoWrap()")).isNull());
        const int wrapBefore = autoWrapOf(mpFirstHost);
        QVERIFY2(wrapBefore > 0, "the miniconsole has no wrap to compare against");
        switchTo(mpSecondHost);

        QVERIFY(runLua(mpSecondHost, qsl("openUserWindow('_switchDock', false, true, 'right')")).isNull());
        QTest::qWait(300ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        const int wrapBehind = autoWrapOf(mpFirstHost);
        const int columnsBehind = mpFirstHost->mScreenWidth;
        QVERIFY(runLua(mpFirstHost, qsl("_widthBehind = getMainWindowSize()")).isNull());
        const int widthBehind = luaGlobalNumber(mpFirstHost, qsl("_widthBehind"));

        switchTo(mpFirstHost);
        QVERIFY(runLua(mpFirstHost, qsl("_widthNow = getMainWindowSize()\n_wrapMiniconsole:resetAutoWrap()")).isNull());
        const int wrapNeeded = autoWrapOf(mpFirstHost);
        QVERIFY2(wrapNeeded != wrapBefore, "the docked user window did not change the wrap the window needs, so it tests nothing");
        QCOMPARE(widthBehind, luaGlobalNumber(mpFirstHost, qsl("_widthNow")));
        QCOMPARE(wrapBehind, wrapNeeded);
        QCOMPARE(columnsBehind, mpFirstHost->mScreenWidth);
    }

    // Docks on one side stack, so that side is as wide as the wider of the hidden profile's map and the user window
    void test_aHiddenProfilesMapDockAndAUserWindowInFrontShareTheirSide()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            runLua(mpSecondHost, qsl("hideWindow('_switchDock')"));
            closeMapDockOf(mpFirstHost);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        giveTheDocksRoom();
        QVERIFY2(openMapDockOf(mpFirstHost), "the map dock did not open");
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        switchTo(mpSecondHost);

        QVERIFY(runLua(mpSecondHost, qsl("openUserWindow('_switchDock', false, true, 'right')")).isNull());
        QTest::qWait(300ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        const int wrapBehind = autoWrapOf(mpFirstHost);
        const int columnsBehind = mpFirstHost->mScreenWidth;
        QVERIFY(runLua(mpFirstHost, qsl("_widthBehind = getMainWindowSize()")).isNull());
        const int widthBehind = luaGlobalNumber(mpFirstHost, qsl("_widthBehind"));

        switchTo(mpFirstHost);
        QVERIFY(runLua(mpFirstHost, qsl("_widthNow = getMainWindowSize()\n_wrapMiniconsole:resetAutoWrap()")).isNull());
        QCOMPARE(widthBehind, luaGlobalNumber(mpFirstHost, qsl("_widthNow")));
        QCOMPARE(wrapBehind, autoWrapOf(mpFirstHost));
        QCOMPARE(columnsBehind, mpFirstHost->mScreenWidth);
    }

    // Before anything resizes a dock or restores a layout: until then, Qt sizes the side from the hints of the docks left on it
    void test_aUserWindowLeftAloneOnItsSideByTheFrontMapDockShrinksToItsOwnHint()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            runLua(mpSecondHost, qsl("hideWindow('_switchDock')"));
            closeMapDockOf(mpSecondHost);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        compareAHiddenProfileBesideTheFrontMapDockAndAUserWindow(false, false);
    }

    // Straight after the one above, while Qt still sizes sides from their hints: a restored layout stops that, as a resize does
    void test_aRestoredLayoutLeavesAUserWindowAloneOnItsSideAtTheSidesDepth()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            runLua(mpSecondHost, qsl("hideWindow('_switchDock')"));
            closeMapDockOf(mpSecondHost);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        // Removed once loaded, or opening the map dock restores it again over the user window
        const QString layoutPath = MudletApp::getMudletPath(enums::mainDataItemPath, qsl("windowLayout.dat"));
        QFile layoutFile(layoutPath);
        QVERIFY(layoutFile.open(QIODevice::WriteOnly));
        QDataStream out(&layoutFile);
        out.setVersion(QDataStream::Qt_5_12);
        out << mudlet::self()->saveState();
        layoutFile.close();
        const bool loaded = mudlet::self()->loadWindowLayout();
        QFile::remove(layoutPath);
        QVERIFY2(loaded, "the saved layout did not load");
        compareAHiddenProfileBesideTheFrontMapDockAndAUserWindow(true, false);
    }

    // A window shrunk below what the docks and the console need squeezes the docks, so the console keeps its least room
    void test_aHiddenProfileWhoseMapDockIsSqueezedKeepsTheConsolesLeastRoom()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            closeMapDockOf(mpFirstHost);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        giveTheDocksRoom();
        QDockWidget* pDock = openMapDockOf(mpFirstHost);
        QVERIFY2(pDock, "the map dock did not open");
        mudlet::self()->resizeDocks({pDock}, {600}, Qt::Horizontal);
        QTest::qWait(200ms);
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        switchTo(mpSecondHost);

        mudlet::self()->resize(960, mudlet::self()->height());
        QTest::qWait(300ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        const int wrapBehind = autoWrapOf(mpFirstHost);
        const int columnsBehind = mpFirstHost->mScreenWidth;

        switchTo(mpFirstHost);
        QVERIFY(runLua(mpFirstHost, qsl("_wrapMiniconsole:resetAutoWrap()")).isNull());
        QCOMPARE(wrapBehind, autoWrapOf(mpFirstHost));
        QCOMPARE(columnsBehind, mpFirstHost->mScreenWidth);
    }

    // The foot's least width follows the input line's font, so a profile with a large font needs more room than the one in front
    void test_aHiddenProfileWithALargerFontKeepsItsOwnLeastRoom()
    {
        const QSize windowSize = mudlet::self()->size();
        TMainConsole* pConsole = mpFirstHost->mainConsoleView();
        const QFont fontBefore = pConsole->font();
        const auto restore = qScopeGuard([this, windowSize, pConsole, fontBefore]() {
            closeMapDockOf(mpFirstHost);
            pConsole->setFont(fontBefore, true);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        QFont large = fontBefore;
        large.setPointSize(fontBefore.pointSize() + 16);
        pConsole->setFont(large, true);
        giveTheDocksRoom();
        QDockWidget* pDock = openMapDockOf(mpFirstHost);
        QVERIFY2(pDock, "the map dock did not open");
        mudlet::self()->resizeDocks({pDock}, {600}, Qt::Horizontal);
        QTest::qWait(200ms);
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        QVERIFY2(pConsole->minimumSizeHint().width() > mpSecondHost->mainConsoleView()->minimumSizeHint().width() + 50, "the larger font did not raise the profile's least width");
        switchTo(mpSecondHost);

        mudlet::self()->resize(960, mudlet::self()->height());
        QTest::qWait(300ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        const int wrapBehind = autoWrapOf(mpFirstHost);
        const int columnsBehind = mpFirstHost->mScreenWidth;
        QVERIFY(runLua(mpFirstHost, qsl("_widthBehind = getMainWindowSize()")).isNull());
        const int widthBehind = luaGlobalNumber(mpFirstHost, qsl("_widthBehind"));

        switchTo(mpFirstHost);
        QVERIFY(runLua(mpFirstHost, qsl("_widthNow = getMainWindowSize()\n_wrapMiniconsole:resetAutoWrap()")).isNull());
        QCOMPARE(widthBehind, luaGlobalNumber(mpFirstHost, qsl("_widthNow")));
        QCOMPARE(wrapBehind, autoWrapOf(mpFirstHost));
        QCOMPARE(columnsBehind, mpFirstHost->mScreenWidth);
    }

    // Qt keeps one depth for each side, so a dock resized narrower while a profile is hidden narrows its map dock too
    void test_aDockSideResizedWhileAProfileIsHiddenResizesItsMapDockToo()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            closeMapDockOf(mpSecondHost);
            closeMapDockOf(mpFirstHost);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        giveTheDocksRoom();
        QDockWidget* pFirstDock = openMapDockOf(mpFirstHost);
        QVERIFY2(pFirstDock, "the first profile's map dock did not open");
        mudlet::self()->resizeDocks({pFirstDock}, {400}, Qt::Horizontal);
        QTest::qWait(200ms);
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        QDockWidget* pSecondDock = openMapDockOf(mpSecondHost);
        QVERIFY2(pSecondDock, "the second profile's map dock did not open");
        mudlet::self()->resizeDocks({pSecondDock}, {250}, Qt::Horizontal);
        QTest::qWait(300ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        const int wrapBehind = autoWrapOf(mpFirstHost);
        const int columnsBehind = mpFirstHost->mScreenWidth;
        QVERIFY(runLua(mpFirstHost, qsl("_widthBehind = getMainWindowSize()")).isNull());
        const int widthBehind = luaGlobalNumber(mpFirstHost, qsl("_widthBehind"));

        switchTo(mpFirstHost);
        QVERIFY(runLua(mpFirstHost, qsl("_widthNow = getMainWindowSize()\n_wrapMiniconsole:resetAutoWrap()")).isNull());
        QCOMPARE(widthBehind, luaGlobalNumber(mpFirstHost, qsl("_widthNow")));
        QCOMPARE(wrapBehind, autoWrapOf(mpFirstHost));
        QCOMPARE(columnsBehind, mpFirstHost->mScreenWidth);
    }

    // Once a dock has been resized, Qt keeps each side as deep as it is
    void test_aUserWindowLeftAloneOnItsSideByTheFrontMapDockKeepsTheSidesDepth()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            runLua(mpSecondHost, qsl("hideWindow('_switchDock')"));
            closeMapDockOf(mpSecondHost);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        compareAHiddenProfileBesideTheFrontMapDockAndAUserWindow(true, true);
    }

    // A user window docked on the map dock's side in front leaves the console in front as it was, but not a hidden profile
    void test_aUserWindowDockedBelowTheFrontMapDockReachesAHiddenProfile()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            runLua(mpSecondHost, qsl("hideWindow('_switchDock')"));
            closeMapDockOf(mpSecondHost);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        giveTheDocksRoom();
        switchTo(mpFirstHost);
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        QVERIFY2(openMapDockOf(mpSecondHost), "the map dock did not open");
        const int frontWidth = mpSecondHost->mainConsoleView()->getMainWindowSize().width();
        QVERIFY(runLua(mpSecondHost, qsl("openUserWindow('_switchDock', false, true, 'right')")).isNull());
        QTest::qWait(300ms);
        QVERIFY2(mpSecondHost->mainConsoleView()->getMainWindowSize().width() == frontWidth, "the user window changed the console in front, so it tests nothing");
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        QVERIFY(runLua(mpFirstHost, qsl("_widthBehind = getMainWindowSize()")).isNull());
        const int widthBehind = luaGlobalNumber(mpFirstHost, qsl("_widthBehind"));
        const int columnsBehind = mpFirstHost->mScreenWidth;

        switchTo(mpFirstHost);
        QVERIFY(runLua(mpFirstHost, qsl("_widthNow = getMainWindowSize()")).isNull());
        QCOMPARE(widthBehind, luaGlobalNumber(mpFirstHost, qsl("_widthNow")));
        QCOMPARE(columnsBehind, mpFirstHost->mScreenWidth);
    }

    // The profile in front resizing itself again and again must not hold back a hidden profile's update for long
    void test_aFrontProfileResizingNonStopStillLetsAHiddenProfileCatchUp()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            runLua(mpSecondHost, qsl("setBorderLeft(0)"));
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        switchTo(mpSecondHost);
        QTest::qWait(200ms);
        const int columnsBefore = mpFirstHost->mScreenWidth;

        mudlet::self()->resize(mudlet::self()->width() + 200, mudlet::self()->height());
        int columnsWhileBusy = -1;
        QElapsedTimer busy;
        busy.start();
        for (int step = 0; busy.elapsed() < 1500; ++step) {
            QVERIFY(runLua(mpSecondHost, qsl("setBorderLeft(%1)").arg(step % 2)).isNull());
            QTest::qWait(50ms);
            if (columnsWhileBusy < 0 && busy.elapsed() >= 600) {
                columnsWhileBusy = mpFirstHost->mScreenWidth;
            }
        }
        QTest::qWait(300ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        QVERIFY2(mpFirstHost->mScreenWidth != columnsBefore, "the resize did not change the hidden profile's columns, so it tests nothing");
        QCOMPARE(columnsWhileBusy, mpFirstHost->mScreenWidth);
    }

    // A drag resizes the window a step at a time, and a profile behind a tab is told at most every 100 ms, not every step
    void test_aWindowDraggedBehindAnotherTabIsNotToldEveryStep()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([windowSize]() {
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        QVERIFY(runLua(mpFirstHost,
                       qsl("if not _hiddenResizeHandler then\n"
                           "  _hiddenResizeHandler = registerAnonymousEventHandler('sysWindowResizeEvent', function() _hiddenResizes = _hiddenResizes + 1 end)\n"
                           "end"))
                        .isNull());
        switchTo(mpSecondHost);
        QVERIFY(runLua(mpFirstHost, qsl("_hiddenResizes = 0")).isNull());

        constexpr int steps = 10;
        QElapsedTimer drag;
        drag.start();
        for (int step = 1; step <= steps; ++step) {
            mudlet::self()->resize(windowSize.width() + step * 10, windowSize.height());
            QCoreApplication::processEvents();
        }
        const int mostTimesTold = static_cast<int>(drag.elapsed() / 100) + 1;
        if (mostTimesTold >= steps) {
            QSKIP("The drag took too long for one report per step to stand out.");
        }
        QTest::qWait(500ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        const int timesTold = luaGlobalNumber(mpFirstHost, qsl("_hiddenResizes"));
        QVERIFY2(timesTold >= 1 && timesTold <= mostTimesTold, qPrintable(qsl("told %1 times over a drag that allows %2").arg(timesTold).arg(mostTimesTold)));
    }

    // A switch hides the console before the docks change over, so it is not told of the room the other profile's leave
    void test_switchingTabsWithADockOpenLeavesTheHiddenProfileAlone()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, windowSize]() {
            closeMapDockOf(mpSecondHost);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        giveTheDocksRoom();
        QVERIFY2(openMapDockOf(mpSecondHost), "the map dock did not open");
        QVERIFY(runLua(mpSecondHost,
                       qsl("if not _hiddenResizeHandler then\n"
                           "  _hiddenResizeHandler = registerAnonymousEventHandler('sysWindowResizeEvent', function() _hiddenResizes = _hiddenResizes + 1 end)\n"
                           "end"))
                        .isNull());

        for (int round = 0; round < 2; ++round) {
            QVERIFY(runLua(mpSecondHost, qsl("_hiddenResizes = 0")).isNull());
            switchTo(mpFirstHost);
            QCOMPARE(luaGlobalNumber(mpSecondHost, qsl("_hiddenResizes")), 0);
            switchTo(mpSecondHost);
        }
    }

    // Leaving multi-view hides the other profiles while each still has only its share of the window
    void test_leavingMultiViewSizesAHiddenProfileForTheWholeWindow()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([windowSize]() {
            mudlet::self()->slot_multiView(false);
            mudlet::self()->resize(windowSize);
            QTest::qWait(200ms);
        });
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        switchTo(mpSecondHost);
        mudlet::self()->slot_multiView(true);
        QTest::qWait(300ms);
        QVERIFY2(!mpFirstHost->mainConsoleView()->isHidden(), "multi-view did not show both profiles");
        mudlet::self()->slot_multiView(false);
        QTest::qWait(300ms);
        QVERIFY2(mpFirstHost->mainConsoleView()->isHidden(), "leaving multi-view did not put the other profile behind a tab");

        QVERIFY(runLua(mpFirstHost, qsl("_sizeNow = getMainWindowSize()")).isNull());
        QVERIFY(runLua(mpSecondHost, qsl("_sizeNow = getMainWindowSize()")).isNull());
        QCOMPARE(luaGlobalNumber(mpFirstHost, qsl("_sizeNow")), luaGlobalNumber(mpSecondHost, qsl("_sizeNow")));

        // and resized while still behind the tab, it wraps for the window it comes back to
        mudlet::self()->resize(mudlet::self()->width() + 150, mudlet::self()->height());
        QTest::qWait(200ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");
        const int wrapBehind = autoWrapOf(mpFirstHost);
        switchTo(mpFirstHost);
        QVERIFY(runLua(mpFirstHost, qsl("_wrapMiniconsole:resetAutoWrap()")).isNull());
        const int wrapNeeded = autoWrapOf(mpFirstHost);
        QVERIFY2(wrapNeeded > 0, "the miniconsole has no wrap after resetting it");
        QCOMPARE(wrapBehind, wrapNeeded);
    }

    void test_openingAProfileDoesNotSqueezeTheOneInFront()
    {
        switchTo(mpFirstHost);
        QVERIFY(createAutoWrapMiniconsole(mpFirstHost));
        QTest::qWait(200ms);
        QVERIFY(runLua(mpFirstHost,
                       qsl("_narrowestResize = getMainWindowSize()\n"
                           "registerAnonymousEventHandler('sysWindowResizeEvent', function()\n"
                           "  _narrowestResize = math.min(_narrowestResize, (getMainWindowSize()))\n"
                           "end)"))
                        .isNull());
        const int widthBefore = luaGlobalNumber(mpFirstHost, qsl("_narrowestResize"));
        const int wrapBefore = autoWrapOf(mpFirstHost);
        QVERIFY2(wrapBefore > 0, "the miniconsole has no wrap to compare against");

        QVERIFY(provisionProfileOnDisk(mThirdProfile));
        QVERIFY(runLua(mpFirstHost, qsl("loadProfile('%1', true)").arg(mThirdProfile)).isNull());
        QTRY_VERIFY_WITH_TIMEOUT(hostFor(mThirdProfile), csmConnectBudgetMs);
        QTest::qWait(300ms);

        // The end wrap alone can't show a squeeze, as scripts are told the full size again once the profile is hidden
        QCOMPARE(luaGlobalNumber(mpFirstHost, qsl("_narrowestResize")), widthBefore);
        QCOMPARE(autoWrapOf(mpFirstHost), wrapBefore);
    }

    // While the profile in front is hidden for the new one, the splitter holds no console to take a least size from
    void test_openingAProfileInANarrowWindowLeavesTheHiddenOneItsSize()
    {
        switchTo(mpFirstHost);
        const int leastWidth = mpFirstHost->mainConsoleView()->minimumSizeHint().width();
        mudlet::self()->resize(leastWidth * 3 / 2, mudlet::self()->height());
        QTest::qWait(300ms);
        QVERIFY(runLua(mpFirstHost, qsl("_widthBefore = getMainWindowSize()")).isNull());
        const int widthBefore = luaGlobalNumber(mpFirstHost, qsl("_widthBefore"));
        QVERIFY2(widthBefore < 2 * leastWidth, "the window is too wide for the profile's least room to be counted twice");

        QVERIFY(provisionProfileOnDisk(mFourthProfile));
        QVERIFY(runLua(mpFirstHost, qsl("loadProfile('%1', true)").arg(mFourthProfile)).isNull());
        QTRY_VERIFY_WITH_TIMEOUT(hostFor(mFourthProfile), csmConnectBudgetMs);
        QTest::qWait(300ms);
        QVERIFY2(hiddenProfileCaughtUp(mpFirstHost), "the hidden profile never caught up");

        QVERIFY(runLua(mpFirstHost, qsl("_widthBehind = getMainWindowSize()")).isNull());
        QCOMPARE(luaGlobalNumber(mpFirstHost, qsl("_widthBehind")), widthBefore);
    }
};

#include "ProfileSwitchMiniconsoleTest.moc"
MUDLET_GROUPED_TEST_MAIN(ProfileSwitchMiniconsoleTest)

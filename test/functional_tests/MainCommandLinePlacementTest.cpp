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
 * The main command line a script takes out of the footer row with setMainCommandLineGeometry(): how it
 * grows, what goes with it, what leaves it alone, and how it comes back to the footer as it was. The Lua
 * side is in MainCommandLineGeometry_spec.lua; these are the parts a spec cannot see.
 *
 * Run with: ctest -R MainCommandLinePlacementTest -V
 */

#include <QApplication>
#include <QPointer>
#include <QScopeGuard>
#include <QtTest/QtTest>

#include <chrono>

#include "Host.h"
#include "HostManager.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "TCommandLine.h"
#include "TDockWidget.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TPasswordEntry.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class MainCommandLinePlacementTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("MainCommandLinePlacement-Test-Host");
    const QString mOtherHostname = qsl("MainCommandLinePlacement-Other-Host");
    const QString mUserWindowName = qsl("placementUserWindow");
    const QString mScrollBoxName = qsl("placementScrollBox");
    const QString mOtherLineName = qsl("placementOtherLine");
    QSize mWindowSize;

    TMainConsole* console() const { return mpHost->mainConsoleView(); }
    TCommandLine* line() const { return console()->mpCommandLine; }
    QWidget* foot() const { return console()->findChild<QWidget*>(qsl("consoleFoot")); }
    QWidget* seam() const { return console()->findChild<QWidget*>(qsl("consoleFootSeam")); }
    TPasswordEntry* box() const { return console()->passwordEntry(); }

    bool runLua(const QString& script) { return mpHost->mLuaInterpreter.compileAndExecuteScript(script); }

    QString luaGlobal(const char* name) const
    {
        lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
        lua_getglobal(L, name);
        const QString value = lua_isstring(L, -1) ? QString::fromUtf8(lua_tostring(L, -1)) : QString();
        lua_pop(L, 1);
        return value;
    }

    // What a Lua call returns, each value through tostring() and joined by "|"
    QString luaResults(const QString& call)
    {
        runLua(qsl("mclResults = table.concat((function(...) local t = {} for i = 1, select('#', ...) do t[i] = tostring((select(i, ...))) end return t end)(%1), '|')").arg(call));
        return luaGlobal("mclResults");
    }

    QString movesSeen() { return luaResults(qsl("table.concat(mclMoves, ',')")); }

    static QString rectText(const QRect& rect) { return qsl("%1,%2 %3x%4").arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()); }

    // Where everything at the foot of the main window is, measured in the console
    QString footerSnapshot() const
    {
        TMainConsole* pConsole = console();
        const auto inConsole = [pConsole](const QWidget* pWidget) {
            return rectText(QRect(pWidget->mapTo(pConsole, QPoint()), pWidget->size()));
        };
        const QSize mainWindow = pConsole->getMainWindowSize();
        return qsl("line %1, layer %2, foot %3, display %4, main window %5x%6")
                .arg(inConsole(line()), inConsole(pConsole->layerCommandLine), inConsole(foot()), inConsole(pConsole->mpMainDisplay))
                .arg(mainWindow.width())
                .arg(mainWindow.height());
    }

    QDockWidget* userWindowDock() const { return console()->dockWidget(mUserWindowName); }

    bool openUserWindow()
    {
        if (!runLua(qsl("openUserWindow('%1', false, false)").arg(mUserWindowName))) {
            return false;
        }
        TestPixels::settle();
        return userWindowDock();
    }

    void activateMainWindow()
    {
        mudlet::self()->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(mudlet::self()), "the main window never became active");
        line()->setFocus(Qt::OtherFocusReason);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
    }

    static void runDeferredDeletes() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

        QVERIFY2(mSession.start(mHostname), qPrintable(mSession.why()));
        mpHost = mSession.host();

        mWindowSize = mudlet::self()->size();
        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        QVERIFY2(QTest::qWaitForWindowExposed(mudlet::self()), "the main window never came up");
        TestPixels::settle();
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        if (mudlet::self()) {
            mudlet::self()->hide();
            mudlet::self()->resize(mWindowSize);
        }
        mSession.stop();
    }

    void init()
    {
        QVERIFY(mpHost);
        QVERIFY2(!console()->mainCommandLinePlaced(), "the main command line was still placed when this case started");
        QVERIFY(runLua(qsl("mclMoves = {}\n"
                           "mclHandler = registerAnonymousEventHandler('sysMainCommandLineMoved', function(_, where) mclMoves[#mclMoves + 1] = where end)")));
    }

    void cleanup()
    {
        if (!mpHost || !mpHost->mainConsoleView()) {
            return;
        }
        console()->resetMainCommandLineGeometry();
        mpHost->setRemoteEchoingActive(false);
        runLua(qsl("killAnonymousEventHandler(mclHandler)\n"
                   "deleteMiniConsole('%1')\n"
                   "deleteScrollBox('%2')\n"
                   "deleteCommandLine('%3')\n"
                   "clearCmdLine('main')")
                       .arg(mUserWindowName, mScrollBoxName, mOtherLineName));
        runDeferredDeletes();
        TestPixels::settle();
    }

    void test_theFooterComesBackAsItWas()
    {
        const QString before = footerSnapshot();
        const QSize mainWindowBefore = console()->getMainWindowSize();
        const int footHeight = line()->height() + (seam()->isVisible() ? seam()->height() : 0);
        QVERIFY(runLua(qsl("mclResizes = {}\n"
                           "mclResizeHandler = registerAnonymousEventHandler('sysWindowResizeEvent', function(_, width, height) mclResizes[#mclResizes + 1] = width .. 'x' .. height end)")));
        const auto stopWatchingResizes = qScopeGuard([this]() {
            runLua(qsl("killAnonymousEventHandler(mclResizeHandler)"));
        });

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        QVERIFY2(foot()->isHidden(), "the footer row stayed with the command line gone from it");
        QCOMPARE(line()->parentWidget(), console()->mpMainFrame);
        QCOMPARE(line()->geometry(), QRect(20, 40, 400, 40));
        QVERIFY(line()->isVisible());
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("20|40|400|40|main"));
        const QSize mainWindowPlaced = console()->getMainWindowSize();
        QCOMPARE(mainWindowPlaced, QSize(mainWindowBefore.width(), mainWindowBefore.height() + footHeight));
        QCOMPARE(mpHost->mainWindowSize(), std::optional<QSize>(mainWindowPlaced));
        const QString grownTo = qsl("%1x%2").arg(mainWindowPlaced.width()).arg(mainWindowPlaced.height());
        QVERIFY2(luaResults(qsl("table.concat(mclResizes, ' ')")).split(QLatin1Char(' ')).contains(grownTo),
                 qPrintable(qsl("no sysWindowResizeEvent reported %1, only: %2").arg(grownTo, luaResults(qsl("table.concat(mclResizes, ' ')")))));
        const int textBottom = console()->mpMainDisplay->mapTo(console(), QPoint(0, console()->mpMainDisplay->height())).y();
        QCOMPARE(textBottom, console()->height() - mpHost->borders().bottom());

        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        TestPixels::settle();
        QVERIFY(!foot()->isHidden());
        QCOMPARE(line()->parentWidget(), console()->layerCommandLine);
        QCOMPARE(footerSnapshot(), before);
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("nil"));

        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(movesSeen(), qsl("placed,footer"));
    }

    void test_aPlacedLineGrowsUpwardFromItsBottomEdge()
    {
        const QRect asked(30, 200, 300, 40);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 200, 300, 40)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);
        const int layerHeight = console()->layerCommandLine->minimumHeight();
        const QSize consoleSize = console()->size();
        const QSize mainWindow = console()->getMainWindowSize();

        QVERIFY(runLua(qsl("printCmdLine('main', 'one\\ntwo\\nthree\\nfour')")));
        TestPixels::settle();
        const QRect grown = line()->geometry();
        QVERIFY2(grown.height() > asked.height(), qPrintable(qsl("four rows left the line at %1").arg(rectText(grown))));
        QCOMPARE(grown.x(), asked.x());
        QCOMPARE(grown.width(), asked.width());
        QCOMPARE(grown.y() + grown.height(), asked.y() + asked.height());
        QCOMPARE(qobject_cast<QWidget*>(console()->mpMainFrame->children().constLast()), static_cast<QWidget*>(line()));
        QCOMPARE(console()->layerCommandLine->minimumHeight(), layerHeight);
        QCOMPARE(console()->size(), consoleSize);
        QCOMPARE(console()->getMainWindowSize(), mainWindow);
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("30|200|300|40|main"));

        QVERIFY(runLua(qsl("clearCmdLine('main')")));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);
    }

    void test_aShortPlacementStillShowsARow()
    {
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 200, 300, 10)")), qsl("true"));
        TestPixels::settle();
        const QRect fitted = line()->geometry();
        QVERIFY2(fitted.height() > 10, qPrintable(qsl("a ten pixel placement left the line at %1").arg(rectText(fitted))));
        QCOMPARE(fitted.y() + fitted.height(), 210);
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("30|200|300|10|main"));
    }

    void test_thePasswordBoxGoesWithTheLine()
    {
        mpHost->setRemoteEchoingActive(true);
        QTRY_VERIFY2(box(), "no box opened");
        QCOMPARE(box()->parentWidget(), console()->layerCommandLine);

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(box()->parentWidget(), console()->mpMainFrame);
        QCOMPARE(box()->geometry(), line()->geometry());
        QVERIFY(box()->isVisible());
        QCOMPARE(qobject_cast<QWidget*>(console()->mpMainFrame->children().constLast()), static_cast<QWidget*>(box()));

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(60, 80, 300, 50)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(60, 80, 300, 50));
        QCOMPARE(box()->geometry(), line()->geometry());

        QVERIFY(openUserWindow());
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->parentWidget(), userWindowDock()->widget());
        QCOMPARE(box()->parentWidget(), line()->parentWidget());
        QCOMPARE(box()->geometry(), line()->geometry());
        QVERIFY(box()->isVisible());

        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(box()->parentWidget(), console()->layerCommandLine);
        QCOMPARE(box()->geometry(), line()->geometry());
        QVERIFY(box()->isVisible());

        mpHost->setRemoteEchoingActive(false);
        runDeferredDeletes();
        QVERIFY(!box());

        // Opened while the line is placed
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        mpHost->setRemoteEchoingActive(true);
        QTRY_VERIFY(box());
        QCOMPARE(box()->parentWidget(), console()->mpMainFrame);
        QCOMPARE(box()->geometry(), line()->geometry());
    }

    void test_theKeyboardStaysWithTheLine()
    {
        activateMainWindow();
        QCOMPARE(luaResults(qsl("createCommandLine('%1', 600, 300, 200, 30)").arg(mOtherLineName)), qsl("true"));
        QPointer<TCommandLine> pOtherLine = console()->subCommandLineWidget(mOtherLineName);
        QVERIFY(pOtherLine);
        TestPixels::settle();
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        const auto recordedOtherLine = [this, pOtherLine]() {
            return console()->mLastCommandLineUsed.contains(pOtherLine);
        };
        QVERIFY(!recordedOtherLine());

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QVERIFY(openUserWindow());
        activateMainWindow();
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QVERIFY2(!recordedOtherLine(), "the focus passed through the other command line on the way");

        mpHost->setRemoteEchoingActive(true);
        QTRY_VERIFY(box());
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(box()));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(box()));
        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(box()));
        QVERIFY(!recordedOtherLine());
    }

    void test_findWhilePlacedLeavesTheFooterAndKeyboardAlone()
    {
        activateMainWindow();
        const bool compactBefore = mpHost->getCompactInputLine();
        const auto restore = qScopeGuard([this, compactBefore]() {
            mpHost->setCompactInputLine(compactBefore);
            mudlet::self()->dactionInputLine->setChecked(compactBefore);
        });
        mpHost->setCompactInputLine(true);
        mudlet::self()->dactionInputLine->setChecked(true);

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));

        QTest::keyClick(line(), Qt::Key_F, Qt::ControlModifier);
        TestPixels::settle();
        QVERIFY(console()->mainCommandLinePlaced());
        QVERIFY2(foot()->isHidden(), "Find brought the footer back");
        QVERIFY2(mpHost->getCompactInputLine(), "Find switched the compact input line off");
        QVERIFY(mudlet::self()->dactionInputLine->isChecked());
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(line()));
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    void test_theCompactToggleOnlyBringsAPlacedLineBack()
    {
        const bool compactBefore = mpHost->getCompactInputLine();
        const auto restore = qScopeGuard([this, compactBefore]() {
            mpHost->setCompactInputLine(compactBefore);
            mudlet::self()->dactionInputLine->setChecked(compactBefore);
        });
        mudlet::self()->dactionInputLine->setChecked(compactBefore);

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        mudlet::self()->dactionInputLine->trigger();
        TestPixels::settle();
        QVERIFY(!console()->mainCommandLinePlaced());
        QCOMPARE(line()->parentWidget(), console()->layerCommandLine);
        QVERIFY(!foot()->isHidden());
        QCOMPARE(mpHost->getCompactInputLine(), compactBefore);
        QCOMPARE(mudlet::self()->dactionInputLine->isChecked(), compactBefore);
        QCOMPARE(movesSeen(), qsl("placed,footer"));

        mudlet::self()->dactionInputLine->trigger();
        TestPixels::settle();
        QCOMPARE(mpHost->getCompactInputLine(), !compactBefore);
        QCOMPARE(mudlet::self()->dactionInputLine->isChecked(), !compactBefore);
    }

    void test_deletingTheUserWindowHoldingTheLineLeavesItInTheFooter()
    {
        const QString before = footerSnapshot();
        QVERIFY(openUserWindow());
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        TestPixels::settle();
        QPointer<TCommandLine> pLine = line();
        QCOMPARE(pLine->parentWidget(), userWindowDock()->widget());

        // As resetMainConsole() takes windows down, and with nothing hidden first
        console()->deregisterSubConsole(mUserWindowName);
        QPointer<TDockWidget> pDock = console()->deregisterDockWidget(mUserWindowName);
        QVERIFY(pDock);
        delete pDock.data();
        QVERIFY2(pLine, "the main command line went with the user window it was placed in");
        QCOMPARE(pLine->parentWidget(), console()->layerCommandLine);
        QVERIFY(!console()->mainCommandLinePlaced());

        TestPixels::settle();
        QVERIFY(!foot()->isHidden());
        QCOMPARE(movesSeen(), qsl("placed,footer"));
        QCOMPARE(footerSnapshot(), before);
    }

    void test_deletingItsWindowFromAScriptBringsTheLineBackAtOnce()
    {
        QVERIFY(openUserWindow());
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        QVERIFY(runLua(qsl("deleteMiniConsole('%1') mclAfter = tostring(getMainCommandLineGeometry())").arg(mUserWindowName)));
        QCOMPARE(luaGlobal("mclAfter"), qsl("nil"));

        QCOMPARE(luaResults(qsl("createScrollBox('%1', 10, 10, 300, 100)").arg(mScrollBoxName)), qsl("true"));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mScrollBoxName)), qsl("true"));
        QVERIFY(runLua(qsl("deleteScrollBox('%1') mclAfter = tostring(getMainCommandLineGeometry())").arg(mScrollBoxName)));
        QCOMPARE(luaGlobal("mclAfter"), qsl("nil"));
        QCOMPARE(line()->parentWidget(), console()->layerCommandLine);
        QCOMPARE(movesSeen(), qsl("placed,footer,placed,footer"));
    }

    void test_hidingOrClosingItsWindowBringsTheLineBack()
    {
        QVERIFY(openUserWindow());
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        QVERIFY(runLua(qsl("hideWindow('%1')").arg(mUserWindowName)));
        QTRY_VERIFY(!console()->mainCommandLinePlaced());
        QCOMPARE(line()->parentWidget(), console()->layerCommandLine);
        QVERIFY(!foot()->isHidden());

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("window '%1' is hidden").prepend(qsl("nil|")).arg(mUserWindowName));
        QVERIFY(runLua(qsl("showWindow('%1')").arg(mUserWindowName)));
        TestPixels::settle();
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mUserWindowName)), qsl("true"));
        // The title bar's close button
        userWindowDock()->close();
        QTRY_VERIFY(!console()->mainCommandLinePlaced());
        QCOMPARE(line()->parentWidget(), console()->layerCommandLine);

        QCOMPARE(luaResults(qsl("createScrollBox('%1', 10, 10, 300, 100)").arg(mScrollBoxName)), qsl("true"));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mScrollBoxName)), qsl("true"));
        QVERIFY(runLua(qsl("hideWindow('%1')").arg(mScrollBoxName)));
        QTRY_VERIFY(!console()->mainCommandLinePlaced());
        QCOMPARE(movesSeen(), qsl("placed,footer,placed,footer,placed,footer"));
    }

    // A profile tab switch hides the main console, which is not the player hiding the line's window
    void test_aConsoleHiddenByATabSwitchKeepsItsPlacedLine()
    {
        QCOMPARE(luaResults(qsl("createScrollBox('%1', 10, 10, 300, 100)").arg(mScrollBoxName)), qsl("true"));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mScrollBoxName)), qsl("true"));
        TestPixels::settle();
        console()->hide();
        TestPixels::settle();
        QTest::qWait(50ms);
        const bool placedWhileHidden = console()->mainCommandLinePlaced();
        console()->show();
        TestPixels::settle();
        QVERIFY2(placedWhileHidden, "hiding the main console put the line back in the footer");
        QVERIFY(console()->mainCommandLinePlaced());
        QCOMPARE(movesSeen(), qsl("placed"));
    }

    // Last: it opens a second profile and closes it
    void test_closingAProfileWithItsLinePlacedInAUserWindow()
    {
        QCOMPARE(luaResults(qsl("createScrollBox('%1', 10, 10, 300, 100)").arg(mScrollBoxName)), qsl("true"));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 5, 200, 40)").arg(mScrollBoxName)), qsl("true"));

        QVERIFY2(mSession.openProfile(mOtherHostname), qPrintable(mSession.why()));
        Host* pOther = mSession.host();
        QVERIFY(pOther && pOther != mpHost);
        TestPixels::settle();
        QVERIFY2(console()->mainCommandLinePlaced(), "switching to another profile put this one's line back in its footer");

        QVERIFY(pOther->mLuaInterpreter.compileAndExecuteScript(qsl("openUserWindow('%1', false, false)\n"
                                                                    "setMainCommandLineGeometry('%1', 5, 5, 200, 40)")
                                                                        .arg(mUserWindowName)));
        TestPixels::settle();
        QPointer<TMainConsole> pOtherConsole = pOther->mainConsoleView();
        QVERIFY(pOtherConsole->mainCommandLinePlaced());
        // Its console's QPointer is still set while ~QWidget deletes the console's children
        QPointer<TCommandLine> pOtherLine = pOtherConsole->mpCommandLine;
        bool outlivedItsConsole = false;
        QObject watching;
        connect(pOtherLine, &QObject::destroyed, &watching, [&outlivedItsConsole, pOtherConsole]() {
            outlivedItsConsole = !pOtherConsole;
        });

        pOther->forceClose();
        QVERIFY2(pOther->requestClose(), "closing the other profile was refused");
        HostManager::self()->deleteHost(mOtherHostname);
        runDeferredDeletes();
        TestPixels::settle();
        QVERIFY(!HostManager::self()->getHost(mOtherHostname));
        QVERIFY(!pOtherLine);
        QVERIFY2(!outlivedItsConsole, "the closed profile's command line stayed behind in its user window");
        QVERIFY(console()->mainCommandLinePlaced());
    }
};

#include "MainCommandLinePlacementTest.moc"
MUDLET_GROUPED_TEST_MAIN(MainCommandLinePlacementTest)

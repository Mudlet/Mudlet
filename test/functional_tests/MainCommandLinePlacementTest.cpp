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
#include <QScrollBar>
#include <QTextBlock>
#include <QtMath>
#include <QtTest/QtTest>

#include <chrono>
#include <tuple>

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
    const QString mLabelName = qsl("placementLabel");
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

    // A row at a time, as a player starts a new one with Shift+Return
    void typeRows(const int from, const int to)
    {
        for (int row = from; row < to; ++row) {
            if (row) {
                QTest::keyClick(line(), Qt::Key_Return, Qt::ShiftModifier);
            }
            QTest::keyClicks(line(), qsl("row%1").arg(row));
        }
    }

    // Ctrl+Up and Ctrl+Down move the caret a row, plain Up and Down walk the history; macOS marks arrow keys as keypad keys
    static Qt::KeyboardModifiers caretRowKeys()
    {
#if defined(Q_OS_MACOS)
        return Qt::ControlModifier | Qt::KeypadModifier;
#else
        return Qt::ControlModifier;
#endif
    }

    static int rowsIn(const TCommandLine* pLine) { return static_cast<int>(pLine->document()->size().height()); }

    static bool caretShows(const TCommandLine* pLine)
    {
        const QRect caret = pLine->cursorRect();
        return caret.top() >= 0 && caret.bottom() < pLine->viewport()->height();
    }

    // How much shows of the row the bottom edge of the viewport runs through
    static int cutRowShown(const TCommandLine* pLine)
    {
        const int bottom = pLine->viewport()->height();
        for (QTextBlock block = pLine->document()->firstBlock(); block.isValid(); block = block.next()) {
            const QRect row = pLine->cursorRect(QTextCursor(block));
            if (row.top() < bottom && row.bottom() >= bottom) {
                return bottom - row.top();
            }
        }
        return 0;
    }

    // QPlainTextEdit scrolls whole rows, but keeps the document margins and heightForRows() a pixel more
    static int cutRowAllowed(const TCommandLine* pLine) { return qCeil(2 * pLine->document()->documentMargin()) + 1; }

    static QString describeLine(const TCommandLine* pLine)
    {
        return qsl("%1 rows in %2, viewport %3px from %4px, caret %5, scrolled %6 of %7, %8px of a cut row showing")
                .arg(QString::number(rowsIn(pLine)),
                     rectText(pLine->geometry()),
                     QString::number(pLine->viewport()->height()),
                     QString::number(pLine->viewport()->y()),
                     rectText(pLine->cursorRect()),
                     QString::number(pLine->verticalScrollBar()->value()),
                     QString::number(pLine->verticalScrollBar()->maximum()),
                     QString::number(cutRowShown(pLine)));
    }

    // One more row, with Shift+Return before it; what went wrong if the caret went out of sight, else nothing
    QString typeRowInSight(const int row)
    {
        if (row) {
            QTest::keyClick(line(), Qt::Key_Return, Qt::ShiftModifier);
            if (!caretShows(line())) {
                return qsl("Shift+Return started row %1 out of sight: %2").arg(QString::number(row), describeLine(line()));
            }
        }
        QTest::keyClicks(line(), qsl("row%1").arg(row));
        return caretShows(line()) ? QString() : qsl("row %1 was typed out of sight: %2").arg(QString::number(row), describeLine(line()));
    }

    // Every row reachable and in view as the caret goes up to the first one; what went wrong, else nothing
    QString walkTheCaretToTheFirstRow()
    {
        for (int keys = 0; line()->textCursor().blockNumber() > 0 && keys < 20; ++keys) {
            QTest::keyClick(line(), Qt::Key_Up, caretRowKeys());
            if (!caretShows(line()) || cutRowShown(line()) > cutRowAllowed(line())) {
                return qsl("on the way up: %1").arg(describeLine(line()));
            }
        }
        if (line()->textCursor().blockNumber() != 0 || line()->verticalScrollBar()->value() != 0) {
            return qsl("not at the first row: %1").arg(describeLine(line()));
        }
        return QString();
    }

    // sysMainCommandLineMoved and sysMainCommandLineHeightChanged, in the order they came, as "where" and "height:wanted"
    void recordHeights()
    {
        QVERIFY(runLua(
                qsl("mclHeights = {}\n"
                    "mclHeightHandler = registerAnonymousEventHandler('sysMainCommandLineHeightChanged', function(_, height, wanted) mclHeights[#mclHeights + 1] = height .. ':' .. wanted end)\n"
                    "mclMovedToo = registerAnonymousEventHandler('sysMainCommandLineMoved', function(_, where) mclHeights[#mclHeights + 1] = where end)")));
    }

    QStringList heightsSeen() { return luaResults(qsl("table.concat(mclHeights, ',')")).split(QLatin1Char(','), Qt::SkipEmptyParts); }

    static std::pair<int, int> heightPair(const QString& seen)
    {
        const QStringList parts = seen.split(QLatin1Char(':'));
        return parts.size() == 2 ? std::pair{parts.at(0).toInt(), parts.at(1).toInt()} : std::pair{-1, -1};
    }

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
                   "for _, handler in ipairs({mclHeightHandler, mclMovedToo}) do killAnonymousEventHandler(handler) end\n"
                   "mclHeightHandler, mclMovedToo = nil, nil\n"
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
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("20|40|400|40|main|nil"));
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
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("30|200|300|40|main|nil"));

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
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("30|200|300|10|main|nil"));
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

    void test_aLineNearTheTopOfItsWindowGrowsNoHigherThanItsTopEdge()
    {
        QVERIFY(openUserWindow());
        // It opens docked and narrower than the line, which would be narrowed to fit
        QVERIFY(runLua(qsl("resizeWindow('%1', 400, 300)").arg(mUserWindowName)));
        TestPixels::settle();
        const QRect asked(5, 30, 200, 40);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 5, 30, 200, 40)").arg(mUserWindowName)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);

        for (int row = 0; row < 8; ++row) {
            const QString outOfSight = typeRowInSight(row);
            QVERIFY2(outOfSight.isEmpty(), qPrintable(outOfSight));
            const QRect grown = line()->geometry();
            QVERIFY2(grown.top() >= 0, qPrintable(qsl("row %1 took the line above its window: %2").arg(QString::number(row), describeLine(line()))));
            QCOMPARE(grown.bottom(), asked.bottom());
            QVERIFY2(cutRowShown(line()) <= cutRowAllowed(line()), qPrintable(describeLine(line())));
        }
        QCOMPARE(rowsIn(line()), 8);
        QVERIFY2(line()->height() > asked.height(), qPrintable(describeLine(line())));
        QVERIFY2(line()->verticalScrollBar()->maximum() > 0, qPrintable(qsl("nothing to scroll, so nothing was measured: %1").arg(describeLine(line()))));

        const QString walk = walkTheCaretToTheFirstRow();
        QVERIFY2(walk.isEmpty(), qPrintable(walk));
        for (int keys = 0; line()->textCursor().blockNumber() < 7 && keys < 20; ++keys) {
            QTest::keyClick(line(), Qt::Key_Down, caretRowKeys());
            QVERIFY2(caretShows(line()), qPrintable(qsl("the caret went out of sight on its way down: %1").arg(describeLine(line()))));
        }
        QCOMPARE(line()->verticalScrollBar()->value(), line()->verticalScrollBar()->maximum());

        QVERIFY(runLua(qsl("printCmdLine('main', 'one\\ntwo')")));
        TestPixels::settle();
        QCOMPARE(line()->geometry().bottom(), asked.bottom());
        QCOMPARE(line()->verticalScrollBar()->maximum(), 0);
        QCOMPARE(line()->verticalScrollBar()->value(), 0);
        QVERIFY(runLua(qsl("clearCmdLine('main')")));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);
    }

    void test_aMaximumHeightHoldsTheLineDown()
    {
        const QRect asked(30, 300, 300, 40);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40, 90)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("30|300|300|40|main|90"));

        for (int row = 0; row < 8; ++row) {
            const QString outOfSight = typeRowInSight(row);
            QVERIFY2(outOfSight.isEmpty(), qPrintable(outOfSight));
            QVERIFY2(line()->height() <= 90, qPrintable(describeLine(line())));
            QCOMPARE(line()->geometry().bottom(), asked.bottom());
            QVERIFY2(cutRowShown(line()) <= cutRowAllowed(line()), qPrintable(describeLine(line())));
        }
        QVERIFY2(line()->height() > asked.height(), qPrintable(describeLine(line())));
        QVERIFY2(line()->verticalScrollBar()->maximum() > 0, qPrintable(describeLine(line())));
        const QString walk = walkTheCaretToTheFirstRow();
        QVERIFY2(walk.isEmpty(), qPrintable(walk));

        // The maximum height alone changes
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40, 300)")), qsl("true"));
        TestPixels::settle();
        QVERIFY2(line()->height() > 90, qPrintable(describeLine(line())));
        QCOMPARE(line()->geometry().bottom(), asked.bottom());
        QCOMPARE(line()->verticalScrollBar()->maximum(), 0);
        QCOMPARE(movesSeen(), qsl("placed,placed"));

        QVERIFY(runLua(qsl("clearCmdLine('main')")));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);
    }

    void test_aMaximumHeightShortOfAnotherRowLeavesTheLineAtItsHeight()
    {
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40)")), qsl("true"));
        TestPixels::settle();
        const int oneRow = line()->heightForRows(1);
        const int twoRows = line()->heightForRows(2);
        const int height = oneRow + (twoRows - oneRow) / 2;
        const int maxHeight = twoRows - 1;
        QVERIFY2(maxHeight > height, qPrintable(qsl("rows %1px apart leave no room between them").arg(twoRows - oneRow)));
        const QRect asked(30, 300, 300, height);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, %1, %2)").arg(QString::number(height), QString::number(maxHeight))), qsl("true"));
        TestPixels::settle();

        for (int row = 0; row < 4; ++row) {
            const QString outOfSight = typeRowInSight(row);
            QVERIFY2(outOfSight.isEmpty(), qPrintable(outOfSight));
        }
        QCOMPARE(line()->geometry(), asked);
        QVERIFY2(cutRowShown(line()) <= cutRowAllowed(line()), qPrintable(describeLine(line())));
        QVERIFY2(line()->verticalScrollBar()->maximum() > 0, qPrintable(describeLine(line())));
        const QString walk = walkTheCaretToTheFirstRow();
        QVERIFY2(walk.isEmpty(), qPrintable(walk));
    }

    void test_theLineAnnouncesItsHeightOnlyWhilePlaced()
    {
        recordHeights();
        typeRows(0, 3);
        QCOMPARE(heightsSeen(), QStringList());
        QVERIFY(runLua(qsl("clearCmdLine('main')")));

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40)")), qsl("true"));
        QStringList seen = heightsSeen();
        QCOMPARE(seen.size(), 2);
        QCOMPARE(seen.at(0), qsl("placed"));
        int height = 0;
        int wanted = 0;
        std::tie(height, wanted) = heightPair(seen.at(1));
        QCOMPARE(height, line()->height());
        QCOMPARE(height, 40);
        QVERIFY2(wanted > 0 && wanted <= 40, qPrintable(seen.at(1)));

        QTest::keyClicks(line(), qsl("row0"));
        QCOMPARE(heightsSeen().size(), 2);
        int lastWanted = wanted;
        for (int row = 1; row < 6; ++row) {
            typeRows(row, row + 1);
            seen = heightsSeen();
            QCOMPARE(seen.size(), row + 2);
            std::tie(height, wanted) = heightPair(seen.constLast());
            QCOMPARE(height, line()->height());
            QCOMPARE(height, std::max(40, wanted));
            QVERIFY2(wanted > lastWanted, qPrintable(seen.join(QLatin1Char(','))));
            lastWanted = wanted;
        }

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40, 60)")), qsl("true"));
        seen = heightsSeen();
        QCOMPARE(seen.at(seen.size() - 2), qsl("placed"));
        std::tie(height, wanted) = heightPair(seen.constLast());
        const QString capped = seen.constLast();
        QCOMPARE(height, line()->height());
        QVERIFY2(height <= 60 && wanted > height, qPrintable(capped));
        QCOMPARE(wanted, lastWanted);

        // Held at its height, it still says what its rows want
        typeRows(6, 7);
        seen = heightsSeen();
        std::tie(height, wanted) = heightPair(seen.constLast());
        QCOMPARE(height, line()->height());
        QVERIFY2(wanted > lastWanted, qPrintable(seen.join(QLatin1Char(','))));
        QVERIFY(runLua(qsl("printCmdLine('main', 'row0\\nrow1\\nrow2\\nrow3\\nrow4\\nrow5')")));
        QCOMPARE(heightsSeen().constLast(), capped);

        QCOMPARE(luaResults(qsl("resetMainCommandLineGeometry()")), qsl("true"));
        QCOMPARE(heightsSeen().constLast(), qsl("footer"));
        typeRows(6, 7);
        QCOMPARE(heightsSeen().constLast(), qsl("footer"));
        QVERIFY(runLua(qsl("printCmdLine('main', 'row0\\nrow1\\nrow2\\nrow3\\nrow4\\nrow5')")));

        // Placed afresh, it announces its height even where it is the same as before it went back to the footer
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40, 60)")), qsl("true"));
        seen = heightsSeen();
        QCOMPARE(seen.mid(seen.size() - 3), (QStringList{qsl("footer"), qsl("placed"), capped}));

        for (int entry = 1; entry < seen.size(); ++entry) {
            QVERIFY2(seen.at(entry) != seen.at(entry - 1), qPrintable(qsl("the same twice in a row: %1").arg(seen.join(QLatin1Char(',')))));
        }
    }

    // As the player types, from inside the key press
    void test_aHeightHandlerCanMakeRoomForTheRows()
    {
        QVERIFY(runLua(qsl("mclHeights = {}\n"
                           "mclHeightHandler = registerAnonymousEventHandler('sysMainCommandLineHeightChanged', function(_, height, wanted)\n"
                           "  mclHeights[#mclHeights + 1] = height .. ':' .. wanted\n"
                           "  if wanted > height then setMainCommandLineGeometry(30, 300, 300, 40, wanted) end\n"
                           "end)")));
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(30, 300, 300, 40, 40)")), qsl("true"));
        TestPixels::settle();

        for (int row = 0; row < 6; ++row) {
            typeRows(row, row + 1);
            const QStringList seen = heightsSeen();
            QVERIFY2(seen.size() <= 2 * row + 2, qPrintable(seen.join(QLatin1Char(','))));
            const auto [height, wanted] = heightPair(seen.constLast());
            QCOMPARE(line()->height(), height);
            QCOMPARE(height, std::max(40, wanted));
            QCOMPARE(line()->geometry().bottom(), 339);
            QVERIFY2(caretShows(line()), qPrintable(describeLine(line())));
        }
        QCOMPARE(line()->toPlainText(), qsl("row0\nrow1\nrow2\nrow3\nrow4\nrow5"));
        QCOMPARE(line()->verticalScrollBar()->maximum(), 0);
    }

    // The window cuts off whatever lies outside it, which left the line out of sight
    void test_aLineOutsideTheMainWindowIsShownInsideIt()
    {
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(-420, -60, 400, 40)")), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(0, 0, 400, 40));
        QVERIFY(line()->isVisible());
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("-420|-60|400|40|main|nil"));

        const QSize frame = console()->mpMainFrame->size();
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(%1, %2, 400, 40)").arg(frame.width() + 100).arg(frame.height() + 100)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(frame.width() - 400, frame.height() - 40, 400, 40));
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("%1|%2|400|40|main|nil").arg(frame.width() + 100).arg(frame.height() + 100));

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, %1, 40)").arg(frame.width() + 300)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(0, 40, frame.width(), 40));
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("20|40|%1|40|main|nil").arg(frame.width() + 300));
        QCOMPARE(movesSeen(), qsl("placed,placed,placed"));
    }

    void test_aLineShownInsideItsWindowGrowsFromWhereItIsShown()
    {
        // Above the top edge: shown along it, with no room above to grow into
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, -60, 400, 40)")), qsl("true"));
        TestPixels::settle();
        const QRect atTheTop(20, 0, 400, 40);
        QCOMPARE(line()->geometry(), atTheTop);
        for (int row = 0; row < 4; ++row) {
            const QString outOfSight = typeRowInSight(row);
            QVERIFY2(outOfSight.isEmpty(), qPrintable(outOfSight));
            QCOMPARE(line()->geometry(), atTheTop);
        }
        QVERIFY2(line()->verticalScrollBar()->maximum() > 0, qPrintable(describeLine(line())));
        QVERIFY(runLua(qsl("clearCmdLine('main')")));

        // Below the bottom edge: shown along it, and growing up from there
        const QSize frame = console()->mpMainFrame->size();
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, %1, 400, 40)").arg(frame.height() + 100)), qsl("true"));
        TestPixels::settle();
        const QRect atTheBottom(20, frame.height() - 40, 400, 40);
        QCOMPARE(line()->geometry(), atTheBottom);
        for (int row = 0; row < 4; ++row) {
            const QString outOfSight = typeRowInSight(row);
            QVERIFY2(outOfSight.isEmpty(), qPrintable(outOfSight));
            QCOMPARE(line()->geometry().bottom(), atTheBottom.bottom());
        }
        QVERIFY2(line()->height() > atTheBottom.height(), qPrintable(describeLine(line())));
        QVERIFY(runLua(qsl("clearCmdLine('main')")));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), atTheBottom);
    }

    void test_aPlacedLineStaysInsideTheMainWindowAsItShrinks()
    {
        const QSize windowSize = mudlet::self()->size();
        const auto restoreTheWindow = qScopeGuard([windowSize]() {
            mudlet::self()->resize(windowSize);
            TestPixels::settle();
        });
        // Placed once first, so the main window has the footer row's room
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(20, 40, 400, 40)")), qsl("true"));
        TestPixels::settle();
        const QSize frame = console()->mpMainFrame->size();
        const QRect asked(frame.width() - 420, frame.height() - 60, 400, 40);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry(%1, %2, 400, 40)").arg(asked.x()).arg(asked.y())), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), asked);
        mpHost->setRemoteEchoingActive(true);
        QTRY_VERIFY2(box(), "no box opened");

        mudlet::self()->resize(windowSize - QSize(300, 200));
        TestPixels::settle();
        const QSize shrunk = console()->mpMainFrame->size();
        QVERIFY2(shrunk.width() <= asked.right() && shrunk.height() <= asked.bottom(),
                 qPrintable(qsl("the main window shrank to %1x%2, which leaves the line at %3 inside it anyway").arg(shrunk.width()).arg(shrunk.height()).arg(rectText(asked))));
        QTRY_COMPARE(line()->geometry(), QRect(shrunk.width() - 400, shrunk.height() - 40, 400, 40));
        QCOMPARE(box()->geometry(), line()->geometry());

        mudlet::self()->resize(windowSize);
        TestPixels::settle();
        QCOMPARE(console()->mpMainFrame->size(), frame);
        QTRY_COMPARE(line()->geometry(), asked);
        QCOMPARE(box()->geometry(), line()->geometry());
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("%1|%2|400|40|main|nil").arg(asked.x()).arg(asked.y()));
        QCOMPARE(movesSeen(), qsl("placed,placed"));
    }

    void test_aPlacedLineStaysInsideItsUserWindowAsItShrinks()
    {
        QVERIFY(openUserWindow());
        QVERIFY(runLua(qsl("resizeWindow('%1', 500, 400)").arg(mUserWindowName)));
        TestPixels::settle();
        QWidget* pWindow = userWindowDock()->widget();
        const QSize size = pWindow->size();
        const QRect asked(size.width() - 220, size.height() - 50, 200, 40);
        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', %2, %3, 200, 40)").arg(mUserWindowName).arg(asked.x()).arg(asked.y())), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->parentWidget(), pWindow);
        QCOMPARE(line()->geometry(), asked);

        QVERIFY(runLua(qsl("resizeWindow('%1', 300, 250)").arg(mUserWindowName)));
        TestPixels::settle();
        const QSize shrunk = pWindow->size();
        QVERIFY2(shrunk.width() <= asked.right() && shrunk.height() <= asked.bottom(),
                 qPrintable(qsl("the user window shrank to %1x%2, which leaves the line at %3 inside it anyway").arg(shrunk.width()).arg(shrunk.height()).arg(rectText(asked))));
        QTRY_COMPARE(line()->geometry(), QRect(shrunk.width() - 200, shrunk.height() - 40, 200, 40));

        QVERIFY(runLua(qsl("resizeWindow('%1', 500, 400)").arg(mUserWindowName)));
        TestPixels::settle();
        QCOMPARE(pWindow->size(), size);
        QTRY_COMPARE(line()->geometry(), asked);

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', -30, -30, %2, 40)").arg(mUserWindowName).arg(size.width() + 100)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(0, 0, size.width(), 40));
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("-30|-30|%1|40|%2|nil").arg(QString::number(size.width() + 100), mUserWindowName));
        QCOMPARE(movesSeen(), qsl("placed,placed"));
    }

    // A scroll box's content grows to the right and down to take in what it holds, so only above and to the left of
    // it is outside
    void test_aScrollBoxTakesInALinePlacedPastWhatItHolds()
    {
        QCOMPARE(luaResults(qsl("createScrollBox('%1', 10, 10, 300, 100)").arg(mScrollBoxName)), qsl("true"));
        QCOMPARE(luaResults(qsl("createLabel('%1', '%2', 0, 0, 100, 100, 1)").arg(mScrollBoxName, mLabelName)), qsl("true"));
        const auto deleteTheLabel = qScopeGuard([this]() {
            runLua(qsl("deleteLabel('%1')").arg(mLabelName));
        });
        TestPixels::settle();

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', 0, 120, 400, 40)").arg(mScrollBoxName)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(0, 120, 400, 40));
        QVERIFY2(line()->parentWidget()->rect().contains(line()->geometry()),
                 qPrintable(qsl("the scroll box content is %1, the line %2").arg(rectText(line()->parentWidget()->rect()), rectText(line()->geometry()))));

        QCOMPARE(luaResults(qsl("setMainCommandLineGeometry('%1', -50, -20, 200, 40)").arg(mScrollBoxName)), qsl("true"));
        TestPixels::settle();
        QCOMPARE(line()->geometry(), QRect(0, 0, 200, 40));
        QCOMPARE(luaResults(qsl("getMainCommandLineGeometry()")), qsl("-50|-20|200|40|%1|nil").arg(mScrollBoxName));
    }

    // A click on an Adjustable.Container's label raises the container and everything in it, which raises the label
    // above the line; the line's own raise() puts it back on top
    void test_raisingAnAdjustableContainerLeavesTheLineOnTop()
    {
        const auto deleteTheContainer = qScopeGuard([this]() {
            runLua(qsl("if mclAdjustable then mclLine:hide() mclAdjustable:hide() mclAdjustable, mclLine = nil, nil end"));
            TestPixels::settle();
        });
        QVERIFY(runLua(qsl("mclAdjustable = Adjustable.Container:new({name = 'mclAdjustable', x = 20, y = 20, width = 400, height = 200, autoLoad = false, autoSave = false})\n"
                           "mclLine = Geyser.MainCommandLine:new({x = 10, y = 40, width = 300, height = 30}, mclAdjustable)")));
        TestPixels::settle();
        QVERIFY(console()->mainCommandLinePlaced());

        // What the label's click handler runs
        QVERIFY(runLua(qsl("mclAdjustable:raiseAll()")));
        TestPixels::settle();
        QWidget* pParent = line()->parentWidget();
        QWidget* pOnTop = pParent->childAt(line()->geometry().center());
        QVERIFY2(pOnTop == line() || line()->isAncestorOf(pOnTop), qPrintable(qsl("after raiseAll() the line's middle shows %1, not the line").arg(pOnTop ? pOnTop->objectName() : qsl("nothing"))));

        QVERIFY(runLua(qsl("mclLine:lower()")));
        TestPixels::settle();
        pOnTop = pParent->childAt(line()->geometry().center());
        QVERIFY2(pOnTop == line() || line()->isAncestorOf(pOnTop), qPrintable(qsl("after lower() the line's middle shows %1, not the line").arg(pOnTop ? pOnTop->objectName() : qsl("nothing"))));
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

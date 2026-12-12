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

#include <QApplication>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TCommandLine.h"
#include "TDocumentPanes.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "THyperlinkVisibilityManager.h"
#include "TMainConsole.h"
#include "TParagraphLayout.h"
#include "TTextEdit.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

extern "C" {
#if defined(INCLUDE_VERSIONED_LUA_HEADERS)
#include <lua5.1/lua.h>
#else
#include <lua.h>
#endif
}

#include "GroupedTest.h"

class DocumentPanesTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentPanes");
    const QString mpGridHostname = qsl("Test-DocumentPanes-Grid");
    QString mpPort;
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentPanes* mpDocument = nullptr;

    void feed(const QStringList& lines)
    {
        TBuffer& buffer = mpConsole->buffer;
        const int before = static_cast<int>(buffer.lineBuffer.size());
        QByteArray data = (qsl("\x1b]67;1\x1b\\") + lines.join(QChar::LineFeed) + qsl("\n\x1b]67;0\x1b\\")).toUtf8();
        mpHost->mTelnet.loopbackTest(data);
        QTest::qWaitFor(
                [&]() {
                    return buffer.lineBuffer.size() >= before + lines.size();
                },
                5000);
        settle();
    }

    static QStringList numbered(const int count, const QString& stem = qsl("Line"))
    {
        QStringList lines;
        for (int index = 1; index <= count; ++index) {
            lines << qsl("%1 %2 of some words").arg(stem).arg(index);
        }
        return lines;
    }

    // Lets queued scrolls, layouts and paints run
    static void settle()
    {
        for (int pass = 0; pass < 3; ++pass) {
            QCoreApplication::processEvents();
        }
    }

    bool split() const { return mpDocument->lower()->isVisible(); }

    int lastRowWithText() const
    {
        const TBuffer& buffer = mpConsole->buffer;
        int row = static_cast<int>(buffer.lineBuffer.size()) - 1;
        while (row > 0 && buffer.lineBuffer.at(row).isEmpty()) {
            --row;
        }
        return row;
    }

    // The view's rows are the buffer's: one per row, a paragraph's height on its head and none on the rows word
    // wrapping split off it
    void verifyIndexMatchesBuffer(TDocumentView* view)
    {
        view->repaint();
        const TBuffer& buffer = mpConsole->buffer;
        QCOMPARE(view->mIndex.rowCount(), view->wantedRows());
        for (int row = 0; row < view->mIndex.rowCount(); ++row) {
            const bool head = buffer.paragraphHead(row) == row;
            QVERIFY2(head == (view->mIndex.height(row) > 0), qPrintable(qsl("row %1 (%2) is %3 high").arg(row).arg(buffer.lineBuffer.at(row)).arg(view->mIndex.height(row))));
        }
        for (int head = view->firstVisibleRow(); head >= 0 && head <= view->lastVisibleRow(); head = buffer.paragraphLast(head) + 1) {
            const TParagraphLayout* drawn = view->cachedLayout(head);
            QVERIFY2(drawn, qPrintable(qsl("nothing laid out for row %1").arg(head)));
            QVERIFY2(drawn->matches(buffer, head), qPrintable(qsl("row %1 drawn from what the buffer had before").arg(head)));
        }
    }

    TLuaInterpreter* lua() const { return mpHost->getLuaInterpreter(); }

    int luaInt(const QString& expression) const
    {
        lua()->compileAndExecuteScript(qsl("documentTestValue = %1").arg(expression));
        lua_State* L = lua()->getLuaGlobalState();
        lua_getglobal(L, "documentTestValue");
        const int value = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        return value;
    }

    void wheel(const QPoint& pixels)
    {
        QWheelEvent event(QPointF(20, 20), mpDocument->upper()->mapToGlobal(QPointF(20, 20)), pixels, QPoint(0, 0), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        mWheelAccepted = QApplication::sendEvent(mpDocument->upper(), &event) && event.isAccepted();
        settle();
    }
    bool mWheelAccepted = false;

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());
        qputenv("MUDLET_DOCUMENT_VIEW", "1");
    }

    void cleanupTestCase()
    {
        qunsetenv("MUDLET_DOCUMENT_VIEW");
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        // Its empty welcome line, landing after a test's own lines, would be a row with no text below them
        mpServer->setSendsWelcome(false);
        mpServer->start(mpLocalhost, 0);
        mpPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        TestProfile::removeProfileDirectory(mpHostname);
        mpHost = TestProfile::create(mpHostname, mpLocalhost, mpPort);
        QVERIFY(mpHost);
        mpConsole = mpHost->mainConsoleView();
        // The connection notice lands when the connection is made, which can be after a test has fed its lines
        QVERIFY(QTest::qWaitFor(
                [this]() {
                    return mpConsole->buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("Open connection made"));
                },
                5000));
        mudlet::self()->resize(1200, 800);
        QCoreApplication::processEvents();
        mpDocument = mpConsole->mpDocument;
    }

    void cleanup()
    {
        mpDocument = nullptr;
        mpHost = nullptr;
        mpConsole = nullptr;
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mpHostname);
        TestProfile::removeProfileDirectory(mpGridHostname);
    }

    void test_theSwitchShowsTheDocument()
    {
        QVERIFY(mpDocument);
        QVERIFY(mpConsole->documentShown());
        QVERIFY(mpDocument->upper()->isVisible());
        QVERIFY(mpDocument->lower()->isHidden());
        QVERIFY(mpConsole->mUpperPane->isHidden());
        QVERIFY(mpConsole->mLowerPane->isHidden());

        qunsetenv("MUDLET_DOCUMENT_VIEW");
        Host* pGrid = TestProfile::create(mpGridHostname, mpLocalhost, mpPort);
        qputenv("MUDLET_DOCUMENT_VIEW", "1");
        QVERIFY(pGrid);
        QVERIFY(pGrid->mainConsoleView()->mpDocument);
        QVERIFY(!pGrid->mainConsoleView()->documentShown());
    }

    void test_theDeveloperSwitchShowsTheViewWithoutTheProfilesSay()
    {
        QVERIFY(mpConsole->documentShown());
        QVERIFY(!mpHost->mFormattedTextSeen);
        mpHost->setPageLayoutEnabled(false);
        settle();
        QVERIFY(mpConsole->documentShown());
        mpHost->setPageLayoutEnabled(true);
    }

    void test_theConsolesScrollCallsReachTheDocument()
    {
        TBuffer& buffer = mpConsole->buffer;
        feed(numbered(300));
        QVERIFY(mpDocument->upper()->atTail());
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(split());
        QVERIFY(!mpDocument->upper()->atTail());
        QVERIFY(buffer.mCursorY < buffer.size());
        QVERIFY(!mpConsole->windowFollowsNewLines(qsl("main")));

        mpConsole->scrollDown(100000);
        settle();
        QVERIFY(!split());
        QVERIFY(mpDocument->upper()->atTail());
        QCOMPARE(buffer.mCursorY, buffer.size());
        QVERIFY(mpConsole->windowFollowsNewLines(qsl("main")));

        // As on the grid, the line before the one scrolled to is the last shown
        mpConsole->scrollTo(50);
        settle();
        QVERIFY(split());
        QCOMPARE(mpDocument->upper()->lastVisibleRow(), buffer.paragraphLast(49));
        mpConsole->clearSplit();
        settle();
        QVERIFY(!split());
        QVERIFY(mpDocument->upper()->atTail());

        mpConsole->scrollTo(50);
        settle();
        QVERIFY(mpConsole->scrollWindowTo(qsl("main"), 0, true));
        settle();
        QVERIFY(!split());
        QVERIFY(mpDocument->upper()->atTail());
    }

    void test_aShortDocumentDoesNotSplit()
    {
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()")));
        feed(numbered(3));
        QVERIFY(!mpConsole->scrollUp(3));
        settle();
        QVERIFY(!split());
    }

    void test_theScrollBarIsInPixels()
    {
        feed(numbered(300));
        QScrollBar* bar = mpConsole->mpScrollBar;
        TDocumentView* upper = mpDocument->upper();
        // New lines move the bar once a frame
        QTRY_COMPARE_WITH_TIMEOUT(bar->maximum(), upper->maximumScrollOffset(), 1000);
        QCOMPARE(bar->value(), bar->maximum());
        const int target = bar->maximum() / 2;
        bar->setValue(target);
        settle();
        QVERIFY(split());
        QCOMPARE(upper->scrollOffset(), target);
        QCOMPARE(bar->value(), target);
        QCOMPARE(bar->maximum(), upper->maximumScrollOffset());
        bar->setValue(bar->maximum());
        settle();
        QVERIFY(!split());
        QVERIFY(upper->atTail());
    }

    void test_theWheelScrollsByPixels()
    {
        feed(numbered(300));
        TDocumentView* upper = mpDocument->upper();
        wheel(QPoint(0, 40));
        QVERIFY(mWheelAccepted);
        QVERIFY(split());
        const qint64 offset = upper->scrollOffset();
        wheel(QPoint(0, 40));
        QVERIFY(mWheelAccepted);
        QCOMPARE(upper->scrollOffset(), offset - 40);

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()")));
        feed(numbered(3));
        wheel(QPoint(0, 40));
        QVERIFY(!mWheelAccepted);
    }

    void test_switchingViewsKeepsTheSplit()
    {
        TBuffer& buffer = mpConsole->buffer;
        feed(numbered(300));
        QVERIFY(mpConsole->scrollUp(20));
        settle();
        QVERIFY(split());
        mpConsole->setDocumentShown(false);
        settle();
        QVERIFY(!mpConsole->documentShown());
        QVERIFY(mpDocument->upper()->isHidden());
        QVERIFY(mpDocument->lower()->isHidden());
        QVERIFY(mpConsole->mUpperPane->isVisible());
        QVERIFY(!mpConsole->mUpperPane->mIsTailMode);
        QVERIFY(mpConsole->mLowerPane->isVisible());
        QCOMPARE(mpConsole->mpScrollBar->maximum(), buffer.getLastLineNumber() + 1);
        // The bar drives the grid again
        mpConsole->mpScrollBar->setValue(mpConsole->mpScrollBar->maximum() / 2);
        settle();
        QVERIFY(!mpConsole->mUpperPane->mIsTailMode);
        mpConsole->clearSplit();
        settle();
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(mpConsole->mLowerPane->isVisible());

        mpConsole->setDocumentShown(true);
        settle();
        QVERIFY(mpConsole->mUpperPane->isHidden());
        QVERIFY(mpConsole->mLowerPane->isHidden());
        QVERIFY(!mpDocument->upper()->atTail());
        QVERIFY(split());
    }

    void test_theGameIsToldTheNominalSize()
    {
        QCOMPARE(mpConsole->model().mGridSize, mpDocument->upper()->nominalGridSize());
        TLuaInterpreter* lua = mpHost->getLuaInterpreter();
        QVERIFY(lua->compileAndExecuteScript(
                qsl("documentColumns = nil registerAnonymousEventHandler('sysConsoleSizeChanged', function(_, name, columns) if name == 'main' then documentColumns = columns end end)")));
        mudlet::self()->resize(700, 600);
        settle();
        QTest::qWait(50);
        settle();
        const int columns = mpDocument->upper()->nominalGridSize().width();
        QCOMPARE(mpConsole->model().mGridSize, mpDocument->upper()->nominalGridSize());
        QVERIFY2(lua->compileAndExecuteScript(qsl("assert(documentColumns == %1, tostring(documentColumns))").arg(columns)), "sysConsoleSizeChanged did not report the document's columns");
    }

    void test_aSearchHitScrollsTheDocument()
    {
        TBuffer& buffer = mpConsole->buffer;
        QStringList lines = numbered(300);
        lines[20] = qsl("A unique needle in the text");
        feed(lines);
        const int row = static_cast<int>(buffer.lineBuffer.indexOf(qsl("A unique needle in the text")));
        QVERIFY(row >= 0);
        mpConsole->mpBufferSearchBox->setText(qsl("needle"));
        mpConsole->slot_searchBufferUp();
        settle();
        QVERIFY2(mpDocument->upper()->firstVisibleRow() <= row && row <= mpDocument->upper()->lastVisibleRow(),
                 qPrintable(qsl("row %1, showing %2 to %3").arg(row).arg(mpDocument->upper()->firstVisibleRow()).arg(mpDocument->upper()->lastVisibleRow())));
        QVERIFY(buffer.buffer.at(row).at(9).isFound());
    }

    // Rows below a hit can be any height on the page, so the hit's own paragraph is the one put at the bottom
    void test_aSearchHitsOwnParagraphIsTheLastShown()
    {
        TBuffer& buffer = mpConsole->buffer;
        QStringList lines = numbered(300);
        lines[100] = qsl("A first needle in the text");
        lines[200] = qsl("A second needle in the text");
        feed(lines);
        const int first = static_cast<int>(buffer.lineBuffer.indexOf(lines[100]));
        const int second = static_cast<int>(buffer.lineBuffer.indexOf(lines[200]));
        QVERIFY(first >= 0 && second > first);
        mpConsole->mpBufferSearchBox->setText(qsl("needle"));
        mpConsole->slot_searchBufferUp();
        settle();
        QCOMPARE(mpDocument->upper()->lastVisibleRow(), buffer.paragraphLast(second));
        mpConsole->slot_searchBufferUp();
        settle();
        QCOMPARE(mpDocument->upper()->lastVisibleRow(), buffer.paragraphLast(first));
        mpConsole->slot_searchBufferDown();
        settle();
        QCOMPARE(mpDocument->upper()->lastVisibleRow(), buffer.paragraphLast(second));
    }

    // A row taller than the pane cannot be shown whole, so the part holding the match is
    void test_aSearchHitInARowTallerThanThePaneIsShown()
    {
        TBuffer& buffer = mpConsole->buffer;
        mpConsole->setWrapAt(6000);
        const QString tall = qsl("Some needle") + qsl(" word").repeated(1000);
        QStringList lines = numbered(50);
        lines << tall;
        lines << numbered(200, qsl("After"));
        feed(lines);
        const int row = static_cast<int>(buffer.lineBuffer.indexOf(tall));
        QVERIFY2(row >= 0, "the tall line was wrapped, so this proves nothing");
        mpConsole->mpBufferSearchBox->setText(qsl("needle"));
        mpConsole->slot_searchBufferUp();
        settle();
        TDocumentView* upper = mpDocument->upper();
        QVERIFY2(upper->mIndex.height(row) > upper->height(), "the row fits the pane, so this proves nothing");
        const QRectF match = upper->cachedLayout(row)->cellRect(0, 5);
        const qint64 top = upper->mIndex.top(row) + static_cast<qint64>(match.top());
        QVERIFY2(top >= upper->scrollOffset() && top + match.height() <= upper->scrollOffset() + upper->height(),
                 qPrintable(qsl("the match at %1 is outside the view from %2 to %3").arg(top).arg(upper->scrollOffset()).arg(upper->scrollOffset() + upper->height())));
    }

    // A trigger runs before its packet's lines reach the view, so the view has to take them in to scroll to one
    void test_aTriggerScrollsToALineOfItsOwnPacket()
    {
        TBuffer& buffer = mpConsole->buffer;
        feed(numbered(300));
        QVERIFY(lua()->compileAndExecuteScript(qsl("tempExactMatchTrigger('Scroll back', [[scrollTo(getLineNumber() - 9)]])")));
        QStringList lines = numbered(100, qsl("More"));
        lines[60] = qsl("Scroll back");
        feed(lines);
        const int row = static_cast<int>(buffer.lineBuffer.lastIndexOf(qsl("Scroll back")));
        QVERIFY(row >= 0);
        QVERIFY(split());
        QCOMPARE(mpDocument->upper()->lastVisibleRow(), buffer.paragraphLast(row - 10));
    }

    // A background profile's console is hidden, and its open split must catch up with what came in meanwhile
    void test_aHiddenConsoleCatchesUpWhenShown()
    {
        TBuffer& buffer = mpConsole->buffer;
        buffer.setBufferSize(300, 50);
        feed(numbered(280));
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(split());
        mpConsole->hide();
        const qint64 trimmed = buffer.linesTrimmedTotal();
        feed(numbered(100, qsl("Meanwhile")));
        QVERIFY2(buffer.linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        mpConsole->show();
        settle();
        verifyIndexMatchesBuffer(mpDocument->upper());
        verifyIndexMatchesBuffer(mpDocument->lower());
        QCOMPARE(mpDocument->lower()->lastVisibleRow(), mpDocument->lower()->wantedRows() - 1);
    }

    // What a timed OSC 8 concealment that takes its whole line does, with no signal but visibilityChanged
    void test_aConcealedLineThatIsDeletedLeavesTheView()
    {
        TBuffer& buffer = mpConsole->buffer;
        feed(numbered(30));
        QVERIFY(buffer.deleteLine(lastRowWithText() - 3));
        emit mpConsole->model().mHyperlinkVisibilityManager.visibilityChanged();
        settle();
        verifyIndexMatchesBuffer(mpDocument->upper());
    }

    void test_aGagTriggerRebuildsOncePerPacket()
    {
        feed(numbered(50));
        QVERIFY(lua()->compileAndExecuteScript(qsl("tempRegexTrigger('^Gag', [[deleteLine()]])")));
        const int rebuilds = mpDocument->upper()->mRebuildCount;
        QStringList lines;
        for (int index = 0; index < 40; ++index) {
            lines << qsl("Gag %1").arg(index) << qsl("Keep %1").arg(index);
        }
        feed(lines);
        QVERIFY2(!mpConsole->buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("Gag ")), "the trigger gagged nothing, so nothing here was tested");
        QVERIFY2(mpDocument->upper()->mRebuildCount - rebuilds <= 2, qPrintable(qsl("%1 rebuilds for one packet").arg(mpDocument->upper()->mRebuildCount - rebuilds)));
        verifyIndexMatchesBuffer(mpDocument->upper());
    }

    // A trim and a trigger that recolours a later line of the same packet, before the view hears of the trim
    void test_aTrimAndARecolourInOnePacket()
    {
        TBuffer& buffer = mpConsole->buffer;
        buffer.setBufferSize(300, 50);
        mpConsole->setWrapAt(20);
        feed(numbered(280, qsl("A line long enough to wrap, number")));
        QVERIFY(lua()->compileAndExecuteScript(qsl("tempRegexTrigger('^Paint me', [[selectString('Paint', 1) fg('red') resetFormat()]])")));
        const qint64 trimmed = buffer.linesTrimmedTotal();
        QStringList lines = numbered(60, qsl("Flood line long enough to wrap, number"));
        lines << qsl("Paint me, a line long enough to wrap twice over") << qsl("After the paint");
        feed(lines);
        QVERIFY2(buffer.linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        int painted = static_cast<int>(buffer.lineBuffer.size()) - 1;
        while (painted >= 0 && !buffer.lineBuffer.at(painted).startsWith(qsl("Paint me"))) {
            --painted;
        }
        QVERIFY2(painted >= 0 && buffer.buffer.at(painted).at(0).foreground() != buffer.buffer.at(painted).at(6).foreground(), "the trigger recoloured nothing, so nothing here was tested");
        verifyIndexMatchesBuffer(mpDocument->upper());
        mpConsole->scrollUp(20);
        settle();
        verifyIndexMatchesBuffer(mpDocument->upper());
    }

    // A trigger restyles an earlier packet's line while the rows of its own packet are not shown yet
    void test_aRecolourOfAnEarlierLineIsNoRebuild()
    {
        feed(numbered(40));
        QVERIFY(lua()->compileAndExecuteScript(qsl("tempRegexTrigger('^Mark the line before', [[moveCursor(0, getLineNumber() - 1) selectCurrentLine() fg('red') resetFormat()]])")));
        feed({qsl("Before the mark")});
        const int rebuilds = mpDocument->upper()->mRebuildCount;
        feed({qsl("Mark the line before"), qsl("After the mark")});
        const int before = static_cast<int>(mpConsole->buffer.lineBuffer.lastIndexOf(qsl("Before the mark")));
        QVERIFY2(before >= 0 && mpConsole->buffer.buffer.at(before).at(0).foreground() != mpConsole->buffer.buffer.at(before + 1).at(0).foreground(),
                 "the trigger recoloured nothing, so nothing here was tested");
        QCOMPARE(mpDocument->upper()->mRebuildCount, rebuilds);
        verifyIndexMatchesBuffer(mpDocument->upper());
    }

    void test_textInsertedWithALineBreakInTheMiddle()
    {
        mpConsole->setWrapAt(20);
        feed(numbered(40, qsl("A line long enough to wrap, number")));
        const int row = mpConsole->buffer.paragraphHead(lastRowWithText() - 20);
        const int rowsBefore = static_cast<int>(mpConsole->buffer.lineBuffer.size());
        QVERIFY(lua()->compileAndExecuteScript(qsl("moveCursor(0, %1) insertText('first\\nsecond')").arg(row)));
        QVERIFY2(mpConsole->buffer.lineBuffer.size() > rowsBefore, "no row went in, so nothing here was tested");
        settle();
        verifyIndexMatchesBuffer(mpDocument->upper());
    }

    // As on the grid: scrollTo(n) leaves getScroll() at n, and scrollUp() goes on up from where it is
    void test_luaScrollsTheDocumentAsTheGrid()
    {
        feed(numbered(300));
        QVERIFY(lua()->compileAndExecuteScript(qsl("scrollTo(50)")));
        settle();
        QCOMPARE(luaInt(qsl("getScroll()")), 50);
        QVERIFY(lua()->compileAndExecuteScript(qsl("scrollUp()")));
        settle();
        QCOMPARE(luaInt(qsl("getScroll()")), 49);
        QVERIFY(lua()->compileAndExecuteScript(qsl("scrollTo(getLastLineNumber() + 1)")));
        settle();
        QVERIFY(!split());
        const int last = luaInt(qsl("getLastLineNumber()"));
        for (int step = 1; step <= 3; ++step) {
            QVERIFY(lua()->compileAndExecuteScript(qsl("scrollUp()")));
            settle();
            QCOMPARE(luaInt(qsl("getScroll()")), last - step);
        }
        QVERIFY(split());
    }

    void test_openingTheSplitKeepsTheMeasuredHeights()
    {
        feed(numbered(300));
        mpDocument->upper()->repaint();
        const int estimates = mpDocument->upper()->mEstimateCount;
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        mpConsole->scrollDown(100000);
        settle();
        QVERIFY(!split());
        QVERIFY2(mpDocument->upper()->mEstimateCount - estimates < 50, qPrintable(qsl("%1 rows estimated again").arg(mpDocument->upper()->mEstimateCount - estimates)));
        // The lower pane keeps up while hidden, so opening it again rebuilds nothing
        feed(numbered(20, qsl("Between splits")));
        const int lowerRebuilds = mpDocument->lower()->mRebuildCount;
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(split());
        QCOMPARE(mpDocument->lower()->mRebuildCount, lowerRebuilds);
        verifyIndexMatchesBuffer(mpDocument->lower());
    }

    void test_aLinksNewLookKeepsTheHeights()
    {
        feed(numbered(300));
        mpDocument->upper()->repaint();
        const int estimates = mpDocument->upper()->mEstimateCount;
        const int laidOut = mpDocument->upper()->mLaidOutCount;
        mpConsole->repaintPanes();
        settle();
        mpDocument->upper()->repaint();
        QCOMPARE(mpDocument->upper()->mEstimateCount, estimates);
        QVERIFY2(mpDocument->upper()->mLaidOutCount > laidOut, "the paragraphs on screen kept the look they were laid out with");
        verifyIndexMatchesBuffer(mpDocument->upper());
    }

    void test_theLowerPaneFollowsWhileSplit()
    {
        feed(numbered(300));
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(split());
        const int first = mpDocument->upper()->firstVisibleRow();
        feed(numbered(20, qsl("While split")));
        mpDocument->lower()->repaint();
        QCOMPARE(mpDocument->lower()->lastVisibleRow(), mpDocument->lower()->wantedRows() - 1);
        QCOMPARE(mpDocument->upper()->firstVisibleRow(), first);
    }

    // A trigger or a script restyles a line already on screen
    void test_aRecolourReachesTheScreen()
    {
        feed(numbered(30));
        TDocumentView* upper = mpDocument->upper();
        upper->repaint();
        const int row = lastRowWithText() - 2;
        const QImage before = upper->grab().toImage();
        QVERIFY(lua()->compileAndExecuteScript(qsl("moveCursor(0, %1) selectString('Line', 1) bg('red') resetFormat()").arg(row)));
        settle();
        upper->repaint();
        const QImage after = upper->grab().toImage();
        QVERIFY2(before != after, "the recoloured line is drawn as it was");
    }

    void test_aScriptRewrapsALineOnScreen()
    {
        feed(numbered(40, qsl("A line that is long enough to wrap at twenty columns, number")));
        mpConsole->setWrapAt(20);
        const int rowsBefore = static_cast<int>(mpConsole->buffer.lineBuffer.size());
        QVERIFY(lua()->compileAndExecuteScript(qsl("wrapLine('main', %1)").arg(lastRowWithText() - 3)));
        QVERIFY2(mpConsole->buffer.lineBuffer.size() > rowsBefore, "wrapLine() split nothing, so nothing here was tested");
        settle();
        verifyIndexMatchesBuffer(mpDocument->upper());
    }

    void test_theGameIsToldTheSizeOfBothPanes()
    {
        feed(numbered(300));
        mudlet::self()->resize(900, 700);
        settle();
        QTest::qWait(50);
        settle();
        QCOMPARE(mpHost->mScreenWidth, mpDocument->nominalGridSize().width());
        QCOMPARE(mpHost->mScreenHeight, mpDocument->nominalGridSize().height());
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(split());
        QCOMPARE(mpHost->mScreenHeight, mpDocument->nominalGridSize().height());
        QVERIFY(mpDocument->nominalGridSize().height() > mpDocument->upper()->nominalGridSize().height());
    }

    // A mouse wheel's notch, not a touchpad's pixels
    void test_aWheelNotchScrollsThreeLines()
    {
        feed(numbered(300));
        TDocumentView* upper = mpDocument->upper();
        auto notch = [&]() {
            QWheelEvent event(QPointF(20, 20), upper->mapToGlobal(QPointF(20, 20)), QPoint(0, 0), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(upper, &event);
            settle();
            return event.isAccepted();
        };
        QVERIFY(notch());
        QVERIFY(split());
        const qint64 offset = upper->scrollOffset();
        QVERIFY(notch());
        QCOMPARE(upper->scrollOffset(), offset - 3 * upper->style().bodyLineHeight);
    }

    void test_timeStampsToggleThroughTheConsole()
    {
        feed(numbered(5));
        TDocumentView* upper = mpDocument->upper();
        upper->repaint();
        const int head = upper->firstVisibleRow();
        QVERIFY(upper->cachedLayout(head));
        const qreal without = upper->cachedLayout(head)->cellRect(0, 0).left();
        QVERIFY(lua()->compileAndExecuteScript(qsl("enableTimeStamps()")));
        settle();
        upper->repaint();
        QVERIFY(upper->cachedLayout(head));
        QCOMPARE(upper->cachedLayout(head)->cellRect(0, 0).left(), without + upper->style().timeStampWidth);
    }

    void test_theSwitchReadsItsWords()
    {
        for (const char* on : {"1", "true", "ON", "yes"}) {
            qputenv("MUDLET_DOCUMENT_VIEW", on);
            QVERIFY2(TDocumentPanes::wanted(), on);
        }
        for (const char* off : {"0", "false", "Off", "no"}) {
            qputenv("MUDLET_DOCUMENT_VIEW", off);
            QVERIFY2(!TDocumentPanes::wanted(), off);
        }
        qputenv("MUDLET_DOCUMENT_VIEW", "maybe");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("MUDLET_DOCUMENT_VIEW is \"maybe\"")));
        QVERIFY(!TDocumentPanes::wanted());
        qputenv("MUDLET_DOCUMENT_VIEW", "1");
    }

    void test_pageKeysMoveByAPage()
    {
        feed(numbered(300));
        QTest::keyClick(mpConsole->mpCommandLine.data(), Qt::Key_PageUp);
        settle();
        QVERIFY(split());
        QVERIFY(!mpDocument->upper()->atTail());
        QCOMPARE(mpConsole->pageRows(), mpDocument->upper()->height() / mpDocument->upper()->style().bodyLineHeight);
    }
};

#include "DocumentPanesTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentPanesTest)

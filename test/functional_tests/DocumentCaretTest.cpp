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
#include <QClipboard>
#include <QLineEdit>
#include <QMenu>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TCommandLine.h"
#include "TCaretNavigation.h"
#include "TDocumentPanes.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TParagraphLayout.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

// Counts the paints a widget is sent
class PaintCounter : public QObject
{
public:
    explicit PaintCounter(QWidget* pWidget)
    : QObject(pWidget)
    {
        pWidget->installEventFilter(this);
    }

    int mPaints = 0;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Paint) {
            ++mPaints;
        }
        return QObject::eventFilter(watched, event);
    }
};

class DocumentCaretTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentCaret");
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentPanes* mpDocument = nullptr;

    // Returns the row the first line went on
    int feed(const QStringList& lines)
    {
        TBuffer& buffer = mpConsole->buffer;
        const int first = static_cast<int>(buffer.lineBuffer.size()) - 1;
        const int before = static_cast<int>(buffer.lineBuffer.size());
        QByteArray data = (qsl("\x1b]67;1\x1b\\") + lines.join(QChar::LineFeed) + qsl("\n\x1b]67;0\x1b\\")).toUtf8();
        mpHost->mTelnet.loopbackTest(data);
        QTest::qWaitFor(
                [&]() {
                    return buffer.lineBuffer.size() >= before + lines.size();
                },
                5000);
        settle();
        return first;
    }

    static QStringList numbered(const int count, const QString& stem = qsl("Line"))
    {
        QStringList lines;
        for (int index = 1; index <= count; ++index) {
            lines << qsl("%1 %2 of some words").arg(stem).arg(index);
        }
        return lines;
    }

    static void settle()
    {
        for (int pass = 0; pass < 3; ++pass) {
            QCoreApplication::processEvents();
        }
    }

    TDocumentView* upper() const { return mpDocument->upper(); }
    TDocumentView* lower() const { return mpDocument->lower(); }

    void paintSettled() const
    {
        for (TDocumentView* pView : {upper(), lower()}) {
            settle();
            pView->repaint();
            settle();
            pView->repaint();
        }
    }

    bool connected() const
    {
        return QTest::qWaitFor(
                [&]() {
                    return mpConsole->buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("Open connection made"));
                },
                5000);
    }

    int rowOf(const QString& text) const
    {
        const QStringList& lines = mpConsole->buffer.lineBuffer;
        for (int row = static_cast<int>(lines.size()) - 1; row >= 0; --row) {
            if (lines.at(row).contains(text)) {
                return row;
            }
        }
        return -1;
    }

    // The view as painted now, with caret mode as asked
    QImage grabWith(TDocumentView* view, const bool caretMode) const
    {
        const bool was = mpHost->mCaretEnabled;
        mpHost->mCaretEnabled = caretMode;
        paintSettled();
        const QImage image = view->grab().toImage();
        mpHost->mCaretEnabled = was;
        return image;
    }

    // The pixels that differ between two grabs, inside and outside an area of the view
    static std::pair<int, int> differences(const QImage& before, const QImage& after, const QRect& area)
    {
        const qreal ratio = before.devicePixelRatio();
        const QRect scaled(area.topLeft() * ratio, area.size() * ratio);
        int inside = 0;
        int outside = 0;
        for (int y = 0; y < std::min(before.height(), after.height()); ++y) {
            for (int x = 0; x < std::min(before.width(), after.width()); ++x) {
                if (before.pixel(x, y) != after.pixel(x, y)) {
                    (scaled.contains(x, y) ? inside : outside) += 1;
                }
            }
        }
        return {inside, outside};
    }

    // Where a buffer cell is drawn in the view, its paragraph laid out first
    QRect cellInView(TDocumentView* view, const int row, const int column) const
    {
        view->repaint();
        const int head = mpConsole->buffer.paragraphHead(row);
        const TParagraphLayout* layout = view->cachedLayout(head);
        if (!layout) {
            return QRect();
        }
        return layout->cellRect(row - head, column).translated(0, view->mIndex.top(head) - view->mOffset).toAlignedRect();
    }

    bool lua(const QString& script) { return mpHost->getLuaInterpreter()->compileAndExecuteScript(script); }

    QString luaGlobal(const char* name) const
    {
        lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
        lua_getglobal(L, name);
        const QString value = lua_isstring(L, -1) ? QString::fromUtf8(lua_tostring(L, -1)) : QString();
        lua_pop(L, 1);
        return value;
    }

    // Handing the focus to the command line runs on single-shot timers up to 50 ms long
    static void drainDeferredFocusChange() { QTest::qWait(80); }

    static void press(TDocumentView* view, const Qt::Key key, const Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QTest::keyClick(view, key, modifiers);
        settle();
    }

    static bool activateMainWindow()
    {
        mudlet::self()->activateWindow();
        return QTest::qWaitForWindowActive(mudlet::self());
    }

    static QString typeInto(QWidget& window)
    {
        auto pEdit = new QLineEdit(&window);
        window.show();
        window.activateWindow();
        if (!QTest::qWaitForWindowActive(&window)) {
            return qsl("(the window never became active)");
        }
        pEdit->setFocus();
        for (const char key : {'a', 'b', 'c'}) {
            QTest::keyClick(window.windowHandle(), key);
        }
        return pEdit->text();
    }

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
        mpServer->setSendsWelcome(false);
        mpServer->start(mpLocalhost, 0);
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        TestProfile::removeProfileDirectory(mpHostname);
        mpHost = TestProfile::create(mpHostname, mpLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY(mpHost);
        mpConsole = mpHost->mainConsoleView();
        mudlet::self()->resize(1200, 800);
        QCoreApplication::processEvents();
        mpDocument = mpConsole->mpDocument;
        QVERIFY(mpDocument && mpDocument->shown());
        QVERIFY(connected());
    }

    void cleanup()
    {
        if (mpHost && mpHost->caretEnabled()) {
            // Set on the host directly, caret mode never took the view's focus proxy, which turning it off asserts on
            if (upper()->focusProxy()) {
                mpHost->mCaretEnabled = false;
            } else {
                mpHost->setCaretEnabled(false);
            }
        }
        drainDeferredFocusChange();
        mpDocument = nullptr;
        mpHost = nullptr;
        mpConsole = nullptr;
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mpHostname);
    }

    void test_setPositionDrawsTheCaretInTheUpperPane()
    {
        feed(numbered(5));
        paintSettled();
        const int row = rowOf(qsl("Line 3 of some words"));
        QVERIFY(row >= 0);
        mpHost->mCaretEnabled = true;
        upper()->mpCaret->setPosition(row, 2);
        const QImage without = grabWith(upper(), false);
        const QImage with = grabWith(upper(), true);
        const auto [inside, outside] = differences(without, with, cellInView(upper(), row, 2).adjusted(-1, -1, 1, 1));
        QVERIFY2(inside > 0, "no caret at its cell");
        QCOMPARE(outside, 0);
    }

    void test_theLowerPaneDrawsNoCaret()
    {
        feed(numbered(200));
        paintSettled();
        QVERIFY(mpDocument->scrollUp(40));
        paintSettled();
        QVERIFY(!lower()->isHidden());
        const int last = rowOf(qsl("Line 200 of some words"));
        mpHost->mCaretEnabled = true;
        // Each pane has its own TCaretNavigation; only the upper one's caret is ever drawn
        for (TDocumentView* pView : {upper(), lower()}) {
            pView->mpCaret->mCaretLine = last;
            pView->mpCaret->mCaretColumn = 1;
        }
        QVERIFY(grabWith(lower(), false) == grabWith(lower(), true));
    }

    void test_aCaretAboveTheViewScrollsIntoIt()
    {
        feed(numbered(200));
        paintSettled();
        QVERIFY(upper()->atTail());
        const int row = rowOf(qsl("Line 3 of some words"));
        mpHost->mCaretEnabled = true;
        upper()->mpCaret->setPosition(row, 0);
        paintSettled();
        QVERIFY2(upper()->firstVisibleRow() <= row && upper()->lastVisibleRow() >= row, qPrintable(qsl("%1 to %2").arg(upper()->firstVisibleRow()).arg(upper()->lastVisibleRow())));
        QVERIFY(!lower()->isHidden());
        QVERIFY(!upper()->atTail());
    }

    void test_aCaretOnTheLastRowReturnsToTheTail()
    {
        feed(numbered(200));
        paintSettled();
        mpHost->mCaretEnabled = true;
        upper()->mpCaret->setPosition(rowOf(qsl("Line 3 of some words")), 0);
        paintSettled();
        QVERIFY(!upper()->atTail());
        upper()->mpCaret->setPosition(rowOf(qsl("Line 200 of some words")), 0);
        paintSettled();
        QVERIFY(upper()->atTail());
        QVERIFY(lower()->isHidden());
    }

    void test_theCaretOnARowOfNoHeightIsNotDrawn()
    {
        feed({qsl("| Item | Qty |"), qsl("|------|----:|"), qsl("| sword | 1 |")});
        paintSettled();
        const int delimiter = rowOf(qsl("sword")) - 1;
        QVERIFY(mpConsole->buffer.markdownBlock(delimiter) && mpConsole->buffer.markdownBlock(delimiter)->kind == TMarkdownBlock::Kind::TableDelimiter);
        mpHost->mCaretEnabled = true;
        // A caret the grabs can show, so the one below is not equal for want of a table on screen
        upper()->mpCaret->setPosition(rowOf(qsl("sword")), 3);
        QVERIFY(grabWith(upper(), false) != grabWith(upper(), true));
        upper()->mpCaret->setPosition(delimiter, 0);
        QVERIFY(grabWith(upper(), false) == grabWith(upper(), true));
    }

    void test_aCaretPastTheBufferIsNotDrawn()
    {
        feed(numbered(5));
        paintSettled();
        mpHost->mCaretEnabled = true;
        const int caretLine = rowOf(qsl("Line 5 of some words"));
        upper()->mpCaret->setPosition(caretLine, 3);
        // Lines taken from the top leave text on screen and the caret past the end of the buffer
        QVERIFY(lua(qsl("for i = 1, 3 do moveCursor(0, 0) deleteLine() end")));
        QVERIFY(caretLine >= mpConsole->buffer.lineBuffer.size());
        QVERIFY(!mpConsole->buffer.lineBuffer.join(QString()).isEmpty());
        QVERIFY(grabWith(upper(), false) == grabWith(upper(), true));
    }

    void test_turningCaretModeOffRepaintsTheView()
    {
        feed(numbered(5));
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(rowOf(qsl("Line 3 of some words")), 2);
        paintSettled();
        PaintCounter counter(upper());
        mpHost->setCaretEnabled(false);
        drainDeferredFocusChange();
        QVERIFY2(counter.mPaints > 0, "the caret is left on screen");
    }

    void test_aCaretInATallParagraphStaysInView()
    {
        mudlet::self()->resize(1200, 360);
        settle();
        feed({QString(qsl("a very long paragraph of words ")).repeated(160)});
        paintSettled();
        const int head = mpConsole->buffer.paragraphHead(rowOf(qsl("a very long paragraph")));
        const int last = mpConsole->buffer.paragraphLast(head);
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(head, 0);
        paintSettled();
        QVERIFY2(upper()->mIndex.height(head) > upper()->height(), "the paragraph fits, so it cannot test this");
        for (int row = head; row <= last; ++row) {
            paintSettled();
            const QRect cell = upper()->cellRectInView(row, 0);
            QVERIFY2(!cell.isNull() && upper()->rect().contains(cell), qPrintable(qsl("row %1 of %2 to %3 is not in view").arg(row).arg(head).arg(last)));
            press(upper(), Qt::Key_Down);
        }
    }

    // A row taller than the pane cannot have both ends on screen, so the caret's own line is what comes into view
    void test_aCaretInARowTallerThanThePaneStaysInView()
    {
        mudlet::self()->resize(1200, 360);
        settle();
        QVERIFY(lua(qsl("setWindowWrap('main', 100000)")));
        feed({QString(qsl("one row of words ")).repeated(400)});
        paintSettled();
        const int row = rowOf(qsl("one row of words"));
        QCOMPARE(mpConsole->buffer.paragraphLast(row), row);
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(row, 0);
        paintSettled();
        const auto [top, bottom] = upper()->rowSpan(row);
        QVERIFY2(bottom - top > upper()->height(), "the row fits, so it cannot test this");
        for (const Qt::Key key : {Qt::Key_End, Qt::Key_Home}) {
            press(upper(), key);
            paintSettled();
            const int column = upper()->mpCaret->mCaretColumn;
            const QRect cell = upper()->cellRectInView(row, column);
            QVERIFY2(!cell.isNull() && upper()->rect().contains(cell), qPrintable(qsl("the caret at column %1 is not in view").arg(column)));
        }
    }

    // A table row is as tall as its tallest cell, whatever its first and last characters measure
    void test_aCaretDeepInATallTableCellStaysInView()
    {
        mudlet::self()->resize(1200, 360);
        settle();
        QStringList lines = numbered(60, qsl("Before"));
        lines << qsl("| a | x | b |") << qsl("|---|---|---|") << qsl("| a | %1 | b |").arg(qsl("long words ").repeated(60).trimmed());
        lines << numbered(60);
        feed(lines);
        paintSettled();
        // The buffer wraps the table's row, and the caret goes on its last part
        const int row = rowOf(qsl("long words"));
        const int head = mpConsole->buffer.paragraphHead(row);
        const int column = static_cast<int>(mpConsole->buffer.lineBuffer.at(row).lastIndexOf(qsl("words")));
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(head, 0);
        paintSettled();
        QVERIFY2(upper()->cachedLayout(head) && upper()->cachedLayout(head)->laidOutAsCells(), "the row is not laid out as cells, so this proves nothing");
        // Only the row's first line left on screen, at the bottom
        upper()->scrollToOffset(upper()->rowSpan(head, 0).first - upper()->height() + upper()->style().bodyLineHeight);
        paintSettled();
        QVERIFY2(!upper()->rect().contains(upper()->cellRectInView(row, column)), "the caret's cell is on screen already, so this proves nothing");
        upper()->mpCaret->setPosition(row, column);
        upper()->updateCaret();
        paintSettled();
        const QRect cell = upper()->cellRectInView(row, column);
        QVERIFY2(!cell.isNull() && upper()->rect().contains(cell), "the caret deep in the cell is not in view");
    }

    void test_aMenuOnARowOfNoHeightOpensAtTheRow()
    {
        feed({qsl("| Item | Qty |"), qsl("|------|----:|"), qsl("| sword | 1 |")});
        paintSettled();
        const int delimiter = rowOf(qsl("sword")) - 1;
        mpHost->mCaretEnabled = true;
        upper()->mpCaret->setPosition(delimiter, 0);
        paintSettled();
        const QPoint local = upper()->mapFromGlobal(upper()->caretGlobalPosition());
        const qint64 rowTop = upper()->rowSpan(delimiter).first - upper()->scrollOffset();
        QVERIFY2(qAbs(local.y() - rowTop) <= upper()->style().bodyLineHeight, qPrintable(qsl("the menu opens at %1, the row is at %2").arg(local.y()).arg(rowTop)));
    }

    void test_theMenuKeyOpensTheViewsMenuAndKeepsCaretMode()
    {
        feed(numbered(3));
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(rowOf(qsl("Line 2 of some words")), 0);
        for (QMenu* stale : upper()->findChildren<QMenu*>()) {
            delete stale;
        }
        QTest::keyClick(upper(), Qt::Key_Menu);
        settle();
        QMenu* menu = upper()->findChild<QMenu*>();
        QVERIFY2(menu, "no menu parented on the view");
        QVERIFY(mpHost->caretEnabled());
        menu->close();
        settle();
        QVERIFY(mpHost->caretEnabled());
    }

    void test_theCaretOnTheEmptyLastRowIsNotDrawn()
    {
        feed(numbered(5));
        paintSettled();
        const int lastRow = static_cast<int>(mpConsole->buffer.lineBuffer.size()) - 1;
        QVERIFY(mpConsole->buffer.lineBuffer.at(lastRow).isEmpty());
        mpHost->mCaretEnabled = true;
        upper()->mpCaret->setPosition(lastRow, 0);
        QVERIFY(grabWith(upper(), false) == grabWith(upper(), true));
    }

    void test_caretModeTurnsOn()
    {
        feed(numbered(5));
        mpHost->setCaretEnabled(true);
        settle();
        QVERIFY(mpHost->caretEnabled());
        QCOMPARE(mudlet::self()->focusWidget(), upper());
        QCOMPARE(upper()->mpCaret->mCaretLine, static_cast<int>(mpConsole->buffer.lineBuffer.size()) - 2);
        QCOMPARE(upper()->mpCaret->mCaretColumn, 0);
    }

    void test_theArrowKeysMoveTheCaret()
    {
        feed({qsl("alpha bravo charlie"), qsl("delta echo foxtrot golf")});
        mpHost->setCaretEnabled(true);
        const int alpha = rowOf(qsl("alpha bravo charlie"));
        upper()->mpCaret->setPosition(alpha, 0);
        press(upper(), Qt::Key_Right);
        QCOMPARE(upper()->mpCaret->mCaretColumn, 1);
        press(upper(), Qt::Key_Down);
        QCOMPARE(upper()->mpCaret->mCaretLine, alpha + 1);
        QCOMPARE(upper()->mpCaret->mCaretColumn, 1);
        press(upper(), Qt::Key_End);
        QCOMPARE(upper()->mpCaret->mCaretColumn, static_cast<int>(qsl("delta echo foxtrot golf").size()) - 1);
        press(upper(), Qt::Key_Left, Qt::ControlModifier);
        QCOMPARE(upper()->mpCaret->mCaretColumn, static_cast<int>(qsl("delta echo foxtrot ").size()));
    }

    void test_ctrlHomeAndCtrlEndScrollTheViewAndTheSplit()
    {
        feed(numbered(200));
        mpHost->setCaretEnabled(true);
        paintSettled();
        press(upper(), Qt::Key_Home, Qt::ControlModifier);
        paintSettled();
        QCOMPARE(upper()->mpCaret->mCaretLine, 0);
        QCOMPARE(upper()->firstVisibleRow(), 0);
        QVERIFY(!lower()->isHidden());
        press(upper(), Qt::Key_End, Qt::ControlModifier);
        paintSettled();
        QVERIFY(upper()->atTail());
        QVERIFY(lower()->isHidden());
    }

    void test_pageUpMovesByAViewful()
    {
        feed(numbered(200));
        mpHost->setCaretEnabled(true);
        paintSettled();
        const int start = upper()->mpCaret->mCaretLine;
        const int rows = upper()->pageRows();
        QVERIFY(rows > 1);
        press(upper(), Qt::Key_PageUp);
        QCOMPARE(upper()->mpCaret->mCaretLine, start - rows);
    }

    void test_tabStepsToALinkAndReturnRunsIt()
    {
        feed({qsl("before the link")});
        QVERIFY(lua(qsl("documentCaretLink = ''\n"
                        "echoLink('DOCLINK', [[documentCaretLink = 'ran']], 'the link')\n"
                        "echo('\\n')")));
        feed({qsl("after the link")});
        const int linkRow = rowOf(qsl("DOCLINK"));
        QVERIFY(linkRow >= 0);
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(rowOf(qsl("before the link")), 0);
        press(upper(), Qt::Key_Tab);
        QCOMPARE(upper()->mpCaret->mCaretLine, linkRow);
        press(upper(), Qt::Key_Return);
        QCOMPARE(luaGlobal("documentCaretLink"), qsl("ran"));
    }

    void test_shiftRightSelectsAndCtrlCCopies()
    {
        feed({qsl("alpha bravo charlie")});
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(rowOf(qsl("alpha bravo charlie")), 0);
        QApplication::clipboard()->setText(qsl("nothing was copied"));
        press(upper(), Qt::Key_Right, Qt::ShiftModifier);
        press(upper(), Qt::Key_Right, Qt::ShiftModifier);
        press(upper(), Qt::Key_C, Qt::ControlModifier);
        const QString copied = QApplication::clipboard()->text();
        // Ends the shift selection before an assertion can return early
        press(upper(), Qt::Key_Right);
        QCOMPARE(copied, qsl("alp"));
    }

    void test_aPrintableKeyGoesToTheCommandLine()
    {
        feed(numbered(3));
        mpHost->setCaretEnabled(true);
        mpConsole->mpCommandLine->clear();
        QTest::keyClick(upper(), Qt::Key_X, Qt::NoModifier);
        drainDeferredFocusChange();
        QVERIFY(!mpHost->caretEnabled());
        QVERIFY2(mpConsole->mpCommandLine->toPlainText().contains(qsl("x")), qPrintable(mpConsole->mpCommandLine->toPlainText()));
        QCOMPARE(mudlet::self()->focusWidget(), mpConsole->mpCommandLine);
    }

    void test_theCaretKeyReturnsTheKeyboardToTheCommandLine()
    {
        const Host::CaretShortcut saved = mpHost->mCaretShortcut;
        auto restore = qScopeGuard([&]() {
            mpHost->mCaretShortcut = saved;
        });
        mpHost->mCaretShortcut = Host::CaretShortcut::F6;
        feed(numbered(3));
        mpHost->setCaretEnabled(true);
        QTest::keyClick(upper(), Qt::Key_F6);
        drainDeferredFocusChange();
        QVERIFY(!mpHost->caretEnabled());
        QCOMPARE(mudlet::self()->focusWidget(), mpConsole->mpCommandLine);
    }

    void test_anotherWindowGetsTheKeysWhileCaretModeIsOn()
    {
#if !defined(Q_OS_WINDOWS) && !defined(Q_OS_LINUX)
        QSKIP("only Linux and Windows hold the keyboard in caret mode");
#endif
        feed(numbered(3));
        QVERIFY(activateMainWindow());
        mpHost->setCaretEnabled(true);
        QCOMPARE(QWidget::keyboardGrabber(), upper());
        QWidget other;
        QCOMPARE(typeInto(other), qsl("abc"));
        QVERIFY(QWidget::keyboardGrabber() != upper());
        QVERIFY(mpHost->caretEnabled());
        QVERIFY(activateMainWindow());
        QCOMPARE(QWidget::keyboardGrabber(), upper());
    }

    void test_caretKeysOnADocumentViewEmptiedByDeleteLine()
    {
        feed(numbered(3));
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(rowOf(qsl("Line 3 of some words")), 4);
        QVERIFY(lua(qsl("clearWindow() deleteLine()")));
        settle();
        QVERIFY(mpConsole->buffer.lineBuffer.isEmpty());
        // As on the grid, the keys do nothing on an empty buffer, and the caret left past it is not drawn
        const int line = upper()->mpCaret->mCaretLine;
        for (const Qt::Key key : {Qt::Key_Up, Qt::Key_Down, Qt::Key_Left, Qt::Key_Right, Qt::Key_Home, Qt::Key_End, Qt::Key_PageUp, Qt::Key_PageDown}) {
            press(upper(), key);
            QCOMPARE(upper()->mpCaret->mCaretLine, line);
        }
        QVERIFY(grabWith(upper(), false) == grabWith(upper(), true));
    }

    void test_aSearchHitTakesTheCaret()
    {
        feed({qsl("find the needle here"), qsl("and more after it")});
        const int row = rowOf(qsl("find the needle here"));
        QVERIFY(QMetaObject::invokeMethod(mpConsole, "focusOnSearchResultAndAnnounce", Q_ARG(int, 9), Q_ARG(int, row)));
        settle();
        QVERIFY(mpHost->caretEnabled());
        QCOMPARE(upper()->mpCaret->mCaretLine, row);
        QCOMPARE(upper()->mpCaret->mCaretColumn, 9);
        QCOMPARE(mudlet::self()->focusWidget(), upper());
    }

    void test_closingTheFindBarKeepsCaretMode()
    {
        feed({qsl("find the needle here"), qsl("and more after it")});
        mpConsole->showSearchBar();
        QVERIFY(QMetaObject::invokeMethod(mpConsole, "focusOnSearchResultAndAnnounce", Q_ARG(int, 9), Q_ARG(int, rowOf(qsl("find the needle here")))));
        settle();
        QVERIFY(mpHost->caretEnabled());
        QVERIFY(QMetaObject::invokeMethod(mpConsole, "hideSearchBar"));
        drainDeferredFocusChange();
        QVERIFY(mpHost->caretEnabled());
        QCOMPARE(mudlet::self()->focusWidget(), upper());
    }

    void test_focusLeavingTheViewEndsCaretMode()
    {
        feed(numbered(3));
        mpHost->setCaretEnabled(true);
        settle();
        QFocusEvent focusOut(QEvent::FocusOut, Qt::MouseFocusReason);
        QApplication::sendEvent(upper(), &focusOut);
        drainDeferredFocusChange();
        QVERIFY(!mpHost->caretEnabled());
    }

    void test_leavingCaretModeGivesTheFocusBackToTheCommandLine()
    {
        feed(numbered(3));
        mpHost->setCaretEnabled(true);
        settle();
        QCOMPARE(upper()->focusProxy(), nullptr);
        mpHost->setCaretEnabled(false);
        drainDeferredFocusChange();
        QVERIFY(!mpHost->caretEnabled());
        QCOMPARE(upper()->focusProxy(), mpConsole->mpCommandLine);
    }
};

#include "DocumentCaretTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentCaretTest)

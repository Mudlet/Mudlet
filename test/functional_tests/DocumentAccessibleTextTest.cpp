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

#include <QAccessible>
#include <QApplication>
#include <QFontInfo>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TAccessibleTextEdit.h"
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

class DocumentAccessibleTextTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentAccessibleText");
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

    // Handing the focus to the command line runs on single-shot timers up to 50 ms long
    static void drainDeferredFocusChange() { QTest::qWait(80); }

    static void press(TDocumentView* view, const Qt::Key key, const Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QTest::keyClick(view, key, modifiers);
        settle();
    }

    inline static QList<QAccessible::Event> smEvents;
    inline static QList<QObject*> smEventObjects;

    static void record(QAccessibleEvent* event)
    {
        smEvents.append(event->type());
        smEventObjects.append(event->object());
    }

    static bool startRecording()
    {
        smEvents.clear();
        smEventObjects.clear();
        QAccessible::installUpdateHandler(record);
        QAccessible::setActive(true);
        return QAccessible::isActive();
    }

    static void stopRecording()
    {
        QAccessible::setActive(false);
        QAccessible::installUpdateHandler(nullptr);
    }

    QAccessibleInterface* accessible() const { return QAccessible::queryAccessibleInterface(upper()); }
    QAccessibleTextInterface* text() const { return accessible() ? accessible()->textInterface() : nullptr; }

    int offsetOf(const int line, const int column) const
    {
        int offset = column;
        for (int index = 0; index < line; ++index) {
            offset += static_cast<int>(mpConsole->buffer.lineBuffer.at(index).size()) + 1;
        }
        return offset;
    }

    // Where the view draws a character, on the screen
    QRect screenRectOf(const int row, const int column) const
    {
        const QRect inView = cellInView(upper(), row, column);
        return inView.isNull() ? QRect() : QRect(upper()->mapToGlobal(inView.topLeft()), inView.size());
    }

    static QString attribute(const QString& attributes, const QString& name)
    {
        for (const QString& pair : attributes.split(QChar(';'), Qt::SkipEmptyParts)) {
            if (pair.startsWith(name + QChar(':'))) {
                return pair.mid(name.size() + 1);
            }
        }
        return QString();
    }

    // A heading, a paragraph long enough to wrap, a table and a code block
    void feedDocument()
    {
        feed({qsl("# A Heading Here"),
              qsl("iiii WWWW %1").arg(QString(qsl("words that go on and on ")).repeated(20)),
              qsl("| Item | Qty |"),
              qsl("|------|----:|"),
              qsl("| sword | 1 |"),
              qsl("```"),
              qsl("let x = 1"),
              qsl("```")});
        paintSettled();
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
        // main() installs it in the app
        QAccessible::installFactory(TAccessibleTextEdit::textEditFactory);
    }

    void cleanupTestCase()
    {
        QAccessible::removeFactory(TAccessibleTextEdit::textEditFactory);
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
            mpHost->setCaretEnabled(false);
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

    void test_theDocumentViewHasATextInterface()
    {
        QVERIFY(accessible());
        QVERIFY(text());
        QCOMPARE(accessible()->role(), QAccessible::EditableText);
        QVERIFY(accessible()->state().multiLine);
        QVERIFY(accessible()->state().selectableText);
    }

    void test_theTextIsTheBuffersLines()
    {
        feedDocument();
        QVERIFY(text());
        const QString all = mpConsole->buffer.lineBuffer.join(QChar::LineFeed);
        QCOMPARE(accessible()->text(QAccessible::Value), all);
        QCOMPARE(text()->characterCount(), static_cast<int>(all.size()));
    }

    void test_theCursorRoundTripsThroughAnOffset()
    {
        feedDocument();
        mpHost->setCaretEnabled(true);
        const int row = rowOf(qsl("sword"));
        text()->setCursorPosition(offsetOf(row, 3));
        QCOMPARE(upper()->mpCaret->mCaretLine, row);
        QCOMPARE(upper()->mpCaret->mCaretColumn, 3);
        QCOMPARE(text()->cursorPosition(), offsetOf(row, 3));
    }

    void test_aCaretKeyRaisesATextCursorEvent()
    {
        feedDocument();
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(rowOf(qsl("sword")), 0);
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        auto stop = qScopeGuard([]() {
            stopRecording();
        });
        QTest::keyClick(upper(), Qt::Key_Right);
        bool raised = false;
        for (int index = 0; index < smEvents.size(); ++index) {
            raised = raised || (smEvents.at(index) == QAccessible::TextCaretMoved && smEventObjects.at(index) == upper());
        }
        QVERIFY(raised);
    }

    void test_aCaretSelectionTellsTheScreenReader()
    {
        feedDocument();
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(rowOf(qsl("sword")), 0);
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        auto stop = qScopeGuard([]() {
            stopRecording();
        });
        QTest::keyClick(upper(), Qt::Key_Right, Qt::ShiftModifier);
        QTest::keyClick(upper(), Qt::Key_Right);
        int selected = 0;
        for (int index = 0; index < smEvents.size(); ++index) {
            selected += smEvents.at(index) == QAccessible::TextSelectionChanged && smEventObjects.at(index) == upper() ? 1 : 0;
        }
        QVERIFY2(selected >= 2, "the selection made and ended by the caret was not told");
    }

    void test_characterRectIsWhereTheCharacterIsDrawn()
    {
        feedDocument();
        QVERIFY(text());
        const int heading = rowOf(qsl("A Heading Here"));
        const int paragraph = rowOf(qsl("iiii WWWW"));
        const int sword = rowOf(qsl("sword"));
        // The paragraph's last row, which the view draws below its first line
        const int tail = mpConsole->buffer.paragraphLast(paragraph);
        const int lastColumn = static_cast<int>(mpConsole->buffer.lineBuffer.at(tail).size()) - 3;
        const QList<QPoint> cells = {{2, heading}, {0, paragraph}, {lastColumn, tail}, {static_cast<int>(mpConsole->buffer.lineBuffer.at(sword).indexOf(qsl("sword"))) + 1, sword}};
        for (const QPoint& cell : cells) {
            const QRect expected = screenRectOf(cell.y(), cell.x());
            QVERIFY2(expected.isValid(), qPrintable(qsl("line %1 column %2 is not drawn").arg(cell.y()).arg(cell.x())));
            QCOMPARE(text()->characterRect(offsetOf(cell.y(), cell.x())), expected);
        }
        QVERIFY2(screenRectOf(tail, lastColumn).top() > screenRectOf(paragraph, 0).top(), "the paragraph did not wrap, so its second drawn line was not tried");
        // Prose is in the main window's font, so only a proportional one draws an i narrower than a W
        if (!QFontInfo(upper()->style().prose).fixedPitch()) {
            QVERIFY(text()->characterRect(offsetOf(paragraph, 0)).width() < text()->characterRect(offsetOf(paragraph, 5)).width());
        }
    }

    void test_characterRectIsEmptyOffScreen()
    {
        feed(numbered(200));
        paintSettled();
        QVERIFY(text()->characterRect(offsetOf(rowOf(qsl("Line 1 of some words")), 2)).isNull());
    }

    void test_characterRectIsEmptyForARowOfNoHeight()
    {
        feedDocument();
        const int delimiter = rowOf(qsl("sword")) - 1;
        QVERIFY(mpConsole->buffer.markdownBlock(delimiter) && mpConsole->buffer.markdownBlock(delimiter)->kind == TMarkdownBlock::Kind::TableDelimiter);
        QVERIFY(text()->characterRect(offsetOf(delimiter, 1)).isNull());
    }

    void test_offsetAtPointFindsTheCharacterUnderIt()
    {
        feedDocument();
        const int heading = rowOf(qsl("A Heading Here"));
        const int paragraph = rowOf(qsl("iiii WWWW"));
        const int sword = rowOf(qsl("sword"));
        const int tail = mpConsole->buffer.paragraphLast(paragraph);
        const int lastColumn = static_cast<int>(mpConsole->buffer.lineBuffer.at(tail).size()) - 3;
        const QList<QPoint> cells = {{2, heading}, {6, paragraph}, {lastColumn, tail}, {static_cast<int>(mpConsole->buffer.lineBuffer.at(sword).indexOf(qsl("sword"))) + 1, sword}};
        for (const QPoint& cell : cells) {
            const int offset = offsetOf(cell.y(), cell.x());
            QCOMPARE(text()->offsetAtPoint(text()->characterRect(offset).center()), offset);
        }
    }

    void test_scrollToSubstringBringsAnOffScreenLineIntoView()
    {
        feed(numbered(200));
        paintSettled();
        const int row = rowOf(qsl("Line 3 of some words"));
        QVERIFY(row < upper()->firstVisibleRow());
        text()->scrollToSubstring(offsetOf(row, 0), offsetOf(row, 4));
        paintSettled();
        QVERIFY2(upper()->firstVisibleRow() <= row && upper()->lastVisibleRow() >= row, qPrintable(qsl("%1 to %2").arg(upper()->firstVisibleRow()).arg(upper()->lastVisibleRow())));
    }

    void test_addSelectionSelectsAndRemoveSelectionClears()
    {
        feedDocument();
        const int row = rowOf(qsl("A Heading Here"));
        text()->addSelection(offsetOf(row, 2), offsetOf(row, 9));
        int start = -1;
        int end = -1;
        text()->selection(0, &start, &end);
        QCOMPARE(start, offsetOf(row, 2));
        QCOMPARE(end, offsetOf(row, 9));
        QVERIFY(mpConsole->buffer.buffer.at(row).at(4).isSelected());
        text()->removeSelection(0);
        QVERIFY(!mpConsole->buffer.buffer.at(row).at(4).isSelected());
        QCOMPARE(text()->selectionCount(), 0);
    }

    void test_attributesGiveALinesOwnFont()
    {
        feedDocument();
        int start = 0;
        int end = 0;
        const QString heading = text()->attributes(offsetOf(rowOf(qsl("A Heading Here")), 2), &start, &end);
        const QString paragraph = text()->attributes(offsetOf(rowOf(qsl("iiii WWWW")), 2), &start, &end);
        const QString code = text()->attributes(offsetOf(rowOf(qsl("let x = 1")), 2), &start, &end);
        const auto points = [](const QString& size) {
            return size.chopped(2).toInt();
        };
        QVERIFY2(points(attribute(heading, qsl("font-size"))) > points(attribute(paragraph, qsl("font-size"))), qPrintable(heading + qsl(" / ") + paragraph));
        QVERIFY2(attribute(code, qsl("font-family")).contains(upper()->style().mono.family()), qPrintable(code));
        QVERIFY2(attribute(paragraph, qsl("font-family")).contains(upper()->style().prose.family()), qPrintable(paragraph));
    }

    void test_aLineBoundaryInATableIsTheBuffersRow()
    {
        feedDocument();
        const int row = rowOf(qsl("sword"));
        int start = 0;
        int end = 0;
        const QString line = text()->textAtOffset(offsetOf(row, 2), QAccessible::LineBoundary, &start, &end);
        QCOMPARE(line, mpConsole->buffer.lineBuffer.at(row) + QChar::LineFeed);
        QCOMPARE(start, offsetOf(row, 0));
    }

    // A table too wide for its columns is drawn as sent, and its text reports the display font it is drawn in
    void test_aTableDrawnAsSentReportsTheDisplayFont()
    {
        QStringList header;
        QStringList delimiter;
        QStringList cells;
        for (int column = 1; column <= 60; ++column) {
            header << qsl("H%1").arg(column);
            delimiter << qsl("---");
            cells << qsl("v%1").arg(column);
        }
        feed({qsl("| %1 |").arg(header.join(qsl(" | "))), qsl("|%1|").arg(delimiter.join(QChar('|'))), qsl("| %1 |").arg(cells.join(qsl(" | ")))});
        paintSettled();
        const int head = mpConsole->buffer.paragraphHead(rowOf(qsl("H1")));
        const TParagraphLayout* layout = upper()->cachedLayout(head);
        QVERIFY(layout);
        QVERIFY2(!layout->laidOutAsCells(), "the table fits, so it cannot test this");
        int start = 0;
        int end = 0;
        const QString attributes = text()->attributes(offsetOf(head, 2), &start, &end);
        QVERIFY2(attribute(attributes, qsl("font-family")).contains(upper()->style().mono.family()), qPrintable(attributes));
        QVERIFY2(attribute(attributes, qsl("font-weight")).isEmpty(), qPrintable(attributes));
    }
};

#include "DocumentAccessibleTextTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentAccessibleTextTest)

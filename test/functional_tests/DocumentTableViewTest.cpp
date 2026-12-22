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
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TDocumentPanes.h"
#include "TDocumentTables.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TParagraphLayout.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

class DocumentTableViewTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentTableView");
    QString mpPort;
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentPanes* mpDocument = nullptr;

    // Returns the row the first line went on; hints are the table hints the on sequence carries
    int feed(const QStringList& lines, const QString& hints = QString())
    {
        TBuffer& buffer = mpConsole->buffer;
        const int first = static_cast<int>(buffer.lineBuffer.size()) - 1;
        const int before = static_cast<int>(buffer.lineBuffer.size());
        const QString on = hints.isEmpty() ? qsl("\x1b]67;1\x1b\\") : qsl("\x1b]67;1;%1\x1b\\").arg(hints);
        QByteArray data = (on + lines.join(QChar::LineFeed) + qsl("\n\x1b]67;0\x1b\\")).toUtf8();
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

    // Where a buffer cell is drawn in a view, the paragraph laid out first
    QPoint pointOf(TDocumentView* view, const int row, const int column) const
    {
        view->repaint();
        const int head = mpConsole->buffer.paragraphHead(row);
        const TParagraphLayout* layout = view->cachedLayout(head);
        if (!layout) {
            return QPoint(-1, -1);
        }
        const QRectF cell = layout->cellRect(row - head, column);
        return QPointF(cell.center().x(), cell.center().y() + view->mIndex.top(head) - view->mOffset).toPoint();
    }

    void drag(TDocumentView* view, const QPoint& from, const QPoint& to)
    {
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, from);
        QTest::mouseMove(view, to);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, to);
        settle();
    }

    static void send(TDocumentView* view, const QEvent::Type type, const Qt::MouseButton button, const Qt::MouseButtons buttons, const QPoint& pos)
    {
        QMouseEvent event(type, QPointF(pos), view->mapToGlobal(QPointF(pos)), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(view, &event);
    }

    // As a platform delivers one: the second press arrives as a double-click event
    static void doubleClick(TDocumentView* view, const QPoint& pos)
    {
        send(view, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, pos);
        send(view, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pos);
        send(view, QEvent::MouseButtonDblClick, Qt::LeftButton, Qt::LeftButton, pos);
        send(view, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pos);
    }

    QString copied(TDocumentView* view)
    {
        QApplication::clipboard()->clear();
        view->copySelection();
        return QApplication::clipboard()->text();
    }

    // The profile's own connection notice ends Markdown, so a test that keeps a table open waits for it first
    bool connected() const
    {
        return QTest::qWaitFor(
                [&]() {
                    return mpConsole->buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("Open connection made"));
                },
                5000);
    }

    static QStringList table()
    {
        return {qsl("| Item | Qty | Notes |"),
                qsl("|:-----|----:|:-----:|"),
                qsl("| sword | 1 | sharp and rather long words that go on |"),
                qsl("| shield | 12 | **dented** |"),
                qsl("| Item | 3 | |")};
    }

    // The header of the last table in the buffer, -1 for none
    int lastHeader() const
    {
        const TBuffer& buffer = mpConsole->buffer;
        for (int row = static_cast<int>(buffer.lineBuffer.size()) - 1; row >= 0; --row) {
            const TMarkdownBlock* block = buffer.markdownBlock(row);
            if (block && block->kind == TMarkdownBlock::Kind::TableHeader && !buffer.wrapsFromPreviousLine(row)) {
                return row;
            }
        }
        return -1;
    }

    int nextHead(const int head) const { return mpConsole->buffer.paragraphLast(head) + 1; }

    // The buffer column of a cell's first character, on a row the buffer did not wrap
    int cellStart(const int head, const int cell) const { return mpConsole->buffer.markdownBlock(head)->cells.at(cell).start + mpConsole->buffer.markdownHeadIndent(head); }

    int xOf(const int row, const int column) const { return pointOf(upper(), row, column).x(); }

    // Where a cell's text ends, which lines up down a right-aligned column
    qreal rightOf(const int head, const int cell) const
    {
        const TMarkdownCell& span = mpConsole->buffer.markdownBlock(head)->cells.at(cell);
        return upper()->cachedLayout(head)->cellRect(0, cellStart(head, cell) + span.length - 1).right();
    }

    // Sends text inside OSC 67 with no end to it, so a table's rows are held until the hold runs out
    void feedOpen(const QString& text)
    {
        QByteArray data = (qsl("\x1b]67;1\x1b\\") + text).toUtf8();
        mpHost->mTelnet.loopbackTest(data);
    }

    void feedRaw(const QString& text)
    {
        QByteArray data = text.toUtf8();
        mpHost->mTelnet.loopbackTest(data);
    }

    // The head of the last row holding this text, waited for up to 3 seconds; -1 if none came
    int rowContaining(const QString& text) const
    {
        const TBuffer& buffer = mpConsole->buffer;
        int found = -1;
        QTest::qWaitFor(
                [&]() {
                    for (int row = static_cast<int>(buffer.lineBuffer.size()) - 1; row >= 0; --row) {
                        if (buffer.lineBuffer.at(row).contains(text)) {
                            found = buffer.paragraphHead(row);
                            return true;
                        }
                    }
                    return false;
                },
                3000);
        return found;
    }

    void paintSettled() const
    {
        settle();
        upper()->repaint();
        settle();
        upper()->repaint();
    }

    bool lua(const QString& script) { return mpHost->getLuaInterpreter()->compileAndExecuteScript(script); }

    qreal rowTop(const int head) const { return upper()->mIndex.top(head) - upper()->mOffset; }
    int rowHeight(const int head) const { return upper()->mIndex.height(head); }

    // Where the line between a column and the one before it is drawn: a cell's padding before its text, which starts
    // at the cell's left edge in a column aligned left
    qreal columnEdge(const int head, const int cell) const { return upper()->cachedLayout(head)->cellRect(0, cellStart(head, cell)).left() - upper()->style().tableCellPadding; }

    static QRgb pixelAt(const QImage& image, const qreal x, const qreal y)
    {
        const qreal ratio = image.devicePixelRatio();
        return QColor(image.pixel(qRound(x * ratio), qRound(y * ratio))).rgb();
    }

    // The share of a row's pixels in this colour
    qreal shareOf(const QImage& image, const int head, const QColor& colour) const
    {
        const qreal ratio = image.devicePixelRatio();
        const int top = qRound(rowTop(head) * ratio);
        const int bottom = qRound((rowTop(head) + rowHeight(head)) * ratio);
        int count = 0;
        int all = 0;
        for (int y = std::max(0, top); y < std::min(bottom, image.height()); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                ++all;
                count += QColor(image.pixel(x, y)).rgb() == colour.rgb() ? 1 : 0;
            }
        }
        return all ? static_cast<qreal>(count) / all : 0;
    }

    static QStringList simpleTable(const QString& stem) { return {qsl("| %1 | b |").arg(stem), qsl("|---|---|"), qsl("| sword | 1 |"), qsl("| shield | 2 |"), qsl("| bow | 3 |")}; }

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
        // Its empty welcome line would end a table a test keeps open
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
        TestProfile::removeProfileDirectory(mpHostname);
    }

    void test_aTableIsDrawnAsAGrid()
    {
        QVERIFY(connected());
        feed(table());
        const int header = lastHeader();
        QVERIFY(header >= 0);
        const int delimiter = nextHead(header);
        const int sword = nextHead(delimiter);
        const int shield = nextHead(sword);
        const int last = nextHead(shield);
        paintSettled();
        quint32 serial = 0;
        for (const int head : {header, sword, shield, last}) {
            const TParagraphLayout* layout = upper()->cachedLayout(head);
            QVERIFY2(layout, qPrintable(qsl("row %1 was not laid out").arg(head)));
            QVERIFY(layout->tableSerial() != 0);
            QVERIFY2(!layout->displayText().contains(QChar(0x2502)), qPrintable(layout->displayText()));
            serial = serial ? serial : layout->tableSerial();
            QCOMPARE(layout->tableSerial(), serial);
        }
        QCOMPARE(upper()->mIndex.height(delimiter), 0);
        QVERIFY(qAbs(rightOf(shield, 1) - rightOf(last, 1)) <= 1);
        const QImage image = upper()->grab().toImage();
        const int lineY = static_cast<int>(upper()->mIndex.top(header) - upper()->mOffset + upper()->mIndex.height(header) - 1);
        const qreal ratio = image.devicePixelRatio();
        QCOMPARE(QColor(image.pixel(qRound((upper()->style().sideMargin + 10) * ratio), qRound(lineY * ratio))).rgb(), upper()->style().tableHeaderLine.rgb());
    }

    void test_aNarrowerWindowWrapsTheCells()
    {
        QVERIFY(connected());
        const QString notes = qsl("a note that runs on for quite a while so that a narrower window has to wrap it onto more lines than one");
        feed({qsl("| Item | Notes |"), qsl("|---|---|"), qsl("| sword | %1 |").arg(notes), qsl("| shield | short |")});
        const int header = lastHeader();
        QVERIFY(header >= 0);
        const int sword = nextHead(nextHead(header));
        paintSettled();
        const int wide = upper()->mIndex.height(sword);
        QCOMPARE(upper()->mTables.measuredCount(), 1);
        mudlet::self()->resize(700, 800);
        settle();
        QTest::qWait(50);
        paintSettled();
        QVERIFY2(upper()->mIndex.height(sword) > wide, qPrintable(qsl("%1 high at %2 wide, %3 before").arg(upper()->mIndex.height(sword)).arg(upper()->width()).arg(wide)));
        mudlet::self()->resize(1200, 800);
        settle();
        QTest::qWait(50);
        paintSettled();
        QCOMPARE(upper()->mIndex.height(sword), wide);
        QCOMPARE(upper()->mTables.measuredCount(), 1);
    }

    void test_aViewTooNarrowShowsTheRowsAsSent()
    {
        QVERIFY(connected());
        QStringList header;
        QStringList delimiter;
        QStringList cells;
        for (int column = 1; column <= 30; ++column) {
            header << qsl("c%1").arg(column);
            delimiter << qsl("---");
            cells << qsl("cell %1 x").arg(column);
        }
        feed({qsl("| %1 |").arg(header.join(qsl(" | "))), qsl("| %1 |").arg(delimiter.join(qsl(" | "))), qsl("| %1 |").arg(cells.join(qsl(" | ")))});
        const int top = lastHeader();
        QVERIFY(top >= 0);
        const int line = nextHead(top);
        const int row = nextHead(line);
        paintSettled();
        for (const int head : {top, row}) {
            QVERIFY(upper()->cachedLayout(head));
            QVERIFY(upper()->cachedLayout(head)->displayText().contains(QChar(0x2502)));
        }
        QVERIFY(upper()->mIndex.height(line) > 0);
    }

    // At the top of a cleared window an empty header and the delimiter are estimated at no height, and drawn as sent they
    // have one: they are laid out, not passed over
    void test_aTableAsSentAtTheTopKeepsItsEmptyHeader()
    {
        QVERIFY(connected());
        QVERIFY(lua(qsl("clearWindow()")));
        QStringList header;
        QStringList delimiter;
        QStringList cells;
        for (int column = 1; column <= 30; ++column) {
            header << QString();
            delimiter << qsl("---");
            cells << qsl("cell %1 x").arg(column);
        }
        feed({qsl("| %1 |").arg(header.join(qsl(" | "))), qsl("| %1 |").arg(delimiter.join(qsl(" | "))), qsl("| %1 |").arg(cells.join(qsl(" | ")))});
        const int row = rowContaining(qsl("cell 1 x"));
        QVERIFY(row > 1);
        const TBuffer& buffer = mpConsole->buffer;
        const int line = buffer.paragraphHead(row - 1);
        const int top = buffer.paragraphHead(line - 1);
        QVERIFY2(buffer.markdownBlock(top) && buffer.markdownBlock(top)->emptyTableHeader(), "the header is not an empty one");
        upper()->scrollToOffset(0);
        paintSettled();
        QVERIFY(upper()->cachedLayout(row));
        QVERIFY2(!upper()->cachedLayout(row)->laidOutAsCells(), "the table fits, so it cannot test this");
        QVERIFY2(upper()->cachedLayout(top), "the empty header was passed over");
        QVERIFY(upper()->mIndex.height(top) > 0);
        QVERIFY(upper()->mIndex.height(line) > 0);
    }

    // Nothing but an empty header and the delimiter in a cleared window gives the whole document no height until laid out
    void test_aTableOfOnlyAnEmptyHeaderAsSentIsDrawn()
    {
        QVERIFY(connected());
        QVERIFY(lua(qsl("clearWindow()")));
        QStringList header;
        QStringList delimiter;
        for (int column = 1; column <= 64; ++column) {
            header << QString();
            delimiter << qsl("---");
        }
        feed({qsl("| %1 |").arg(header.join(qsl(" | "))), qsl("| %1 |").arg(delimiter.join(qsl(" | ")))});
        const TBuffer& buffer = mpConsole->buffer;
        const int line = buffer.paragraphHead(rowContaining(qsl("─┼─")));
        QVERIFY(line > 0);
        const int top = buffer.paragraphHead(line - 1);
        QVERIFY2(buffer.markdownBlock(top) && buffer.markdownBlock(top)->emptyTableHeader(), "the header is not an empty one");
        upper()->scrollToOffset(0);
        paintSettled();
        QVERIFY2(upper()->cachedLayout(top), "the empty header was passed over");
        QVERIFY2(!upper()->cachedLayout(top)->laidOutAsCells(), "the table fits, so it cannot test this");
        QVERIFY(upper()->mIndex.height(top) > 0);
        QVERIFY(upper()->mIndex.height(line) > 0);
    }

    void test_rowsThatArriveLaterJoinTheTable()
    {
        QVERIFY(connected());
        feedOpen(qsl("| Item | Qty | Notes |\n|:-----|----:|:-----:|\n| sword | 1 | sharp |\n"));
        const int sword = rowContaining(qsl("sword"));
        QVERIFY2(sword > 0, "the held rows never came");
        paintSettled();
        const int before = xOf(sword, cellStart(sword, 1));
        QVERIFY(before > 0);
        feedRaw(qsl("| a much longer first cell than any before | 2 | x |\n\x1b]67;0\x1b\\"));
        const int later = rowContaining(qsl("a much longer"));
        QVERIFY(later > sword);
        QVERIFY(mpConsole->buffer.markdownBlock(later));
        paintSettled();
        const int after = xOf(sword, cellStart(sword, 1));
        QVERIFY2(after > before, qPrintable(qsl("the second cell starts at %1, %2 before").arg(after).arg(before)));
        QVERIFY(qAbs(xOf(later, cellStart(later, 1)) - after) <= 1);
    }

    void test_onlyTheRowsOnScreenAreLaidOut()
    {
        QVERIFY(connected());
        QStringList lines{qsl("| Name | Value |"), qsl("|---|---|")};
        for (int row = 0; row < 400; ++row) {
            lines << qsl("| r%1 | v%1 |").arg(row);
        }
        feed(lines);
        paintSettled();
        QVERIFY2(upper()->mLaidOutCount < 150, qPrintable(QString::number(upper()->mLaidOutCount)));
        QCOMPARE(upper()->mTables.measuredCount(), 1);
    }

    void test_aDragAcrossCellsCopiesTheBuffersText()
    {
        QVERIFY(connected());
        feed(table());
        const int sword = nextHead(nextHead(lastHeader()));
        paintSettled();
        const int from = cellStart(sword, 0);
        const int to = cellStart(sword, 1);
        drag(upper(), pointOf(upper(), sword, from), pointOf(upper(), sword, to));
        const QString text = copied(upper());
        QCOMPARE(text, mpConsole->buffer.lineBuffer.at(sword).mid(from, to - from + 1));
        QVERIFY(text.contains(QChar(0x2502)));
    }

    void test_aRightToLeftCharacterIsAsWideAsItsGlyph()
    {
        QVERIFY(connected());
        const QString hebrew = qsl("\u05e9\u05dc\u05d5\u05dd");
        feed({qsl("| %1 | b |").arg(hebrew), qsl("|---|---|"), qsl("| x | y |"), QString(), qsl("%1 %1").arg(hebrew)});
        const int header = lastHeader();
        QVERIFY(header >= 0);
        const int paragraph = rowContaining(qsl("%1 %1").arg(hebrew));
        QVERIFY(paragraph > header);
        paintSettled();
        for (const auto& [head, column] : {std::pair{header, cellStart(header, 0) + 1}, std::pair{paragraph, 1}}) {
            const TParagraphLayout* layout = upper()->cachedLayout(head);
            QVERIFY(layout);
            const QRectF rect = layout->cellRect(0, column);
            QVERIFY2(rect.width() > 2, qPrintable(qsl("row %1 column %2: %3 wide").arg(head).arg(column).arg(rect.width())));
        }
    }

    void test_aLinkInACellIsClicked()
    {
        QVERIFY(connected());
        feed({qsl("| Go | Where |"), qsl("|---|---|"), qsl("| [look](send:look) | here |")});
        const int row = nextHead(nextHead(lastHeader()));
        const int column = cellStart(row, 0);
        const int link = mpConsole->buffer.getLinkIndexAt(row, column);
        QVERIFY(link > 0);
        paintSettled();
        const QPoint onLink = pointOf(upper(), row, column + 1);
        send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::NoButton, onLink);
        settle();
        QCOMPARE(upper()->cursor().shape(), Qt::PointingHandCursor);
        QVERIFY(!mpConsole->buffer.isLinkVisited(link));
        send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, onLink);
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, onLink);
        settle();
        QVERIFY(mpConsole->buffer.isLinkVisited(link));
    }

    void test_timestampsMoveTheTableOver()
    {
        QVERIFY(connected());
        feed(table());
        const int sword = nextHead(nextHead(lastHeader()));
        paintSettled();
        const qreal without = upper()->cachedLayout(sword)->cellRect(0, cellStart(sword, 0)).left();
        QVERIFY(lua(qsl("enableTimeStamps()")));
        paintSettled();
        QVERIFY(upper()->cachedLayout(sword));
        QVERIFY(qAbs(upper()->cachedLayout(sword)->cellRect(0, cellStart(sword, 0)).left() - (without + upper()->style().timeStampWidth)) <= 1);
    }

    void test_aTrimKeepsTheTablesColumns()
    {
        QVERIFY(connected());
        TBuffer& buffer = mpConsole->buffer;
        buffer.setBufferSize(320, 30);
        QStringList lines{qsl("| Name | Value |"), qsl("|---|---|")};
        for (int row = 0; row < 300; ++row) {
            lines << qsl("| r%1 | v%1 |").arg(row);
        }
        feed(lines);
        paintSettled();
        QVERIFY(mpConsole->scrollUp(100));
        paintSettled();
        const int top = nextHead(upper()->firstVisibleRow());
        const QString text = buffer.lineBuffer.at(top);
        QVERIFY2(text.startsWith(QLatin1Char('r')), qPrintable(text));
        const qint64 y = upper()->mIndex.top(top) - upper()->mOffset;
        const int second = xOf(top, cellStart(top, 1));
        const int measured = upper()->mTables.measuredCount();
        const qint64 trimmed = buffer.linesTrimmedTotal();
        feed(numbered(100, qsl("Flood")));
        paintSettled();
        QVERIFY2(buffer.linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        const int now = static_cast<int>(buffer.lineBuffer.indexOf(text));
        QVERIFY(now >= 0);
        QCOMPARE(upper()->mIndex.top(now) - upper()->mOffset, y);
        QCOMPARE(xOf(now, cellStart(now, 1)), second);
        QCOMPARE(upper()->mTables.measuredCount(), measured);
    }

    void test_aRowAScriptRewritesLeavesTheTableAroundIt()
    {
        QVERIFY(connected());
        feed(table());
        const int sword = nextHead(nextHead(lastHeader()));
        const int shield = nextHead(sword);
        const int last = nextHead(shield);
        paintSettled();
        QVERIFY(lua(qsl("moveCursor(0, %1) selectString('shield', 1) replace('buckler')").arg(shield)));
        paintSettled();
        QVERIFY(upper()->cachedLayout(shield));
        QCOMPARE(upper()->cachedLayout(shield)->tableSerial(), 0u);
        QVERIFY(upper()->cachedLayout(sword) && upper()->cachedLayout(last));
        QVERIFY(upper()->cachedLayout(sword)->tableSerial() != 0);
        QCOMPARE(upper()->cachedLayout(last)->tableSerial(), upper()->cachedLayout(sword)->tableSerial());
        QVERIFY(qAbs(rightOf(sword, 1) - rightOf(last, 1)) <= 1);
    }

    void test_aDeletedRowLeavesNoGap()
    {
        QVERIFY(connected());
        feed(table());
        const int sword = nextHead(nextHead(lastHeader()));
        const int shield = nextHead(sword);
        paintSettled();
        QVERIFY(lua(qsl("moveCursor(0, %1) deleteLine()").arg(shield)));
        paintSettled();
        const TBuffer& buffer = mpConsole->buffer;
        for (int head = upper()->firstVisibleRow(); head >= 0 && head <= upper()->lastVisibleRow(); head = buffer.paragraphLast(head) + 1) {
            QVERIFY2(upper()->cachedLayout(head) && upper()->cachedLayout(head)->matches(buffer, head), qPrintable(qsl("row %1").arg(head)));
        }
        const int last = nextHead(sword);
        QVERIFY(buffer.lineBuffer.at(last).startsWith(qsl("Item")));
        QCOMPARE(upper()->mIndex.top(last), upper()->mIndex.top(sword) + upper()->mIndex.height(sword));
    }

    void test_theDelimiterRowCanBeScrolledToAndSelectedAcross()
    {
        QVERIFY(connected());
        feed(numbered(60));
        feed(table());
        const int header = lastHeader();
        const int delimiter = nextHead(header);
        const int sword = nextHead(delimiter);
        paintSettled();
        drag(upper(), pointOf(upper(), header, 0), pointOf(upper(), sword, 0));
        const QStringList copiedLines = copied(upper()).split(QChar::LineFeed);
        QCOMPARE(copiedLines.size(), 3);
        QCOMPARE(copiedLines.at(1), mpConsole->buffer.lineBuffer.at(delimiter));
        upper()->clearSelection();
        feed(numbered(200));
        mpConsole->scrollTo(delimiter);
        paintSettled();
        QVERIFY2(upper()->lastVisibleRow() == header, qPrintable(qsl("rows %1 to %2 shown, the header is %3").arg(upper()->firstVisibleRow()).arg(upper()->lastVisibleRow()).arg(header)));
        mpConsole->scrollTo(delimiter + 1);
        paintSettled();
        QVERIFY(upper()->lastVisibleRow() >= header);
        QVERIFY(upper()->lastVisibleRow() <= delimiter);
    }
    // As a gag does in every packet
    void test_aDeletedLineDoesNotMeasureTheTableAgain()
    {
        QVERIFY(connected());
        feed(table());
        feed({qsl("a line under the table")});
        paintSettled();
        const int sword = nextHead(nextHead(lastHeader()));
        QVERIFY(upper()->cachedLayout(sword) && upper()->cachedLayout(sword)->tableSerial() != 0);
        const int measured = upper()->mTables.measuredCount();
        const int under = static_cast<int>(mpConsole->buffer.lineBuffer.lastIndexOf(qsl("a line under the table")));
        QVERIFY(under >= 0);
        QVERIFY(lua(qsl("moveCursor(0, %1) deleteLine()").arg(under)));
        QCOMPARE(mpConsole->buffer.lineBuffer.lastIndexOf(qsl("a line under the table")), -1);
        paintSettled();
        QVERIFY(upper()->cachedLayout(sword) && upper()->cachedLayout(sword)->tableSerial() != 0);
        QCOMPARE(upper()->mTables.measuredCount(), measured);
    }

    void test_hoveringALinkThatTurnsBoldKeepsItsRow()
    {
        QVERIFY(connected());
        feed({qsl("| ID | Name |"), qsl("|---|---|"), qsl("| \x1b]8;;send:look?config={\"style\":{\"hover\":{\"bold\":true}}}\x1b\\Wolves\x1b]8;;\x1b\\ | Solo Boss |"), qsl("| 3 | x |")});
        paintSettled();
        TBuffer& buffer = mpConsole->buffer;
        const int row = static_cast<int>(buffer.lineBuffer.lastIndexOf(QRegularExpression(qsl(".*Wolves.*Solo.*"))));
        QVERIFY(row >= 0);
        const int column = static_cast<int>(buffer.lineBuffer.at(row).indexOf(qsl("Wolves")));
        QVERIFY(upper()->cachedLayout(row));
        const int height = upper()->cachedLayout(row)->height();
        QTest::mouseMove(upper(), pointOf(upper(), row, column + 2));
        paintSettled();
        QVERIFY2(buffer.buffer.at(row).at(column).isBold(), "the hover never took");
        QVERIFY(upper()->cachedLayout(row));
        QCOMPARE(upper()->cachedLayout(row)->height(), height);
    }

    void test_stripesShadeEverySecondRow()
    {
        QVERIFY(connected());
        feed(simpleTable(qsl("SpecStripes")), qsl("stripes=rows"));
        const int sword = nextHead(nextHead(lastHeader()));
        const int shield = nextHead(sword);
        const int bow = nextHead(shield);
        paintSettled();
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        const qreal x = columnEdge(sword, 0) + 2;
        QCOMPARE(pixelAt(image, x, rowTop(shield) + 1), style.tableBand.rgb());
        QCOMPARE(pixelAt(image, x, rowTop(sword) + 1), style.background.rgb());
        QCOMPARE(pixelAt(image, x, rowTop(bow) + 1), style.background.rgb());
    }

    // On the default colours the band is lighter than the panel code has on the page
    void test_aCodeSpanOnAStripedRowStandsOffTheBand()
    {
        QVERIFY(connected());
        feed({qsl("| SpecStripedCode | b |"), qsl("|---|---|"), qsl("| `sword` | 1 |"), qsl("| `shield` | 2 |")}, qsl("stripes=rows"));
        const int sword = nextHead(nextHead(lastHeader()));
        const int shield = nextHead(sword);
        paintSettled();
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        QVERIFY(style.bandCodePanel != style.tableBand && style.bandCodePanel != style.codePanel);
        QVERIFY(shareOf(image, shield, style.bandCodePanel) > 0.0);
        QCOMPARE(shareOf(image, shield, style.codePanel), 0.0);
        QVERIFY(shareOf(image, sword, style.codePanel) > 0.0);
    }

    void test_columnLinesAreDrawnBetweenColumns()
    {
        QVERIFY(connected());
        feed(simpleTable(qsl("SpecColumnLines")), qsl("grid=cols"));
        const int sword = nextHead(nextHead(lastHeader()));
        paintSettled();
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        QCOMPARE(pixelAt(image, columnEdge(sword, 1), rowTop(sword) + 1), style.tableLine.rgb());
        QCOMPARE(pixelAt(image, columnEdge(sword, 0) + 2, rowTop(sword) + rowHeight(sword) - 1), style.background.rgb());
    }

    void test_gridNoneDrawsNoLines()
    {
        QVERIFY(connected());
        feed(simpleTable(qsl("SpecNoLines")), qsl("grid=none"));
        const int header = lastHeader();
        const int sword = nextHead(nextHead(header));
        paintSettled();
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        const qreal x = columnEdge(sword, 0) + 2;
        QCOMPARE(pixelAt(image, x, rowTop(header) + rowHeight(header) - 1), style.background.rgb());
        QCOMPARE(pixelAt(image, x, rowTop(sword) + rowHeight(sword) - 1), style.background.rgb());
        QCOMPARE(pixelAt(image, columnEdge(sword, 1), rowTop(sword) + 1), style.background.rgb());
    }

    void test_gridAllDrawsABox()
    {
        QVERIFY(connected());
        feed(simpleTable(qsl("SpecBox")), qsl("grid=all"));
        const int header = lastHeader();
        const int sword = nextHead(nextHead(header));
        paintSettled();
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        const qreal left = columnEdge(sword, 0);
        QCOMPARE(pixelAt(image, left, rowTop(sword) + 1), style.tableLine.rgb());
        QCOMPARE(pixelAt(image, left + 10, rowTop(header)), style.tableLine.rgb());
        QCOMPARE(pixelAt(image, columnEdge(sword, 1), rowTop(sword) + 1), style.tableLine.rgb());
        // Along the row's top padding, past its last cell's text, the only thing drawn is the box's right edge
        const qreal ratio = image.devicePixelRatio();
        const int y = qRound((rowTop(sword) + 1) * ratio);
        int right = image.width() - 1;
        while (right > 0 && QColor(image.pixel(right, y)).rgb() == style.background.rgb()) {
            --right;
        }
        QVERIFY2(right / ratio > rightOf(sword, 1), qPrintable(qsl("the last line drawn is at %1, the text ends at %2").arg(right / ratio).arg(rightOf(sword, 1))));
        QCOMPARE(QColor(image.pixel(right, y)).rgb(), style.tableLine.rgb());
    }

    void test_rowHeadersAreBold()
    {
        QVERIFY(connected());
        feed(simpleTable(qsl("SpecBoldRows")), qsl("rowheaders=1"));
        const int bold = nextHead(nextHead(lastHeader()));
        feed(simpleTable(qsl("SpecPlainRows")));
        const int plain = nextHead(nextHead(lastHeader()));
        QVERIFY(plain > bold);
        paintSettled();
        const QImage image = upper()->grab().toImage();
        QCOMPARE(rowHeight(bold), rowHeight(plain));
        const qreal ratio = image.devicePixelRatio();
        const auto crop = [&](const int head, const qreal left, const qreal width) {
            return image.copy(QRect(qRound(left * ratio), qRound(rowTop(head) * ratio), qRound(width * ratio), qRound((rowHeight(head) - 1) * ratio)));
        };
        const qreal firstWidth = columnEdge(plain, 1) - columnEdge(plain, 0);
        QVERIFY2(crop(bold, columnEdge(bold, 0), firstWidth) != crop(plain, columnEdge(plain, 0), firstWidth), "the row header was drawn as plain text");
        QVERIFY2(crop(bold, columnEdge(bold, 1), 30) == crop(plain, columnEdge(plain, 1), 30), "the second cell was drawn differently");
    }

    void test_anEmptyHeaderTakesNoRoom()
    {
        QVERIFY(connected());
        feed({qsl("| | |"), qsl("|:--|--:|"), qsl("| Strength | 18 |"), qsl("| Wisdom | 9 |")});
        const int header = lastHeader();
        QVERIFY(header >= 0);
        const int strength = nextHead(nextHead(header));
        paintSettled();
        QVERIFY(upper()->cachedLayout(strength) && upper()->cachedLayout(strength)->tableSerial() != 0);
        QCOMPARE(rowHeight(header), 0);
        QCOMPARE(upper()->mIndex.top(strength), upper()->mIndex.top(header));
    }

    void test_anEmptyHeaderCanBeScrolledToAndSelectedAcross()
    {
        QVERIFY(connected());
        feed(numbered(60));
        feed({qsl("| | |"), qsl("|---|---|"), qsl("| sword | 1 |")});
        const int header = lastHeader();
        const int above = header - 1;
        const int delimiter = nextHead(header);
        const int sword = nextHead(delimiter);
        paintSettled();
        drag(upper(), pointOf(upper(), above, 0), pointOf(upper(), sword, 0));
        const QStringList copiedLines = copied(upper()).split(QChar::LineFeed);
        QCOMPARE(copiedLines.size(), 4);
        QCOMPARE(copiedLines.at(1), mpConsole->buffer.lineBuffer.at(header));
        upper()->clearSelection();
        feed(numbered(200));
        mpConsole->scrollTo(header);
        paintSettled();
        QVERIFY2(upper()->lastVisibleRow() >= above && upper()->lastVisibleRow() <= header,
                 qPrintable(qsl("rows %1 to %2 shown, the header is %3").arg(upper()->firstVisibleRow()).arg(upper()->lastVisibleRow()).arg(header)));
        mpConsole->scrollTo(delimiter + 1);
        paintSettled();
        QVERIFY(upper()->lastVisibleRow() >= above);
        QVERIFY(upper()->lastVisibleRow() <= delimiter + 1);
    }

    void test_aTrimKeepsTheBands()
    {
        QVERIFY(connected());
        TBuffer& buffer = mpConsole->buffer;
        // An odd batch, so a band worked out from a row's place in the buffer would move
        buffer.setBufferSize(320, 31);
        QStringList lines{qsl("| Name | Value |"), qsl("|---|---|")};
        for (int row = 0; row < 300; ++row) {
            lines << qsl("| r%1 | v%1 |").arg(row);
        }
        feed(lines, qsl("stripes=rows"));
        paintSettled();
        QVERIFY(mpConsole->scrollUp(100));
        paintSettled();
        const int top = nextHead(upper()->firstVisibleRow());
        const int second = nextHead(top);
        const QString topText = buffer.lineBuffer.at(top);
        const QString secondText = buffer.lineBuffer.at(second);
        QVERIFY2(topText.startsWith(QLatin1Char('r')) && secondText.startsWith(QLatin1Char('r')), qPrintable(topText));
        const QImage before = upper()->grab().toImage();
        const QRgb topShade = pixelAt(before, columnEdge(top, 0) + 2, rowTop(top) + 1);
        const QRgb secondShade = pixelAt(before, columnEdge(second, 0) + 2, rowTop(second) + 1);
        QVERIFY2(topShade != secondShade, "neighbouring rows share a shade, so this proves nothing");
        const qint64 trimmed = buffer.linesTrimmedTotal();
        feed(numbered(100, qsl("Flood")));
        paintSettled();
        QVERIFY2(buffer.linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        QVERIFY2((buffer.linesTrimmedTotal() - trimmed) % 2 == 1, "an even trim cannot move a band");
        const int nowTop = static_cast<int>(buffer.lineBuffer.indexOf(topText));
        const int nowSecond = static_cast<int>(buffer.lineBuffer.indexOf(secondText));
        QVERIFY(nowTop >= 0 && nowSecond > nowTop);
        const QImage after = upper()->grab().toImage();
        QCOMPARE(pixelAt(after, columnEdge(nowTop, 0) + 2, rowTop(nowTop) + 1), topShade);
        QCOMPARE(pixelAt(after, columnEdge(nowSecond, 0) + 2, rowTop(nowSecond) + 1), secondShade);
    }

    void test_aTableDrawnAsSentIgnoresItsHints()
    {
        QVERIFY(connected());
        QString header = qsl("|");
        QString delimiter = qsl("|");
        QStringList cells;
        for (int column = 1; column <= 30; ++column) {
            header.append(qsl(" |"));
            delimiter.append(qsl("---|"));
            cells << qsl("cell %1 x").arg(column);
        }
        const QString row = qsl("| %1 |").arg(cells.join(qsl(" | ")));
        feed({header, delimiter, row, row}, qsl("grid=all:stripes=rows"));
        const int top = lastHeader();
        QVERIFY(top >= 0);
        const int line = nextHead(top);
        const int second = nextHead(nextHead(line));
        paintSettled();
        QVERIFY(upper()->cachedLayout(second));
        QVERIFY2(upper()->cachedLayout(second)->displayText().contains(QChar(0x2502)), "the table was not drawn as sent, so this proves nothing");
        QVERIFY2(rowHeight(top) >= upper()->style().monoLineSpacing, qPrintable(qsl("the empty header is %1 high").arg(rowHeight(top))));
        QVERIFY(rowHeight(line) > 0);
        const QImage image = upper()->grab().toImage();
        QVERIFY(shareOf(image, second, upper()->style().tableBand) < 0.05);
        QVERIFY(shareOf(image, second, upper()->style().tableLine) < 0.05);
    }
};

#include "DocumentTableViewTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentTableViewTest)

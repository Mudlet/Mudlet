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
};

#include "DocumentTableViewTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentTableViewTest)

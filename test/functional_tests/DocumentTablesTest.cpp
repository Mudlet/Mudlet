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
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TDocumentStyle.h"
#include "TDocumentTables.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TMarkdown.h"
#include "TParagraphLayout.h"
#include "TTableColumns.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

class DocumentTablesTest : public QObject
{
    Q_OBJECT

private:
    using Align = TMarkdownBlock::Align;

    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentTables");
    QString mpPort;
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentStyle mStyle;

    // Sends text as the game would, inside OSC 67 unless asMarkdown is false, and returns the buffer row its first
    // line went on
    int feed(const QString& text, const bool asMarkdown = true)
    {
        TBuffer& buffer = mpConsole->buffer;
        if (!buffer.lineBuffer.constLast().isEmpty()) {
            QByteArray newline("\n");
            mpHost->mTelnet.loopbackTest(newline);
        }
        const int first = static_cast<int>(buffer.lineBuffer.size()) - 1;
        const QString on = asMarkdown ? qsl("\x1b]67;1\x1b\\") : QString();
        const QString off = asMarkdown ? qsl("\x1b]67;0\x1b\\") : QString();
        QByteArray data = (on + text + off).toUtf8();
        mpHost->mTelnet.loopbackTest(data);
        QTest::qWaitFor(
                [&]() {
                    return static_cast<int>(buffer.lineBuffer.size()) - 1 > first;
                },
                2000);
        return first;
    }

    // Feeds a table of a header and three rows and returns the header's row
    int feedTable()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int first = feed(qsl("| Item | Qty | Notes |\n"
                                   "|:-----|----:|:-----:|\n"
                                   "| sword | 1 | sharp and rather long words that go on |\n"
                                   "| shield | 12 | **dented** |\n"
                                   "| Item | 3 | |\n"));
        QTest::qWaitFor(
                [&]() {
                    return static_cast<int>(buffer.lineBuffer.size()) - 1 >= first + 5;
                },
                3000);
        for (int row = first; row < static_cast<int>(buffer.lineBuffer.size()); ++row) {
            const TMarkdownBlock* block = buffer.markdownBlock(row);
            if (block && block->kind == TMarkdownBlock::Kind::TableHeader && !buffer.wrapsFromPreviousLine(row)) {
                return row;
            }
        }
        return -1;
    }

    int nextHead(const int head) const { return mpConsole->buffer.paragraphLast(head) + 1; }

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

    int headerAbove(int row) const
    {
        const TBuffer& buffer = mpConsole->buffer;
        while (row > 0 && !(buffer.markdownBlock(row) && buffer.markdownBlock(row)->kind == TMarkdownBlock::Kind::TableHeader)) {
            --row;
        }
        return row;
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

    qint64 lineIdOf(const int row) const { return row + mpConsole->buffer.linesTrimmedTotal(); }

    const TTableColumns* columnsAt(TDocumentTables& tables, const int head, const int textWidth = 2000) const { return tables.columnsFor(mpConsole->buffer, head, lineIdOf(head), mStyle, textWidth); }

    QList<int> widest(const QList<int>& heads) const
    {
        QList<int> widths;
        for (const int head : heads) {
            const QList<int> natural = TParagraphLayout::naturalCellWidths(mpConsole->buffer, head, mStyle);
            for (int column = 0; column < natural.size(); ++column) {
                if (column >= widths.size()) {
                    widths.append(natural.at(column));
                } else {
                    widths[column] = std::max(widths.at(column), natural.at(column));
                }
            }
        }
        return widths;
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
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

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
        mStyle = TDocumentStyle::make(mpHost->getDisplayFont(), QApplication::font(), QColorConstants::White, QColorConstants::Black);
    }

    void cleanup()
    {
        mpHost = nullptr;
        mpConsole = nullptr;
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mpHostname);
    }

    void test_aColumnIsAsWideAsItsWidestCell()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        const int sword = nextHead(nextHead(header));
        const int shield = nextHead(sword);
        const int last = nextHead(shield);
        TDocumentTables tables;
        const TTableColumns* columns = columnsAt(tables, header);
        QVERIFY(columns);
        QCOMPARE(columns->widths, widest({header, sword, shield, last}));
    }

    void test_everyLineOfATableSharesItsColumns()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TDocumentTables tables;
        const TTableColumns* first = columnsAt(tables, header);
        QVERIFY(first);
        const quint32 serial = first->serial;
        const QList<int> widths = first->widths;
        QVERIFY(serial != 0);
        for (int head = nextHead(header), lines = 0; lines < 4; head = nextHead(head), ++lines) {
            const TTableColumns* columns = columnsAt(tables, head);
            QVERIFY2(columns, qPrintable(qsl("line %1 of the table").arg(lines + 1)));
            QCOMPARE(columns->serial, serial);
            QCOMPARE(columns->widths, widths);
        }
        QCOMPARE(tables.measuredCount(), 1);
    }

    void test_theAlignmentsAreTheHeaders()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TDocumentTables tables;
        const TTableColumns* columns = columnsAt(tables, nextHead(nextHead(header)));
        QVERIFY(columns);
        QCOMPARE(columns->align, QList<Align>({Align::Left, Align::Right, Align::Center}));
    }

    void test_aLineThatIsNotInATableHasNoColumns()
    {
        const int before = feed(qsl("words before the table\n"));
        QVERIFY(feedTable() >= 0);
        TDocumentTables tables;
        QVERIFY(!columnsAt(tables, before));
    }

    void test_aNarrowViewSharesOutTheWideColumn()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        const int sword = nextHead(nextHead(header));
        const QList<int> natural = widest({header, sword, nextHead(sword), nextHead(nextHead(sword))});
        const int padding = 2 * mStyle.tableCellPadding * 3;
        const int textWidth = natural.at(0) + natural.at(1) + natural.at(2) + padding - 40;
        TDocumentTables tables;
        const TTableColumns* columns = columnsAt(tables, header, textWidth);
        QVERIFY(columns);
        QCOMPARE(columns->widths.size(), 3);
        QCOMPARE(columns->widths.at(0), natural.at(0));
        QCOMPARE(columns->widths.at(1), natural.at(1));
        QVERIFY(columns->widths.at(2) < natural.at(2));
        QVERIFY(columns->widths.at(0) + columns->widths.at(1) + columns->widths.at(2) + padding <= textWidth);
    }

    void test_aViewTooNarrowLeavesNoWidths()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TDocumentTables tables;
        const TTableColumns* columns = columnsAt(tables, header, 60);
        QVERIFY(columns);
        QVERIFY(columns->widths.isEmpty());
        QVERIFY(columns->serial != 0);
    }

    void test_aNewWidthRefitsWithoutMeasuringAgain()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TDocumentTables tables;
        const quint32 wide = columnsAt(tables, header, 2000)->serial;
        const quint32 narrow = columnsAt(tables, header, 200)->serial;
        QVERIFY(wide != narrow);
        QCOMPARE(tables.measuredCount(), 1);
    }

    void test_aRowThatArrivesLaterWidensItsColumn()
    {
        QVERIFY(connected());
        feedOpen(qsl("| Item | Qty | Notes |\n|:-----|----:|:-----:|\n| sword | 1 | sharp |\n"));
        const int sword = rowContaining(qsl("sword"));
        QVERIFY2(sword > 0, "the held rows never came");
        TDocumentTables tables;
        const TTableColumns* before = columnsAt(tables, sword);
        QVERIFY(before);
        const int width = before->widths.at(0);
        const quint32 serial = before->serial;
        feedRaw(qsl("| a much longer first cell than any before | 2 | x |\n\x1b]67;0\x1b\\"));
        const int later = rowContaining(qsl("a much longer"));
        QVERIFY(later > sword);
        const TTableColumns* after = columnsAt(tables, later);
        QVERIFY(after);
        QVERIFY2(after->widths.at(0) > width, qPrintable(qsl("%1 wide, %2 before").arg(after->widths.at(0)).arg(width)));
        QVERIFY(after->serial != serial);
        QCOMPARE(tables.measuredCount(), 1);
    }

    void test_aRecolouredRowCanWidenItsColumn()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        const int sword = nextHead(nextHead(header));
        TDocumentTables tables;
        const int width = columnsAt(tables, header)->widths.at(0);
        QCOMPARE(width, TParagraphLayout::naturalCellWidths(mpConsole->buffer, sword, mStyle).at(0));
        QVERIFY(lua(qsl("moveCursor(0, %1) selectString('sword', 1) setBold(true) resetFormat()").arg(sword)));
        QVERIFY(mpConsole->buffer.markdownBlock(sword));
        tables.rowsChanged(mpConsole->buffer, sword, sword, mStyle);
        const TTableColumns* columns = columnsAt(tables, header);
        QVERIFY2(columns->widths.at(0) > width, qPrintable(qsl("%1 wide, %2 before").arg(columns->widths.at(0)).arg(width)));
        QCOMPARE(columns->widths.at(0), TParagraphLayout::naturalCellWidths(mpConsole->buffer, sword, mStyle).at(0));
        QCOMPARE(tables.measuredCount(), 1);
    }

    void test_untaggedRowsDoNotEndTheTable()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        const int sword = nextHead(nextHead(header));
        const int shield = nextHead(sword);
        const int last = nextHead(shield);
        QVERIFY(lua(qsl("moveCursor(0, %1) selectString('shield', 1) replace('buckler')").arg(shield)));
        QVERIFY(!mpConsole->buffer.markdownBlock(shield));
        TDocumentTables tables;
        const TTableColumns* columns = columnsAt(tables, last);
        QVERIFY(columns);
        QCOMPARE(columns->align, QList<Align>({Align::Left, Align::Right, Align::Center}));
        QCOMPARE(columns->widths, widest({header, sword, last}));
        QVERIFY(!columnsAt(tables, shield));
    }

    void test_aTableWithoutItsHeaderIsLeftAligned()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        QVERIFY(lua(qsl("moveCursor(0, %1) deleteLine()").arg(header)));
        const int sword = rowContaining(qsl("sword"));
        QVERIFY(sword >= 0);
        TDocumentTables tables;
        const TTableColumns* columns = columnsAt(tables, sword);
        QVERIFY(columns);
        QVERIFY(columns->align.isEmpty());
        QCOMPARE(columns->widths.size(), 3);
    }

    void test_twoTablesKeepTheirOwnColumns()
    {
        const int first = feedTable();
        QVERIFY(first >= 0);
        feed(qsl("between the tables\n"));
        feed(qsl("| A | B |\n|---|---|\n| a longer cell here | 2 |\n"));
        const int delimiter = mpConsole->buffer.paragraphHead(rowContaining(qsl("a longer cell here")) - 1);
        const int secondHeader = mpConsole->buffer.paragraphHead(delimiter - 1);
        QCOMPARE(mpConsole->buffer.markdownBlock(secondHeader)->kind, TMarkdownBlock::Kind::TableHeader);
        TDocumentTables tables;
        const quint32 serial = columnsAt(tables, first)->serial;
        const TTableColumns* other = columnsAt(tables, secondHeader);
        QVERIFY(other);
        QVERIFY(other->serial != serial);
        QCOMPARE(other->widths.size(), 2);
        QCOMPARE(columnsAt(tables, first)->widths.size(), 3);
        QCOMPARE(tables.measuredCount(), 2);
    }

    void test_theMeasureStopsAtItsBound()
    {
        QString text = qsl("| Name |\n|---|\n");
        for (int row = 0; row < TDocumentTables::csmRowsEachWay + 100; ++row) {
            text.append(qsl("| r%1 |\n").arg(row));
        }
        text.append(qsl("| a very much wider first cell than the rest |\n"));
        feed(text);
        const int last = rowContaining(qsl("a very much wider"));
        QVERIFY(last > TDocumentTables::csmRowsEachWay);
        const int header = headerAbove(last);
        QVERIFY(last - header > TDocumentTables::csmRowsEachWay);
        const int wide = TParagraphLayout::naturalCellWidths(mpConsole->buffer, last, mStyle).at(0);
        TDocumentTables tables;
        QVERIFY(columnsAt(tables, header)->widths.at(0) < wide);
        QCOMPARE(columnsAt(tables, last)->widths.at(0), wide);
        QCOMPARE(tables.measuredCount(), 1);
    }

    void test_trimmedTablesAreForgotten()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        const int last = nextHead(nextHead(nextHead(nextHead(header))));
        TDocumentTables tables;
        QVERIFY(columnsAt(tables, header));
        tables.trimmedTo(mpConsole->buffer, lineIdOf(last) + 1);
        QVERIFY(columnsAt(tables, header));
        QCOMPARE(tables.measuredCount(), 2);
    }
    void test_aTableTrimmedPastItsMeasuredRowsKeepsItsColumns()
    {
        QString text = qsl("| Name |\n|--:|\n");
        for (int row = 0; row < TDocumentTables::csmRowsEachWay + 100; ++row) {
            text.append(qsl("| r%1 |\n").arg(row));
        }
        feed(text);
        const int last = rowContaining(qsl("r%1").arg(TDocumentTables::csmRowsEachWay + 99));
        const int header = headerAbove(last);
        QVERIFY(header >= 0);
        TDocumentTables tables;
        QCOMPARE(columnsAt(tables, header)->align.value(0), TMarkdownBlock::Align::Right);
        const qint64 headerId = lineIdOf(header);
        TBuffer& buffer = mpConsole->buffer;
        buffer.setBufferSize(static_cast<int>(buffer.lineBuffer.size()), header + TDocumentTables::csmRowsEachWay + 50);
        feed(qsl("SpecTrimmed\n"), false);
        QVERIFY(buffer.linesTrimmedTotal() > headerId + TDocumentTables::csmRowsEachWay);
        tables.trimmedTo(buffer, buffer.linesTrimmedTotal());
        const int later = rowContaining(qsl("r%1").arg(TDocumentTables::csmRowsEachWay + 99));
        QVERIFY(later >= 0);
        QCOMPARE(columnsAt(tables, later)->align.value(0), TMarkdownBlock::Align::Right);
        QCOMPARE(tables.measuredCount(), 1);
    }

    void test_rowsBetweenTheMeasuredAndALaterOneAreTakenIn()
    {
        QVERIFY(connected());
        feedOpen(qsl("| Item | Qty | Notes |\n|:-----|----:|:-----:|\n| sword | 1 | sharp |\n"));
        const int sword = rowContaining(qsl("sword"));
        QVERIFY2(sword > 0, "the held rows never came");
        TDocumentTables tables;
        QVERIFY(columnsAt(tables, sword));
        feedRaw(qsl("| a much longer first cell than any before | 2 | x |\n| b | 3 | y |\n| c | 4 | z |\n\x1b]67;0\x1b\\"));
        const int last = rowContaining(qsl("z"));
        QVERIFY(last > sword);
        const int wide = rowContaining(qsl("a much longer"));
        QVERIFY(columnsAt(tables, last));
        const TTableColumns* columns = columnsAt(tables, sword);
        QCOMPARE(columns->widths.at(0), TParagraphLayout::naturalCellWidths(mpConsole->buffer, wide, mStyle).at(0));
        QCOMPARE(tables.measuredCount(), 1);
    }

    void test_rowsRenumberedKeepTheWidthsWithoutMeasuring()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        const int sword = nextHead(nextHead(header));
        TDocumentTables tables;
        const QList<int> widths = columnsAt(tables, sword)->widths;
        tables.linesRenumbered();
        const TTableColumns* columns = columnsAt(tables, nextHead(sword));
        QVERIFY(columns);
        QCOMPARE(columns->widths, widths);
        QCOMPARE(tables.measuredCount(), 1);
    }

    void test_aHeaderTakenInLateRealignsTheRows()
    {
        QString text = qsl("| N |\n|--:|\n");
        const int count = TDocumentTables::csmRowsEachWay + 100;
        for (int row = 0; row < count; ++row) {
            text.append(qsl("| r%1 |\n").arg(row));
        }
        feed(text);
        const int last = rowContaining(qsl("r%1").arg(count - 1));
        const int header = headerAbove(last);
        QVERIFY(last - header > TDocumentTables::csmRowsEachWay);
        TDocumentTables tables;
        const TTableColumns* columns = columnsAt(tables, last);
        QVERIFY(columns->align.isEmpty());
        const quint32 before = columns->serial;
        columns = columnsAt(tables, header);
        QCOMPARE(columns->align, QList<Align>({Align::Right}));
        QVERIFY(columns->serial != before);
        QCOMPARE(tables.measuredCount(), 1);
    }

    void test_aRenumberedTableTakesInRowsItHadNotSeen()
    {
        feed(qsl("a line above the table\n"), false);
        QString text = qsl("| Name |\n|---|\n");
        // The delimiter and these rows are as far as measuring from the header reaches
        for (int row = 1; row < TDocumentTables::csmRowsEachWay; ++row) {
            text.append(qsl("| r%1 |\n").arg(row));
        }
        text.append(qsl("| a very much wider first cell than the rest |\n| s |\n"));
        feed(text);
        TBuffer& buffer = mpConsole->buffer;
        const int wide = rowContaining(qsl("a very much wider"));
        const int header = headerAbove(wide);
        QCOMPARE(wide - header, TDocumentTables::csmRowsEachWay + 1);
        const int wideWidth = TParagraphLayout::naturalCellWidths(buffer, wide, mStyle).at(0);
        TDocumentTables tables;
        QVERIFY(columnsAt(tables, header)->widths.at(0) < wideWidth);
        const int above = static_cast<int>(buffer.lineBuffer.lastIndexOf(qsl("a line above the table")));
        QVERIFY(above >= 0);
        QVERIFY(lua(qsl("moveCursor(0, %1) deleteLine()").arg(above)));
        QCOMPARE(buffer.lineBuffer.lastIndexOf(qsl("a line above the table")), -1);
        tables.linesRenumbered();
        QVERIFY(buffer.lineBuffer.at(wide - 1).contains(qsl("a very much wider")));
        QCOMPARE(columnsAt(tables, wide - 1)->widths.at(0), wideWidth);
        QCOMPARE(tables.measuredCount(), 1);
    }

    void test_theTablesHintsComeFromItsMessage()
    {
        QVERIFY(connected());
        feedRaw(qsl("\x1b]67;1;grid=cols:stripes=rows\x1b\\| SpecHintedHead | b |\n|---|---|\n| SpecHintedRow | 2 |\n\x1b]67;0\x1b\\"));
        feedRaw(qsl("\x1b]67;1\x1b\\| SpecPlainHead | b |\n|---|---|\n| SpecPlainRow | 2 |\n\x1b]67;0\x1b\\"));
        const int hinted = rowContaining(qsl("SpecHintedRow"));
        const int plain = rowContaining(qsl("SpecPlainRow"));
        QVERIFY2(hinted > 0 && plain > hinted, "the tables never came");
        TDocumentTables tables;
        const TTableColumns* columns = columnsAt(tables, hinted);
        QCOMPARE(columns->hints.grid, TMarkdownTableHints::Grid::Cols);
        QCOMPARE(columns->hints.stripes, TMarkdownTableHints::Stripes::Rows);
        QVERIFY(!columns->hints.rowHeaders);
        QVERIFY(columnsAt(tables, plain)->hints == TMarkdownTableHints());
    }

    void test_anEmptyHeaderIsRecorded()
    {
        feed(qsl("| | |\n|---|---|\n| SpecUnderEmptyHead | 1 |\n"));
        feed(qsl("| a | |\n|---|---|\n| SpecUnderHalfHead | 1 |\n"));
        const int empty = rowContaining(qsl("SpecUnderEmptyHead"));
        const int half = rowContaining(qsl("SpecUnderHalfHead"));
        QVERIFY2(empty > 0 && half > empty, "the tables never came");
        TDocumentTables tables;
        QVERIFY(columnsAt(tables, headerAbove(empty))->headerEmpty);
        QVERIFY(!columnsAt(tables, headerAbove(half))->headerEmpty);
    }

    void test_rowHeadersAreMeasuredBold()
    {
        QVERIFY(connected());
        const QString table = qsl("| Name | v |\n|---|---|\n| SpecMeasuredBoldWidestCell | %1 |\n\x1b]67;0\x1b\\");
        feedRaw(qsl("\x1b]67;1;rowheaders=1\x1b\\") + table.arg(qsl("SpecBoldTable")));
        const int bold = rowContaining(qsl("SpecBoldTable"));
        feedRaw(qsl("\x1b]67;1\x1b\\") + table.arg(qsl("SpecPlainTable")));
        const int plain = rowContaining(qsl("SpecPlainTable"));
        QVERIFY2(bold > 0 && plain > bold, "the tables never came");
        TDocumentTables tables;
        const int boldWidth = columnsAt(tables, bold)->widths.at(0);
        const int plainWidth = columnsAt(tables, plain)->widths.at(0);
        QVERIFY2(boldWidth > plainWidth, qPrintable(qsl("bold %1, plain %2").arg(boldWidth).arg(plainWidth)));
        QFont boldProse = mStyle.prose;
        boldProse.setBold(true);
        const int advance = static_cast<int>(std::ceil(QFontMetricsF(boldProse).horizontalAdvance(qsl("SpecMeasuredBoldWidestCell"))));
        QVERIFY2(qAbs(boldWidth - advance) <= 1, qPrintable(qsl("measured %1, the bold advance is %2").arg(boldWidth).arg(advance)));
    }
};

#include "DocumentTablesTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentTablesTest)

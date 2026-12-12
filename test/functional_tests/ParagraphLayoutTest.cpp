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
#include <QFontDatabase>
#include <QFontInfo>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <algorithm>
#include <cmath>
#include <optional>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TDocumentStyle.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TMarkdown.h"
#include "TParagraphLayout.h"
#include "TTableColumns.h"
#include "TTableRowLayout.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

class ParagraphLayoutTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-ParagraphLayout");
    QString mpPort;
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentStyle mStyle;

    qreal columnWidth() const { return mStyle.columnWidth; }

    // As the page draws, in a main window font of fixed width: that font for prose too. The generic "monospace" can
    // resolve to a proportional face, and a fixed-pitch family may have no Latin letters, so both are checked
    static std::optional<TDocumentStyle> pageStyle()
    {
        auto usable = [](const QFont& font) {
            return QFontInfo(font).fixedPitch() && QFontDatabase::writingSystems(QFontInfo(font).family()).contains(QFontDatabase::Latin);
        };
        QFont display = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        if (!usable(display)) {
            const QStringList families = QFontDatabase::families(QFontDatabase::Latin);
            const auto found = std::find_if(families.cbegin(), families.cend(), [&](const QString& family) {
                return QFontDatabase::isFixedPitch(family) && !QFontDatabase::isPrivateFamily(family) && usable(QFont(family));
            });
            if (found == families.cend()) {
                return std::nullopt;
            }
            display = QFont(*found);
        }
        display.setPointSize(14);
        return TDocumentStyle::make(display, display, QColorConstants::White, QColorConstants::Black);
    }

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

    QImage paint(const TParagraphLayout& layout, const int head, const int width) const
    {
        QImage image(width, layout.height(), QImage::Format_RGB32);
        image.fill(mStyle.background);
        QPainter painter(&image);
        layout.draw(painter, QPointF(0, 0), mpConsole->buffer, head, 1.0, 1.0, QPoint(-1, -1), {});
        return image;
    }

    QImage paintWithCaret(const TParagraphLayout& layout, const int head, const int width, const QPoint& caret) const
    {
        QImage image(width, layout.height(), QImage::Format_RGB32);
        image.fill(mStyle.background);
        QPainter painter(&image);
        layout.draw(painter, QPointF(0, 0), mpConsole->buffer, head, 1.0, 1.0, caret, {});
        return image;
    }

    static int pixelsOf(const QImage& image, const QRect& area, const QColor& colour)
    {
        int count = 0;
        const QRect inside = area.intersected(image.rect());
        for (int y = inside.top(); y <= inside.bottom(); ++y) {
            for (int x = inside.left(); x <= inside.right(); ++x) {
                count += QColor(image.pixel(x, y)).rgb() == colour.rgb() ? 1 : 0;
            }
        }
        return count;
    }

    static QString sixtyCharacters() { return qsl("The quick brown fox jumps over the lazy dog and then sits down"); }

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

    static TTableColumns columnsOf(const QList<int>& widths, const QList<TMarkdownBlock::Align>& align = {TMarkdownBlock::Align::Left, TMarkdownBlock::Align::Right, TMarkdownBlock::Align::Center})
    {
        TTableColumns columns;
        columns.serial = 7;
        columns.widths = widths;
        columns.align = align;
        return columns;
    }

    // Where a column's text starts, for columns of these widths
    qreal columnLeft(const QList<int>& widths, const int column) const
    {
        qreal left = mStyle.sideMargin + mStyle.tableCellPadding;
        for (int earlier = 0; earlier < column; ++earlier) {
            left += widths.at(earlier) + 2 * mStyle.tableCellPadding;
        }
        return left;
    }

    // The buffer column of a cell's first character, on a row the buffer did not wrap
    int cellStart(const int head, const int cell) const { return mpConsole->buffer.markdownBlock(head)->cells.at(cell).start + mpConsole->buffer.markdownHeadIndent(head); }

    QImage paintIn(const TDocumentStyle& style, const TParagraphLayout& layout, const int head, const int width) const
    {
        QImage image(width, layout.height(), QImage::Format_RGB32);
        image.fill(style.background);
        QPainter painter(&image);
        layout.draw(painter, QPointF(0, 0), mpConsole->buffer, head, 1.0, 1.0, QPoint(-1, -1), {});
        return image;
    }

    // The smallest rectangle holding every pixel of the area that is not the background; null when there is none
    static QRect inkBounds(const QImage& image, const QRect& area, const QColor& background)
    {
        QRect bounds;
        const QRect within = area.intersected(image.rect());
        for (int y = within.top(); y <= within.bottom(); ++y) {
            for (int x = within.left(); x <= within.right(); ++x) {
                if (QColor(image.pixel(x, y)).rgb() != background.rgb()) {
                    bounds = bounds.united(QRect(x, y, 1, 1));
                }
            }
        }
        return bounds;
    }

    // For a failure on another platform's fonts to be read from the log
    static QString described(const TDocumentStyle& page)
    {
        return qsl("font %1, column %2, margin %3, box %4").arg(QFontInfo(page.prose).family()).arg(page.columnWidth).arg(page.sideMargin).arg(page.taskBoxSize);
    }

    static int ink(const QImage& image, const QRect& area, const QColor& background)
    {
        int count = 0;
        for (int y = area.top(); y <= area.bottom(); ++y) {
            for (int x = area.left(); x <= area.right(); ++x) {
                count += QColor(image.pixel(x, y)).rgb() != background.rgb() ? 1 : 0;
            }
        }
        return count;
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
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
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

    void test_aHeadingIsDrawnWithoutItsMarker()
    {
        const int head = feed(qsl("# Title\n"));
        const TMarkdownBlock* block = mpConsole->buffer.markdownBlock(head);
        QVERIFY(block);
        QCOMPARE(block->kind, TMarkdownBlock::Kind::Heading);
        const TParagraphLayout heading(mpConsole->buffer, head, mStyle, 800, false);
        QCOMPARE(heading.displayText(), qsl("Title"));
        const int plain = feed(qsl("plain words\n"));
        const TParagraphLayout paragraph(mpConsole->buffer, plain, mStyle, 800, false);
        QCOMPARE(paragraph.displayText(), qsl("plain words"));
        QVERIFY(heading.height() > paragraph.height());
    }

    void test_aHeadingLeavesSpaceAboveIt()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("## Title\n"));
        const TParagraphLayout heading(buffer, head, mStyle, 800, false);
        QVERIFY(mStyle.headingSpaceAbove > 0);
        QCOMPARE(heading.cellRect(0, static_cast<int>(buffer.lineBuffer.at(head).indexOf(qsl("Title")))).top(), static_cast<qreal>(mStyle.headingSpaceAbove));
        QVERIFY2(heading.height() >= mStyle.headingSpaceAbove + QFontMetrics(mStyle.heading(2)).height(), qPrintable(QString::number(heading.height())));
        QCOMPARE(ink(paint(heading, head, 800), QRect(0, 0, 800, mStyle.headingSpaceAbove), mStyle.background), 0);
        const int estimate = TParagraphLayout::estimatedHeight(buffer, head, mStyle, 800);
        QVERIFY2(qAbs(estimate - heading.height()) <= 2, qPrintable(qsl("estimated %1, laid out %2").arg(estimate).arg(heading.height())));
    }

    void test_eachLevelOfHeadingIsDrawnAtItsOwnSize()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int first = feed(qsl("# One\n## Two\n### Three\n#### Four\n##### Five\n###### Six\n"));
        qreal before = 0;
        for (int level = 1; level <= 6; ++level) {
            const int head = first + level - 1;
            QCOMPARE(static_cast<int>(buffer.markdownBlock(head)->level), level);
            const TParagraphLayout heading(buffer, head, mStyle, 800, false);
            const qreal size = heading.mLayout.font().pointSizeF();
            QCOMPARE(size, mStyle.heading(level).pointSizeF());
            QVERIFY2(level == 1 || size < before, qPrintable(qsl("level %1 is no smaller than the one before").arg(level)));
            before = size;
            const int estimate = TParagraphLayout::estimatedHeight(buffer, head, mStyle, 800);
            QVERIFY2(qAbs(estimate - heading.height()) <= 2, qPrintable(qsl("level %1: estimated %2, laid out %3").arg(level).arg(estimate).arg(heading.height())));
        }
    }

    void test_theSixthLevelIsQuietUnlessTheGameColouredIt()
    {
        TBuffer& buffer = mpConsole->buffer;
        const TDocumentStyle style = TDocumentStyle::make(mpHost->getDisplayFont(), QApplication::font(), mpHost->mFgColor, mpHost->mBgColor);
        QVERIFY(style.headingMuted.rgb() != style.foreground.rgb());
        const int head = feed(qsl("###### quiet \x1b[31mloud\x1b[0m\n##### fifth\n"));
        const QString& text = buffer.lineBuffer.at(head);
        const int loud = static_cast<int>(text.indexOf(qsl("loud")));
        const QColor sent = buffer.buffer.at(head).at(loud).foreground();
        QVERIFY2(sent.rgb() != style.foreground.rgb(), "the heading was not coloured, so nothing here was tested");
        const TParagraphLayout heading(buffer, head, style, 800, false);
        QCOMPARE(heading.displayText(), qsl("quiet loud"));
        const auto formatAt = [](const TParagraphLayout& layout, const int position) {
            for (const QTextLayout::FormatRange& run : layout.mLayout.formats()) {
                if (position >= run.start && position < run.start + run.length) {
                    return run.format;
                }
            }
            return QTextCharFormat();
        };
        QCOMPARE(formatAt(heading, 0).foreground().color().rgb(), style.headingMuted.rgb());
        const QTextCharFormat coloured = formatAt(heading, static_cast<int>(heading.displayText().indexOf(qsl("loud"))));
        QCOMPARE(coloured.foreground().color().rgb(), sent.rgb());
        QVERIFY2(!coloured.hasProperty(QTextFormat::FontPointSize), "the coloured run has a size of its own");
        QCOMPARE(heading.mLayout.font().pointSizeF(), style.heading(6).pointSizeF());
        const TParagraphLayout fifth(buffer, head + 1, style, 800, false);
        QCOMPARE(formatAt(fifth, 0).foreground().color().rgb(), style.foreground.rgb());
    }

    // The quiet colour is chosen to be read on the page, not on whatever the game put behind the text
    void test_theSixthLevelIsNotQuietOnABackgroundTheGameSent()
    {
        TBuffer& buffer = mpConsole->buffer;
        const TDocumentStyle style = TDocumentStyle::make(mpHost->getDisplayFont(), QApplication::font(), mpHost->mFgColor, mpHost->mBgColor);
        QVERIFY(style.headingMuted.rgb() != style.foreground.rgb());
        const int head = feed(qsl("###### \x1b[48;2;128;128;128mon grey\x1b[0m plain\n"));
        const QString& text = buffer.lineBuffer.at(head);
        const TChar& onGrey = buffer.buffer.at(head).at(static_cast<int>(text.indexOf(qsl("on grey"))));
        QVERIFY2(onGrey.background().rgb() != style.background.rgb() && onGrey.foreground().rgb() == style.foreground.rgb(), "the heading has no background of the game's, so nothing here was tested");
        const TParagraphLayout heading(buffer, head, style, 800, false);
        QCOMPARE(heading.displayText(), qsl("on grey plain"));
        const auto foregroundAt = [&heading](const int position) {
            for (const QTextLayout::FormatRange& run : heading.mLayout.formats()) {
                if (position >= run.start && position < run.start + run.length) {
                    return run.format.foreground().color().rgb();
                }
            }
            return QRgb(0);
        };
        QCOMPARE(foregroundAt(0), style.foreground.rgb());
        QCOMPARE(foregroundAt(static_cast<int>(heading.displayText().indexOf(qsl("plain")))), style.headingMuted.rgb());
    }

    void test_aCodeSpanHasRoomEitherSideOfItsText()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int pad = mStyle.codeSpanPadding;
        QVERIFY(pad >= 2);
        const int starts = feed(qsl("> `look north` and\n"));
        {
            const TParagraphLayout layout(buffer, starts, mStyle, 800, false);
            const QImage image = paint(layout, starts, 800);
            const QRectF cell = layout.cellRect(0, static_cast<int>(buffer.lineBuffer.at(starts).indexOf(qsl("look"))));
            const int x = static_cast<int>(std::floor(cell.left()));
            const int y = static_cast<int>(cell.center().y());
            QCOMPARE(QColor(image.pixel(x - 1, y)).rgb(), mStyle.codePanel.rgb());
            QCOMPARE(QColor(image.pixel(x - pad - 2, y)).rgb(), mStyle.background.rgb());
        }
        const int ends = feed(qsl("> go `look north`\n"));
        {
            const TParagraphLayout layout(buffer, ends, mStyle, 800, false);
            const QImage image = paint(layout, ends, 800);
            const QRectF cell = layout.cellRect(0, static_cast<int>(buffer.lineBuffer.at(ends).indexOf(qsl("north"))) + 4);
            const int x = static_cast<int>(std::ceil(cell.right()));
            const int y = static_cast<int>(cell.center().y());
            QCOMPARE(QColor(image.pixel(x, y)).rgb(), mStyle.codePanel.rgb());
            QCOMPARE(QColor(image.pixel(x + pad + 1, y)).rgb(), mStyle.background.rgb());
        }
    }

    void test_aCodeSpanInATableCellHasTheSameRoom()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int header = feed(qsl("| Verb | Does |\n|---|---|\n| `look` | sees |\n"));
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return static_cast<int>(buffer.lineBuffer.size()) - 1 >= header + 3;
                },
                3000));
        int row = header;
        while (row < buffer.lineBuffer.size() && !buffer.lineBuffer.at(row).contains(qsl("look"))) {
            ++row;
        }
        QVERIFY(row < buffer.lineBuffer.size());
        QCOMPARE(buffer.markdownBlock(row)->kind, TMarkdownBlock::Kind::TableRow);
        const TTableColumns columns = columnsOf({120, 120});
        const TParagraphLayout layout(buffer, row, mStyle, 600, false, &columns);
        const QImage image = paint(layout, row, 600);
        const QRectF cell = layout.cellRect(0, static_cast<int>(buffer.lineBuffer.at(row).indexOf(qsl("look"))));
        QCOMPARE(QColor(image.pixel(static_cast<int>(std::floor(cell.left())) - 1, static_cast<int>(cell.center().y()))).rgb(), mStyle.codePanel.rgb());
    }

    // Sampled on the top row of the line, above any ink of the small letters either side
    void test_aCodeSpanBetweenWordsHasRoomOnBothItsSides()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int pad = mStyle.codeSpanPadding;
        const int head = feed(qsl("> on `look north` now\n"));
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        const QImage image = paint(layout, head, 800);
        const int look = static_cast<int>(buffer.lineBuffer.at(head).indexOf(qsl("look")));
        const QRectF first = layout.cellRect(0, look);
        const QRectF last = layout.cellRect(0, look + 9);
        const int y = static_cast<int>(first.top()) + 1;
        const int left = static_cast<int>(std::floor(first.left()));
        const int right = static_cast<int>(std::ceil(last.right()));
        QCOMPARE(QColor(image.pixel(left - 1, y)).rgb(), mStyle.codePanel.rgb());
        QCOMPARE(QColor(image.pixel(left - pad - 2, y)).rgb(), mStyle.background.rgb());
        QCOMPARE(QColor(image.pixel(right, y)).rgb(), mStyle.codePanel.rgb());
        QCOMPARE(QColor(image.pixel(right + pad + 1, y)).rgb(), mStyle.background.rgb());
    }

    // In a paragraph of Hebrew the span's first letter is at its right end and its last at its left
    void test_aRightToLeftCodeSpanHasRoomOnBothItsSides()
    {
        TBuffer& buffer = mpConsole->buffer;
        const QString word = qsl("שלום");
        const int head = feed(qsl("> %1 `%1` %1\n").arg(word));
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        const QImage image = paint(layout, head, 800);
        const int start = static_cast<int>(layout.displayText().indexOf(word, 1));
        QVERIFY(start > 0);
        const QTextLine line = layout.mLayout.lineAt(0);
        QVERIFY2(line.cursorToX(start + 1) < line.cursorToX(start), "the span was not laid out right to left, so nothing here was tested");
        qreal left = line.cursorToX(start);
        qreal right = left;
        for (int position = start; position <= start + word.size(); ++position) {
            left = std::min(left, line.cursorToX(position));
            right = std::max(right, line.cursorToX(position));
        }
        QVERIFY(right - left > 4 * mStyle.codeSpanPadding);
        const int y = static_cast<int>(line.y()) + 1;
        QCOMPARE(QColor(image.pixel(static_cast<int>(std::floor(left)) - 1, y)).rgb(), mStyle.codePanel.rgb());
        QCOMPARE(QColor(image.pixel(static_cast<int>(std::ceil(right)), y)).rgb(), mStyle.codePanel.rgb());
    }

    void test_aCodeSpanBrokenOverTwoLinesHasRoomOnEachPiece()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("> `one two three four five six seven eight nine ten eleven twelve`\n"));
        const TParagraphLayout layout(buffer, head, mStyle, 220, false);
        QVERIFY2(layout.mLayout.lineCount() >= 2, "the span did not wrap, so nothing here was tested");
        const QImage image = paint(layout, head, 220);
        const QTextLine second = layout.mLayout.lineAt(1);
        const int x = static_cast<int>(std::floor(second.cursorToX(second.textStart())));
        QCOMPARE(QColor(image.pixel(x - 1, static_cast<int>(second.y()) + 1)).rgb(), mStyle.codePanel.rgb());
        const QTextLine first = layout.mLayout.lineAt(0);
        const int firstLeft = static_cast<int>(std::floor(first.cursorToX(first.textStart())));
        QCOMPARE(QColor(image.pixel(firstLeft - 1, static_cast<int>(first.y()) + 1)).rgb(), mStyle.codePanel.rgb());
    }

    void test_theSpaceAboveAHeadingIsNotItsText()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("## Title\n"));
        const TParagraphLayout heading(buffer, head, mStyle, 800, false);
        const int column = static_cast<int>(buffer.lineBuffer.at(head).indexOf(qsl("Title")));
        const QRectF cell = heading.cellRect(0, column);
        const TParagraphLayout::Cell above = heading.cellAt(QPointF(cell.center().x(), mStyle.headingSpaceAbove / 2.0));
        QVERIFY2(!above.onText, "the room above a heading answers as its text");
        QCOMPARE(above.column, column);
        QVERIFY(heading.cellAt(cell.center()).onText);
    }

    // The pulse draws over the heading's own colour, which is the quiet one; the caret keeps the full colour, as a
    // selection does, since the quiet one is chosen against the page and not against the caret
    void test_aBlinkingSixthLevelHeadingStaysQuiet()
    {
        TBuffer& buffer = mpConsole->buffer;
        const TDocumentStyle style = TDocumentStyle::make(mpHost->getDisplayFont(), QApplication::font(), mpHost->mFgColor, mpHost->mBgColor);
        const int head = feed(qsl("###### \x1b[5mblinks\x1b[0m steady\n"));
        const int column = static_cast<int>(buffer.lineBuffer.at(head).indexOf(qsl("blinks")));
        QVERIFY2(buffer.buffer.at(head).at(column).isBlinking(), "the heading does not blink, so nothing here was tested");
        const TParagraphLayout heading(buffer, head, style, 800, false);
        const QList<QTextLayout::FormatRange> pulse = heading.overlayRuns(buffer, head, heading.mDrawStart, static_cast<int>(heading.displayText().size()), 0.5, 0.5);
        QVERIFY(!pulse.isEmpty());
        QCOMPARE(pulse.constFirst().format.foreground().color().rgb(), style.headingMuted.rgb());

        QList<QTextLayout::FormatRange> caret;
        const int steady = heading.mDrawStart + static_cast<int>(heading.displayText().indexOf(qsl("steady")));
        heading.addCaretRun(caret, buffer, head, heading.mDrawStart, steady);
        QCOMPARE(caret.size(), 1);
        QCOMPARE(caret.constFirst().format.foreground().color().rgb(), style.foreground.rgb());
    }

    void test_aCodeSpanTheGameColouredHasNoPanelRoundIt()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("> \x1b[41m`look north`\x1b[0m and\n"));
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        const QImage image = paint(layout, head, 800);
        const int column = static_cast<int>(buffer.lineBuffer.at(head).indexOf(qsl("look")));
        QVERIFY(buffer.buffer.at(head).at(column).isCode());
        const QRectF cell = layout.cellRect(0, column);
        QCOMPARE(QColor(image.pixel(static_cast<int>(std::floor(cell.left())) - 1, static_cast<int>(cell.center().y()))).rgb(), mStyle.background.rgb());
    }

    void test_anItemsTextStartsAfterItsMarker()
    {
        const int head = feed(qsl("- first point\n"));
        const TMarkdownBlock* block = mpConsole->buffer.markdownBlock(head);
        QVERIFY(block);
        QCOMPARE(block->kind, TMarkdownBlock::Kind::Item);
        const TParagraphLayout item(mpConsole->buffer, head, mStyle, 800, false);
        QCOMPARE(item.displayText(), qsl("first point"));
        QCOMPARE(item.mMarker, qsl("•"));
        const int column = mpConsole->buffer.markdownHeadIndent(head) + block->contentStart;
        const qreal left = item.cellRect(0, column).left();
        const QFontMetricsF metrics(mStyle.prose);
        const qreal markerLeft = left - metrics.horizontalAdvance(QChar::Space) - metrics.horizontalAdvance(item.mMarker);
        QVERIFY2(markerLeft >= mStyle.sideMargin - 0.5, qPrintable(QString::number(markerLeft)));
    }

    void test_aNumberedItemsMarkerIsNotClipped()
    {
        const std::optional<TDocumentStyle> fixed = pageStyle();
        if (!fixed) {
            QSKIP("no fixed-pitch font with Latin letters is installed");
        }
        const TDocumentStyle& page = *fixed;
        for (const QString& number : {qsl("1."), qsl("10."), qsl("100.")}) {
            const int head = feed(qsl("%1 a numbered item\n").arg(number));
            const TMarkdownBlock* block = mpConsole->buffer.markdownBlock(head);
            QVERIFY(block);
            QCOMPARE(block->kind, TMarkdownBlock::Kind::Item);
            const TParagraphLayout item(mpConsole->buffer, head, page, 800, false);
            const qreal left = item.cellRect(0, mpConsole->buffer.markdownHeadIndent(head) + block->contentStart).left();
            const QFontMetricsF metrics(page.prose);
            const qreal markerLeft = left - metrics.horizontalAdvance(QChar::Space) - metrics.horizontalAdvance(number);
            QVERIFY2(markerLeft >= page.sideMargin - 0.5, qPrintable(qsl("%1 starts at %2").arg(number).arg(markerLeft)));
        }
    }

    void test_aNestedItemIsWhereTheGridHasIt()
    {
        const std::optional<TDocumentStyle> fixed = pageStyle();
        if (!fixed) {
            QSKIP("no fixed-pitch font with Latin letters is installed");
        }
        const TDocumentStyle& page = *fixed;
        const int parent = feed(qsl("- Another, with a list inside it:\n  1. First\n"));
        const int nested = mpConsole->buffer.paragraphLast(parent) + 1;
        const TMarkdownBlock* block = mpConsole->buffer.markdownBlock(nested);
        QVERIFY(block);
        QCOMPARE(block->kind, TMarkdownBlock::Kind::Item);
        QCOMPARE(block->list, quint8(2));
        const TParagraphLayout parentItem(mpConsole->buffer, parent, page, 800, false);
        const TParagraphLayout nestedItem(mpConsole->buffer, nested, page, 800, false);
        const qreal parentText = parentItem.cellRect(0, mpConsole->buffer.markdownHeadIndent(parent) + mpConsole->buffer.markdownBlock(parent)->contentStart).left();
        const qreal nestedText = nestedItem.cellRect(0, mpConsole->buffer.markdownHeadIndent(nested) + block->contentStart).left();
        QCOMPARE(nestedText, page.sideMargin + block->contentStart * page.columnWidth);
        // The grid's "  1. " under "• ": the number starts in the parent's text column
        const QFontMetricsF metrics(page.prose);
        QCOMPARE(nestedText - metrics.horizontalAdvance(QChar::Space) - metrics.horizontalAdvance(qsl("1.")), parentText);
    }

    void test_aNumberedTaskShowsItsNumber()
    {
        const std::optional<TDocumentStyle> fixed = pageStyle();
        if (!fixed) {
            QSKIP("no fixed-pitch font with Latin letters is installed");
        }
        const TDocumentStyle& page = *fixed;
        const int head = feed(qsl("1. [x] done already\n"));
        const TMarkdownBlock* block = mpConsole->buffer.markdownBlock(head);
        QVERIFY(block);
        QCOMPARE(block->task, TMarkdownBlock::Task::Done);
        const TParagraphLayout item(mpConsole->buffer, head, page, 800, false);
        QCOMPARE(item.mMarker, qsl("1."));
        QCOMPARE(item.mTask, TMarkdownBlock::Task::Done);
        const qreal left = item.cellRect(0, mpConsole->buffer.markdownHeadIndent(head) + block->contentStart).left();
        const QFontMetricsF metrics(page.prose);
        // The number, a space, the box in a column of its own, a space, the text: as the grid has them
        const qreal markerLeft = left - 2 * page.columnWidth - metrics.horizontalAdvance(QChar::Space) - metrics.horizontalAdvance(item.mMarker);
        QVERIFY2(qAbs(markerLeft - page.sideMargin) < 0.5, qPrintable(QString::number(markerLeft)));
    }

    // Drawn by the page: a fallback font's ballot box can be wider than a column
    void test_aTasksBoxIsDrawnInItsOwnColumn()
    {
        const std::optional<TDocumentStyle> fixed = pageStyle();
        if (!fixed) {
            QSKIP("no fixed-pitch font with Latin letters is installed");
        }
        QVERIFY(fixed->taskBoxSize >= 6);
        TDocumentStyle page = *fixed;
        // Wider than a column, as a capital letter can be, so where in its column the box starts shows
        page.taskBoxSize = static_cast<int>(std::floor(page.columnWidth)) + 2;
        TBuffer& buffer = mpConsole->buffer;
        int inkOf[2] = {0, 0};
        for (const bool done : {false, true}) {
            const int head = feed(done ? qsl("- [x] done already\n") : qsl("- [ ] still to do\n"));
            const TMarkdownBlock* block = buffer.markdownBlock(head);
            QVERIFY(block);
            const TParagraphLayout item(buffer, head, page, 800, false);
            QVERIFY2(item.mMarker.isEmpty(), qPrintable(item.mMarker));
            QCOMPARE(item.mTask, done ? TMarkdownBlock::Task::Done : TMarkdownBlock::Task::Open);
            QImage image(800, item.height(), QImage::Format_RGB32);
            image.fill(page.background);
            {
                QPainter painter(&image);
                item.draw(painter, QPointF(0, 0), buffer, head, 1.0, 1.0, QPoint(-1, -1), {});
            }
            const qreal left = item.cellRect(0, buffer.markdownHeadIndent(head) + block->contentStart).left();
            // Its left side where its column starts: for an item at the top level, where a paragraph's text starts
            const int boxLeft = qRound(left - 2 * page.columnWidth);
            QVERIFY2(boxLeft == page.sideMargin, qPrintable(described(page)));
            QVERIFY2(ink(image, QRect(0, 0, boxLeft, item.height()), page.background) == 0, qPrintable(qsl("ink left of the box's column: %1").arg(described(page))));
            QVERIFY2(ink(image, QRect(boxLeft, 0, 1, item.height()), page.background) > 0, qPrintable(qsl("the box does not start where its column does: %1").arg(described(page))));
            inkOf[done ? 1 : 0] = ink(image, QRect(boxLeft, 0, page.taskBoxSize, item.height()), page.background);
            QVERIFY2(inkOf[done ? 1 : 0] >= 2 * page.taskBoxSize, "no box where the grid has it");
            const int gap = boxLeft + page.taskBoxSize + 1;
            QVERIFY2(static_cast<int>(std::floor(left)) - gap - 1 > 0, qPrintable(described(page)));
            QCOMPARE(ink(image, QRect(gap, 0, static_cast<int>(std::floor(left)) - gap - 1, item.height()), page.background), 0);
        }
        QVERIFY2(inkOf[1] > inkOf[0], "a done task's box has no tick in it");
    }

    // What a click is tested against is what is drawn
    void test_aTasksBoxRectIsWhereTheBoxIsDrawn()
    {
        const std::optional<TDocumentStyle> fixed = pageStyle();
        if (!fixed) {
            QSKIP("no fixed-pitch font with Latin letters is installed");
        }
        const TDocumentStyle& page = *fixed;
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("- [ ] still to do\n"));
        const TParagraphLayout item(buffer, head, page, 800, false);
        const QRectF box = item.taskBoxRect();
        QVERIFY2(!box.isEmpty(), "a task's box has no rect");
        const QRect drawn = inkBounds(paintIn(page, item, head, 800), QRect(0, 0, static_cast<int>(std::ceil(box.right())) + 2, item.height()), page.background);
        QVERIFY2(drawn == box.toRect(),
                 qPrintable(qsl("drawn at %1,%2 %3x%4, the rect is %5,%6 %7x%8: %9")
                                    .arg(drawn.left())
                                    .arg(drawn.top())
                                    .arg(drawn.width())
                                    .arg(drawn.height())
                                    .arg(box.left())
                                    .arg(box.top())
                                    .arg(box.width())
                                    .arg(box.height())
                                    .arg(described(page))));
        const int bullet = feed(qsl("- a plain bullet\n"));
        QVERIFY(TParagraphLayout(buffer, bullet, page, 800, false).taskBoxRect().isEmpty());
    }

    void test_aNumberedTasksNumberAndBoxAreBothDrawn()
    {
        const std::optional<TDocumentStyle> fixed = pageStyle();
        if (!fixed) {
            QSKIP("no fixed-pitch font with Latin letters is installed");
        }
        const TDocumentStyle& page = *fixed;
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("1. [x] done already\n"));
        const TMarkdownBlock* block = buffer.markdownBlock(head);
        QVERIFY(block);
        const TParagraphLayout item(buffer, head, page, 800, false);
        const QImage image = paintIn(page, item, head, 800);
        const qreal left = item.cellRect(0, buffer.markdownHeadIndent(head) + block->contentStart).left();
        const int height = item.height();
        const int boxLeft = qRound(left - 2 * page.columnWidth);
        const QString found = described(page);
        QVERIFY2(page.taskBoxSize + 2 <= 2 * page.columnWidth, qPrintable(qsl("the box does not fit before the text: %1").arg(found)));
        QVERIFY2(ink(image, QRect(page.sideMargin, 0, static_cast<int>(std::floor(2 * page.columnWidth)), height), page.background) > 0, qPrintable(qsl("no number in its columns: %1").arg(found)));
        QVERIFY2(ink(image, QRect(0, 0, page.sideMargin - 1, height), page.background) == 0, qPrintable(qsl("ink left of the margin: %1").arg(found)));
        QVERIFY2(ink(image, QRect(boxLeft - 2, 0, 2, height), page.background) == 0, qPrintable(qsl("the number runs into the box: %1").arg(found)));
        QVERIFY2(ink(image, QRect(boxLeft, 0, 1, height), page.background) > 0, qPrintable(qsl("no box where its column starts: %1").arg(found)));
        const int after = boxLeft + page.taskBoxSize + 1;
        const int room = static_cast<int>(std::floor(left)) - 2 - after;
        QVERIFY2(room <= 0 || ink(image, QRect(after, 0, room, height), page.background) == 0, qPrintable(qsl("the box runs into the text: %1").arg(found)));
    }

    // Two columns before its own text, which for an item inside another is under the outer item's text
    void test_aNestedTasksBoxIsTwoColumnsBeforeItsText()
    {
        const std::optional<TDocumentStyle> fixed = pageStyle();
        if (!fixed) {
            QSKIP("no fixed-pitch font with Latin letters is installed");
        }
        const TDocumentStyle& page = *fixed;
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("- parent\n  - [ ] child\n"));
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return static_cast<int>(buffer.lineBuffer.size()) - 1 >= head + 2;
                },
                3000));
        int parent = head;
        while (parent < buffer.lineBuffer.size() && !buffer.lineBuffer.at(parent).contains(qsl("parent"))) {
            ++parent;
        }
        const int child = parent + 1;
        const TMarkdownBlock* outer = buffer.markdownBlock(parent);
        const TMarkdownBlock* inner = buffer.markdownBlock(child);
        QVERIFY(outer && inner);
        QCOMPARE(inner->task, TMarkdownBlock::Task::Open);
        const qreal parentText = TParagraphLayout(buffer, parent, page, 800, false).cellRect(0, buffer.markdownHeadIndent(parent) + outer->contentStart).left();
        const TParagraphLayout item(buffer, child, page, 800, false);
        const qreal childText = item.cellRect(0, buffer.markdownHeadIndent(child) + inner->contentStart).left();
        const QRect drawn = inkBounds(paintIn(page, item, child, 800), QRect(0, 0, 800, item.height()), page.background);
        const QString found = qsl("first ink at %1, the item's text at %2, its parent's at %3: %4").arg(drawn.left()).arg(childText).arg(parentText).arg(described(page));
        QVERIFY2(qAbs(drawn.left() - (childText - 2 * page.columnWidth)) <= 1, qPrintable(found));
        QVERIFY2(qAbs(drawn.left() - parentText) <= 1, qPrintable(found));
        QVERIFY2(drawn.left() > page.sideMargin + page.columnWidth, qPrintable(found));
    }

    // At the size the style gives it: open and done alike, square, and as tall as the capitals beside it
    void test_aTasksBoxStandsOnTheBaselineACapitalHigh()
    {
        const std::optional<TDocumentStyle> fixed = pageStyle();
        if (!fixed) {
            QSKIP("no fixed-pitch font with Latin letters is installed");
        }
        const TDocumentStyle& page = *fixed;
        TBuffer& buffer = mpConsole->buffer;
        QRect boxes[2];
        QRect capitals;
        for (const bool done : {false, true}) {
            const int head = feed(done ? qsl("- [x] HHH\n") : qsl("- [ ] HHH\n"));
            const TMarkdownBlock* block = buffer.markdownBlock(head);
            QVERIFY(block);
            const TParagraphLayout item(buffer, head, page, 800, false);
            const QImage image = paintIn(page, item, head, 800);
            const qreal left = item.cellRect(0, buffer.markdownHeadIndent(head) + block->contentStart).left();
            const int boxLeft = qRound(left - 2 * page.columnWidth);
            boxes[done ? 1 : 0] = inkBounds(image, QRect(boxLeft - 2, 0, page.taskBoxSize + 4, item.height()), page.background);
            capitals = inkBounds(image, QRect(static_cast<int>(std::floor(left)), 0, static_cast<int>(std::ceil(3 * page.columnWidth)), item.height()), page.background);
        }
        const QString found = qsl("open box %1x%2 at %3,%4; capitals from %5 to %6: %7")
                                      .arg(boxes[0].width())
                                      .arg(boxes[0].height())
                                      .arg(boxes[0].left())
                                      .arg(boxes[0].top())
                                      .arg(capitals.top())
                                      .arg(capitals.bottom())
                                      .arg(described(page));
        QVERIFY2(boxes[0] == boxes[1], qPrintable(qsl("a done box is %1x%2: %3").arg(boxes[1].width()).arg(boxes[1].height()).arg(found)));
        QVERIFY2(boxes[0].width() == page.taskBoxSize && boxes[0].height() == page.taskBoxSize, qPrintable(found));
        QVERIFY2(boxes[0].top() >= 0 && qAbs(boxes[0].top() - capitals.top()) <= 2 && qAbs(boxes[0].bottom() - capitals.bottom()) <= 2, qPrintable(found));
    }

    // The buffer keeps what is left of a wrapped task as a task; its box went with the row that was trimmed
    void test_aTaskThatLostItsFirstRowHasNoBox()
    {
        mpConsole->setWrapAt(20);
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("- [ ] ") + sixtyCharacters() + QChar::LineFeed);
        QVERIFY2(buffer.paragraphLast(head) > head, "the buffer did not wrap the item");
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("moveCursor(0, %1) deleteLine()").arg(head)));
        const TMarkdownBlock* rest = buffer.markdownBlock(head);
        QVERIFY2(rest && rest->kind == TMarkdownBlock::Kind::Item, "the rest of the item lost its tag");
        QVERIFY2(rest->task == TMarkdownBlock::Task::Open, "the rest of the item is no longer a task, so nothing here was tested");
        const TParagraphLayout item(buffer, head, mStyle, 800, false);
        QCOMPARE(item.mTask, TMarkdownBlock::Task::None);
        const qreal left = item.cellRect(0, buffer.markdownHeadIndent(head) + rest->contentStart).left();
        QCOMPARE(ink(paint(item, head, 800), QRect(0, 0, static_cast<int>(std::floor(left)) - 2, item.height()), mStyle.background), 0);
    }

    // The scrollback trims the first row of a wrapped item, so what is left starts mid-item, with no marker on it
    void test_anItemThatLostItsFirstRowKeepsItsPlace()
    {
        mpConsole->setWrapAt(20);
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("1. ") + sixtyCharacters() + QChar::LineFeed);
        QVERIFY2(buffer.paragraphLast(head) > head, "the buffer did not wrap the item");
        const TMarkdownBlock* block = buffer.markdownBlock(head);
        QVERIFY(block);
        const int textColumn = block->contentStart;
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("moveCursor(0, %1) deleteLine()").arg(head)));
        const TMarkdownBlock* rest = buffer.markdownBlock(head);
        QVERIFY2(rest && rest->kind == TMarkdownBlock::Kind::Item, "the rest of the item lost its tag");
        QVERIFY2(rest->contentStart < textColumn, "the buffer did not rebase the item, so nothing here was tested");
        const TParagraphLayout item(buffer, head, mStyle, 800, false);
        QVERIFY2(item.mMarker.isEmpty(), "the marker of a row that is gone was drawn");
        QCOMPARE(item.cellRect(0, buffer.markdownHeadIndent(head) + rest->contentStart).left(), mStyle.sideMargin + textColumn * columnWidth());
    }

    // A hanging indent the new first row keeps can leave the text starting as far in as it did with the marker before it
    void test_anItemWhoseMarkerRowIsGoneHasNoMarkerWithAHangingIndent()
    {
        mpConsole->setWrapAt(20);
        mpConsole->setHangingIndentCount(10);
        TBuffer& buffer = mpConsole->buffer;
        for (const QString& marker : {qsl("1. "), qsl("- "), qsl("- [ ] ")}) {
            const int head = feed(marker + qsl("abcdefghijklmnopqrstu extra\n"));
            QVERIFY2(buffer.paragraphLast(head) > head, "the buffer did not wrap the item");
            QVERIFY2(!buffer.lineBuffer.at(head).contains(QLatin1Char('a')), qPrintable(qsl("the marker's row holds text too, so nothing here was tested: '%1'").arg(buffer.lineBuffer.at(head))));
            QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("moveCursor(0, %1) deleteLine()").arg(head)));
            const TMarkdownBlock* rest = buffer.markdownBlock(head);
            QVERIFY2(rest && rest->kind == TMarkdownBlock::Kind::Item, "the rest of the item lost its tag");
            QVERIFY2(rest->contentStart >= rest->textColumn, qPrintable(qsl("the text starts at %1, short of column %2, so nothing here was tested").arg(rest->contentStart).arg(rest->textColumn)));
            const TParagraphLayout item(buffer, head, mStyle, 800, false);
            QVERIFY2(item.mMarker.isEmpty(), qPrintable(qsl("the marker of a row that is gone was drawn for '%1'").arg(marker)));
            QCOMPARE(item.mTask, TMarkdownBlock::Task::None);
        }
    }

    // The grid's marker is not drawn, and the triangle's room is where the grid has the marker
    void test_aSummaryIsDrawnWithoutTheGridsMarker()
    {
        const int head = feed(qsl("<details>\n<summary>Loot</summary>\na sword\n</details>\n"));
        TBuffer& buffer = mpConsole->buffer;
        const TMarkdownBlock* block = buffer.markdownBlock(head);
        QVERIFY(block);
        QCOMPARE(block->kind, TMarkdownBlock::Kind::Summary);
        const TParagraphLayout summary(buffer, head, mStyle, 800, false);
        QCOMPARE(summary.displayText(), qsl("Loot"));
        const int first = buffer.markdownHeadIndent(head) + TMarkdownParser::csmSummaryMarkerLength;
        const QRectF drawn = summary.cellRect(0, first);
        QCOMPARE(drawn.left(), mStyle.sideMargin + mStyle.disclosureWidth);
        const TParagraphLayout::Cell onIt = summary.cellAt(drawn.center());
        QCOMPARE(onIt.column, first);
        QVERIFY(onIt.onText);
        QCOMPARE(summary.cellRect(0, buffer.markdownHeadIndent(head)).left(), static_cast<qreal>(mStyle.sideMargin));
        const TParagraphLayout::Cell leftOfIt = summary.cellAt(QPointF(mStyle.sideMargin + 1, drawn.center().y()));
        QCOMPARE(leftOfIt.column, first);
        QVERIFY(!leftOfIt.onText);
    }

    void test_aSummaryThatLostItsFirstRowKeepsItsPlace()
    {
        mpConsole->setWrapAt(20);
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("<details>\n<summary>") + sixtyCharacters() + qsl("</summary>\na sword\n</details>\n"));
        QVERIFY2(buffer.paragraphLast(head) > head, "the buffer did not wrap the summary");
        const QString rest = buffer.lineBuffer.at(head + 1);
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("moveCursor(0, %1) deleteLine()").arg(head)));
        const TMarkdownBlock* block = buffer.markdownBlock(head);
        QVERIFY2(block && block->kind == TMarkdownBlock::Kind::Summary, "the rest of the summary lost its tag");
        QVERIFY2(block->contentStart < block->textColumn, "the buffer did not rebase the summary, so nothing here was tested");
        const TParagraphLayout summary(buffer, head, mStyle, 800, false);
        QVERIFY2(rest.endsWith(summary.displayText().left(8)) || summary.displayText().startsWith(rest.trimmed().left(8)), qPrintable(summary.displayText()));
        QVERIFY2(summary.displayText().contains(rest.trimmed()), qPrintable(summary.displayText()));
        QCOMPARE(summary.cellRect(0, buffer.markdownHeadIndent(head) + block->contentStart).left(), mStyle.sideMargin + mStyle.disclosureWidth);
    }

    void test_aContinuationLinesUpWithItsItem()
    {
        const int head = feed(qsl("1. An item with two paragraphs.\n\n   This is its second.\n"));
        TBuffer& buffer = mpConsole->buffer;
        int second = head;
        while (second < buffer.size() && !buffer.lineBuffer.at(second).contains(qsl("This is its second."))) {
            ++second;
        }
        QVERIFY(second < buffer.size());
        const TMarkdownBlock* itemBlock = buffer.markdownBlock(head);
        const TMarkdownBlock* block = buffer.markdownBlock(second);
        QVERIFY(itemBlock && block);
        QCOMPARE(block->kind, TMarkdownBlock::Kind::Continuation);
        const TParagraphLayout item(buffer, head, mStyle, 800, false);
        const TParagraphLayout continuation(buffer, second, mStyle, 800, false);
        QCOMPARE(continuation.cellRect(0, buffer.markdownHeadIndent(second) + block->contentStart).left(), item.cellRect(0, buffer.markdownHeadIndent(head) + itemBlock->contentStart).left());
    }

    void test_aParagraphTheBufferWrappedIsOneParagraph()
    {
        mpConsole->setWrapAt(20);
        const int head = feed(sixtyCharacters() + QChar::LineFeed);
        TBuffer& buffer = mpConsole->buffer;
        QVERIFY2(buffer.paragraphLast(head) > head, "the buffer did not wrap the paragraph");
        QCOMPARE(buffer.paragraphHead(buffer.paragraphLast(head)), head);
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        QCOMPARE(layout.rowCount(), buffer.paragraphLast(head) - head + 1);
        QCOMPARE(layout.displayText(), buffer.markdownParagraphText(head));
    }

    void test_itWrapsAtTheWidthItIsGiven()
    {
        const int head = feed(sixtyCharacters() + QChar::LineFeed);
        const TParagraphLayout wide(mpConsole->buffer, head, mStyle, 2000, false);
        QVERIFY2(qAbs(wide.height() - mStyle.bodyLineHeight) <= 1, qPrintable(qsl("%1 high, a line is %2").arg(wide.height()).arg(mStyle.bodyLineHeight)));
        const TParagraphLayout narrow(mpConsole->buffer, head, mStyle, 150, false);
        QVERIFY2(narrow.height() >= 3 * wide.height() - 2, qPrintable(qsl("%1 high at 150 pixels").arg(narrow.height())));
    }

    // A point on the second visual line of a paragraph the buffer also wrapped lands on its own cell
    void test_aPointMapsBackToItsBufferCell()
    {
        mpConsole->setWrapAt(20);
        // Split-off rows start after an indent, which is not text
        mpConsole->setHangingIndentCount(3);
        const int head = feed(sixtyCharacters() + QChar::LineFeed);
        TBuffer& buffer = mpConsole->buffer;
        QCOMPARE(buffer.wrapIndentWidth(head + 1), 3);
        const TParagraphLayout layout(buffer, head, mStyle, 80, false);
        QList<std::pair<int, int>> cells;
        for (int row = 0; row <= buffer.paragraphLast(head) - head; ++row) {
            cells.append({row, buffer.wrapIndentWidth(head + row) * (row > 0 ? 1 : 0) + buffer.markdownHeadIndent(head) * (row == 0 ? 1 : 0)});
        }
        cells.append({0, 5});
        // The indent is not text, so its cells are where the row's first character is
        QCOMPARE(layout.cellRect(1, 0), layout.cellRect(1, 3));
        for (const auto& [row, column] : cells) {
            const QRectF rect = layout.cellRect(row, column);
            const TParagraphLayout::Cell cell = layout.cellAt(rect.center());
            QVERIFY2(cell.onText, qPrintable(qsl("row %1 column %2").arg(row).arg(column)));
            QCOMPARE(cell.row, row);
            QCOMPARE(cell.column, column);
        }
        // The second visual line of the first buffer row, at width 80
        const QRectF later = layout.cellRect(0, buffer.lineBuffer.at(head).size() - 2);
        QVERIFY2(later.top() > layout.cellRect(0, 0).top(), "the first buffer row did not wrap onto a second visual line");
        const TParagraphLayout::Cell onSecondLine = layout.cellAt(later.center());
        QCOMPARE(onSecondLine.row, 0);
        QCOMPARE(onSecondLine.column, static_cast<int>(buffer.lineBuffer.at(head).size()) - 2);
        QVERIFY(!layout.cellAt(QPointF(1, layout.cellRect(0, 0).center().y())).onText);
    }

    // Past a line's end the cell is its last character's, all of it when that is a surrogate pair
    void test_aPointPastTheEndIsTheLastCharacter()
    {
        const int head = feed(qsl("Go north \U0001F642") + QChar::LineFeed, false);
        TBuffer& buffer = mpConsole->buffer;
        const TParagraphLayout layout(buffer, head, mStyle, 400, false);
        const TParagraphLayout::Cell cell = layout.cellAt(QPointF(390, layout.cellRect(0, 0).center().y()));
        QVERIFY(!cell.onText);
        QCOMPARE(cell.row, 0);
        QCOMPARE(cell.column, static_cast<int>(buffer.lineBuffer.at(head).size()) - 2);
    }

    void test_textThatIsNotMarkdownKeepsTheDisplayFont()
    {
        const int head = feed(qsl("  x   y\n"), false);
        QVERIFY(!mpConsole->buffer.markdownBlock(head));
        const TParagraphLayout layout(mpConsole->buffer, head, mStyle, 800, false);
        QCOMPARE(layout.displayText(), qsl("  x   y"));
        // Measured in the display font itself, as a test machine need not have a monospaced one
        const qreal inDisplayFont = QFontMetricsF(mStyle.mono).horizontalAdvance(qsl("x   "));
        const qreal measured = layout.cellRect(0, 6).left() - layout.cellRect(0, 2).left();
        QVERIFY2(qAbs(measured - inDisplayFont) < 1, qPrintable(qsl("%1 apart, the display font puts them %2 apart").arg(measured).arg(inDisplayFont)));
    }

    void test_aCodeLineHasAPanel()
    {
        const int head = feed(qsl("```\ncode here\n```\n"));
        const TMarkdownBlock* block = mpConsole->buffer.markdownBlock(head);
        QVERIFY(block);
        QCOMPARE(block->kind, TMarkdownBlock::Kind::Code);
        const TParagraphLayout layout(mpConsole->buffer, head, mStyle, 400, false);
        QCOMPARE(layout.displayText(), qsl("code here"));
        const QImage image = paint(layout, head, 400);
        QCOMPARE(QColor(image.pixel(400 - mStyle.sideMargin - 3, layout.height() / 2)).rgb(), mStyle.codePanel.rgb());
    }

    // A game's colours as sent, and a reversed run with its colours swapped
    void test_aRunKeepsItsColours()
    {
        const int head = feed(qsl("\x1b[41mRR\x1b[0m plain \x1b[7mVV\x1b[0m\n"), false);
        TBuffer& buffer = mpConsole->buffer;
        QCOMPARE(buffer.lineBuffer.at(head), qsl("RR plain VV"));
        const QColor red = buffer.buffer.at(head).at(0).background();
        const QColor plainForeground = buffer.buffer.at(head).at(3).foreground();
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        const QImage image = paint(layout, head, 800);
        const QPoint redCorner = layout.cellRect(0, 0).topLeft().toPoint() + QPoint(1, 1);
        QCOMPARE(QColor(image.pixel(redCorner)).rgb(), red.rgb());
        const QPoint reversedCorner = layout.cellRect(0, 9).topLeft().toPoint() + QPoint(1, 1);
        QVERIFY(buffer.buffer.at(head).at(9).isReversed());
        QCOMPARE(QColor(image.pixel(reversedCorner)).rgb(), plainForeground.rgb());
        const QPoint plainCorner = layout.cellRect(0, 4).topLeft().toPoint() + QPoint(1, 1);
        QCOMPARE(QColor(image.pixel(plainCorner)).rgb(), mStyle.background.rgb());
    }

    void test_aSelectedCellIsDrawnSwapped()
    {
        const int head = feed(qsl("selected words here\n"));
        TBuffer& buffer = mpConsole->buffer;
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        const QImage before = paint(layout, head, 800);
        buffer.buffer.at(head).select(0, 3);
        const QImage after = paint(layout, head, 800);
        buffer.buffer.at(head).deselect();
        const QRect chosen = layout.cellRect(0, 0).united(layout.cellRect(0, 2)).toRect();
        QVERIFY2(before.copy(chosen) != after.copy(chosen), "the selected cells were drawn as before");
        const QRectF rest = layout.cellRect(0, 4);
        const QRect beyond(qCeil(rest.left()), 0, 800 - qCeil(rest.left()), layout.height());
        QVERIFY2(before.copy(beyond) == after.copy(beyond), "cells that were not selected changed");
    }

    void test_matchesNoticesAnEdit()
    {
        const int head = feed(qsl("alpha beta gamma\n"));
        const TParagraphLayout layout(mpConsole->buffer, head, mStyle, 800, false);
        QVERIFY(layout.matches(mpConsole->buffer, head));
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("moveCursor(0, %1) selectString('beta', 1) replace('delta')").arg(head)));
        QCOMPARE(mpConsole->buffer.lineBuffer.at(head), qsl("alpha delta gamma"));
        QVERIFY(!layout.matches(mpConsole->buffer, head));
    }

    void test_theEstimateIsNearTheRealHeight()
    {
        const int head = feed(sixtyCharacters() + QChar::LineFeed);
        const TParagraphLayout layout(mpConsole->buffer, head, mStyle, 150, false);
        const int estimate = TParagraphLayout::estimatedHeight(mpConsole->buffer, head, mStyle, 150);
        QVERIFY2(qAbs(estimate - layout.height()) <= mStyle.bodyLineHeight, qPrintable(qsl("estimated %1, laid out %2").arg(estimate).arg(layout.height())));
        const int blank = feed(qsl("words\n\nmore\n")) + 1;
        QCOMPARE(mpConsole->buffer.markdownBlock(blank)->kind, TMarkdownBlock::Kind::Blank);
        QCOMPARE(TParagraphLayout::estimatedHeight(mpConsole->buffer, blank, mStyle, 150), mStyle.blankHeight);
        QCOMPARE(TParagraphLayout(mpConsole->buffer, blank, mStyle, 150, false).height(), mStyle.blankHeight);
    }
    void test_aTableRowPutsEachCellInItsColumn()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const QList<int> widths{120, 60, 200};
        const TTableColumns columns = columnsOf(widths);
        const int sword = nextHead(nextHead(header));
        QCOMPARE(buffer.markdownBlock(sword)->cells.size(), 3);
        const TParagraphLayout row(buffer, sword, mStyle, 600, false, &columns);
        const QRectF first = row.cellRect(0, cellStart(sword, 0));
        QVERIFY2(qAbs(first.left() - columnLeft(widths, 0)) <= 1, qPrintable(qsl("cell 0 starts at %1").arg(first.left())));
        const QRectF one = row.cellRect(0, cellStart(sword, 1));
        QVERIFY2(qAbs(one.right() - (columnLeft(widths, 1) + 60)) <= 1, qPrintable(qsl("the 1 ends at %1").arg(one.right())));
        const QString notes = qsl("sharp and rather long words that go on");
        const QRectF sharp = row.cellRect(0, cellStart(sword, 2));
        qreal lineRight = sharp.right();
        for (int offset = 1; offset < notes.size(); ++offset) {
            const QRectF rect = row.cellRect(0, cellStart(sword, 2) + offset);
            if (qAbs(rect.top() - sharp.top()) < 1 && !notes.at(offset).isSpace()) {
                lineRight = std::max(lineRight, rect.right());
            }
        }
        const qreal middle = (sharp.left() + lineRight) / 2;
        QVERIFY2(qAbs(middle - (columnLeft(widths, 2) + 100)) <= 2, qPrintable(qsl("cell 2's first line is centred on %1").arg(middle)));
        const int shield = nextHead(sword);
        const TParagraphLayout next(buffer, shield, mStyle, 600, false, &columns);
        QVERIFY(qAbs(next.cellRect(0, cellStart(shield, 0)).left() - first.left()) <= 1);
    }

    void test_aCellWrapsInsideItsColumn()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const QList<int> widths{120, 60, 80};
        const TTableColumns columns = columnsOf(widths);
        const int sword = nextHead(nextHead(header));
        const TParagraphLayout row(buffer, sword, mStyle, 600, false, &columns);
        const TParagraphLayout shield(buffer, nextHead(sword), mStyle, 600, false, &columns);
        QVERIFY2(row.height() >= shield.height() + mStyle.bodyLineHeight, qPrintable(qsl("%1 high beside %2").arg(row.height()).arg(shield.height())));
        const TMarkdownCell cell = buffer.markdownBlock(sword)->cells.at(2);
        for (int offset = 0; offset < cell.length; ++offset) {
            const QRectF rect = row.cellRect(0, cellStart(sword, 2) + offset);
            QVERIFY2(rect.left() >= columnLeft(widths, 2) - 1 && rect.left() <= columnLeft(widths, 2) + 81, qPrintable(qsl("character %1 at %2").arg(offset).arg(rect.left())));
        }
    }

    void test_aPointInACellMapsBackToItsBufferCell()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const TTableColumns columns = columnsOf({120, 60, 200});
        const int sword = nextHead(nextHead(header));
        const TParagraphLayout row(buffer, sword, mStyle, 600, false, &columns);
        const QString& text = buffer.lineBuffer.at(sword);
        for (const TMarkdownCell& cell : buffer.markdownBlock(sword)->cells) {
            for (int column = cell.start; column < cell.start + cell.length; ++column) {
                // A space where a cell's line wraps hangs past the line's end
                if (text.at(column).isSpace()) {
                    continue;
                }
                const TParagraphLayout::Cell hit = row.cellAt(row.cellRect(0, column).center());
                QVERIFY2(hit.onText, qPrintable(qsl("column %1").arg(column)));
                QCOMPARE(hit.row, 0);
                QCOMPARE(hit.column, column);
            }
        }
    }

    void test_aPointOffACellsTextIsTheNearestCell()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const QList<int> widths{120, 60, 80};
        const TTableColumns columns = columnsOf(widths);
        const int sword = nextHead(nextHead(header));
        const TParagraphLayout row(buffer, sword, mStyle, 600, false, &columns);
        const int rowLength = static_cast<int>(buffer.lineBuffer.at(sword).size());
        const QRectF first = row.cellRect(0, cellStart(sword, 0));
        const QList<QPointF> points{QPointF(columnLeft(widths, 1) - mStyle.tableCellPadding / 2.0, first.center().y()), QPointF(columnLeft(widths, 0) + 5, first.bottom() + mStyle.bodyLineHeight)};
        for (const QPointF& point : points) {
            const TParagraphLayout::Cell hit = row.cellAt(point);
            QVERIFY2(!hit.onText, qPrintable(qsl("at %1, %2").arg(point.x()).arg(point.y())));
            QCOMPARE(hit.row, 0);
            QVERIFY(hit.column >= 0 && hit.column < rowLength);
        }
        const int last = nextHead(nextHead(sword));
        QCOMPARE(buffer.markdownBlock(last)->cells.at(2).length, 0);
        const TParagraphLayout lastRow(buffer, last, mStyle, 600, false, &columns);
        const TParagraphLayout::Cell empty = lastRow.cellAt(QPointF(columnLeft(widths, 2) + 40, lastRow.height() / 2.0));
        QVERIFY(!empty.onText);
        QCOMPARE(empty.row, 0);
        QVERIFY(empty.column >= 0 && empty.column < static_cast<int>(buffer.lineBuffer.at(last).size()));
    }

    void test_theDelimiterRowHasNoHeight()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const TTableColumns columns = columnsOf({120, 60, 200});
        const int delimiter = nextHead(header);
        QCOMPARE(buffer.markdownBlock(delimiter)->kind, TMarkdownBlock::Kind::TableDelimiter);
        QCOMPARE(TParagraphLayout(buffer, delimiter, mStyle, 600, false, &columns).height(), 0);
        QCOMPARE(TParagraphLayout::estimatedHeight(buffer, delimiter, mStyle, 600), 0);
        const int asSent = TParagraphLayout(buffer, delimiter, mStyle, 2000, false).height();
        QVERIFY2(qAbs(asSent - mStyle.monoLineSpacing) <= 1, qPrintable(qsl("%1 high as sent").arg(asSent)));
    }

    void test_theHeaderIsBoldOverALine()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const QList<int> widths{120, 60, 200};
        const TTableColumns columns = columnsOf(widths);
        const TParagraphLayout top(buffer, header, mStyle, 600, false, &columns);
        const QImage headerImage = paint(top, header, 600);
        QCOMPARE(QColor(headerImage.pixel(mStyle.sideMargin + 10, top.height() - 1)).rgb(), mStyle.tableHeaderLine.rgb());
        QCOMPARE(QColor(headerImage.pixel(590, top.height() - 1)).rgb(), mStyle.background.rgb());
        const int sword = nextHead(nextHead(header));
        const TParagraphLayout body(buffer, sword, mStyle, 600, false, &columns);
        const QImage bodyImage = paint(body, sword, 600);
        QCOMPARE(QColor(bodyImage.pixel(mStyle.sideMargin + 10, body.height() - 1)).rgb(), mStyle.tableLine.rgb());
        const int last = nextHead(nextHead(sword));
        const TParagraphLayout lastRow(buffer, last, mStyle, 600, false, &columns);
        const QImage lastImage = paint(lastRow, last, 600);
        const auto itemArea = [&](const TParagraphLayout& layout, const int head) {
            return layout.cellRect(0, cellStart(head, 0)).united(layout.cellRect(0, cellStart(head, 0) + 3)).toAlignedRect();
        };
        const int headerInk = ink(headerImage, itemArea(top, header), mStyle.background);
        const int rowInk = ink(lastImage, itemArea(lastRow, last), mStyle.background);
        QVERIFY2(headerInk > rowInk, qPrintable(qsl("the header's Item has %1 pixels of ink, the row's %2").arg(headerInk).arg(rowInk)));
    }

    void test_aSelectedCellIsDrawnSwappedAndTheOthersNot()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const QList<int> widths{120, 60, 200};
        const TTableColumns columns = columnsOf(widths);
        const int sword = nextHead(nextHead(header));
        const TParagraphLayout row(buffer, sword, mStyle, 600, false, &columns);
        const QImage before = paint(row, sword, 600);
        const TMarkdownCell cell = buffer.markdownBlock(sword)->cells.at(1);
        buffer.buffer.at(sword).select(cellStart(sword, 1), cellStart(sword, 1) + cell.length);
        const QImage after = paint(row, sword, 600);
        buffer.buffer.at(sword).deselect();
        const int spanLeft = qFloor(columnLeft(widths, 1) - mStyle.tableCellPadding);
        const int spanRight = qCeil(columnLeft(widths, 1) + 60 + mStyle.tableCellPadding);
        const QRect inside(spanLeft, 0, spanRight - spanLeft, row.height());
        QVERIFY2(before.copy(inside) != after.copy(inside), "the selected cell was drawn as before");
        QVERIFY2(before.copy(QRect(0, 0, spanLeft, row.height())) == after.copy(QRect(0, 0, spanLeft, row.height())), "a cell left of it changed");
        QVERIFY2(before.copy(QRect(spanRight, 0, 600 - spanRight, row.height())) == after.copy(QRect(spanRight, 0, 600 - spanRight, row.height())), "a cell right of it changed");
    }

    void test_aRowTheBufferWrappedKeepsItsCells()
    {
        mpConsole->setWrapAt(20);
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const QList<int> widths{120, 60, 300};
        const TTableColumns columns = columnsOf(widths);
        const int sword = nextHead(nextHead(header));
        QVERIFY2(buffer.paragraphLast(sword) > sword, "the buffer did not wrap the row");
        const TParagraphLayout row(buffer, sword, mStyle, 700, false, &columns);
        const auto find = [&](const QString& word, int& row, int& column) {
            for (int line = sword; line <= buffer.paragraphLast(sword); ++line) {
                if (const int at = static_cast<int>(buffer.lineBuffer.at(line).indexOf(word)); at >= 0) {
                    row = line - sword;
                    column = at;
                    return true;
                }
            }
            return false;
        };
        const QStringList firsts{qsl("sword"), qsl("1"), qsl("sharp")};
        for (int cell = 0; cell < firsts.size(); ++cell) {
            int line = 0;
            int column = 0;
            QVERIFY2(find(firsts.at(cell), line, column), qPrintable(firsts.at(cell)));
            const qreal left = row.cellRect(line, column).left();
            const qreal from = columnLeft(widths, cell) - 1;
            QVERIFY2(left >= from && left <= from + widths.at(cell) + 2, qPrintable(qsl("%1 starts at %2").arg(firsts.at(cell)).arg(left)));
        }
        int line = 0;
        int column = 0;
        QVERIFY(find(qsl("long"), line, column));
        QVERIFY2(line > 0, "the word is not on a split-off row");
        const TParagraphLayout::Cell hit = row.cellAt(row.cellRect(line, column).center());
        QVERIFY(hit.onText);
        QCOMPARE(hit.row, line);
        QCOMPARE(hit.column, column);
    }

    void test_withoutColumnsARowIsDrawnAsSent()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const int sword = nextHead(nextHead(header));
        const TParagraphLayout none(buffer, sword, mStyle, 600, false);
        QVERIFY(none.displayText().contains(QChar(0x2502)));
        QCOMPARE(none.tableSerial(), 0u);
        const TTableColumns empty = columnsOf({});
        const TParagraphLayout noWidths(buffer, sword, mStyle, 600, false, &empty);
        QVERIFY(noWidths.displayText().contains(QChar(0x2502)));
        QCOMPARE(noWidths.tableSerial(), 7u);
        const TTableColumns columns = columnsOf({120, 60, 200});
        QCOMPARE(TParagraphLayout(buffer, sword, mStyle, 600, false, &columns).displayText(), qsl("sword\t1\tsharp and rather long words that go on"));
        const int paragraph = feed(qsl("plain words\n"));
        QCOMPARE(TParagraphLayout(buffer, paragraph, mStyle, 600, false, &columns).tableSerial(), 0u);
    }

    void test_naturalCellWidthsMeasureEachCell()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const int sword = nextHead(nextHead(header));
        const QList<int> widths = TParagraphLayout::naturalCellWidths(buffer, sword, mStyle);
        QCOMPARE(widths.size(), 3);
        const QFontMetricsF metrics(mStyle.prose);
        QVERIFY2(qAbs(widths.at(0) - metrics.horizontalAdvance(qsl("sword"))) <= 1, qPrintable(QString::number(widths.at(0))));
        const int shield = nextHead(sword);
        QVERIFY(TParagraphLayout::naturalCellWidths(buffer, shield, mStyle).at(2) >= qFloor(metrics.horizontalAdvance(qsl("dented"))));
        const int last = nextHead(shield);
        QVERIFY(TParagraphLayout::naturalCellWidths(buffer, header, mStyle).at(0) > TParagraphLayout::naturalCellWidths(buffer, last, mStyle).at(0));
        QVERIFY(TParagraphLayout::naturalCellWidths(buffer, nextHead(header), mStyle).isEmpty());
        const int paragraph = feed(qsl("plain words\n"));
        QVERIFY(TParagraphLayout::naturalCellWidths(buffer, paragraph, mStyle).isEmpty());
    }

    void test_aLinkIsMeasuredAsWideAsItsHoverDrawsIt()
    {
        TBuffer& buffer = mpConsole->buffer;
        feed(qsl("| ID | Name |\n|---|---|\n| \x1b]8;;send:look?config={\"style\":{\"hover\":{\"bold\":true}}}\x1b\\Wolves\x1b]8;;\x1b\\ | Solo |\n"));
        int row = -1;
        QTest::qWaitFor(
                [&]() {
                    row = static_cast<int>(buffer.lineBuffer.lastIndexOf(QRegularExpression(qsl(".*Wolves.*Solo.*"))));
                    return row >= 0;
                },
                3000);
        QVERIFY(row >= 0);
        QVERIFY(!buffer.buffer.at(row).at(buffer.lineBuffer.at(row).indexOf(qsl("Wolves"))).isBold());
        QFont bold = mStyle.prose;
        bold.setBold(true);
        const qreal boldWidth = QFontMetricsF(bold).horizontalAdvance(qsl("Wolves"));
        QVERIFY(boldWidth > QFontMetricsF(mStyle.prose).horizontalAdvance(qsl("Wolves")));
        const int width = TParagraphLayout::naturalCellWidths(buffer, buffer.paragraphHead(row), mStyle).at(0);
        QVERIFY2(qAbs(width - boldWidth) <= 1, qPrintable(qsl("%1 against %2").arg(width).arg(boldWidth)));
    }

    void test_theCaretIsDrawnUnderItsCharacter()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("caret words here and \x1b[41mred\x1b[0m too\n"));
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        const QImage plain = paint(layout, head, 800);
        const QImage withCaret = paintWithCaret(layout, head, 800, QPoint(2, 0));
        const QRectF cell = layout.cellRect(0, 2);
        QVERIFY2(pixelsOf(withCaret, cell.toRect(), mStyle.caret) > 0, "no caret in its cell");
        const QRect before(0, 0, qFloor(cell.left()), layout.height());
        const QRect after(qCeil(cell.right()) + 1, 0, 800 - qCeil(cell.right()) - 1, layout.height());
        QVERIFY2(plain.copy(before) == withCaret.copy(before), "the caret changed the cells before it");
        QVERIFY2(plain.copy(after) == withCaret.copy(after), "the caret changed the cells after it");

        const int red = static_cast<int>(buffer.lineBuffer.at(head).indexOf(qsl("red")));
        const QImage onRed = paintWithCaret(layout, head, 800, QPoint(red + 1, 0));
        QVERIFY2(pixelsOf(onRed, layout.cellRect(0, red + 1).toRect(), mStyle.caret) > 0, "the caret did not show on a coloured background");
    }

    void test_theCaretOnAnEmptyRowIsABlock()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("\n"), false);
        QVERIFY(buffer.lineBuffer.at(head).isEmpty());
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        QVERIFY(layout.height() > 0);
        const QImage withCaret = paintWithCaret(layout, head, 800, QPoint(0, 0));
        const int expected = mStyle.proseAverageWidth * (layout.height() - 2);
        QVERIFY2(pixelsOf(withCaret, QRect(0, 0, 800, layout.height()), mStyle.caret) >= expected, "no block where the empty row's caret is");
        QVERIFY(pixelsOf(paint(layout, head, 800), QRect(0, 0, 800, layout.height()), mStyle.caret) == 0);
    }

    void test_theCaretInATableRowIsInItsCell()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const int sword = nextHead(nextHead(header));
        const QList<int> widths = {80, 40, 120};
        const TTableColumns columns = columnsOf(widths);
        const TParagraphLayout layout(buffer, sword, mStyle, 800, false, &columns);
        const int column = static_cast<int>(buffer.lineBuffer.at(sword).indexOf(qsl("sword"))) + 1;
        const QImage plain = paint(layout, sword, 800);
        const QImage withCaret = paintWithCaret(layout, sword, 800, QPoint(column, 0));
        const int left = qFloor(columnLeft(widths, 0) - mStyle.tableCellPadding);
        const int right = qCeil(columnLeft(widths, 0) + widths.at(0) + mStyle.tableCellPadding);
        QVERIFY2(pixelsOf(withCaret, QRect(left, 0, right - left, layout.height()), mStyle.caret) > 0, "no caret in the first column");
        const QRect beyond(right, 0, 800 - right, layout.height());
        QVERIFY2(plain.copy(beyond) == withCaret.copy(beyond), "the caret changed the other columns");

        const int qty = static_cast<int>(buffer.lineBuffer.at(sword).indexOf(qsl("1"), column));
        const QImage inQty = paintWithCaret(layout, sword, 800, QPoint(qty, 0));
        const int qtyLeft = qFloor(columnLeft(widths, 1) - mStyle.tableCellPadding);
        const int qtyRight = qCeil(columnLeft(widths, 1) + widths.at(1) + mStyle.tableCellPadding);
        QVERIFY2(pixelsOf(inQty, QRect(qtyLeft, 0, qtyRight - qtyLeft, layout.height()), mStyle.caret) > 0, "no caret in the second column");
        QVERIFY2(plain.copy(QRect(0, 0, qtyLeft, layout.height())) == inQty.copy(QRect(0, 0, qtyLeft, layout.height())), "the caret changed the first column");
    }

    void test_theCaretOnARuleIsABlock()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(qsl("---\n"));
        QVERIFY(buffer.markdownBlock(head) && buffer.markdownBlock(head)->kind == TMarkdownBlock::Kind::Rule);
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        QVERIFY2(paint(layout, head, 800) != paintWithCaret(layout, head, 800, QPoint(1, 0)), "no caret on the rule");
    }

    void test_theCaretOnAWrappedRowIsInItsCell()
    {
        TBuffer& buffer = mpConsole->buffer;
        const int head = feed(QString(qsl("wrapped words that go on ")).repeated(12) + qsl("\n"));
        QVERIFY2(buffer.paragraphLast(head) > head, "the buffer did not wrap the line");
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        const QImage plain = paint(layout, head, 800);
        const QImage withCaret = paintWithCaret(layout, head, 800, QPoint(5, 1));
        const QRect cell = layout.cellRect(1, 5).toAlignedRect().adjusted(-1, -1, 1, 1);
        int inside = 0;
        int outside = 0;
        for (int y = 0; y < plain.height(); ++y) {
            for (int x = 0; x < plain.width(); ++x) {
                if (plain.pixel(x, y) != withCaret.pixel(x, y)) {
                    (cell.contains(x, y) ? inside : outside) += 1;
                }
            }
        }
        QVERIFY2(inside > 0, "no caret in the cell of the wrapped row");
        QCOMPARE(outside, 0);
    }

    void test_theEstimateOfATableRowIsOneLine()
    {
        const int header = feedTable();
        QVERIFY(header >= 0);
        TBuffer& buffer = mpConsole->buffer;
        const TTableColumns columns = columnsOf({120, 60, 200});
        const int shield = nextHead(nextHead(nextHead(header)));
        const int laidOut = TParagraphLayout(buffer, shield, mStyle, 600, false, &columns).height();
        const int estimate = TParagraphLayout::estimatedHeight(buffer, shield, mStyle, 600);
        QVERIFY2(qAbs(estimate - laidOut) <= 2, qPrintable(qsl("estimated %1, laid out %2").arg(estimate).arg(laidOut)));
    }

    void test_theEstimateOfAnEmptyHeaderIsNoHeight()
    {
        const int first = feed(qsl("| | |\n|---|---|\n| SpecEstimatedEmpty | 1 |\n"));
        TBuffer& buffer = mpConsole->buffer;
        int header = -1;
        QTest::qWaitFor(
                [&]() {
                    for (int row = first; row < static_cast<int>(buffer.lineBuffer.size()); ++row) {
                        if (buffer.markdownBlock(row) && buffer.markdownBlock(row)->kind == TMarkdownBlock::Kind::TableHeader) {
                            header = row;
                            return true;
                        }
                    }
                    return false;
                },
                3000);
        QVERIFY2(header >= 0, "the table never came");
        TTableColumns columns = columnsOf({120, 60}, {TMarkdownBlock::Align::None, TMarkdownBlock::Align::None});
        columns.headerEmpty = true;
        QCOMPARE(TParagraphLayout(buffer, header, mStyle, 600, false, &columns).height(), 0);
        QCOMPARE(TParagraphLayout::estimatedHeight(buffer, header, mStyle, 600), 0);
    }

    void test_aRowsLookFollowsTheHints_data()
    {
        using Kind = TMarkdownBlock::Kind;
        using Grid = TMarkdownTableHints::Grid;
        using Stripes = TMarkdownTableHints::Stripes;
        QTest::addColumn<Kind>("kind");
        QTest::addColumn<int>("row");
        QTest::addColumn<Grid>("grid");
        QTest::addColumn<Stripes>("stripes");
        QTest::addColumn<bool>("rowHeaders");
        QTest::addColumn<bool>("headerEmpty");
        // One letter for each part drawn: Header, First cell bold, Shaded, Row line, Column lines, boX, Top line
        QTest::addColumn<QString>("look");
        QTest::newRow("no hints, header") << Kind::TableHeader << 0 << Grid::Unset << Stripes::Unset << false << false << qsl("HR");
        QTest::newRow("no hints, row") << Kind::TableRow << 1 << Grid::Unset << Stripes::Unset << false << false << qsl("R");
        QTest::newRow("grid none, header") << Kind::TableHeader << 0 << Grid::None << Stripes::Unset << false << false << qsl("H");
        QTest::newRow("grid none, row") << Kind::TableRow << 1 << Grid::None << Stripes::Unset << false << false << QString();
        QTest::newRow("grid rows") << Kind::TableRow << 1 << Grid::Rows << Stripes::Unset << false << false << qsl("R");
        QTest::newRow("grid cols, header") << Kind::TableHeader << 0 << Grid::Cols << Stripes::Unset << false << false << qsl("HC");
        QTest::newRow("grid cols, row") << Kind::TableRow << 1 << Grid::Cols << Stripes::Unset << false << false << qsl("C");
        QTest::newRow("grid all, header") << Kind::TableHeader << 0 << Grid::All << Stripes::Unset << false << false << qsl("HRCXT");
        QTest::newRow("grid all, row 1") << Kind::TableRow << 1 << Grid::All << Stripes::Unset << false << false << qsl("RCX");
        QTest::newRow("grid all, row 1 under an empty header") << Kind::TableRow << 1 << Grid::All << Stripes::Unset << false << true << qsl("RCXT");
        QTest::newRow("grid all, row 2 under an empty header") << Kind::TableRow << 2 << Grid::All << Stripes::Unset << false << true << qsl("RCX");
        QTest::newRow("stripes, header") << Kind::TableHeader << 0 << Grid::Unset << Stripes::Rows << false << false << qsl("HR");
        QTest::newRow("stripes, row 1") << Kind::TableRow << 1 << Grid::Unset << Stripes::Rows << false << false << qsl("R");
        QTest::newRow("stripes, row 2") << Kind::TableRow << 2 << Grid::Unset << Stripes::Rows << false << false << qsl("SR");
        QTest::newRow("stripes none, row 2") << Kind::TableRow << 2 << Grid::Unset << Stripes::None << false << false << qsl("R");
        QTest::newRow("rowheaders, header") << Kind::TableHeader << 0 << Grid::Unset << Stripes::Unset << true << false << qsl("HR");
        QTest::newRow("rowheaders, row") << Kind::TableRow << 1 << Grid::Unset << Stripes::Unset << true << false << qsl("FR");
    }

    void test_aRowsLookFollowsTheHints()
    {
        QFETCH(TMarkdownBlock::Kind, kind);
        QFETCH(int, row);
        QFETCH(TMarkdownTableHints::Grid, grid);
        QFETCH(TMarkdownTableHints::Stripes, stripes);
        QFETCH(bool, rowHeaders);
        QFETCH(bool, headerEmpty);
        QFETCH(QString, look);
        TMarkdownBlock block;
        block.kind = kind;
        block.row = static_cast<quint32>(row);
        TTableColumns columns;
        columns.hints.grid = grid;
        columns.hints.stripes = stripes;
        columns.hints.rowHeaders = rowHeaders;
        columns.headerEmpty = headerEmpty;
        const TTableRowLook drawn = TTableRowLook::of(block, columns);
        QString letters;
        for (const auto& [part, letter] :
             {std::pair{drawn.header, u'H'}, {drawn.firstCellBold, u'F'}, {drawn.shaded, u'S'}, {drawn.rowLine, u'R'}, {drawn.columnLines, u'C'}, {drawn.box, u'X'}, {drawn.topLine, u'T'}}) {
            if (part) {
                letters.append(QChar(letter));
            }
        }
        QCOMPARE(letters, look);
    }
};

#include "ParagraphLayoutTest.moc"
MUDLET_GROUPED_TEST_MAIN(ParagraphLayoutTest)

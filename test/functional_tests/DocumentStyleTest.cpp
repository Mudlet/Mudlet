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
#include <QFontMetrics>
#include <QtTest/QtTest>

#include "TBuffer.h"
#include "TDocumentStyle.h"
#include "TMarkdown.h"
#include "uiDesign.h"

#include "GroupedTest.h"

class DocumentStyleTest : public QObject
{
    Q_OBJECT

private:
    static QFont mono(const qreal points)
    {
        QFont font(qsl("Bitstream Vera Sans Mono"));
        font.setPointSizeF(points);
        return font;
    }

    static QFont prose(const qreal points)
    {
        QFont font = QApplication::font();
        font.setPointSizeF(points);
        return font;
    }

private slots:
    void test_headingsFollowAScaleThatIsSeen()
    {
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), QColorConstants::White, QColorConstants::Black);
        const QList<qreal> scale = {2.0, 1.5, 1.25, 1.0, 0.875, 0.85};
        for (int level = 1; level <= 6; ++level) {
            QVERIFY2(style.heading(level).bold(), qPrintable(qsl("heading %1 is not bold").arg(level)));
            QCOMPARE(style.heading(level).pointSizeF(), 12 * scale.at(level - 1));
            QCOMPARE(style.headingLineSpacing[level - 1], QFontMetrics(style.heading(level)).lineSpacing());
        }
        QVERIFY(style.headingSpaceAbove > 0);
        QVERIFY(style.headingSpaceAbove < style.bodyLineHeight);
    }

    void test_theQuietHeadingCanStillBeRead_data() { test_tintsSitBetweenTheProfilesColours_data(); }

    void test_theQuietHeadingCanStillBeRead()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        const qreal quiet = uiDesign::contrastRatio(background, style.headingMuted);
        QVERIFY2(quiet >= uiDesign::scmTextMinimumRatio, qPrintable(qsl("%1 is %2:1").arg(style.headingMuted.name()).arg(quiet)));
        QVERIFY2(quiet < uiDesign::contrastRatio(background, foreground), qPrintable(style.headingMuted.name()));
    }

    void test_thePanelsAreSeen_data() { test_tintsSitBetweenTheProfilesColours_data(); }

    // The share of the text's colour mixed into the background: enough to see on black, the band quieter than code
    void test_thePanelsAreSeen()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        const auto share = [&](const QColor& tint) {
            return static_cast<qreal>(tint.red() - background.red()) / (foreground.red() - background.red());
        };
        QVERIFY2(share(style.codePanel) >= 0.115 && share(style.codePanel) <= 0.165, qPrintable(QString::number(share(style.codePanel))));
        QVERIFY2(share(style.tableBand) >= 0.055 && share(style.tableBand) <= 0.085, qPrintable(QString::number(share(style.tableBand))));
        QVERIFY(style.codeSpanPadding >= 2);
        QVERIFY(style.codeSpanPadding < style.monoCellWidth);
    }

    void test_aTablesLinesReachTheContrastAGraphicNeeds_data() { test_tintsSitBetweenTheProfilesColours_data(); }

    void test_aTablesLinesReachTheContrastAGraphicNeeds()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        const qreal line = uiDesign::contrastRatio(background, style.tableLine);
        const qreal header = uiDesign::contrastRatio(background, style.tableHeaderLine);
        QVERIFY2(line >= uiDesign::scmQuietMinimumRatio, qPrintable(qsl("%1 is %2:1").arg(style.tableLine.name()).arg(line)));
        QVERIFY2(header > line, qPrintable(qsl("the header's line is %1:1, the others %2:1").arg(header).arg(line)));
        QVERIFY2(line < uiDesign::contrastRatio(background, foreground), "a table's lines are as loud as its text");
    }

    void test_tintsSitBetweenTheProfilesColours_data()
    {
        QTest::addColumn<QColor>("foreground");
        QTest::addColumn<QColor>("background");
        QTest::newRow("light on dark") << QColor(QColorConstants::LightGray) << QColor(QColorConstants::Black);
        QTest::newRow("dark on light") << QColor(QColorConstants::Black) << QColor(QColorConstants::White);
    }

    void test_tintsSitBetweenTheProfilesColours()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        QCOMPARE(style.foreground, foreground);
        QCOMPARE(style.background, background);
        for (const QColor& tint : {style.codePanel, style.quoteBar, style.rule}) {
            QVERIFY2(tint != background && tint != foreground, qPrintable(tint.name()));
        }
        QVERIFY2(uiDesign::contrastRatio(style.foreground, style.codePanel) >= uiDesign::scmTextMinimumRatio,
                 qPrintable(qsl("code text on its panel is %1:1").arg(uiDesign::contrastRatio(style.foreground, style.codePanel))));
        QVERIFY(uiDesign::contrastRatio(style.background, style.quoteBar) > uiDesign::contrastRatio(style.background, style.codePanel));
    }

    void test_measuresFollowTheFonts()
    {
        const TDocumentStyle small = TDocumentStyle::make(mono(10), prose(10), QColorConstants::White, QColorConstants::Black);
        const TDocumentStyle large = TDocumentStyle::make(mono(20), prose(20), QColorConstants::White, QColorConstants::Black);
        QVERIFY(large.bodyLineHeight > small.bodyLineHeight);
        QVERIFY(large.listIndent > small.listIndent);
        QVERIFY(large.monoCellWidth > small.monoCellWidth);
        QCOMPARE(small.bodyLineHeight, QFontMetrics(small.prose).lineSpacing());
        QCOMPARE(small.monoCellWidth, QFontMetrics(small.mono).averageCharWidth());
        QCOMPARE(small.monoCellHeight, QFontMetrics(small.mono).height());
        QCOMPARE(small.timeStampWidth, QFontMetrics(small.mono).horizontalAdvance(TBuffer::smTimeStampFormat));
        QCOMPARE(small.blankHeight, small.bodyLineHeight / 2);
        QCOMPARE(small.listIndent, small.quoteIndent);
    }
    void test_theTableTintsLieBetweenTheProfilesColours()
    {
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), QColorConstants::LightGray, QColorConstants::Black);
        for (const QColor& tint : {style.tableHeaderLine, style.tableLine}) {
            QVERIFY2(tint != style.background && tint != style.foreground, qPrintable(tint.name()));
        }
        QVERIFY(uiDesign::contrastRatio(style.background, style.tableLine) < uiDesign::contrastRatio(style.background, style.tableHeaderLine));
        const TDocumentStyle other = TDocumentStyle::make(mono(12), prose(12), QColorConstants::Black, QColorConstants::White);
        QVERIFY(other.tableHeaderLine != style.tableHeaderLine);
        QVERIFY(other.tableLine != style.tableLine);
        for (const TDocumentStyle& profile : {style, other}) {
            const QColor band = profile.tableBand;
            QVERIFY2(band != profile.background && band != profile.foreground && band != profile.tableLine, qPrintable(band.name()));
            QVERIFY(uiDesign::contrastRatio(profile.background, band) < uiDesign::contrastRatio(profile.background, profile.tableLine));
        }
    }

    void test_theCaretsTintIsBetweenTheTextAndTheBackground()
    {
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), QColorConstants::LightGray, QColorConstants::Black);
        QVERIFY2(style.caret != style.background && style.caret != style.foreground, qPrintable(style.caret.name()));
        QVERIFY(uiDesign::contrastRatio(style.background, style.caret) > uiDesign::contrastRatio(style.background, style.tableLine));
        const TDocumentStyle other = TDocumentStyle::make(mono(12), prose(12), QColorConstants::Black, QColorConstants::White);
        QVERIFY(other.caret != style.caret);
    }

    void test_theTableMeasuresFollowTheProseFont()
    {
        const TDocumentStyle small = TDocumentStyle::make(mono(12), prose(10), QColorConstants::White, QColorConstants::Black);
        const TDocumentStyle large = TDocumentStyle::make(mono(12), prose(24), QColorConstants::White, QColorConstants::Black);
        QVERIFY(small.tableCellPadding > 0);
        QVERIFY(small.tableRowPadding >= 2);
        QVERIFY(small.tableMinimumColumn > 0);
        QVERIFY(large.tableCellPadding > small.tableCellPadding);
        QVERIFY(large.tableRowPadding > small.tableRowPadding);
        QVERIFY(large.tableMinimumColumn > small.tableMinimumColumn);
    }

    void test_markColours_data()
    {
        QTest::addColumn<QColor>("foreground");
        QTest::addColumn<QColor>("background");
        QTest::newRow("dark profile") << QColor(QColorConstants::LightGray) << QColor(QColorConstants::Black);
        QTest::newRow("light profile") << QColor(QColorConstants::Black) << QColor(QColorConstants::White);
    }

    void test_markColours()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        using Kind = TMarkdownMark::Kind;
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        auto colourOf = [&](const Kind kind) {
            TMarkdownMark mark;
            mark.kind = kind;
            return style.markColor(mark);
        };
        const QColor ok = colourOf(Kind::Ok);
        const QColor warn = colourOf(Kind::Warn);
        const QColor error = colourOf(Kind::Error);
        const QColor info = colourOf(Kind::Info);
        const QColor neutral = colourOf(Kind::Neutral);
        // The hues a player expects: ok green, info blue, warn amber, error red, neutral grey
        auto hueOf = [](const QColor& colour) {
            return colour.hslHueF();
        };
        QVERIFY2(hueOf(ok) > 0.25 && hueOf(ok) < 0.45, qPrintable(ok.name()));
        QVERIFY2(hueOf(info) > 0.5 && hueOf(info) < 0.7, qPrintable(info.name()));
        QVERIFY2(hueOf(warn) > 0.04 && hueOf(warn) < 0.16, qPrintable(warn.name()));
        QVERIFY2(hueOf(error) < 0.04 || hueOf(error) > 0.96, qPrintable(error.name()));
        // A red walked into grey has no hue at all, which the line above would let pass
        QVERIFY2(error.hslSaturationF() > 0.3, qPrintable(error.name()));
        QVERIFY2(neutral.hslSaturationF() < 0.1, qPrintable(neutral.name()));
        QCOMPARE(colourOf(Kind::Busy), foreground);
        // As readable as text, so a dot stands out on the page rather than sitting quietly in it
        for (const QColor& colour : {ok, warn, error, neutral, info}) {
            QVERIFY2(uiDesign::contrastRatio(colour, background) >= uiDesign::scmTextMinimumRatio, qPrintable(colour.name()));
        }
        TMarkdownMark forced;
        forced.kind = Kind::Color;
        forced.color = qRgb(0xff, 0x88, 0x00);
        QCOMPARE(style.markColor(forced), QColor(0xff, 0x88, 0x00)); // theme-fixed: the colour a game sends, as sent
        // The dot in the first cell, and the second a gap before the text
        QCOMPARE(style.markGutterWidth, 2 * style.monoCellWidth);
        QCOMPARE(style.markColumn, style.monoCellWidth / 2);
        // Even, so the dot and the joining line, two pixels wide, share a middle on a pixel boundary
        QVERIFY(style.markDotSize >= 8);
        QCOMPARE(style.markDotSize % 2, 0);
        QCOMPARE(style.markLineWidth, 2);
        // A mark that is not text still has to be seen: WCAG's 3:1 for graphics
        QVERIFY2(uiDesign::contrastRatio(style.markLine, background) >= uiDesign::scmQuietMinimumRatio, qPrintable(style.markLine.name()));
    }

    // A ring is told from the filled circle of ok, info and a game's colour by its hole, which must read as one even at a
    // small font
    void test_theBusyRingHasAHole()
    {
        for (const qreal points : {7.0, 10.0, 12.0, 20.0}) {
            const TDocumentStyle style = TDocumentStyle::make(mono(points), prose(points), QColorConstants::White, QColorConstants::Black);
            QVERIFY2(style.markDotSize >= 8, qPrintable(QString::number(points)));
            QVERIFY2(style.markDotSize - 2 * style.markRingWidth >= 3, qPrintable(QString::number(points)));
        }
    }
};

#include "DocumentStyleTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentStyleTest)

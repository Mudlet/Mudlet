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

#include <algorithm>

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

    // Strong and dim text, on dark and light, and a pair that differs in one channel only
    static void addProfiles()
    {
        QTest::addColumn<QColor>("foreground");
        QTest::addColumn<QColor>("background");
        QTest::newRow("light on dark") << QColor(QColorConstants::LightGray) << QColor(QColorConstants::Black);
        QTest::newRow("dark on light") << QColor(QColorConstants::Black) << QColor(QColorConstants::White);
        QTest::newRow("grey on black") << QColor(160, 160, 160) << QColor(QColorConstants::Black);
        QTest::newRow("mid grey on black") << QColor(128, 128, 128) << QColor(QColorConstants::Black);
        QTest::newRow("solarized dark") << QColor(0x83, 0x94, 0x96) << QColor(0x00, 0x2b, 0x36);
        QTest::newRow("solarized light") << QColor(0x65, 0x7b, 0x83) << QColor(0xfd, 0xf6, 0xe3);
        QTest::newRow("green on black") << QColor(0, 255, 0) << QColor(QColorConstants::Black);
        QTest::newRow("dim on black") << QColor(0x70, 0x70, 0x70) << QColor(QColorConstants::Black);
        // Text that only just reaches the 4.5:1 text needs
        QTest::newRow("barely readable on black") << QColor(0x7a, 0x7a, 0x7a) << QColor(QColorConstants::Black);
        QTest::newRow("grey on grey") << QColor(0x80, 0x80, 0x80) << QColor(0x30, 0x30, 0x30);
        QTest::newRow("white on blue") << QColor(QColorConstants::White) << QColor(1, 1, 255);
        // Text that is itself below the 3:1 a graphic needs
        QTest::newRow("faint grey on grey") << QColor(0x60, 0x60, 0x60) << QColor(0x30, 0x30, 0x30);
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

    void test_theQuietHeadingCanStillBeRead_data() { addProfiles(); }

    // As readable as text has to be, or as the profile's own text where that is dimmer, and never louder than it
    void test_theQuietHeadingCanStillBeRead()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        const qreal text = uiDesign::contrastRatio(background, foreground);
        const qreal quiet = uiDesign::contrastRatio(background, style.headingMuted);
        QVERIFY2(quiet >= std::min(uiDesign::scmTextMinimumRatio, text) - 0.01, qPrintable(qsl("%1 is %2:1, the text %3:1").arg(style.headingMuted.name()).arg(quiet).arg(text)));
        QVERIFY2(quiet <= text + 0.01, qPrintable(qsl("%1 is %2:1, louder than the text at %3:1").arg(style.headingMuted.name()).arg(quiet).arg(text)));
        if (text >= 7) {
            QVERIFY2(quiet < text - 1, qPrintable(qsl("%1 is %2:1, as loud as the text at %3:1").arg(style.headingMuted.name()).arg(quiet).arg(text)));
        }
    }

    void test_thePanelsAreSeen_data() { addProfiles(); }

    // Code's panel mixes 12 to 16 parts in a hundred of the text's colour into the background, which is what shows on
    // black, wherever code's text stays readable on it, and fewer, down to none, elsewhere; a table's band is told from
    // the page by 1.3:1, on a light background as on a dark one, and by less where a row's text could not be read on that
    void test_thePanelsAreSeen()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        const auto mixed = [&](const qreal share) {
            return uiDesign::contrastRatio(background, uiDesign::blend(background, foreground, share));
        };
        const qreal panel = uiDesign::contrastRatio(background, style.codePanel);
        const qreal band = uiDesign::contrastRatio(background, style.tableBand);
        const bool affordsTheFullPanel = uiDesign::contrastRatio(uiDesign::blend(background, foreground, 0.14), foreground) >= uiDesign::scmTextMinimumRatio;
        QVERIFY2(panel >= (affordsTheFullPanel ? mixed(0.12) : 1.0) && panel <= mixed(0.16), qPrintable(qsl("the panel %1 is %2:1").arg(style.codePanel.name()).arg(panel)));
        // A band takes from the text's contrast what it has against the page: text at 6.5:1 keeps the 4.5:1 it needs on
        // the full band, and dimmer text gets the band it can spare, to within a step of the walk
        const qreal text = uiDesign::contrastRatio(background, foreground);
        const qreal least = text >= 6.5 ? 1.3 : std::max(1.0, text / uiDesign::scmTextMinimumRatio - 0.05);
        QVERIFY2(band >= least && band <= 1.4, qPrintable(qsl("the band %1 is %2:1, the text %3:1").arg(style.tableBand.name()).arg(band).arg(text)));
        QVERIFY(style.codeSpanPadding >= 2);
        QVERIFY(style.codeSpanPadding < style.monoCellWidth);
    }

    void test_codesTextKeepsItsContrastOnThePanel_data() { addProfiles(); }

    // The 4.5:1 text needs, or where the profile's own text falls short of that, all it has on the page
    void test_codesTextKeepsItsContrastOnThePanel()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        const qreal onPage = uiDesign::contrastRatio(background, foreground);
        for (const QColor& surface : {style.codePanel, style.tableBand, style.bandCodePanel}) {
            const qreal onSurface = uiDesign::contrastRatio(surface, foreground);
            QVERIFY2(onSurface >= std::min(uiDesign::scmTextMinimumRatio, onPage) - 0.01, qPrintable(qsl("text is %1:1 on %2, %3:1 on the page").arg(onSurface).arg(surface.name()).arg(onPage)));
        }
    }

    void test_theQuietHeadingCanBeReadOnCodesPanel_data() { addProfiles(); }

    // A code span in a quiet heading has the panel behind the quiet colour
    void test_theQuietHeadingCanBeReadOnCodesPanel()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        const qreal quiet = uiDesign::contrastRatio(style.codePanel, style.headingMuted);
        const qreal text = uiDesign::contrastRatio(style.codePanel, foreground);
        QVERIFY2(quiet >= std::min(uiDesign::scmTextMinimumRatio, text) - 0.01, qPrintable(qsl("%1 on the panel is %2:1, the text %3:1").arg(style.headingMuted.name()).arg(quiet).arg(text)));
    }

    void test_aTablesLinesShowOnAStripedRow_data() { addProfiles(); }

    // A striped row has the band behind the lines
    void test_aTablesLinesShowOnAStripedRow()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        const qreal line = uiDesign::contrastRatio(style.tableBand, style.tableLine);
        const qreal text = uiDesign::contrastRatio(style.tableBand, foreground);
        QVERIFY2(line >= std::min(uiDesign::scmQuietMinimumRatio, text) - 0.01, qPrintable(qsl("%1 on the band is %2:1, the text %3:1").arg(style.tableLine.name()).arg(line).arg(text)));
    }

    void test_aTablesLinesReachTheContrastAGraphicNeeds_data() { addProfiles(); }

    // 3:1, or the text's own contrast where the profile's text is dimmer than that; never louder than the text, and
    // the header's line never the weaker
    void test_aTablesLinesReachTheContrastAGraphicNeeds()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        const qreal text = uiDesign::contrastRatio(background, foreground);
        const qreal line = uiDesign::contrastRatio(background, style.tableLine);
        const qreal header = uiDesign::contrastRatio(background, style.tableHeaderLine);
        const QString found = qsl("lines %1 at %2:1, the header's %3 at %4:1, text %5:1").arg(style.tableLine.name()).arg(line).arg(style.tableHeaderLine.name()).arg(header).arg(text);
        QVERIFY2(line >= std::min(uiDesign::scmQuietMinimumRatio, text) - 0.01, qPrintable(found));
        QVERIFY2(header >= line, qPrintable(found));
        QVERIFY2(header <= text + 0.01, qPrintable(found));
        if (text >= 7) {
            QVERIFY2(header > line && line < text - 1, qPrintable(found));
        }
    }

    void test_aQuotesBarAndARuleReachTheContrastAGraphicNeeds_data() { addProfiles(); }

    void test_aQuotesBarAndARuleReachTheContrastAGraphicNeeds()
    {
        QFETCH(QColor, foreground);
        QFETCH(QColor, background);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), prose(12), foreground, background);
        const qreal text = uiDesign::contrastRatio(background, foreground);
        for (const QColor& tint : {style.quoteBar, style.rule}) {
            const qreal drawn = uiDesign::contrastRatio(background, tint);
            const QString found = qsl("%1 is %2:1, the text %3:1").arg(tint.name()).arg(drawn).arg(text);
            QVERIFY2(drawn >= std::min(uiDesign::scmQuietMinimumRatio, text) - 0.01, qPrintable(found));
            QVERIFY2(drawn <= text + 0.01, qPrintable(found));
            // No louder than it needs to be: a step past 3:1, or the share it starts from where that is already more
            const qreal starting = uiDesign::contrastRatio(background, uiDesign::blend(background, foreground, 0.35));
            QVERIFY2(drawn <= std::max(uiDesign::scmQuietMinimumRatio + 0.25, starting + 0.01), qPrintable(found));
        }
    }

    // Host::setDisplayFontFromString() takes a font given in pixels
    void test_headingsStepDownFromAFontSizedInPixels()
    {
        QFont pixels = QApplication::font();
        pixels.setPixelSize(20);
        const TDocumentStyle style = TDocumentStyle::make(mono(12), pixels, QColorConstants::White, QColorConstants::Black);
        QVERIFY(style.heading(1).pixelSize() > style.heading(2).pixelSize());
        QVERIFY(style.heading(2).pixelSize() > 20);
        QCOMPARE(style.heading(3).pixelSize(), 25);
        QCOMPARE(style.heading(4).pixelSize(), 20);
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
        // The 3:1 a graphic needs to be seen
        QVERIFY(uiDesign::contrastRatio(style.background, style.caret) >= uiDesign::scmQuietMinimumRatio);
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

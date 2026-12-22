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

#include "TDocumentStyle.h"

#include "TBuffer.h"
#include "TMarkdown.h"
#include "uiDesign.h"

#include <QFontMetrics>
#include <QFontMetricsF>

#include <algorithm>

namespace {

// The least share of the text's colour, and no less than wanted, that mixed into the background reaches the ratio
// against the surface it is drawn on. It ends at the text's own colour, so where a profile's text is dim no tint is
// louder than the text.
qreal shareReaching(const QColor& surface, const QColor& background, const QColor& foreground, const qreal ratio, const qreal wanted)
{
    for (int percent = qRound(wanted * 100); percent < 100; ++percent) {
        if (uiDesign::contrastRatio(surface, uiDesign::blend(background, foreground, percent / 100.0)) >= ratio) {
            return percent / 100.0;
        }
    }
    return 1.0;
}

// The most of the text's colour, from wanted down to none, that mixed into the background leaves the text at the
// ratio on the panel it makes
qreal shareKeeping(const QColor& background, const QColor& foreground, const qreal ratio, const qreal wanted)
{
    for (int percent = qRound(wanted * 100); percent > 0; --percent) {
        if (uiDesign::contrastRatio(uiDesign::blend(background, foreground, percent / 100.0), foreground) >= ratio) {
            return percent / 100.0;
        }
    }
    return 0.0;
}

} // namespace

TDocumentStyle TDocumentStyle::make(const QFont& displayFont, const QFont& proseFont, const QColor& foreground, const QColor& background)
{
    TDocumentStyle style;
    style.mono = displayFont;
    style.prose = proseFont;
    style.foreground = foreground;
    style.background = background;
    // Strong enough to show on a black background, and weaker, down to none, where that would take code's text below what
    // text needs
    const qreal panelShare = shareKeeping(background, foreground, uiDesign::scmTextMinimumRatio, 0.14);
    style.codePanel = uiDesign::blend(background, foreground, panelShare);
    // Read on the panel too, which a code span in the heading puts behind it
    style.headingMuted = uiDesign::blend(background, foreground, shareReaching(style.codePanel, background, foreground, uiDesign::scmTextMinimumRatio, 0.6));
    // The 3:1 a graphic needs to be seen
    style.quoteBar = uiDesign::blend(background, foreground, shareReaching(background, background, foreground, uiDesign::scmQuietMinimumRatio, 0.35));
    style.rule = style.quoteBar;
    // A contrast with the page, not a fixed share of the text's colour, which shows less on a dark background than on a
    // light one; less, down to none, where that would take a row's text below what text needs
    const qreal bandShare = shareKeeping(background, foreground, uiDesign::scmTextMinimumRatio, shareReaching(background, background, foreground, 1.3, 0.08));
    style.tableBand = uiDesign::blend(background, foreground, bandShare);
    style.bandCodePanel = uiDesign::blend(style.tableBand, foreground, shareKeeping(style.tableBand, foreground, uiDesign::scmTextMinimumRatio, 0.14));
    // Against the band, which a striped row puts behind the lines
    const qreal lineShare = shareReaching(style.tableBand, background, foreground, uiDesign::scmQuietMinimumRatio, 0.3);
    style.tableLine = uiDesign::blend(background, foreground, lineShare);
    style.tableHeaderLine = uiDesign::blend(background, foreground, std::min(1.0, std::max(0.6, lineShare + 0.15)));
    style.caret = uiDesign::blend(background, foreground, 0.5);
    style.markLine = uiDesign::readableOn(background, style.quoteBar, foreground, uiDesign::scmQuietMinimumRatio);
    // theme-fixed: the grid's timestamp ink and search highlight, so the two views of a console agree
    style.timeStamp = QColor(200, 150, 0);
    style.foundForeground = QColorConstants::Black;
    style.foundBackground = QColorConstants::Yellow;

    const QFontMetrics proseMetrics(proseFont);
    const QFontMetrics monoMetrics(displayFont);
    style.bodyLineHeight = proseMetrics.lineSpacing();
    style.monoCellWidth = monoMetrics.averageCharWidth();
    style.monoAdvance = QFontMetricsF(displayFont).horizontalAdvance(QChar('0'));
    style.monoCellHeight = monoMetrics.height();
    style.blankHeight = style.bodyLineHeight / 2;
    style.headingSpaceAbove = style.bodyLineHeight / 2;
    style.taskBoxSize = std::max(6, qRound(QFontMetricsF(proseFont).capHeight()));
    style.ruleHeight = style.bodyLineHeight / 2;
    style.columnWidth = QFontMetricsF(proseFont).horizontalAdvance(QChar('0'));
    style.listIndent = 2 * proseMetrics.horizontalAdvance(QChar('0'));
    style.quoteIndent = style.listIndent;
    style.sideMargin = style.monoCellWidth / 2;
    style.codeSpanPadding = std::max(2, style.monoCellWidth / 4);
    style.timeStampWidth = monoMetrics.horizontalAdvance(TBuffer::smTimeStampFormat);
    style.markGutterWidth = 2 * style.monoCellWidth;
    style.markColumn = style.monoCellWidth / 2;
    style.markDotSize = std::max(8, static_cast<int>(style.monoCellWidth * 0.75));
    style.markDotSize += style.markDotSize % 2;
    style.markRingWidth = std::max(2, style.markDotSize / 5);
    style.disclosureWidth = TMarkdownParser::csmSummaryMarkerLength * style.columnWidth;
    style.disclosureSize = style.markDotSize;
    style.sectionIndent = style.disclosureWidth;
    style.monoLineSpacing = monoMetrics.lineSpacing();
    style.proseAverageWidth = proseMetrics.averageCharWidth();
    style.tableCellPadding = proseMetrics.horizontalAdvance(QChar('0'));
    style.tableRowPadding = std::max(2, style.bodyLineHeight / 6);
    style.tableMinimumColumn = 5 * style.proseAverageWidth;
    for (int level = 1; level <= 6; ++level) {
        const QFontMetrics headingMetrics(style.heading(level));
        style.headingLineSpacing[level - 1] = headingMetrics.lineSpacing();
        style.headingAverageWidth[level - 1] = headingMetrics.averageCharWidth();
    }
    return style;
}

QColor TDocumentStyle::markColor(const TMarkdownMark& mark) const
{
    const bool darkPage = background.lightness() < 128;
    // As readable as the text, so a dot stands out from the page rather than sitting quietly in it
    auto walked = [&](const QColor& wanted) {
        return uiDesign::readableOn(background, wanted, foreground, uiDesign::scmTextMinimumRatio);
    };
    // The hues players know from elsewhere: green for done, blue for information. Error and warn have shapes of their own,
    // so ok may be green beside a red error
    switch (mark.kind) {
    case TMarkdownMark::Kind::Ok:
        return walked(uiDesign::stateColor(uiDesign::scmStateHue_update, darkPage));
    case TMarkdownMark::Kind::Info:
        return walked(uiDesign::stateColor(uiDesign::scmStateHue_ok, darkPage));
    case TMarkdownMark::Kind::Warn:
        return walked(uiDesign::stateColor(uiDesign::scmStateHue_warning, darkPage));
    case TMarkdownMark::Kind::Error:
        return walked(uiDesign::stateColor(uiDesign::scmStateHue_error, darkPage));
    case TMarkdownMark::Kind::Neutral:
        return walked(uiDesign::blend(background, foreground, 0.5));
    case TMarkdownMark::Kind::Color:
        // theme-fixed: a colour the game chose, shown as it was sent
        return QColor(mark.color);
    case TMarkdownMark::Kind::Busy:
    case TMarkdownMark::Kind::None:
        break;
    }
    return foreground;
}

QFont TDocumentStyle::heading(const int level) const
{
    static constexpr qreal scale[6] = {2.0, 1.5, 1.25, 1.0, 0.875, 0.85};
    QFont font = prose;
    font.setBold(true);
    const qreal ratio = scale[std::clamp(level, 1, 6) - 1];
    // A font set in pixels has a point size of -1, which Qt would refuse
    if (prose.pixelSize() > 0) {
        font.setPixelSize(qRound(prose.pixelSize() * ratio));
    } else {
        font.setPointSizeF(prose.pointSizeF() * ratio);
    }
    return font;
}

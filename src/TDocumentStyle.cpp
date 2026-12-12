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

TDocumentStyle TDocumentStyle::make(const QFont& displayFont, const QFont& proseFont, const QColor& foreground, const QColor& background)
{
    TDocumentStyle style;
    style.mono = displayFont;
    style.prose = proseFont;
    style.foreground = foreground;
    style.background = background;
    style.codePanel = uiDesign::blend(background, foreground, 0.08);
    style.quoteBar = uiDesign::blend(background, foreground, 0.35);
    style.rule = style.quoteBar;
    style.tableHeaderLine = style.quoteBar;
    style.tableLine = uiDesign::blend(background, foreground, 0.15);
    style.tableBand = uiDesign::blend(background, foreground, 0.07);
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
    style.taskBoxSize = std::max(6, qRound(QFontMetricsF(proseFont).capHeight()));
    style.ruleHeight = style.bodyLineHeight / 2;
    style.columnWidth = QFontMetricsF(proseFont).horizontalAdvance(QChar('0'));
    style.listIndent = 2 * proseMetrics.horizontalAdvance(QChar('0'));
    style.quoteIndent = style.listIndent;
    style.sideMargin = style.monoCellWidth / 2;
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
    for (int level = 1; level <= 3; ++level) {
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
    QFont font = prose;
    font.setBold(true);
    const uiDesign::TypeStep step = level == 1 ? uiDesign::TypeStep::Display : (level == 2 ? uiDesign::TypeStep::Title : uiDesign::TypeStep::Body);
    // The steps are sized against the application's font; the ratio between them is what carries over to the prose font
    const qreal ratio = static_cast<qreal>(uiDesign::typeSize(step)) / uiDesign::typeSize(uiDesign::TypeStep::Body);
    // A font set in pixels has a point size of -1, which Qt would refuse
    if (prose.pixelSize() > 0) {
        font.setPixelSize(qRound(prose.pixelSize() * ratio));
    } else {
        font.setPointSizeF(prose.pointSizeF() * ratio);
    }
    return font;
}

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
    style.ruleHeight = style.bodyLineHeight / 2;
    style.listIndent = 2 * proseMetrics.horizontalAdvance(QChar('0'));
    style.quoteIndent = style.listIndent;
    style.sideMargin = style.monoCellWidth / 2;
    style.timeStampWidth = monoMetrics.horizontalAdvance(TBuffer::smTimeStampFormat);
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

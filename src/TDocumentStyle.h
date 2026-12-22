#ifndef MUDLET_TDOCUMENTSTYLE_H
#define MUDLET_TDOCUMENTSTYLE_H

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

#include <QColor>
#include <QFont>

struct TMarkdownMark;

// The fonts, tints and measures a document view draws with, worked out from the profile's display font, which prose
// uses too, and its colours, and made again when any of them changes
struct TDocumentStyle
{
    static TDocumentStyle make(const QFont& displayFont, const QFont& proseFont, const QColor& foreground, const QColor& background);
    // Bold prose, scaled for each level by the sizes GitHub draws its headings at
    QFont heading(int level) const;
    // Walked to the text's contrast on the background, so a mark stands out; a game's own colour is drawn as sent
    QColor markColor(const TMarkdownMark& mark) const;

    QFont mono;
    QFont prose;
    QColor foreground;
    QColor background;
    QColor codePanel;
    // A sixth level heading, all but the fifth's size and so told from it by colour, as GitHub does; only where the
    // game sent no colour for it
    QColor headingMuted;
    QColor quoteBar;
    QColor rule;
    QColor timeStamp;
    QColor foundForeground;
    QColor foundBackground;
    // Under a table's header, and the one for its other lines, fainter wherever the profile's text is strong enough
    // to leave room: under each row, between columns and round a box
    QColor tableHeaderLine;
    QColor tableLine;
    // Behind every second row of a table the game asked to have striped
    QColor tableBand;
    // Code's panel on a striped row, as far from the band as codePanel is from the page
    QColor bandCodePanel;
    // Behind the caret's character, and the block drawn where it has none
    QColor caret;
    // The line joining the marks of messages that follow one another, walked to the 3:1 a graphic needs to be seen
    QColor markLine;
    int markLineWidth = 2;
    int bodyLineHeight = 0;
    // One cell of the display font, as the grid measures it: what the console reports to the game and to scripts
    int monoCellWidth = 0;
    // A glyph's own advance, which the text is drawn at; monoCellWidth is a whole-pixel average and can be short of it
    qreal monoAdvance = 0;
    int monoCellHeight = 0;
    int blankHeight = 0;
    int headingSpaceAbove = 0;
    // Left and right of a code span's text, inside its panel
    int codeSpanPadding = 0;
    // A task item's box, a capital letter high
    int taskBoxSize = 0;
    int ruleHeight = 0;
    // One column of the grid in the page's font, unrounded so many columns add up
    qreal columnWidth = 0;
    // Per level of list or of quote
    int listIndent = 0;
    int quoteIndent = 0;
    int quoteBarWidth = 3;
    // Left and right of the text
    int sideMargin = 0;
    int timeStampWidth = 0;
    // The room a marked message leaves right of the timestamps, for the dot and a clear cell after it; other text
    // keeps its place
    int markGutterWidth = 0;
    // Where the dot's middle falls, a pixel boundary counted from the gutter's left edge
    int markColumn = 0;
    // Even, so the dot and the joining line share a middle on a pixel boundary
    int markDotSize = 0;
    // The busy ring's stroke, which leaves a hole that reads as one at any size
    int markRingWidth = 0;
    // The room a section's summary leaves before its text, where the grid writes its marker, and the box the triangle
    // is drawn in at the left of it
    qreal disclosureWidth = 0;
    int disclosureSize = 0;
    // How far a section's lines stand in: under the first letter of its summary
    qreal sectionIndent = 0;
    // Either side of a table cell's text, and above and below it
    int tableCellPadding = 0;
    int tableRowPadding = 0;
    // Below this share of the room, a table is drawn as sent instead
    int tableMinimumColumn = 0;
    // Line spacing and average character width of the display font and of each level of heading,
    // so a paragraph's height can be estimated without measuring its font each time
    int monoLineSpacing = 0;
    int proseAverageWidth = 0;
    int headingLineSpacing[6] = {};
    int headingAverageWidth[6] = {};
};

#endif // MUDLET_TDOCUMENTSTYLE_H

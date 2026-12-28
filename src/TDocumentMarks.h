#ifndef MUDLET_TDOCUMENTMARKS_H
#define MUDLET_TDOCUMENTMARKS_H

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

#include "TMarkdown.h"

#include <QString>

class TBuffer;
class TParagraphIndex;

struct TMarkGutter
{
    // Kind::None for a paragraph of no marked message, which shows nothing
    TMarkdownMark mark;
    // No paragraph of its message that takes room comes before it, after any line not of the message
    bool dot = false;
    // For the dot's paragraph: a line from the top edge to the dot when the message before is marked, and from the dot to
    // the bottom edge when the one after is. A later paragraph sets both alike and draws the line from edge to edge.
    bool lineAbove = false;
    bool lineBelow = false;
};

namespace documentMarks {
// What the paragraph whose rows run from head to last draws beside it.
// index: the drawing view's heights, which say which rows take no room; without it, the rows a fitted table gives none
TMarkGutter gutterFor(const TBuffer& buffer, int head, int last, const TParagraphIndex* index = nullptr);
// Whether the row belongs to a marked message, which leaves markGutterWidth for the mark
bool rowMarked(const TBuffer& buffer, int row);
// The words a screen reader says for a mark; empty for none
QString spokenName(const TMarkdownMark& mark);
// Said when the mark of the message under the caret is taken away
QString spokenRemoval();
// The most rows of a message walked, for each paragraph drawn, to find where it ends; a longer message is joined to
// neither of its neighbours, from either side
inline constexpr int scmJoinWalkLimit = 1024;
} // namespace documentMarks

#endif // MUDLET_TDOCUMENTMARKS_H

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

// What one paragraph shows in the mark gutter
struct TMarkGutter
{
    // Kind::None for a paragraph of no marked message, which shows nothing
    TMarkdownMark mark;
    // The paragraph starts its message, as far as the buffer still has it
    bool dot = false;
    // A line to the top, joining the marked message before, and to the bottom, joining the one after
    bool lineAbove = false;
    bool lineBelow = false;
};

namespace documentMarks {
// For the paragraph whose rows run from head to last
TMarkGutter gutterFor(const TBuffer& buffer, int head, int last);
// Whether any of the rows belongs to a marked message
bool anyMark(const TBuffer& buffer, int firstRow, int lastRow);
// The words a screen reader says for a mark; empty for none
QString spokenName(const TMarkdownMark& mark);
// How far down a long message is followed to find the one after it
inline constexpr int scmJoinWalkLimit = 4096;
} // namespace documentMarks

#endif // MUDLET_TDOCUMENTMARKS_H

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

#include "TDocumentMarks.h"

#include "TBuffer.h"
#include "TParagraphIndex.h"

#include <QCoreApplication>

namespace {

quint32 messageOf(const TBuffer& buffer, const int row)
{
    const TMarkdownBlock* block = buffer.markdownBlock(row);
    return block ? block->message : 0;
}

TMarkdownMark markOf(const TBuffer& buffer, const quint32 message)
{
    return message && buffer.markdown() ? buffer.markdown()->mMessages.mark(message) : TMarkdownMark();
}

bool marked(const TBuffer& buffer, const quint32 message)
{
    return markOf(buffer, message).kind != TMarkdownMark::Kind::None;
}

// A dot on a row of no height would not show. The view knows the heights; without it, a fitted table's empty header and
// delimiter are the rows drawn with none
bool takesNoRoom(const TBuffer& buffer, const int row, const TParagraphIndex* index)
{
    if (index && row < index->rowCount()) {
        return index->height(row) == 0;
    }
    const TMarkdownBlock* block = buffer.markdownBlock(row);
    return block && (block->kind == TMarkdownBlock::Kind::TableDelimiter || (block->kind == TMarkdownBlock::Kind::TableHeader && block->emptyTableHeader()));
}

// The row after the end of the message that row is in, or -1 for a message longer than the walk allows, so every
// paragraph of a message comes to the same answer
int rowAfter(const TBuffer& buffer, const int row, const quint32 message)
{
    // A paragraph at a time: messageOf() walks back to its row's paragraph head, so asking it of every row of a long
    // wrapped paragraph walks that paragraph again for each one
    int first = buffer.paragraphHead(row);
    while (first > 0) {
        const int previous = buffer.paragraphHead(first - 1);
        if (messageOf(buffer, previous) != message) {
            break;
        }
        first = previous;
        if (row - first >= documentMarks::scmJoinWalkLimit) {
            return -1;
        }
    }
    const int rows = static_cast<int>(buffer.lineBuffer.size());
    int down = buffer.paragraphLast(row) + 1;
    while (down < rows && messageOf(buffer, down) == message) {
        down = buffer.paragraphLast(down) + 1;
        if (down - first - 1 >= documentMarks::scmJoinWalkLimit) {
            return -1;
        }
    }
    return down - first - 1 >= documentMarks::scmJoinWalkLimit ? -1 : down;
}

} // namespace

namespace documentMarks {

TMarkGutter gutterFor(const TBuffer& buffer, const int head, const int last, const TParagraphIndex* index)
{
    TMarkGutter gutter;
    const quint32 message = messageOf(buffer, head);
    gutter.mark = markOf(buffer, message);
    if (gutter.mark.kind == TMarkdownMark::Kind::None) {
        return gutter;
    }
    // A paragraph at a time, as rowAfter() goes: a wrapped paragraph's rows take no room, and messageOf() walks each back
    int above = head > 0 ? buffer.paragraphHead(head - 1) : -1;
    while (above >= 0 && messageOf(buffer, above) == message && takesNoRoom(buffer, above, index)) {
        above = above > 0 ? buffer.paragraphHead(above - 1) : -1;
    }
    const quint32 before = above >= 0 ? messageOf(buffer, above) : 0;
    gutter.dot = before != message && !takesNoRoom(buffer, head, index);
    const int after = rowAfter(buffer, last, message);
    // A message too long to walk is joined to neither neighbour, and both of them see the same
    const bool walkable = after >= 0;
    const bool joinedBefore = gutter.dot && walkable && marked(buffer, before) && rowAfter(buffer, above, before) >= 0;
    const bool joinedNext = walkable && after < static_cast<int>(buffer.lineBuffer.size()) && marked(buffer, messageOf(buffer, after)) && rowAfter(buffer, after, messageOf(buffer, after)) >= 0;

    gutter.lineAbove = gutter.dot ? joinedBefore : joinedNext;
    gutter.lineBelow = joinedNext;
    return gutter;
}

bool rowMarked(const TBuffer& buffer, const int row)
{
    return marked(buffer, messageOf(buffer, row));
}

QString spokenRemoval()
{
    //: Said by a screen reader when the game takes away the mark of the message the caret is on
    return QCoreApplication::translate("TDocumentMarks", "Mark removed");
}

QString spokenName(const TMarkdownMark& mark)
{
    switch (mark.kind) {
    case TMarkdownMark::Kind::None:
        return {};
    case TMarkdownMark::Kind::Neutral:
        //: Said on its own by a screen reader when the caret reaches a message the game marked as having nothing to report, either way
        return QCoreApplication::translate("TDocumentMarks", "Neutral");
    case TMarkdownMark::Kind::Ok:
        //: Said on its own by a screen reader when the caret reaches a message the game marked as a success
        return QCoreApplication::translate("TDocumentMarks", "OK");
    case TMarkdownMark::Kind::Info:
        //: Said on its own by a screen reader when the caret reaches a message the game marked as information
        return QCoreApplication::translate("TDocumentMarks", "Information");
    case TMarkdownMark::Kind::Warn:
        //: Said on its own by a screen reader when the caret reaches a message the game marked as a warning
        return QCoreApplication::translate("TDocumentMarks", "Warning");
    case TMarkdownMark::Kind::Error:
        //: Said on its own by a screen reader when the caret reaches a message the game marked as a failure or a danger
        return QCoreApplication::translate("TDocumentMarks", "Error");
    case TMarkdownMark::Kind::Busy:
        //: Said on its own by a screen reader when the caret reaches a message the game marked as work still going on
        return QCoreApplication::translate("TDocumentMarks", "In progress");
    case TMarkdownMark::Kind::Color:
        //: Said on its own by a screen reader when the caret reaches a message the game marked with a colour of its own choosing, which has no name
        return QCoreApplication::translate("TDocumentMarks", "Marked");
    }
    return {};
}

} // namespace documentMarks

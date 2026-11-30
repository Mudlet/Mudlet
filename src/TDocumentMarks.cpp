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

#include <QCoreApplication>

#include <algorithm>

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

// An empty table header and a delimiter row are drawn with no height, so a dot there would not show
bool takesNoRoom(const TBuffer& buffer, const int row)
{
    const TMarkdownBlock* block = buffer.markdownBlock(row);
    return block && (block->kind == TMarkdownBlock::Kind::TableDelimiter || (block->kind == TMarkdownBlock::Kind::TableHeader && block->emptyTableHeader()));
}

// The row after the end of the message that row is in, or -1 for a message longer than the walk allows, so every
// paragraph of a message comes to the same answer
int rowAfter(const TBuffer& buffer, const int row, const quint32 message)
{
    int walked = 0;
    for (int up = row; up > 0 && messageOf(buffer, up - 1) == message; --up) {
        if (++walked >= documentMarks::scmJoinWalkLimit) {
            return -1;
        }
    }
    const int rows = static_cast<int>(buffer.lineBuffer.size());
    int down = row + 1;
    for (; down < rows && messageOf(buffer, down) == message; ++down) {
        if (++walked >= documentMarks::scmJoinWalkLimit) {
            return -1;
        }
    }
    return down;
}

} // namespace

namespace documentMarks {

TMarkGutter gutterFor(const TBuffer& buffer, const int head, const int last)
{
    TMarkGutter gutter;
    const quint32 message = messageOf(buffer, head);
    gutter.mark = markOf(buffer, message);
    if (gutter.mark.kind == TMarkdownMark::Kind::None) {
        return gutter;
    }
    int above = head - 1;
    while (above >= 0 && messageOf(buffer, above) == message && takesNoRoom(buffer, above)) {
        --above;
    }
    const quint32 before = above >= 0 ? messageOf(buffer, above) : 0;
    gutter.dot = before != message;
    const bool joinedBefore = gutter.dot && marked(buffer, before) && rowAfter(buffer, above, before) >= 0;

    const int after = rowAfter(buffer, last, message);
    const bool joinedNext = after >= 0 && after < static_cast<int>(buffer.lineBuffer.size()) && marked(buffer, messageOf(buffer, after));

    gutter.lineAbove = gutter.dot ? joinedBefore : joinedNext;
    gutter.lineBelow = joinedNext;
    return gutter;
}

bool anyMark(const TBuffer& buffer, const int firstRow, const int lastRow)
{
    quint32 checked = 0;
    for (int row = std::max(0, firstRow), last = std::min(lastRow, static_cast<int>(buffer.lineBuffer.size()) - 1); row <= last; ++row) {
        const quint32 message = messageOf(buffer, row);
        if (message && message != checked) {
            if (marked(buffer, message)) {
                return true;
            }
            checked = message;
        }
    }
    return false;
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

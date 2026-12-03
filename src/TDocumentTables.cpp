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

#include "TDocumentTables.h"

#include "TBuffer.h"
#include "TDocumentStyle.h"
#include "TParagraphLayout.h"

#include <algorithm>

namespace {

using Kind = TMarkdownBlock::Kind;

bool tableLine(const TMarkdownBlock* block)
{
    return block && (block->kind == Kind::TableHeader || block->kind == Kind::TableDelimiter || block->kind == Kind::TableRow);
}

} // namespace

const TTableColumns* TDocumentTables::columnsFor(const TBuffer& buffer, const int head, const qint64 lineId, const TDocumentStyle& style, const int textWidth)
{
    const TMarkdownBlock* block = buffer.markdownBlock(head);
    if (!tableLine(block)) {
        return nullptr;
    }
    auto [it, inserted] = mTables.try_emplace(block->table);
    Table& table = it->second;
    if (inserted) {
        measure(table, buffer, head, lineId, style);
    } else if (!table.linesKnown) {
        table.linesKnown = true;
        table.firstLineId = lineId;
        table.lastLineId = lineId;
        if (takeIn(table, buffer, head, style)) {
            table.fittedTo = -1;
        }
    } else if ((lineId < table.firstLineId || lineId > table.lastLineId) && takeInUpTo(table, buffer, head, lineId, style)) {
        table.fittedTo = -1;
    }
    if (table.fittedTo != textWidth) {
        fit(table, style, textWidth);
    }
    return &table.columns;
}

void TDocumentTables::rowsChanged(const TBuffer& buffer, const int firstRow, const int lastRow, const TDocumentStyle& style)
{
    const int rows = static_cast<int>(buffer.lineBuffer.size());
    for (int row = std::max(0, firstRow); row <= lastRow && row < rows; row = buffer.paragraphLast(row) + 1) {
        const int head = buffer.paragraphHead(row);
        const TMarkdownBlock* block = buffer.markdownBlock(head);
        if (!tableLine(block)) {
            continue;
        }
        const auto it = mTables.find(block->table);
        if (it != mTables.end() && takeIn(it->second, buffer, head, style) && it->second.fittedTo >= 0) {
            fit(it->second, style, it->second.fittedTo);
        }
    }
}

void TDocumentTables::trimmedTo(const TBuffer& buffer, const qint64 lineId)
{
    // A table whose rows taken in are gone keeps its columns while later rows of it are left
    quint32 continuing = 0;
    const int rows = static_cast<int>(buffer.lineBuffer.size());
    const int first = static_cast<int>(std::clamp<qint64>(lineId - buffer.linesTrimmedTotal(), 0, rows));
    for (int row = first, steps = 0; row < rows && steps < csmRowsEachWay; row = buffer.paragraphLast(row) + 1, ++steps) {
        if (const TMarkdownBlock* block = buffer.markdownBlock(row)) {
            continuing = tableLine(block) ? block->table : 0;
            break;
        }
    }
    std::erase_if(mTables, [lineId, continuing](const auto& entry) {
        return entry.second.lastLineId < lineId && entry.first != continuing;
    });
}

void TDocumentTables::linesRenumbered()
{
    for (auto& [id, table] : mTables) {
        table.linesKnown = false;
    }
}

bool TDocumentTables::takeIn(Table& table, const TBuffer& buffer, const int head, const TDocumentStyle& style)
{
    const TMarkdownBlock* block = buffer.markdownBlock(head);
    bool changed = false;
    if (block->kind == Kind::TableHeader && table.columns.align != block->align) {
        table.columns.align = block->align;
        changed = true;
    }
    if (block->kind == Kind::TableHeader && table.columns.headerEmpty != block->emptyTableHeader()) {
        table.columns.headerEmpty = block->emptyTableHeader();
        changed = true;
    }
    if (const TMarkdown* pMarkdown = buffer.markdown()) {
        const TMarkdownTableHints hints = pMarkdown->mMessages.tableHints(block->message);
        if (hints != table.columns.hints) {
            table.columns.hints = hints;
            changed = true;
        }
    }
    const QList<int> natural = TParagraphLayout::naturalCellWidths(buffer, head, style);
    for (int column = 0; column < natural.size(); ++column) {
        if (column >= table.natural.size()) {
            table.natural.append(natural.at(column));
            changed = true;
        } else if (natural.at(column) > table.natural.at(column)) {
            table.natural[column] = natural.at(column);
            changed = true;
        }
    }
    return changed;
}

void TDocumentTables::measure(Table& table, const TBuffer& buffer, const int head, const qint64 lineId, const TDocumentStyle& style)
{
    ++mMeasuredCount;
    const quint32 id = buffer.markdownBlock(head)->table;
    table.firstLineId = lineId;
    table.lastLineId = lineId;
    takeIn(table, buffer, head, style);
    // A row a script rewrote, or a line sent between rows, has no tag and is passed over; any other tag ends the table
    const auto takes = [&](const int other) {
        const TMarkdownBlock* block = buffer.markdownBlock(other);
        if (!block) {
            return true;
        }
        if (!tableLine(block) || block->table != id) {
            return false;
        }
        takeIn(table, buffer, other, style);
        const qint64 otherId = lineId + (other - head);
        table.firstLineId = std::min(table.firstLineId, otherId);
        table.lastLineId = std::max(table.lastLineId, otherId);
        return true;
    };
    for (int row = head, steps = 0; row > 0 && steps < csmRowsEachWay; ++steps) {
        row = buffer.paragraphHead(row - 1);
        if (!takes(row)) {
            break;
        }
    }
    const int rows = static_cast<int>(buffer.lineBuffer.size());
    for (int row = buffer.paragraphLast(head) + 1, steps = 0; row < rows && steps < csmRowsEachWay; row = buffer.paragraphLast(row) + 1, ++steps) {
        if (!takes(row)) {
            break;
        }
    }
}

bool TDocumentTables::takeInUpTo(Table& table, const TBuffer& buffer, const int head, const qint64 lineId, const TDocumentStyle& style)
{
    const quint32 id = buffer.markdownBlock(head)->table;
    const bool below = lineId > table.lastLineId;
    bool changed = takeIn(table, buffer, head, style);
    qint64 reached = lineId;
    bool joined = false;
    const int rows = static_cast<int>(buffer.lineBuffer.size());
    for (int row = head, steps = 0; steps < csmRowsEachWay; ++steps) {
        row = below ? (row > 0 ? buffer.paragraphHead(row - 1) : -1) : buffer.paragraphLast(row) + 1;
        if (row < 0 || row >= rows) {
            break;
        }
        const qint64 rowId = lineId + (row - head);
        if (below ? rowId <= table.lastLineId : rowId >= table.firstLineId) {
            joined = true;
            break;
        }
        const TMarkdownBlock* block = buffer.markdownBlock(row);
        if (block && (!tableLine(block) || block->table != id)) {
            break;
        }
        if (block) {
            changed = takeIn(table, buffer, row, style) || changed;
        }
        reached = rowId;
    }
    // A walk that cannot reach the run taken in starts a run of its own; what the old run took in stays in natural
    if (below) {
        table.firstLineId = joined ? table.firstLineId : reached;
        table.lastLineId = lineId;
    } else {
        table.lastLineId = joined ? table.lastLineId : reached;
        table.firstLineId = lineId;
    }
    return changed;
}

void TDocumentTables::fit(Table& table, const TDocumentStyle& style, const int textWidth)
{
    const int padding = 2 * style.tableCellPadding * static_cast<int>(table.natural.size());
    table.columns.widths = TTableColumns::fit(table.natural, textWidth - padding, style.tableMinimumColumn);
    table.columns.serial = ++mLastSerial;
    table.fittedTo = textWidth;
}

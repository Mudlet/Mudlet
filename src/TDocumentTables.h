#ifndef MUDLET_TDOCUMENTTABLES_H
#define MUDLET_TDOCUMENTTABLES_H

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

#include "TTableColumns.h"

#include <unordered_map>

class TBuffer;
struct TDocumentStyle;

// The tables one document view has measured, by table id: the columns the rows of each are laid out in
class TDocumentTables
{
public:
    // The columns for the table line at head, whose line id is lineId; nullptr for any other line. The table is
    // measured the first time one of its lines is asked for, a line beyond those taken in is taken in when asked
    // for, and the columns are fitted to textWidth, the pixels the view has for text. The pointer is good until the
    // table is forgotten, and a later call can refit the columns it points to.
    const TTableColumns* columnsFor(const TBuffer& buffer, int head, qint64 lineId, const TDocumentStyle& style, int textWidth);
    // These rows' characters changed: a table row among them may now want a wider column
    void rowsChanged(const TBuffer& buffer, int firstRow, int lastRow, const TDocumentStyle& style);
    // Lines before this id are gone: tables wholly above it are forgotten, unless rows of one are still left
    void trimmedTo(const TBuffer& buffer, qint64 lineId);
    // Rows went in or out above the end: each table keeps its widths and takes its lines in again as they are drawn,
    // rather than measuring again, which a gag would make happen on every packet
    void linesRenumbered();
    void clear() { mTables.clear(); }
    // For tests: how many times a table was measured from its rows
    int measuredCount() const { return mMeasuredCount; }

    // Paragraphs looked at each way; as far as TBuffer::spokenLine() looks up for a table's header
    static constexpr int csmRowsEachWay = TMarkdownParser::csmMaxHeldRows * 4;

private:
    struct Table
    {
        TTableColumns columns;
        // The widest each column's cells have wanted since the table was measured; it never narrows
        QList<int> natural;
        // The run around the last line drawn, none missed between; unknown once rows are renumbered
        qint64 firstLineId = 0;
        qint64 lastLineId = 0;
        bool linesKnown = true;
        // The text width the columns were fitted to, -1 when they need fitting again
        int fittedTo = -1;
    };

    // Takes the line's cells and its message's hints in, and a header's alignments and emptiness; true when any of them
    // changed or a column grew
    static bool takeIn(Table& table, const TBuffer& buffer, int head, const TDocumentStyle& style);
    // Takes in a line outside the run taken in, and those between as far as csmRowsEachWay reaches; true as takeIn()
    static bool takeInUpTo(Table& table, const TBuffer& buffer, int head, qint64 lineId, const TDocumentStyle& style);
    void measure(Table& table, const TBuffer& buffer, int head, qint64 lineId, const TDocumentStyle& style);
    void fit(Table& table, const TDocumentStyle& style, int textWidth);

    std::unordered_map<quint32, Table> mTables;
    // Not reset by clear(), so a layout made in columns since forgotten never matches new ones
    quint32 mLastSerial = 0;
    int mMeasuredCount = 0;
};

#endif // MUDLET_TDOCUMENTTABLES_H

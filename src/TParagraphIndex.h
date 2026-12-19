#ifndef MUDLET_TPARAGRAPHINDEX_H
#define MUDLET_TPARAGRAPHINDEX_H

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

#include <QtGlobal>

#include <vector>

// The height of each row of a buffer as a document view stacks them, in the buffer's own row numbers. A row that
// word wrapping split off the one before is drawn with it and has no height of its own.
class TParagraphIndex
{
public:
    int rowCount() const { return static_cast<int>(mHeights.size()); }
    void clear();
    // Adds that many rows at the end, each of that height
    void append(int rows, int height);
    void setHeight(int row, int height);
    int height(int row) const
    {
        Q_ASSERT(row >= 0 && row < rowCount());
        return mHeights[row];
    }
    // Drops rows off the front, as a trim of the buffer does
    void removeFirst(int rows);
    // Pixels above the row; rowCount() gives the whole height
    qint64 top(int row) const;
    qint64 totalHeight() const { return top(rowCount()); }
    // The row whose pixels hold y, never one of no height; clamped to the first or last such row outside them, -1 when
    // every row has none
    int rowAt(qint64 y) const;

private:
    void rebuild();

    std::vector<int> mHeights;
    // A binary indexed tree over mHeights, counted from 1, so a running sum and the row at a pixel take log n steps
    std::vector<qint64> mTree{0};
};

#endif // MUDLET_TPARAGRAPHINDEX_H

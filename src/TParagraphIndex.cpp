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

#include "TParagraphIndex.h"

#include <algorithm>

void TParagraphIndex::clear()
{
    mHeights.clear();
    mTree.assign(1, 0);
}

void TParagraphIndex::append(const int rows, const int height)
{
    Q_ASSERT(height >= 0);
    for (int i = 0; i < rows; ++i) {
        mHeights.push_back(height);
        const int position = rowCount();
        const int lowestBit = position & -position;
        // The node covers the rows from position - lowestBit + 1 to position
        mTree.push_back(top(position - 1) - top(position - lowestBit) + height);
    }
}

void TParagraphIndex::setHeight(const int row, const int height)
{
    Q_ASSERT(row >= 0 && row < rowCount() && height >= 0);
    const qint64 change = static_cast<qint64>(height) - mHeights[row];
    if (!change) {
        return;
    }
    mHeights[row] = height;
    for (int position = row + 1; position <= rowCount(); position += position & -position) {
        mTree[position] += change;
    }
}

void TParagraphIndex::removeFirst(const int rows)
{
    mHeights.erase(mHeights.begin(), mHeights.begin() + std::min(rows, rowCount()));
    rebuild();
}

qint64 TParagraphIndex::top(const int row) const
{
    qint64 sum = 0;
    for (int position = std::min(row, rowCount()); position > 0; position -= position & -position) {
        sum += mTree[position];
    }
    return sum;
}

int TParagraphIndex::rowAt(const qint64 y) const
{
    const qint64 total = totalHeight();
    if (total <= 0) {
        return -1;
    }
    qint64 remaining = std::clamp<qint64>(y, 0, total - 1);
    // The last position whose running sum is at most y; the row after it is the first to reach past y
    int position = 0;
    int step = 1;
    while (step * 2 <= rowCount()) {
        step *= 2;
    }
    for (; step > 0; step /= 2) {
        if (position + step <= rowCount() && mTree[position + step] <= remaining) {
            position += step;
            remaining -= mTree[position];
        }
    }
    return position;
}

void TParagraphIndex::rebuild()
{
    mTree.assign(mHeights.size() + 1, 0);
    for (int position = 1; position <= rowCount(); ++position) {
        mTree[position] += mHeights[position - 1];
        if (const int parent = position + (position & -position); parent <= rowCount()) {
            mTree[parent] += mTree[position];
        }
    }
}

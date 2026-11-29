#ifndef MUDLET_TTABLEROWLAYOUT_H
#define MUDLET_TTABLEROWLAYOUT_H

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

#include <QList>
#include <QRectF>
#include <QString>

#include <memory>
#include <vector>

class QPainter;
class QTextLayout;
class TBuffer;
class TParagraphLayout;
struct TMarkdownBlock;
struct TMarkdownCell;
struct TTableColumns;

// What one row of a table draws besides its text
struct TTableRowLook
{
    bool header = false;
    bool firstCellBold = false;
    bool shaded = false;
    bool rowLine = true;
    bool columnLines = false;
    bool box = false;
    bool topLine = false;

    static TTableRowLook of(const TMarkdownBlock& block, const TTableColumns& columns);
};

// One row of a table laid out as cells in the table's columns, for the TParagraphLayout that owns it
class TTableRowLayout
{
public:
    // cells: each cell's start and length in the owner's rejoined text
    TTableRowLayout(TParagraphLayout& owner, const TBuffer& buffer, int head, const QList<TMarkdownCell>& cells, const TTableColumns& columns, const TTableRowLook& look, qreal left);
    ~TTableRowLayout();
    TTableRowLayout(const TTableRowLayout&) = delete;
    TTableRowLayout& operator=(const TTableRowLayout&) = delete;

    int height() const { return mHeight; }
    QString text() const;
    // caretPosition: the caret's position in the owner's rejoined text, -1 for none
    void draw(QPainter& painter, const QPointF& origin, const TBuffer& buffer, int head, qreal blinkOpacity, qreal fastBlinkOpacity, int caretPosition = -1) const;
    // The position in the owner's rejoined text under a point, the nearest one when the point is off the text
    int positionAt(const QPointF& point, bool& onText) const;
    QRectF rectOf(int position) const;
    // The baseline of the first line any cell has, for the timestamp
    qreal firstBaseline() const;

    // The width each of the owner's cells wants unwrapped, in pixels
    static QList<int> naturalWidths(TParagraphLayout& owner, const TBuffer& buffer, int head, bool header, bool firstCellBold);

private:
    struct Cell
    {
        int start = 0;
        int length = 0;
        // Where its text starts, and how wide its lines are
        qreal left = 0;
        int width = 0;
        std::unique_ptr<QTextLayout> layout;
    };

    static void setUp(QTextLayout& layout, TParagraphLayout& owner, const TBuffer& buffer, int head, const TMarkdownCell& cell, bool bold, Qt::Alignment alignment);

    const TParagraphLayout& mOwner;
    std::vector<Cell> mCells;
    qreal mLeft = 0;
    qreal mTableWidth = 0;
    int mHeight = 0;
    TTableRowLook mLook;
};

#endif // MUDLET_TTABLEROWLAYOUT_H

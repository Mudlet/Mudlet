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

#include "TTableRowLayout.h"

#include "TBuffer.h"
#include "TParagraphLayout.h"
#include "TTableColumns.h"

#include <QFontMetricsF>
#include <QHash>
#include <QPainter>
#include <QTextLayout>

#include <algorithm>
#include <cmath>
#include <cmath>

namespace {

Qt::Alignment alignmentOf(const TMarkdownBlock::Align align)
{
    switch (align) {
    case TMarkdownBlock::Align::Right:
        return Qt::AlignRight;
    case TMarkdownBlock::Align::Center:
        return Qt::AlignHCenter;
    case TMarkdownBlock::Align::None:
    case TMarkdownBlock::Align::Left:
        break;
    }
    return Qt::AlignLeft;
}

} // namespace

TTableRowLook TTableRowLook::of(const TMarkdownBlock& block, const TTableColumns& columns)
{
    using Grid = TMarkdownTableHints::Grid;
    const TMarkdownTableHints& hints = columns.hints;
    const bool body = block.kind == TMarkdownBlock::Kind::TableRow;
    TTableRowLook look;
    look.header = block.kind == TMarkdownBlock::Kind::TableHeader;
    look.firstCellBold = body && hints.rowHeaders;
    look.shaded = body && hints.stripes == TMarkdownTableHints::Stripes::Rows && block.row > 0 && block.row % 2 == 0;
    look.rowLine = hints.grid == Grid::Unset || hints.grid == Grid::Rows || hints.grid == Grid::All;
    look.columnLines = hints.grid == Grid::Cols || hints.grid == Grid::All;
    look.box = hints.grid == Grid::All;
    // An empty header has no height, so the box closes over row 1 instead
    look.topLine = look.box && (look.header || (body && columns.headerEmpty && block.row == 1));
    return look;
}

TTableRowLayout::TTableRowLayout(
        TParagraphLayout& owner, const TBuffer& buffer, const int head, const QList<TMarkdownCell>& cells, const TTableColumns& columns, const TTableRowLook& look, const qreal left)
: mOwner(owner)
, mLeft(left)
, mLook(look)
{
    const TDocumentStyle& style = owner.mStyle;
    const int count = static_cast<int>(std::min(cells.size(), columns.widths.size()));
    qreal x = left;
    int tallest = 0;
    for (int column = 0; column < count; ++column) {
        Cell cell;
        cell.start = cells.at(column).start;
        cell.length = cells.at(column).length;
        cell.left = x + style.tableCellPadding;
        cell.width = std::max(1, columns.widths.at(column));
        cell.layout = std::make_unique<QTextLayout>();
        setUp(*cell.layout, owner, buffer, head, cells.at(column), look.header || (look.firstCellBold && column == 0), alignmentOf(columns.align.value(column, TMarkdownBlock::Align::None)));
        qreal y = style.tableRowPadding;
        cell.layout->beginLayout();
        for (QTextLine line = cell.layout->createLine(); line.isValid(); line = cell.layout->createLine()) {
            line.setLineWidth(cell.width);
            line.setLeadingIncluded(true);
            line.setPosition(QPointF(cell.left, y));
            y += line.height();
        }
        cell.layout->endLayout();
        tallest = std::max(tallest, static_cast<int>(std::ceil(y - style.tableRowPadding)));
        x += cell.width + 2 * style.tableCellPadding;
        mCells.push_back(std::move(cell));
    }
    mTableWidth = x - left;
    mHeight = style.tableRowPadding + std::max(style.bodyLineHeight, tallest) + style.tableRowPadding + 1;
}

TTableRowLayout::~TTableRowLayout() = default;

void TTableRowLayout::setUp(QTextLayout& layout, TParagraphLayout& owner, const TBuffer& buffer, const int head, const TMarkdownCell& cell, const bool bold, const Qt::Alignment alignment)
{
    QFont font = owner.mStyle.prose;
    font.setBold(bold);
    layout.setText(owner.mText.mid(cell.start, cell.length));
    layout.setFont(font);
    layout.setFormats(owner.formatRuns(buffer, head, cell.start, cell.length));
    QTextOption option(alignment);
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    layout.setCacheEnabled(true);
}

QList<int> TTableRowLayout::naturalWidths(TParagraphLayout& owner, const TBuffer& buffer, const int head, const bool header, const bool firstCellBold)
{
    // Wider than any cell will be, and well inside what QTextLayout's fixed point can hold
    constexpr qreal unbounded = 1 << 20;
    QList<int> widths;
    QHash<int, TChar::AttributeFlags> linkFlags;
    for (const TMarkdownCell& cell : std::as_const(owner.mCells)) {
        QTextLayout layout;
        setUp(layout, owner, buffer, head, cell, header || (firstCellBold && widths.isEmpty()), Qt::AlignLeft);
        // A link is measured in the widest of its states' looks, so a hover that turns it bold does not wrap its cell
        QList<QTextLayout::FormatRange> formats = layout.formats();
        for (QTextLayout::FormatRange& range : formats) {
            const TChar* character = owner.charAt(buffer, head, cell.start + range.start);
            const int link = character ? character->linkIndex() : 0;
            if (link <= 0) {
                continue;
            }
            const auto known = linkFlags.constFind(link);
            const TChar::AttributeFlags flags = known != linkFlags.cend() ? *known : *linkFlags.insert(link, buffer.linkFontFlags(link));
            if (flags & TChar::Bold) {
                range.format.setFontWeight(QFont::Bold);
            }
            if (flags & TChar::Italic) {
                range.format.setFontItalic(true);
            }
        }
        layout.setFormats(formats);
        qreal width = 0;
        layout.beginLayout();
        for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            line.setLineWidth(unbounded);
            width = std::max(width, line.naturalTextWidth());
        }
        layout.endLayout();
        widths.append(static_cast<int>(std::ceil(width)));
    }
    return widths;
}

QString TTableRowLayout::text() const
{
    QStringList texts;
    for (const Cell& cell : mCells) {
        texts.append(cell.layout->text());
    }
    return texts.join(QChar::Tabulation);
}

void TTableRowLayout::draw(QPainter& painter, const QPointF& origin, const TBuffer& buffer, const int head, const qreal blinkOpacity, const qreal fastBlinkOpacity, const int caretPosition) const
{
    const TDocumentStyle& style = mOwner.mStyle;
    const qreal left = origin.x() + mLeft;
    const qreal top = origin.y();
    if (mLook.shaded) {
        painter.fillRect(QRectF(left, top, mTableWidth, mHeight - 1), style.tableBand);
    }
    for (const Cell& cell : mCells) {
        QList<QTextLayout::FormatRange> overlays = mOwner.overlayRuns(buffer, head, cell.start, cell.length, blinkOpacity, fastBlinkOpacity);
        if (caretPosition >= cell.start && caretPosition < cell.start + cell.length) {
            mOwner.addCaretRun(overlays, buffer, head, cell.start, caretPosition);
        }
        mOwner.drawCodeSpanEnds(painter, origin, *cell.layout);
        cell.layout->draw(&painter, origin, overlays);
    }
    if (mLook.rowLine) {
        painter.fillRect(QRectF(left, top + mHeight - 1, mTableWidth, 1), mLook.header ? style.tableHeaderLine : style.tableLine);
    }
    if (mLook.columnLines) {
        for (size_t column = 1; column < mCells.size(); ++column) {
            painter.fillRect(QRectF(origin.x() + mCells.at(column).left - style.tableCellPadding, top, 1, mHeight), style.tableLine);
        }
    }
    if (mLook.box) {
        painter.fillRect(QRectF(left, top, 1, mHeight), style.tableLine);
        painter.fillRect(QRectF(left + mTableWidth - 1, top, 1, mHeight), style.tableLine);
    }
    if (mLook.topLine) {
        painter.fillRect(QRectF(left, top, mTableWidth, 1), style.tableLine);
    }
}

int TTableRowLayout::positionAt(const QPointF& point, bool& onText) const
{
    onText = false;
    if (mCells.empty()) {
        return 0;
    }
    const qreal padding = mOwner.mStyle.tableCellPadding;
    const Cell* chosen = &mCells.back();
    for (const Cell& cell : mCells) {
        if (point.x() < cell.left + cell.width + padding) {
            chosen = &cell;
            break;
        }
    }
    const QTextLayout& layout = *chosen->layout;
    const int length = static_cast<int>(layout.text().size());
    if (layout.lineCount() == 0 || length == 0) {
        return chosen->start;
    }
    QTextLine line = layout.lineAt(layout.lineCount() - 1);
    for (int index = 0; index < layout.lineCount(); ++index) {
        if (point.y() < layout.lineAt(index).y() + layout.lineAt(index).height()) {
            line = layout.lineAt(index);
            break;
        }
    }
    int position = line.xToCursor(point.x(), QTextLine::CursorOnCharacter);
    onText = line.naturalTextRect().contains(point);
    // Past the end, the start of the last character, so a surrogate pair or combining sequence is never split
    const int lineStop = line.textStart() + line.textLength();
    if (position >= lineStop) {
        position = layout.previousCursorPosition(lineStop);
    }
    position = std::clamp(position, std::min(line.textStart(), length - 1), length - 1);
    return chosen->start + position;
}

QRectF TTableRowLayout::rectOf(const int position) const
{
    const TDocumentStyle& style = mOwner.mStyle;
    if (mCells.empty()) {
        return QRectF(mLeft, 0, 1, mHeight);
    }
    const Cell* holder = nullptr;
    int inCell = 0;
    for (const Cell& cell : mCells) {
        if (position >= cell.start && position < cell.start + cell.length) {
            holder = &cell;
            inCell = position - cell.start;
            break;
        }
    }
    if (!holder) {
        // Between cells, the end of the one before; before them all, the first
        holder = &mCells.front();
        for (const Cell& cell : mCells) {
            if (cell.start <= position) {
                holder = &cell;
                inCell = cell.length;
            }
        }
    }
    const QTextLayout& layout = *holder->layout;
    if (layout.lineCount() == 0) {
        return QRectF(holder->left, style.tableRowPadding, 1, style.bodyLineHeight);
    }
    QTextLine line = layout.lineForTextPosition(inCell);
    if (!line.isValid()) {
        line = layout.lineAt(layout.lineCount() - 1);
    }
    const qreal from = line.cursorToX(inCell);
    const qreal to = inCell < line.textStart() + line.textLength() ? line.cursorToX(inCell + 1) : from + 1;
    // The position after a right-to-left character is on its left
    return QRectF(std::min(from, to), line.y(), std::max<qreal>(1, std::abs(to - from)), line.height());
}

qreal TTableRowLayout::firstBaseline() const
{
    for (const Cell& cell : mCells) {
        if (cell.layout->lineCount() > 0) {
            const QTextLine line = cell.layout->lineAt(0);
            return line.y() + line.ascent();
        }
    }
    return mOwner.mStyle.tableRowPadding + QFontMetricsF(mOwner.mStyle.prose).ascent();
}

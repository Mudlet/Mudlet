#ifndef MUDLET_TPARAGRAPHLAYOUT_H
#define MUDLET_TPARAGRAPHLAYOUT_H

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
#include "TDocumentStyle.h"
#include "TMarkdown.h"

#include <QRectF>
#include <QStringList>
#include <QTextLayout>

#include <memory>
#include <vector>

class QPainter;
class TBuffer;
class TChar;
class TTableRowLayout;
struct TTableColumns;

// What a paragraph draws beside its text that changes without it being laid out again: the mark's shape and line, not
// the room for them, which the layout keeps
struct TParagraphDecor
{
    // Of a section's summary: which way its triangle points; None for any other paragraph, and for a summary whose
    // section the view does not fold
    enum class Disclosure : quint8 { None, Folded, Open };

    TMarkGutter mark;
    Disclosure disclosure = Disclosure::None;
};

// One paragraph of a buffer laid out for a document view: a row and the rows word wrapping split off it, put back
// together and drawn by its Markdown tag. Reads the buffer when made; matches() says whether it still fits.
class TParagraphLayout
{
public:
    // columns: for a table's header or row, the columns to lay its cells out in; with none, or with no widths, the row
    // is drawn from its buffer text
    TParagraphLayout(const TBuffer& buffer, int head, const TDocumentStyle& style, int width, bool showTimeStamps, const TTableColumns* columns = nullptr);
    ~TParagraphLayout();
    TParagraphLayout(const TParagraphLayout&) = delete;
    TParagraphLayout& operator=(const TParagraphLayout&) = delete;

    int rowCount() const { return static_cast<int>(mRowTexts.size()); }
    int height() const { return mHeight; }
    // The text it draws: the paragraph without the prefix the grid shows; a table row laid out as cells gives its cells
    // joined by a tab
    QString displayText() const;
    // Whether the buffer still has these rows, with this text and Markdown tag, at head
    bool matches(const TBuffer& buffer, int head) const;
    bool hasBlinkingText() const { return mBlinking; }
    // The serial of the columns given for a table line, 0 for anything else
    quint32 tableSerial() const { return mTableSerial; }
    // Whether a table's header or row was laid out in its columns, not drawn as sent
    bool laidOutAsCells() const { return mpRow != nullptr; }

    // Draws with its top left at origin. Selection, search hits and blink are read from the buffer's characters now,
    // so a change of those needs a repaint and no new layout.
    // caret: the caret's row counted from head (y) and its column (x), or none
    void draw(QPainter& painter, const QPointF& origin, const TBuffer& buffer, int head, qreal blinkOpacity, qreal fastBlinkOpacity, QPoint caret, const TParagraphDecor& decor) const;

    struct Cell
    {
        // Counted from head
        int row = 0;
        int column = 0;
        // False in a margin, a gutter or past the end of a line, where the cell is the nearest one
        bool onText = false;
        bool inTimeStamp = false;
    };
    // The buffer cell under a point measured from the layout's top left
    Cell cellAt(const QPointF& point) const;
    // Where a cell is drawn, measured from the layout's top left
    QRectF cellRect(int row, int column) const;
    // A task item's box as drawn, measured from the layout's top left; empty for a paragraph with none
    QRectF taskBoxRect() const;

    // The font the paragraph's text is drawn in, without the formats of its characters
    static QFont fontFor(const TBuffer& buffer, int head, const TDocumentStyle& style, bool tableAsCells);
    // A height to stand in until the paragraph is laid out
    static int estimatedHeight(const TBuffer& buffer, int head, const TDocumentStyle& style, int width);
    // The width each cell of a table's header or row wants unwrapped, in pixels; empty for any other line
    static QList<int> naturalCellWidths(const TBuffer& buffer, int head, const TDocumentStyle& style);
    // The pixels a view this wide has for the table the row is of: from the text's left edge, past the timestamp gutter
    // when shown, the mark's room in a marked message and the indent of the sections it is inside, to the side margin
    // on the right. Each cell's padding comes out of it.
    static int tableTextWidth(const TBuffer& buffer, int head, const TDocumentStyle& style, int width, bool showTimeStamps);

private:
    friend class TTableRowLayout;
    friend class ParagraphLayoutTest;

    // The paragraph's rows put back together, and nothing laid out
    TParagraphLayout(const TBuffer& buffer, int head, const TDocumentStyle& style);

    // A run of the rejoined text that is one buffer row's characters from column on
    struct Segment
    {
        int textStart = 0;
        int length = 0;
        int row = 0;
        int column = 0;
    };

    // The buffer cell of a position in the rejoined text; a space put back where wrapping broke the line counts as
    // the cell before it. False where there is none.
    bool cellOf(int textPosition, int& row, int& column) const;
    // The rejoined text's position of a cell, clamped to its row
    int textPositionOf(int row, int column) const;
    const TChar* charAt(const TBuffer& buffer, int head, int textPosition) const;
    QTextCharFormat formatOf(const TChar& character, const TBuffer& buffer) const;
    // The formats of the buffer's characters for this stretch of the rejoined text, counted from its start
    QList<QTextLayout::FormatRange> formatRuns(const TBuffer& buffer, int head, int from, int length);
    // The same for what the characters say now and did not when laid out: selected, found, blinking
    QList<QTextLayout::FormatRange> overlayRuns(const TBuffer& buffer, int head, int from, int length, qreal blinkOpacity, qreal fastBlinkOpacity) const;
    QTextLine lineAtY(qreal y) const;
    // The middle of the first drawn line, or of a table row's whole height, from the layout's top: where a mark and a
    // section's triangle sit
    qreal firstLineMiddle() const;
    // busyOpacity: the blink pulse a busy ring is drawn at, 1 when blinking text is off
    void drawMark(QPainter& painter, const QPointF& origin, const TMarkGutter& gutter, qreal busyOpacity) const;
    // Carries each code span's panel a little past both ends of its text. Painted, not laid out, so no character
    // moves; called before the layout draws, so the letters either side land on top. The span's own cells the layout
    // fills itself.
    void drawCodeSpanEnds(QPainter& painter, const QPointF& origin, const QTextLayout& layout) const;
    // A character's colour as the page draws it
    QColor foregroundOf(const TChar& character) const;
    void drawTaskBox(QPainter& painter, const QPointF& origin, const QColor& colour) const;
    // A summary's triangle, in the room its text leaves
    void drawDisclosure(QPainter& painter, const QPointF& origin, TParagraphDecor::Disclosure disclosure, const QColor& colour) const;
    // Adds the caret's overlay on the character at position of the rejoined text; overlay starts count from `from`
    void addCaretRun(QList<QTextLayout::FormatRange>& overlays, const TBuffer& buffer, int head, int from, int position) const;

    TDocumentStyle mStyle;
    TMarkdownBlock::Kind mKind = TMarkdownBlock::Kind::None;
    int mQuote = 0;
    // A sixth level heading, drawn in the style's headingMuted
    bool mQuietHeading = false;
    // The indent of the sections the paragraph is inside
    qreal mSectionInset = 0;
    // An item's number or bullet
    QString mMarker;
    // A task's box, which the page draws itself
    TMarkdownBlock::Task mTask = TMarkdownBlock::Task::None;
    QStringList mRowTexts;
    quint32 mMarkdownId = 0;
    // The rejoined paragraph and the part of it that is drawn, from mDrawStart on
    QString mText;
    int mDrawStart = 0;
    std::vector<Segment> mSegments;
    // Of a table's header or row: each cell's content in mText
    QList<TMarkdownCell> mCells;
    quint32 mTableSerial = 0;
    std::unique_ptr<TTableRowLayout> mpRow;
    QTextLayout mLayout;
    int mWidth = 0;
    int mHeight = 0;
    // Where the text starts, past the margin, the timestamp gutter, a marked message's room, the list and quote indents,
    // the indent of the sections around it and a summary's triangle
    qreal mLeft = 0;
    bool mShowTimeStamps = false;
    // The paragraph's message has a mark, so its text leaves room for the dot
    bool mMarked = false;
    QString mTimeStamp;
    bool mBlinking = false;
};

#endif // MUDLET_TPARAGRAPHLAYOUT_H

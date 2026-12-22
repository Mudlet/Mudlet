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

#include "TParagraphLayout.h"

#include "TBuffer.h"
#include "TTableColumns.h"
#include "TTableRowLayout.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <cmath>

namespace {

using Kind = TMarkdownBlock::Kind;

// Drawn from the text the buffer holds, prefix and all, with no list or quote indent, in the display font
bool drawnAsSent(const Kind kind)
{
    return kind == Kind::None || kind == Kind::TableHeader || kind == Kind::TableDelimiter || kind == Kind::TableRow;
}

bool hasNoText(const Kind kind)
{
    return kind == Kind::Blank || kind == Kind::Rule;
}

QFont kindFont(const Kind kind, const TMarkdownBlock* block, const TDocumentStyle& style)
{
    switch (kind) {
    case Kind::Heading:
        return style.heading(block ? block->level : 1);
    case Kind::Summary: {
        QFont bold = style.prose;
        bold.setBold(true);
        return bold;
    }
    case Kind::Paragraph:
    case Kind::Continuation:
    case Kind::Item:
        return style.prose;
    default:
        return style.mono;
    }
}

// On the format of a code span's run that got the page's panel, so its ends can be found again when drawn
constexpr int scmCodeSpanPanel = QTextFormat::UserProperty + 1;

// Where a paragraph's own column starts
int columnEdge(const TDocumentStyle& style, const bool showTimeStamps, const bool marked)
{
    return style.sideMargin + (showTimeStamps ? style.timeStampWidth : 0) + (marked ? style.markGutterWidth : 0);
}

// A step for each section a line is inside; a summary is on the level of the section around its own
qreal sectionInsetOf(const TMarkdownBlock* block, const TDocumentStyle& style)
{
    if (!block) {
        return 0;
    }
    return std::max(0, block->section - (block->kind == Kind::Summary ? 1 : 0)) * style.sectionIndent;
}

qreal leftEdgeFor(const Kind kind, const TMarkdownBlock* block, const TDocumentStyle& style, const bool showTimeStamps, const bool marked)
{
    const qreal left = columnEdge(style, showTimeStamps, marked) + sectionInsetOf(block, style);
    if (!block || drawnAsSent(kind)) {
        return left;
    }
    // In the grid's columns, so in a fixed-pitch font the room before the text is the marker's own width and a nested list
    // is where the grid puts it
    if (kind == Kind::Item || kind == Kind::Continuation) {
        return left + block->textColumn * style.columnWidth;
    }
    // Where the grid writes its marker, the page draws the triangle
    if (kind == Kind::Summary) {
        return left + style.disclosureWidth;
    }
    return left + block->quote * style.quoteIndent;
}

// An item whose first row, where the grid wrote its marker, is still in the buffer
bool hasMarker(const TMarkdownBlock& block)
{
    return block.kind == Kind::Item && !block.firstRowGone;
}

// The number or bullet the grid writes before the item's text; a task with no number has only its box
QString markerFor(const TMarkdownBlock& block)
{
    if (!hasMarker(block)) {
        return {};
    }
    if (block.marker == TMarkdownBlock::Marker::Ordered) {
        return qsl("%1.").arg(block.number);
    }
    return block.task == TMarkdownBlock::Task::None ? qsl("•") : QString();
}

} // namespace

TParagraphLayout::TParagraphLayout(const TBuffer& buffer, const int head, const TDocumentStyle& style)
: mStyle(style)
{
    const int last = buffer.paragraphLast(head);
    for (int row = head; row <= last; ++row) {
        mRowTexts.append(buffer.lineBuffer.at(row));
    }
    mMarkdownId = buffer.markdownBuffer.value(head);
    mMarked = documentMarks::rowMarked(buffer, head);
    const TMarkdownBlock* block = buffer.markdownBlock(head);
    mKind = block ? block->kind : Kind::None;
    mQuote = block ? block->quote : 0;
    mQuietHeading = block && mKind == Kind::Heading && block->level >= 6;
    mSectionInset = sectionInsetOf(block, style);
    if (block) {
        mMarker = markerFor(*block);
        mTask = hasMarker(*block) ? block->task : TMarkdownBlock::Task::None;
    }

    // A head that is itself a split-off row (an edit can leave one) starts after its wrap indent, as copy has it
    const QString& headText = mRowTexts.constFirst();
    const int headStart = buffer.wrapsFromPreviousLine(head) ? std::min(buffer.wrapIndentWidth(head), static_cast<int>(headText.size()))
                                                             : (block ? std::min(buffer.markdownHeadIndent(head), static_cast<int>(headText.size())) : 0);
    mText = headText.mid(headStart);
    mSegments.push_back({0, static_cast<int>(mText.size()), 0, headStart});
    for (int row = 1; row < rowCount(); ++row) {
        const QString& rowText = mRowTexts.at(row);
        mText.append(QString(buffer.wrapGapBefore(head + row), QChar::Space));
        const int from = std::min(buffer.wrapIndentWidth(head + row), static_cast<int>(rowText.size()));
        mSegments.push_back({static_cast<int>(mText.size()), static_cast<int>(rowText.size()) - from, row, from});
        mText.append(QStringView(rowText).mid(from));
    }
    if (!block) {
        return;
    }
    // The tag counts from the paragraph's text as markdownParagraphText() gives it
    const int shift = (buffer.wrapsFromPreviousLine(head) ? 0 : buffer.markdownHeadIndent(head)) - headStart;
    const int size = static_cast<int>(mText.size());
    if (mKind == Kind::Summary) {
        // Past the grid's marker only, so the label of a section sent without a summary is drawn; what is left of a
        // summary whose first row the buffer dropped has no marker to pass
        mDrawStart = std::clamp((block->firstRowGone ? block->contentStart : std::min(TMarkdownParser::csmSummaryMarkerLength, block->contentStart)) + shift, 0, size);
    } else if (!drawnAsSent(mKind)) {
        mDrawStart = std::clamp(block->contentStart + shift, 0, size);
    }
    if (mKind == Kind::TableHeader || mKind == Kind::TableRow) {
        for (const TMarkdownCell& cell : block->cells) {
            const int start = std::clamp(cell.start + shift, 0, size);
            mCells.append({start, std::clamp(cell.length, 0, size - start)});
        }
    }
}

TParagraphLayout::TParagraphLayout(const TBuffer& buffer, const int head, const TDocumentStyle& style, const int width, const bool showTimeStamps, const TTableColumns* columns)
: TParagraphLayout(buffer, head, style)
{
    mWidth = width;
    mShowTimeStamps = showTimeStamps;
    const TMarkdownBlock* block = buffer.markdownBlock(head);
    if (showTimeStamps && !hasNoText(mKind)) {
        mTimeStamp = buffer.timeStampText(head);
    }

    if (mKind == Kind::Blank) {
        mHeight = style.blankHeight;
        return;
    }
    if (mKind == Kind::Rule) {
        mHeight = style.ruleHeight;
        mLeft = leftEdgeFor(mKind, block, style, showTimeStamps, mMarked);
        return;
    }

    if (columns && (mKind == Kind::TableHeader || mKind == Kind::TableDelimiter || mKind == Kind::TableRow)) {
        mTableSerial = columns->serial;
        if (!columns->widths.isEmpty()) {
            mLeft = leftEdgeFor(mKind, block, style, showTimeStamps, mMarked);
            if (mKind != Kind::TableDelimiter && !block->emptyTableHeader()) {
                const TTableRowLook look = TTableRowLook::of(*block, *columns);
                if (look.shaded) {
                    // The page's own panel can be darker than the band, and code would show as a hole in the stripe
                    mStyle.codePanel = mStyle.bandCodePanel;
                }
                mpRow = std::make_unique<TTableRowLayout>(*this, buffer, head, mCells, *columns, look, mLeft);
                mHeight = mpRow->height();
            }
            return;
        }
    }

    const QString display = mText.mid(mDrawStart);
    const QList<QTextLayout::FormatRange> formats = formatRuns(buffer, head, mDrawStart, static_cast<int>(display.size()));

    mLeft = leftEdgeFor(mKind, block, style, showTimeStamps, mMarked);
    mLayout.setText(display);
    mLayout.setFont(kindFont(mKind, block, style));
    mLayout.setFormats(formats);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    mLayout.setTextOption(option);
    mLayout.setCacheEnabled(true);
    const qreal textWidth = std::max<qreal>(1, width - mLeft - style.sideMargin);
    qreal y = mKind == Kind::Heading ? style.headingSpaceAbove : 0;
    mLayout.beginLayout();
    for (QTextLine line = mLayout.createLine(); line.isValid(); line = mLayout.createLine()) {
        line.setLineWidth(textWidth);
        line.setLeadingIncluded(true);
        line.setPosition(QPointF(mLeft, y));
        y += line.height();
    }
    mLayout.endLayout();
    mHeight = static_cast<int>(std::ceil(y));
}

TParagraphLayout::~TParagraphLayout() = default;

QString TParagraphLayout::displayText() const
{
    return mpRow ? mpRow->text() : mLayout.text();
}

bool TParagraphLayout::matches(const TBuffer& buffer, const int head) const
{
    if (head < 0 || head >= buffer.lineBuffer.size() || buffer.markdownBuffer.value(head) != mMarkdownId || buffer.paragraphLast(head) - head + 1 != rowCount()) {
        return false;
    }
    // A mark given or taken away moves the paragraph's text
    if (documentMarks::rowMarked(buffer, head) != mMarked) {
        return false;
    }
    for (int row = 0; row < rowCount(); ++row) {
        if (buffer.lineBuffer.at(head + row) != mRowTexts.at(row)) {
            return false;
        }
    }
    return true;
}

bool TParagraphLayout::cellOf(const int textPosition, int& row, int& column) const
{
    // The last segment starting at or before the position; earlier ones only if it is an empty row
    auto after = std::upper_bound(mSegments.cbegin(), mSegments.cend(), textPosition, [](const int position, const Segment& segment) {
        return position < segment.textStart;
    });
    for (auto segment = std::make_reverse_iterator(after); segment != mSegments.crend(); ++segment) {
        if (segment->length == 0) {
            continue;
        }
        row = segment->row;
        column = segment->column + std::min(textPosition - segment->textStart, segment->length - 1);
        return true;
    }
    return false;
}

int TParagraphLayout::textPositionOf(const int row, const int column) const
{
    for (const Segment& segment : mSegments) {
        if (segment.row == row) {
            return segment.textStart + std::clamp(column - segment.column, 0, segment.length);
        }
    }
    return row < 0 ? 0 : static_cast<int>(mText.size());
}

const TChar* TParagraphLayout::charAt(const TBuffer& buffer, const int head, const int textPosition) const
{
    int row = 0;
    int column = 0;
    if (!cellOf(textPosition, row, column) || head + row >= static_cast<int>(buffer.buffer.size())) {
        return nullptr;
    }
    const TLineFormat& line = buffer.buffer.at(head + row);
    return column < static_cast<int>(line.size()) ? &line.at(column) : nullptr;
}

QColor TParagraphLayout::foregroundOf(const TChar& character) const
{
    const QColor foreground = character.foreground();
    const QColor background = character.background();
    // Only where the text is in the profile's colours: a colour the game sent is drawn as sent, and the quiet one is
    // chosen to be read on the page, not on a background of the game's
    const bool onThePage = background.alpha() == 0 || background.rgba() == mStyle.background.rgba();
    return mQuietHeading && onThePage && foreground.rgba() == mStyle.foreground.rgba() ? mStyle.headingMuted : foreground;
}

QTextCharFormat TParagraphLayout::formatOf(const TChar& character, const TBuffer& buffer) const
{
    QTextCharFormat format;
    QColor foreground = foregroundOf(character);
    QColor background = character.background();
    if (character.isReversed()) {
        std::swap(foreground, background);
        if (foreground.alpha() == 0) {
            foreground = mStyle.background;
        }
    }
    format.setForeground(foreground);
    if (background.alpha() > 0 && background != mStyle.background) {
        format.setBackground(background);
    }
    if (character.isBold()) {
        format.setFontWeight(QFont::Bold);
    }
    if (character.isItalic()) {
        format.setFontItalic(true);
    }
    if (character.isUnderlined()) {
        format.setUnderlineStyle(character.isUnderlineWavy()     ? QTextCharFormat::WaveUnderline
                                 : character.isUnderlineDotted() ? QTextCharFormat::DotLine
                                 : character.isUnderlineDashed() ? QTextCharFormat::DashUnderline
                                                                 : QTextCharFormat::SingleUnderline);
    }
    format.setFontOverline(character.isOverlined());
    format.setFontStrikeOut(character.isStruckOut());
    if (const int linkIndex = character.linkIndex()) {
        const Mudlet::HyperlinkStyling styling = buffer.getEffectiveHyperlinkStyling(linkIndex);
        if (styling.hasUnderlineColor) {
            format.setUnderlineColor(styling.underlineColor);
        }
    }
    if (character.isCode() && mKind != Kind::Code) {
        format.setFontFamilies(mStyle.mono.families());
        format.setFontFixedPitch(true);
        if (!format.hasProperty(QTextFormat::BackgroundBrush)) {
            format.setBackground(mStyle.codePanel);
            format.setProperty(scmCodeSpanPanel, true);
        }
    }
    return format;
}

QList<QTextLayout::FormatRange> TParagraphLayout::formatRuns(const TBuffer& buffer, const int head, const int from, const int length)
{
    QList<QTextLayout::FormatRange> formats;
    for (int position = 0; position < length;) {
        const TChar* character = charAt(buffer, head, position + from);
        int end = position + 1;
        if (character) {
            mBlinking = mBlinking || character->isBlinking() || character->isFastBlinking();
            for (; end < length; ++end) {
                const TChar* next = charAt(buffer, head, end + from);
                if (!next || next->foregroundRgba() != character->foregroundRgba() || next->backgroundRgba() != character->backgroundRgba()
                    || next->allDisplayAttributes() != character->allDisplayAttributes() || next->linkIndex() != character->linkIndex()) {
                    break;
                }
            }
            formats.append({position, end - position, formatOf(*character, buffer)});
        }
        position = end;
    }
    return formats;
}

QList<QTextLayout::FormatRange> TParagraphLayout::overlayRuns(const TBuffer& buffer, const int head, const int from, const int length, const qreal blinkOpacity, const qreal fastBlinkOpacity) const
{
    // What the buffer's characters say now, over what they said when the paragraph was laid out
    QList<QTextLayout::FormatRange> overlays;
    for (int position = 0; position < length; ++position) {
        const TChar* character = charAt(buffer, head, position + from);
        if (!character) {
            continue;
        }
        const bool selected = character->isSelected();
        const bool blinking = (character->isBlinking() && blinkOpacity < 1.0) || (character->isFastBlinking() && fastBlinkOpacity < 1.0);
        if (!selected && !character->isFound() && !blinking) {
            continue;
        }
        // Selected text is highlighted in the text's full colour, a quiet heading's too
        QColor foreground = character->isFound() ? mStyle.foundForeground : (selected ? character->foreground() : foregroundOf(*character));
        QColor background = character->isFound() ? mStyle.foundBackground : character->background();
        if (background.alpha() == 0) {
            background = mStyle.background;
        }
        if (character->isReversed() != selected) {
            std::swap(foreground, background);
        }
        if (blinking) {
            foreground.setAlphaF(foreground.alphaF() * (character->isFastBlinking() ? fastBlinkOpacity : blinkOpacity));
        }
        if (!overlays.isEmpty()) {
            QTextLayout::FormatRange& previous = overlays.last();
            if (previous.start + previous.length == position && previous.format.foreground().color() == foreground && previous.format.background().color() == background) {
                ++previous.length;
                continue;
            }
        }
        QTextCharFormat format;
        format.setForeground(foreground);
        format.setBackground(background);
        overlays.append({position, 1, format});
    }
    return overlays;
}

QFont TParagraphLayout::fontFor(const TBuffer& buffer, const int head, const TDocumentStyle& style, const bool tableAsCells)
{
    const TMarkdownBlock* block = buffer.markdownBlock(head);
    const Kind kind = block ? block->kind : Kind::None;
    if (tableAsCells && (kind == Kind::TableHeader || kind == Kind::TableRow)) {
        QFont font = style.prose;
        font.setBold(kind == Kind::TableHeader);
        return font;
    }
    return kindFont(kind, block, style);
}

void TParagraphLayout::addCaretRun(QList<QTextLayout::FormatRange>& overlays, const TBuffer& buffer, const int head, const int from, const int position) const
{
    QTextCharFormat format;
    const TChar* character = charAt(buffer, head, position);
    // The character's own colour, as a selection keeps: a quiet heading's is chosen against the page, not the caret
    format.setForeground(character ? character->foreground() : mStyle.foreground);
    format.setBackground(mStyle.caret);
    const int length = position + 1 < mText.size() && mText.at(position).isHighSurrogate() ? 2 : 1;
    overlays.append({position - from, length, format});
}

qreal TParagraphLayout::firstLineMiddle() const
{
    if (!mpRow && mLayout.lineCount() > 0) {
        const QTextLine first = mLayout.lineAt(0);
        return first.y() + first.height() / 2.0;
    }
    return mHeight / 2.0;
}

void TParagraphLayout::drawMark(QPainter& painter, const QPointF& origin, const TMarkGutter& gutter, const qreal busyOpacity) const
{
    // A layout made before its message was marked has no room for the dot, and is about to be made again
    if (gutter.mark.kind == TMarkdownMark::Kind::None || mHeight <= 0 || !mMarked) {
        return;
    }
    const qreal middle = origin.x() + columnEdge(mStyle, mShowTimeStamps, false) + mStyle.markColumn;
    const qreal lineLeft = middle - mStyle.markLineWidth / 2.0;
    const qreal top = origin.y();
    const qreal bottom = origin.y() + mHeight;
    if (!gutter.dot) {
        if (gutter.lineBelow) {
            painter.fillRect(QRectF(lineLeft, top, mStyle.markLineWidth, mHeight), mStyle.markLine);
        }
        return;
    }
    const qreal dotMiddle = std::round(origin.y() + firstLineMiddle());
    const qreal radius = mStyle.markDotSize / 2.0;
    if (gutter.lineAbove) {
        painter.fillRect(QRectF(lineLeft, top, mStyle.markLineWidth, std::max(0.0, dotMiddle - radius - top)), mStyle.markLine);
    }
    if (gutter.lineBelow) {
        painter.fillRect(QRectF(lineLeft, dotMiddle + radius, mStyle.markLineWidth, std::max(0.0, bottom - dotMiddle - radius)), mStyle.markLine);
    }
    const QColor colour = mStyle.markColor(gutter.mark);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF dot(middle - radius, dotMiddle - radius, mStyle.markDotSize, mStyle.markDotSize);
    // Error, warn, busy and neutral each have a shape of their own, so a player who cannot tell red from green can tell
    // error from ok
    switch (gutter.mark.kind) {
    case TMarkdownMark::Kind::Busy: {
        const qreal width = mStyle.markRingWidth;
        painter.setPen(QPen(colour, width));
        painter.setBrush(Qt::NoBrush);
        painter.setOpacity(busyOpacity);
        painter.drawEllipse(dot.adjusted(width / 2, width / 2, -width / 2, -width / 2));
        painter.setOpacity(1.0);
        break;
    }
    case TMarkdownMark::Kind::Error:
        painter.setPen(Qt::NoPen);
        painter.setBrush(colour);
        painter.drawPolygon(QPolygonF({QPointF(middle, dot.top()), QPointF(dot.right(), dotMiddle), QPointF(middle, dot.bottom()), QPointF(dot.left(), dotMiddle)}));
        break;
    case TMarkdownMark::Kind::Warn:
        painter.setPen(Qt::NoPen);
        painter.setBrush(colour);
        painter.drawPolygon(QPolygonF({QPointF(middle, dot.top()), QPointF(dot.right(), dotMiddle + radius * 0.8), QPointF(dot.left(), dotMiddle + radius * 0.8)}));
        break;
    case TMarkdownMark::Kind::Neutral: {
        const qreal small = radius * 0.5;
        painter.setPen(Qt::NoPen);
        painter.setBrush(colour);
        painter.drawEllipse(QPointF(middle, dotMiddle), small, small);
        break;
    }
    case TMarkdownMark::Kind::Ok:
    case TMarkdownMark::Kind::Info:
    case TMarkdownMark::Kind::Color:
    case TMarkdownMark::Kind::None:
        painter.setPen(Qt::NoPen);
        painter.setBrush(colour);
        painter.drawEllipse(dot);
        break;
    }
    painter.setRenderHint(QPainter::Antialiasing, false);
}

void TParagraphLayout::drawCodeSpanEnds(QPainter& painter, const QPointF& origin, const QTextLayout& layout) const
{
    const qreal pad = mStyle.codeSpanPadding;
    for (const QTextLayout::FormatRange& run : layout.formats()) {
        if (!run.format.boolProperty(scmCodeSpanPanel)) {
            continue;
        }
        // Each line's piece of the run on its own. Where the next run is more of the same span, the end drawn here is
        // under that run's own panel.
        const int end = run.start + run.length;
        for (int position = run.start; position < end;) {
            const QTextLine line = layout.lineForTextPosition(position);
            if (!line.isValid()) {
                break;
            }
            const int pieceEnd = std::min(end, line.textStart() + line.textLength());
            // The furthest left and right of its cursor positions: right-to-left text has its first letter on the right
            qreal left = line.cursorToX(position);
            qreal right = left;
            for (int at = position + 1; at <= pieceEnd; ++at) {
                const qreal x = line.cursorToX(at);
                left = std::min(left, x);
                right = std::max(right, x);
            }
            painter.fillRect(QRectF(origin.x() + left - pad, origin.y() + line.y(), pad, line.height()), mStyle.codePanel);
            painter.fillRect(QRectF(origin.x() + right, origin.y() + line.y(), pad, line.height()), mStyle.codePanel);
            position = std::max(pieceEnd, position + 1);
        }
    }
}

QRectF TParagraphLayout::taskBoxRect() const
{
    if (mTask == TMarkdownBlock::Task::None || mLayout.lineCount() == 0) {
        return {};
    }
    // The grid's columns: the box starts two before the text. It stands on the first line's baseline.
    const QTextLine first = mLayout.lineAt(0);
    const qreal size = mStyle.taskBoxSize;
    return QRectF(std::round(mLeft - 2 * mStyle.columnWidth), std::round(first.y() + first.ascent() - size), size, size);
}

void TParagraphLayout::drawTaskBox(QPainter& painter, const QPointF& origin, const QColor& colour) const
{
    // Not a font's ballot box: a fallback font's can be wider than a column and push the marker past the window's edge
    const qreal size = mStyle.taskBoxSize;
    const qreal stroke = std::max(1.0, std::round(size / 8.0));
    const QRectF box = taskBoxRect().translated(origin).adjusted(stroke / 2.0, stroke / 2.0, -stroke / 2.0, -stroke / 2.0);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(colour, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawRoundedRect(box, stroke, stroke);
    if (mTask == TMarkdownBlock::Task::Done) {
        const auto at = [&box](const qreal x, const qreal y) {
            return QPointF(box.left() + x * box.width(), box.top() + y * box.height());
        };
        painter.setPen(QPen(colour, std::max(1.0, size / 7.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(QPolygonF({at(0.22, 0.52), at(0.42, 0.74), at(0.8, 0.26)}));
    }
    painter.setRenderHint(QPainter::Antialiasing, false);
}

void TParagraphLayout::drawDisclosure(QPainter& painter, const QPointF& origin, const TParagraphDecor::Disclosure disclosure, const QColor& colour) const
{
    if (mKind != Kind::Summary || disclosure == TParagraphDecor::Disclosure::None || mHeight <= 0) {
        return;
    }
    const qreal size = mStyle.disclosureSize;
    // On whole pixels, as the mark beside it is
    const QPointF middle(std::round(origin.x() + mLeft - mStyle.disclosureWidth) + size / 2.0, std::round(origin.y() + firstLineMiddle()));
    const qreal reach = size / 2.0;
    const qreal depth = size * 0.4;
    // Filled: two open strokes are the ">" many games end a prompt with. It points right or down, where the warn mark
    // points up
    QPolygonF triangle = disclosure == TParagraphDecor::Disclosure::Folded ? QPolygonF({QPointF(-depth, -reach), QPointF(depth, 0), QPointF(-depth, reach)})
                                                                           : QPolygonF({QPointF(-reach, -depth), QPointF(reach, -depth), QPointF(0, depth)});
    triangle.translate(middle);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    painter.setBrush(colour);
    painter.drawPolygon(triangle);
    painter.setRenderHint(QPainter::Antialiasing, false);
}

void TParagraphLayout::draw(
        QPainter& painter, const QPointF& origin, const TBuffer& buffer, const int head, const qreal blinkOpacity, const qreal fastBlinkOpacity, const QPoint caret, const TParagraphDecor& decor) const
{
    Q_ASSERT_X(matches(buffer, head), "TParagraphLayout::draw()", "drawn at a row the buffer no longer has it at");
    painter.save();
    const qreal barLeft = columnEdge(mStyle, mShowTimeStamps, mMarked) + mSectionInset;
    if (mKind == Kind::Code) {
        const qreal panelLeft = mLeft - mStyle.sideMargin;
        painter.fillRect(QRectF(origin.x() + panelLeft, origin.y(), mWidth - panelLeft, mHeight), mStyle.codePanel);
    }
    for (int level = 0; level < mQuote; ++level) {
        painter.fillRect(QRectF(origin.x() + barLeft + level * mStyle.quoteIndent, origin.y(), mStyle.quoteBarWidth, mHeight), mStyle.quoteBar);
    }
    if (mKind == Kind::Rule) {
        painter.fillRect(QRectF(origin.x() + mLeft, origin.y() + mHeight / 2, mWidth - mLeft - mStyle.sideMargin, 1), mStyle.rule);
    }
    drawMark(painter, origin, decor.mark, blinkOpacity);
    // With the caret in this paragraph: its position in the text when on a drawn character, else -1 and a block is
    // drawn in its cell
    int caretPosition = -1;
    bool caretBlock = false;
    if (caret.y() >= 0 && caret.y() < rowCount() && mHeight > 0) {
        const int rowLength = static_cast<int>(mRowTexts.at(caret.y()).size());
        const int position = textPositionOf(caret.y(), caret.x());
        const bool onText = caret.x() < rowLength
                            && (mpRow ? std::any_of(
                                                mCells.cbegin(),
                                                mCells.cend(),
                                                [position](const TMarkdownCell& cell) {
                                                    return position >= cell.start && position < cell.start + cell.length;
                                                })
                                      : position >= mDrawStart);
        caretPosition = onText ? position : -1;
        caretBlock = !onText;
    }
    const auto drawCaretBlock = [&]() {
        if (caretBlock) {
            const QRectF cell = cellRect(caret.y(), caret.x());
            painter.fillRect(QRectF(origin + cell.topLeft(), QSizeF(std::max<qreal>(mStyle.proseAverageWidth, cell.width()), cell.height())), mStyle.caret);
        }
    };
    // The caret on a summary's triangle is drawn behind it, as it is behind a character
    if (mKind == Kind::Summary) {
        drawCaretBlock();
        caretBlock = false;
        // In the colour the game gave the summary's first letter, as a list's marker is
        const TChar* first = charAt(buffer, head, mDrawStart);
        drawDisclosure(painter, origin, decor.disclosure, first ? first->foreground() : mStyle.foreground);
    }
    if (mpRow) {
        if (!mTimeStamp.isEmpty()) {
            painter.setFont(mStyle.mono);
            painter.setPen(mStyle.timeStamp);
            painter.drawText(QPointF(origin.x() + mStyle.sideMargin, origin.y() + mpRow->firstBaseline()), mTimeStamp);
        }
        painter.setPen(mStyle.foreground);
        mpRow->draw(painter, origin, buffer, head, blinkOpacity, fastBlinkOpacity, caretPosition);
        drawCaretBlock();
        painter.restore();
        return;
    }
    if (mLayout.lineCount() == 0) {
        drawCaretBlock();
        painter.restore();
        return;
    }

    const QTextLine first = mLayout.lineAt(0);
    const qreal baseline = origin.y() + first.y() + first.ascent();
    if (!mTimeStamp.isEmpty()) {
        painter.setFont(mStyle.mono);
        painter.setPen(mStyle.timeStamp);
        painter.drawText(QPointF(origin.x() + mStyle.sideMargin, baseline), mTimeStamp);
    }
    if (!mMarker.isEmpty() || mTask != TMarkdownBlock::Task::None) {
        const QFontMetricsF metrics(mStyle.prose);
        const TChar* character = charAt(buffer, head, mDrawStart);
        const QColor colour = character ? character->foreground() : mStyle.foreground;
        // A task's number ends a space before its box
        qreal right = mLeft - metrics.horizontalAdvance(QChar::Space);
        if (mTask != TMarkdownBlock::Task::None) {
            drawTaskBox(painter, origin, colour);
            right -= 2 * mStyle.columnWidth;
        }
        painter.setFont(mStyle.prose);
        painter.setPen(colour);
        painter.drawText(QPointF(origin.x() + right - metrics.horizontalAdvance(mMarker), baseline), mMarker);
    }

    QList<QTextLayout::FormatRange> overlays = overlayRuns(buffer, head, mDrawStart, static_cast<int>(mLayout.text().size()), blinkOpacity, fastBlinkOpacity);
    if (caretPosition >= 0) {
        addCaretRun(overlays, buffer, head, mDrawStart, caretPosition);
    }
    painter.setPen(mStyle.foreground);
    drawCodeSpanEnds(painter, origin, mLayout);
    mLayout.draw(&painter, origin, overlays);
    drawCaretBlock();
    painter.restore();
}

QTextLine TParagraphLayout::lineAtY(const qreal y) const
{
    for (int index = 0; index < mLayout.lineCount(); ++index) {
        const QTextLine line = mLayout.lineAt(index);
        if (y < line.y() + line.height()) {
            return line;
        }
    }
    return mLayout.lineAt(mLayout.lineCount() - 1);
}

TParagraphLayout::Cell TParagraphLayout::cellAt(const QPointF& point) const
{
    Cell cell;
    cell.inTimeStamp = !mTimeStamp.isEmpty() && point.x() < mStyle.sideMargin + mStyle.timeStampWidth;
    if (mpRow) {
        cellOf(mpRow->positionAt(point, cell.onText), cell.row, cell.column);
        return cell;
    }
    const int length = static_cast<int>(mLayout.text().size());
    if (mLayout.lineCount() == 0 || length == 0) {
        cellOf(mDrawStart, cell.row, cell.column);
        return cell;
    }
    const QTextLine line = lineAtY(point.y());
    int position = line.xToCursor(point.x(), QTextLine::CursorOnCharacter);
    const qreal lineEnd = line.x() + line.naturalTextWidth();
    cell.onText = point.y() >= line.y() && point.y() < line.y() + line.height() && point.x() >= line.x() && point.x() < lineEnd;
    // Past the end, the start of the last character, so a surrogate pair or combining sequence is never split
    const int lineStop = line.textStart() + line.textLength();
    if (position >= lineStop) {
        position = mLayout.previousCursorPosition(lineStop);
    }
    position = std::clamp(position, std::min(line.textStart(), length - 1), length - 1);
    cellOf(position + mDrawStart, cell.row, cell.column);
    return cell;
}

QRectF TParagraphLayout::cellRect(const int row, const int column) const
{
    if (mpRow) {
        return mpRow->rectOf(textPositionOf(row, column));
    }
    const int length = static_cast<int>(mLayout.text().size());
    if (mLayout.lineCount() == 0) {
        return QRectF(mLeft, 0, 1, mHeight);
    }
    // The grid's marker on a summary is not drawn; its cells are where the triangle is
    if (mKind == Kind::Summary && textPositionOf(row, column) < mDrawStart) {
        const QTextLine first = mLayout.lineAt(0);
        return QRectF(std::round(mLeft - mStyle.disclosureWidth), first.y(), mStyle.disclosureSize, first.height());
    }
    const int position = std::clamp(textPositionOf(row, column) - mDrawStart, 0, length);
    QTextLine line = mLayout.lineForTextPosition(position);
    if (!line.isValid()) {
        line = mLayout.lineAt(mLayout.lineCount() - 1);
    }
    const qreal from = line.cursorToX(position);
    const qreal to = position < line.textStart() + line.textLength() ? line.cursorToX(position + 1) : from + 1;
    // The position after a right-to-left character is on its left
    return QRectF(std::min(from, to), line.y(), std::max<qreal>(1, std::abs(to - from)), line.height());
}

int TParagraphLayout::estimatedHeight(const TBuffer& buffer, const int head, const TDocumentStyle& style, const int width)
{
    const TMarkdownBlock* block = buffer.markdownBlock(head);
    const Kind kind = block ? block->kind : Kind::None;
    if (kind == Kind::Blank) {
        return style.blankHeight;
    }
    if (kind == Kind::Rule) {
        return style.ruleHeight;
    }
    if (kind == Kind::TableDelimiter || (block && block->emptyTableHeader())) {
        return 0;
    }
    if (kind == Kind::TableHeader || kind == Kind::TableRow) {
        return style.bodyLineHeight + 2 * style.tableRowPadding + 1;
    }
    int averageWidth = style.monoCellWidth;
    int lineSpacing = style.monoLineSpacing;
    int above = 0;
    if (kind == Kind::Heading) {
        const int step = std::clamp(block ? static_cast<int>(block->level) : 1, 1, 6) - 1;
        averageWidth = style.headingAverageWidth[step];
        lineSpacing = style.headingLineSpacing[step];
        above = style.headingSpaceAbove;
    } else if (kind == Kind::Paragraph || kind == Kind::Continuation || kind == Kind::Item || kind == Kind::Summary) {
        averageWidth = style.proseAverageWidth;
        lineSpacing = style.bodyLineHeight;
    }
    const qreal textWidth = std::max<qreal>(1, width - leftEdgeFor(kind, block, style, false, documentMarks::rowMarked(buffer, head)) - style.sideMargin);
    qsizetype characters = 0;
    for (int row = head, last = buffer.paragraphLast(head); row <= last; ++row) {
        characters += buffer.lineBuffer.at(row).size();
    }
    const int lines = std::max(1, static_cast<int>(std::ceil(characters * averageWidth / textWidth)));
    return above + lines * lineSpacing;
}

QList<int> TParagraphLayout::naturalCellWidths(const TBuffer& buffer, const int head, const TDocumentStyle& style)
{
    const TMarkdownBlock* block = buffer.markdownBlock(head);
    if (!block || (block->kind != Kind::TableHeader && block->kind != Kind::TableRow)) {
        return {};
    }
    TParagraphLayout rejoined(buffer, head, style);
    const bool rowHeaders = block->kind == Kind::TableRow && buffer.markdown() && buffer.markdown()->mMessages.tableHints(block->message).rowHeaders;
    return TTableRowLayout::naturalWidths(rejoined, buffer, head, block->kind == Kind::TableHeader, rowHeaders);
}

int TParagraphLayout::tableTextWidth(const TBuffer& buffer, const int head, const TDocumentStyle& style, const int width, const bool showTimeStamps)
{
    const qreal left = columnEdge(style, showTimeStamps, documentMarks::rowMarked(buffer, head)) + sectionInsetOf(buffer.markdownBlock(head), style);
    return std::max(0, static_cast<int>(width - left - style.sideMargin));
}

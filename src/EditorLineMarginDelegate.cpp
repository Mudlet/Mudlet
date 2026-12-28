/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers - mudlet@mudlet.org           *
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

#include "EditorLineMarginDelegate.h"

#include "uiDesign.h"
#include "utils.h"

#include "edbee/models/textdocument.h"
#include "edbee/models/texteditorconfig.h"
#include "edbee/texteditorwidget.h"
#include "edbee/views/textrenderer.h"
#include "edbee/views/textselection.h"
#include "edbee/views/texttheme.h"

#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <algorithm>

namespace uiDesign {

// edbee's own room before the widest number, which the mark is put in front of
static constexpr int scmEdbeeRoomBeforeNumber = 5;
// edbee's LineNumberRightPadding and MarginPaddingRight, file-local to textmargincomponent.cpp: the number is
// redrawn in the box edbee draws it in, and the caret line's band covers the cell edbee fills
static constexpr int scmEdbeeMarginPaddingRight = 5;
static constexpr int scmEdbeeRoomAfterNumber = 10 + scmEdbeeMarginPaddingRight;
// edbee draws a number this far down its line
static constexpr int scmEdbeeNumberDrop = 2;
static constexpr int scmMarkGap = 3;
// Of the code font's height: the glyph's circle then stands about as tall as the digits beside it
static constexpr qreal scmMarkScale = 0.9;
static constexpr int scmLightnessSteps = 50;

void EditorLineMarginDelegate::setErrorLine(const int line)
{
    const int wanted = std::max(0, line);
    if (wanted == mErrorLine) {
        return;
    }
    mErrorLine = wanted;
    if (marginComponent()) {
        marginComponent()->update();
    }
}

size_t EditorLineMarginDelegate::markedLine()
{
    edbee::TextMarginComponent* pMargin = marginComponent();
    if (mErrorLine <= 0 || !pMargin) {
        return std::string::npos;
    }
    const size_t lineCount = pMargin->renderer()->textDocument()->lineCount();
    if (lineCount == 0) {
        return std::string::npos;
    }
    return std::min(static_cast<size_t>(mErrorLine - 1), lineCount - 1);
}

// The code pane is on the edbee theme's background, not the window's page, so the ink is walked against that
QColor EditorLineMarginDelegate::errorInk()
{
    edbee::TextMarginComponent* pMargin = marginComponent();
    if (!pMargin) {
        return {};
    }
    edbee::TextTheme* pTheme = pMargin->renderer()->theme();
    const QColor background = pTheme->backgroundColor();
    const bool darkBackground = background.lightness() < 128;
    return readableOn(background, stateColor(scmStateHue_error, darkBackground), pTheme->foregroundColor(), scmTextMinimumRatio);
}

// The band is a step off the background, which on Mudlet Dark takes the ink walked against that background under
// 4.5:1 again
QColor EditorLineMarginDelegate::errorInkOnCaretLine()
{
    edbee::TextMarginComponent* pMargin = marginComponent();
    if (!pMargin) {
        return {};
    }
    const QColor band = caretLineBand();
    const QColor foreground = pMargin->renderer()->theme()->foregroundColor();
    return readableOn(band, errorInk(), readableOn(band, foreground, foreground, scmTextMinimumRatio), scmTextMinimumRatio);
}

// Along the lightness axis with the hue and the saturation kept: readableOn() mixes towards black or white, which
// greys a pastel accent, and the band washed from a grey no longer reads as the accent
QColor EditorLineMarginDelegate::accentInkOn(const QColor& background, const QColor& accent, const QColor& fallback)
{
    if (contrastRatio(background, accent) >= scmQuietMinimumRatio) {
        return accent;
    }
    const float hue = accent.hslHueF();
    const float saturation = accent.hslSaturationF();
    const float towards = background.lightness() < 128 ? 1.0f : 0.0f;
    for (int step = 1; step <= scmLightnessSteps; ++step) {
        const float lightness = accent.lightnessF() + (towards - accent.lightnessF()) * step / scmLightnessSteps;
        const QColor moved = QColor::fromHslF(hue, saturation, lightness);
        if (contrastRatio(background, moved) >= scmQuietMinimumRatio) {
            return moved;
        }
    }
    return readableOn(background, accent, fallback, scmQuietMinimumRatio);
}

// The accent walked against the code theme's background, as errorInk() is
QColor EditorLineMarginDelegate::caretLineInk()
{
    edbee::TextMarginComponent* pMargin = marginComponent();
    if (!pMargin) {
        return {};
    }
    edbee::TextTheme* pTheme = pMargin->renderer()->theme();
    return accentInkOn(pTheme->backgroundColor(), themeTokens().accent, pTheme->foregroundColor());
}

// From the walked ink, not the raw accent: the light appearance's accent is a pastel, and a wash of it on a white
// code theme is next to nothing
QColor EditorLineMarginDelegate::caretLineBand()
{
    edbee::TextMarginComponent* pMargin = marginComponent();
    if (!pMargin) {
        return {};
    }
    return blend(pMargin->renderer()->theme()->backgroundColor(), caretLineInk(), scmAccentWashStrength);
}

// The line of each range's caret, as edbee picks the lines it highlights
QList<size_t> EditorLineMarginDelegate::caretLines(const size_t startLine, const size_t endLine)
{
    QList<size_t> lines;
    edbee::TextMarginComponent* pMargin = marginComponent();
    if (!pMargin) {
        return lines;
    }
    edbee::TextRenderer* pRenderer = pMargin->renderer();
    edbee::TextDocument* pDocument = pRenderer->textDocument();
    edbee::TextSelection* pSelection = pRenderer->textSelection();
    for (size_t range = 0, count = pSelection->rangeCount(); range < count; ++range) {
        const size_t line = pDocument->lineFromOffset(pSelection->range(range).caret());
        if (line >= startLine && line <= endLine && !lines.contains(line)) {
            lines.append(line);
        }
    }
    std::sort(lines.begin(), lines.end());
    return lines;
}

// The marked and caret lines' numbers are left out here and drawn in renderAfter(), as edbee draws every number in
// one ink and gives a caret line's number no pen of its own
QString EditorLineMarginDelegate::lineText(const size_t line)
{
    if (line == markedLine() || caretLines(line, line).contains(line)) {
        return QString();
    }
    return TextMarginComponentDelegate::lineText(line);
}

// From the editor's font, not the painter's: edbee asks for the width outside a paint. Its margin font is the
// family and size of that same font.
int EditorLineMarginDelegate::markSize()
{
    edbee::TextMarginComponent* pMargin = marginComponent();
    if (!pMargin) {
        return 0;
    }
    return qRound(QFontMetrics(pMargin->editorWidget()->config()->font()).height() * scmMarkScale);
}

QPixmap EditorLineMarginDelegate::markGlyph(const QColor& ink, const int size, const qreal ratio)
{
    const QString key = qsl("%1/%2/%3").arg(ink.name(QColor::HexArgb), QString::number(size), QString::number(ratio));
    if (key != mMarkGlyphKey) {
        mMarkGlyph = tintedGlyph(glyphPixmap(qsl(":/icons/editor-errors.svg")), ink).scaled(QSize(size, size) * ratio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        mMarkGlyph.setDevicePixelRatio(ratio);
        mMarkGlyphKey = key;
    }
    return mMarkGlyph;
}

int EditorLineMarginDelegate::widthBeforeLineNumber()
{
    return scmEdbeeRoomBeforeNumber + markSize() + scmMarkGap;
}

// After edbee's own pass: its caret line fill is opaque, so the band goes over it, and each number over the band
void EditorLineMarginDelegate::renderAfter(QPainter* painter, const size_t startLine, const size_t endLine, const int width)
{
    edbee::TextRenderer* pRenderer = marginComponent()->renderer();
    const int lineHeight = pRenderer->lineHeight();
    const int numberLeft = widthBeforeLineNumber();
    const int numberRight = width - scmEdbeeRoomAfterNumber;
    const size_t marked = markedLine();
    const QList<size_t> carets = caretLines(startLine, endLine);
    // The painter still carries the margin's font: edbee set it for the numbers just before this
    const QFont numberFont = painter->font();
    QFont caretNumberFont = numberFont;
    caretNumberFont.setBold(true);

    painter->save();
    if (!carets.isEmpty()) {
        const QColor bar = caretLineInk();
        const QColor band = caretLineBand();
        const QColor foreground = pRenderer->theme()->foregroundColor();
        const QColor numberInk = readableOn(band, foreground, foreground, scmTextMinimumRatio);
        painter->setFont(caretNumberFont);
        painter->setPen(numberInk);
        for (const size_t line : carets) {
            const int top = pRenderer->yPosForLine(line);
            painter->fillRect(QRect(0, top, width - scmEdbeeMarginPaddingRight, lineHeight), band);
            painter->fillRect(QRect(0, top, scmAccentBarWidth, lineHeight), bar);
            if (line != marked) {
                // Not clipped: a bold number a little wider than the box runs into the room kept for the mark
                painter->drawText(QRect(numberLeft, top + scmEdbeeNumberDrop, numberRight - numberLeft, lineHeight), Qt::AlignRight | Qt::TextDontClip, TextMarginComponentDelegate::lineText(line));
            }
        }
    }

    if (marked != std::string::npos && marked >= startLine && marked <= endLine) {
        const int top = pRenderer->yPosForLine(marked);
        const QColor ink = carets.contains(marked) ? errorInkOnCaretLine() : errorInk();
        const QString number = TextMarginComponentDelegate::lineText(marked);
        painter->setFont(carets.contains(marked) ? caretNumberFont : numberFont);
        // Numbers are right-aligned, so the mark follows this one's own start rather than the column's
        const int numberStart = numberRight - painter->fontMetrics().horizontalAdvance(number);
        const int size = markSize();
        mMarkRect = QRectF(numberStart - scmMarkGap - size, top + scmEdbeeNumberDrop + (lineHeight - size) / 2.0, size, size);

        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawPixmap(mMarkRect.topLeft(), markGlyph(ink, size, marginComponent()->devicePixelRatioF()));
        painter->setPen(ink);
        painter->drawText(QRect(numberLeft, top + scmEdbeeNumberDrop, numberRight - numberLeft, lineHeight), Qt::AlignRight | Qt::TextDontClip, number);
    }
    painter->restore();
}

} // namespace uiDesign

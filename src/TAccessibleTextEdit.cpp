/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014-2017 by Ahmed Charles - acharles@outlook.com       *
 *   Copyright (C) 2014-2020 by Stephen Lyons - slysven@virginmedia.com    *
 *   Copyright (C) 2022 by Thiago Jung Bauermann - bauermann@kolabnow.com  *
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


#include <QTextBoundaryFinder>
#include "TAccessibleTextEdit.h"
#include "TBuffer.h"
#include "TCaretNavigation.h"
#include "TConsole.h"
#include "TTextSelection.h"
#include "Host.h"
#include "mudlet.h"

TTextEdit* TAccessibleTextEdit::textEdit() const
{
    return static_cast<TTextEdit*>(object());
}

QAccessible::State TAccessibleTextEdit::state() const
{
    QAccessible::State s = QAccessibleWidget::state();
    s.selectableText = true;
    s.multiLine = true;
    s.focusable = true;
    s.marqueed = true; // The object displays scrolling contents, e.g. a log view.

    return s;
}

bool TAccessibleTextEdit::offsetIsInvalid(int offset) const
{
    // The end offset is the first character which isn't part of the range, so
    // it may be equal to characterCount().
    return offset < 0 || offset > characterCount();
}

// performance note - this is called extremely frequently on the same line
int TAccessibleTextEdit::lineForOffset(int offset, int* lengthSoFar = nullptr) const
{
    const QStringList& lineBuffer = textEdit()->mpBuffer->lineBuffer;
    int lengthSoFar_ = 0;

    // If the offset is at or past the end of the contents, consider it to be on
    // the last character.
    if (const int count = characterCount(); offset >= count) {
        offset = std::max(0, count - 1);
    }

    for (int i = 0; i < lineBuffer.length(); i++) {
        // The text() method adds a '\n' to the end of every line, so account
        // for it with the '+ 1' below.
        lengthSoFar_ += lineBuffer[i].length() + 1;

        if (offset < lengthSoFar_) {
            if (lengthSoFar != nullptr) {
                *lengthSoFar = lengthSoFar_ - lineBuffer[i].length() - 1;
            }
            return i;
        }
    }

    if (lengthSoFar != nullptr) {
        // The text() method doesn't add a '\n' to the end of the last line.
        *lengthSoFar = lengthSoFar_ - 1;
    }
    // Defensive: never return an out-of-bounds line index
    return std::max(0, static_cast<int>(lineBuffer.length()) - 1);
}

// performance note - this is called extremely frequently on the same line
int TAccessibleTextEdit::columnForOffset(int offset) const
{
    int lengthSoFar = 0;

    // If the offset is at or past the end of the contents, consider it to be on
    // the last character.
    if (const int count = characterCount(); offset >= count) {
        offset = std::max(0, count - 1);
    }

    lineForOffset(offset, &lengthSoFar);

    return std::max(offset - lengthSoFar, 0);
}

/*
 * Returns a selection. The size of the selection is returned in startOffset
 * and endOffset. If there is no selection both startOffset and endOffset are 0.
 *
 * The accessibility APIs support multiple selections. For most widgets though,
 * only one selection is supported with selectionIndex equal to 0.
 */
void TAccessibleTextEdit::selection(int selectionIndex, int* startOffset, int* endOffset) const
{
    if (selectionIndex != 0) {
        *startOffset = *endOffset = 0;
        return;
    }

    const auto [start, end] = textEdit()->accessibleSelection();
    *startOffset = start;
    *endOffset = end;
}

/*
 * Returns the number of selections in this text.
 */
int TAccessibleTextEdit::selectionCount() const
{
    return textEdit()->accessibleSelectionLength() > 0;
}

/*
 * Select the text from startOffset to endOffset. The startOffset is the
 * first character that will be selected. The endOffset is the first
 * character that will not be selected.
 *
 * When the object supports multiple selections (e.g. in a word processor),
 * this adds a new selection, otherwise it replaces the previous selection.
 *
 * The selection will be endOffset - startOffset characters long.
 */
void TAccessibleTextEdit::addSelection(int startOffset, int endOffset)
{
    if (offsetIsInvalid(startOffset) || offsetIsInvalid(endOffset)) {
        return;
    }

    if (startOffset > endOffset) {
        std::swap(startOffset, endOffset);
    }

    // mPB holds the last selected cell, which an empty range does not have
    if (startOffset == endOffset) {
        removeSelection(0);
        return;
    }

    TTextEdit* edit = textEdit();
    edit->mpSelection->mPA.setX(columnForOffset(startOffset));
    edit->mpSelection->mPA.setY(lineForOffset(startOffset));
    edit->mpSelection->mDragStart = edit->mpSelection->mPA;
    edit->mpSelection->mPB.setX(columnForOffset(endOffset - 1));
    edit->mpSelection->mPB.setY(lineForOffset(endOffset - 1));
    edit->mpSelection->mDragSelectionEnd = edit->mpSelection->mPB;
    const QStringList& lineBuffer = edit->mpBuffer->lineBuffer;
    const bool takesNewline = edit->mpSelection->mPB.y() < lineBuffer.size() && edit->mpSelection->mPB.x() == lineBuffer.at(edit->mpSelection->mPB.y()).size();
    edit->mpSelection->mPBTakingNewline = takesNewline ? edit->mpSelection->mPB : QPoint(-1, -1);

    textEdit()->highlightSelection();
}

/*
 * Clears the selection with index selectionIndex.
 */
void TAccessibleTextEdit::removeSelection(int selectionIndex)
{
    if (selectionIndex != 0) {
        return;
    }

    textEdit()->unHighlight();
    textEdit()->mpSelection->mSelectedRegion = QRegion(0, 0, 0, 0);
    // unHighlight() only deselects the characters, and the screen keeps showing them selected until a repaint
    textEdit()->forceUpdate();
}

/*
 * Set the selection selectionIndex to the range from startOffset to endOffset.
 *
 * See also selection(), addSelection(), and removeSelection().
 */
void TAccessibleTextEdit::setSelection(int selectionIndex, int startOffset, int endOffset)
{
    if (selectionIndex != 0) {
        return;
    }

    addSelection(startOffset, endOffset);
}

/*
 * Convert from line, column coordinates to character offset.
 */
int TAccessibleTextEdit::offsetForPosition(int line, int column) const
{
    int ret = 0;

    for (int i = 0; i < line; i++) {
        // The text() method adds a '\n' to the end of every line, so account
        // for it with the '+ 1' below.
        ret += textEdit()->mpBuffer->line(i).length() + 1;
    }

    ret += column;

    return ret;
}

/*
 * Returns the current cursor position.
 *
 * See also setCursorPosition().
 */
int TAccessibleTextEdit::cursorPosition() const
{
    auto position = offsetForPosition(textEdit()->mpCaret->mCaretLine, textEdit()->mpCaret->mCaretColumn);
    return position;
}

/*
 * Moves the cursor to position.
 *
 * See also cursorPosition().
 */
void TAccessibleTextEdit::setCursorPosition(int position)
{
    if (offsetIsInvalid(position)) {
        return;
    }

    int line = lineForOffset(position);
    int column = columnForOffset(position);

    textEdit()->setCaretPosition(line, column);
}

// performance note - this is called extremely frequently on the same line, should be cached
QString TAccessibleTextEdit::text(QAccessible::Text text) const
{
    if (text == QAccessible::Description) {
        TTextEdit* edit = textEdit();
        if (!edit || !edit->mpHost || !edit->mpBuffer) {
            return QString();
        }
        if (edit->mpHost->caretEnabled()) {
            int linkIndex = edit->mpBuffer->getLinkIndexAt(edit->mpCaret->mCaretLine, edit->mpCaret->mCaretColumn);
            if (linkIndex > 0) {
                return edit->mpBuffer->getLinkTooltip(linkIndex);
            }
        }
        return QAccessibleWidget::text(text);
    }

    if (text != QAccessible::Value) {
        return QAccessibleWidget::text(text);
    }

    return textEdit()->mpBuffer->lineBuffer.join('\n');
}

/*
 * Returns the text from startOffset to endOffset. The startOffset is the
 * first character that will be returned. The endOffset is the first
 * character that will not be returned.
 */
QString TAccessibleTextEdit::text(int startOffset, int endOffset) const
{
    if (offsetIsInvalid(startOffset) || offsetIsInvalid(endOffset)) {
        return QString();
    }

    // A reversed range hands back everything from startOffset on
    if (endOffset < startOffset) {
        endOffset = characterCount();
    }

    // Only the lines the range covers, as the whole scrollback runs to megabytes
    QString ret;
    ret.reserve(endOffset - startOffset);
    int lineStart = 0;
    for (const QString& line : std::as_const(textEdit()->mpBuffer->lineBuffer)) {
        if (lineStart >= endOffset) {
            break;
        }
        // The offset of the '\n' that text() puts after this line
        const int lineEnd = lineStart + line.length();
        if (lineEnd >= startOffset) {
            const int from = std::max(startOffset, lineStart) - lineStart;
            const int to = std::min(endOffset, lineEnd) - lineStart;
            ret += QStringView(line).mid(from, to - from);
            if (endOffset > lineEnd) {
                ret += QChar::LineFeed;
            }
        }
        lineStart = lineEnd + 1;
    }

    return ret;
}

/*
 * Returns the length of the text (total size including spaces).
 */
int TAccessibleTextEdit::characterCount() const
{
    const QStringList& lineBuffer = textEdit()->mpBuffer->lineBuffer;
    if (lineBuffer.isEmpty()) {
        return 0;
    }

    // The length of text(QAccessible::Value), without building it
    qsizetype count = lineBuffer.size() - 1;
    for (const QString& line : lineBuffer) {
        count += line.length();
    }
    return static_cast<int>(count);
}

bool TAccessibleTextEdit::lineIsVisible(int line) const
{
    TTextEdit* edit = textEdit();
    int topLine = edit->imageTopLine();

    return line >= topLine && line < topLine + edit->mScreenHeight;
}

/*
 * Returns the position and size of the character at position offset in
 * screen coordinates.
 */
QRect TAccessibleTextEdit::characterRect(int offset) const
{
    if (offsetIsInvalid(offset)) {
        return QRect();
    }

    int row = lineForOffset(offset);
    int col = columnForOffset(offset);
    TTextEdit* edit = textEdit();
    int topLine = edit->imageTopLine();

    // Check whether the character is visible.
    if (!lineIsVisible(row)) {
        return QRect();
    }

    int fontWidth = edit->mFontWidth;
    int fontHeight = edit->mFontHeight;
    QPoint position = edit->mapToGlobal(QPoint(col * fontWidth, (row - topLine) * fontHeight));

    return QRect(position, QSize(fontWidth, fontHeight));
}

/*
 * Returns the offset of the character at the point in screen coordinates.
 */
int TAccessibleTextEdit::offsetAtPoint(const QPoint& point) const
{
    TTextEdit* edit = textEdit();
    QPoint local = edit->mapFromGlobal(point);
    int line = edit->imageTopLine() + local.y() / edit->mFontHeight;
    int column = local.x() / edit->mFontWidth;

    return offsetForPosition(line, column);
}

/*
 * Ensures that the text between startIndex and endIndex is visible.
 */
void TAccessibleTextEdit::scrollToSubstring(int startIndex, int endIndex)
{
    if (offsetIsInvalid(startIndex) || offsetIsInvalid(endIndex)) {
        return;
    }

    int startLine = lineForOffset(startIndex);
    int endLine = lineForOffset(endIndex);
    TTextEdit* edit = textEdit();

    if (!lineIsVisible(startLine)) {
        edit->scrollTo(startLine);
    }

    if (!lineIsVisible(endLine)) {
        edit->scrollTo(endLine);
    }
}

/*
 * Returns the text attributes at the position offset. In addition the
 * range of the attributes is returned in startOffset and endOffset.
 */
QString TAccessibleTextEdit::attributes(int offset, int* startOffset, int* endOffset) const
{
    // IAccessible2 defines -1 as length and -2 as cursor position.
    if (offset == -2) {
        offset = cursorPosition();
    }

    const int charCount = characterCount();

    // -1 doesn't make much sense here, but it's better to return something.
    // Screen readers may ask for text attributes at the cursor position which
    // may be equal to length.
    if (offset == -1 || offset == charCount) {
        offset = charCount - 1;
    }

    if (offset < 0 || offset > charCount) {
        *startOffset = -1;
        *endOffset = -1;
        return QString();
    }

    TTextEdit* edit = textEdit();
    if (!edit || !edit->mpHost || !edit->mpBuffer) {
        *startOffset = offset;
        *endOffset = offset + 1;
        return QString();
    }

    QString ret = QString();

    const QFont font = edit->font();

    QString family = font.family();
    if (!family.isEmpty()) {
        family = family.replace('\\', QLatin1String("\\\\"));
        family = family.replace(':', QLatin1String("\\:"));
        family = family.replace(',', QLatin1String("\\,"));
        family = family.replace('=', QLatin1String("\\="));
        family = family.replace(';', QLatin1String("\\;"));
        family = family.replace('\"', QLatin1String("\\\""));
        ret += "font-family:" + QLatin1Char('"') + family + QLatin1Char('"') + ";";
    }

    const int fontSize = static_cast<int>(font.pointSize());
    if (fontSize) {
        ret += "font-size:" + QString::fromLatin1("%1pt").arg(fontSize) + ";";
    }

    const int line = lineForOffset(offset);
    const int column = columnForOffset(offset);
    const QFont::Style style = font.style();
    const auto& buffer = edit->mpBuffer->buffer;
    if (line < 0 || line >= static_cast<int>(buffer.size())) {
        *startOffset = offset;
        *endOffset = offset + 1;
        return ret;
    }
    const auto& bufferLine = buffer.at(line);
    if (column < 0 || column >= static_cast<int>(bufferLine.size())) {
        *startOffset = offset;
        *endOffset = offset + 1;
        return ret;
    }
    const TChar& charStyle = bufferLine.at(column);
    // IAccessible2's text attributes don't support the overline attribute.
    const TChar::AttributeFlags attributes = charStyle.allDisplayAttributes();
    const bool isBold = (attributes & TChar::Bold) || font.weight() > QFont::Normal;
    const bool isItalics = (attributes & TChar::Italic) || style == QFont::StyleItalic;
    const bool isStrikeOut = attributes & TChar::StrikeOut;
    const bool isUnderline = attributes & TChar::Underline;
    const bool isReverse = attributes & TChar::Reverse;
    const bool caretIsHere = edit->mpHost->caretEnabled() && edit->mpCaret->mCaretLine == line && edit->mpCaret->mCaretColumn == column;

    // Different weight values are not handled.
    if (isBold) {
        ret += "font-weight:bold;";
    }
    if (isItalics || style != QFont::StyleNormal) {
        ret += "font-style:" + QString::fromLatin1(isItalics ? "italic;" : "oblique;");
    }
    if (isStrikeOut) {
        ret += "text-line-through-type:single;";
    }
    if (isUnderline) {
        ret += "text-underline-type:single;";
    }

    QColor fgColor;
    QColor bgColor;
    if (isReverse != (charStyle.isSelected() != caretIsHere)) {
        fgColor = charStyle.background();
        bgColor = charStyle.foreground();
    } else {
        fgColor = charStyle.foreground();
        bgColor = charStyle.background();
    }
    ret += QString::fromLatin1("color:rgb(%1,%2,%3);").arg(fgColor.red()).arg(fgColor.green()).arg(fgColor.blue());
    ret += QString::fromLatin1("background-color:rgb(%1,%2,%3);").arg(bgColor.red()).arg(bgColor.green()).arg(bgColor.blue());

    const int linkIndex = charStyle.linkIndex();
    if (linkIndex > 0) {
        if (!isUnderline) {
            ret += QLatin1String("text-underline-type:single;");
        }

        // Hoist the link-related lookups so the block below works against
        // local copies rather than dereferencing through edit->mpBuffer for
        // every attribute we emit; the run-expansion below extends the
        // returned [startOffset, endOffset) span over the whole link run.
        TBuffer* buf = edit->mpBuffer;
        const QStringList commands = buf->mLinkStore.getLinksConst(linkIndex);
        const bool linkVisited = buf->isLinkVisited(linkIndex);
        const auto linkState = buf->getLinkState(linkIndex);
        const bool linkSelected = buf->isLinkSelected(linkIndex);
        const bool hasStyling = buf->mLinkStore.hasStyling(linkIndex);

        if (!commands.isEmpty() && !commands.first().isEmpty()) {
            QString url = commands.first();
            // Sanitize: escape semicolons and colons per IAccessible2 spec
            url = url.replace('\\', QLatin1String("\\\\"));
            url = url.replace(';', QLatin1String("\\;"));
            url = url.replace(':', QLatin1String("\\:"));
            ret += QLatin1String("text-link:") + url + QLatin1Char(';');
        }

        if (linkVisited) {
            ret += QLatin1String("text-link-visited:true;");
        }
        if (linkState == Mudlet::HyperlinkStyling::StateDisabled) {
            ret += QLatin1String("text-link-disabled:true;");
        }
        if (linkSelected) {
            ret += QLatin1String("text-link-selected:true;");
        }

        if (hasStyling) {
            const auto styling = buf->mLinkStore.getStyling(linkIndex);
            if (!styling.selection.group.isEmpty()) {
                QString group = styling.selection.group;
                group = group.replace('\\', QLatin1String("\\\\"));
                group = group.replace(';', QLatin1String("\\;"));
                group = group.replace(':', QLatin1String("\\:"));
                ret += QLatin1String("text-link-group:") + group + QLatin1Char(';');
            }
        }
    }

    // Compute the contiguous run of characters on this line that share the
    // same attribute signature so the screen reader doesn't have to re-query
    // for every single character. Per the IAccessible2 spec, *startOffset and
    // *endOffset describe the range over which the returned attributes apply.
    const QRgb sigFg = charStyle.foregroundRgba();
    const QRgb sigBg = charStyle.backgroundRgba();
    const bool sigSelected = charStyle.isSelected();
    const int caretCol = edit->mpCaret->mCaretColumn;
    const bool caretOnThisLine = edit->mpHost->caretEnabled() && edit->mpCaret->mCaretLine == line;
    const int lineSize = static_cast<int>(bufferLine.size());

    auto sameSignature = [&](int col) {
        if (col < 0 || col >= lineSize) {
            return false;
        }
        // The caret cell renders inverted; never merge it into a neighbouring run.
        if (caretOnThisLine && col == caretCol) {
            return col == column;
        }
        if (caretOnThisLine && column == caretCol && col != column) {
            return false;
        }
        const TChar& other = bufferLine.at(col);
        return other.linkIndex() == linkIndex && other.allDisplayAttributes() == attributes && other.foregroundRgba() == sigFg && other.backgroundRgba() == sigBg && other.isSelected() == sigSelected;
    };

    int runStartCol = column;
    while (runStartCol > 0 && sameSignature(runStartCol - 1)) {
        --runStartCol;
    }
    int runEndCol = column;
    while (runEndCol + 1 < lineSize && sameSignature(runEndCol + 1)) {
        ++runEndCol;
    }

    const int lineStartOffset = offset - column;
    *startOffset = lineStartOffset + runStartCol;
    *endOffset = lineStartOffset + runEndCol + 1;

    return ret;
}

// Qt splits Thai into words with a dictionary over a whole script run, and a
// run carries on over the digits, spaces, punctuation and newlines after it, so
// a window of lines only finds the same word boundaries if no Thai run reaches it.
bool TAccessibleTextEdit::thaiRunReaches(int firstLine, int lastLine) const
{
    const QStringList& lineBuffer = textEdit()->mpBuffer->lineBuffer;
    bool windowHasScript = false;
    for (int i = firstLine; i <= lastLine; ++i) {
        for (const QChar c : lineBuffer.at(i)) {
            if (c.script() == QChar::Script_Thai) {
                return true;
            }
            windowHasScript = windowHasScript || c.script() > QChar::Script_Common;
        }
    }

    // A mark joins the run of the character it sits on, whatever its own script
    for (int i = firstLine - 1; i >= 0; --i) {
        const QString& text = lineBuffer.at(i);
        for (auto it = text.crbegin(); it != text.crend(); ++it) {
            if (it->script() == QChar::Script_Thai) {
                return true;
            }
            if (it->script() > QChar::Script_Common && !it->isMark()) {
                return false;
            }
        }
    }
    // Leading digits, spaces and punctuation join the first run with a script
    return !windowHasScript;
}

/*
 * Auxiliary function for textAtOffset(), textBeforeOffset() and textAfterOffset().
 */
QString TAccessibleTextEdit::textAroundOffset(TAccessibleTextEdit::TextOp operation, int offset, QAccessible::TextBoundaryType boundaryType, int* startOffset, int* endOffset) const
{
    // There's no code overlap between the text*Offset() methods in this case, so
    // NoBoundary is always handled by the caller.
    Q_ASSERT_X(boundaryType != QAccessible::TextBoundaryType::NoBoundary, "TAccessibleTextEdit::textAroundOffset", "The caller should have handled NoBoundary.");

    if (boundaryType != QAccessible::TextBoundaryType::CharBoundary && boundaryType != QAccessible::TextBoundaryType::WordBoundary && boundaryType != QAccessible::TextBoundaryType::SentenceBoundary
        && boundaryType != QAccessible::TextBoundaryType::LineBoundary) {
        *startOffset = *endOffset = -1;
        return QString();
    }

    if (offsetIsInvalid(offset)) {
        *startOffset = *endOffset = -1;
        return QString();
    }

    TBuffer* buffer = textEdit()->mpBuffer;

    if (boundaryType == QAccessible::TextBoundaryType::WordBoundary || boundaryType == QAccessible::TextBoundaryType::SentenceBoundary) {
        // Word and sentence boundaries always fall after a '\n' (UAX #29 WB3a,
        // SB4), so neither of the two steps below can go further than the start
        // of the line two before the offset's, or the start of the line two after.
        const QStringList& lineBuffer = buffer->lineBuffer;
        int windowStart = 0;
        const int line = lineForOffset(offset, &windowStart);
        int firstWindowLine = std::max(0, line - 2);
        int lastWindowLine = std::min(static_cast<int>(lineBuffer.size()) - 1, line + 2);
        if (boundaryType == QAccessible::TextBoundaryType::WordBoundary && thaiRunReaches(firstWindowLine, lastWindowLine)) {
            firstWindowLine = 0;
            lastWindowLine = static_cast<int>(lineBuffer.size()) - 1;
        }
        for (int i = firstWindowLine; i < line; ++i) {
            windowStart -= lineBuffer.at(i).length() + 1;
        }
        const QString contents = lineBuffer.mid(firstWindowLine, lastWindowLine - firstWindowLine + 1).join(QChar::LineFeed);

        QTextBoundaryFinder::BoundaryType type = boundaryType == QAccessible::TextBoundaryType::WordBoundary ? QTextBoundaryFinder::BoundaryType::Word : QTextBoundaryFinder::BoundaryType::Sentence;
        QTextBoundaryFinder finder = QTextBoundaryFinder(type, contents);
        int start = 0, end = 0;

        finder.setPosition(offset - windowStart);
        // An offset on a boundary is in the item it starts, not the one it ends, as in
        // Qt's own lookups; the end of the text starts none
        const bool atItemStart = finder.isAtBoundary() && finder.position() < contents.length();

        if (operation == TAccessibleTextEdit::TextOp::BeforeOffset) {
            end = atItemStart ? finder.position() : finder.toPreviousBoundary();
            start = finder.toPreviousBoundary();
        } else if (operation == TAccessibleTextEdit::TextOp::AtOffset) {
            start = atItemStart ? finder.position() : finder.toPreviousBoundary();
            end = finder.toNextBoundary();
        } else {
            start = finder.toNextBoundary();
            end = finder.toNextBoundary();
        }

        if (start == -1 || end == -1) {
            // The documentation doesn't say what to put in startOffset and
            // endOffset in this case.
            *startOffset = *endOffset = 0;
            return QString();
        }

        *startOffset = windowStart + start;
        *endOffset = windowStart + end;

        return contents.mid(start, end - start);
    }

    QString ret;

    if (boundaryType == QAccessible::TextBoundaryType::CharBoundary) {
        if (operation == TAccessibleTextEdit::TextOp::BeforeOffset) {
            offset -= 1;
        } else if (operation == TAccessibleTextEdit::TextOp::AfterOffset) {
            offset += 1;
        }

        if (offset < 0 || offset >= characterCount()) {
            // The documentation doesn't say what to put in startOffset and
            // endOffset in this case.
            *startOffset = *endOffset = 0;
            return QString();
        }

        int lineStart = 0;
        const QString& line = buffer->line(lineForOffset(offset, &lineStart));
        const int column = offset - lineStart;

        ret = QString(column < line.length() ? line.at(column) : QChar(QChar::LineFeed));
        *startOffset = offset;
        *endOffset = offset + 1;
    } else {
        // LineBoundary

        int lineNum = lineForOffset(offset);

        if (operation == TAccessibleTextEdit::TextOp::BeforeOffset) {
            lineNum -= 1;
        } else if (operation == TAccessibleTextEdit::TextOp::AfterOffset) {
            lineNum += 1;
        }

        if (lineNum < 0 || lineNum > buffer->getLastLineNumber()) {
            // The documentation doesn't say what to put in startOffset and
            // endOffset in this case.
            *startOffset = *endOffset = 0;
            return QString();
        }

        QString line(buffer->line(lineNum));

        // Materialize the implicit '\n' at the end of every line.
        ret = line + "\n";

        const QStringList& lineBuffer = buffer->lineBuffer;
        *startOffset = 0;
        for (int i = 0; i < lineNum; i++) {
            // The text() method adds a '\n' to the end of every line, so account
            // for it with the '+ 1' below.
            *startOffset += lineBuffer[i].length() + 1;
        }

        *endOffset = *startOffset + ret.length();
    }

    return ret;
}

/*
 * Returns the text item of type boundaryType that is right after offset
 * offset and sets startOffset and endOffset values to the start and end
 * positions of that item; returns an empty string if there is no such an
 * item. Sets startOffset and endOffset values to -1 on error.
 *
 * This default implementation is provided for small text edits. A word
 * processor or text editor should provide their own efficient
 * implementations. This function makes no distinction between
 * paragraphs and lines.
 *
 * Note: this function can not take the cursor position into account. By
 * convention an offset of -2 means that this function should use the
 * cursor position as offset. Thus an offset of -2 must be converted to
 * the cursor position before calling this function. An offset of -1 is
 * used for the text length and custom implementations of this function
 * have to return the result as if the length was passed in as offset.
 */
QString TAccessibleTextEdit::textAfterOffset(int offset, QAccessible::TextBoundaryType boundaryType, int* startOffset, int* endOffset) const
{
    // This is the simplest case to implement, so get it over with now.
    if (boundaryType == QAccessible::TextBoundaryType::NoBoundary) {
        *startOffset = offset;
        *endOffset = characterCount();

        if (!offsetIsInvalid(offset)) {
            return text(offset, *endOffset);
        }
        return text(QAccessible::Value).mid(offset);
    }

    return textAroundOffset(TAccessibleTextEdit::TextOp::AfterOffset, offset, boundaryType, startOffset, endOffset);
}

/*
 * Returns the text item of type boundaryType at offset offset and sets
 * startOffset and endOffset values to the start and end positions of that
 * item; returns an empty string if there is no such an item. Sets
 * startOffset and endOffset values to -1 on error.
 *
 * This default implementation is provided for small text edits. A word
 * processor or text editor should provide their own efficient
 * implementations. This function makes no distinction between paragraphs
 * and lines.
 *
 * Note: this function can not take the cursor position into account. By
 * convention an offset of -2 means that this function should use the
 * cursor position as offset. Thus an offset of -2 must be converted to
 * the cursor position before calling this function. An offset of -1 is
 * used for the text length and custom implementations of this function
 * have to return the result as if the length was passed in as offset.
 */
QString TAccessibleTextEdit::textAtOffset(int offset, QAccessible::TextBoundaryType boundaryType, int* startOffset, int* endOffset) const
{
    // This is the simplest case to implement, so get it over with now.
    if (boundaryType == QAccessible::TextBoundaryType::NoBoundary) {
        *startOffset = 0;
        *endOffset = characterCount();

        return text(QAccessible::Value);
    }

    return textAroundOffset(TAccessibleTextEdit::TextOp::AtOffset, offset, boundaryType, startOffset, endOffset);
}

/*
 * Returns the text item of type boundaryType that is close to offset
 * offset and sets startOffset and endOffset values to the start and end
 * positions of that item; returns an empty string if there is no such an
 * item. Sets startOffset and endOffset values to -1 on error.
 *
 * This default implementation is provided for small text edits. A word
 * processor or text editor should provide their own efficient
 * implementations. This function makes no distinction between paragraphs
 * and lines.
 *
 * Note: this function can not take the cursor position into account. By
 * convention an offset of -2 means that this function should use the
 * cursor position as offset. Thus an offset of -2 must be converted to
 * the cursor position before calling this function. An offset of -1 is
 * used for the text length and custom implementations of this function
 * have to return the result as if the length was passed in as offset.
 */
QString TAccessibleTextEdit::textBeforeOffset(int offset, QAccessible::TextBoundaryType boundaryType, int* startOffset, int* endOffset) const
{
    // This is the simplest case to implement, so get it over with now.
    if (boundaryType == QAccessible::TextBoundaryType::NoBoundary) {
        *startOffset = 0;
        *endOffset = offset;

        if (!offsetIsInvalid(offset)) {
            return text(0, offset);
        }
        return text(QAccessible::Value).left(offset);
    }

    return textAroundOffset(TAccessibleTextEdit::TextOp::BeforeOffset, offset, boundaryType, startOffset, endOffset);
}

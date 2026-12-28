/***************************************************************************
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

#include "SingleLineTextEdit.h"
#include "TrailingWhitespaceMarker.h"
#include "utils.h"

#include <QColor>
#include <QKeyEvent>
#include <QPalette>
#include <QScrollBar>

namespace {
constexpr qreal scmPlaceholderStrength = 0.6;
} // namespace

SingleLineTextEdit::SingleLineTextEdit(QWidget* parent)
: QPlainTextEdit(parent)
{
    highlighter = new TriggerHighlighter(this->document());
    highlighter->setHighlightingEnabled(true);
    setWordWrapMode(QTextOption::NoWrap);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setTabChangesFocus(true);
    document()->setDocumentMargin(scmDocumentMargin);

    // A field shorter than its line can otherwise be scrolled past the last one, which leaves it looking empty
    connect(verticalScrollBar(), &QAbstractSlider::rangeChanged, this, [this](const int, const int maximum) {
        if (const int lastLine = document()->blockCount() - 1; maximum > lastLine) {
            verticalScrollBar()->setMaximum(lastLine);
        }
    });
}

// strip whitespace formatting marks (middle dots) when copying,
// creating fresh mime data to avoid HTML carrying the marks
QMimeData* SingleLineTextEdit::createMimeDataFromSelection() const
{
    QString text = textCursor().selectedText();
    unmarkQString(&text);
    auto* mimeData = new QMimeData();
    mimeData->setText(text);
    return mimeData;
}

// trap some commonly used multi-line key shortcuts
void SingleLineTextEdit::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
}

// ensure height remains on single line
void SingleLineTextEdit::resizeEvent(QResizeEvent* event)
{
    QPlainTextEdit::resizeEvent(event);
}

// Only the first line fits here; the rest are handed on for the patterns that follow
void SingleLineTextEdit::insertFromMimeData(const QMimeData* source)
{
    if (source->hasText()) {
        QStringList lines = source->text().split(QRegularExpression(qsl("[\r\n]")), Qt::SkipEmptyParts);
        if (!lines.isEmpty()) {
            QPlainTextEdit::insertPlainText(lines.takeFirst());
            if (!lines.isEmpty()) {
                emit signal_pastedExtraLines(lines);
            }
        }
    }
}

// Like QLineEdit: deselect when focus moves to another widget, not when a popup or window borrows it -
// the context menu's Copy runs after this FocusOut.
void SingleLineTextEdit::focusOutEvent(QFocusEvent* event)
{
    QPlainTextEdit::focusOutEvent(event);
    const Qt::FocusReason reason = event->reason();
    if (reason == Qt::ActiveWindowFocusReason || reason == Qt::PopupFocusReason) {
        return;
    }
    QTextCursor cursor = textCursor();
    cursor.clearSelection();
    setTextCursor(cursor);
}

void SingleLineTextEdit::setHighlightingEnabled(bool enabled)
{
    highlighter->setHighlightingEnabled(enabled);
    rehighlight();
}

void SingleLineTextEdit::setTheme(const QString& themeName)
{
    highlighter->setTheme(themeName);
}

void SingleLineTextEdit::setFieldColors(const QColor& background, const QColor& text)
{
    if (!background.isValid() || !text.isValid()) {
        return;
    }

    QPalette fieldPalette = palette();
    fieldPalette.setColor(QPalette::Base, background);
    fieldPalette.setColor(QPalette::Text, text);
    // Read against the inside of the field, not against the form
    QColor placeholderColor = text;
    placeholderColor.setAlphaF(scmPlaceholderStrength);
    fieldPalette.setColor(QPalette::PlaceholderText, placeholderColor);
    setPalette(fieldPalette);
    viewport()->setPalette(fieldPalette);
    viewport()->setAutoFillBackground(true);

    highlighter->setFieldColors(background, text);
}

void SingleLineTextEdit::rehighlight()
{
    if (toPlainText().isEmpty()) {
        return;
    }

    highlighter->rehighlight();
}

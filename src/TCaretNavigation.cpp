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

#include "TCaretNavigation.h"

#include "Host.h"
#include "TBuffer.h"
#include "TCaretPane.h"
#include "TCommandLine.h"
#include "TConsole.h"
#include "TLinkInteraction.h"
#include "TMainConsole.h"
#include "TTextSelection.h"
#include "mudlet.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFocusEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QTextBoundaryFinder>

#include <algorithm>
#include <limits>
#include <utility>

namespace {
// Caret columns are QChar indices, but the caret keys step over a whole character - a surrogate pair, a letter and its
// combining marks, an emoji sequence - as a mouse selection does, so a copy never ends halfway through one
int characterStart(const QString& line, const int column)
{
    if (column <= 0 || column >= line.size()) {
        return column;
    }
    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, line);
    graphemes.setPosition(column);
    return graphemes.isAtBoundary() ? column : static_cast<int>(graphemes.toPreviousBoundary());
}

int nextCharacter(const QString& line, const int column)
{
    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, line);
    graphemes.setPosition(column);
    const qsizetype next = graphemes.toNextBoundary();
    return static_cast<int>(next == -1 ? line.size() : next);
}

int previousCharacter(const QString& line, const int column)
{
    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, line);
    graphemes.setPosition(column);
    return std::max(0, static_cast<int>(graphemes.toPreviousBoundary()));
}
} // namespace

TCaretNavigation::TCaretNavigation(TCaretPane& pane, Host* pHost)
: mPane(pane)
, mpHost(pHost)
{
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
    // A menu item may open a dialog, whose keys caret mode's keyboard grab would keep for this pane
    QObject::connect(&mPane.links(), &TLinkInteraction::aboutToRunMenuPick, mPane.widget(), [this]() {
        mPane.widget()->releaseKeyboard();
    });
    QObject::connect(&mPane.links(), &TLinkInteraction::menuPickRan, mPane.widget(), [this]() {
        if (!borrowsCaretMode() && mpHost && mpHost->caretEnabled() && mPane.widget()->hasFocus()) {
            mPane.widget()->grabKeyboard();
        }
    });
#endif
}

bool TCaretNavigation::borrowsCaretMode() const
{
    const TConsole* pConsole = mPane.console();
    return pConsole && (pConsole->getType() & (TConsole::CentralDebugConsole | TConsole::ErrorConsole));
}

void TCaretNavigation::moveToLink(bool first)
{
    TBuffer& buffer = mPane.textBuffer();
    // The first, or last, of the links on lines the view shows
    int line = -1;
    int column = -1;
    int nextLine = 0;
    int nextColumn = -1;
    bool wrapped = false;
    // Walked forward rather than searched back from the end, which would skip a link the end sits on
    while (buffer.findNextLink(nextLine, nextColumn, nextLine, nextColumn, &wrapped) && !wrapped) {
        if (mPane.lineHidden(nextLine)) {
            continue;
        }
        line = nextLine;
        column = nextColumn;
        if (first) {
            break;
        }
    }
    // Or a stop of the view's own, as a section's summary is, when that comes sooner
    const int edge = first ? -1 : std::numeric_limits<int>::max();
    int stopLine = 0;
    int stopColumn = 0;
    if (mPane.nextStop(edge, edge, first, stopLine, stopColumn)
        && (line < 0 || (first ? std::pair(stopLine, stopColumn) < std::pair(line, column) : std::pair(stopLine, stopColumn) > std::pair(line, column)))) {
        line = stopLine;
        column = stopColumn;
    }
    if (line < 0) {
        return;
    }
    setPosition(line, column);
}

void TCaretNavigation::setPosition(int line, int column, const bool keepBankedColumn)
{
    TBuffer& buffer = mPane.textBuffer();
    // A column carried over from another line, or given by a screen reader, can land inside a character. Tab looks for
    // the next link after the one under the caret, so a link starting on a combining mark keeps the caret on that mark.
    if (line >= 0 && line < buffer.lineBuffer.size()) {
        const int start = characterStart(buffer.lineBuffer.at(line), column);
        if (buffer.getLinkIndexAt(line, start) == buffer.getLinkIndexAt(line, column)) {
            column = start;
        }
    }
    if (!keepBankedColumn && (line != mCaretLine || column != mCaretColumn)) {
        mOldCaretColumn = 0;
    }
    // Set first: the announcement and updateCaret() below can have a screen reader read the caret back
    mCaretLine = line;
    mCaretColumn = column;

    if (!mpHost || !mpHost->caretEnabled()) {
        return;
    }

    int linkIndex = buffer.getLinkIndexAt(line, column);
    int previousFocusedLink = buffer.getFocusedLink();

    if (linkIndex > 0) {
        if (previousFocusedLink != linkIndex) {
            buffer.setFocusedLink(linkIndex);
            mPane.links().announceFocus(linkIndex);
        }
    } else {
        if (previousFocusedLink != 0) {
            buffer.setFocusedLink(0);
        }
    }

    mPane.updateCaret();
}

void TCaretNavigation::initialize()
{
    int line = qMax(0, static_cast<int>(mPane.textBuffer().lineBuffer.length()) - 2);
    // Not on a line the view does not show, which the caret arriving would have it show
    while (line > 0 && mPane.lineHidden(line)) {
        --line;
    }
    setPosition(line, 0);
}

// Its strings stay in the "TTextEdit" translation context, where their existing translations live
bool TCaretNavigation::keyPress(QKeyEvent* event)
{
    if (!mpHost || !mpHost->caretEnabled()) {
        return false;
    }
    TBuffer& buffer = mPane.textBuffer();
    TTextSelection& selection = mPane.selection();
    TConsole* pConsole = mPane.console();

    if (mpHost->caretShortcutMatches(event)) {
        mpHost->setCaretEnabled(false);
        // Not passed to QWidget, which would ignore it and send a Tab up the
        // parents' focus chain - onto the main toolbar when it is shown
        if (pConsole && pConsole->mpCommandLine) {
            mpHost->setFocusOnHostActiveCommandLine();
            return true;
        }
        return false;
    }

    // #7933 Auto-reditect focus to command line from output window when press alpha-numeric characters
    // skips ctrl,alt, etc. This improves experiencie and makes fast switch to screenreader users focusing on output
    // Space on a focused link is an activation, handled with Return below. The focus is only
    // refreshed when the caret moves, so deleteLine() or a buffer trim can leave it naming a
    // link that is no longer under the caret.
    const int focusedLinkIndex = buffer.getFocusedLink();
    const bool activatesFocusedLink = event->key() == Qt::Key_Space && focusedLinkIndex > 0 && !buffer.linkIsNote(focusedLinkIndex)
                                      && buffer.getLinkIndexAt(mCaretLine, mCaretColumn) == focusedLinkIndex && !buffer.mLinkStore.getLinksConst(focusedLinkIndex).isEmpty();
    // Space on a line that is a control of its own, as a section's summary is, works it and is not typed
    if (event->key() == Qt::Key_Space && !activatesFocusedLink && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) && mPane.activateLine(mCaretLine)) {
        return true;
    }
    if (!activatesFocusedLink && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) && !event->text().isEmpty() && event->text().front().isPrint()) {
        if (pConsole && pConsole->mpCommandLine) {
            mpHost->setCaretEnabled(false);
            mpHost->setFocusOnHostActiveCommandLine();
            QKeyEvent newEvent(event->type(), event->key(), event->modifiers(), event->text(), event->isAutoRepeat(), event->count());
            qApp->sendEvent(pConsole->mpCommandLine, &newEvent);
            return true;
        }
        // if not command line ignore
    }

    // deleteLine() can empty the buffer, or shorten it past the caret, without moving the caret
    if (buffer.lineBuffer.isEmpty()) {
        switch (event->key()) {
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Home:
        case Qt::Key_End:
        case Qt::Key_PageUp:
        case Qt::Key_PageDown:
            return true;
        default:
            break;
        }
    } else if (mCaretLine >= buffer.lineBuffer.size()) {
        initialize();
    }

    qsizetype newCaretLine = -1;
    qsizetype newCaretColumn = -1;

    auto adjustCaretColumn = [&]() {
        // If the new line is shorter, we need to adjust the column.
        qsizetype newLineLength = buffer.line(newCaretLine).length();
        if (mCaretColumn >= newLineLength) {
            newCaretColumn = newLineLength == 0 ? 0 : newLineLength - 1;

            // Don't overwrite a previously saved old column value. We will want
            // to return to the original column that was selected by the user.
            if (mOldCaretColumn == 0) {
                mOldCaretColumn = mCaretColumn;
            }
        } else if (mOldCaretColumn != 0) {
            if (mOldCaretColumn < newLineLength) {
                // Now that the line is long enough again, restore the old column value.
                newCaretColumn = mOldCaretColumn;
                mOldCaretColumn = 0;
            } else {
                newCaretColumn = newLineLength - 1;
            }
        }
        // setPosition() moves a column inside a character back to its start, so bank the one the user was in
        if (mOldCaretColumn == 0 && characterStart(buffer.line(newCaretLine), static_cast<int>(newCaretColumn)) != newCaretColumn) {
            mOldCaretColumn = newCaretColumn;
        }
    };

    // A line the view shows nothing of is stepped over, on in the direction of travel; with none that way, back to the
    // nearest that shows, which at the furthest is the line the caret is on
    auto passHiddenLines = [&](const bool forward) {
        if (newCaretLine < 0 || !mPane.lineHidden(static_cast<int>(newCaretLine))) {
            return;
        }
        const qsizetype lastLine = std::max<qsizetype>(0, buffer.lineBuffer.size() - 1 - (buffer.lineBuffer.last().isEmpty() ? 1 : 0));
        const qsizetype step = forward ? 1 : -1;
        qsizetype line = newCaretLine;
        while (line >= 0 && line <= lastLine && mPane.lineHidden(static_cast<int>(line))) {
            line += step;
        }
        if (line < 0 || line > lastLine) {
            line = newCaretLine;
            while (line != mCaretLine && line >= 0 && line <= lastLine && mPane.lineHidden(static_cast<int>(line))) {
                line -= step;
            }
            if (line < 0 || line > lastLine) {
                line = mCaretLine;
            }
        }
        newCaretLine = line;
    };

    // The next link on a line the view shows; wrapped when the search went round the end to reach it
    auto findShownLink = [&](const bool forward, int& outLine, int& outCol, bool& wrapped) {
        int fromLine = mCaretLine;
        int fromColumn = mCaretColumn;
        wrapped = false;
        while (true) {
            bool wrappedNow = false;
            const bool found = forward ? buffer.findNextLink(fromLine, fromColumn, outLine, outCol, &wrappedNow) : buffer.findPreviousLink(fromLine, fromColumn, outLine, outCol, &wrappedNow);
            // Round the end a second time, every link is on a line that does not show
            if (!found || (wrappedNow && wrapped)) {
                return false;
            }
            wrapped = wrapped || wrappedNow;
            if (!mPane.lineHidden(outLine)) {
                return true;
            }
            fromLine = outLine;
            fromColumn = outCol;
        }
    };

    // True when it handed the focus on to the script buttons, which the key press then belongs to
    auto navigateToLink = [&](bool forward) -> bool {
        int outLine = 0;
        int outCol = 0;
        bool wrapped = false;
        const bool found = findShownLink(forward, outLine, outCol, wrapped);
        int stopLine = 0;
        int stopColumn = 0;
        const auto stopComesFirst = [&]() {
            return !found || (forward ? std::pair(stopLine, stopColumn) < std::pair(outLine, outCol) : std::pair(stopLine, stopColumn) > std::pair(outLine, outCol));
        };
        // A stop of the view's own, as a section's summary is, is taken in its place among the links
        if (mPane.nextStop(mCaretLine, mCaretColumn, forward, stopLine, stopColumn) && (wrapped || stopComesFirst())) {
            newCaretLine = stopLine;
            newCaretColumn = stopColumn;
            return false;
        }
        if (found && !wrapped) {
            newCaretLine = outLine;
            newCaretColumn = outCol;
            return false;
        }
        // Past either end of the links, or with none, the focus goes on to the script buttons instead of wrapping,
        // as a web page's controls follow its links
        if (mpHost->mainConsoleView() && mpHost->mainConsoleView()->focusKeyboardButton(forward)) {
            return true;
        }
        // Round the end, to the first, or last, of the links and the view's own stops
        const int edge = forward ? -1 : std::numeric_limits<int>::max();
        const bool stopFound = mPane.nextStop(edge, edge, forward, stopLine, stopColumn);
        if (!found && !stopFound) {
            return false;
        }
        const bool toStop = stopFound && stopComesFirst();
        newCaretLine = toStop ? stopLine : outLine;
        newCaretColumn = toStop ? stopColumn : outCol;
        {
            if (auto* pMudlet = mudlet::self()) {
                QString message;
                if (forward) {
                    //: Screen-reader announcement when forward link navigation (Tab / Ctrl+]) wraps past the last link back to the first
                    message = QCoreApplication::translate("TTextEdit", "Wrapping to first link");
                } else {
                    //: Screen-reader announcement when backward link navigation (Shift+Tab / Ctrl+[) wraps past the first link back to the last
                    message = QCoreApplication::translate("TTextEdit", "Wrapping to last link");
                }
                pMudlet->announce(message, QString(), true);
            }
        }
        return false;
    };

    // Either end can be a column carried over from another line; mPB is the last QChar selected, so it takes the rest
    // of its character
    auto selectWholeCharacters = [&]() {
        if (selection.mPA.y() >= 0 && selection.mPA.y() < buffer.lineBuffer.size()) {
            selection.mPA.setX(characterStart(buffer.lineBuffer.at(selection.mPA.y()), selection.mPA.x()));
        }
        if (selection.mPB.y() >= 0 && selection.mPB.y() < buffer.lineBuffer.size()) {
            const QString& endLine = buffer.lineBuffer.at(selection.mPB.y());
            if (selection.mPB.x() >= 0 && selection.mPB.x() < endLine.size()) {
                selection.mPB.setX(nextCharacter(endLine, selection.mPB.x()) - 1);
            }
        }
    };

    auto updateSelection = [&](bool useNewColumn) {
        if (QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier) && !selection.mShiftSelection) {
            selection.mShiftSelection = true;
            selection.mDragStart.setY(mCaretLine);
            selection.mDragStart.setX(mCaretColumn);
            selection.mDragSelectionEnd.setY(newCaretLine);
            // Anchor the moving end at the new caret position (mirroring the
            // continuation branch below). Using the old column here made the
            // first Shift+Arrow press produce a zero-width selection, so the
            // selection lagged one character/word behind the caret and an
            // immediate Ctrl+C copied nothing. Guard against the sentinel
            // newCaretColumn (-1) that Shift+Left leaves when the caret is
            // already at the top-left (0, 0), keeping the safe fallback.
            selection.mDragSelectionEnd.setX(useNewColumn && newCaretColumn >= 0 ? newCaretColumn : mCaretColumn);
            mPane.unHighlight();
            selection.normalise();
            selectWholeCharacters();
            mPane.highlightSelection();
        } else if (selection.mShiftSelection) {
            if (!QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)) {
                selection.mShiftSelection = false;
                mPane.unHighlight();
                selection.mSelectedRegion = QRegion(0, 0, 0, 0);

                // keep cursor position as-is because it is only the selection that should be cleared
                newCaretLine = mCaretLine;
                newCaretColumn = mCaretColumn;
                return;
            }
            selection.mDragSelectionEnd.setY(newCaretLine);
            selection.mDragSelectionEnd.setX(useNewColumn ? newCaretColumn : mCaretColumn);

            mPane.unHighlight();
            selection.normalise();
            selectWholeCharacters();
            mPane.highlightSelection();
        }
    };

    const int key = event->key();
    switch (key) {
    case Qt::Key_Up: {
        if (mCaretLine == 0) {
            newCaretLine = mCaretLine;
            newCaretColumn = 0;
        } else {
            newCaretLine = mCaretLine - 1;
            newCaretColumn = mCaretColumn;
        }

        passHiddenLines(false);
        adjustCaretColumn();
        updateSelection(true);
    } break;
    case Qt::Key_Down: {
        int emptyLastLine = buffer.lineBuffer.last().isEmpty();
        if (mCaretLine >= buffer.lineBuffer.length() - 1 - emptyLastLine) {
            newCaretLine = mCaretLine;
            newCaretColumn = buffer.line(mCaretLine).length() - 1;
        } else {
            newCaretLine = mCaretLine + 1;
            newCaretColumn = mCaretColumn;
        }

        passHiddenLines(true);
        adjustCaretColumn();
        updateSelection(true);
    } break;
    case Qt::Key_Left: {
        bool jumpedLines = false;
        if (mCaretColumn > 0) {
            if (QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
                const auto& line = buffer.line(mCaretLine);
                QTextBoundaryFinder finder(QTextBoundaryFinder::Word, line);
                finder.setPosition(mCaretColumn);
                int nextBoundary{};
                QString currentLetter{};

                do {
                    nextBoundary = finder.toPreviousBoundary();
                    currentLetter = line.mid(nextBoundary, 1);
                } while (nextBoundary != 0 && mCtrlSelectionIgnores.contains(currentLetter));

                newCaretLine = mCaretLine;
                newCaretColumn = nextBoundary;
            } else {
                newCaretLine = mCaretLine;
                newCaretColumn = previousCharacter(buffer.lineBuffer.at(mCaretLine), mCaretColumn);
            }
        } else if (mCaretLine > 0) {
            newCaretLine = mCaretLine - 1;
            passHiddenLines(false);
            newCaretColumn = newCaretLine == mCaretLine ? mCaretColumn : buffer.lineBuffer.at(newCaretLine).length() - 1;
            jumpedLines = true;
        }

        // use newCaretColumn if we jumped lines or the selection extends to the left of the cursor
        const bool selectionBehindCursor = newCaretColumn < mCaretColumn;

        updateSelection(jumpedLines || selectionBehindCursor);
    } break;
    case Qt::Key_Right: {
        bool jumpedLines = false;
        const QString& caretLineText = buffer.lineBuffer.at(mCaretLine);
        const int nextColumn = nextCharacter(caretLineText, mCaretColumn);
        if (nextColumn < caretLineText.length()) {
            if (QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
                const auto& line = buffer.line(mCaretLine);
                QTextBoundaryFinder finder(QTextBoundaryFinder::Word, line);
                finder.setPosition(mCaretColumn);
                int nextBoundary{};
                QString currentLetter{};

                do {
                    nextBoundary = finder.toNextBoundary();
                    currentLetter = line.mid(nextBoundary, 1);
                } while (nextBoundary != line.length() && mCtrlSelectionIgnores.contains(currentLetter));

                nextBoundary = std::min<qsizetype>(nextBoundary, line.length() - 1);
                newCaretColumn = nextBoundary;
                newCaretLine = mCaretLine;
            } else {
                newCaretColumn = nextColumn;
                newCaretLine = mCaretLine;
            }
            // last line of the buffer is empty, so we need to check for that:
        } else if (mCaretLine < (buffer.lineBuffer.length() - 2)) {
            newCaretLine = mCaretLine + 1;
            passHiddenLines(true);
            newCaretColumn = newCaretLine == mCaretLine ? mCaretColumn : 0;
            jumpedLines = true;
        } else {
            // last line, last character in the buffer
            newCaretLine = mCaretLine;
            newCaretColumn = mCaretColumn;
        }

        // use newCaretColumn if we jumped lines or the selection extends to the right of the cursor
        const bool selectionBehindCursor = newCaretColumn > mCaretColumn;

        updateSelection(jumpedLines || selectionBehindCursor);
    } break;
    case Qt::Key_Home:
        if (QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
            newCaretLine = 0;
            newCaretColumn = 0;
            if (auto* app = mudlet::self()) {
                //: Screen-reader announcement when the user presses Ctrl+Home in caret mode to jump to the start of the buffer
                app->announce(QCoreApplication::translate("TTextEdit", "Jumped to start of buffer."), QString(), true);
            }
        } else {
            newCaretColumn = 0;
        }
        newCaretColumn = 0;
        break;
    case Qt::Key_End:
        if (QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
            const int emptyLastLine = buffer.lineBuffer.last().isEmpty() ? 1 : 0;
            // A cleared buffer holds a single empty line, which is both the first and the trailing one
            newCaretLine = std::max(0, static_cast<int>(buffer.lineBuffer.length()) - 1 - emptyLastLine);
            passHiddenLines(true);
            newCaretColumn = std::max(0, static_cast<int>(buffer.lineBuffer[newCaretLine].length()) - 1);
            if (auto* app = mudlet::self()) {
                //: Screen-reader announcement when the user presses Ctrl+End in caret mode to jump to the latest (most recent) content in the buffer
                app->announce(QCoreApplication::translate("TTextEdit", "Jumped to latest content."), QString(), true);
            }
        } else {
            newCaretColumn = buffer.lineBuffer.at(mCaretLine).length() - 1;
        }
        break;
    case Qt::Key_PageUp:
        newCaretLine = std::max(mCaretLine - mPane.pageRows(), 0);
        passHiddenLines(false);
        break;
    case Qt::Key_PageDown:
        newCaretLine = std::min<qsizetype>(mCaretLine + mPane.pageRows(), buffer.lineBuffer.length() - 2);
        passHiddenLines(true);
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space: {
        if (!pConsole) {
            break;
        }
        const int focusedLink = buffer.getFocusedLink();
        switch (mPane.links().activateFocused()) {
        case TLinkInteraction::Activate::none:
            if (mPane.activateLine(mCaretLine)) {
                return true;
            }
            break;
        case TLinkInteraction::Activate::ignored:
            return false;
        case TLinkInteraction::Activate::redraw:
            mPane.forceUpdate();
            return true;
        case TLinkInteraction::Activate::ran:
            return true;
        case TLinkInteraction::Activate::menu:
            mPane.showLinkMenuAt(focusedLink, mPane.caretGlobalPosition(), true);
            return true;
        }
        break;
    }
    case Qt::Key_C:
        if (QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
            if (!QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)) {
                mPane.paneCopySelection(false);
            } else {
                mPane.paneCopySelection(true);
            }
        }
        break;
    case Qt::Key_Tab: {
        if (!(event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier))) {
            if (navigateToLink(true)) {
                event->accept();
                return true;
            }
        }
        break;
    }
    case Qt::Key_Backtab: {
        if (navigateToLink(false)) {
            event->accept();
            return true;
        }
        break;
    }
    // Alternate forward/backward link navigation for cases where Tab or
    // Shift+Tab is consumed by the caret-mode toggle or reassigned by the user.
    case Qt::Key_BracketRight: {
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            if (navigateToLink(true)) {
                event->accept();
                return true;
            }
        }
        break;
    }
    case Qt::Key_BracketLeft: {
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            if (navigateToLink(false)) {
                event->accept();
                return true;
            }
        }
        break;
    }
    case Qt::Key_Menu: {
        showKeyboardContextMenu();
        return true;
    }

    case Qt::Key_F10: {
        // Shift+F10 opens context menu on focused link (standard accessibility shortcut)
        if (event->modifiers() & Qt::ShiftModifier) {
            showKeyboardContextMenu();
            return true;
        }
        break;
    }
    }

    // Did the key press change the caret position?
    if (newCaretLine == -1 && newCaretColumn == -1) {
        return false;
    }

    if (newCaretLine == -1) {
        newCaretLine = mCaretLine;
    }

    if (newCaretColumn == -1) {
        newCaretColumn = mCaretColumn;
    }

    const bool verticalMove = key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_PageUp || key == Qt::Key_PageDown;
    setPosition(newCaretLine, newCaretColumn, verticalMove);
    return true;
}

bool TCaretNavigation::shortcutOverride(QKeyEvent* event)
{
    // While caret mode is active its shortcut (Tab, Ctrl+Tab or F6) must
    // beat any application-wide QShortcut - the profile-switching ones
    // use Ctrl+Tab by default and all of them can be remapped onto these
    // keys - so claim it here, and on macOS post the KeyPress Cocoa
    // withholds, for the caret-toggling code in keyPress():
    if (mpHost && mpHost->caretEnabled() && mpHost->caretShortcutMatches(event)) {
        event->accept();
        TCommandLine::pressClaimedControlTab(mPane.widget(), event);
        return true;
    }
    return false;
}

bool TCaretNavigation::keepsTabKeys() const
{
    return mpHost && mpHost->caretEnabled();
}

void TCaretNavigation::focusIn(QFocusEvent* event)
{
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
    // The central debug console's and the error console's menus never took the grab from the profile's own console
    if (!borrowsCaretMode() && mpHost && mpHost->caretEnabled() && event->reason() == Qt::PopupFocusReason) {
        mPane.widget()->grabKeyboard();
    }
#else
    Q_UNUSED(event)
#endif
}

void TCaretNavigation::focusOut(QFocusEvent* event)
{
    // Avoid disabling caret mode when the window is merely deactivated
    // (e.g., user Alt+Tabs away). This preserves focus for screen reader
    // users like NVDA so returning to Mudlet restores the original widget
    // rather than forcing focus to the command line. This pane's own menus only
    // borrow the focus and hand it back on closing, so caret mode stays on; a menu bar's may open a dialog.
    const QWidget* popup = QApplication::activePopupWidget();
    if (event->reason() == Qt::PopupFocusReason && popup && popup->parentWidget() == mPane.widget()) {
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
        // Caret mode's keyboard grab would otherwise beat the popup to every key
        mPane.widget()->releaseKeyboard();
#endif
    } else if (!borrowsCaretMode() && mpHost && mpHost->caretEnabled() && event->reason() != Qt::ActiveWindowFocusReason) {
        mpHost->setCaretEnabled(false);
    }
}

void TCaretNavigation::showKeyboardContextMenu()
{
    switch (mPane.links().menuKeyOnFocused()) {
    case TLinkInteraction::Activate::none: {
        // The central debug console builds its own menu in TTextEdit::contextMenuEvent()
        TConsole* pConsole = mPane.console();
        if (!(pConsole && pConsole->getType() == TConsole::CentralDebugConsole)) {
            mPane.showContextMenu(mPane.caretGlobalPosition());
        }
        return;
    }
    case TLinkInteraction::Activate::redraw:
        mPane.forceUpdate();
        return;
    case TLinkInteraction::Activate::ignored:
    case TLinkInteraction::Activate::ran:
        return;
    case TLinkInteraction::Activate::menu:
        // Show popup at caret position (not mouse position) since this is keyboard-driven
        mPane.showLinkMenuAt(mPane.textBuffer().getFocusedLink(), mPane.caretGlobalPosition(), false);
        return;
    }
}

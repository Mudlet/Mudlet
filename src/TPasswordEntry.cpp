/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vperetokin@hey.com            *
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

#include "TPasswordEntry.h"

#include "Host.h"
#include "HostManager.h"
#include "KeyUnit.h"
#include "TCommandLine.h"
#include "TConsole.h"
#include "TMainConsole.h"
#include "TTabBar.h"
#include "TTextEdit.h"
#include "mudlet.h"
#include "uiDesign.h"

#include <QAction>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QSplitter>
#include <QStyleOptionFrame>
#include <QTextCursor>
#include <QTimer>

using namespace std::chrono_literals;

TPasswordEntry::TPasswordEntry(Host* pHost, TCommandLine* pCommandLine, QWidget* parent)
: QLineEdit(parent)
, mpHost(pHost)
, mpCommandLine(pCommandLine)
{
    setObjectName(qsl("passwordEntry_%1").arg(pHost->getName()));
    setFont(pCommandLine->font());
    followCommandLineColours();
    // It lies over the command line, which has no frame either
    setFrame(false);
    // Top-aligned, so followRow() places the text rather than QLineEdit centring it a pixel off the row
    setAlignment((alignment() & Qt::AlignHorizontal_Mask) | Qt::AlignTop);
    connect(pCommandLine, &TCommandLine::rowsMoved, this, &TPasswordEntry::followRow);
    // A profile's sheet arrives as the application's too
    connect(mudlet::self(), &mudlet::signal_appStyleSheetChanged, this, &TPasswordEntry::followCommandLineColours);

    mpRevealAction = addAction(QIcon(qsl(":/icons/password-show-on.png")), QLineEdit::TrailingPosition);
    connect(mpRevealAction, &QAction::triggered, this, [this]() {
        setRevealed(echoMode() != QLineEdit::Normal);
    });
    setRevealed(false);
    connect(this, &QLineEdit::textChanged, this, [this]() {
        mHoldsOnlyTypedAhead = false;
    });

    //: Placeholder text of the box the game's request for hidden input is answered with
    setPlaceholderText(tr("Enter password"));
    //: Tooltip of the box the game's request for hidden input is answered with; Esc closes it so the command line can be used instead
    setToolTip(tr("Enter password or press Esc"));

    // A late keychain password must not overwrite what the player has started typing
    connect(this, &QLineEdit::textEdited, pHost, &Host::passwordEntryEdited);

    // A revealed password is still not for the selection clipboard: QLineEdit
    // copies a Normal-mode selection there on every mouse release and keyboard
    // selection, and a middle click would then paste it into a command line
    if (QClipboard* pClipboard = QGuiApplication::clipboard(); pClipboard->supportsSelection()) {
        connect(pClipboard, &QClipboard::selectionChanged, this, &TPasswordEntry::slot_selectionClipboardChanged);
    }

    connect(mudlet::self(), &mudlet::signal_adjustAccessibleNames, this, &TPasswordEntry::slot_adjustAccessibleNames);
    slot_adjustAccessibleNames();
}

void TPasswordEntry::slot_selectionClipboardChanged()
{
    QClipboard* pClipboard = QGuiApplication::clipboard();
    if (echoMode() != QLineEdit::Normal || !pClipboard->ownsSelection()) {
        return;
    }
    // A selection made meanwhile in an output pane is left alone
    if (pClipboard->text(QClipboard::Selection) == selectedText()) {
        pClipboard->clear(QClipboard::Selection);
    }
}

void TPasswordEntry::setRevealed(const bool revealed)
{
    setEchoMode(revealed ? QLineEdit::Normal : QLineEdit::Password);
    // setEchoMode(Normal) clears these, so they are put back after every change
    setInputMethodHints(inputMethodHints() | Qt::ImhHiddenText | Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
    if (revealed) {
        mpRevealAction->setIcon(QIcon(qsl(":/icons/password-show-off.png")));
        //: Name and tooltip of the button that hides the text typed into the hidden-input box again
        mpRevealAction->setText(tr("Hide password"));
    } else {
        mpRevealAction->setIcon(QIcon(qsl(":/icons/password-show-on.png")));
        //: Name and tooltip of the button that shows the text typed into the hidden-input box
        mpRevealAction->setText(tr("Show password"));
    }
    mpRevealAction->setToolTip(mpRevealAction->text());
}

void TPasswordEntry::takeTypedAhead(const QString& typedAhead)
{
    setText(typedAhead);
    mHoldsOnlyTypedAhead = true;
}

void TPasswordEntry::setReopened()
{
    mReopened = true;
    //: Placeholder text of the hidden-input box when it opens again after the player pressed Esc on an empty one and their next line did not make the game stop hiding input. Keep it short: the box is only as wide as the command line, and the tooltip below carries the full instruction
    setPlaceholderText(tr("Esc stops hiding input"));
    //: Tooltip of the hidden-input box when it opens again after the player pressed Esc on an empty one and their next line did not make the game stop hiding input
    setToolTip(tr("Still hidden - Esc on the empty box stops hiding input until the game says otherwise"));
    slot_adjustAccessibleNames();
}

void TPasswordEntry::slot_adjustAccessibleNames()
{
    const bool multipleProfilesActive = (HostManager::self()->getHostCount() > 1);
    const QString hostName{mpHost ? mpHost->getName() : QString()};
    if (multipleProfilesActive) {
        //: Accessibility-friendly name of the hidden-input box when more than one profile is loaded, %1 is the profile name
        setAccessibleName(tr("Hidden input for \"%1\" profile.").arg(hostName));
    } else {
        //: Accessibility-friendly name of the hidden-input box when only one profile is loaded
        setAccessibleName(tr("Hidden input."));
    }
    if (mReopened) {
        //: Accessibility-friendly description of the hidden-input box after the player stepped past it once with Esc
        setAccessibleDescription(tr("The game is still hiding what you type. Enter sends the text straight to the game, without aliases or history. "
                                    "Esc empties the box; Esc on an empty box stops hiding input until the game says otherwise."));
    } else {
        //: Accessibility-friendly description of the hidden-input box
        setAccessibleDescription(tr("The game asks for hidden input. Enter sends the text straight to the game, without aliases or history. "
                                    "Esc empties the box; Esc on an empty box closes it so you can use the command line instead."));
    }
}

void TPasswordEntry::submit()
{
    // Hidden again before the text goes, so that VoiceOver does not read the
    // removed text aloud and a later destruction zero-fills the buffer - and
    // before the text is read, since changing the echo mode makes Qt copy it
    setRevealed(false);
    QString line = text();
    // Before any edit to `line`: that leaves it the only holder of the buffer
    // the keystrokes went into, for the send path to zero, rather than a copy
    // that leaves the original to be freed unzeroed. Also clears the undo history.
    setText(QString());
    // A pasted line break must not make a second line; sendData() strips only the line feed
    line.remove(QChar::CarriageReturn);
    line.remove(QChar::LineFeed);
    if (mpHost->sendPasswordEntry(std::move(line))) {
        setPlaceholderText(QString());
    } else {
        //: Placeholder text of the hidden-input box after Enter when the line could not be sent because Mudlet is not connected to the game
        setPlaceholderText(tr("Not sent - not connected to the game"));
        //: Shown in the game window when Enter in the hidden-input box could not send the line because Mudlet is not connected to the game
        mpHost->postMessage(tr("[ WARN ]  - The line typed into the hidden-input box was not sent: Mudlet is not connected to the game."));
    }
    emit submitted();
}

void TPasswordEntry::followCommandLineColours()
{
    if (!mpCommandLine) {
        return;
    }
    const QPalette& palette = mpCommandLine->mRegularPalette;
    setPalette(palette);
    // Under the console foot's style sheet Qt paints a line edit's panel in the application's Base whatever its palette
    // says, so the box would not match the command line it lies over. A sheet set here outranks a script's, so a
    // script's sheet naming QLineEdit keeps the box, as it keeps the foot's other fields. Asked of the sheets above the box,
    // which a script can move into a user window with the command line; under the foot the walk starts above its
    // splitter, as the foot's own does, as the splitter's sheet is Mudlet's and names QLineEdit too
    TMainConsole* pConsole = mpHost ? mpHost->mainConsoleView() : nullptr;
    QWidget* pSheetTarget = this;
    if (pConsole && pConsole->commandSplitter && pConsole->commandSplitter->isAncestorOf(this)) {
        pSheetTarget = pConsole->commandSplitter;
    }
    if (uiDesign::scriptSheetTakes(qsl("QLineEdit"), pSheetTarget)) {
        setStyleSheet(QString());
        return;
    }
    setStyleSheet(qsl("QLineEdit { background-color: %1; color: %2; placeholder-text-color: %3; }")
                          .arg(uiDesign::rgba(palette.color(QPalette::Base)), uiDesign::rgba(palette.color(QPalette::Text)), uiDesign::rgba(palette.color(QPalette::PlaceholderText))));
}

bool TPasswordEntry::event(QEvent* event)
{
    if (!mpHost || mpHost->isClosingDown() || !mpCommandLine) {
        return QLineEdit::event(event);
    }

    if (event->type() == QEvent::ParentChange) {
        followCommandLineColours();
    }

    if (event->type() == QEvent::ShortcutOverride) {
        // Only the command line's own claims: accepting every ShortcutOverride
        // would disable all application shortcuts
        if (mpCommandLine->claimsShortcutOverride(static_cast<QKeyEvent*>(event))) {
            event->accept();
            TCommandLine::pressClaimedControlTab(this, static_cast<QKeyEvent*>(event));
            return true;
        }
        return QLineEdit::event(event);
    }

    if (event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        handleKeyPress(ke);
        // Accepted even when unhandled, so it never propagates up the parent chain
        ke->accept();
        return true;
    }

    return QLineEdit::event(event);
}

void TPasswordEntry::handleKeyPress(QKeyEvent* ke)
{
    // macOS delivers the arrow keys with the keypad modifier, so it does not
    // count as one - as TCommandLine treats them
    const Qt::KeyboardModifiers modifiers = ke->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier | Qt::GroupSwitchModifier);

    if (mpHost->caretShortcutMatches(ke)) {
        mpHost->setCaretEnabled(true);
        return;
    }

    switch (ke->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (modifiers == Qt::NoModifier) {
            submit();
            return;
        }
        break;
    case Qt::Key_Escape:
        if (modifiers == Qt::NoModifier) {
            if (text().isEmpty()) {
                emit dismissed();
            } else {
                // Also clears the undo history
                setText(QString());
            }
            return;
        }
        break;
    case Qt::Key_Tab:
    case Qt::Key_Up:
    case Qt::Key_Down:
        if (modifiers == Qt::NoModifier) {
            return;
        }
        break;
    case Qt::Key_Backtab:
        // Shift+Tab, with the Shift still reported
        if (modifiers == Qt::NoModifier || modifiers == Qt::ShiftModifier) {
            return;
        }
        break;
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
        if (modifiers == Qt::NoModifier) {
            scrollConsole(ke->key() == Qt::Key_PageUp);
            return;
        }
        break;
    default:
        break;
    }

    if (ke->matches(QKeySequence::Copy)) {
        mpCommandLine->copyConsoleSelection();
        return;
    }
    // In both echo modes: a revealed password is still not for the clipboard
    if (ke->matches(QKeySequence::Cut) || ke->matches(QKeySequence::Undo) || ke->matches(QKeySequence::Redo)) {
        return;
    }

    // A printable key with no modifier, or with the ones a keyboard layout uses
    // to reach characters - AltGr arrives as Ctrl+Alt on Windows, Option as Alt
    // on macOS - is typed, so a numpad digit bound to a direction still types a
    // digit of the password. Everything else is offered to the key bindings first.
    const QString text = ke->text();
    const bool printable = !text.isEmpty() && text.front().isPrint();
    const Qt::KeyboardModifiers modifierKeys = ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    const bool altGr = (modifierKeys & Qt::ControlModifier) && (modifierKeys & Qt::AltModifier);
#if defined(Q_OS_MACOS)
    const bool layoutModifier = altGr || modifierKeys == Qt::AltModifier;
#else
    const bool layoutModifier = altGr;
#endif
    if (printable && (modifierKeys == Qt::NoModifier || layoutModifier)) {
        QLineEdit::event(ke);
        return;
    }

    if (mpHost->getKeyUnit()->processDataStream(static_cast<Qt::Key>(ke->key()), ke->modifiers())) {
        return;
    }

    if ((ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier | Qt::KeypadModifier | Qt::GroupSwitchModifier)) == Qt::ControlModifier && ke->key() >= Qt::Key_0
        && ke->key() <= Qt::Key_9) {
        const int tabNumber = ke->key() == Qt::Key_0 ? 10 : (ke->key() - Qt::Key_0);
        if (mudlet::self()->mpTabBar->count() >= tabNumber) {
            mudlet::self()->slot_tabChanged(tabNumber - 1);
            return;
        }
    }

    // Whatever its modifiers, a Tab that no binding took is still no way out of
    // the box: QWidget::event() would move the focus on for some of them
    if (ke->key() == Qt::Key_Tab || ke->key() == Qt::Key_Backtab) {
        return;
    }

    QLineEdit::event(ke);
}

void TPasswordEntry::scrollConsole(const bool up)
{
    TConsole* pConsole = mpCommandLine->console();
    if (!pConsole) {
        return;
    }
    if (up) {
        pConsole->scrollUp(0);
        QTimer::singleShot(0ms, this, [this]() {
            if (TConsole* pC = mpCommandLine ? mpCommandLine->console() : nullptr) {
                pC->scrollUp(pC->mUpperPane->getScreenHeight());
            }
        });
    } else {
        pConsole->scrollDown(pConsole->mUpperPane->getScreenHeight());
    }
}

void TPasswordEntry::resizeEvent(QResizeEvent* event)
{
    QLineEdit::resizeEvent(event);
    followRow();
}

// The text goes on the command line's first row, so the line does not jump as the box comes and goes. The box has
// the command line's geometry, so the two share coordinates.
void TPasswordEntry::followRow()
{
    if (!mpCommandLine) {
        return;
    }
    QStyleOptionFrame option;
    initStyleOption(&option);
    const QRect contents = style()->subElementRect(QStyle::SE_LineEditContents, &option, this);
    const int rowTop = mpCommandLine->viewport()->geometry().top() + mpCommandLine->cursorRect(QTextCursor(mpCommandLine->document())).top();
    QMargins margins = textMargins();
    // QLineEdit draws top-aligned text a pixel under the top of its contents
    margins.setTop(std::max(0, rowTop - contents.top() - 1));
    margins.setBottom(0);
    if (margins != textMargins()) {
        setTextMargins(margins);
    }
}

void TPasswordEntry::focusInEvent(QFocusEvent* event)
{
    // Not on a switch back to the application, which would overwrite the
    // record just as it would for the command line itself
    if (event->reason() != Qt::ActiveWindowFocusReason && mpHost && mpHost->mainConsoleView() && mpCommandLine) {
        mpHost->mainConsoleView()->recordActiveCommandLine(mpCommandLine);
    }
    QLineEdit::focusInEvent(event);
}

void TPasswordEntry::mousePressEvent(QMouseEvent* event)
{
    QLineEdit::mousePressEvent(event);
    if (mpHost) {
        mudlet::self()->activateProfile(mpHost);
    }
}

void TPasswordEntry::mouseReleaseEvent(QMouseEvent* event)
{
    QLineEdit::mouseReleaseEvent(event);
    if (mpHost) {
        mudlet::self()->activateProfile(mpHost);
    }
}

void TPasswordEntry::contextMenuEvent(QContextMenuEvent* event)
{
    // Paste only: the standard menu's copy, cut, select-all and undo would put
    // the text where it must not go
    auto* pMenu = new QMenu(this);
    pMenu->setAttribute(Qt::WA_DeleteOnClose);
    //: Context menu entry of the hidden-input box
    pMenu->addAction(tr("Paste"), this, &QLineEdit::paste);
    pMenu->popup(event->globalPos());
    event->accept();
}

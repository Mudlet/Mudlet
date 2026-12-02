/***************************************************************************
 *   Copyright (C) 2020 by Ian Adkins - ieadkins@gmail.com                 *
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


#include "dlgSourceEditorFindArea.h"

#include "uiDesign.h"
#include "utils.h"

#include <QApplication>
#include <QDebug>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QKeySequence>

#include <algorithm>

namespace {
constexpr int scmFindBarPadding = 6;
constexpr int scmFindBarSpacing = 4;
// After Find next and after Replace all, so the bar reads as three groups: find, replace, close
constexpr int scmFindBarGroupGap = 6;
constexpr int scmFindBarFieldWidth = 190;
} // namespace

dlgSourceEditorFindArea::dlgSourceEditorFindArea(QWidget* pParentWidget)
: QWidget(pParentWidget)
{
    // init generated dialog
    setupUi(this);
    setObjectName(qsl("editorFindBar"));
    // A plain QWidget paints no background from a sheet without it
    setAttribute(Qt::WA_StyledBackground);

    horizontalLayout->setContentsMargins(scmFindBarPadding, scmFindBarPadding, scmFindBarPadding, scmFindBarPadding);
    horizontalLayout->setSpacing(scmFindBarSpacing);
    horizontalLayout->insertSpacing(horizontalLayout->indexOf(lineEdit_replaceText), scmFindBarGroupGap);
    horizontalLayout->insertSpacing(horizontalLayout->indexOf(pushButton_close), scmFindBarGroupGap);
    nameControls();

    mpLastField = lineEdit_findText;
    // A focus event has no field for the widget that lost the keyboard, so the last place it was, other than a button,
    // is noted as it moves
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* pNow) {
        if (pNow && pNow->window() == window() && !buttons().contains(qobject_cast<QPushButton*>(pNow))) {
            mpLastFocus = pNow;
        }
    });
    lineEdit_findText->installEventFilter(this);
    lineEdit_replaceText->installEventFilter(this);
    for (QPushButton* pButton : buttons()) {
        // Not TabFocus, which the style hint can answer: with macOS "Keyboard navigation" off, Tab stops only on StrongFocus
        pButton->setFocusPolicy(Qt::StrongFocus);
        pButton->installEventFilter(this);
    }

    applyAppearance();
    uiDesign::restyleOnInputHeightChange({this}, this, [this]() {
        applyAppearance();
    });
}

void dlgSourceEditorFindArea::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        retranslateUi(this);
        nameControls();
    }
}

QList<QPushButton*> dlgSourceEditorFindArea::buttons() const
{
    return {pushButton_findPrevious, pushButton_findNext, pushButton_replace, pushButton_replaceAll, pushButton_close};
}

void dlgSourceEditorFindArea::nameControls()
{
    const QString returnKey = QKeySequence(Qt::Key_Return).toString(QKeySequence::NativeText);
    const QString shiftReturnKeys = QKeySequence(Qt::SHIFT | Qt::Key_Return).toString(QKeySequence::NativeText);
    const QString escapeKey = QKeySequence(Qt::Key_Escape).toString(QKeySequence::NativeText);

    //: Accessible name of the field in the script editor's find bar that the words to look for in the code are typed into
    lineEdit_findText->setAccessibleName(tr("Find in code"));
    //: Accessible name of the field in the script editor's find bar that the words to put in place of a match are typed into
    lineEdit_replaceText->setAccessibleName(tr("Replace with"));

    //: Accessible name of the up arrow button in the script editor's find bar, which selects the match before the current one
    pushButton_findPrevious->setAccessibleName(tr("Find previous"));
    //: Tooltip of the up arrow button in the script editor's find bar, which selects the match before the current one. %1 is the key combination that does the same from the find field, Shift+Return, as this platform writes it
    pushButton_findPrevious->setToolTip(tr("Find previous (%1)").arg(shiftReturnKeys));
    //: Accessible name of the down arrow button in the script editor's find bar, which selects the match after the current one
    pushButton_findNext->setAccessibleName(tr("Find next"));
    //: Tooltip of the down arrow button in the script editor's find bar, which selects the match after the current one. %1 is the key that does the same from the find field, Return, as this platform writes it
    pushButton_findNext->setToolTip(tr("Find next (%1)").arg(returnKey));
    //: Accessible name and tooltip of the button in the script editor's find bar that puts the replacement in place of the selected match
    const QString replace = tr("Replace");
    pushButton_replace->setAccessibleName(replace);
    pushButton_replace->setToolTip(replace);
    //: Accessible name and tooltip of the button in the script editor's find bar that puts the replacement in place of every match in the script at once
    const QString replaceAll = tr("Replace all");
    pushButton_replaceAll->setAccessibleName(replaceAll);
    pushButton_replaceAll->setToolTip(replaceAll);
    //: Accessible name of the cross button that closes the find bar over the script editor's code
    pushButton_close->setAccessibleName(tr("Close find bar"));
    //: Tooltip of the cross button that closes the find bar over the script editor's code. %1 is the key that does the same from anywhere in the bar, Escape, as this platform writes it
    pushButton_close->setToolTip(tr("Close find bar (%1)").arg(escapeKey));
}

// A line edit hints a width of about seventeen characters, short of what a term and its replacement need
QSize dlgSourceEditorFindArea::sizeHint() const
{
    QSize hint = QWidget::sizeHint();
    for (const QLineEdit* pField : {lineEdit_findText, lineEdit_replaceText}) {
        hint.rwidth() += std::max(0, scmFindBarFieldWidth - pField->sizeHint().width());
    }
    return hint;
}

// Nothing else may set a sheet on the bar: whichever setStyleSheet() lands last wins
void dlgSourceEditorFindArea::applyAppearance()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    setStyleSheet(qsl("QWidget#editorFindBar { background-color: %1; border: %2px solid %3; border-radius: %4px; }")
                          .arg(tokens.card.name(), QString::number(uiDesign::scmInputBorderWidth), tokens.border.name(), QString::number(uiDesign::scmRadiusPanel))
                  + uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(this), qsl("#editorFindBar")) + uiDesign::iconButtonStyleSheet(qsl("#editorFindBar QPushButton"), tokens));

    const int side = uiDesign::inputHeight(this);
    const QList<QPair<QPushButton*, QString>> glyphs{{pushButton_findPrevious, qsl(":/icons/notepad-chevron-up.svg")},
                                                     {pushButton_findNext, qsl(":/icons/editor-chevron-down.svg")},
                                                     {pushButton_replace, qsl(":/icons/editor-replace.svg")},
                                                     {pushButton_replaceAll, qsl(":/icons/editor-replace-all.svg")},
                                                     {pushButton_close, qsl(":/icons/editor-clear.svg")}};
    for (const auto& [pButton, glyph] : glyphs) {
        pButton->setIcon(uiDesign::tintedIcon(glyph, tokens));
        pButton->setIconSize(QSize(uiDesign::scmIconButtonGlyphSize, uiDesign::scmIconButtonGlyphSize));
        pButton->setFixedSize(side, side);
    }
    // A new font or sheet moves the bar's size hint, so it is placed again
    emit signal_sourceEditorMovementNecessary();
}

bool dlgSourceEditorFindArea::eventFilter(QObject* obj, QEvent* event)
{
    if (event->type() == QEvent::FocusIn && (obj == lineEdit_findText || obj == lineEdit_replaceText)) {
        mpLastField = static_cast<QLineEdit*>(obj);
    }

    if (obj == lineEdit_findText) {
        if (event->type() == QEvent::KeyPress) {
            QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);
            if (keyEvent->key() == Qt::Key_Enter || keyEvent->key() == Qt::Key_Return) {
                if (keyEvent->modifiers().testFlag(Qt::ShiftModifier)) {
                    emit signal_sourceEditorFindPrevious();
                } else {
                    emit signal_sourceEditorFindNext();
                }
                return true;
            }
        }
    } else if (obj == lineEdit_replaceText) {
        if (event->type() == QEvent::KeyPress) {
            QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);
            if (keyEvent->key() == Qt::Key_Enter || keyEvent->key() == Qt::Key_Return) {
                emit signal_sourceEditorReplace();
                if (keyEvent->modifiers().testFlag(Qt::ShiftModifier)) {
                    emit signal_sourceEditorFindPrevious();
                } else {
                    emit signal_sourceEditorFindNext();
                }
                return true;
            }
        }
    } else if (auto* pButton = qobject_cast<QPushButton*>(obj); pButton && buttons().contains(pButton)) {
        // A click would leave the accent hairline on the button, so the keyboard goes back to where it was: a player
        // typing in the code who clicks Find next types on in the code. The click itself still lands, as the press
        // reaches the button after its FocusIn
        if (event->type() == QEvent::FocusIn && static_cast<QFocusEvent*>(event)->reason() == Qt::MouseFocusReason) {
            QWidget* pBack = mpLastFocus;
            if (!pBack || !pBack->isVisible() || !pBack->isEnabled()) {
                pBack = mpLastField;
            }
            if (pBack) {
                pBack->setFocus(Qt::OtherFocusReason);
                return true;
            }
        }
        // A push button outside a dialog takes only Space
        if (event->type() == QEvent::KeyPress) {
            QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);
            if (keyEvent->key() == Qt::Key_Enter || keyEvent->key() == Qt::Key_Return) {
                // Once per press however long it is held, as Space does
                if (!keyEvent->isAutoRepeat()) {
                    pButton->click();
                }
                return true;
            }
        }
    } else {
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide || event->type() == QEvent::Resize) {
            emit signal_sourceEditorMovementNecessary();
        }
    }
    return QObject::eventFilter(obj, event);
}

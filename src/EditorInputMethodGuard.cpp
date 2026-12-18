/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                                  *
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

#include "EditorInputMethodGuard.h"

#include "edbee/texteditorwidget.h"
#include "edbee/views/components/texteditorcomponent.h"

#include <QInputMethodEvent>

EditorInputMethodGuard::EditorInputMethodGuard(edbee::TextEditorWidget* pEditor, QObject* pParent)
: QObject(pParent)
{
    if (pEditor && pEditor->textEditorComponent()) {
        pEditor->textEditorComponent()->installEventFilter(this);
    }
}

bool EditorInputMethodGuard::eventFilter(QObject* pWatched, QEvent* pEvent)
{
    // edbee does not end a composition on a click, yet the click moves the
    // selection off the preedit text an empty event would cancel
    if (pEvent->type() == QEvent::MouseButtonPress) {
        mComposing = false;
    }
    if (pEvent->type() != QEvent::InputMethod) {
        return QObject::eventFilter(pWatched, pEvent);
    }

    auto* pInputMethodEvent = static_cast<QInputMethodEvent*>(pEvent);
    const bool carriesNoChange = pInputMethodEvent->preeditString().isEmpty() && pInputMethodEvent->commitString().isEmpty() && pInputMethodEvent->replacementLength() == 0;
    if (carriesNoChange && !mComposing) {
        pInputMethodEvent->accept();
        return true;
    }

    mComposing = !pInputMethodEvent->preeditString().isEmpty();
    return QObject::eventFilter(pWatched, pEvent);
}

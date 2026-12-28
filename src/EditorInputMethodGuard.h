#ifndef MUDLET_EDITORINPUTMETHODGUARD_H
#define MUDLET_EDITORINPUTMETHODGUARD_H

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

#include <QObject>

namespace edbee {
class TextEditorWidget;
}

/*
 * edbee's TextEditorComponent::inputMethodEvent() replaces the selection with
 * the event's commit string even when the event carries no text at all. ibus
 * sends exactly such an event when the window loses focus or is moved, which
 * deleted selected code. An empty event only has work to do when it ends a
 * composition, whose preedit text edbee keeps selected; any other one is
 * swallowed here.
 */
class EditorInputMethodGuard : public QObject
{
    Q_OBJECT

public:
    explicit EditorInputMethodGuard(edbee::TextEditorWidget* pEditor, QObject* pParent = nullptr);

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;

private:
    bool mComposing = false;
};

#endif // MUDLET_EDITORINPUTMETHODGUARD_H

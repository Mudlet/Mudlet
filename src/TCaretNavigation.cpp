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
#include "TLinkInteraction.h"

TCaretNavigation::TCaretNavigation(TCaretPane& pane, Host* pHost)
: mPane(pane)
, mpHost(pHost)
{
}

void TCaretNavigation::moveToLink(bool first)
{
    TBuffer& buffer = mPane.textBuffer();
    int line = 0;
    int column = 0;
    if (!buffer.findNextLink(0, -1, line, column)) {
        return;
    }
    // Walked forward rather than searched back from the end, which would skip a link the end sits on
    int nextLine = line;
    int nextColumn = column;
    bool wrapped = false;
    while (!first && buffer.findNextLink(line, column, nextLine, nextColumn, &wrapped) && !wrapped) {
        line = nextLine;
        column = nextColumn;
    }
    setPosition(line, column);
}

void TCaretNavigation::setPosition(int line, int column)
{
    mCaretLine = line;
    mCaretColumn = column;

    if (!mpHost || !mpHost->caretEnabled()) {
        return;
    }

    TBuffer& buffer = mPane.textBuffer();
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
    const int line = qMax(0, static_cast<int>(mPane.textBuffer().lineBuffer.length()) - 2);
    setPosition(line, 0);
}

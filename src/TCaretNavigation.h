#ifndef MUDLET_TCARETNAVIGATION_H
#define MUDLET_TCARETNAVIGATION_H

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

#include <QPointer>
#include <QStringList>

class Host;
class QFocusEvent;
class QKeyEvent;
class TCaretPane;

// The caret of caret mode, in buffer lines and columns, and the keys that move it. The pane's keyPressEvent(),
// event() for ShortcutOverride, focusNextPrevChild(), focusInEvent() and focusOutEvent() each hand over to it.
class TCaretNavigation
{
public:
    // Made after the pane's links: it holds the keyboard grab back while one of their menu picks runs
    TCaretNavigation(TCaretPane& pane, Host* pHost);
    Q_DISABLE_COPY(TCaretNavigation)

    void initialize();
    // Any move but Up, Down, PageUp and PageDown picks a column, so it drops the one they keep for a longer line
    void setPosition(int line, int column, bool keepBankedColumn = false);
    // Onto the first or the last link, where Tab leaving the script buttons lands; nowhere new with no links
    void moveToLink(bool first);
    // False when the key is not the caret's, and the view hands it to its base class's keyPressEvent()
    bool keyPress(QKeyEvent* event);
    // The caret mode key arriving as a ShortcutOverride; true when it was claimed
    bool shortcutOverride(QKeyEvent* event);
    // Whether Tab and Backtab stay with the view, for the caret's link keys
    bool keepsTabKeys() const;
    void focusIn(QFocusEvent* event);
    void focusOut(QFocusEvent* event);
    void showKeyboardContextMenu();

    // Moved by setPosition(), which also moves the link focus with it
    int mCaretLine = 0;
    int mCaretColumn = 0;
    // If the current line is shorter than the previous one, hold here the
    // previous column value so that we can return to it if the next line is
    // long enough again.
    int mOldCaretColumn = 0;

private:
    // The central debug console and the error console share their Host's caret mode without driving it
    bool borrowsCaretMode() const;

    TCaretPane& mPane;
    QPointer<Host> mpHost;
    // skip over the following characters when searching for a word
    const QStringList mCtrlSelectionIgnores = {" ", ".", ",", ";", ":", "\"", "'", "`", "!", "?", "\\", "/", "|", "~", "*", "(", ")", "[", "]", "{", "}", "<", ">"};
};

#endif // MUDLET_TCARETNAVIGATION_H

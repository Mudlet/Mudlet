#ifndef MUDLET_TCARETPANE_H
#define MUDLET_TCARETPANE_H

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

#include <QFont>
#include <QPoint>
#include <QRect>

class QWidget;
class TBuffer;
class TCaretNavigation;
class TConsole;
class TLinkInteraction;
class TTextSelection;

// What the caret keys and the accessible text ask of the view they work on. Lines and columns are buffer lines and
// QChar indices into them, whatever the view draws them as.
class TCaretPane
{
public:
    virtual ~TCaretPane() = default;
    virtual QWidget* widget() = 0;
    virtual TBuffer& textBuffer() const = 0;
    virtual TConsole* console() const = 0;
    virtual TTextSelection& selection() const = 0;
    virtual TLinkInteraction& links() const = 0;
    virtual TCaretNavigation& caret() const = 0;
    // Buffer lines a page key moves the caret by
    virtual int pageRows() const = 0;
    // The caret moved: brings it into view, repaints, and tells a screen reader. A screen reader may read the caret
    // straight back from inside it.
    virtual void updateCaret() = 0;
    // Marks the selection's characters on the buffer, repaints, and tells a screen reader; called before the caret
    // moves to the selection's new end
    virtual void highlightSelection() = 0;
    // Unmarks them and tells a screen reader, without repainting or forgetting where the selection was drawn
    virtual void unHighlight() = 0;
    virtual void forceUpdate() = 0;
    virtual void paneCopySelection(bool asHtml) = 0;
    // Both menus are parented on widget(): losing the focus to any other popup ends caret mode
    virtual void showContextMenu(const QPoint& globalPosition) = 0;
    virtual void showLinkMenuAt(int linkIndex, const QPoint& globalPosition, bool alreadyActivated) = 0;
    // Where a menu opened from the keyboard goes
    virtual QPoint caretGlobalPosition() = 0;
    // Where a cell is on the screen; empty when it is not in view
    virtual QRect cellRectOnScreen(int line, int column) = 0;
    // The line (y) and column (x) at a point of the screen
    virtual QPoint cellAtScreenPoint(const QPoint& globalPoint) = 0;
    virtual bool lineVisible(int line) = 0;
    // Brings the line into view
    virtual void scrollToLine(int line) = 0;
    // The font the character is drawn in
    virtual QFont fontAt(int line, int column) = 0;
    // A line the view shows nothing of, as in a folded section: the caret keys step over it and its links are no Tab
    // stops
    virtual bool lineHidden(int /*line*/) const { return false; }
    // The nearest place after (or before) the cell that is a Tab stop of its own, as a section's summary is; false
    // when there is none that way
    virtual bool nextStop(int /*fromLine*/, int /*fromColumn*/, bool /*forward*/, int& /*outLine*/, int& /*outColumn*/) const { return false; }
    // Enter or Space on a line with no link under the caret; false when the line has nothing to work
    virtual bool activateLine(int /*line*/) { return false; }
};

#endif // MUDLET_TCARETPANE_H

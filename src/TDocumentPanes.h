#ifndef MUDLET_TDOCUMENTPANES_H
#define MUDLET_TDOCUMENTPANES_H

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

#include <QObject>
#include <QPointer>
#include <QSize>

class QScrollBar;
class QSplitter;
class TConsole;
class TDocumentView;

// The document view of a console: an upper pane, and a lower one that shows the newest text while the upper is
// scrolled back. It answers the console's calls in the console's terms, lines included.
class TDocumentPanes : public QObject
{
    Q_OBJECT

public:
    // Whether every main console shows the document view whatever its profile asks, for testing: MUDLET_DOCUMENT_VIEW
    // if set, else documentView in Mudlet.ini; off by default
    static bool wanted();

    TDocumentPanes(TConsole* pConsole, QSplitter* pSplitter, QScrollBar* pScrollBar);
    ~TDocumentPanes() override;

    TDocumentView* upper() const;
    TDocumentView* lower() const;
    void setShown(bool shown);
    bool shown() const { return mShown; }

    bool usesWheel(bool up) const;
    bool scrollUp(int lines);
    bool scrollDown(int lines);
    void scrollTo(int line, int column = -1);
    // Unfolds any section that hides the row, as for a search hit on it
    void revealRow(int row);
    // Whether the row was among the new lines already read out to a screen reader
    bool readOut(int row) const;
    // Scrolls the least that shows the row in the upper view, opening or closing the split as scrolling does
    void showRow(int row, int column);
    void clearSplit();
    bool followsNewLines() const;
    // Lines a page key moves by
    int pageRows() const;
    QSize nominalGridSize() const;

    void showNewLines();
    void forceUpdate();
    // Rows were added, removed or renumbered somewhere other than the two ends
    void contentEdited();
    // How links look changed
    void dropLayouts();
    void rowsChanged(int firstRow, int lastRow);
    void restyle();
    // From the view the last selection began in, the upper one before any
    bool copySelection();
    void copySelectionToSearchBar();
    void clearSelection();

signals:
    // The lower view showed or hid, or the pair showed again, which changes what the views are called
    void splitChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    int lineHeight() const;
    void scrollUpPixels(int pixels);
    void scrollDownPixels(int pixels);
    void openSplit();
    void closeSplit();
    // What the grid leaves after a scroll: the buffer's cursor on the first row below the upper pane (the end while
    // following), and the scroll bar
    void afterScroll();
    // Moves the buffer's cursor and the model's copy of it together
    void setCursorLine(int line);
    void updateScrollBar();
    // Reads out the lines that came since it last did, when a screen reader wants them
    void announceNewLines();
    // A section folded or unfolded: an unfolded one's summary is kept in view, and a screen reader is told
    void foldChanged(qint64 summaryLineId);
    // A screen reader is told which way a section now stands, and hears the lines an unfolding shows
    void announceFold(int summaryRow);
    void scrollBarMoved(int value);
    void reportSize();

    QPointer<TConsole> mpConsole;
    QPointer<QSplitter> mpSplitter;
    QPointer<QScrollBar> mpScrollBar;
    QPointer<TDocumentView> mpUpper;
    QPointer<TDocumentView> mpLower;
    QPointer<TDocumentView> mpLastSelected;
    bool mShown = false;
    // The line id one past the last line read out; lines are read out once for the pair of views, counted past trims
    qint64 mAnnouncedUpTo = 0;
    bool mSplitSized = false;
    // Set while the scroll bar is moved to match the view, which scrollBarMoved() must not take for the player
    bool mUpdatingScrollBar = false;
    QMetaObject::Connection mScrollBarConnection;
};

#endif // MUDLET_TDOCUMENTPANES_H

#ifndef MUDLET_TDOCUMENTVIEW_H
#define MUDLET_TDOCUMENTVIEW_H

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

#include "TCaretPane.h"
#include "TDocumentStyle.h"
#include "TDocumentTables.h"
#include "TParagraphIndex.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <memory>
#include <unordered_map>

class TBuffer;
class TCaretNavigation;
class TConsole;
class TDocumentSections;
class TPaintPacer;
class TParagraphLayout;
class QTimer;
class TLinkInteraction;
class TTextSelection;

// One pane of a console's document view: the buffer drawn as paragraphs of any height, scrolled by the pixel
class TDocumentView : public QWidget, public TCaretPane
{
    Q_OBJECT

public:
    TDocumentView(TConsole* pConsole, QWidget* parent, bool isLowerPane);
    ~TDocumentView() override;

    // Brings the view up to the buffer: rows added at the end, rows trimmed off the top. Stays on the last line when
    // it was there.
    void showNewLines();
    // These rows' characters changed where they stand
    void rowsChanged(int firstRow, int lastRow);
    // Rows were added, removed or renumbered somewhere other than the two ends
    void contentEdited();
    void bufferCleared();
    // The fonts, the colours or whether timestamps show changed
    void restyle();
    // How links look changed, which the laid out paragraphs carry, but not their text
    void dropLayouts();
    void forceUpdate() override { update(); }

    qint64 documentHeight() const { return mIndex.totalHeight(); }
    qint64 scrollOffset() const { return mOffset; }
    qint64 maximumScrollOffset() const;
    bool atTail() const { return mAnchor.following; }
    void scrollToOffset(qint64 offset);
    // Positive is down
    void scrollByPixels(int pixels);
    void scrollToTail();
    // Puts the row's paragraph at the bottom of the view, as the grid's scrollTo() does with a line; where the paragraph
    // is taller than the view, the row's character at `column`, or its last, goes at the bottom instead
    void scrollToRow(int row, int column = -1);
    int firstVisibleRow() const;
    int lastVisibleRow() const;
    // The view's size in cells of the display font
    QSize nominalGridSize() const;
    // How many of the display font's characters a line of plain text this wide holds
    int columnsFor(int width) const;
    const TDocumentStyle& style() const { return mStyle; }
    // Which collapsible sections are folded: its own record, or the one it was told to share
    TDocumentSections& sections() const { return *mpSections; }
    // A console's two panes fold together
    void useSectionsOf(TDocumentView& other);

    // The paragraph under a point of the view and the point measured from its top left; head is -1 outside the text
    struct Hit
    {
        int head = -1;
        QPointF inParagraph;
    };
    Hit paragraphAt(const QPoint& point) const;

    bool hasSelectedText() const;
    void clearSelection();
    // Ends a drag whose release went elsewhere, so a press in the other view is not taken for its button still held
    void stopDragScroll();
    // False with nothing to copy
    bool copySelection();
    void copySelectionAsHtml();
    void selectAll();
    void copySelectionToSearchBar();
    // Where the row's own drawn lines are, or with a column the line that cell is drawn on, in pixels from the document's
    // top, its paragraph laid out first
    std::pair<qint64, qint64> rowSpan(int row, int column = -1);

    QWidget* widget() override { return this; }
    TBuffer& textBuffer() const override { return buffer(); }
    TConsole* console() const override;
    TTextSelection& selection() const override { return *mpSelection; }
    TLinkInteraction& links() const override { return *mpLinks; }
    TCaretNavigation& caret() const override { return *mpCaret; }
    int pageRows() const override;
    void updateCaret() override;
    void highlightSelection() override;
    void unHighlight() override;
    void paneCopySelection(bool asHtml) override;
    void showContextMenu(const QPoint& globalPosition) override;
    void showLinkMenuAt(int linkIndex, const QPoint& globalPosition, bool alreadyActivated) override;
    QPoint caretGlobalPosition() override;
    QRect cellRectOnScreen(int line, int column) override;
    QPoint cellAtScreenPoint(const QPoint& globalPoint) override;
    bool lineVisible(int line) override;
    void scrollToLine(int line) override { emit rowWanted(line, -1); }
    QFont fontAt(int line, int column) override;
    bool lineHidden(int line) const override;
    bool nextStop(int fromLine, int fromColumn, bool forward, int& outLine, int& outColumn) const override;
    bool activateLine(int line) override;

signals:
    // After anything that may move the offset or change either height, every paint included
    void scrolled();
    // The wheel turned, or a drag held at an edge, by this many pixels, positive down; what scrolls is the console's
    // to decide, as the split opens and closes with it
    void scrollWanted(int pixels);
    // A selection is about to start here, which ends the one in the console's other view
    void selectionStarted();
    // The selection's marks on the buffer changed, which the other view of it draws too
    void selectionChanged();
    // A row the upper view should show, for the caret or a screen reader; the lower view's is not connected, as it
    // stays at the newest text
    void rowWanted(int row, int column);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool focusNextPrevChild(bool next) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    friend class DocumentAccessibleTextTest;
    friend class DocumentAnnouncementsTest;
    friend class DocumentCaretTest;
    friend class DocumentPanesTest;
    friend class DocumentLinksTest;
    friend class DocumentMarksTest;
    friend class DocumentSectionsTest;
    friend class DocumentSelectionTest;
    friend class DocumentTableViewTest;
    friend class DocumentViewTest;

    // Where the view is, kept as a line that a trim does not renumber, so a trim or a corrected height above it never
    // moves what is on screen
    struct Anchor
    {
        qint64 lineId = 0;
        qint64 pixelsAbove = 0;
        bool following = true;
    };

    // The buffer cell under a point of the view, the index caught up and the paragraph laid out first; below the text
    // it is the last cell, with below set; row is -1 for an empty view or a row the view does not lay out
    struct Under
    {
        int row = -1;
        int column = 0;
        bool onText = false;
        bool inTimeStamp = false;
        bool below = false;
        // On the box of the task the row is in
        bool onTaskBox = false;
    };
    Under cellUnder(const QPointF& point);
    // Where a cell is drawn in the view, its paragraph laid out first; empty off screen or on a row of no height
    QRect cellRectInView(int line, int column);
    // The link at the cell, or the first link in a task's text for a point on its box; 0 for none or off the text
    int linkUnder(const Under& under) const;
    void dropSelectionMarks();
    // Raises the event of an entry a package added to the menu with addMouseEvent(), as the grid's panes do
    void raiseMouseAction(const QString& uniqueName);
    void searchSelectionOnline();
    // Tells scripts of a press or release, as the grid's panes do for the main console
    void raiseMouseEvent(const QMouseEvent* event, bool press);

    TBuffer& buffer() const;
    // Before anything reads the index: runs a rebuild asked for, follows rows trimmed off the top (which the buffer can
    // do while a packet is still being taken in), and rebuilds if rows went any other way. Rows added at the end wait
    // for indexNewRows().
    void catchUp();
    // A view that is not showing does no work for each change, and rebuilds once when it shows again
    bool deferredWhileHidden();
    // Rows the view draws: all of the buffer's but an empty last one, which is where the next line will go
    int wantedRows() const;
    qint64 lineIdOf(int row) const;
    int rowOfLineId(qint64 lineId) const;
    void rebuild();
    void appendRows();
    // catchUp() and then the rows added at the end; gives the row count before them
    int indexNewRows();
    bool rowsWentInAboveTheEnd(int firstRow) const;
    // Puts the paragraph that holds the row back to an estimate, as its text or its rows changed
    void forgetParagraph(int row);
    void takeAnchor();
    void applyAnchor();
    // Lays the paragraph out unless a layout that still matches the buffer is cached; true when any row's height changed
    bool layOut(int head);
    // The paragraph to lay out or draw after this one, past the rest of a folded run it is in
    int paragraphAfter(int head) const;
    const TParagraphLayout* cachedLayout(int head) const;
    void forgetLayoutsAwayFrom(int firstRow, int lastRow);
    int estimateFor(int head) const;
    int layoutWidth() const;
    void setBlinkRegistered(bool registered);
    void markChanged(quint32 message);
    void followSections();
    // The column of the grid's marker on a summary row, which the page draws the triangle for: where the caret stops
    // on a summary, clear of any link its text starts with
    int summaryColumn(int row) const;
    void foldChanged(qint64 summaryLineId);
    // After a trim: rows of a section whose summary went off the top are given a height again
    void showRowsATrimUnfolded();
    // A screen reader user whose caret is anywhere in a message that changes its mark is told the new one, or that it went
    void announceChangedMarkAtCaret(quint32 message);
    // Says a mark's name when the caret has just come into its message, and of a section's summary, each time the
    // caret comes to it, that it is a button and which way it stands
    void announceCaretParagraph();

    QPointer<TConsole> mpConsole;
    const bool mIsLowerPane;
    TDocumentStyle mStyle;
    TParagraphIndex mIndex;
    // By the line id of the paragraph's head
    std::unordered_map<qint64, std::unique_ptr<TParagraphLayout>> mLayouts;
    TDocumentTables mTables;
    // Shared with the console's other pane, and so kept by both
    std::shared_ptr<TDocumentSections> mpSections;
    // sections().summariesTrimmed() when this view last gave a height back to rows a trimmed summary had hidden
    int mSummariesTrimmedSeen = 0;
    qint64 mTrimmedSeen = 0;
    bool mRebuildPending = false;
    // The width the index's estimates and the cached layouts were made for
    int mEstimatedWidth = 0;
    // The text of the last row the index holds, as appendRows() last saw it
    QString mLastIndexedText;
    qint64 mOffset = 0;
    Anchor mAnchor;
    TPaintPacer* mpPacer = nullptr;
    std::unique_ptr<TTextSelection> mpSelection;
    std::unique_ptr<TCaretNavigation> mpCaret;
    TLinkInteraction* mpLinks = nullptr;
    bool mMouseTracking = false;
    // The line of the summary a plain press landed on, which a release on it folds or unfolds; -1 for none
    qint64 mFoldPressLine = -1;
    // Replays a move at mDragScrollPos while a drag in the upper view is held at its top or bottom edge
    QTimer* mpDragScrollTimer = nullptr;
    QPointF mDragScrollPos;
    bool mBlinkRegistered = false;
    // The message the caret was last in, so a mark's name is said once on arriving in it
    quint32 mCaretAnnouncedMessage = 0;
    // The tag of the summary the caret was last on, 0 when it was on none, so a summary is said on each arrival at it
    quint32 mCaretAnnouncedSummary = 0;
    // For tests: layouts made, and of those the ones remade because the buffer changed under them; whole rebuilds;
    // paragraphs given an estimated height; paragraphs a paint looked at
    int mLaidOutCount = 0;
    int mRemadeCount = 0;
    int mRebuildCount = 0;
    mutable int mEstimateCount = 0;
    int mVisitedCount = 0;
};

#endif // MUDLET_TDOCUMENTVIEW_H

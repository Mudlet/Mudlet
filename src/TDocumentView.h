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

#include "TDocumentStyle.h"
#include "TParagraphIndex.h"

#include <QPointer>
#include <QWidget>

#include <memory>
#include <unordered_map>

class TBuffer;
class TConsole;
class TPaintPacer;
class TParagraphLayout;

// One pane of a console's document view: the buffer drawn as paragraphs of any height, scrolled by the pixel
class TDocumentView : public QWidget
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
    void forceUpdate() { update(); }

    qint64 documentHeight() const { return mIndex.totalHeight(); }
    qint64 scrollOffset() const { return mOffset; }
    qint64 maximumScrollOffset() const;
    bool atTail() const { return mAnchor.following; }
    void scrollToOffset(qint64 offset);
    // Positive is down
    void scrollByPixels(int pixels);
    void scrollToTail();
    // Puts the row's paragraph at the bottom of the view, as the grid's scrollTo() does with a line
    void scrollToRow(int row);
    int firstVisibleRow() const;
    int lastVisibleRow() const;
    // The view's size in cells of the display font
    QSize nominalGridSize() const;
    const TDocumentStyle& style() const { return mStyle; }

    // The paragraph under a point of the view and the point measured from its top left; head is -1 below the text
    struct Hit
    {
        int head = -1;
        QPointF inParagraph;
    };
    Hit paragraphAt(const QPoint& point) const;

signals:
    // The offset, the document's height or the view's height changed
    void scrolled();
    // The wheel turned by this many pixels, positive down; what scrolls is the console's to decide
    void wheelTurned(int pixels);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    friend class DocumentPanesTest;
    friend class DocumentViewTest;

    // Where the view is, kept as a line that a trim does not renumber, so new text and corrected heights above it
    // never move what is on screen
    struct Anchor
    {
        qint64 lineId = 0;
        qint64 pixelsAbove = 0;
        bool following = true;
    };

    TBuffer& buffer() const;
    // Brings the index up to the buffer before anything reads it: a rebuild asked for, or rows trimmed off the top,
    // which the buffer can do while a packet is still being taken in
    void catchUp();
    // A view that is not showing does no work for each change, and rebuilds once when it shows again
    bool deferredWhileHidden();
    // Rows the view draws: all of the buffer's but an empty last one, which is where the next line will go
    int wantedRows() const;
    qint64 lineIdOf(int row) const;
    int rowOfLineId(qint64 lineId) const;
    void rebuild();
    void appendRows();
    // Puts the paragraph that holds the row back to an estimate, as its text or its rows changed
    void forgetParagraph(int row);
    void takeAnchor();
    void applyAnchor();
    // Lays the paragraph out if it is not already; true when that changed its height
    bool layOut(int head);
    const TParagraphLayout* cachedLayout(int head) const;
    void forgetLayoutsAwayFrom(int firstRow, int lastRow);
    int estimateFor(int head) const;
    int layoutWidth() const;
    void setBlinkRegistered(bool registered);

    QPointer<TConsole> mpConsole;
    const bool mIsLowerPane;
    TDocumentStyle mStyle;
    TParagraphIndex mIndex;
    // By the line id of the paragraph's head
    std::unordered_map<qint64, std::unique_ptr<TParagraphLayout>> mLayouts;
    qint64 mTrimmedSeen = 0;
    bool mRebuildPending = false;
    qint64 mOffset = 0;
    Anchor mAnchor;
    TPaintPacer* mpPacer = nullptr;
    bool mBlinkRegistered = false;
    // Layouts made, and of those the ones a paint made again because the buffer had changed under them
    int mLaidOutCount = 0;
    int mRemadeCount = 0;
    // For tests: whole rebuilds, and rows given an estimated height
    int mRebuildCount = 0;
    mutable int mEstimateCount = 0;
};

#endif // MUDLET_TDOCUMENTVIEW_H

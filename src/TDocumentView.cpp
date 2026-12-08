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

#include "TDocumentView.h"

#include "Host.h"
#include "TBuffer.h"
#include "TCaretNavigation.h"
#include "TConsole.h"
#include "TConsoleModel.h"
#include "TDocumentMarks.h"
#include "TDocumentSections.h"
#include "TEvent.h"
#include "TPaintPacer.h"
#include "TLinkInteraction.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TParagraphLayout.h"
#include "TTextEdit.h"
#include "TTextSelection.h"
#include "utils.h"
#include "mudlet.h"

#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QLineEdit>
#include <QMenu>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

TDocumentView::TDocumentView(TConsole* pConsole, QWidget* parent, const bool isLowerPane)
: QWidget(parent)
, mpConsole(pConsole)
, mIsLowerPane(isLowerPane)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    mpSelection = std::make_unique<TTextSelection>(pConsole->buffer, pConsole->mpHost);
    mpLinks = new TLinkInteraction(pConsole->buffer, pConsole->model(), this);
    mpCaret = std::make_unique<TCaretNavigation>(*this, pConsole->mpHost);
    setMouseTracking(true);
    mpDragScrollTimer = new QTimer(this);
    mpDragScrollTimer->setInterval(std::chrono::milliseconds(50));
    connect(mpDragScrollTimer, &QTimer::timeout, this, [this]() {
        // A popup or another window can take the release, so the view never sees it
        if (!mMouseTracking || !isVisible() || !(QGuiApplication::mouseButtons() & Qt::LeftButton)) {
            stopDragScroll();
            return;
        }
        QMouseEvent move(QEvent::MouseMove, mDragScrollPos, mapToGlobal(mDragScrollPos), Qt::NoButton, Qt::LeftButton, QGuiApplication::keyboardModifiers());
        mouseMoveEvent(&move);
    });
    mpPacer = new TPaintPacer(buffer(), this);
    mpPacer->setScreenRows([this]() {
        return nominalGridSize().height();
    });
    connect(mpPacer, &TPaintPacer::paintWanted, this, [this](const QRegion& region) {
        update(region);
    });
    // New lines move the scroll bar once a frame, as they move the grid's, whether or not the view paints
    connect(mpPacer, &TPaintPacer::scrollBarWanted, this, [this]() {
        mpPacer->setScrollBarUpdatePending(false);
        emit scrolled();
    });

    const TConsoleModelNotifier& notifier = pConsole->model().mNotifier;
    connect(&notifier, &TConsoleModelNotifier::contentEdited, this, &TDocumentView::contentEdited);
    connect(&notifier, &TConsoleModelNotifier::bufferCleared, this, &TDocumentView::bufferCleared);
    connect(&notifier, &TConsoleModelNotifier::colorsChanged, this, &TDocumentView::restyle);
    connect(&notifier, &TConsoleModelNotifier::markdownMarkChanged, this, &TDocumentView::markChanged);
    mpSections = std::make_shared<TDocumentSections>();
    followSections();
    if (auto* pMudlet = mudlet::self()) {
        connect(pMudlet, &mudlet::signal_blinkStateChanged, this, [this]() {
            if (mBlinkRegistered && isVisible()) {
                update();
            }
        });
    }
    restyle();
}

TDocumentView::~TDocumentView()
{
    setBlinkRegistered(false);
}

TBuffer& TDocumentView::buffer() const
{
    return mpConsole->buffer;
}

int TDocumentView::wantedRows() const
{
    const TBuffer& rows = buffer();
    const int count = static_cast<int>(std::min(rows.lineBuffer.size(), static_cast<qsizetype>(rows.buffer.size())));
    return count > 0 && rows.lineBuffer.at(count - 1).isEmpty() ? count - 1 : count;
}

qint64 TDocumentView::lineIdOf(const int row) const
{
    return mTrimmedSeen + row;
}

int TDocumentView::rowOfLineId(const qint64 lineId) const
{
    return static_cast<int>(lineId - mTrimmedSeen);
}

int TDocumentView::layoutWidth() const
{
    // A pane not yet shown has no width; lay out as if it had a typical one, as it is measured again when shown
    return width() > 0 ? width() : 800;
}

int TDocumentView::estimateFor(const int head) const
{
    if (sections().hidden(buffer(), head)) {
        return 0;
    }
    ++mEstimateCount;
    return TParagraphLayout::estimatedHeight(buffer(), head, mStyle, layoutWidth());
}

void TDocumentView::restyle()
{
    const QFont display = mpConsole->font();
    mStyle = TDocumentStyle::make(display, display, mpConsole->model().mFgColor, mpConsole->model().mBgColor);
    mTables.clear();
    mRebuildPending = true;
    if (!deferredWhileHidden()) {
        catchUp();
    }
}

void TDocumentView::dropLayouts()
{
    mLayouts.clear();
    update();
}

bool TDocumentView::deferredWhileHidden()
{
    if (isVisible()) {
        return false;
    }
    mRebuildPending = true;
    return true;
}

void TDocumentView::catchUp()
{
    if (!mpSelection->followTrim()) {
        mpSelection->mSelectedRegion = QRegion();
    } else if (!mpSelection->mSelectedRegion.isEmpty() && mpSelection->mPB.y() >= buffer().lineBuffer.size()) {
        // Rows deleted off the end took the selection's end with them, which no trim describes
        dropSelectionMarks();
    }
    if (mRebuildPending) {
        rebuild();
        return;
    }
    const qint64 trimmed = buffer().linesTrimmedTotal();
    if (trimmed > mTrimmedSeen) {
        mIndex.removeFirst(static_cast<int>(trimmed - mTrimmedSeen));
        mTrimmedSeen = trimmed;
        for (auto layout = mLayouts.begin(); layout != mLayouts.end();) {
            layout = layout->first < mTrimmedSeen ? mLayouts.erase(layout) : std::next(layout);
        }
        mTables.trimmedTo(buffer(), mTrimmedSeen);
        // The buffer hands a trimmed head's tag to the row after it, which then heads a paragraph of its own
        forgetParagraph(0);
        showRowsATrimUnfolded();
    }
    // Rows that went some other way than off the top cannot be followed one by one
    if (mIndex.rowCount() > wantedRows()) {
        mTables.linesRenumbered();
        sections().rowsRenumbered();
        rebuild();
    }
}

void TDocumentView::rebuild()
{
    ++mRebuildCount;
    mRebuildPending = false;
    mEstimatedWidth = layoutWidth();
    mIndex.clear();
    mLayouts.clear();
    mTrimmedSeen = buffer().linesTrimmedTotal();
    appendRows();
    applyAnchor();
    update();
    emit scrolled();
}

void TDocumentView::appendRows()
{
    const TBuffer& rows = buffer();
    for (int row = mIndex.rowCount(), wanted = wantedRows(); row < wanted; ++row) {
        // As paragraphHead(row) == row, without walking back over a long paragraph's rows for each of them
        const bool head = row == 0 || rows.markdownBuffer.value(row) != 0 || !rows.wrapsFromPreviousLine(row);
        mIndex.append(1, head ? estimateFor(row) : 0);
    }
    mLastIndexedText = mIndex.rowCount() > 0 ? rows.lineBuffer.at(mIndex.rowCount() - 1) : QString();
}

int TDocumentView::indexNewRows()
{
    catchUp();
    const int oldCount = mIndex.rowCount();
    appendRows();
    // The last paragraph may have grown: text added to its row, or rows split off it
    if (oldCount > 0) {
        forgetParagraph(oldCount - 1);
    }
    return oldCount;
}

bool TDocumentView::rowsWentInAboveTheEnd(const int firstRow) const
{
    // Rows a packet adds at the end, which a trigger may restyle before the packet is shown, all lie past the index;
    // a line break written into the middle of the buffer shifts the last indexed row instead
    const int count = mIndex.rowCount();
    return firstRow < count && count < wantedRows() && count > 0 && buffer().lineBuffer.at(count - 1) != mLastIndexedText;
}

void TDocumentView::forgetParagraph(const int row)
{
    const TBuffer& rows = buffer();
    if (row < 0 || row >= mIndex.rowCount()) {
        return;
    }
    const int head = rows.paragraphHead(row);
    mLayouts.erase(lineIdOf(head));
    mIndex.setHeight(head, estimateFor(head));
    for (int continuing = head + 1, last = std::min(rows.paragraphLast(head), mIndex.rowCount() - 1); continuing <= last; ++continuing) {
        mIndex.setHeight(continuing, 0);
    }
}

void TDocumentView::showNewLines()
{
    // A rebuild already waiting covers these rows when the view shows again
    if (mRebuildPending && !isVisible()) {
        return;
    }
    const int oldCount = indexNewRows();
    // Hidden, the index keeps up with the buffer row for row, so showing it again costs no rebuild
    if (!isVisible()) {
        return;
    }
    applyAnchor();
    // Scrolled back, new lines below the screen move nothing on it but the scroll bar
    const bool onScreen = mAnchor.following || lastVisibleRow() >= oldCount - 1;
    mpPacer->setScrollBarUpdatePending(true);
    mpPacer->schedule(onScreen ? rect() : QRect(), rect());
}

void TDocumentView::rowsChanged(const int firstRow, const int lastRow)
{
    if (!mRebuildPending) {
        catchUp();
    }
    if (mRebuildPending || rowsWentInAboveTheEnd(firstRow)) {
        if (rowsWentInAboveTheEnd(firstRow)) {
            mTables.linesRenumbered();
            sections().rowsRenumbered();
        }
        mRebuildPending = true;
        update();
        return;
    }
    const TBuffer& rows = buffer();
    const int last = std::min(lastRow, mIndex.rowCount() - 1);
    // Even while hidden: a row already taken in is not taken in again when it is drawn
    mTables.rowsChanged(rows, firstRow, last, mStyle);
    sections().rowsChanged(rows, firstRow, last);
    // A hidden view draws nothing to restyle, and its heights follow the text, which a restyle leaves alone
    if (!isVisible()) {
        mLayouts.clear();
        return;
    }
    for (int row = std::max(0, rows.paragraphHead(std::max(0, firstRow))); row <= last; row = rows.paragraphLast(row) + 1) {
        forgetParagraph(row);
    }
    applyAnchor();
    update();
}

// A gag trigger deletes a line in every packet, so the rebuild waits for the packet's end or the next paint
void TDocumentView::contentEdited()
{
    mTables.linesRenumbered();
    sections().rowsRenumbered();
    mRebuildPending = true;
    update();
}

void TDocumentView::markChanged(const quint32 message)
{
    // Marks are read from the buffer as each paragraph is drawn, and a layout whose message gained or lost its mark no
    // longer matches, so a repaint lays out again whatever has moved
    update();
    announceChangedMarkAtCaret(message);
}

void TDocumentView::useSectionsOf(TDocumentView& other)
{
    if (mpSections == other.mpSections) {
        return;
    }
    mpSections->disconnect(this);
    mpSections = other.mpSections;
    followSections();
    mRebuildPending = true;
    update();
}

void TDocumentView::followSections()
{
    connect(mpSections.get(), &TDocumentSections::foldChanged, this, &TDocumentView::foldChanged);
    connect(mpSections.get(), &TDocumentSections::summaryLost, this, [this]() {
        mRebuildPending = true;
        update();
    });
}

void TDocumentView::foldChanged(const qint64 summaryLineId)
{
    if (deferredWhileHidden()) {
        return;
    }
    catchUp();
    const TBuffer& rows = buffer();
    const int summary = rowOfLineId(summaryLineId);
    if (summary < 0 || summary >= mIndex.rowCount()) {
        return;
    }
    const int last = std::min(sections().lastRowOf(rows, summary), mIndex.rowCount() - 1);
    for (int row = rows.paragraphLast(summary) + 1; row <= last; row = rows.paragraphLast(row) + 1) {
        forgetParagraph(row);
    }
    // A view that started in what is now folded starts at the summary, the nearest line above that still shows
    if (const int anchored = rowOfLineId(mAnchor.lineId); !mAnchor.following && anchored > summary && anchored <= last && sections().hidden(rows, anchored)) {
        mAnchor.lineId = summaryLineId;
        mAnchor.pixelsAbove = 0;
    }
    applyAnchor();
    update();
    emit scrolled();
    // Left inside what was just folded, the caret's next move would unfold it again; an unfolding moves no caret,
    // as one still hidden by a section further out is about to be shown by it
    if (!mIsLowerPane && mpConsole->mpHost && mpConsole->mpHost->caretEnabled() && sections().folded(rows, summary) && mpCaret->mCaretLine > summary && mpCaret->mCaretLine <= last
        && lineHidden(mpCaret->mCaretLine)) {
        mpCaret->setPosition(summary, summaryColumn(summary));
    }
}

void TDocumentView::showRowsATrimUnfolded()
{
    const TBuffer& rows = buffer();
    // Counted, not compared by how far down they reach: a section inside one already trimmed reaches no further
    const int trimmedSummaries = sections().summariesTrimmed(rows);
    if (trimmedSummaries == mSummariesTrimmedSeen) {
        return;
    }
    mSummariesTrimmedSeen = trimmedSummaries;
    for (int row = 0, last = std::min(rowOfLineId(sections().shownByTrimTo()), mIndex.rowCount() - 1); row <= last; ++row) {
        if (mIndex.height(row) == 0 && rows.paragraphHead(row) == row) {
            mIndex.setHeight(row, estimateFor(row));
        }
    }
}

void TDocumentView::announceChangedMarkAtCaret(const quint32 message)
{
    const TBuffer& rows = buffer();
    const int line = mpCaret->mCaretLine;
    if (mIsLowerPane || !isVisible() || !QAccessible::isActive() || TLuaInterpreter::speechSilenced() || !mpConsole->mpHost || !mpConsole->mpHost->caretEnabled() || line < 0
        || line >= rows.lineBuffer.size()) {
        // Not said now, so it is said when the caret next comes into the message
        if (message == mCaretAnnouncedMessage) {
            mCaretAnnouncedMessage = 0;
        }
        return;
    }
    const TMarkdownBlock* block = rows.markdownBlock(rows.paragraphHead(line));
    if (!block || block->message != message || !rows.markdown()) {
        return;
    }
    const TMarkdownMark mark = rows.markdown()->mMessages.mark(message);
    mudlet::self()->announce(mark.kind == TMarkdownMark::Kind::None ? documentMarks::spokenRemoval() : documentMarks::spokenName(mark), QString(), true);
}

void TDocumentView::bufferCleared()
{
    // A drag held across the clear would carry on from whatever line later reuses its row
    mMouseTracking = false;
    mAnchor = Anchor();
    mTables.clear();
    sections().clear();
    mCaretAnnouncedMessage = 0;
    mCaretAnnouncedSummary = 0;
    mRebuildPending = true;
    update();
}

qint64 TDocumentView::maximumScrollOffset() const
{
    return std::max<qint64>(0, mIndex.totalHeight() - height());
}

void TDocumentView::takeAnchor()
{
    mAnchor.following = mOffset >= maximumScrollOffset();
    const int row = mIndex.rowAt(mOffset);
    if (row < 0) {
        mAnchor.lineId = mTrimmedSeen;
        mAnchor.pixelsAbove = 0;
        return;
    }
    mAnchor.lineId = lineIdOf(row);
    mAnchor.pixelsAbove = mOffset - mIndex.top(row);
}

void TDocumentView::applyAnchor()
{
    const qint64 maximum = maximumScrollOffset();
    int row = rowOfLineId(mAnchor.lineId);
    // A line past the index went with rows deleted off the end, which leaves the view at the bottom
    if (mAnchor.following || row >= mIndex.rowCount()) {
        mAnchor.following = true;
        mOffset = maximum;
        return;
    }
    qint64 pixelsAbove = mAnchor.pixelsAbove;
    if (row < 0) {
        row = 0;
        pixelsAbove = 0;
    }
    row = buffer().paragraphHead(row);
    pixelsAbove = std::clamp<qint64>(pixelsAbove, 0, std::max(0, mIndex.height(row) - 1));
    mOffset = std::clamp<qint64>(mIndex.top(row) + pixelsAbove, 0, maximum);
}

void TDocumentView::scrollToOffset(const qint64 offset)
{
    catchUp();
    mOffset = std::clamp<qint64>(offset, 0, maximumScrollOffset());
    takeAnchor();
    update();
    emit scrolled();
}

void TDocumentView::scrollByPixels(const int pixels)
{
    scrollToOffset(mOffset + pixels);
}

void TDocumentView::scrollToTail()
{
    catchUp();
    mAnchor.following = true;
    applyAnchor();
    update();
    emit scrolled();
}

void TDocumentView::scrollToRow(const int row, const int column)
{
    // A trigger can scroll to its own line before the packet's showNewLines()
    indexNewRows();
    const TBuffer& rows = buffer();
    if (mIndex.rowCount() == 0) {
        return;
    }
    const int target = std::clamp(row, 0, mIndex.rowCount() - 1);
    const int head = rows.paragraphHead(target);
    layOut(head);
    // How far down its own paragraph the bottom of the view goes: a paragraph taller than the view puts the row asked
    // for at the bottom, as its own last line would leave it off screen
    qint64 shownOfHead = mIndex.height(head);
    const TParagraphLayout* layout = cachedLayout(head);
    const bool taller = layout && mIndex.height(head) > height();
    if (taller) {
        const int last = std::max(0, static_cast<int>(rows.lineBuffer.at(target).size()) - 1);
        shownOfHead = static_cast<qint64>(std::ceil(layout->cellRect(target - head, column >= 0 ? std::min(column, last) : last).bottom()));
    }
    // Laid out from there up a view's height, the paragraphs that will be on screen keep their heights when painted
    qint64 covered = shownOfHead;
    for (int above = head > 0 ? rows.paragraphHead(head - 1) : -1; above >= 0 && covered < height(); above = above > 0 ? rows.paragraphHead(above - 1) : -1) {
        layOut(above);
        covered += mIndex.height(above);
    }
    if (!taller && rows.paragraphLast(head) >= mIndex.rowCount() - 1) {
        scrollToTail();
        return;
    }
    scrollToOffset(mIndex.top(head) + shownOfHead - height());
}

int TDocumentView::firstVisibleRow() const
{
    return mIndex.rowAt(mOffset);
}

int TDocumentView::lastVisibleRow() const
{
    const int row = mIndex.rowAt(mOffset + height() - 1);
    return row < 0 ? row : buffer().paragraphLast(row);
}

QSize TDocumentView::nominalGridSize() const
{
    return QSize(columnsFor(width()), mStyle.monoCellHeight > 0 ? height() / mStyle.monoCellHeight : 0);
}

int TDocumentView::columnsFor(const int width) const
{
    return mStyle.monoAdvance > 0 ? std::max(0, static_cast<int>((width - 2 * mStyle.sideMargin) / mStyle.monoAdvance)) : 0;
}

TDocumentView::Hit TDocumentView::paragraphAt(const QPoint& point) const
{
    const qint64 y = mOffset + point.y();
    if (y < 0 || y >= mIndex.totalHeight()) {
        return {};
    }
    const int row = mIndex.rowAt(y);
    return {row, QPointF(point.x(), y - mIndex.top(row))};
}

bool TDocumentView::layOut(const int head)
{
    if (head < 0 || head >= std::min(mIndex.rowCount(), wantedRows())) {
        return false;
    }
    Q_ASSERT_X(buffer().paragraphHead(head) == head, "TDocumentView::layOut()", "a row that word wrapping split off was laid out as a paragraph of its own");
    ++mVisitedCount;
    const qint64 key = lineIdOf(head);
    if (sections().hidden(buffer(), head)) {
        mLayouts.erase(key);
        bool changed = false;
        for (int row = head, last = std::min(buffer().paragraphLast(head), mIndex.rowCount() - 1); row <= last; ++row) {
            changed = changed || mIndex.height(row) != 0;
            mIndex.setHeight(row, 0);
        }
        return changed;
    }
    const bool showTimeStamps = mpConsole->showTimeStamps();
    const TTableColumns* columns = mTables.columnsFor(buffer(), head, key, mStyle, TParagraphLayout::tableTextWidth(buffer(), head, mStyle, layoutWidth(), showTimeStamps));
    int oldRows = 0;
    if (const auto cached = mLayouts.find(key); cached != mLayouts.end()) {
        // A table's rows are laid out again when its columns change
        if (cached->second->matches(buffer(), head) && cached->second->tableSerial() == (columns ? columns->serial : 0)) {
            return false;
        }
        oldRows = cached->second->rowCount();
        ++mRemadeCount;
    }
    auto layout = std::make_unique<TParagraphLayout>(buffer(), head, mStyle, layoutWidth(), showTimeStamps, columns);
    ++mLaidOutCount;
    bool changed = mIndex.height(head) != layout->height();
    mIndex.setHeight(head, layout->height());
    const int last = std::min(head + layout->rowCount() - 1, mIndex.rowCount() - 1);
    for (int continuing = head + 1; continuing <= last; ++continuing) {
        changed = changed || mIndex.height(continuing) != 0;
        mIndex.setHeight(continuing, 0);
    }
    // Rows it no longer takes in head paragraphs of their own
    for (int freed = last + 1, oldLast = std::min(head + oldRows - 1, mIndex.rowCount() - 1); freed <= oldLast; ++freed) {
        if (buffer().paragraphHead(freed) == freed) {
            mIndex.setHeight(freed, estimateFor(freed));
            changed = true;
        }
    }
    mLayouts[key] = std::move(layout);
    return changed;
}

int TDocumentView::paragraphAfter(const int head) const
{
    const TBuffer& rows = buffer();
    const int following = rows.paragraphLast(head) + 1;
    const int count = std::min(mIndex.rowCount(), wantedRows());
    if (following >= count || !sections().hidden(rows, head) || !sections().hidden(rows, following)) {
        return following;
    }
    // What is folded has no height, so the index steps over the rest of it at once: a row at a time, every paint was
    // as slow as the longest folded section in view
    int next = mIndex.rowAt(mIndex.top(following));
    if (next < following) {
        next = count;
    }
    // A table's delimiter has no height either until it is laid out, and it is not folded
    while (next > following) {
        const int above = rows.paragraphHead(next - 1);
        if (above < following || mIndex.height(above) != 0 || sections().hidden(rows, above)) {
            break;
        }
        next = above;
    }
    return next;
}

const TParagraphLayout* TDocumentView::cachedLayout(const int head) const
{
    const auto cached = mLayouts.find(lineIdOf(head));
    return cached == mLayouts.end() ? nullptr : cached->second.get();
}

void TDocumentView::forgetLayoutsAwayFrom(const int firstRow, const int lastRow)
{
    const int keepFrom = std::max(0, mIndex.rowAt(mIndex.top(std::max(0, firstRow)) - height()));
    const int keepTo = std::max(lastRow, mIndex.rowAt(mIndex.top(std::max(0, lastRow)) + 2 * height()));
    for (auto layout = mLayouts.begin(); layout != mLayouts.end();) {
        const int row = rowOfLineId(layout->first);
        layout = row < keepFrom || row > keepTo ? mLayouts.erase(layout) : std::next(layout);
    }
}

void TDocumentView::paintEvent(QPaintEvent* event)
{
    mpPacer->paintStarted(event->region());
    catchUp();
    const TBuffer& rows = buffer();
    const int drawable = std::min(mIndex.rowCount(), wantedRows());
    // rowAt() passes over rows of no height at the top edge, as a table's delimiter and empty header are estimated, but
    // a table drawn as sent gives them a height once they are laid out; with only those rows, none has any height yet
    const auto firstToDraw = [this, &rows]() {
        int row = mIndex.totalHeight() > 0 ? mIndex.rowAt(mOffset) : 0;
        while (row > 0 && mIndex.top(row) >= mOffset) {
            const int above = rows.paragraphHead(row - 1);
            if (mIndex.height(above) != 0 || sections().hidden(rows, above)) {
                break;
            }
            row = above;
        }
        return row;
    };

    // A paragraph laid out for the first time may not be the height it was estimated at, which moves the ones below
    for (int pass = 0; pass < 4; ++pass) {
        bool changed = false;
        for (int row = firstToDraw(); row >= 0 && row < drawable && mIndex.top(row) < mOffset + height(); row = paragraphAfter(row)) {
            changed = layOut(row) || changed;
        }
        if (!changed) {
            break;
        }
        applyAnchor();
    }

    QPainter painter(this);
    painter.fillRect(event->rect(), mStyle.background);
    const bool blinkEnabled = mpConsole->mpHost && mpConsole->mpHost->getEnableBlinkText();
    auto* pMudlet = mudlet::self();
    const qreal slow = blinkEnabled && pMudlet ? pMudlet->blinkPulseOpacity(false) : 1.0;
    const qreal fast = blinkEnabled && pMudlet ? pMudlet->blinkPulseOpacity(true) : 1.0;
    bool blinking = false;
    bool movedAfterLayout = false;
    int lastDrawn = -1;
    const int caretLine = !mIsLowerPane && mpConsole->mpHost && mpConsole->mpHost->caretEnabled() ? mpCaret->mCaretLine : -1;
    for (int row = firstToDraw(); row >= 0 && row < drawable && mIndex.top(row) < mOffset + height(); row = paragraphAfter(row)) {
        // Heights still settling after the passes above: draw what the buffer has now, and paint again
        movedAfterLayout = layOut(row) || movedAfterLayout;
        if (const TParagraphLayout* layout = cachedLayout(row)) {
            const bool caretHere = caretLine >= row && caretLine <= rows.paragraphLast(row) && caretLine < drawable;
            const QPoint caret = caretHere ? QPoint(mpCaret->mCaretColumn, caretLine - row) : QPoint(-1, -1);
            TParagraphDecor decor{documentMarks::gutterFor(rows, row, rows.paragraphLast(row), &mIndex)};
            if (sections().summary(rows, row)) {
                decor.disclosure = sections().folded(rows, row) ? TParagraphDecor::Disclosure::Folded : TParagraphDecor::Disclosure::Open;
            }
            layout->draw(painter, QPointF(0, mIndex.top(row) - mOffset), rows, row, slow, fast, caret, decor);
            // A busy ring pulses with blinking text, the one setting that lets anything on the page move
            blinking = blinking || layout->hasBlinkingText() || (decor.mark.dot && decor.mark.mark.kind == TMarkdownMark::Kind::Busy);
        }
        lastDrawn = row;
    }
    setBlinkRegistered(blinking && blinkEnabled);
    forgetLayoutsAwayFrom(firstVisibleRow(), lastDrawn);
    if (movedAfterLayout) {
        applyAnchor();
        update();
    }
    emit scrolled();
}

void TDocumentView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    // A new height, as the split opens or closes, leaves every height as it was. Not oldSize(): a pane shown again
    // can be told an old size that is not the one it last had.
    if (layoutWidth() == mEstimatedWidth) {
        applyAnchor();
        emit scrolled();
        return;
    }
    mRebuildPending = true;
    if (!deferredWhileHidden()) {
        catchUp();
    }
}

void TDocumentView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    catchUp();
    appendRows();
    applyAnchor();
    update();
}

void TDocumentView::wheelEvent(QWheelEvent* event)
{
    int pixels = 0;
    if (!event->pixelDelta().isNull()) {
        pixels = -event->pixelDelta().y();
    } else {
        const qreal steps = event->angleDelta().y() / 120.0;
        // As the grid's wheel does in lines: three a step, one with Shift, half the view with Ctrl
        qreal lines = 3;
        if (event->modifiers() & Qt::ShiftModifier) {
            lines = 1;
        } else if (event->modifiers() & Qt::ControlModifier) {
            lines = std::max(1, height() / std::max(1, mStyle.bodyLineHeight) / 2);
        }
        pixels = -qRound(steps * lines * mStyle.bodyLineHeight);
    }
    // Left unaccepted, a turn the console has no use for scrolls what holds it
    const bool used = pixels != 0 && mpConsole && mpConsole->usesWheel(pixels < 0);
    if (used) {
        emit scrollWanted(pixels);
    }
    event->setAccepted(used);
}

void TDocumentView::stopDragScroll()
{
    mpDragScrollTimer->stop();
    mMouseTracking = false;
}

void TDocumentView::hideEvent(QHideEvent* event)
{
    // The release of a button held as the view hides goes to another widget
    stopDragScroll();
    mpSelection->mCtrlSelecting = false;
    setBlinkRegistered(false);
    QWidget::hideEvent(event);
}

void TDocumentView::setBlinkRegistered(const bool registered)
{
    if (registered == mBlinkRegistered) {
        return;
    }
    mBlinkRegistered = registered;
    if (auto* pMudlet = mudlet::self()) {
        if (registered) {
            pMudlet->registerBlinkClient();
        } else {
            pMudlet->unregisterBlinkClient();
        }
    }
}

TDocumentView::Under TDocumentView::cellUnder(const QPointF& point)
{
    catchUp();
    if (mIndex.rowCount() == 0) {
        return {};
    }
    const TBuffer& rows = buffer();
    const qint64 y = mOffset + static_cast<qint64>(point.y());
    const int head = rows.paragraphHead(mIndex.rowAt(std::max<qint64>(0, y)));
    layOut(head);
    const TParagraphLayout* layout = cachedLayout(head);
    if (!layout) {
        return {};
    }
    Under under;
    if (y >= mIndex.totalHeight()) {
        under.row = std::min(rows.paragraphLast(head), wantedRows() - 1);
        under.column = std::max(0, static_cast<int>(rows.lineBuffer.at(under.row).size()) - 1);
        under.below = true;
        return under;
    }
    const QPointF inLayout(point.x(), static_cast<qreal>(y - mIndex.top(head)));
    const TParagraphLayout::Cell cell = layout->cellAt(inLayout);
    under.row = head + cell.row;
    under.column = cell.column;
    under.onText = cell.onText;
    under.inTimeStamp = cell.inTimeStamp;
    under.onTaskBox = layout->taskBoxRect().contains(inLayout);
    return under;
}

bool TDocumentView::hasSelectedText() const
{
    return mpSelection->hasSelection();
}

void TDocumentView::dropSelectionMarks()
{
    // A view that was hidden may not have followed the trims since, and its marks moved with the rows
    if (!mpSelection->followTrim()) {
        mpSelection->mSelectedRegion = QRegion();
        return;
    }
    if (mpSelection->mPB.y() >= 0) {
        if (mpSelection->mPA.y() < 0) {
            mpSelection->mPA = QPoint(0, 0);
        }
        mpSelection->unmarkLines();
    }
    mpSelection->mSelectedRegion = QRegion();
}

void TDocumentView::clearSelection()
{
    dropSelectionMarks();
    update();
    emit selectionChanged();
}

void TDocumentView::highlightSelection()
{
    // A caret or screen reader selection is the newest too, so copy takes it: before the marks, as the other view's clear
    // unmarks whole rows
    emit selectionStarted();
    mpSelection->markLines();
    // Only ever read as whether there is a selection: the view draws it from the marks on the buffer
    mpSelection->mSelectedRegion = QRegion(rect());
    update();
    emit selectionChanged();
    // The newest selection is this one, not one left in a mini console or user window
    if (TMainConsole* pMainConsole = mpConsole->mpHost ? mpConsole->mpHost->mainConsoleView() : nullptr) {
        pMainConsole->mpLastSelectedPane = nullptr;
    }
    QClipboard* clipboard = QApplication::clipboard();
    if (clipboard->supportsSelection()) {
        // X11 has a second clipboard that's updated on any selection
        clipboard->setText(mpSelection->text(QChar::LineFeed), QClipboard::Selection);
    }
    if (QAccessible::isActive()) {
        const auto [startOffset, endOffset] = mpSelection->accessibleRange();
        QAccessibleTextSelectionEvent event(this, startOffset, endOffset);
        QAccessible::updateAccessibility(&event);
    }
}

bool TDocumentView::copySelection()
{
    catchUp();
    if (!hasSelectedText()) {
        return false;
    }
    const QString text = mpSelection->text(QChar::LineFeed);
    if (text.isEmpty()) {
        return false;
    }
    QApplication::clipboard()->setText(text);
    return true;
}

void TDocumentView::copySelectionAsHtml()
{
    catchUp();
    if (!hasSelectedText() || !mpConsole->mpHost) {
        return;
    }
    Host* pHost = mpConsole->mpHost;
    //: Title of the web page Copy HTML makes from the main console's selection; %1 is the profile's name
    const QString title = QCoreApplication::translate("TTextEdit", "Mudlet, main console extract from %1 profile").arg(pHost->getName());
    QStringList fonts{mStyle.mono.family(), qsl("Courier New"), qsl("Monospace"), qsl("Courier")};
    fonts.removeDuplicates();
    QString html;
    if (!mpSelection->htmlDocument(html, title, fonts, pHost->mBgColor, mpConsole->showTimeStamps(), pHost->getEnableBlinkText())) {
        return;
    }
    QApplication::clipboard()->setText(html);
}

void TDocumentView::selectAll()
{
    catchUp();
    emit selectionStarted();
    dropSelectionMarks();
    mpSelection->selectAll();
    highlightSelection();
}

void TDocumentView::copySelectionToSearchBar()
{
    catchUp();
    if (!hasSelectedText()) {
        return;
    }
    const QString selectedText = mpSelection->text(QChar::LineFeed).trimmed();
    if (mudlet::self()->dactionInputLine->isChecked()) {
        // If hidden then reveal as if pressed Alt-L
        mudlet::self()->dactionInputLine->setChecked(false);
        mudlet::self()->mpCurrentActiveHost->setCompactInputLine(false);
    }
    mpConsole->mpBufferSearchBox->setText(selectedText);
    mpConsole->mpBufferSearchBox->setFocus();
    mpConsole->mpBufferSearchBox->selectAll();
}

void TDocumentView::searchSelectionOnline()
{
    catchUp();
    if (!hasSelectedText() || !mpConsole->mpHost) {
        return;
    }
    QString url = QUrl::toPercentEncoding(mpSelection->text(QChar::Space).trimmed());
    url.prepend(mpConsole->mpHost->getSearchEngine().second);
    QDesktopServices::openUrl(QUrl(url));
}

int TDocumentView::linkUnder(const Under& under) const
{
    if (under.row < 0) {
        return 0;
    }
    const TBuffer& rows = buffer();
    if (under.onTaskBox) {
        for (int row = rows.paragraphHead(under.row), last = rows.paragraphLast(under.row); row <= last; ++row) {
            for (int column = 0, end = static_cast<int>(rows.lineBuffer.at(row).size()); column < end; ++column) {
                if (const int link = rows.getLinkIndexAt(row, column)) {
                    return link;
                }
            }
        }
        return 0;
    }
    return under.onText ? rows.getLinkIndexAt(under.row, under.column) : 0;
}

void TDocumentView::showLinkMenuAt(const int linkIndex, const QPoint& globalPosition, const bool alreadyActivated)
{
    mpLinks->buildMenu(linkIndex, this, mStyle.mono, alreadyActivated)->popup(globalPosition);
}

void TDocumentView::raiseMouseEvent(const QMouseEvent* event, const bool press)
{
    if (mpConsole->getType() != TConsole::MainConsole) {
        return;
    }
    const QPointF global = event->globalPosition();
    QMouseEvent forwarded(event->type(), QPointF(mpConsole->parentWidget()->mapFromGlobal(global.toPoint())), global, event->button(), event->buttons(), event->modifiers());
    mpConsole->raiseMudletMousePressOrReleaseEvent(&forwarded, press);
}

void TDocumentView::mousePressEvent(QMouseEvent* event)
{
    mFoldPressLine = -1;
    raiseMouseEvent(event, true);
    if (event->button() == Qt::MiddleButton) {
        mpConsole->clearSplit();
        event->accept();
        return;
    }
    const Under under = cellUnder(event->position());
    const int linkIndex = linkUnder(under);
    if (event->button() == Qt::RightButton) {
        if (linkIndex && mpConsole->mpHost) {
            switch (mpLinks->rightClick(linkIndex)) {
            case TLinkInteraction::RightClick::text:
                break;
            case TLinkInteraction::RightClick::revealed:
                update();
                event->accept();
                return;
            case TLinkInteraction::RightClick::blocked:
                event->accept();
                return;
            case TLinkInteraction::RightClick::menu:
                showLinkMenuAt(linkIndex, event->globalPosition().toPoint(), false);
                event->accept();
                return;
            }
        }
        showContextMenu(event->globalPosition().toPoint());
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    if (under.row < 0) {
        return;
    }
    const bool wholeParagraph = under.inTimeStamp || (event->modifiers() & Qt::ControlModifier);
    if (linkIndex && mpConsole->mpHost && !wholeParagraph) {
        switch (mpLinks->press(linkIndex)) {
        case TLinkInteraction::Press::text:
            break;
        case TLinkInteraction::Press::redraw:
        case TLinkInteraction::Press::ran:
            update();
            event->accept();
            return;
        case TLinkInteraction::Press::menu:
            update();
            showLinkMenuAt(linkIndex, event->globalPosition().toPoint(), true);
            event->accept();
            return;
        }
    }
    emit selectionStarted();
    dropSelectionMarks();
    update();
    emit selectionChanged();
    mMouseTracking = true;
    const TBuffer& rows = buffer();
    // A click on the timestamp, or with Ctrl held, takes the whole paragraph, as a triple click does; below the text,
    // as on the grid, it takes nothing
    if (wholeParagraph) {
        mpSelection->mCtrlSelecting = !under.below;
        if (!under.below && mpSelection->selectLines(rows.paragraphHead(under.row), rows.paragraphLast(under.row))) {
            highlightSelection();
        }
        event->accept();
        return;
    }
    mpSelection->mCtrlSelecting = false;
    switch (mpSelection->pressAt(QPoint(under.column, under.row))) {
    case TTextSelection::Press::line:
        if (mpSelection->selectLines(rows.paragraphHead(under.row), rows.paragraphLast(under.row))) {
            highlightSelection();
        }
        break;
    case TTextSelection::Press::highlight:
        highlightSelection();
        break;
    case TTextSelection::Press::armed:
        break;
    }
    // A plain first press on a summary, which the release folds or unfolds unless a drag has selected something by
    // then. A double click's second press is not one: on a space it selects nothing, and would fold a second time
    if (mpSelection->mMouseTrackLevel == 1 && event->modifiers() == Qt::NoModifier && !under.below) {
        const int head = rows.paragraphHead(under.row);
        if (sections().summary(rows, head)) {
            mFoldPressLine = lineIdOf(head);
        }
    }
    event->accept();
}

void TDocumentView::mouseMoveEvent(QMouseEvent* event)
{
    const Under hover = cellUnder(event->position());
    const int linkIndex = linkUnder(hover);
    if (linkIndex) {
        setCursor(mpLinks->cursorFor(linkIndex));
        QToolTip::showText(event->globalPosition().toPoint(), mpLinks->tooltipMarkup(linkIndex), this);
    } else {
        const bool onSummary = hover.row >= 0 && !hover.below && !hover.inTimeStamp && sections().summary(buffer(), buffer().paragraphHead(hover.row));
        setCursor(onSummary ? Qt::PointingHandCursor : Qt::IBeamCursor);
        QToolTip::hideText();
    }
    if (mpLinks->hoverAt(linkIndex)) {
        update();
    }
    if (!mMouseTracking) {
        QWidget::mouseMoveEvent(event);
        return;
    }
    // Held at an edge, the drag scrolls a line a move, through the console's rules for the split
    const qreal y = event->position().y();
    // The lower view never repeats: that would only scroll the upper one, and at the bottom edge close the split mid-drag
    if (!mIsLowerPane && (y < 10 || y >= height() - 10)) {
        mDragScrollPos = event->position();
        if (!mpDragScrollTimer->isActive()) {
            mpDragScrollTimer->start();
        }
    } else {
        mpDragScrollTimer->stop();
    }
    if (y < 10 && mpConsole->usesWheel(true)) {
        emit scrollWanted(-std::max(1, mStyle.bodyLineHeight));
    } else if (y >= height() - 10 && mpConsole->usesWheel(false)) {
        emit scrollWanted(std::max(1, mStyle.bodyLineHeight));
    }
    const Under under = cellUnder(event->position());
    if (under.row < 0) {
        return;
    }
    const QPoint markedFirst = mpSelection->mPA;
    const QPoint markedLast = mpSelection->mPB;
    switch (mpSelection->dragTo(QPoint(under.column, under.row))) {
    case TTextSelection::Drag::ended:
        mMouseTracking = false;
        return;
    case TTextSelection::Drag::none:
        return;
    case TTextSelection::Drag::moved:
        // A triple click, a timestamp or Ctrl took whole paragraphs, and a drag goes on taking them
        if (mpSelection->mMouseTrackLevel == 3 || mpSelection->mCtrlSelecting) {
            TBuffer& rows = buffer();
            const int last = rows.paragraphLast(mpSelection->mPB.y());
            mpSelection->mPA = QPoint(0, rows.paragraphHead(mpSelection->mPA.y()));
            mpSelection->mPB = QPoint(static_cast<int>(rows.buffer.at(last).size()), last);
            // dragTo() unmarks only between the pointer's cells, not the paragraphs a shrinking drag leaves
            for (int row = std::max(0, markedFirst.y()), end = std::min(markedLast.y(), static_cast<int>(rows.buffer.size()) - 1); row <= end; ++row) {
                rows.buffer.at(row).deselect();
            }
        }
        highlightSelection();
        return;
    }
}

void TDocumentView::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        stopDragScroll();
        mpSelection->mCtrlSelecting = false;
        if (buffer().getActiveLink() != 0) {
            buffer().setActiveLink(0);
            update();
        }
        // A click, not a drag: the press and the release on the one summary, with nothing selected between them
        if (const qint64 pressed = std::exchange(mFoldPressLine, -1); pressed >= 0 && event->modifiers() == Qt::NoModifier && !mpSelection->hasSelection()) {
            const Under under = cellUnder(event->position());
            const TBuffer& rows = buffer();
            const int head = under.row >= 0 && !under.below ? rows.paragraphHead(under.row) : -1;
            if (head >= 0 && lineIdOf(head) == pressed && !linkUnder(under) && sections().summary(rows, head)) {
                sections().setFolded(rows, head, !sections().folded(rows, head));
            }
        }
    }
    // Scripts hear no right-button release, as from the grid's panes: here the press has already opened a menu
    if (event->button() != Qt::RightButton) {
        raiseMouseEvent(event, false);
        QTimer::singleShot(0, this, [this]() {
            if (mpConsole && mpConsole->mpHost) {
                mudlet::self()->activateProfile(mpConsole->mpHost);
            }
        });
    }
    event->accept();
}

// No move event reaches the view once the pointer is outside it, so without this a link left by moving off the view
// keeps its hover style
void TDocumentView::leaveEvent(QEvent* event)
{
    if (mpLinks->leave()) {
        update();
    }
    QWidget::leaveEvent(event);
}

void TDocumentView::showContextMenu(const QPoint& globalPosition)
{
    auto popup = new QMenu(this);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setToolTipsVisible(true);

    //: Tooltip shown on the console context menu's copy and search entries while they are disabled because nothing is selected
    const QString noSelectionHint = utils::richText(QCoreApplication::translate("TTextEdit", "Select some text in the console first."));
    const bool selectionAvailable = hasSelectedText();

    //: Console context menu entry that copies the selected text
    auto* copy = new QAction(QCoreApplication::translate("TTextEdit", "Copy"), popup);
    connect(copy, &QAction::triggered, this, &TDocumentView::copySelection);
    //: Console context menu entry that copies the selected text as a web page
    auto* copyHtml = new QAction(QCoreApplication::translate("TTextEdit", "Copy HTML"), popup);
    connect(copyHtml, &QAction::triggered, this, &TDocumentView::copySelectionAsHtml);
    //: Console context menu entry that selects all of the console's text
    auto* selectAllAction = new QAction(QCoreApplication::translate("TTextEdit", "Select all"), popup);
    connect(selectAllAction, &QAction::triggered, this, &TDocumentView::selectAll);
    //: Console context menu entry that searches the web for the selected text; %1 is the search engine's name
    auto* search = new QAction(QCoreApplication::translate("TTextEdit", "Search on %1").arg(mpConsole->mpHost ? mpConsole->mpHost->getSearchEngine().first : QString()), popup);
    connect(search, &QAction::triggered, this, &TDocumentView::searchSelectionOnline);

    const QVector<std::pair<QAction*, QString>> selectionActions{{copy, qsl("consoleCopy")}, {copyHtml, qsl("consoleCopyHtml")}, {search, qsl("consoleSearchOnline")}};
    for (const auto& [selectionAction, objectName] : selectionActions) {
        selectionAction->setObjectName(objectName);
        selectionAction->setEnabled(selectionAvailable);
        // A tooltip is the action's text unless cleared, and tooltips show on this menu
        selectionAction->setToolTip(selectionAvailable ? QString() : noSelectionHint);
    }
    selectAllAction->setObjectName(qsl("consoleSelectAll"));
    selectAllAction->setToolTip(QString());
    popup->addAction(copy);
    popup->addAction(copyHtml);
    popup->addSeparator();
    popup->addAction(selectAllAction);
    popup->addSeparator();
    popup->addAction(search);
    // With both hidden, this menu is the only way back to them
    if (!mudlet::self()->isControlsVisible()) {
        //: Console context menu entry, shown only while the main menu and the main toolbar are both hidden, that shows the main menu again
        auto* restoreMenu = new QAction(QCoreApplication::translate("TTextEdit", "restore Main menu"), popup);
        restoreMenu->setObjectName(qsl("consoleRestoreMainMenu"));
        //: Tooltip for the console context menu's "restore Main menu" entry
        restoreMenu->setToolTip(utils::richText(QCoreApplication::translate("TTextEdit", "Use this to restore the Main menu to get access to controls.")));
        connect(restoreMenu, &QAction::triggered, mudlet::self(), &mudlet::slot_restoreMainMenu);
        //: Console context menu entry, shown only while the main menu and the main toolbar are both hidden, that shows the main toolbar again
        auto* restoreToolBar = new QAction(QCoreApplication::translate("TTextEdit", "restore Main Toolbar"), popup);
        restoreToolBar->setObjectName(qsl("consoleRestoreMainToolBar"));
        //: Tooltip for the console context menu's "restore Main Toolbar" entry
        restoreToolBar->setToolTip(utils::richText(QCoreApplication::translate("TTextEdit", "Use this to restore the Main Toolbar to get access to controls.")));
        connect(restoreToolBar, &QAction::triggered, mudlet::self(), &mudlet::slot_restoreMainToolBar);
        popup->addSeparator();
        popup->addAction(restoreMenu);
        popup->addAction(restoreToolBar);
    }
    if (Host* pHost = mpConsole->mpHost) {
        for (auto entry = pHost->mConsoleActions.cbegin(); entry != pHost->mConsoleActions.cend(); ++entry) {
            const QString uniqueName = entry.key();
            auto* mouseAction = new QAction(entry.value().at(1), popup);
            mouseAction->setToolTip(entry.value().at(2));
            popup->addAction(mouseAction);
            connect(mouseAction, &QAction::triggered, this, [this, uniqueName]() {
                raiseMouseAction(uniqueName);
            });
        }
    }
    popup->popup(globalPosition);
}

TConsole* TDocumentView::console() const
{
    return mpConsole;
}

int TDocumentView::pageRows() const
{
    return std::max(1, height() / std::max(1, mStyle.bodyLineHeight));
}

std::pair<qint64, qint64> TDocumentView::rowSpan(const int row, const int column)
{
    catchUp();
    if (mIndex.rowCount() == 0) {
        return {0, 0};
    }
    const TBuffer& rows = buffer();
    const int clamped = std::clamp(row, 0, mIndex.rowCount() - 1);
    const int head = rows.paragraphHead(clamped);
    layOut(head);
    const qint64 top = mIndex.top(head);
    const TParagraphLayout* layout = cachedLayout(head);
    if (!layout || mIndex.height(head) == 0) {
        return {top, top};
    }
    if (column >= 0) {
        const QRectF cell = layout->cellRect(clamped - head, column);
        return {top + qFloor(cell.top()), top + qCeil(cell.bottom())};
    }
    // A row's cells wrap side by side, so its first and last characters can both be on the top line of a taller cell
    if (layout->laidOutAsCells()) {
        return {top, top + mIndex.height(head)};
    }
    const int length = static_cast<int>(rows.lineBuffer.at(clamped).size());
    const QRectF first = layout->cellRect(clamped - head, 0);
    const QRectF last = layout->cellRect(clamped - head, std::max(0, length - 1));
    return {top + qFloor(std::min(first.top(), last.top())), top + qCeil(std::max(first.bottom(), last.bottom()))};
}

void TDocumentView::updateCaret()
{
    if (!mIsLowerPane) {
        // The caret put on a line of a folded section, as a search hit or a screen reader puts it, unfolds what hides it
        if (mpConsole->mpHost && mpConsole->mpHost->caretEnabled()) {
            sections().reveal(buffer(), mpCaret->mCaretLine);
        }
        emit rowWanted(mpCaret->mCaretLine, mpCaret->mCaretColumn);
    }
    update();
    if (QAccessible::isActive()) {
        if (QAccessibleInterface* pInterface = QAccessible::queryAccessibleInterface(this)) {
            if (const QAccessibleTextInterface* pText = pInterface->textInterface()) {
                QAccessibleTextCursorEvent event(this, pText->cursorPosition());
                QAccessible::updateAccessibility(&event);
            }
        }
        announceCaretParagraph();
    }
}

bool TDocumentView::lineHidden(const int line) const
{
    return line >= 0 && line < buffer().lineBuffer.size() && sections().hidden(buffer(), line);
}

int TDocumentView::summaryColumn(const int row) const
{
    const TBuffer& rows = buffer();
    return std::clamp(rows.markdownHeadIndent(row), 0, std::max(0, static_cast<int>(rows.lineBuffer.at(row).size()) - 1));
}

bool TDocumentView::nextStop(const int fromLine, const int fromColumn, const bool forward, int& outLine, int& outColumn) const
{
    const TBuffer& rows = buffer();
    const int count = static_cast<int>(rows.lineBuffer.size());
    if (count == 0 || !sections().any(rows)) {
        return false;
    }
    const std::pair from(fromLine, fromColumn);
    for (int row = std::clamp(fromLine, 0, count - 1); row >= 0 && row < count; row += forward ? 1 : -1) {
        if (!sections().summary(rows, row) || sections().hidden(rows, row)) {
            continue;
        }
        const std::pair stop(row, summaryColumn(row));
        if (forward ? stop > from : stop < from) {
            outLine = stop.first;
            outColumn = stop.second;
            return true;
        }
    }
    return false;
}

bool TDocumentView::activateLine(const int line)
{
    const TBuffer& rows = buffer();
    if (line < 0 || line >= rows.lineBuffer.size()) {
        return false;
    }
    const int head = rows.paragraphHead(line);
    if (!sections().summary(rows, head)) {
        return false;
    }
    sections().setFolded(rows, head, !sections().folded(rows, head));
    return true;
}

void TDocumentView::announceCaretParagraph()
{
    const TBuffer& rows = buffer();
    const int line = mpCaret->mCaretLine;
    if (mIsLowerPane || line < 0 || line >= rows.lineBuffer.size()) {
        return;
    }
    const int head = rows.paragraphHead(line);
    // Its message's id, which edits and trims leave alone, so a gag above the caret does not say it again
    const TMarkdownBlock* block = rows.markdownBlock(head);
    const quint32 message = block ? block->message : 0;
    // A summary is said each time the caret comes to it, by its own tag, as it is a control and not a whole message
    const quint32 summary = sections().summary(rows, head) ? rows.markdownBuffer.value(head) : 0;
    const bool intoMessage = message != mCaretAnnouncedMessage;
    const bool ontoSummary = summary != 0 && summary != mCaretAnnouncedSummary;
    mCaretAnnouncedMessage = message;
    mCaretAnnouncedSummary = summary;
    QString said;
    if (intoMessage) {
        // Said when the caret comes into the message, by whichever of its lines, rather than with arriving text, which
        // would put a word in front of every marked line
        said = documentMarks::spokenName(documentMarks::gutterFor(rows, head, rows.paragraphLast(head), &mIndex).mark);
    }
    if (ontoSummary) {
        const QString control = TDocumentSections::spokenControl(sections().folded(rows, head));
        // One announcement for both: a second would cut the first off
        //: Said by a screen reader when the caret reaches a line of the game's text that is in a marked message and is also the summary of a collapsible section. %1 is the mark's name, such as "Warning"; %2 says the line is a button and whether its section is collapsed, such as "button, collapsed".
        said = said.isEmpty() ? control : tr("%1, %2").arg(said, control);
    }
    if (!said.isEmpty()) {
        mudlet::self()->announce(said, QString(), true);
    }
}

void TDocumentView::unHighlight()
{
    if (mpSelection->followTrim() && mpSelection->mPB.y() >= 0) {
        if (mpSelection->mPA.y() < 0) {
            mpSelection->mPA = QPoint(0, 0);
        }
        mpSelection->unmarkLines();
    }
    emit selectionChanged();
    if (QAccessible::isActive()) {
        QAccessibleTextSelectionEvent event(this, -1, -1);
        QAccessible::updateAccessibility(&event);
    }
}

void TDocumentView::paneCopySelection(const bool asHtml)
{
    if (asHtml) {
        copySelectionAsHtml();
    } else {
        copySelection();
    }
}

QRect TDocumentView::cellRectInView(const int line, const int column)
{
    catchUp();
    if (line < 0 || line >= mIndex.rowCount()) {
        return QRect();
    }
    const int head = buffer().paragraphHead(line);
    // The layouts can all have been dropped since the last paint, as a link's new look drops them
    layOut(head);
    const TParagraphLayout* layout = cachedLayout(head);
    const qint64 top = mIndex.top(head) - mOffset;
    if (!layout || mIndex.height(head) == 0 || top + mIndex.height(head) <= 0 || top >= height()) {
        return QRect();
    }
    const QRect cell = layout->cellRect(line - head, column).translated(0, top).toAlignedRect();
    return rect().intersects(cell) ? cell : QRect();
}

QPoint TDocumentView::caretGlobalPosition()
{
    const QRect cell = cellRectInView(mpCaret->mCaretLine, mpCaret->mCaretColumn);
    if (cell.isNull()) {
        // A row of no height, as a table's delimiter is, still has a place
        if (lineVisible(mpCaret->mCaretLine)) {
            return mapToGlobal(QPoint(0, static_cast<int>(rowSpan(mpCaret->mCaretLine).first - mOffset)));
        }
        return mapToGlobal(QPoint(0, height()));
    }
    return mapToGlobal(QPoint(std::clamp(cell.left(), 0, std::max(0, width() - 1)), std::clamp(cell.bottom() + 1, 0, height())));
}

QRect TDocumentView::cellRectOnScreen(const int line, const int column)
{
    const QRect cell = cellRectInView(line, column);
    return cell.isNull() ? QRect() : QRect(mapToGlobal(cell.topLeft()), cell.size());
}

QPoint TDocumentView::cellAtScreenPoint(const QPoint& globalPoint)
{
    const Under under = cellUnder(mapFromGlobal(globalPoint));
    return under.row < 0 ? QPoint(0, 0) : QPoint(under.column, under.row);
}

bool TDocumentView::lineVisible(const int line)
{
    catchUp();
    // A folded line has a place and no height, which is not being in view
    if (line < 0 || line >= mIndex.rowCount() || lineHidden(line)) {
        return false;
    }
    const auto [top, bottom] = rowSpan(line);
    return top >= mOffset && bottom <= mOffset + height();
}

QFont TDocumentView::fontAt(const int line, const int column)
{
    const TBuffer& rows = buffer();
    if (line < 0 || line >= static_cast<int>(rows.buffer.size())) {
        return mStyle.prose;
    }
    const int head = rows.paragraphHead(line);
    // A table too wide for its columns is drawn as sent, in the display font
    layOut(head);
    const TParagraphLayout* layout = cachedLayout(head);
    QFont font = TParagraphLayout::fontFor(rows, head, mStyle, !layout || layout->laidOutAsCells());
    const TLineFormat& characters = rows.buffer.at(line);
    if (column >= 0 && column < static_cast<int>(characters.size()) && characters.at(column).isCode()) {
        font.setFamilies(mStyle.mono.families());
    }
    return font;
}

bool TDocumentView::event(QEvent* event)
{
    if (event->type() == QEvent::ShortcutOverride && mpCaret->shortcutOverride(static_cast<QKeyEvent*>(event))) {
        return true;
    }
    return QWidget::event(event);
}

void TDocumentView::keyPressEvent(QKeyEvent* event)
{
    if (!mpCaret->keyPress(event)) {
        QWidget::keyPressEvent(event);
    }
}

bool TDocumentView::focusNextPrevChild(bool next)
{
    if (mpCaret->keepsTabKeys()) {
        return false;
    }
    return QWidget::focusNextPrevChild(next);
}

void TDocumentView::focusInEvent(QFocusEvent* event)
{
    mpCaret->focusIn(event);
    update();
    QWidget::focusInEvent(event);
}

void TDocumentView::focusOutEvent(QFocusEvent* event)
{
    mpCaret->focusOut(event);
    QWidget::focusOutEvent(event);
}

void TDocumentView::raiseMouseAction(const QString& uniqueName)
{
    Host* pHost = mpConsole->mpHost;
    // The menu is non-modal, so a script can removeMouseEvent() while it is still open
    const QStringList mouseEvent = pHost ? pHost->mConsoleActions.value(uniqueName) : QStringList();
    if (mouseEvent.isEmpty()) {
        return;
    }
    TEvent event{};
    event.mArgumentList.append(mouseEvent.at(0));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(uniqueName);
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(mpConsole->mConsoleName);
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    // mPA and mPB outlive a dropped selection, so without one the handler gets nils rather than old coordinates
    const bool selected = hasSelectedText();
    for (const int coordinate : {mpSelection->mPA.x(), mpSelection->mPA.y(), mpSelection->mPB.x(), mpSelection->mPB.y()}) {
        event.mArgumentList.append(selected ? QString::number(coordinate) : QString());
        event.mArgumentTypeList.append(selected ? ARGUMENT_TYPE_NUMBER : ARGUMENT_TYPE_NIL);
    }
    pHost->raiseEvent(event);
}

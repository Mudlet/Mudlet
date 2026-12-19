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
#include "TConsole.h"
#include "TConsoleModel.h"
#include "TPaintPacer.h"
#include "TParagraphLayout.h"
#include "mudlet.h"

#include <QApplication>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

TDocumentView::TDocumentView(TConsole* pConsole, QWidget* parent, const bool isLowerPane)
: QWidget(parent)
, mpConsole(pConsole)
, mIsLowerPane(isLowerPane)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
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
    ++mEstimateCount;
    return TParagraphLayout::estimatedHeight(buffer(), head, mStyle, layoutWidth());
}

void TDocumentView::restyle()
{
    QFont prose = QApplication::font();
    const QFont display = mpConsole->font();
    if (display.pointSizeF() > 0) {
        prose.setPointSizeF(display.pointSizeF());
    }
    mStyle = TDocumentStyle::make(display, prose, mpConsole->model().mFgColor, mpConsole->model().mBgColor);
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
        // The buffer hands a trimmed head's tag to the row after it, which then heads a paragraph of its own
        forgetParagraph(0);
    }
    // Rows that went some other way than off the top cannot be followed one by one
    if (mIndex.rowCount() > wantedRows()) {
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
        mRebuildPending = true;
        update();
        return;
    }
    // A hidden view draws nothing to restyle, and its heights follow the text, which a restyle leaves alone
    if (!isVisible()) {
        mLayouts.clear();
        return;
    }
    const TBuffer& rows = buffer();
    const int last = std::min(lastRow, mIndex.rowCount() - 1);
    for (int row = std::max(0, rows.paragraphHead(std::max(0, firstRow))); row <= last; row = rows.paragraphLast(row) + 1) {
        forgetParagraph(row);
    }
    applyAnchor();
    update();
}

// A gag trigger deletes a line in every packet, so the rebuild waits for the packet's end or the next paint
void TDocumentView::contentEdited()
{
    mRebuildPending = true;
    update();
}

void TDocumentView::bufferCleared()
{
    mAnchor = Anchor();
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
    const qint64 key = lineIdOf(head);
    int oldRows = 0;
    if (const auto cached = mLayouts.find(key); cached != mLayouts.end()) {
        if (cached->second->matches(buffer(), head)) {
            return false;
        }
        oldRows = cached->second->rowCount();
        ++mRemadeCount;
    }
    auto layout = std::make_unique<TParagraphLayout>(buffer(), head, mStyle, layoutWidth(), mpConsole->showTimeStamps());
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

    // A paragraph laid out for the first time may not be the height it was estimated at, which moves the ones below
    for (int pass = 0; pass < 4; ++pass) {
        bool changed = false;
        for (int row = mIndex.rowAt(mOffset); row >= 0 && row < drawable && mIndex.top(row) < mOffset + height(); row = rows.paragraphLast(row) + 1) {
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
    for (int row = mIndex.rowAt(mOffset); row >= 0 && row < drawable && mIndex.top(row) < mOffset + height(); row = rows.paragraphLast(row) + 1) {
        // Heights still settling after the passes above: draw what the buffer has now, and paint again
        movedAfterLayout = layOut(row) || movedAfterLayout;
        if (const TParagraphLayout* layout = cachedLayout(row)) {
            layout->draw(painter, QPointF(0, mIndex.top(row) - mOffset), rows, row, slow, fast);
            blinking = blinking || layout->hasBlinkingText();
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

void TDocumentView::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    // The prose font is the application's
    if (event->type() == QEvent::ApplicationFontChange) {
        restyle();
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
        emit wheelTurned(pixels);
    }
    event->setAccepted(used);
}

void TDocumentView::hideEvent(QHideEvent* event)
{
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

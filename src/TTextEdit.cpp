/***************************************************************************
 *   Copyright (C) 2008-2012 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2014-2016, 2018-2023, 2026 by Stephen Lyons             *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2016-2017 by Ian Adkins - ieadkins@gmail.com            *
 *   Copyright (C) 2017 by Chris Reid - WackyWormer@hotmail.com            *
 *   Copyright (C) 2018 by Huadong Qi - novload@outlook.com                *
 *   Copyright (C) 2022 by Thiago Jung Bauermann - bauermann@kolabnow.com  *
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

#include "TAccessibleTextEdit.h"
#include "TTextEdit.h"

#include "Host.h"
#include "TBuffer.h"
#include "TCommandLine.h"
#include "TConsole.h"
#include "TDebug.h"
#include "TDebugFilterBar.h"
#include "TDockWidget.h"
#include "TEvent.h"
#include "TGlyphCache.h"
#include "mudlet.h"
#include "MudletApp.h"
#include "TMainConsole.h"
#include "TSplitter.h"
#include "utils.h"
#include "widechar_width.h"
#include "TTextProperties.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>
#include <QResizeEvent>
#include <QtEvents>
#include <QtGlobal>
#include <QtMath>
#include <QAccessible>
#include <QAccessibleTextCursorEvent>
#include <QAccessibleTextInsertEvent>
#include <QApplication>
#include <QChar>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStringRef>
#include <QTextBoundaryFinder>
#include <QTextBrowser>
#include <QLabel>
#include <QLineEdit>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QVersionNumber>
#include <optional>

using namespace std::chrono_literals;

namespace {
// Part of a cell, in eighths of its width and height
struct CellPart
{
    quint8 left, right, top, bottom;
};

// The block elements (U+2580 to U+259F) that are solid rectangles; the shades
// U+2591 to U+2593 are left to the font, whose dot pattern they are.
qsizetype blockElementParts(const char16_t ch, std::array<CellPart, 2>& parts)
{
    constexpr CellPart upperLeft{0, 4, 0, 4}, upperRight{4, 8, 0, 4}, lowerLeft{0, 4, 4, 8}, lowerRight{4, 8, 4, 8};
    constexpr CellPart upperHalf{0, 8, 0, 4}, lowerHalf{0, 8, 4, 8}, leftHalf{0, 4, 0, 8};
    const auto one = [&parts](const CellPart part) {
        parts[0] = part;
        return 1;
    };
    const auto two = [&parts](const CellPart first, const CellPart second) {
        parts[0] = first;
        parts[1] = second;
        return 2;
    };
    if (ch >= 0x2581 && ch <= 0x2588) {
        // Lower one eighth up to full block
        return one({0, 8, static_cast<quint8>(8 - (ch - 0x2580)), 8});
    }
    if (ch >= 0x2589 && ch <= 0x258F) {
        // Left seven eighths down to left one eighth
        return one({0, static_cast<quint8>(8 - (ch - 0x2588)), 0, 8});
    }
    switch (ch) {
    case 0x2580:
        return one(upperHalf);
    case 0x2590:
        return one({4, 8, 0, 8});
    case 0x2594:
        return one({0, 8, 0, 1});
    case 0x2595:
        return one({7, 8, 0, 8});
    case 0x2596:
        return one(lowerLeft);
    case 0x2597:
        return one(lowerRight);
    case 0x2598:
        return one(upperLeft);
    case 0x2599:
        return two(leftHalf, lowerRight);
    case 0x259A:
        return two(upperLeft, lowerRight);
    case 0x259B:
        return two(upperHalf, lowerLeft);
    case 0x259C:
        return two(upperHalf, lowerRight);
    case 0x259D:
        return one(upperRight);
    case 0x259E:
        return two(upperRight, lowerLeft);
    case 0x259F:
        return two(upperRight, lowerHalf);
    default:
        return 0;
    }
}

QRectF cellPartRect(const QRect& cell, const CellPart& part)
{
    return QRectF(QPointF(cell.x() + cell.width() * part.left / 8.0, cell.y() + cell.height() * part.top / 8.0),
                  QPointF(cell.x() + cell.width() * part.right / 8.0, cell.y() + cell.height() * part.bottom / 8.0));
}

// Caret columns are QChar indices, but the caret keys step over a whole character - a surrogate pair, a letter and its
// combining marks, an emoji sequence - as a mouse selection does, so a copy never ends halfway through one
int characterStart(const QString& line, const int column)
{
    if (column <= 0 || column >= line.size()) {
        return column;
    }
    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, line);
    graphemes.setPosition(column);
    return graphemes.isAtBoundary() ? column : static_cast<int>(graphemes.toPreviousBoundary());
}

int nextCharacter(const QString& line, const int column)
{
    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, line);
    graphemes.setPosition(column);
    const qsizetype next = graphemes.toNextBoundary();
    return static_cast<int>(next == -1 ? line.size() : next);
}

int previousCharacter(const QString& line, const int column)
{
    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, line);
    graphemes.setPosition(column);
    return std::max(0, static_cast<int>(graphemes.toPreviousBoundary()));
}
} // namespace

// Renders text on screen
// Text data stored separately in a TBuffer
TTextEdit::TTextEdit(TConsole* pC, QWidget* pW, TBuffer* pB, Host* pH, bool isLowerPane)
: QWidget(pW)
, mCursorY(isLowerPane ? mLowerPaneCursorY : pC->model().mUpperPaneCursorY)
, mIsLowerPane(isLowerPane)
, mpBuffer(pB)
, mpConsole(pC)
, mpHost(pH)
, mWideAmbigousWidthGlyphs(pH->wideAmbiguousEAsianGlyphs())
, mEnableBlinkText(pH->getEnableBlinkText())
, mMouseWheelRemainder()
{
    Q_ASSERT_X(mpHost, "TTextEdit::TTextEdit(...)", "mpHost is a nullptr");
    Q_ASSERT_X(mSearchHighlightFgColor != mSearchHighlightBgColor, "TTextEdit::TTextEdit(...)", "search highlight foreground and background colors must not be the same");
    setFont(mpHost->getDisplayFont());
    mFontHeight = std::max(1, fontMetrics().height());
    // Some fonts have no width at the smallest sizes, and the layout divides by it
    mFontWidth = std::max(1, fontMetrics().averageCharWidth());
    if (pC->getType() != TConsole::CentralDebugConsole) {
#if defined(DEBUG_CODEPOINT_PROBLEMS)
        // There is no point in setting this option on the Central Debug Console
        // as A) it is shared and B) any codepoints that it can't handle will
        // probably have already cropped up on another TConsole:
        if (!mIsLowerPane) {
            mShowAllCodepointIssues = mpHost->debugShowAllProblemCodepoints();
            connect(mpHost, &Host::signal_changeDebugShowAllProblemCodepoints, this, &TTextEdit::slot_changeDebugShowAllProblemCodepoints);
        }
#endif
    } else {
        // This is part of the Central Debug Console
        mFgColor = QColor(192, 192, 192);
        mBgColor = Qt::black;
    }
    mScreenHeight = height() / mFontHeight;
    reportGridSize();

    setMouseTracking(true);
    QCursor cursor;
    cursor.setShape(Qt::IBeamCursor);
    setCursor(cursor);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setAttribute(Qt::WA_DeleteOnClose);

    if (auto* pMudlet = mudlet::self()) {
        connect(pMudlet, &mudlet::signal_blinkStateChanged, this, &TTextEdit::slot_blinkStateChanged);
    }

    // Scroll optimizations may use cached screen data, missing blinking content detection
    mpScrollStoppedTimer = new QTimer(this);
    mpScrollStoppedTimer->setSingleShot(true);
    mpScrollStoppedTimer->setInterval(150ms);
    connect(mpScrollStoppedTimer, &QTimer::timeout, this, &TTextEdit::slot_scrollStoppedTimeout);

    mpDragScrollTimer = new QTimer(this);
    mpDragScrollTimer->setInterval(50ms);
    connect(mpDragScrollTimer, &QTimer::timeout, this, [this]() {
        // A popup or another window can take the release, so the pane never sees it
        if (!mMouseTracking || !isVisible() || !(QGuiApplication::mouseButtons() & Qt::LeftButton)) {
            stopDragScroll();
            return;
        }
        QMouseEvent move(QEvent::MouseMove, mDragScrollPos, mapToGlobal(mDragScrollPos), Qt::NoButton, Qt::LeftButton, QGuiApplication::keyboardModifiers());
        mouseMoveEvent(&move);
    });

    mpPaintPacer = new QTimer(this);
    mpPaintPacer->setSingleShot(true);
    connect(mpPaintPacer, &QTimer::timeout, this, [this]() {
        // Armed at the normal pace by the line that began a flood, so stretched to the flood pace -
        // once and by no more than the paces differ, as a paint under an overlay restarts mSincePaint.
        const qint64 sincePaint = mSincePaint.isValid() ? mSincePaint.elapsed() : csmFloodPaintPaceMs;
        if (!mPaintPacerStretched && !mPendingPaintRegion.isEmpty() && sincePaint < csmFloodPaintPaceMs && paintPaceMs() == csmFloodPaintPaceMs) {
            mPaintPacerStretched = true;
            mpPaintPacer->start(std::min(csmFloodPaintPaceMs - csmPaintPaceMs, csmFloodPaintPaceMs - static_cast<int>(sincePaint)));
            return;
        }
        applyPendingScrollBarUpdate();
        if (!mPendingPaintRegion.isEmpty()) {
            update(mPendingPaintRegion);
            mPendingPaintRegion = QRegion();
        }
    });

    showNewLines();
    setMouseTracking(true); // test fix for MAC
    setEnabled(true);       //test fix for MAC

    connect(mpHost, &Host::signal_changeIsAmbigousWidthGlyphsToBeWide, this, &TTextEdit::slot_changeIsAmbigousWidthGlyphsToBeWide, Qt::UniqueConnection);
    connect(mpHost, &Host::signal_changeEnableBlinkText, this, &TTextEdit::slot_changeEnableBlinkText, Qt::UniqueConnection);
}

TTextEdit::~TTextEdit()
{
    if (mIsBlinkClientRegistered) {
        // Cleared first: the last unregister emits the blink tick, which would reach this pane's
        // own slot while the console it lays out - and for a miniconsole its buffer - is gone
        mIsBlinkClientRegistered = false;
        if (auto* pMudlet = mudlet::self()) {
            pMudlet->unregisterBlinkClient();
        }
    }
}

void TTextEdit::forceUpdate()
{
    mForceUpdate = true;
    update();
}

void TTextEdit::scheduleUpdate(const QRect& rect)
{
    if (mWholePaneRequested) {
        // A script echoing in a loop lands here on every line; the scrollbar
        // catches up once the event loop runs, as the paint itself will.
        if (mScrollBarUpdatePending && !mpPaintPacer->isActive()) {
            mpPaintPacer->start(0);
        }
        return;
    }
    const QRect area = rect.isValid() ? rect : QWidget::rect();
    const bool nothingHeldBack = mPendingPaintRegion.isEmpty();
    mPendingPaintRegion += area;
    const int pace = paintPaceMs();
    const qint64 sincePaint = mSincePaint.isValid() ? mSincePaint.elapsed() : pace;

    // Nothing painted recently, so this frame's window is open: Qt still merges
    // whatever else arrives before the event loop gets around to painting.
    if (sincePaint >= pace) {
        applyPendingScrollBarUpdate();
        update(mPendingPaintRegion);
        mWholePaneRequested = area.contains(QWidget::rect());
        mPendingPaintRegion = QRegion();
        mPaintPacerMoved = false;
        return;
    }

    // A timer still running with nothing held back is due on the last frame's clock. Moved once a
    // frame, as paints covering the pane can outpace it and only its firing moves the scrollbar.
    const bool leftRunning = mpPaintPacer->isActive();
    if (!leftRunning || (nothingHeldBack && !mPaintPacerMoved)) {
        mPaintPacerMoved = leftRunning;
        mPaintPacerStretched = pace == csmFloodPaintPaceMs;
        mpPaintPacer->start(pace - static_cast<int>(sincePaint));
    }
}

// Nobody reads lines that scroll past between two frames, and a frame costs as much as
// taking in hundreds of them, so a flood gets fewer frames and finishes sooner.
int TTextEdit::paintPaceMs() const
{
    return mpBuffer->linesAddedTotal() - mLinesAddedAtPaint > mScreenHeight ? csmFloodPaintPaceMs : csmPaintPaceMs;
}

void TTextEdit::markLinesDirty(const int firstLine, const int lastLine)
{
    if (firstLine < 0 || lastLine < firstLine) {
        return;
    }
    followTrimsWithDirtyLines();
    mDirtyFirstLine = (mDirtyFirstLine < 0) ? firstLine : std::min(mDirtyFirstLine, firstLine);
    mDirtyLastLine = (mDirtyLastLine < 0) ? lastLine : std::max(mDirtyLastLine, lastLine);

    if (mFontHeight <= 0 || mScreenHeight <= 0) {
        // Too early to work out where the lines sit, so fall back to the whole
        // pane rather than leave the change unpainted.
        scheduleUpdate();
        return;
    }

    const int lineOffset = imageTopLine();
    const int top = std::max(0, firstLine - lineOffset);
    const int bottom = std::min(mScreenHeight - 1, lastLine - lineOffset);
    if (bottom < top) {
        // Off-screen for this pane. The range stays recorded because the pane
        // may scroll onto it before the next paint.
        return;
    }
    scheduleUpdate(QRect(0, top * mFontHeight, width(), (bottom - top + 1) * mFontHeight));
}

// A trim renumbers the lines still pending a repaint along with all the rest
void TTextEdit::followTrimsWithDirtyLines()
{
    const qint64 linesTrimmed = mpBuffer->linesTrimmedTotal();
    const qint64 trimmedSince = linesTrimmed - mDirtyLinesTrimmedAt;
    mDirtyLinesTrimmedAt = linesTrimmed;
    if (trimmedSince <= 0 || mDirtyFirstLine < 0) {
        return;
    }
    if (mDirtyLastLine < trimmedSince) {
        mDirtyFirstLine = -1;
        mDirtyLastLine = -1;
        return;
    }
    mDirtyFirstLine = static_cast<int>(std::max<qint64>(0, mDirtyFirstLine - trimmedSince));
    mDirtyLastLine = static_cast<int>(mDirtyLastLine - trimmedSince);
}

void TTextEdit::needUpdate(int y1, int y2)
{
    if (!mIsTailMode) {
        return;
    }

    if (mScreenHeight == 0) {
        return;
    }
    int top = imageTopLine();
    int bottom = y2 - y1;

    if (top > 0) {
        top = (y1 - top) % mScreenHeight;
    } else {
        top = y1 % mScreenHeight;
    }
    QRect r(0, top * mFontHeight, mScreenWidth * mFontWidth, bottom * mFontHeight);
    mForceUpdate = true;
    scheduleUpdate(r);
}

void TTextEdit::focusInEvent(QFocusEvent* event)
{
    if (ownsCaret()) {
        const bool caretUsable = mCaretPlaced && mCaretLine < mpBuffer->lineBuffer.size();
        const Qt::FocusReason reason = event->reason();
        // A click is mapped onto the view as it stands, so only arriving by keyboard may scroll it to the caret
        if (reason == Qt::MouseFocusReason || reason == Qt::ActiveWindowFocusReason || reason == Qt::PopupFocusReason) {
            if (caretUsable) {
                forceUpdate();
            } else {
                const int lastLine = std::max(0, static_cast<int>(mpBuffer->lineBuffer.size()) - 2);
                setCaretPosition(std::min(lastLine, imageTopLine() + mScreenHeight - 1), 0);
            }
        } else if (caretUsable) {
            updateCaret();
        } else {
            initializeCaret();
        }
    }
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
    // The central debug console's and the error console's menus never took the grab from the profile's own console
    const bool borrowsCaretMode = mpConsole && (mpConsole->getType() & (TConsole::CentralDebugConsole | TConsole::ErrorConsole));
    if (!borrowsCaretMode && mpHost->caretEnabled() && event->reason() == Qt::PopupFocusReason) {
        grabKeyboard();
    }
#endif
    update();
    QWidget::focusInEvent(event);
}

void TTextEdit::focusOutEvent(QFocusEvent* event)
{
    // Avoid disabling caret mode when the window is merely deactivated
    // (e.g., user Alt+Tabs away). This preserves focus for screen reader
    // users like NVDA so returning to Mudlet restores the original widget
    // rather than forcing focus to the command line. This pane's own menus only
    // borrow the focus and hand it back on closing, so caret mode stays on; a menu bar's may open a dialog.
    const QWidget* popup = QApplication::activePopupWidget();
    // The central debug console and the error console share their Host's caret mode without driving it.
    const bool borrowsCaretMode = mpConsole && (mpConsole->getType() & (TConsole::CentralDebugConsole | TConsole::ErrorConsole));
    if (event->reason() == Qt::PopupFocusReason && popup && popup->parentWidget() == this) {
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
        // Caret mode's keyboard grab would otherwise beat the popup to every key
        releaseKeyboard();
#endif
    } else if (!borrowsCaretMode && mpHost->caretEnabled() && event->reason() != Qt::ActiveWindowFocusReason) {
        mpHost->setCaretEnabled(false);
    }
    if (ownsCaret()) {
        forceUpdate();
    }

    QWidget::focusOutEvent(event);
}
// debug using gammaray to see which events are raised

void TTextEdit::toggleTimeStamps(const bool state)
{
    Q_UNUSED(state)
    forceUpdate();
    update();
}

// Only wired up for the upper pane:
void TTextEdit::slot_scrollBarMoved(int line)
{
    if (mUpdatingScrollBar) {
        return;
    }
    if (mpConsole->mpScrollBar) {
        updateScrollBar(line);
        scrollTo(line);
    }
}

void TTextEdit::updateScrollBar(int line)
{
    Q_ASSERT_X(!mIsLowerPane, "updateScrollBar(...)", "called on LOWER pane when it should only be used on upper one!");
    mScrollBarUpdatePending = false;
    int screenHeight{mScreenHeight};
    // The upper pane is built first, and shows the lines a model already holds
    // before the lower pane exists
    if (mIsTailMode && mpConsole->mLowerPane) {
        screenHeight -= mpConsole->mLowerPane->getScreenHeight();
    }
    if (mpConsole->mpScrollBar) {
        mUpdatingScrollBar = true;
        mpConsole->mpScrollBar->setRange(screenHeight, mpBuffer->getLastLineNumber() + 1);
        mpConsole->mpScrollBar->setSingleStep(1);
        mpConsole->mpScrollBar->setPageStep(screenHeight);
        mpConsole->mpScrollBar->setValue(std::max(0, line));
        mUpdatingScrollBar = false;
    }
}

void TTextEdit::applyPendingScrollBarUpdate()
{
    if (mScrollBarUpdatePending) {
        updateScrollBar(mpBuffer->mCursorY);
    }
}

// Only wired up for the upper pane:
void TTextEdit::slot_hScrollBarMoved(int offset)
{
    if (mpConsole->mHScrollBarEnabled && mpConsole->mpHScrollBar) {
        // Move first: the bar update resets the bar to mCursorX
        scrollH(offset);
        updateHorizontalScrollBar();
    }
}

void TTextEdit::calculateHMaxRange()
{
    if (mIsLowerPane) {
        return;
    }

    mMaxHRange = mScreenOffset - drawnColumnCount();

    if (mMaxHRange < 1) {
        mCursorX = 0;
        mMaxHRange = 0;
        return;
    }
    if (mCursorX > mMaxHRange) {
        mCursorX = mMaxHRange;
    }
}

void TTextEdit::updateHorizontalScrollBar()
{
    if (mIsLowerPane) {
        return;
    }

    if (mMaxHRange < 1 && mpConsole->mpHScrollBar->isVisible()) {
        mpConsole->mpHScrollBar->hide();
    }

    if (mMaxHRange > 0 && !mpConsole->mpHScrollBar->isVisible()) {
        mpConsole->mpHScrollBar->show();
    }

    disconnect(mpConsole->mpHScrollBar, &QAbstractSlider::valueChanged, this, &TTextEdit::slot_hScrollBarMoved);
    mpConsole->mpHScrollBar->setRange(0, mMaxHRange);
    mpConsole->mpHScrollBar->setSingleStep(1);
    mpConsole->mpHScrollBar->setPageStep(drawnColumnCount());
    mpConsole->mpHScrollBar->setValue(mCursorX);
    connect(mpConsole->mpHScrollBar, &QAbstractSlider::valueChanged, this, &TTextEdit::slot_hScrollBarMoved);
}

void TTextEdit::updateScreenView()
{
    // Safety check: during destruction, mpConsole might be null
    if (!mpConsole) {
        return;
    }

    mFontWidth = std::max(1, fontMetrics().averageCharWidth());
    mFontHeight = std::max(1, fontMetrics().height());
    if (isHidden()) {
        return; //NOTE: otherwise mScreenHeight==0 would cause a floating point exception
    }
    if (mpConsole->getType() == TConsole::MainConsole) {
        mBgColor = mpHost->mBgColor;
        mFgColor = mpHost->mFgColor;
    }
    const int oldScreenWidth = mScreenWidth;
    const int oldScreenHeight = mScreenHeight;
    const QSize drawable = drawableSize();
    mScreenHeight = drawable.height() / mFontHeight;
    if (!mIsLowerPane) {
        updateScrollBar(mpBuffer->mCursorY);
    }
    int currentScreenWidth = drawable.width() / mFontWidth;
    if (mpConsole->getType() == TConsole::MainConsole) {
        // This is the MAIN console - we do not want it to ever disappear!
        mScreenWidth = qMax(40, currentScreenWidth);

        // Note the values in the "parent" Host instance so that they are
        // available for NAWS. The lower pane is laid out after the upper one,
        // so it is the one that knows the split's height once both have moved;
        // the width is the upper pane's unless it is dragged out of sight. A
        // pane that sees nothing of itself, as in a background tab, knows neither.
        if (!drawable.isEmpty()) {
            const bool measuresWidth = !mIsLowerPane || mpConsole->mUpperPane->drawableSize().isEmpty();
            const int columns = measuresWidth ? mScreenWidth : mpHost->mScreenWidth;
            mpHost->setScreenDimensions(columns, mpConsole->mUpperPane->mainWindowRows());
        }
    } else {
        mScreenWidth = currentScreenWidth;
    }
    // When the pane dimensions change the cached screen no longer
    // matches the current geometry. A subsequent partial-region repaint would
    // otherwise reuse that stale cache (see drawForeground) and leave newly
    // revealed columns/rows unpainted - e.g. growing the pane horizontally
    // after it has been shrunk. Force a full repaint so the whole pane is
    // re-rendered and the cache is rebuilt at the new size.
    // Growing reveals cells and any change of height shifts every row, but
    // losing columns does neither: wrapping happens on insert, so the cache
    // still holds every column that is left.
    if (mScreenWidth > oldScreenWidth || mScreenHeight != oldScreenHeight) {
        forceUpdate();
    }
    mOldScrollPos = mpBuffer->getLastLineNumber();
    mLinesTrimmedAtOldScrollPos = mpBuffer->linesTrimmedTotal();
}

// Scrolling back splits the main window without making it any shorter, so the
// game is told the rows of both panes together
int TTextEdit::mainWindowRows() const
{
    const TTextEdit* pLower = mpConsole->mLowerPane;
    // An overlay can cover all of the lower pane, leaving the upper pane's own bottom the lowest seen
    const int lowerSeen = pLower && !pLower->isHidden() ? pLower->drawableSize().height() : 0;
    if (lowerSeen == 0) {
        return mScreenHeight;
    }
    return (height() + mpConsole->splitter->handleWidth() + lowerSeen) / mFontHeight;
}

// Rows and columns start at the top left corner, so whatever covers that edge
// hides some of them; only the far edges of what is seen bound how many there are.
QSize TTextEdit::drawableSize() const
{
    const QRect seen = visibleRegion().boundingRect();
    return seen.isEmpty() ? QSize(0, 0) : QSize(seen.right() + 1, seen.bottom() + 1);
}

void TTextEdit::showNewLines()
{
    if (mIsLowerPane) {
        if (isHidden()) {
            // If it is not showing there is no point in showing new lines in
            // the lower pane - as it happens it being hidden should be the same
            // as the upper pane having mIsTailMode set!
            return;
        }

    } else {
        if (!mIsTailMode) {
            // If not in tail mode the upper pane is frozen
            return;
        }
    }

    mCursorY = mpBuffer->size();
    mCursorX = 0;
    if (!mIsLowerPane) {
        mpBuffer->mCursorY = mpBuffer->size();
    }

    // A trim off the top of the buffer moves the last line seen up with everything else, and must
    // not read as the new lines that came in with it being taken away
    const qint64 linesTrimmed = mpBuffer->linesTrimmedTotal();
    const int previousOldScrollPos = std::max(0, mOldScrollPos - static_cast<int>(linesTrimmed - mLinesTrimmedAtOldScrollPos));

    mOldScrollPos = mpBuffer->getLastLineNumber();
    mLinesTrimmedAtOldScrollPos = linesTrimmed;

    if (!mIsLowerPane) {
        // This is ONLY for the upper pane
        if (mpConsole->mpScrollBar && mOldScrollPos > 0) {
            mScrollBarUpdatePending = true;
        }
    }
    scheduleUpdate();


    if (QAccessible::isActive() && mpConsole->getType() == TConsole::MainConsole && mpHost->mAnnounceIncomingText && mudlet::self()->getActiveHost() == mpHost) {
        QString newLines;

        // content has been deleted
        if (previousOldScrollPos > mOldScrollPos) {
            QAccessibleTextInterface* ti = QAccessible::queryAccessibleInterface(this)->textInterface();
            if (!ti) {
                return;
            }
            auto totalCharacterCount = ti->characterCount();
            ti->setCursorPosition(totalCharacterCount);
            QAccessibleTextRemoveEvent event(this, totalCharacterCount, QString());
            QAccessible::updateAccessibility(&event);
            return;
        }

        if (TLuaInterpreter::speechSilenced()) {
            return;
        }

        // content has been added
        for (int i = previousOldScrollPos; i < mOldScrollPos; i++) {
            const QString& lineText = mpBuffer->line(i);
            const auto lineStart = newLines.size();
            const TLineFormat* format = i >= 0 && i < static_cast<int>(mpBuffer->buffer.size()) ? &mpBuffer->buffer.at(i) : nullptr;
            if (!format) {
                newLines.append(lineText);
            } else if (format->uniform() && format->size() >= static_cast<size_t>(lineText.size())) {
                if (!format->front().isSilenced()) {
                    newLines.append(lineText);
                }
            } else {
                const QStringView text(lineText);
                const auto formattedLength = std::min(lineText.size(), static_cast<qsizetype>(format->size()));
                auto attribute = format->cbegin();
                qsizetype audibleStart = 0;
                for (qsizetype column = 0; column < formattedLength; ++column, ++attribute) {
                    if (attribute->isSilenced()) {
                        if (column > audibleStart) {
                            newLines.append(text.sliced(audibleStart, column - audibleStart));
                        }
                        audibleStart = column + 1;
                    }
                }
                newLines.append(text.sliced(audibleStart));
            }
            if (lineText.isEmpty() || newLines.size() > lineStart) {
                newLines.append('\n');
            }
        }

        newLines = newLines.trimmed();
        if (newLines.isEmpty()) {
            return;
        }

        mudlet::self()->announce(newLines, QString(), true);
    }
}

void TTextEdit::scrollTo(int line)
{
    // Protect against modifying mIsTailMode on the lower pane where it would
    // be wrong:
    Q_ASSERT_X(!mIsLowerPane, "Inappropriate use of method on lower pane which should only be used for the upper one", "TTextEdit::scrollTo()");
    if ((line > -1) && (line <= mpBuffer->size())) {
        if ((line < (mpBuffer->getLastLineNumber() + 1) && mIsTailMode)) {
            mIsTailMode = false;
            mpConsole->mLowerPane->mCursorY = mpBuffer->size();
            mpConsole->mLowerPane->show();
            mpConsole->mLowerPane->forceUpdate();
        } else if ((line > (mpBuffer->getLastLineNumber())) && !mIsTailMode) {
            mpConsole->mLowerPane->mCursorY = mpConsole->buffer.getLastLineNumber();
            mpConsole->mLowerPane->hide();
            mIsTailMode = true;
            mCursorY = mpConsole->buffer.getLastLineNumber();
            updateScreenView();
            forceUpdate();
        }
        mpBuffer->mCursorY = line;

        mScrollVector = 0;
        update();

        if (mpScrollStoppedTimer) {
            mpScrollStoppedTimer->start();
        }
    }
}

void TTextEdit::scrollH(int offset)
{
    mCursorX = offset;
    forceUpdate();
}

void TTextEdit::scrollUp(int lines)
{
    if (mIsLowerPane) {
        return;
    }

    mpBuffer->mCursorY -= lines;
    mScrollVector = 0;
    mIsTailMode = false;
    updateScrollBar(mpBuffer->mCursorY);
    update();

    if (mpScrollStoppedTimer) {
        mpScrollStoppedTimer->start();
    }
}

void TTextEdit::scrollDown(int lines)
{
    if (mIsLowerPane) {
        return;
    }

    if (bufferScrollDown(lines)) {
        mScrollVector = 0;
        updateScrollBar(mpBuffer->mCursorY);
        update();

        if (mpScrollStoppedTimer) {
            mpScrollStoppedTimer->start();
        }
    }
}

bool TTextEdit::hasBufferLine(int lineNumber) const
{
    return lineNumber >= 0 && lineNumber < static_cast<int>(mpBuffer->buffer.size());
}

TChar TTextEdit::timeStampCharStyle() const
{
    return TChar(QColor(200, 150, 0), mpConsole->getConsoleBgColor());
}

void TTextEdit::layoutLine(int lineNumber, int lineOfScreen, const TChar& timeStampStyle, LineLayout& layout, int* offset) const
{
    layout.clear();
    QPoint cursor(-mCursorX, lineOfScreen);
    // References rather than copies: the layout keeps views into these strings.
    const QString& lineText = mpBuffer->lineBuffer.at(lineNumber);
    // Printable ASCII is one grapheme per QChar, so such a line - nearly every
    // line of a MUD - needs none of the boundary finder's Unicode analysis.
    const bool oneQCharPerGrapheme = lineBreakInfo::printableAscii(lineText);
    std::optional<QTextBoundaryFinder> boundaryFinder;
    if (!oneQCharPerGrapheme) {
        boundaryFinder.emplace(QTextBoundaryFinder::Grapheme, lineText);
    }
    int currentSize = lineText.size();
    if (mpConsole->showTimeStamps()) {
        const QString& timestamp = mLaidOutTimeStamps.emplace_back(mpBuffer->timeStampText(lineNumber));
        for (qsizetype i = 0, total = timestamp.size(); i < total; ++i) {
            // The column argument is not incremented here (is fixed at 0) so
            // the timestamp does not take up any places when it is clicked on
            // by the mouse...
            cursor.setX(cursor.x() + layoutGrapheme(layout, cursor, QStringView(timestamp).sliced(i, 1), 0, lineNumber, timeStampStyle));
        }
        currentSize += TBuffer::smTimeStampFormat.size();
    }

    //get the longest line
    if (offset && *offset < currentSize) {
        *offset = currentSize;
    }

    int columnWithOutTimestamp = 0;
    for (int indexOfChar = 0, total = lineText.size(); indexOfChar < total;) {
        const int nextBoundary = oneQCharPerGrapheme ? indexOfChar + 1 : boundaryFinder->toNextBoundary();
        if (Q_UNLIKELY(nextBoundary <= indexOfChar)) {
            // toNextBoundary() reports -1 once it can no longer advance, which
            // would send indexOfChar backwards and index the line out of bounds
            break;
        }

        const TChar& charStyle = mpBuffer->buffer.at(lineNumber).at(indexOfChar);
        const int graphemeWidth = layoutGrapheme(layout, cursor, QStringView(lineText).sliced(indexOfChar, nextBoundary - indexOfChar), columnWithOutTimestamp, lineNumber, charStyle);
        cursor.setX(cursor.x() + graphemeWidth);
        indexOfChar = nextBoundary;
        columnWithOutTimestamp += graphemeWidth;
    }

    // If caret mode is enabled and the line is empty, still draw the caret.
    if (caretShown() && mCaretLine == lineNumber && lineText.isEmpty()) {
        GraphemeRun caretRun;
        caretRun.textRect = QRect(0, mFontHeight * lineOfScreen, mFontWidth, mFontHeight);
        caretRun.bgColor = mCaretColor;
        caretRun.fillsBackground = true;
        layout.push_back(std::move(caretRun));
    }
}

void TTextEdit::paintBackgrounds(QPainter& painter, const LineLayout& layout, const QRect& cleared, const QColor& clearedTo) const
{
    for (const GraphemeRun& run : layout) {
        // Filling a cell just cleared to its own color changes nothing, as long as
        // no ink has been painted into it since, which is for the caller to ensure.
        const QRect& cell = run.halfRect.isNull() ? run.textRect : run.halfRect;
        if (run.fillsBackground && !(run.bgColor == clearedTo && cleared.contains(cell))) {
            painter.fillRect(cell, run.bgColor);
        }
    }
}

int TTextEdit::paintForegrounds(QPainter& painter, TGlyphCache& glyphCache, const LineLayout& layout, const QRect& clip) const
{
    int inkBottom = std::numeric_limits<int>::min();
    if (layout.empty()) {
        return inkBottom;
    }
    if (!clip.isNull()) {
        painter.save();
        painter.setClipRect(clip);
    }
    for (const GraphemeRun& run : layout) {
        if (!run.style) {
            continue;
        }
        if (Q_LIKELY(run.halfRect.isNull())) {
            inkBottom = std::max(inkBottom, paintGraphemeForeground(painter, glyphCache, run, *run.style));
            continue;
        }
        // Queued glyphs are drawn under whatever clip is set when they are flushed
        glyphCache.flush(painter);
        painter.save();
        // Clipped sideways only, so ink overflowing the line above or below still shows:
        painter.setClipRect(QRect(run.halfRect.x(), painter.window().y(), run.halfRect.width(), painter.window().height()), Qt::IntersectClip);
        inkBottom = std::max(inkBottom, paintGraphemeForeground(painter, glyphCache, run, run.rightHalf ? run.style->rightHalf() : *run.style));
        glyphCache.flush(painter);
        painter.restore();
    }
    glyphCache.flush(painter);
    if (!clip.isNull()) {
        painter.restore();
    }
    return inkBottom;
}

void TTextEdit::replaceControlCharacterWith_Picture(const uint unicode, QStringView grapheme, const int column, QStringView& outGrapheme, int& charWidth) const
{
    switch (unicode) {
    case 0:
        outGrapheme = u"\u2400";
        charWidth = 1;
        break; // NUL - not sure that this can appear
    case 1:
        outGrapheme = u"\u2401";
        charWidth = 1;
        break; // SOH
    case 2:
        outGrapheme = u"\u2402";
        charWidth = 1;
        break; // STX
    case 3:
        outGrapheme = u"\u2403";
        charWidth = 1;
        break; // ETX
    case 4:
        outGrapheme = u"\u2404";
        charWidth = 1;
        break; // EOT
    case 5:
        outGrapheme = u"\u2405";
        charWidth = 1;
        break; // ENQ
    case 6:
        outGrapheme = u"\u2406";
        charWidth = 1;
        break; // ACK
    case 7:
        outGrapheme = u"\u2407";
        charWidth = 1;
        break; // BEL - the (audio) handling of this gets done when it is received, not when it is displayed here:
    case 8:
        outGrapheme = u"\u2408";
        charWidth = 1;
        break; // BS
    case 9:    // HT
        // Makes the spacing behave like a tab
        charWidth = mTabStopwidth - (column % mTabStopwidth);
        // But print the "control picture" on top
        outGrapheme = u"\u2409";
        break;
    case 10:
        outGrapheme = u"\u240A";
        charWidth = 1;
        break; // LF - may not ever appear!
    case 11:
        outGrapheme = u"\u240B";
        charWidth = 1;
        break; // VT
    case 12:
        outGrapheme = u"\u240C";
        charWidth = 1;
        break; // FF
    case 13:
        outGrapheme = u"\u240D";
        charWidth = 1;
        break; // CR - shouldn't appear but does seem to crop up somehow!
    case 14:
        outGrapheme = u"\u240E";
        charWidth = 1;
        break; // SO
    case 15:
        outGrapheme = u"\u240F";
        charWidth = 1;
        break; // SI
    case 16:
        outGrapheme = u"\u2410";
        charWidth = 1;
        break; // DLE
    case 17:
        outGrapheme = u"\u2411";
        charWidth = 1;
        break; // DC1
    case 18:
        outGrapheme = u"\u2412";
        charWidth = 1;
        break; // DC2
    case 19:
        outGrapheme = u"\u2413";
        charWidth = 1;
        break; // DC3
    case 20:
        outGrapheme = u"\u2414";
        charWidth = 1;
        break; // DC4
    case 21:
        outGrapheme = u"\u2415";
        charWidth = 1;
        break; // NAK
    case 22:
        outGrapheme = u"\u2416";
        charWidth = 1;
        break; // SYN
    case 23:
        outGrapheme = u"\u2417";
        charWidth = 1;
        break; // ETB
    case 24:
        outGrapheme = u"\u2418";
        charWidth = 1;
        break; // CAN
    case 25:
        outGrapheme = u"\u2419";
        charWidth = 1;
        break; // EM
    case 26:
        outGrapheme = u"\u241A";
        charWidth = 1;
        break; // SUB
    case 27:
        outGrapheme = u"\u241B";
        charWidth = 1;
        break; // ESC - shouldn't appear as will have been intercepted previously
    case 28:
        outGrapheme = u"\u241C";
        charWidth = 1;
        break; // FS
    case 29:
        outGrapheme = u"\u241D";
        charWidth = 1;
        break; // GS
    case 30:
        outGrapheme = u"\u241E";
        charWidth = 1;
        break; // RS
    case 31:
        outGrapheme = u"\u241F";
        charWidth = 1;
        break; // US
    case 127:
        outGrapheme = u"\u2421";
        charWidth = 1;
        break; // DEL
    default:
        charWidth = getGraphemeWidth(unicode, grapheme);
        outGrapheme = (charWidth < 1) ? QStringView() : grapheme;
    }
}

void TTextEdit::replaceControlCharacterWith_OEMFont(const uint unicode, QStringView grapheme, const int column, QStringView& outGrapheme, int& charWidth) const
{
    Q_UNUSED(column)
    switch (unicode) {
    case 0:
        outGrapheme = u" ";
        charWidth = 1;
        break; // NUL - not sure that this can appear and the OEM font treats it as a space
    case 1:
        outGrapheme = u"\u263A";
        charWidth = 1;
        break; // SOH - White Smiling Face
    case 2:
        outGrapheme = u"\u263B";
        charWidth = 1;
        break; // STX - Black Smiling Face
    case 3:
        outGrapheme = u"\u2665";
        charWidth = 1;
        break; // ETX - Black Heart Suite
    case 4:
        outGrapheme = u"\u2666";
        charWidth = 1;
        break; // EOT - Black Diamond Suite
    case 5:
        outGrapheme = u"\u2663";
        charWidth = 1;
        break; // ENQ - Black ClubsSuite
    case 6:
        outGrapheme = u"\u2660";
        charWidth = 1;
        break; // ACK - Black Spade Suite
    case 7:
        outGrapheme = u"\u2022";
        charWidth = 1;
        break; // BEL - Bullet - the handling of this gets done when it is received, not when it is displayed here:
    case 8:
        outGrapheme = u"\u25D8";
        charWidth = 1;
        break; // BS  - Inverse Bullet
    case 9:
        // NOTE THAT WE DO NOT USE TAB SPACING FOR THIS MODE:
        outGrapheme = u"\u25CB";
        charWidth = 1;
        break; // HT  - Circle
    case 10:
        outGrapheme = u"\u25D9";
        charWidth = 1;
        break; // LF  - Inverse Circle
    case 11:
        outGrapheme = u"\u2642";
        charWidth = 1;
        break; // VT  - Male Sign
    case 12:
        outGrapheme = u"\u2640";
        charWidth = 1;
        break; // FF  - Female Sign
    case 13:
        outGrapheme = u"\u266A";
        charWidth = 1;
        break; // CR  - Single Quaver - shouldn't appear but does seem to crop up somehow!
    case 14:
        outGrapheme = u"\u266B";
        charWidth = 1;
        break; // SO  - Double Quaver
    case 15:
        outGrapheme = u"\u263C";
        charWidth = 1;
        break; // SI  - White Sun with Rays
    case 16:
        outGrapheme = u"\u25BA";
        charWidth = 1;
        break; // DLE - Black Right-Pointing Pointer
    case 17:
        outGrapheme = u"\u25C4";
        charWidth = 1;
        break; // DC1 - Black Left-Pointing Pointer
    case 18:
        outGrapheme = u"\u2195";
        charWidth = 1;
        break; // DC2 - Up Down ArroW
    case 19:
        outGrapheme = u"\u203C";
        charWidth = 1;
        break; // DC3 - Double Exclaimation Mark
    case 20:
        outGrapheme = u"\u00B6";
        charWidth = 1;
        break; // DC4 - Pilcrow
    case 21:
        outGrapheme = u"\u00A7";
        charWidth = 1;
        break; // NAK - Section Sign
    case 22:
        outGrapheme = u"\u25AC";
        charWidth = 1;
        break; // SYN - Black Rectangle
    case 23:
        outGrapheme = u"\u21A8";
        charWidth = 1;
        break; // ETB - Up Down Arrow With Base
    case 24:
        outGrapheme = u"\u2191";
        charWidth = 1;
        break; // CAN - Up Arrow
    case 25:
        outGrapheme = u"\u2193";
        charWidth = 1;
        break; // EM  - Down Arrow
    case 26:
        outGrapheme = u"\u2192";
        charWidth = 1;
        break; // SUB - Right Arrow
    case 27:
        outGrapheme = u"\u2190";
        charWidth = 1;
        break; // ESC - Left Arrow - shouldn't appear as will have been intercepted previously
    case 28:
        outGrapheme = u"\u221F";
        charWidth = 1;
        break; // FS  - Right Angle
    case 29:
        outGrapheme = u"\u2194";
        charWidth = 1;
        break; // GS  - Left Right Arrow
    case 30:
        outGrapheme = u"\u25B2";
        charWidth = 1;
        break; // RS  - Black Up-Pointing Pointer
    case 31:
        outGrapheme = u"\u25BC";
        charWidth = 1;
        break; // US  - Black Down-Pointing Pointer
    case 127:
        outGrapheme = u"\u2302";
        charWidth = 1;
        break; // DEL - House
    default:
        charWidth = getGraphemeWidth(unicode, grapheme);
        outGrapheme = (charWidth < 1) ? QStringView() : grapheme;
    }
}

int TTextEdit::layoutGrapheme(LineLayout& layout, const QPoint& cursor, QStringView grapheme, const int column, const int line, const TChar& charStyle) const
{
    const uint unicode = graphemeInfo::getBaseCharacter(grapheme);
    int charWidth = 0;
    GraphemeRun run;
    run.style = &charStyle;

    switch (mpConsole->mControlCharacter) {
    default:
        // No special handling, except for these:
        if (Q_UNLIKELY(unicode == '\t')) {
            charWidth = mTabStopwidth - (column % mTabStopwidth);
            run.grapheme = u"\t";
        } else {
            charWidth = graphemeInfo::withPresentation(grapheme, unicode, graphemeInfo::getWidth(unicode, mWideAmbigousWidthGlyphs));
            run.grapheme = (charWidth < 1) ? QStringView() : grapheme;
        }
        break;
    case ControlCharacterMode::Picture:
        replaceControlCharacterWith_Picture(unicode, grapheme, column, run.grapheme, charWidth);
        break;
    case ControlCharacterMode::OEM:
        replaceControlCharacterWith_OEMFont(unicode, grapheme, column, run.grapheme, charWidth);
        break;
    } // End of switch

    if (charWidth > 0) {
        run.textRect = QRect(mFontWidth * cursor.x(), mFontHeight * cursor.y(), mFontWidth * charWidth, mFontHeight);
    }
    const bool caretIsHere = caretShown() && mCaretLine == line && mCaretColumn == column;
    resolveRunColors(run, charStyle, caretIsHere);
    if (Q_UNLIKELY(charStyle.hasSplitFormat()) && charWidth == 2) {
        run.halfRect = QRect(run.textRect.x(), run.textRect.y(), mFontWidth, mFontHeight);
        layout.push_back(run);
        run.rightHalf = true;
        run.halfRect.translate(mFontWidth, 0);
        resolveRunColors(run, charStyle.rightHalf(), caretIsHere);
    }
    layout.push_back(std::move(run));
    return charWidth;
}

void TTextEdit::resolveRunColors(GraphemeRun& run, const TChar& charStyle, const bool caretIsHere) const
{
    const bool swapColors = charStyle.isReversed() != (charStyle.isSelected() != caretIsHere);
    if (Q_UNLIKELY(charStyle.isFound())) {
        if (Q_UNLIKELY(swapColors)) {
            run.fgColor = mSearchHighlightBgColor;
            run.bgColor = mSearchHighlightFgColor;
        } else {
            run.fgColor = mSearchHighlightFgColor;
            run.bgColor = mSearchHighlightBgColor;
        }
    } else if (Q_UNLIKELY(swapColors)) {
        // When colors would be swapped (e.g., during selection)
        // and foreground equals background (hidden text),
        // only reverse one color to make the text readable
        if (charStyle.foreground() == charStyle.background()) {
            run.fgColor = charStyle.foreground();
            // Invert background: use white for dark colors, black for light colors
            run.bgColor = (charStyle.background().lightness() < 128) ? Qt::white : Qt::black;
        } else {
            // A transparent cell (e.g. a system message) has no colour of its own
            // to swap in as the text pen, so fall back to the console's real
            // background. Opaque either way, as a script can make the console
            // background, and with it game text's, translucent or invisible.
            QColor background = charStyle.background();
            if (background.alpha() == 0) {
                background = mpConsole->getConsoleBgColor();
            }
            background.setAlpha(255);
            run.fgColor = background;
            run.bgColor = charStyle.foreground();
        }
    } else {
        run.fgColor = charStyle.foreground();
        run.bgColor = charStyle.background();
    }
    if (caretIsHere) {
        run.bgColor = mCaretColor;
    }
    // Main console cells are filled: over a background image or a translucent
    // console background the cell has to be opaque (#8885), and the fill covers ink
    // that overflows from the line above (#9070, #9719), so drawForeground() skips
    // one only below the deepest ink painted so far. Other console types skip cells
    // matching the console background so that the widget underneath shows through.
    run.fillsBackground = !run.textRect.isNull() && (mpConsole->getType() == TConsole::MainConsole || run.bgColor != mpConsole->getConsoleBgColor());
}

int TTextEdit::paintGraphemeForeground(QPainter& painter, TGlyphCache& glyphCache, const GraphemeRun& run, const TChar& charStyle) const
{
    const QColor& fgColor = run.fgColor;
    const QRect& textRect = run.textRect;
    const QStringView grapheme = run.grapheme;
    const TChar::AttributeFlags attributes = charStyle.allDisplayAttributes();
    const bool isBold = attributes & TChar::Bold;
    const bool isBlinking = attributes & (TChar::Blink | TChar::FastBlink);

    bool isItalics = attributes & TChar::Italic;
    QColor effectiveFgColor = fgColor;
    if (isBlinking) {
        mHasBlinkingContent = true;
        if (mEnableBlinkText) {
            const bool isFastBlink = attributes & TChar::FastBlink;
            auto pMudlet = mudlet::self();
            const qreal opacity = pMudlet ? pMudlet->blinkPulseOpacity(isFastBlink) : 1.0;
            effectiveFgColor.setAlphaF(effectiveFgColor.alphaF() * opacity);
        } else {
            isItalics = true;
        }
    }

    /* Check for advanced underline styles and and for linked characters, for
     * those we draw decorations manually to support custom colors and advanced
     * underlines.*/
    std::array<CellPart, 2> blockParts;
    const qsizetype blockPartCount = grapheme.size() == 1 ? blockElementParts(grapheme.at(0).unicode(), blockParts) : 0;
    // A filled block has no glyph for Qt to decorate, so its lines are drawn by hand as a link's are
    const bool drawsPlainDecorations = charStyle.linkIndex() > 0 || blockPartCount > 0;
    const bool useQtUnderline = (attributes & TChar::Underline) && !(attributes & (TChar::UnderlineWavy | TChar::UnderlineDotted | TChar::UnderlineDashed)) && !drawsPlainDecorations;
    const bool useQtOverline = (attributes & TChar::Overline) && !drawsPlainDecorations;
    const bool useQtStrikeOut = (attributes & TChar::StrikeOut) && !drawsPlainDecorations;

    // const bool isConcealed = attributes & TChar::Concealed;
    // const int altFontIndex = charStyle.alternateFont();
    const bool useQtDecoration = useQtUnderline || useQtOverline || useQtStrikeOut;

    if (textRect.isNull()) {
        return std::numeric_limits<int>::min();
    }

    TGlyphCache::Style style;
    style.setFlag(TGlyphCache::Bold, isBold);
    style.setFlag(TGlyphCache::Italic, isItalics);
    qreal inkBottom = textRect.y();
    if (Q_UNLIKELY(useQtDecoration)) {
        glyphCache.flush(painter);
        if (painter.pen().color() != effectiveFgColor) {
            painter.setPen(effectiveFgColor);
        }
        // drawGlyphRun() draws these decorations differently, so they stay with drawText()
        QFont font = TGlyphCache::styled(this->font(), style);
        font.setOverline(useQtOverline);
        font.setStrikeOut(useQtStrikeOut);
        font.setUnderline(useQtUnderline);
        if (painter.font() != font) {
            painter.setFont(font);
        }
        painter.drawText(textRect, Qt::AlignCenter | Qt::TextDontClip | Qt::TextSingleLine, grapheme.toString());
        inkBottom = glyphCache.inkBottom(textRect, grapheme, style);
    } else if (blockPartCount > 0) {
        // Filled rather than drawn from the font: a font's block glyphs reach past
        // the cell, and are placed by its advance rather than the cell width, so
        // they sit a fraction of a pixel off the background fill of the same cell.
        glyphCache.flush(painter);
        for (const CellPart& part : std::span(blockParts).first(static_cast<size_t>(blockPartCount))) {
            painter.fillRect(cellPartRect(textRect, part), effectiveFgColor);
        }
    } else if (grapheme.size() != 1 || grapheme.at(0) != QChar::Space) {
        inkBottom = glyphCache.queueCentered(painter, textRect, grapheme, style, effectiveFgColor);
    }

    // Draw custom decorations (colored underlines, overlines, strikethrough)
    if (attributes & (TChar::Underline | TChar::Overline | TChar::StrikeOut)) {
        glyphCache.flush(painter);
        drawCustomDecorations(painter, effectiveFgColor, textRect, charStyle, drawsPlainDecorations);
    }
    // Rounded out, and a pixel more for antialiasing at the edge of the outline
    return std::max(qCeil(inkBottom) + 1, textRect.y() + textRect.height());
}

void TTextEdit::drawCustomDecorations(QPainter& painter, const QColor& defaultColor, const QRect& textRect, const TChar& charStyle, const bool drawsPlainLines) const
{
    const TChar::AttributeFlags attributes = charStyle.allDisplayAttributes();

    // Calculate decoration positions
    int underlineY = textRect.bottom() - 1;
    int overlineY = textRect.top() + 1;
    int strikeoutY = textRect.top() + textRect.height() / 2;
    int lineWidth = 1;

    // Look up decoration colors from TLinkStore if this character has a link
    const int linkIndex = charStyle.linkIndex();
    QColor underlineColor = defaultColor;
    QColor overlineColor = defaultColor;
    QColor strikeoutColor = defaultColor;

    if (linkIndex > 0 && (mpBuffer->mLinkStore.hasStyling(linkIndex) || mpBuffer->showsFocus(linkIndex))) {
        // From the buffer, which adds Mudlet's focus cue to a link the game gave no focus style, and to MXP and script links
        const Mudlet::HyperlinkStyling effectiveStyle = mpBuffer->getEffectiveHyperlinkStyling(linkIndex);

        if (effectiveStyle.hasUnderlineColor) {
            underlineColor = effectiveStyle.underlineColor;
        }

        if (effectiveStyle.hasOverlineColor) {
            overlineColor = effectiveStyle.overlineColor;
        }

        if (effectiveStyle.hasStrikeoutColor) {
            strikeoutColor = effectiveStyle.strikeoutColor;
        }
    }

    // Draw underline decorations
    if (attributes & TChar::Underline) {
        QPen pen(underlineColor);
        pen.setWidth(lineWidth);

        bool isWavy = attributes & TChar::UnderlineWavy;
        bool isDotted = attributes & TChar::UnderlineDotted;
        bool isDashed = attributes & TChar::UnderlineDashed;

        if (isWavy) {
            // Draw wavy underline
            pen.setStyle(Qt::SolidLine);
            painter.setPen(pen);

            const int amplitude = 1;
            const int wavelength = 8;
            QPainterPath wavePath;

            bool firstPoint = true;
            for (int x = textRect.left(); x <= textRect.right(); x += 2) {
                double phase = (x - textRect.left()) * 2.0 * M_PI / wavelength;
                int y = underlineY + amplitude * sin(phase);

                if (firstPoint) {
                    wavePath.moveTo(x, y);
                    firstPoint = false;
                } else {
                    wavePath.lineTo(x, y);
                }
            }
            painter.drawPath(wavePath);

        } else if (isDotted) {
            pen.setStyle(Qt::DotLine);
            painter.setPen(pen);
            painter.drawLine(textRect.left(), underlineY, textRect.right(), underlineY);

        } else if (isDashed) {
            pen.setStyle(Qt::DashLine);
            painter.setPen(pen);
            painter.drawLine(textRect.left(), underlineY, textRect.right(), underlineY);

        } else {
            // Solid underline, which Qt has not drawn
            if (drawsPlainLines) {
                pen.setStyle(Qt::SolidLine);
                painter.setPen(pen);
                painter.drawLine(textRect.left(), underlineY, textRect.right(), underlineY);
            }
        }
    }

    // Overline and strikethrough, which Qt has not drawn
    if ((attributes & TChar::Overline) && drawsPlainLines) {
        QPen pen(overlineColor);
        pen.setWidth(lineWidth);
        pen.setStyle(Qt::SolidLine);
        painter.setPen(pen);
        painter.drawLine(textRect.left(), overlineY, textRect.right(), overlineY);
    }

    if ((attributes & TChar::StrikeOut) && drawsPlainLines) {
        QPen pen(strikeoutColor);
        pen.setWidth(lineWidth);
        pen.setStyle(Qt::SolidLine);
        painter.setPen(pen);
        painter.drawLine(textRect.left(), strikeoutY, textRect.right(), strikeoutY);
    }
}

int TTextEdit::getGraphemeWidth(uint unicode, QStringView grapheme) const
{
#if defined(DEBUG_CODEPOINT_PROBLEMS)
    switch (widechar_wcwidth(unicode)) {
    case widechar_nonprint:
        // -1 = The character is not printable - so put in a replacement
        // character instead - and so it can be seen it need a space:
        if (!mIsLowerPane) {
            bool newCodePointToWarnAbout = !mProblemCodepoints.contains(unicode);
            if (mShowAllCodepointIssues && newCodePointToWarnAbout) {
                qDebug().nospace().noquote() << "TTextEdit::getGraphemeWidth(...) WARN - trying to get width of a Unicode character which is unprintable, codepoint number: U+"
                                             << qsl("%1").arg(unicode, 4, 16, QLatin1Char('0')).toUtf8().constData() << ".";
            }
            if (Q_UNLIKELY(newCodePointToWarnAbout)) {
                mProblemCodepoints.insert(unicode, std::tuple{1, "Unprintable"});
            } else {
                auto [count, reason] = mProblemCodepoints.value(unicode);
                mProblemCodepoints.insert(unicode, std::tuple{++count, reason});
            }
        }
        return 0;
    case widechar_non_character:
        // -7 = The character is a non-character - we might make use of some of them for
        // internal purposes in the future (in which case we might need additional code here
        // or elsewhere) but we don't right now:
        if (!mIsLowerPane) {
            bool newCodePointToWarnAbout = !mProblemCodepoints.contains(unicode);
            if (mShowAllCodepointIssues && newCodePointToWarnAbout) {
                qWarning().nospace().noquote()
                        << "TTextEdit::getGraphemeWidth(...) WARN - trying to get width of a Unicode character which is a non-character that Mudlet is not itself using, codepoint number: U+"
                        << qsl("%1").arg(unicode, 4, 16, QLatin1Char('0')).toUtf8().constData() << ".";
            }
            if (Q_UNLIKELY(newCodePointToWarnAbout)) {
                mProblemCodepoints.insert(unicode, std::tuple{1, std::string{"Non-character"}});
            } else {
                auto [count, reason] = mProblemCodepoints.value(unicode);
                mProblemCodepoints.insert(unicode, std::tuple{++count, reason});
            }
        }
        return 0;
    case widechar_combining:
        // -2 = The character is a zero-width combiner - and should not be
        // present as the FIRST codepoint in a grapheme so this indicates an
        // error somewhere - so put in the replacement character
        if (!mIsLowerPane) {
            bool newCodePointToWarnAbout = !mProblemCodepoints.contains(unicode);
            if (mShowAllCodepointIssues && newCodePointToWarnAbout) {
                qWarning().nospace().noquote() << "TTextEdit::getGraphemeWidth(...) WARN - trying to get width of a Unicode character which is a zero width combiner, codepoint number: U+"
                                               << qsl("%1").arg(unicode, 4, 16, QLatin1Char('0')).toUtf8().constData() << ".";
            }
            if (Q_UNLIKELY(newCodePointToWarnAbout)) {
                mProblemCodepoints.insert(unicode, std::tuple{1, std::string{"Zero Width Combiner"}});
            } else {
                auto [count, reason] = mProblemCodepoints.value(unicode);
                mProblemCodepoints.insert(unicode, std::tuple{++count, reason});
            }
        }
        return 0;
    case widechar_private_use:
        // -4 = The character is for private use - we cannot know for certain
        // what width to used - let's assume 1 for the moment:
        if (!mIsLowerPane) {
            bool newCodePointToWarnAbout = !mProblemCodepoints.contains(unicode);
            if (mShowAllCodepointIssues && newCodePointToWarnAbout) {
                qDebug().nospace().noquote() << "TTextEdit::getGraphemeWidth(...) WARN - trying to get width of a Private Use Character, we cannot know how wide it is, codepoint number: U+"
                                             << qsl("%1").arg(unicode, 4, 16, QLatin1Char('0')).toUtf8().constData() << ".";
            }
            if (Q_UNLIKELY(newCodePointToWarnAbout)) {
                mProblemCodepoints.insert(unicode, std::tuple{1, std::string{"Private Use"}});
            } else {
                auto [count, reason] = mProblemCodepoints.value(unicode);
                mProblemCodepoints.insert(unicode, std::tuple{++count, reason});
            }
        }
        return 1;
    case widechar_unassigned:
        // -5 = The character is unassigned - at least for the Unicode version
        // that our widechar_wcwidth(...) was built for - assume 1:
        if (!mIsLowerPane) {
            bool newCodePointToWarnAbout = !mProblemCodepoints.contains(unicode);
            if (mShowAllCodepointIssues && newCodePointToWarnAbout) {
                qWarning().nospace().noquote() << "TTextEdit::getGraphemeWidth(...) WARN - trying to get width of a Unicode character which was not previously assigned and we do not know how wide it "
                                                  "is, codepoint number: U+"
                                               << qsl("%1").arg(unicode, 4, 16, QLatin1Char('0')).toUtf8().constData() << ".";
            }
            if (Q_UNLIKELY(newCodePointToWarnAbout)) {
                mProblemCodepoints.insert(unicode, std::tuple{1, std::string{"Unassigned"}});
            } else {
                auto [count, reason] = mProblemCodepoints.value(unicode);
                mProblemCodepoints.insert(unicode, std::tuple{++count, reason});
            }
        }
        return 1;
    }
#endif
    return graphemeInfo::withPresentation(grapheme, unicode, graphemeInfo::getWidth(unicode, mWideAmbigousWidthGlyphs));
}
QImage TTextEdit::cachedScreen()
{
    if (mScreenBuffer.isNull()) {
        return QImage();
    }
    const qsizetype bytesPerLine = mScreenBuffer.bytesPerLine();
    // Borrows the buffer's rows rather than copying them, so painting on the
    // returned image paints on the cache itself.
    QImage window(mScreenBuffer.bits() + mScreenTop * bytesPerLine, mScreenBuffer.width(), mScreenBuffer.height() / 2, bytesPerLine, mScreenBuffer.format());
    window.setDevicePixelRatio(mScreenBuffer.devicePixelRatio());
    return window;
}

// Leaves the window showing what copying the cached screen deviceRows up (or
// down, if negative) would: each row the two positions share is kept and the
// rows scrolled into view are left for the caller to redraw.
void TTextEdit::slideScreenWindow(const int deviceRows)
{
    const int windowHeight = mScreenBuffer.height() / 2;
    const int slidTop = mScreenTop + deviceRows;
    if (slidTop >= 0 && slidTop + windowHeight <= mScreenBuffer.height()) {
        mScreenTop = slidTop;
        return;
    }
    // Restart from the far end, so that scrolling on in the same direction has
    // the whole buffer to slide over before the next copy.
    const int newTop = deviceRows > 0 ? 0 : mScreenBuffer.height() - windowHeight;
    const int firstKeptRow = std::max(0, -deviceRows);
    const int keptRows = windowHeight - std::abs(deviceRows);
    if (keptRows > 0) {
        const qsizetype bytesPerLine = mScreenBuffer.bytesPerLine();
        uchar* bits = mScreenBuffer.bits();
        std::memmove(bits + (newTop + firstKeptRow) * bytesPerLine, bits + (mScreenTop + firstKeptRow + deviceRows) * bytesPerLine, keptRows * bytesPerLine);
    }
    mScreenTop = newTop;
}

// Whether the widgets behind the text area show only this solid color, so it
// can paint every pixel itself and spare Qt repainting them on every frame.
bool TTextEdit::backgroundIsOpaque() const
{
    return mpConsole->getType() == TConsole::MainConsole && !mpConsole->mBgImageMode && mpConsole->getConsoleBgColor().alpha() == 255;
}

void TTextEdit::drawForeground(QPainter& painter, const QRect& r)
{
    mHasBlinkingContent = false;
    bool reusedCachedScreenContent = false;
    // Qt has already decided whether to paint what lies beneath this frame, so
    // the attribute rather than the current colors says which kind it must be.
    const bool opaque = testAttribute(Qt::WA_OpaquePaintEvent);
    const QColor clearColor = opaque ? QColor(mpConsole->getConsoleBgColor().rgb()) : QColor(Qt::transparent);
    // An opaque cache without an alpha channel is what lets Qt copy it out
    // instead of blending it, whichever of the two formats the window uses.
    const QImage::Format cacheFormat = opaque ? QImage::Format_RGB32 : QImage::Format_ARGB32_Premultiplied;
    const bool cacheRetired = (clearColor != mCacheClearColor);
    if (cacheRetired) {
        mCacheClearColor = clearColor;
        mCachedScreenSize = QSize();
    }

    qreal dpr = devicePixelRatioF();
    // One spare row below the last character cell, so that ink which overflows
    // the bottom cell - descenders and underscores do at many font sizes - has
    // somewhere to go instead of being cut off by the edge of the cached screen.
    const int pixmapHeight = (mScreenHeight + 1) * mFontHeight;
    const QSize surfaceSize = smallestEnclosingSurfaceSize(mScreenWidth, mFontWidth, pixmapHeight, dpr);
    int y_top = r.top() / mFontHeight;
    int y_bottom = r.bottom() / mFontHeight;

    int lineOffset = imageTopLine();
    int from = 0;
    // A trim renumbers every line, so a full buffer taking in exactly as many
    // lines as it dropped keeps the same offset while its text moves up.
    const qint64 linesTrimmed = mpBuffer->linesTrimmedTotal();
    const qint64 lastRenderedOffset = mLastRenderedOffset - (linesTrimmed - mLinesTrimmedAtRender);
    followTrimsWithDirtyLines();

    // A scroll moves every row, and a retired cache has no row worth keeping, so
    // the region handed to us is then a floor and not a ceiling: taken as a
    // ceiling it redraws only the rows named in it and leaves the rest stale.
    const bool scrolledSinceLastPaint = (lineOffset != lastRenderedOffset);
    if (scrolledSinceLastPaint || cacheRetired) {
        y_bottom = mScreenHeight;
    }

    if (lineOffset == 0) {
        mScrollVector = 0;
    } else {
        if (mLastRenderedOffset) {
            // A pane left hidden can fall more trims behind than an int holds
            mScrollVector = static_cast<int>(std::min<qint64>(lineOffset - lastRenderedOffset, std::numeric_limits<int>::max()));
        } else {
            mScrollVector = y_bottom + lineOffset;
        }
    }

    bool noScroll = false;
    bool noCopy = false;
    if (abs(mScrollVector) > mScreenHeight || mForceUpdate || lineOffset < 10) {
        mScrollVector = 0;
        noScroll = true;
    }
    if (!scrolledSinceLastPaint && (r.height() < rect().height()) && (lineOffset > 0) && (mCachedScreenSize.width() >= surfaceSize.width()) && (mCachedScreenSize.height() >= surfaceSize.height())) {
        reusedCachedScreenContent = true;
        from = y_top;
        noScroll = true;
        if (mForceUpdate || mMouseTracking) {
            y_bottom = mScreenHeight;
            mScrollVector = 0;
        } else if (mDirtyFirstLine < 0) {
            // A purely cosmetic repaint - hover, selection - which must not
            // overwrite the cached screen with its transient state. A pending
            // in-place change is the opposite: it HAS to reach the cache, or
            // the next paint would seed from stale ink and lose it.
            noCopy = true;
        }
    }
    const int scrolledRows = qAbs(mScrollVector);
    // Device rows the cached screen moves up (down if negative). A fractional
    // scale can land this on half a device row, which rounds toward negative:
    // that is where Qt places an image drawn at the same scaled offset.
    int scrollShift = 0;
    if (!noScroll && !mForceUpdate && scrolledRows <= mScreenHeight) {
        if (scrolledRows * mFontHeight < mCachedScreenSize.height() && mScreenWidth * mFontWidth <= mCachedScreenSize.width() && (mScreenHeight - scrolledRows) * mFontHeight > 0
            && (mScreenHeight - scrolledRows) * mFontHeight <= mCachedScreenSize.height()) {
            scrollShift = qCeil(mScrollVector * mFontHeight * dpr - 0.5);
            reusedCachedScreenContent = true;
            if (mScrollVector >= 0) {
                from = mScreenHeight - mScrollVector - 1;
            } else {
                from = 0;
                y_bottom = scrolledRows;
            }
        }
    }

    // Building a pane-sized buffer costs the same whether one line changed or
    // all of them did, so it is only done when there is no buffer to reuse -
    // the pane changed size or resolution, or nothing has been painted yet.
    bool screenIsBlank = false;
    if (mScreenBuffer.format() != cacheFormat || mScreenBuffer.width() != surfaceSize.width() || mScreenBuffer.height() != 2 * surfaceSize.height()
        || !qFuzzyCompare(mScreenBuffer.devicePixelRatio(), dpr)) {
        QImage resized(surfaceSize.width(), 2 * surfaceSize.height(), cacheFormat);
        resized.setDevicePixelRatio(dpr);
        resized.fill(clearColor);
        if (reusedCachedScreenContent) {
            QPainter carry(&resized);
            carry.setCompositionMode(QPainter::CompositionMode_Source);
            carry.drawImage(QPointF(0, 0), cachedScreen());
            // Only the part that fits the new size came across
            mCachedScreenSize = mCachedScreenSize.boundedTo(surfaceSize);
        } else {
            screenIsBlank = true;
        }
        mScreenBuffer = std::move(resized);
        mScreenTop = 0;
    }
    if (scrollShift) {
        slideScreenWindow(scrollShift);
    }

    QImage screen = cachedScreen();
    // Nothing is reused, so whatever the window holds is the previous frame's
    // ink - including the sliver past the last cell, which no band fill reaches.
    if (!reusedCachedScreenContent && !screenIsBlank) {
        screen.fill(clearColor);
        screenIsBlank = true;
    }
    QImage* target = &screen;
    if (noCopy) {
        if (mRenderBuffer.format() != cacheFormat || mRenderBuffer.size() != surfaceSize || !qFuzzyCompare(mRenderBuffer.devicePixelRatio(), dpr)) {
            mRenderBuffer = QImage(surfaceSize, cacheFormat);
            mRenderBuffer.setDevicePixelRatio(dpr);
            mRenderBuffer.fill(clearColor);
        }
        // The widget clips this paint to r and everything drawn here composites
        // pixel by pixel, so rows outside r cannot reach the screen and need not
        // be copied. A device row of slack each side covers a fractional scale
        // rounding the clip outwards.
        const int firstRow = std::clamp(qFloor(r.top() * dpr) - 1, 0, surfaceSize.height());
        const int endRow = std::clamp(qCeil((r.bottom() + 1) * dpr) + 1, firstRow, surfaceSize.height());
        const qsizetype bytesPerLine = mRenderBuffer.bytesPerLine();
        std::memcpy(mRenderBuffer.bits() + firstRow * bytesPerLine, screen.constBits() + firstRow * bytesPerLine, (endRow - firstRow) * bytesPerLine);
        target = &mRenderBuffer;
    }

    QPainter p(target);
    // Setting the font here isn't academic as the text IS drawn with THIS painter (p)
    p.setFont(painter.font());
    mpConsole->mpGlyphCache->setFont(p.font(), *p.device());

    const int lastRow = mScreenHeight - 1;
    int drawFrom = qMax(0, from);
    // One row past the dirty region: the last dirty row's ink can spill into the
    // row below, which would otherwise be left showing the ink of whatever used
    // to be on that last row.
    int drawTo = qMin(y_bottom + 1, lastRow);
    // Rows carrying text that changed where it stands. The cache still holds
    // their old ink, so they join the band whatever the scroll shortcut decided
    // - which is what makes recolouring a line cost a line instead of a screen.
    if (mDirtyFirstLine >= 0) {
        const int dirtyTop = std::max(0, mDirtyFirstLine - lineOffset);
        const int dirtyBottom = std::min(lastRow, mDirtyLastLine - lineOffset);
        if (dirtyBottom >= dirtyTop) {
            drawFrom = std::min(drawFrom, dirtyTop);
            drawTo = std::max(drawTo, dirtyBottom);
        }
    }
    const bool bottomRowIsRepainted = drawTo == lastRow;

    //delete non used characters.
    //needed for horizontal scrolling because there sometimes characters didn't get cleared
    int clearHeight = (drawTo + 1 - drawFrom) * mFontHeight;
    if (bottomRowIsRepainted) {
        clearHeight += mFontHeight;
    }
    const QRect deleteRect(0, drawFrom * mFontHeight, mScreenWidth * mFontWidth, clearHeight);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    // A blank screen already holds the clear color, so filling it again would
    // only go over every pixel a second time.
    if (!screenIsBlank) {
        p.fillRect(deleteRect, clearColor);
    }
    // Scrolling shifts the cached screen by whole cells, which drops a complete
    // line of text into the spare row. Nothing but the bottom line's overflow
    // belongs there, so rebuild it from scratch whenever it is not already part
    // of the band above.
    QRect spareRowRect;
    if (!bottomRowIsRepainted) {
        spareRowRect = QRect(0, mScreenHeight * mFontHeight, mScreenWidth * mFontWidth, mFontHeight);
        if (!screenIsBlank) {
            p.fillRect(spareRowRect, clearColor);
        }
    }

    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    const TChar timeStampStyle = timeStampCharStyle();

    // The line above the cleared band keeps its cell but loses whatever it had
    // spilled into the band, so put its glyphs back clipped to the band. Drawing
    // the whole line again would paint it on top of itself and thicken its
    // antialiasing.
    mOverflowLineLayout.clear();
    if (drawFrom > 0 && hasBufferLine(drawFrom - 1 + lineOffset)) {
        layoutLine(drawFrom - 1 + lineOffset, drawFrom - 1, timeStampStyle, mOverflowLineLayout);
    }

    // A top line drawn only as the neighbour of dirty ones has not changed, and
    // the cached rows above already hold its ink: drawing that again thickens it.
    const bool topLineUnchanged = !scrollShift && !mMouseTracking && mDirtyFirstLine >= 0 && drawFrom + lineOffset < mDirtyFirstLine;
    if (topLineUnchanged && drawFrom > 0) {
        p.setClipRect(QRect(0, deleteRect.top(), mScreenWidth * mFontWidth, pixmapHeight - deleteRect.top()));
    }
    // Each line's backgrounds go down before the previous line's glyphs, so that
    // no background fill can wipe out ink which overflowed out of its cell.
    mPreviousLineLayout.clear();
    bool lineAboveRestored = false;
    // Glyphs can reach down past the line below their own, into cells whose
    // backgrounds go down after them, so those cells must still be filled.
    int inkBottom = std::numeric_limits<int>::min();
    for (int i = drawFrom; i <= drawTo; ++i) {
        if (!hasBufferLine(i + lineOffset)) {
            break;
        }
        layoutLine(i + lineOffset, i, timeStampStyle, mCurrentLineLayout, &mScreenOffset);
        QRect stillClear = deleteRect;
        stillClear.setTop(std::max(deleteRect.top(), inkBottom));
        paintBackgrounds(p, mCurrentLineLayout, stillClear, clearColor);
        if (!lineAboveRestored) {
            inkBottom = std::max(inkBottom, paintForegrounds(p, *mpConsole->mpGlyphCache, mOverflowLineLayout, deleteRect));
            lineAboveRestored = true;
        }
        inkBottom = std::max(inkBottom, paintForegrounds(p, *mpConsole->mpGlyphCache, mPreviousLineLayout));
        mPreviousLineLayout.swap(mCurrentLineLayout);
    }
    if (!lineAboveRestored) {
        paintForegrounds(p, *mpConsole->mpGlyphCache, mOverflowLineLayout, deleteRect);
    }
    // Anything below the band is cached content that already holds this line's
    // overflow, so clip it away rather than compositing the same ink twice.
    const QRect bandRect(0, drawFrom * mFontHeight, mScreenWidth * mFontWidth, (drawTo + 1 - drawFrom) * mFontHeight);
    paintForegrounds(p, *mpConsole->mpGlyphCache, mPreviousLineLayout, bottomRowIsRepainted ? QRect() : bandRect);
    p.setClipping(false);
    // Likewise the line below the band loses whatever ink it reached up into it,
    // in the row past the dirty ones that only the cached screen keeps
    if (reusedCachedScreenContent && !noCopy && !bottomRowIsRepainted && hasBufferLine(drawTo + 1 + lineOffset)) {
        layoutLine(drawTo + 1 + lineOffset, drawTo + 1, timeStampStyle, mOverflowLineLayout);
        paintForegrounds(p, *mpConsole->mpGlyphCache, mOverflowLineLayout, bandRect);
    }

    if (!spareRowRect.isNull() && hasBufferLine(lastRow + lineOffset)) {
        layoutLine(lastRow + lineOffset, lastRow, timeStampStyle, mOverflowLineLayout);
        paintForegrounds(p, *mpConsole->mpGlyphCache, mOverflowLineLayout, spareRowRect);
    }
    // The layouts borrow TChar pointers and text from the buffer, so do not
    // keep them past the paint they were built for.
    mPreviousLineLayout.clear();
    mCurrentLineLayout.clear();
    mOverflowLineLayout.clear();
    mLaidOutTimeStamps.clear();

    calculateHMaxRange();
    if (Q_UNLIKELY(mpConsole->mHScrollBarEnabled && mpConsole->mpHScrollBar)) {
        updateHorizontalScrollBar();
    }
    p.end();
    painter.setBackgroundMode(Qt::BGMode::TransparentMode);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.drawImage(QPointF(0, 0), *target);
    if (opaque) {
        // Past the last whole cell, where the cached screen does not reach
        const QSizeF cachedArea = QSizeF(surfaceSize) / dpr;
        if (width() > cachedArea.width()) {
            painter.fillRect(QRectF(cachedArea.width(), 0, width() - cachedArea.width(), height()), clearColor);
        }
        if (height() > cachedArea.height()) {
            painter.fillRect(QRectF(0, cachedArea.height(), cachedArea.width(), height() - cachedArea.height()), clearColor);
        }
    }
    if (!noCopy) {
        mCachedScreenSize = surfaceSize;
    }
    mScrollVector = 0;
    mLastRenderedOffset = lineOffset;
    mLinesTrimmedAtRender = linesTrimmed;
    mForceUpdate = false;
    if (!noCopy) {
        // noCopy left the cache untouched, so the change has not been preserved
        // anywhere yet and the range has to stay pending for the next paint.
        mDirtyFirstLine = -1;
        mDirtyLastLine = -1;
    }

    const bool shouldBeRegistered = shouldRegisterBlinkClient(mEnableBlinkText, mHasBlinkingContent, mIsBlinkClientRegistered, reusedCachedScreenContent);
    if (auto* pMudlet = mudlet::self()) {
        if (shouldBeRegistered && !mIsBlinkClientRegistered) {
            pMudlet->registerBlinkClient();
            mIsBlinkClientRegistered = true;
        } else if (!shouldBeRegistered && mIsBlinkClientRegistered) {
            pMudlet->unregisterBlinkClient();
            mIsBlinkClientRegistered = false;
        }
    }
}

QSize TTextEdit::smallestEnclosingSurfaceSize(const int screenWidth, const int fontWidth, const int pixmapHeight, const qreal devicePixelRatio)
{
    return QSize(qCeil(screenWidth * fontWidth * devicePixelRatio), qCeil(pixmapHeight * devicePixelRatio));
}

bool TTextEdit::shouldRegisterBlinkClient(const bool enableBlinkText, const bool hasBlinkingContentInRedrawnRegion, const bool isBlinkClientRegistered, const bool reusedCachedScreenContent)
{
    if (!enableBlinkText) {
        return false;
    }

    if (hasBlinkingContentInRedrawnRegion) {
        return true;
    }

    // When content is rendered by reusing rows of the cached screen (scroll or
    // partial-height repaint), those rows are not re-scanned for blinking
    // characters, so mHasBlinkingContent will be false even if blinking content
    // is still visible. Preserve the blink timer in that case; the next full
    // repaint will reset mHasBlinkingContent from scratch and unregister the
    // timer if nothing blinking remains.
    return isBlinkClientRegistered && reusedCachedScreenContent;
}

// For a frame with no rows to draw, which Qt may already have told that
// nothing beneath it shows.
void TTextEdit::paintNothing(const QRect& r)
{
    if (!testAttribute(Qt::WA_OpaquePaintEvent)) {
        return;
    }
    QPainter painter(this);
    painter.fillRect(r, QColor(mpConsole->getConsoleBgColor().rgb()));
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    // The solid fill must give way to whatever now shows through beneath it
    update();
}

// Nothing re-measures a pane that a move or a growing window shows more of, so this guesses generously, but no wider
// than the pane, as the cached screen is built this wide; a sliver still shows part of a column, and the main console keeps updateScreenView()'s 40.
int TTextEdit::fallbackScreenWidth() const
{
    const int narrowest = mpConsole->getType() == TConsole::MainConsole ? 40 : 1;
    return std::clamp(drawnColumnCount(), narrowest, 100);
}

void TTextEdit::paintEvent(QPaintEvent* e)
{
    mSincePaint.restart();
    mLinesAddedAtPaint = mpBuffer->linesAddedTotal();
    mWholePaneRequested = false;
    if (!mPendingPaintRegion.isEmpty()) {
        // Whatever this paint covers is current now, so a deferred repaint of it
        // would be redundant. Only the remainder - if a partial expose left one -
        // and a pending scrollbar update still need the pacer.
        mPendingPaintRegion -= e->region();
        if (mPendingPaintRegion.isEmpty() && !mScrollBarUpdatePending) {
            mpPaintPacer->stop();
        }
    }
    const QRect& rect = e->rect();

    if (mFontWidth <= 0 || mFontHeight <= 0) {
        paintNothing(rect);
        return;
    }

    if (mScreenHeight <= 0 || mScreenWidth <= 0) {
        mScreenHeight = height() / mFontHeight;
        mScreenWidth = fallbackScreenWidth();
        if (mScreenHeight <= 0) {
            paintNothing(rect);
            return;
        }
        if (mpConsole->getType() == TConsole::MainConsole && !mIsLowerPane) {
            mpHost->setScreenDimensions(mScreenWidth, mScreenHeight);
        }
    }

    QPainter painter(this);
    if (!painter.isActive()) {
        return;
    }
    painter.setFont(font());
    drawForeground(painter, rect);
    painter.end();

    // Takes effect from the next frame, as this one's background was settled
    // before it was asked to paint.
    const bool opaque = backgroundIsOpaque();
    if (testAttribute(Qt::WA_OpaquePaintEvent) != opaque) {
        setAttribute(Qt::WA_OpaquePaintEvent, opaque);
        update();
    }
}

// highlights the currently selected text.
// mpA represents the first (zero-based) line/row (y) and position/column
// (x) that IS to be selected, mpB represents the last (zero-based) line and
// column that IS to be selected regardless of the way the user is selecting
// (top-down, bottom-up, left-right, right-left) - which means that in the
// traditional 'for' loop construct where the test is a '<' based one, the test
// limit is mpB.y() + 1 for the row and mpB.x() + 1 for the column:
void TTextEdit::highlightSelection()
{
    if (mpConsole->getType() & (TConsole::MainConsole | TConsole::SubConsole | TConsole::UserWindow)) {
        if (auto pMainConsole = mpHost->mainConsoleView()) {
            pMainConsole->mpLastSelectedPane = this;
        }
    }
    QRegion newRegion;

    int lineDelta = abs(mPA.y() - mPB.y()) - 1;
    if (lineDelta > 0) {
        QRect rectFirstLine(mPA.x() * mFontWidth, (mPA.y() - imageTopLine()) * mFontHeight, mScreenWidth * mFontWidth, mFontHeight);
        newRegion += rectFirstLine;

        QRect rectMiddlePart(0, (mPA.y() + 1 - imageTopLine()) * mFontHeight, mScreenWidth * mFontWidth, lineDelta * mFontHeight);
        newRegion += rectMiddlePart;

        QRect rectLastLine(0, (mPB.y() - imageTopLine()) * mFontHeight, mPB.x() * mFontWidth, mFontHeight);
        newRegion += rectLastLine;
    }

    if (lineDelta == 0) {
        QRect rectFirstLine(mPA.x() * mFontWidth, (mPA.y() - imageTopLine()) * mFontHeight, mScreenWidth * mFontWidth, mFontHeight);
        newRegion += rectFirstLine;

        QRect rectLastLine(0, (mPB.y() - imageTopLine()) * mFontHeight, mPB.x() * mFontWidth, mFontHeight);
        newRegion += rectLastLine;
    }

    if (lineDelta < 0) {
        QRect rectFirstLine(mPA.x() * mFontWidth, (mPA.y() - imageTopLine()) * mFontHeight, std::max(mPB.x() - mPA.x(), 1) * mFontWidth, mFontHeight);
        newRegion += rectFirstLine;
    }

    QRect _r = mSelectedRegion.boundingRect();
    if (lineDelta < 0) {
        _r.setWidth(mScreenWidth * mFontWidth);
    }
    update(_r);

    mSelectedRegion = mSelectedRegion.subtracted(newRegion);

    for (int y = std::max(0, mPA.y()), endY = std::min((mPB.y() + 1), static_cast<int>(mpBuffer->buffer.size())); y < endY; ++y) {
        TLineFormat& line = mpBuffer->buffer.at(y);
        const int lineSize = static_cast<int>(line.size());
        const int startX = (y == mPA.y()) ? std::clamp(mPA.x(), 0, lineSize) : 0;
        const int endX = (y == mPB.y()) ? std::min(mPB.x() + 1, lineSize) : lineSize;
        if (startX < endX) {
            line.select(startX, endX);
        }
    }

    update(mSelectedRegion.boundingRect());
    update(newRegion);
    mSelectedRegion = newRegion;

    QClipboard* clipboard = QApplication::clipboard();
    if (clipboard->supportsSelection()) {
        // X11 has a second clipboard that's updated on any selection
        clipboard->setText(getSelectedText(QChar::LineFeed), QClipboard::Selection);
    }

    if (QAccessible::isActive()) {
        const auto [startOffset, endOffset] = accessibleSelection();
        QAccessibleTextSelectionEvent event(this, startOffset, endOffset);
        QAccessible::updateAccessibility(&event);
    }
}

void TTextEdit::unHighlight()
{
    for (int yIndex = mPA.y(), total = mPB.y(); yIndex <= total; ++yIndex) {
        if (yIndex >= static_cast<int>(mpBuffer->buffer.size()) || yIndex < 0) {
            // Abort if we are considering a line not in the buffer:
            break;
        }

        mpBuffer->buffer.at(yIndex).deselect();
    }
    mPBTakingNewline = QPoint(-1, -1);
    if (QAccessible::isActive()) {
        QAccessibleTextSelectionEvent event(this, -1, -1);
        QAccessible::updateAccessibility(&event);
    }
}

// ensure that mPA is top-left and mPB is bottom-right
void TTextEdit::normaliseSelection()
{
    if (mDragStart.y() < mDragSelectionEnd.y() || ((mDragStart.y() == mDragSelectionEnd.y()) && (mDragStart.x() < mDragSelectionEnd.x()))) {
        mPA = mDragStart;
        mPB = mDragSelectionEnd;
    } else {
        mPA = mDragSelectionEnd;
        mPB = mDragStart;
    }
}

void TTextEdit::expandSelectionToWords()
{
    int yind = mPA.y();
    int xind = mPA.x();

    // Check if yind is within the valid range of lineBuffer
    if (yind >= 0 && yind < static_cast<int>(mpBuffer->lineBuffer.size())) {
        for (; xind >= 0; --xind) {
            // Ensure xind is within the valid range for the current line
            if (xind >= static_cast<int>(mpBuffer->lineBuffer.at(yind).size())) {
                break; // xind is out of bounds, break the loop
            }
            const QChar currentChar = mpBuffer->lineBuffer.at(yind).at(xind);
            if (currentChar == QChar::Space || mpHost->mDoubleClickIgnore.contains(currentChar)) {
                break;
            }
        }
    }
    mPA.setX(xind + 1);

    yind = mPB.y();
    xind = mPB.x();

    // Repeat the check for yind and xind for the second part
    if (yind >= 0 && yind < static_cast<int>(mpBuffer->lineBuffer.size())) {
        for (; xind < static_cast<int>(mpBuffer->lineBuffer.at(yind).size()); ++xind) {
            const QChar currentChar = mpBuffer->lineBuffer.at(yind).at(xind);
            if (currentChar == QChar::Space || mpHost->mDoubleClickIgnore.contains(currentChar)) {
                break;
            }
        }
    }
    mPB.setX(xind - 1);
}


void TTextEdit::expandSelectionToLine(int y)
{
    if (!(y < mpBuffer->lineBuffer.size())) {
        return;
    }
    unHighlight();
    mDragStart.setX(0);
    mDragStart.setY(y);
    mDragSelectionEnd.setX(mpBuffer->buffer[y].size());
    mDragSelectionEnd.setY(y);
    normaliseSelection();
    highlightSelection();
    mMouseTracking = true;
}


void TTextEdit::mouseMoveEvent(QMouseEvent* event)
{
    if (mFontWidth == 0 || mFontHeight == 0) {
        return;
    }

    bool isOutOfbounds = false;
    auto eventPos = event->position().toPoint();
    int lineIndex = std::max(0, (eventPos.y() / mFontHeight) + imageTopLine());
    int tCharIndex = convertMouseXToBufferX(eventPos.x(), lineIndex, &isOutOfbounds);

    updateTextCursor(event, lineIndex, tCharIndex, isOutOfbounds);

    if (!mMouseTracking) {
        return;
    }

    // The lower pane never scrolls: a repeat there would only scroll the upper pane, and at the bottom edge close the split mid-drag
    if (!mIsLowerPane && (eventPos.y() < 10 || eventPos.y() >= height() - 10)) {
        mDragScrollPos = event->position();
        if (!mpDragScrollTimer->isActive()) {
            mpDragScrollTimer->start();
        }
    } else {
        mpDragScrollTimer->stop();
    }

    if (eventPos.y() < 10) {
        mpConsole->scrollUp(3);
    }
    if (eventPos.y() >= height() - 10) {
        mpConsole->scrollDown(3);
    }

    if (eventPos.x() < 10) {
        scrollH(std::max(0, mCursorX - 2));
    }
    if (eventPos.x() >= width() - 10) {
        scrollH(std::min(mMaxHRange, mCursorX + 2));
    }

    if (lineIndex > static_cast<int>(mpBuffer->size() - 1)) {
        return;
    }

    // A script can clear or delete lines while the button is held, taking the line the drag started on
    if (mDragStart.y() >= static_cast<int>(mpBuffer->buffer.size())) {
        mMouseTracking = false;
        return;
    }

    QPoint cursorLocation(tCharIndex, lineIndex);

    // A plain left-drag must not register a selection until the pointer has
    // actually moved to a different character cell than where the button went
    // down. Without this, the sub-pixel jitter of an ordinary focus-gaining
    // click produces a one-character selection that then hijacks Ctrl+C away
    // from the command line (see #3922). Only the very first move off the press
    // cell is suppressed (mDragSelectionEnd still equals mDragStart): once a
    // drag has genuinely started we keep processing even when the pointer comes
    // back to the origin cell, so the selection collapses down again instead of
    // freezing at its last extent. Multi-click (word/line) and Ctrl selections
    // establish their selection in mousePressEvent and so are left untouched here.
    if (!mCtrlSelecting && mMouseTrackLevel < 2 && cursorLocation == mDragStart && mDragSelectionEnd == mDragStart) {
        return;
    }

    if ((mDragSelectionEnd.y() < cursorLocation.y() || (mDragSelectionEnd.y() == cursorLocation.y() && mDragSelectionEnd.x() < cursorLocation.x()))) {
        mPA = mDragSelectionEnd;
        mPB = cursorLocation;
    } else {
        mPA = cursorLocation;
        mPB = mDragSelectionEnd;
    }

    for (int yIndex = mPA.y(), total = mPB.y(); yIndex <= total; ++yIndex) {
        if (yIndex >= static_cast<int>(mpBuffer->buffer.size()) || yIndex < 0) {
            // Abort if we are considering a line not in the buffer:
            break;
        }

        mpBuffer->buffer.at(yIndex).deselect();
    }

    const bool anchorFirst = mDragStart.y() < cursorLocation.y() || (mDragStart.y() == cursorLocation.y() && mDragStart.x() < cursorLocation.x());
    if (anchorFirst) {
        mPA = mDragStart;
        mPB = cursorLocation;
    } else {
        mPA = cursorLocation;
        mPB = mDragStart;
    }
    // Both ends sit on the first code unit of a character, but mPB is the last one selected, so it takes the rest of its character
    if (!mCtrlSelecting && mMouseTrackLevel < 2 && mPB.y() >= 0 && mPB.y() < static_cast<int>(mpBuffer->lineBuffer.size())) {
        const QString& endLine = mpBuffer->lineBuffer.at(mPB.y());
        if (mPB.x() >= 0 && mPB.x() < static_cast<int>(endLine.size())) {
            QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, endLine);
            graphemes.setPosition(mPB.x());
            const int nextCharacter = static_cast<int>(graphemes.toNextBoundary());
            if (nextCharacter > mPB.x() + 1) {
                mPB.setX(nextCharacter - 1);
            }
        }
    }
    if (mMouseTrackLevel == 2) {
        expandSelectionToWords();
        // Anchored on a separator, the selection starts at the nearest word, past any separators beside it
        QPoint& anchoredEnd = anchorFirst ? mPA : mPB;
        const QString& anchoredLine = mpBuffer->lineBuffer.at(anchoredEnd.y());
        const int step = anchorFirst ? 1 : -1;
        while (anchoredEnd.x() >= 0 && anchoredEnd.x() < static_cast<int>(anchoredLine.size())
               && (anchoredLine.at(anchoredEnd.x()) == QChar::Space || mpHost->mDoubleClickIgnore.contains(anchoredLine.at(anchoredEnd.x())))) {
            anchoredEnd.rx() += step;
        }
    }
    if (mCtrlSelecting || mMouseTrackLevel == 3) {
        mPA.setX(0);
        mPB.setX(mpBuffer->buffer.at(mPB.y()).size());
    }

    highlightSelection();
    mDragSelectionEnd = cursorLocation;
    forceUpdate();
}

void TTextEdit::updateTextCursor(const QMouseEvent* event, int lineIndex, int tCharIndex, bool isOutOfbounds)
{
    const int lineCount = static_cast<int>(mpBuffer->buffer.size());
    const int charCount = lineIndex < lineCount ? static_cast<int>(mpBuffer->buffer.at(lineIndex).size()) : 0;
    if (lineIndex < lineCount && tCharIndex < charCount && mpBuffer->buffer.at(lineIndex).at(tCharIndex).linkIndex() && !isOutOfbounds) {
        int linkIndex = mpBuffer->buffer.at(lineIndex).at(tCharIndex).linkIndex();

        setCursor(mpBuffer->linkIsNote(linkIndex) ? Qt::IBeamCursor : Qt::PointingHandCursor);
        // The server chooses this text and QToolTip renders anything
        // Qt::mightBeRichText() accepts as HTML, so escape it and wrap it
        // in an explicit document rather than letting that guess decide
        // whether the markup is live. white-space:pre keeps the line
        // breaks the plain-text path used to give.
        // An empty string is how QToolTip is told to hide, so it has to
        // stay empty rather than becoming an empty document.
        const QString tooltipText = mpBuffer->mLinkStore.tooltip(linkIndex);
        const QString tooltipMarkup = tooltipText.isEmpty() ? QString() : qsl("<html><body style='white-space:pre'>%1</body></html>").arg(tooltipText.toHtmlEscaped());
        QToolTip::showText(event->globalPosition().toPoint(), tooltipMarkup);

        // Update hover state for CSS pseudo-class support
        // Don't set hover state for disabled links - they should stay disabled
        // Also don't set hover if this link was just clicked - wait for mouse to leave first
        if (mpBuffer->getHoveredLink() != linkIndex) {
            auto currentState = mpBuffer->getLinkState(linkIndex);
            if (currentState != Mudlet::HyperlinkStyling::StateDisabled && linkIndex != mpBuffer->getLastClickedLinkIndex()) {
                mpBuffer->setHoveredLink(linkIndex);
                forceUpdate(); // Trigger re-render with new hover state
            }
        }
    } else {
        setCursor(Qt::IBeamCursor);
        QToolTip::hideText();

        // Clear hover state if we're not over a link
        if (mpBuffer->getHoveredLink() != 0) {
            mpBuffer->setHoveredLink(0);
            forceUpdate(); // Trigger re-render
        }

        // Clear last clicked link when mouse leaves - allows hover to work again
        if (mpBuffer->getLastClickedLinkIndex() != 0) {
            mpBuffer->clearLastClickedLinkIndex();
        }
    }
}

// No move event reaches the pane once the pointer is outside it, so without
// this a link left by moving off the pane keeps its hover style
void TTextEdit::leaveEvent(QEvent* event)
{
    if (mpBuffer->getHoveredLink() != 0) {
        mpBuffer->setHoveredLink(0);
        forceUpdate();
        // The panes share the buffer, so the other one may be drawing the link too
        if (mIsLowerPane) {
            mpConsole->mUpperPane->forceUpdate();
        } else if (!mIsTailMode) {
            mpConsole->mLowerPane->forceUpdate();
        }
    }
    mpBuffer->clearLastClickedLinkIndex();
    QWidget::leaveEvent(event);
}

// Returns the index into the relevant TBuffer::lineBuffer of the FIRST QChar
// of the grapheme under the mouse - it ALSO returns zero (which will probably
// NOT be a valid index) if there is no valid index to return.
// If a pointer to a boolean is provided as a third argument then it will
// be set to true if the mouse is positioned over a visible time stamp
// and left unchanged otherwise.
int TTextEdit::convertMouseXToBufferX(const int mouseX, const int lineNumber, bool* isOutOfbounds, bool* isOverTimeStamp) const
{
    if (lineNumber >= 0 && lineNumber < mpBuffer->lineBuffer.size()) {
        // Line number is (should be) within range of lines in the
        // TBuffer::lineBuffer - might need to check that this still works after
        // that buffer has reached the limit when it starts to have the
        // beginning lines deleted!

        // offset will only have a value for errorwindows if they use the horizontal scrollbar (for now)
        int offset = mCursorX * mFontWidth;
        // Count of "normal" width equivalent characters - we will multiply that
        // by the average character width to determine whether the mouse is over
        // a particular grapheme:
        int column = 0;
        // These are the calculated horizontal limits in pixels from the left
        // for the current grapheme being considered in the line:
        int leftX = 0;
        int rightX = 0;
        QString lineText = mpBuffer->lineBuffer.at(lineNumber);
        // QStringList debugText;
        QTextBoundaryFinder boundaryFinder(QTextBoundaryFinder::Grapheme, lineText);
        int indexOfLastChar = 0;
        for (int indexOfChar = 0, total = lineText.size(); indexOfChar < total;) {
            int nextBoundary = boundaryFinder.toNextBoundary();
            // Width in "normal" width characters equivalent of this grapheme:
            int charWidth = 0;
            // This could contain a surrogate pair (i.e. pair of QChars) and/or
            // include suffixed combining diacritical marks (additional QChars):
            const QStringView grapheme = QStringView(lineText).mid(indexOfChar, nextBoundary - indexOfChar);
            const uint unicode = graphemeInfo::getBaseCharacter(grapheme);
            if (unicode == '\t') {
                charWidth = mTabStopwidth - (column % mTabStopwidth);
            } else {
                auto reportedWidth = getGraphemeWidth(unicode, grapheme);
                // The paint code is set to use a replacement character for a
                // zero return value - so handle the space that will need)
                charWidth = (reportedWidth ? reportedWidth : 1);
            }
            column += charWidth;

            // Do an additional check if we need to establish whether we are
            // over just the timestamp part of the line:
            if (Q_UNLIKELY(isOverTimeStamp && mpConsole->showTimeStamps() && indexOfChar == 0)) {
                if ((mouseX + offset) < (TBuffer::smTimeStampFormat.size() * mFontWidth)) {
                    // The mouse position is actually over the timestamp region
                    // to the left of the main text:
                    *isOverTimeStamp = true;
                }
            }

            leftX = rightX;
            //mCursorX relevant for horizontal scrollbars
            //Otherwise the value is always 0
            if (mpConsole->showTimeStamps()) {
                rightX = (TBuffer::smTimeStampFormat.size() + column - mCursorX) * mFontWidth;
            } else {
                rightX = (column - mCursorX) * mFontWidth;
            }

            // Format of display "[index of FIRST QChar in grapheme|leftX]grapheme[rightX|index of LAST QChar in grapheme (may be same as FIRST)]" ...
            // debugText << qsl("[%1|%2]%3[%4|%5]").arg(QString::number(indexOfChar), QString::number(leftX), grapheme, QString::number(rightX - 1), QString::number(nextBoundary - 1));
            if (leftX <= mouseX && mouseX < rightX) {
                // qDebug().nospace().noquote() << "TTextEdit::convertMouseXToBufferX(" << mouseX << ", " << lineNumber << ") INFO - returning: " << std::max(0, indexOfChar) << " reckoning cursor is over the last grapheme within the calculated limits of:\n" << debugText.join(QString());
                return std::max(0, indexOfChar);
            }
            if (nextBoundary >= 0) {
                // nextBoundary will be -1 at end of line and we do not want THAT:
                indexOfLastChar = indexOfChar;
            }
            indexOfChar = nextBoundary;
        }

        //        qDebug().nospace().noquote() << "TTextEdit::convertMouseXToBufferX(" << mouseX << ", " << lineNumber << ") INFO - falling out of bottom of for loop and returning: " << indexOfLastChar << " !";
        *isOutOfbounds = true;
        return std::max(0, indexOfLastChar);
    }

    return 0;
}

void TTextEdit::contextMenuEvent(QContextMenuEvent* event)
{
    if (!(mpConsole && mpConsole->getType() == TConsole::CentralDebugConsole)) {
        event->accept();
        return;
    }

    // mPA and mPB keep their old values after a selection is dropped, so establishSelectedText() decides
    // whether there IS one; otherwise the menu offers text no longer highlighted:
    QString selection = establishSelectedText() ? getSelectedText(QChar::Space).simplified() : QString();
    // The profile marking is added after filters run, so a selection from a line start would carry a
    // prefix no message can match:
    static const QRegularExpression profileTag(qsl("^\\[(?:[A-Z]|\\?|\\x{2731})\\]\\s*"));
    selection.remove(profileTag);

    // Not on the stack: a script can close the profile or Mudlet, and with it this window, while the menu is open
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    auto* pActionCopy = menu->addAction(tr("Copy"));
    pActionCopy->setEnabled(!selection.isEmpty());
    connect(pActionCopy, &QAction::triggered, this, &TTextEdit::slot_copySelectionToClipboard);

    if (!selection.isEmpty()) {
        //: Central Debug Console right-click action, %1 is the text the user selected
        auto* pActionFilter = menu->addAction(tr("Show only lines containing \"%1\"").arg(selection.left(40)));
        connect(pActionFilter, &QAction::triggered, this, [selection]() {
            TDebug::setTextFilter(selection, TDebug::textFilterCaseSensitivity());
            if (mudlet::smpDebugFilterBar) {
                mudlet::smpDebugFilterBar->refreshTextFilter();
            }
        });
    }

    if (!TDebug::textFilter().isEmpty()) {
        auto* pActionClearFilter = menu->addAction(tr("Stop filtering by text"));
        connect(pActionClearFilter, &QAction::triggered, this, []() {
            TDebug::setTextFilter(QString(), TDebug::textFilterCaseSensitivity());
            if (mudlet::smpDebugFilterBar) {
                mudlet::smpDebugFilterBar->refreshTextFilter();
            }
        });
    }

    menu->addSeparator();
    // The search strip is hidden until asked for, so this is how people discover it:
    //: Central Debug Console right-click action that reveals its search box
    auto* pActionFind = menu->addAction(tr("Find..."));
    pActionFind->setShortcut(QKeySequence::Find);
    connect(pActionFind, &QAction::triggered, this, [this]() {
        mpConsole->showSearchBar();
    });

    //: Central Debug Console right-click action that empties it
    connect(menu->addAction(tr("Clear console")), &QAction::triggered, this, [this]() {
        if (mudlet::smpDebugFilterBar) {
            // Goes through the toolbar so its "N messages held" label keeps up:
            mudlet::smpDebugFilterBar->slot_clear();
        } else {
            mpConsole->clear();
            TDebug::discardPausedMessages();
        }
    });

    menu->popup(event->globalPos());
    event->accept();
}

void TTextEdit::slot_popupMenu()
{
    auto* pA = qobject_cast<QAction*>(sender());
    if (!pA) {
        return;
    }
    // index is set to be greater than zero for every possible sender():
    const int index = pA->data().toInt();
    if (index && mPopupLinkIndex > 0 && mpConsole) {
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
        // The item may open a dialog, whose keys caret mode's keyboard grab would keep for this pane
        releaseKeyboard();
#endif
        mpConsole->model().runMenuPick(mPopupLinkIndex, mPopupLinkIssue, index - 1, mPopupLinkAlreadyActivated);
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
        const bool borrowsCaretMode = mpConsole && (mpConsole->getType() & (TConsole::CentralDebugConsole | TConsole::ErrorConsole));
        if (!borrowsCaretMode && mpHost->caretEnabled() && hasFocus()) {
            grabKeyboard();
        }
#endif
    }
    mPopupLinkIndex = 0;
}

void TTextEdit::stopDragScroll()
{
    mpDragScrollTimer->stop();
    mMouseTracking = false;
}

void TTextEdit::mousePressEvent(QMouseEvent* event)
{
    // A drag in either pane whose release went elsewhere would take this press for its button still held
    if (event->button() == Qt::LeftButton) {
        mpConsole->mUpperPane->stopDragScroll();
        mpConsole->mLowerPane->stopDragScroll();
    }
    //new event to get mouse position on the parent window
    auto eventPos = event->position().toPoint();
    auto eventGlobalPos = event->globalPosition().toPoint();
    QMouseEvent newEvent(event->type(), mpConsole->parentWidget()->mapFromGlobal(eventGlobalPos), eventGlobalPos, event->button(), event->buttons(), event->modifiers());
    if (mpConsole->getType() == TConsole::SubConsole) {
        qApp->sendEvent(mpConsole->parentWidget(), &newEvent);
    }

    if (mpConsole->getType() == TConsole::MainConsole || mpConsole->getType() == TConsole::UserWindow) {
        mpConsole->raiseMudletMousePressOrReleaseEvent(&newEvent, true);
    }

    if (event->button() == Qt::LeftButton) {
        int y = (eventPos.y() / mFontHeight) + imageTopLine();
        int x = 0;
        y = std::max(y, 0);

        // Set either way: a release lost elsewhere leaves the last drag's value behind
        mCtrlSelecting = event->modifiers().testFlag(Qt::ControlModifier);

        bool isOutOfbounds = false;
        if (!mCtrlSelecting && mpConsole->showTimeStamps()) {
            bool isOverTimeStamp = false;
            x = convertMouseXToBufferX(eventPos.x(), y, &isOutOfbounds, &isOverTimeStamp);
            if (isOverTimeStamp) {
                // If we have clicked on the timestamp then emulate the effect
                // of control clicking - i.e. select the WHOLE line:
                mCtrlSelecting = true;
            }
        } else {
            x = convertMouseXToBufferX(eventPos.x(), y, &isOutOfbounds);
        }

        if (mCtrlSelecting) {
            expandSelectionToLine(y);
            event->accept();
            return;
        }

        if (y < static_cast<int>(mpBuffer->buffer.size())) {
            if (x < static_cast<int>(mpBuffer->buffer[y].size()) && !isOutOfbounds) {
                if (mpBuffer->buffer.at(y).at(x).linkIndex()) {
                    int linkIndex = mpBuffer->buffer.at(y).at(x).linkIndex();
                    QStringList command = mpBuffer->mLinkStore.getLinks(linkIndex);
                    // A note has nothing for a click to do, so the press selects text as it would anywhere else
                    if (!command.empty() && mpHost && mpConsole && !mpBuffer->linkIsNote(linkIndex)) {
                        mpBuffer->setActiveLink(linkIndex);
                        if (mpConsole->model().linkMayRun(linkIndex) != TConsoleModel::LinkFollowed::ran) {
                            forceUpdate();
                            return;
                        }

                        // Clear hover to show selection immediately; mouse move will restore it
                        mpBuffer->setHoveredLink(0);

                        // Remember this link was just clicked - suppress hover until mouse leaves
                        mpBuffer->setLastClickedLinkIndex(linkIndex);

                        forceUpdate();

                        mpConsole->model().runLink(linkIndex, 0, false);
                        if (mpBuffer->linkOpensItsMenu(linkIndex)) {
                            // The popup takes the release, which is what would have ended the active state
                            mpBuffer->setActiveLink(0);
                            showLinkMenuAt(linkIndex, event->globalPosition().toPoint(), true);
                        }
                        return;
                    }
                }
            }
        }
        // A press below the text anchors at its end, or a drag would start from the previous selection's anchor
        if (const int lineCount = mpBuffer->size(); lineCount > 0 && y >= lineCount) {
            y = lineCount - 1;
            x = convertMouseXToBufferX(std::numeric_limits<int>::max(), y, &isOutOfbounds);
        }
        unHighlight();
        // Ensure BOTH panes are updated if the lower one is showing
        if (mIsLowerPane) {
            // We wouldn't be getting to here if the lower pane was not visible:
            mpConsole->mUpperPane->forceUpdate();
            forceUpdate();
        } else if (!mIsTailMode) {
            // Not in tail mode means the lower pane is also showing (and we are the
            // upper one) - so update both:
            forceUpdate();
            mpConsole->mLowerPane->forceUpdate();
        } else {
            // We are the upper pane and the lower one is not showing
            forceUpdate();
        }
        mSelectedRegion = QRegion(0, 0, 0, 0);
        // Invalid until the first click, so an early click isn't taken as a double-click's second half:
        if (mLastClickTimer.isValid() && mLastClickTimer.durationElapsed() < 300ms) {
            mMouseTracking = true;
            mMouseTrackLevel++;
            if (mMouseTrackLevel > 3) {
                mMouseTrackLevel = 3;
            }

            if (mMouseTrackLevel == 3) {
                expandSelectionToLine(y);
                event->accept();
                return;
            }

            // Set before the returns, or a press on an empty line drags from the previous anchor
            mDragStart.setX(x);
            mDragStart.setY(y);
            mDragSelectionEnd.setX(x);
            mDragSelectionEnd.setY(y);
            if (y >= mpBuffer->lineBuffer.size()) {
                return;
            }
            if (x >= mpBuffer->lineBuffer[y].size()) {
                return;
            }

            normaliseSelection();
            if (mMouseTrackLevel == 2) {
                expandSelectionToWords();
                // On a separator the bounds cross, and the drag stays anchored to the clicked cell
                if (mPA.x() <= mPB.x()) {
                    mDragStart = mPA;
                    mDragSelectionEnd = mPB;
                }
            } else {
                mPA.setX(0);
                mPB.setX(mpBuffer->buffer.at(mPB.y()).size());
            }
            mLastClickTimer.start();
            highlightSelection();
            event->accept();
            return;
        }
        mLastClickTimer.start();
        mMouseTracking = true;
        mMouseTrackLevel = 1;
        if (y >= mpBuffer->size()) {
            return;
        }
        mDragStart.setX(x);
        mDragStart.setY(y);
        mDragSelectionEnd = mDragStart;
        event->accept();
        return;
    }


    if (event->button() == Qt::MiddleButton) {
        mpConsole->clearSplit();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void TTextEdit::slot_selectAll()
{
    mDragStart = QPoint(0, 0);
    mDragSelectionEnd = mpBuffer->getEndPos();
    // need this to convert the above to mPA and mPB:
    normaliseSelection();

    highlightSelection();
    // Ensure BOTH panes are updated if the lower one is showing
    if (mIsLowerPane) {
        // We wouldn't be getting to here if the lower pane was not visible:
        mpConsole->mUpperPane->forceUpdate();
        forceUpdate();
    } else if (!mIsTailMode) {
        // Not in tail mode means the lower pane is also showing (and we are the
        // upper one) - so update both:
        forceUpdate();
        mpConsole->mLowerPane->forceUpdate();
    } else {
        // We are the upper pane and the lower one is not showing
        forceUpdate();
    }
}

void TTextEdit::slot_searchSelectionOnline()
{
    searchSelectionOnline();
}


void TTextEdit::slot_copySelectionToClipboard()
{
    if (!establishSelectedText()) {
        return;
    }

    QString selectedText = getSelectedText(QChar::LineFeed);
    QClipboard* clipboard = QApplication::clipboard();
    clipboard->setText(selectedText);
}

void TTextEdit::slot_copySelectionToClipboardHTML()
{
    if (!establishSelectedText()) {
        return;
    }

    QString title;
    if (mpConsole->getType() == TConsole::CentralDebugConsole) {
        title = tr("Mudlet, debug console extract");
    } else if (mpConsole->getType() == TConsole::SubConsole) {
        title = tr("Mudlet, %1 mini-console extract from %2 profile").arg(mpHost->mainConsoleView()->subConsoleName(mpConsole), mpHost->getName());
    } else if (mpConsole->getType() == TConsole::UserWindow) {
        title = tr("Mudlet, %1 user window extract from %2 profile").arg(mpHost->mainConsoleView()->subConsoleName(mpConsole), mpHost->getName());
    } else {
        title = tr("Mudlet, main console extract from %1 profile").arg(mpHost->getName());
    }

    QStringList fontsList;                  // List of fonts to become the font-family entry for
                                            // the master css in the header
    fontsList << this->fontInfo().family(); // Seems to be the best way to get the
    // font in use, as different TConsole
    // instances within the same profile
    // might have different fonts in future,
    // and although the font is settable for
    // the main profile window, it is not yet
    // for user miniConsoles, or the Debug one
    fontsList << qsl("Courier New");
    fontsList << qsl("Monospace");
    fontsList << qsl("Courier");
    fontsList.removeDuplicates(); // In case the actual one is one of the defaults here

    QString text = "<!DOCTYPE HTML PUBLIC '-//W3C//DTD HTML 4.01//EN' 'http://www.w3.org/TR/html4/strict.dtd'>\n";
    text.append("<html>\n");
    text.append(" <head>\n");
    text.append("  <meta http-equiv='content-type' content='text/html; charset=utf-8'>");
    // put the charset as early as possible as the parser MUST restart when it
    // switches away from the ASCII default
    text.append("  <meta name='generator' content='Mudlet MUD Client version: ");
    text.append(APP_VERSION);
    text.append(MudletApp::buildSuffix());
    text.append("'>\n");
    // Nice to identify what made the file!
    text.append("  <title>");
    text.append(title);
    text.append("</title>\n");
    // Web-page title
    text.append("  <style type='text/css'>\n");
    text.append("   <!-- body { font-family: '");
    text.append(fontsList.join("', '"));
    text.append("'; font-size: 100%; line-height: 1.125em; white-space: nowrap; color:rgb(255,255,255); background-color:rgb(");
    // Line height, I think, should be equal to 18 point for a 16 point default
    // font size by default but this seems to work even when the size is not 16
    // Use a "%age" for a IE compatible font size, 16 point is the default for
    // web-pages, but 14 seems to produce a more reasonable size but that could
    // just be the browsers I tested it on! - Slysven
    text.append(QString::number(mpHost->mBgColor.red()));
    text.append(",");
    text.append(QString::number(mpHost->mBgColor.green()));
    text.append(",");
    text.append(QString::number(mpHost->mBgColor.blue()));
    text.append(");}\n");
    text.append("        span { white-space: pre-wrap; }\n");

    if (mEnableBlinkText) {
        text.append("        @keyframes blink-slow { 0%, 100% { opacity: 0.4; } 50% { opacity: 1; } }\n");
        text.append("        @keyframes blink-fast { 0%, 100% { opacity: 0.4; } 50% { opacity: 1; } }\n");
        text.append("        .blink-slow { animation: blink-slow 2s ease-in-out infinite; }\n");
        text.append("        .blink-fast { animation: blink-fast 1s ease-in-out infinite; }\n");
    }

    text.append("     -->\n");
    text.append("  </style>\n");
    text.append("  </head>\n");
    text.append("  <body><div>");
    // <div></div> tags required around outside of the body <span></spans> for
    // strict HTML 4 as we do not use <p></p>s or anything else

    // Is this a single line then we do NOT need to pad the first (and thus
    // only) line to the right:
    bool isSingleLine = (mPA.y() == mPB.y());
    for (int y = mPA.y(), total = mPB.y(); y <= total; ++y) {
        if (y >= static_cast<int>(mpBuffer->buffer.size())) {
            return;
        }
        if (y == mPA.y()) { // First line of selection
            if (isSingleLine) {
                text.append(mpBuffer->bufferToHtml(mpConsole->showTimeStamps(), y, mPB.x() + 1, mPA.x(), 0));
            } else { // Not single line
                text.append(mpBuffer->bufferToHtml(mpConsole->showTimeStamps(), y, -1, mPA.x(), mPA.x()));
            }
        } else if (y == mPB.y()) { // Last line of selection
            text.append(mpBuffer->bufferToHtml(mpConsole->showTimeStamps(), y, mPB.x() + 1));
        } else { // inside lines of selection
            text.append(mpBuffer->bufferToHtml(mpConsole->showTimeStamps(), y));
        }
    }
    text.append(qsl(" </div></body>\n"
                    "</html>"));
    // The last two of these tags were missing and meant the HTML was not terminated properly
    QClipboard* clipboard = QApplication::clipboard();
    clipboard->setText(text);
    // Deliberately leave mSelectedRegion intact (unlike the now-removed clear
    // here) so a follow-up plain Copy still sees the selection - otherwise
    // establishSelectedText() bails and the HTML is left on the clipboard. This
    // matches slot_copySelectionToClipboard(), which also keeps the selection.
}

// The part of establishSelectedText()'s bail-out that is cheap enough to check
// while building the context menu; its remaining checks (font metrics, pane
// size) hold for any console the user can right-click on.
bool TTextEdit::hasSelectedText() const
{
    // A double-click on a word separator highlights nothing, yet leaves a
    // region behind and mPA past mPB
    const bool endpointsCrossed = mPA.y() > mPB.y() || (mPA.y() == mPB.y() && mPA.x() > mPB.x());
    return !mpBuffer->lineBuffer.isEmpty() && !mSelectedRegion.isEmpty() && !endpointsCrossed;
}

// Only checks that there is a selection to read. mPA and mPB stay as the
// highlight set them: mDragSelectionEnd is just the pointer's cell, which word
// and line selection widen past.
bool TTextEdit::establishSelectedText()
{
    if (!hasSelectedText()) {
        return false;
    }

    if (mFontWidth <= 0 || mFontHeight <= 0) {
        qWarning().nospace() << "TTextEdit::establishSelectedText() ERROR - font is " << mFontWidth << "x" << mFontHeight << " so the selection cannot be worked out";
        return false;
    }

    if (mScreenHeight <= 0 || mScreenWidth <= 0) {
        mScreenHeight = height() / mFontHeight;
        mScreenWidth = fallbackScreenWidth();
        if (mScreenHeight <= 0) {
            qWarning().nospace() << "TTextEdit::establishSelectedText() ERROR - pane is only " << height() << "px high, too short for a line of text";
            return false;
        }
        if (mpConsole->getType() == TConsole::MainConsole && !mIsLowerPane) {
            mpHost->setScreenDimensions(mScreenWidth, mScreenHeight);
        }
    }

    return true;
}

// [first, last] line numbers, not clamped to the buffer - the caller must do that.
std::pair<int, int> TTextEdit::visibleLines()
{
    if (mScreenHeight <= 0) {
        // imageTopLine() works the top line out from mScreenHeight, so repair it
        // first or the two disagree by a whole screen
        mScreenHeight = std::max(1, height() / mFontHeight);
    }
    const int firstLine = std::max(0, imageTopLine());
    return {firstLine, firstLine + mScreenHeight - 1};
}

// Technically this copies whole lines into the image even if the selection does
// not start at the beginning of the first line or end at the last grapheme on
// the last line.
void TTextEdit::slot_copySelectionToClipboardImage()
{
    mCopyImageStartTime = std::chrono::high_resolution_clock::now();

    if (mFontWidth <= 0 || mFontHeight <= 0) {
        qWarning().nospace() << "TTextEdit::slot_copySelectionToClipboardImage() ERROR - font is " << mFontWidth << "x" << mFontHeight << ", nothing was copied to the clipboard";
        return;
    }

    // drawLine() reads both halves of the buffer, so neither may be indexed past
    // its end:
    const int lastBufferLine = std::min(mpBuffer->lineBuffer.size(), static_cast<qsizetype>(mpBuffer->buffer.size())) - 1;
    if (lastBufferLine < 0) {
        qWarning() << "TTextEdit::slot_copySelectionToClipboardImage() ERROR - there is nothing in this console to copy";
        return;
    }

    // Unlike Copy and Copy HTML, "as image" has an obvious default when nothing
    // is selected: a picture of what the user is looking at (#9715).
    bool copyingSelection = establishSelectedText();
    if (copyingSelection && mPB.y() > lastBufferLine) {
        // Lines lost off the front of a buffer that reached its limit shift every
        // remaining index down; getSelectedText() compensates the same way. mPA
        // and mPB move rather than a copy of them, so that the deselect below
        // still finds the characters that are about to be drawn.
        const int shift = mpBuffer->mBatchDeleteSize;
        if (mPA.y() - shift >= 0 && mPB.y() - shift <= lastBufferLine) {
            const bool takesNewline = mPB == mPBTakingNewline;
            mPA.ry() -= shift;
            mPB.ry() -= shift;
            if (takesNewline) {
                mPBTakingNewline = mPB;
            }
        } else {
            // The selected lines are gone for good, so copy the visible area
            // rather than whatever has since taken their place in the buffer.
            copyingSelection = false;
        }
    }

    int firstLine = mPA.y();
    int lastLine = mPB.y();
    if (!copyingSelection) {
        const auto [firstVisible, lastVisible] = visibleLines();
        firstLine = firstVisible;
        lastLine = lastVisible;
    }
    firstLine = std::clamp(firstLine, 0, lastBufferLine);
    lastLine = std::clamp(lastLine, firstLine, lastBufferLine);

    // Qt says: "Maximum supported image dimension is 65500 pixels" in stdout
    auto heightpx = std::min(65500, (lastLine - firstLine + 1) * mFontHeight);
    auto lineOffset = firstLine;

    // find the biggest width of text we need to work with
    int largestLine{};
    for (int y = firstLine, total = lastLine + 1; y < total; ++y) {
        const QString lineText{mpBuffer->lineBuffer.at(y)};
        // Will accumulate the width in pixels of the current line:
        auto lineWidth{(mpConsole->showTimeStamps() ? TBuffer::smTimeStampFormat.size() : 0) * mFontWidth};
        // Accumulated width in "normal" width characters:
        int column{};
        QTextBoundaryFinder boundaryFinder(QTextBoundaryFinder::Grapheme, lineText);
        for (qsizetype indexOfChar{}, lineLength{lineText.size()}; indexOfChar < lineLength;) {
            auto nextBoundary{boundaryFinder.toNextBoundary()};
            // Width in "normal" width equivalent of this grapheme:
            int charWidth{};
            const QStringView grapheme = QStringView(lineText).mid(indexOfChar, nextBoundary - indexOfChar);
            const uint unicode = graphemeInfo::getBaseCharacter(grapheme);
            if (unicode == '\t') {
                charWidth = mTabStopwidth - (column % mTabStopwidth);
            } else {
                auto reportedWidth = getGraphemeWidth(unicode, grapheme);
                // The paint code is set to use a replacement character for a
                // zero return value - so handle the space that will need)
                charWidth = (reportedWidth ? reportedWidth : 1);
            }
            column += charWidth;
            // The timestamp is (currently) 13 "normal width" characters
            // but that might not always be the case in some future I18n
            // situations:
            lineWidth = (mpConsole->showTimeStamps() ? TBuffer::smTimeStampFormat.size() + column : column) * mFontWidth;
            indexOfChar = nextBoundary;
        }
        largestLine = std::max(static_cast<int>(lineWidth), largestLine);
    }

    // A zero width pixmap is null, so the painter below never activates and
    // nothing at all reaches the clipboard. Floor the width at one character so a
    // run of only blank lines (which is what makes largestLine zero) still copies:
    auto widthpx = std::max(mFontWidth, std::min(65500, largestLine));
    auto rect = QRect(0, 0, widthpx, heightpx);
    // The bottom line's ink can reach past its cell, so paint into a spare row
    // and keep only as much of it as the glyphs actually used.
    auto pixmap = QPixmap(widthpx, std::min(65500, heightpx + mFontHeight));
    auto solidColor = QColor(mBgColor);
    solidColor.setAlpha(255);
    pixmap.fill(solidColor);

    QPainter painter(&pixmap);
    if (!painter.isActive()) {
        qWarning().nospace() << "TTextEdit::slot_copySelectionToClipboardImage() ERROR - cannot paint a " << widthpx << "x" << heightpx << " image, nothing was copied to the clipboard";
        return;
    }

    // unHighlight() forgets that the selection takes in a newline, but the same selection is put back below
    const QPoint takingNewline = mPBTakingNewline;
    if (copyingSelection) {
        // deselect to prevent inverted colours in image
        unHighlight();
        mSelectedRegion = QRegion(0, 0, 0, 0);
    }

    auto result = drawTextForClipboard(painter, rect, lineOffset);

    if (copyingSelection) {
        mPBTakingNewline = takingNewline;
        highlightSelection();
    }
    // the pixmap cannot be read back while a painter is still active on it
    painter.end();

    const QImage image = pixmap.toImage();
    int keepHeight = heightpx + overflowRowsUsed(image, heightpx, solidColor);
    if (!result.first) {
        // Crop rather than scale an abandoned copy: scaling to fit would squash
        // the lines that did get drawn instead of dropping the rest.
        keepHeight = result.second * mFontHeight;
        if (keepHeight <= 0) {
            qWarning() << "TTextEdit::slot_copySelectionToClipboardImage() ERROR - ran out of time before drawing a single line, nothing was copied to the clipboard";
            return;
        }
    }
    QApplication::clipboard()->setImage(image.copy(0, 0, widthpx, std::min(image.height(), keepHeight)));
}

// How many rows below fromRow the glyph ink actually reached into.
int TTextEdit::overflowRowsUsed(const QImage& image, const int fromRow, const QColor& background)
{
    const QRgb backgroundPixel = background.rgb();
    int used = 0;
    for (int y = std::max(0, fromRow); y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if ((image.pixel(x, y) | 0xff000000) != backgroundPixel) {
                used = y - fromRow + 1;
                break;
            }
        }
    }
    return used;
}

// a stateless version of drawForeground that doesn't do any caching
// (and thus doesn't mess up any of the caches)
std::pair<bool, int> TTextEdit::drawTextForClipboard(QPainter& painter, QRect rectangle, int lineOffset) const
{
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setFont(font());
    // A cache of its own, so that this leaves the console's caches alone as
    // promised above.
    TGlyphCache glyphCache;
    glyphCache.setFont(painter.font(), *painter.device());

    int lineCount = rectangle.height() / mFontHeight;
    int linesDrawn = 0;
    auto timeout = mudlet::self()->mCopyAsImageTimeout;
    const TChar timeStampStyle = timeStampCharStyle();
    LineLayout previousLine;
    LineLayout currentLine;
    for (int i = 0; i < lineCount; ++i) {
        if (!hasBufferLine(i + lineOffset)) {
            break;
        }
        // A line's backgrounds have to go down before the previous line's glyphs
        layoutLine(i + lineOffset, i, timeStampStyle, currentLine);
        paintBackgrounds(painter, currentLine);
        paintForegrounds(painter, glyphCache, previousLine);
        previousLine.swap(currentLine);
        // counted here rather than in the loop's increment, so that the timeout
        // below reports the line it just drew instead of the one before it
        ++linesDrawn;

        if (std::chrono::duration_cast<std::chrono::seconds>(std::chrono::high_resolution_clock::now() - mCopyImageStartTime).count() >= timeout) {
            qDebug().nospace() << "timeout for image copy (" << timeout << "s) reached, managed to draw " << linesDrawn << " lines";
            paintForegrounds(painter, glyphCache, previousLine);
            return {false, linesDrawn};
        }
    }
    paintForegrounds(painter, glyphCache, previousLine);
    return {true, linesDrawn};
}

void TTextEdit::searchSelectionOnline()
{
    if (!establishSelectedText()) {
        return;
    }

    QString selectedText = getSelectedText(QChar::Space);
    QString url = QUrl::toPercentEncoding(selectedText.trimmed());
    url.prepend(mpHost->getSearchEngine().second);
    QDesktopServices::openUrl(QUrl(url));
}

// TConsole::openSearch() decides where the field is and gives it the keyboard
void TTextEdit::slot_copySelectionToSearchBar()
{
    if (!establishSelectedText()) {
        return;
    }

    mpConsole->mpBufferSearchBox->setText(getSelectedText(QChar::LineFeed).trimmed());
}

QString TTextEdit::getSelectedText(const QChar& newlineChar, const bool showTimestamps)
{
    // mPA QPoint where selection started
    // mPB QPoint where selection ended
    // try to prevent crash if buffer is batch deleted
    if (const int trimmed = selectionLinesTrimmed()) {
        const bool takesNewline = mPB == mPBTakingNewline;
        mPA.ry() -= trimmed;
        mPB.ry() -= trimmed;
        if (takesNewline) {
            mPBTakingNewline = mPB;
        }
    }
    qsizetype startLine = std::max(0, mPA.y());
    qsizetype endLine = std::min<qsizetype>(mPB.y(), (mpBuffer->lineBuffer.size() - 1));
    // The batch-delete step above can push a selection left on lines a clearWindow() removed off the top
    if (endLine < startLine) {
        return {};
    }
    qsizetype offset = endLine - startLine;
    qsizetype startPos = std::max(0, mPA.x());
    qsizetype endPos = std::min<qsizetype>(mPB.x(), (mpBuffer->lineBuffer.at(endLine).size() - 1));
    QStringList textLines = mpBuffer->lineBuffer.mid(startLine, endLine - startLine + 1);
    if (textLines.isEmpty()) {
        return {};
    }

    if (mPA.y() == mPB.y()) {
        // Is a single line, so trim characters off the beginning and end
        // according to startPos and endPos:
        if (!textLines.at(0).isEmpty()) {
            textLines[0] = textLines.at(0).mid(startPos, endPos - startPos + 1);
        }
    } else {
        // trim characters off the front of the first line according to startPos:
        if (!textLines.at(0).isEmpty()) {
            textLines[0] = textLines.at(0).mid(startPos);
        }
        // and chop off the required number of QChars from the end of the last
        // line:
        if (!textLines.at(offset).isEmpty()) {
            textLines[offset] = textLines.at(offset).left(1 + endPos);
        }
    }

    // A line that word wrapping split off goes back on the end of the one
    // before, as the game sent it, rather than being copied as a line of its own
    QString text;
    for (qsizetype i = 0; i < textLines.size(); ++i) {
        const int y = static_cast<int>(startLine + i);
        QStringView line = textLines.at(i);
        if (mpBuffer->wrapsFromPreviousLine(y)) {
            const qsizetype columnsNotSelected = (i == 0) ? startPos : 0;
            line = line.sliced(std::clamp<qsizetype>(mpBuffer->wrapIndentWidth(y) - columnsNotSelected, 0, line.size()));
            if (i > 0) {
                text.append(QString(mpBuffer->wrapGapBefore(y), QChar::Space));
            }
        } else {
            if (i > 0) {
                text.append(newlineChar);
            }
            if (showTimestamps) {
                text.append(mpBuffer->timeStampText(y));
            }
        }
        text.append(line);
    }
    if (mPB == mPBTakingNewline && !mpBuffer->wrapsFromPreviousLine(static_cast<int>(endLine) + 1)) {
        text.append(newlineChar);
    }
    return text;
}

void TTextEdit::mouseReleaseEvent(QMouseEvent* event)
{
    auto eventPos = event->position().toPoint();
    auto eventGlobalPos = event->globalPosition().toPoint();
    if (event->button() == Qt::LeftButton) {
        mMouseTracking = false;
        mpDragScrollTimer->stop();
        mCtrlSelecting = false;

        // Clear active state on mouse release
        if (mpBuffer->getActiveLink() != 0) {
            mpBuffer->setActiveLink(0);
            forceUpdate(); // Trigger re-render
        }
    }
    if (event->button() == Qt::RightButton) {
        int y = (eventPos.y() / mFontHeight) + imageTopLine();
        y = std::max(y, 0);
        bool isOutOfbounds = false;
        int x = convertMouseXToBufferX(eventPos.x(), y, &isOutOfbounds);

        if (y < static_cast<int>(mpBuffer->buffer.size())) {
            if (x < static_cast<int>(mpBuffer->buffer.at(static_cast<size_t>(y)).size()) && !isOutOfbounds) {
                const int cellLinkIndex = mpBuffer->buffer.at(static_cast<size_t>(y)).at(static_cast<size_t>(x)).linkIndex();
                // A note gets the menu any other text would
                if (cellLinkIndex && !mpBuffer->linkIsNote(cellLinkIndex)) {
                    int linkIndex = cellLinkIndex;

                    // Check if link is disabled - disabled links don't show context menus
                    Mudlet::HyperlinkStyling hyperlinkStyling = mpBuffer->getEffectiveHyperlinkStyling(linkIndex);

                    // Handle spoiler revealing first (even for disabled links)
                    if (hyperlinkStyling.isSpoiler && mpBuffer->isSpoilerUnrevealed(linkIndex)) {
                        mpBuffer->revealSpoilerLink(linkIndex);
                        forceUpdate();
                        mIsCommandPopup = false;
                        return;
                    }

                    if (hyperlinkStyling.selection.disabled) {
#if defined(DEBUG_OSC_PROCESSING)
                        qDebug() << "TTextEdit::mouseReleaseEvent - Right-click on disabled link" << linkIndex << ", blocking context menu";
#endif
                        mIsCommandPopup = false;
                        return;
                    }

                    if (mpBuffer->mLinkStore.opensMenu(linkIndex)) {
                        auto popup = new QMenu(this);
                        popup->setAttribute(Qt::WA_DeleteOnClose);
                        popup->setFont(font());

                        if (!hyperlinkStyling.menuTitle.isEmpty()) {
                            auto titleLabel = new QLabel(hyperlinkStyling.menuTitle, popup);
                            // The server picks this text and QLabel defaults to Qt::AutoText,
                            // which would render markup in it.
                            titleLabel->setTextFormat(Qt::PlainText);
                            titleLabel->setFont(font());

                            // Build stylesheet from title style properties
                            QStringList styleProps;
                            styleProps << qsl("padding: 4px 20px");

                            if (hyperlinkStyling.menuTitleStyle.hasForegroundColor) {
                                styleProps << qsl("color: %1").arg(hyperlinkStyling.menuTitleStyle.foregroundColor.name());
                            } else {
                                styleProps << qsl("color: #5fbdaf"); // Default teal
                            }

                            if (hyperlinkStyling.menuTitleStyle.hasBackgroundColor) {
                                styleProps << qsl("background-color: %1").arg(hyperlinkStyling.menuTitleStyle.backgroundColor.name());
                            }

                            if (hyperlinkStyling.menuTitleStyle.isBold) {
                                styleProps << qsl("font-weight: bold");
                            }

                            if (hyperlinkStyling.menuTitleStyle.isItalic) {
                                styleProps << qsl("font-style: italic");
                            }

                            titleLabel->setStyleSheet(styleProps.join(qsl("; ")));
                            auto titleWidgetAction = new QWidgetAction(popup);
                            titleWidgetAction->setDefaultWidget(titleLabel);
                            popup->addAction(titleWidgetAction);
                            popup->addSeparator();
                        }

                        mPopupLinkIndex = linkIndex;
                        mPopupLinkAlreadyActivated = false;
                        mPopupLinkIssue = mpBuffer->mLinkStore.issueOf(linkIndex);
                        const QList<TLinkStore::MenuItem> items = mpBuffer->mLinkStore.menuItems(linkIndex);
                        for (int i = 0, total = items.size(); i < total; ++i) {
                            QAction* pA = items.at(i).separator ? popup->addSeparator() : popup->addAction(items.at(i).label);
                            // The item's index, offset by one so that the first one is NOT zero:
                            pA->setData(i + 1);
                            if (items.at(i).enabled) {
                                connect(pA, &QAction::triggered, this, &TTextEdit::slot_popupMenu);
                            } else {
                                pA->setEnabled(false);
                            }
                        }
                        popup->popup(eventGlobalPos);
                        mIsCommandPopup = true;
                        return;
                    }
                }
            }
        }
        mIsCommandPopup = false;
        showContextMenu(mapToGlobal(eventPos));
        event->accept();
        return;
    }

    QMouseEvent newEvent(event->type(), mpConsole->parentWidget()->mapFromGlobal(eventGlobalPos), eventGlobalPos, event->button(), event->buttons(), event->modifiers());
    switch (mpConsole->getType()) {
    case TConsole::CentralDebugConsole:
        [[fallthrough]];
    case TConsole::ErrorConsole:
        return;
    case TConsole::SubConsole:
        qApp->sendEvent(mpConsole->parentWidget(), &newEvent);
        break;
    case TConsole::MainConsole:
        [[fallthrough]];
    case TConsole::UserWindow:
        mpConsole->raiseMudletMousePressOrReleaseEvent(&newEvent, false);
        break;
    }

    // We have already bailed out before here for the Central Debug Console and
    // the editor Error console so those will avoid the focus being changed to
    // this profile now:
    QTimer::singleShot(0ms, this, [this]() {
        mudlet::self()->activateProfile(mpHost);
    });
}

void TTextEdit::showContextMenu(const QPoint& globalPosition)
{
    auto popup = new QMenu(this);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setToolTipsVisible(true); // Not the default...

    //: Tooltip shown on the console context menu's copy and search entries while they are disabled because nothing is selected
    const QString noSelectionHint = utils::richText(tr("Select some text in the console first."));
    const bool selectionAvailable = hasSelectedText();

    QAction* action = new QAction(tr("Copy"), popup);
    // According to the Qt Documentation:
    // "This text is used for the tooltip."
    // "If no tooltip is specified, the action's text is used."
    // "By default, this property contains the action's text."
    // So it seems that if we turn on tooltips (for all QAction) on a menu
    // (with QMenu::setToolTipsVisible(true)) we should forcible clear
    // the tooltip contents which are presumable filled with the default
    // in the QAction constructor:
    action->setToolTip(QString());
    connect(action, &QAction::triggered, this, &TTextEdit::slot_copySelectionToClipboard);
    QAction* action2 = new QAction(tr("Copy HTML"), popup);
    action2->setToolTip(QString());
    connect(action2, &QAction::triggered, this, &TTextEdit::slot_copySelectionToClipboardHTML);

    auto* actionCopyImage = new QAction(tr("Copy as image"), popup);
    actionCopyImage->setToolTip(QString());
    connect(actionCopyImage, &QAction::triggered, this, &TTextEdit::slot_copySelectionToClipboardImage);

    QAction* action3 = new QAction(tr("Select all"), popup);
    action3->setToolTip(QString());
    connect(action3, &QAction::triggered, this, &TTextEdit::slot_selectAll);

    QString selectedEngine = mpHost ? mpHost->getSearchEngine().first : tr("Unknown");
    QAction* action4 = new QAction(tr("Search on %1").arg(selectedEngine), popup);
    action4->setToolTip(QString());
    connect(action4, &QAction::triggered, this, &TTextEdit::slot_searchSelectionOnline);

    // These have no sensible whole-console fallback, so they are disabled with
    // a reason rather than left as entries that quietly do nothing. "Copy as
    // image" is not among them: it falls back to the visible area (#9715).
    // The object names let tests find each entry without matching translated text:
    const QVector<std::pair<QAction*, QString>> selectionActions{{action, qsl("consoleCopy")}, {action2, qsl("consoleCopyHtml")}, {action4, qsl("consoleSearchOnline")}};
    for (const auto& [selectionAction, objectName] : selectionActions) {
        selectionAction->setObjectName(objectName);
        selectionAction->setEnabled(selectionAvailable);
        if (!selectionAvailable) {
            selectionAction->setToolTip(noSelectionHint);
        }
    }
    action3->setObjectName(qsl("consoleSelectAll"));

    actionCopyImage->setObjectName(qsl("consoleCopyAsImage"));
    if (mpBuffer->lineBuffer.isEmpty()) {
        actionCopyImage->setEnabled(false);
        //: Tooltip shown on the console context menu's "Copy as image" entry while it is disabled because the console holds no text at all
        actionCopyImage->setToolTip(utils::richText(tr("This console is empty, there is nothing to copy.")));
    }

    if (!qApp->testAttribute(Qt::AA_DontShowIconsInMenus)) {
        action->setIcon(QIcon::fromTheme(qsl("edit-copy"), QIcon(qsl(":/icons/edit-copy.png"))));
        action3->setIcon(QIcon::fromTheme(qsl("edit-select-all"), QIcon(qsl(":/icons/edit-select-all.png"))));
        action4->setIcon(QIcon::fromTheme(qsl("edit-web-search"), QIcon(qsl(":/icons/edit-web-search.png"))));
    }
    popup->addAction(action);
    popup->addAction(action2);
    popup->addAction(actionCopyImage);
    popup->addSeparator();
    popup->addAction(action3);

    if (selectionAvailable && mpHost->mEnableTextAnalyzer) {
        mpContextMenuAnalyser = new QAction(tr("Analyse characters"), popup);
        // NOTE: If running inside the Qt Creator IDE using the debugger with
        // the hovered() signal can be *problematic* - as hitting a
        // breakpoint - or getting an OS signal (like a Segment Violation)
        // can hang not only Mudlet but also Qt Creator and possibly even
        // your Desktop - though for *nix users switching to a console and
        // killing the gdb debugger instance run by Qt Creator will restore
        // normality.
        connect(mpContextMenuAnalyser, &QAction::hovered, this, &TTextEdit::slot_analyseSelection);
        connect(mpContextMenuAnalyser, &QAction::triggered, this, &TTextEdit::slot_showSelectionAnalysis);
        mpContextMenuAnalyser->setObjectName(qsl("consoleAnalyseCharacters"));
        //: Tooltip for the console context menu's "Analyse characters" entry, replaced by the analysis itself once the pointer rests on it
        mpContextMenuAnalyser->setToolTip(utils::richText(tr("Choose this item, or hover on it, to display the Unicode codepoints in the selection <i>(only the first line!)</i>")));
        popup->addSeparator();
        popup->addAction(mpContextMenuAnalyser);
    }

    popup->addSeparator();
    popup->addAction(action4);

    if (!mudlet::self()->isControlsVisible()) {
        QAction* actionRestoreMainMenu = new QAction(tr("restore Main menu"), popup);
        connect(actionRestoreMainMenu, &QAction::triggered, mudlet::self(), &mudlet::slot_restoreMainMenu);
        actionRestoreMainMenu->setToolTip(utils::richText(tr("Use this to restore the Main menu to get access to controls.")));

        QAction* actionRestoreMainToolBar = new QAction(tr("restore Main Toolbar"), popup);
        connect(actionRestoreMainToolBar, &QAction::triggered, mudlet::self(), &mudlet::slot_restoreMainToolBar);
        actionRestoreMainToolBar->setToolTip(utils::richText(tr("Use this to restore the Main Toolbar to get access to controls.")));

        popup->addSeparator();
        popup->addAction(actionRestoreMainMenu);
        popup->addAction(actionRestoreMainToolBar);
    }

    if (mpConsole->getType() == TConsole::ErrorConsole) {
        QAction* clearErrorConsole = new QAction(tr("Clear console"), popup);
        clearErrorConsole->setObjectName(qsl("consoleClearErrorConsole"));
        connect(clearErrorConsole, &QAction::triggered, this, [this]() {
            mpConsole->clear();
            mpConsole->print(qsl("%1\n").arg(tr("*** starting new session ***")));
        });
        popup->addAction(clearErrorConsole);
    }

    QMapIterator<QString, QStringList> it(mpHost->mConsoleActions);

    while (it.hasNext()) {
        it.next();
        QStringList actionInfo = it.value();
        const QString& uniqueName = it.key();
        const QString& actionName = actionInfo.at(1);
        QAction* mouseAction = new QAction(actionName, popup);
        mouseAction->setToolTip(actionInfo.at(2));
        popup->addAction(mouseAction);
        connect(mouseAction, &QAction::triggered, this, [this, uniqueName] {
            slot_mouseAction(uniqueName);
        });
    }

    popup->popup(globalPosition, action);
}

void TTextEdit::showEvent(QShowEvent* event)
{
    updateScreenView();
    mScrollVector = 0;
    update();
    QWidget::showEvent(event);
}

void TTextEdit::resizeEvent(QResizeEvent* event)
{
    updateScreenView();
    reportGridSize();

    // Safety check: during destruction, mpConsole might be null
    if (mpConsole) {
        if (!mIsLowerPane && mpConsole->getType() == TConsole::MainConsole) {
            mpHost->updateDisplayDimensions();
        }
    }

    QWidget::resizeEvent(event);

    if (mpConsole && !mIsLowerPane && (mpConsole->getType() & (TConsole::MainConsole | TConsole::UserWindow | TConsole::SubConsole))) {
        mpConsole->raiseMudletResizeEvent();
    }
}

// A small shrink can move the lower pane up without resizing it, and the rows
// measured while it hung below the splitter's new bottom were short
void TTextEdit::moveEvent(QMoveEvent* event)
{
    if (mIsLowerPane && mpConsole && mpConsole->getType() == TConsole::MainConsole) {
        updateScreenView();
    }
    QWidget::moveEvent(event);
}

void TTextEdit::wheelEvent(QWheelEvent* e)
{
    const bool resizesText = mpConsole->getType() & (TConsole::MainConsole | TConsole::UserWindow);
    const Qt::KeyboardModifiers held = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    if (resizesText && held == Qt::ControlModifier && e->angleDelta().y() != 0) {
        // A touchpad sends a step of 120 in many small parts
        mTextSizeWheelRemainder += e->angleDelta().y();
        const int steps = mTextSizeWheelRemainder / 120;
        mTextSizeWheelRemainder -= steps * 120;
        if (steps != 0) {
            mpConsole->stepTextSize(steps);
        }
        e->accept();
        return;
    }

    // Make the speed up be half of the (upper pane) lines - need to round it so
    // that a decimal part does not make the end +/- value for up/down different
    // in magnitude:
    double ySpeedUp = qRound(mpConsole->mUpperPane->getScreenHeight() / 2.0);
    // Just a number plucked out of the air for the x-direction:
    double xSpeedUp = 10.0;

    QPointF delta = e->angleDelta();
    // Convert to degrees:
    delta /= 8.0;
    // Shift slows the scroll to one line/character per click and Control speeds it up, winning
    // over Shift only where Control alone resizes the text, so that Ctrl+Shift is the fast scroll there:
    const bool slow = e->modifiers().testFlag(Qt::ShiftModifier);
    const bool fast = (e->modifiers() & Qt::ControlModifier) && (resizesText || !slow);
    const double normalSpeed = slow ? 1.0 : 3.0;
    delta.rx() *= (fast ? xSpeedUp : normalSpeed);
    delta.ry() *= (fast ? ySpeedUp : normalSpeed);
    delta += mMouseWheelRemainder;
    // Convert to 15 degree steps and record them:
    int xDelta = qRound(delta.x() / 15.0);
    int yDelta = qRound(delta.y() / 15.0);
    // Kept fractional: a high-resolution wheel or touchpad sends steps of under a degree
    mMouseWheelRemainder = delta - QPointF(15 * xDelta, 15 * yDelta);

    // Left unaccepted, a turn the console has no use for scrolls what holds it, such as a scroll box. A touchpad turn
    // too small for a whole line is still the console's when it would take a whole one
    bool used = false;
    if (yDelta > 0) {
        used = mpConsole->scrollUp(yDelta);
    } else if (yDelta < 0) {
        used = mpConsole->scrollDown(-yDelta);
    } else if (e->angleDelta().y() != 0) {
        used = mpConsole->usesWheel(e->angleDelta().y() > 0);
    }

    QScrollBar* hScrollBar = mpConsole->mpHScrollBar;
    if (xDelta != 0 && mpConsole->mHScrollBarEnabled && !hScrollBar->isHidden()) {
        // Qt's convention: a positive x delta scrolls towards the start of the line
        hScrollBar->setValue(hScrollBar->value() - xDelta);
        used = true;
    }

    e->setAccepted(used);
}

int TTextEdit::imageTopLine()
{
    if (!mIsLowerPane) {
        mCursorY = mpBuffer->mCursorY;
    }

    // deleteLine() can empty the buffer without pulling mCursorY back to it
    if (mpBuffer->lineBuffer.isEmpty()) {
        return 0;
    }

    if (mCursorY > mScreenHeight) {
        // mIsTailMode is always true for lower pane and true for upper one when
        // it is scrolled to the bottom and new text is to be appended and the
        // older text is to scroll up:
        if (mIsTailMode && (mpBuffer->lineBuffer.at(mpBuffer->getLastLineNumber()).isEmpty())) {
            return mCursorY - mScreenHeight - 1;
        }

        return mCursorY - mScreenHeight;
    }
    return 0;
}


// This should only be used on the upper pane:
int TTextEdit::bufferScrollDown(int lines)
{
    if ((mpBuffer->mCursorY + lines) < static_cast<int>(mpBuffer->size())) {
        if (mpBuffer->mCursorY < mScreenHeight) {
            mpBuffer->mCursorY = mScreenHeight + lines;
            if (mpBuffer->mCursorY > static_cast<int>(mpBuffer->size() - 1)) {
                mpBuffer->mCursorY = mpBuffer->lineBuffer.size();
                mIsTailMode = true;
            }

        } else {
            mpBuffer->mCursorY += lines;
            mIsTailMode = false;
        }
        return lines;

    } else if (mpBuffer->mCursorY >= static_cast<int>(mpBuffer->size() - 1)) { // NOLINT(readability-else-after-return)
        mIsTailMode = true;
        mpBuffer->mCursorY = mpBuffer->lineBuffer.size();
        forceUpdate();
        return 0;

    } else { // NOLINT(readability-else-after-return)
        lines = static_cast<int>(mpBuffer->size() - 1) - mpBuffer->mCursorY;
        if (mpBuffer->mCursorY + lines < mScreenHeight + lines) {
            mpBuffer->mCursorY = mScreenHeight + lines;
            if (mpBuffer->mCursorY > static_cast<int>(mpBuffer->size() - 1)) {
                mpBuffer->mCursorY = static_cast<int>(mpBuffer->size() - 1);
                mIsTailMode = true;
            }

        } else {
            mpBuffer->mCursorY += lines;
            mIsTailMode = false;
        }

        return lines;
    }
}

int TTextEdit::getColumnCount() const
{
    const qreal charWidth = QFontMetricsF(font()).averageCharWidth();
    return charWidth > 0 ? qRound(width() / charWidth) : drawnColumnCount();
}

// Cells are whole pixels wide, so getColumnCount()'s fractional width can
// differ from it by several columns across a wide console
int TTextEdit::drawnColumnCount() const
{
    return mFontWidth > 0 ? width() / mFontWidth : 0;
}

int TTextEdit::getRowCount() const
{
    return qRound(height() / QFontMetricsF(font()).lineSpacing());
}

void TTextEdit::reportGridSize()
{
    if (!mIsLowerPane && mpConsole) {
        mpConsole->model().mGridSize = QSize(getColumnCount(), getRowCount());
    }
}

void TTextEdit::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::FontChange) {
        if (!mIsLowerPane && mpConsole) {
            mpConsole->model().mUpperPaneFont = font();
        }
        reportGridSize();
    }
    QWidget::changeEvent(event);
}

QString TTextEdit::htmlCenter(const QString& text)
{
    return qsl("<center>%1</center>").arg(text);
}

// Not just whitespace but also some formatting and other things - it may be
// that some entries do not work like this and we cannot just display a short
// bit of text to indicate them in the analysis of the on-screen content- the
// language directional controls may be like that:
QString TTextEdit::convertWhitespaceToVisual(const QChar& first, const QChar& second)
{
    // clang-format off
    if (second.isNull()) {
        // The code point is on the BMP
        quint16 value = first.unicode();
        switch (value) {
        case 0x003c:                    return htmlCenter(qsl("&lt;")); break; // As '<' gets interpreted as an opening HTML tag we have to handle it specially
        case 0x003e:                    return htmlCenter(qsl("&gt;")); break; // '>' does not seem to get interpreted as a closing HTML tag but for symmetry it is probably best to also handle it in the same way
        //: Unicode U+0009 codepoint.
        case QChar::Tabulation:         return htmlCenter(tr("{tab}")); break;
        //: Unicode U+000A codepoint. Not likely to be seen as it gets filtered out.
        case QChar::LineFeed:           return htmlCenter(tr("{line-feed}")); break;
        //: Unicode U+000D codepoint. Not likely to be seen as it gets filtered out.
        case QChar::CarriageReturn:     return htmlCenter(tr("{carriage-return}")); break;
        //: Unicode U+0020 codepoint.
        case QChar::Space:              return htmlCenter(tr("{space}")); break;
        //: Unicode U+00A0 codepoint.
        case QChar::Nbsp:               return htmlCenter(tr("{non-breaking space}")); break;
        //: Unicode U+00AD codepoint.
        case QChar::SoftHyphen:         return htmlCenter(tr("{soft hyphen}")); break;
        //: Unicode U+034F codepoint (badly named apparently - see Wikipedia!)
        case 0x034F:                    return htmlCenter(tr("{combining grapheme joiner}")); break;
        //: Unicode U+1680 codepoint.
        case 0x1680:                    return htmlCenter(tr("{ogham space mark}")); break;
        //: Unicode U+2000 codepoint.
        case 0x2000:                    return htmlCenter(tr("{'n' quad}")); break;
        //: Unicode U+2001 codepoint.
        case 0x2001:                    return htmlCenter(tr("{'m' quad}")); break;
        //: Unicode U+2002 codepoint - En ('n') wide space.
        case 0x2002:                    return htmlCenter(tr("{'n' space}")); break;
        //: Unicode U+2003 codepoint - Em ('m') wide space.
        case 0x2003:                    return htmlCenter(tr("{'m' space}")); break;
        //: Unicode U+2004 codepoint - three-per-em ('m') wide (thick) space.
        case 0x2004:                    return htmlCenter(tr("{3-per-em space}")); break;
        //: Unicode U+2005 codepoint - four-per-em ('m') wide (Middle) space.
        case 0x2005:                    return htmlCenter(tr("{4-per-em space}")); break;
        //: Unicode U+2006 codepoint - six-per-em ('m') wide (Sometimes the same as a Thin) space.
        case 0x2006:                    return htmlCenter(tr("{6-per-em space}")); break;
        //: Unicode U+2007 codepoint - figure (digit) wide space.
        case 0x2007:                    return htmlCenter(tr("{digit space}")); break;
        //: Unicode U+2008 codepoint.
        case 0x2008:                    return htmlCenter(tr("{punctuation wide space}")); break;
        //: Unicode U+2009 codepoint - five-per-em ('m') wide space.
        case 0x2009:                    return htmlCenter(tr("{5-per-em space}")); break;
        //: Unicode U+200A codepoint - thinnest space.
        case 0x200A:                    return htmlCenter(tr("{hair width space}")); break;
        //: Unicode U+200B codepoint.
        case 0x200B:                    return htmlCenter(tr("{zero width space}")); break;
        //: Unicode U+200C codepoint.
        case 0x200C:                    return htmlCenter(tr("{Zero width non-joiner}")); break;
        //: Unicode U+200D codepoint.
        case 0x200D:                    return htmlCenter(tr("{zero width joiner}")); break;
        //: Unicode U+200E codepoint.
        case 0x200E:                    return htmlCenter(tr("{left-to-right mark}")); break;
        //: Unicode U+200F codepoint.
        case 0x200F:                    return htmlCenter(tr("{right-to-left mark}")); break;
        //: Unicode 0x2028 codepoint.
        case QChar::LineSeparator:      return htmlCenter(tr("{line separator}")); break;
        //: Unicode U+2029 codepoint.
        case QChar::ParagraphSeparator: return htmlCenter(tr("{paragraph separator}")); break;
        //: Unicode U+202A codepoint.
        case 0x202A:                    return htmlCenter(tr("{Left-to-right embedding}")); break;
        //: Unicode U+202B codepoint.
        case 0x202B:                    return htmlCenter(tr("{right-to-left embedding}")); break;
        //: Unicode U+202C codepoint - pop (undo last) directional formatting.
        case 0x202C:                    return htmlCenter(tr("{pop directional formatting}")); break;
        //: Unicode U+202D codepoint.
        case 0x202D:                    return htmlCenter(tr("{Left-to-right override}")); break;
        //: Unicode U+202E codepoint.
        case 0x202E:                    return htmlCenter(tr("{right-to-left override}")); break;
        //: Unicode U+202F codepoint.
        case 0x202F:                    return htmlCenter(tr("{narrow width no-break space}")); break;
        //: Unicode U+205F codepoint.
        case 0x205F:                    return htmlCenter(tr("{medium width mathematical space}")); break;
        //: Unicode U+2060 codepoint.
        case 0x2060:                    return htmlCenter(tr("{zero width non-breaking space}")); break;
        //: Unicode U+2061 codepoint - function application (whatever that means!)
        case 0x2061:                    return htmlCenter(tr("{function application}")); break;
        //: Unicode U+2062 codepoint.
        case 0x2062:                    return htmlCenter(tr("{invisible times}")); break;
        //: Unicode U+2063 codepoint - invisible separator or comma.
        case 0x2063:                    return htmlCenter(tr("{invisible separator}")); break;
        //: Unicode U+2064 codepoint.
        case 0x2064:                    return htmlCenter(tr("{invisible plus}")); break;
        //: Unicode U+2066 codepoint.
        case 0x2066:                    return htmlCenter(tr("{left-to-right isolate}")); break;
        //: Unicode U+2067 codepoint.
        case 0x2067:                    return htmlCenter(tr("{right-to-left isolate}")); break;
        //: Unicode U+2068 codepoint.
        case 0x2068:                    return htmlCenter(tr("{first strong isolate}")); break;
        //: Unicode U+2069 codepoint - pop (undo last) directional isolate.
        case 0x2069:                    return htmlCenter(tr("{pop directional isolate}")); break;
        //: Unicode U+206A codepoint.
        case 0x206A:                    return htmlCenter(tr("{inhibit symmetrical swapping}")); break;
        //: Unicode U+206B codepoint.
        case 0x206B:                    return htmlCenter(tr("{activate symmetrical swapping}")); break;
        //: Unicode U+206C codepoint.
        case 0x206C:                    return htmlCenter(tr("{inhibit arabic form-shaping}")); break;
        //: Unicode U+206D codepoint.
        case 0x206D:                    return htmlCenter(tr("{activate arabic form-shaping}")); break;
        //: Unicode U+206E codepoint.
        case 0x206E:                    return htmlCenter(tr("{national digit shapes}")); break;
        //: Unicode U+206F codepoint.
        case 0x206F:                    return htmlCenter(tr("{nominal Digit shapes}")); break;
        //: Unicode U+3000 codepoint - ideographic (CJK Wide) space
        case 0x3000:                    return htmlCenter(tr("{ideographic space}")); break;
        //: Unicode U+FE00 codepoint.
        case 0xFE00:                    return htmlCenter(tr("{variation selector 1}")); break;
        //: Unicode U+FE01 codepoint.
        case 0xFE01:                    return htmlCenter(tr("{variation selector 2}")); break;
        //: Unicode U+FE02 codepoint.
        case 0xFE02:                    return htmlCenter(tr("{variation selector 3}")); break;
        //: Unicode U+FE03 codepoint.
        case 0xFE03:                    return htmlCenter(tr("{variation selector 4}")); break;
        //: Unicode U+FE04 codepoint.
        case 0xFE04:                    return htmlCenter(tr("{variation selector 5}")); break;
        //: Unicode U+FE05 codepoint.
        case 0xFE05:                    return htmlCenter(tr("{variation selector 6}")); break;
        //: Unicode U+FE06 codepoint.
        case 0xFE06:                    return htmlCenter(tr("{variation selector 7}")); break;
        //: Unicode U+FE07 codepoint.
        case 0xFE07:                    return htmlCenter(tr("{variation selector 8}")); break;
        //: Unicode U+FE08 codepoint.
        case 0xFE08:                    return htmlCenter(tr("{variation selector 9}")); break;
        //: Unicode U+FE09 codepoint.
        case 0xFE09:                    return htmlCenter(tr("{variation selector 10}")); break;
        //: Unicode U+FE0A codepoint.
        case 0xFE0A:                    return htmlCenter(tr("{variation selector 11}")); break;
        //: Unicode U+FE0B codepoint.
        case 0xFE0B:                    return htmlCenter(tr("{variation selector 12}")); break;
        //: Unicode U+FE0C codepoint.
        case 0xFE0C:                    return htmlCenter(tr("{variation selector 13}")); break;
        //: Unicode U+FE0D codepoint.
        case 0xFE0D:                    return htmlCenter(tr("{variation selector 14}")); break;
        //: Unicode U+FE0E codepoint - after an Emoji codepoint forces the textual (black & white) rendition.
        case 0xFE0E:                    return htmlCenter(tr("{variation selector 15}")); break;
        //: Unicode U+FE0F codepoint - after an Emoji codepoint forces the proper coloured 'Emoji' rendition.
        case 0xFE0F:                    return htmlCenter(tr("{variation selector 16}")); break;
        //: Unicode U+FEFF codepoint - also known as the Byte-order-mark at start of text!).
        case 0xFEFF:                    return htmlCenter(tr("{zero width no-break space}")); break;
        /*
         * case 0xFFF0:
         * to
         * case 0xFFF8: see default code-block
         */

        //: Unicode U+FFF9 codepoint.
        case 0xFFF9:                    return htmlCenter(tr("{interlinear annotation anchor}")); break;
        //: Unicode U+FFFA codepoint.
        case 0xFFFA:                    return htmlCenter(tr("{interlinear annotation separator}")); break;
        //: Unicode U+FFFB codepoint
        case 0xFFFB:                    return htmlCenter(tr("{interlinear annotation terminator}")); break;
        //: Unicode U+FFFC codepoint.
        case 0xFFFC:                    return htmlCenter(tr("{object replacement character}")); break;
        /*
         * case 0xFFFD: special case, is the replacement character and will mark
         *              characters that have already failed to be decoded
         *              correctly prior to this stage in processing - leave as is!
         */
        case 0xFFFE:
            [[fallthrough]];
        case 0xFFFF:
            [[fallthrough]];
        default:
            if (value >= 0xFDD0 && value <= 0xFDEF) {
                //: Unicode codepoint in range U+FFD0 to U+FDEF - not a character
                return htmlCenter(tr("{noncharacter}")); break;
            }
            if ((value >= 0xFFF0 && value <= 0xFFF8) || value == 0xFFFE || value == 0xFFFF) {
                //: Unicode codepoint in range U+FFFx - not a character.
                return htmlCenter(tr("{noncharacter}")); break;
            }
            return htmlCenter(first);
        }
    } else {
        // The code point is NOT on the BMP
        quint32 value = QChar::surrogateToUcs4(first, second);
        switch (value) {
        //: Unicode codepoint U+0001F3FB - FitzPatrick modifier (Emoji Human skin-tone) 1-2.
        case 0x1F3FB:                   return htmlCenter(tr("{FitzPatrick modifier 1 or 2}")); break;
        //: Unicode codepoint U+0001F3FC - FitzPatrick modifier (Emoji Human skin-tone) 3.
        case 0x1F3FC:                   return htmlCenter(tr("{FitzPatrick modifier 3}")); break;
        //: Unicode codepoint U+0001F3FD - FitzPatrick modifier (Emoji Human skin-tone) 4.
        case 0x1F3FD:                   return htmlCenter(tr("{FitzPatrick modifier 4}")); break;
        //: Unicode codepoint U+0001F3FE - FitzPatrick modifier (Emoji Human skin-tone) 5.
        case 0x1F3FE:                   return htmlCenter(tr("{FitzPatrick modifier 5}")); break;
        //: Unicode codepoint U+0001F3FF - FitzPatrick modifier (Emoji Human skin-tone) 6.
        case 0x1F3FF:                   return htmlCenter(tr("{FitzPatrick modifier 6}")); break;
        default:
            // The '%' is the modulus operator here:
            if ((value % 0x10000 == 0xFFFE) || (value % 0x10000 == 0xFFFF)) {
                //: Unicode codepoint is U+00xxFFFE or U+00xxFFFF - not a character.
                return htmlCenter(tr("{noncharacter}")); break;
            }
            // The '%' is the QStringBuilder append operator here:
            return htmlCenter(first % second);
        }
    }
    // clang-format on
}

QString TTextEdit::byteToLuaCodeOrChar(const char* byte)
{
    if (!byte) {
        return QString();
    } else if (static_cast<quint8>(*byte) < 0x20 || static_cast<quint8>(*byte) >= 0x7f) { // NOLINT(readability-else-after-return)
        // Control character or not ASCII
        return qsl("\\%1").arg(static_cast<quint8>(*byte), 3, 10, QLatin1Char('0'));
    } else if (static_cast<quint8>(*byte) == 0x3C) { // NOLINT(readability-else-after-return)
        // '<' - which is noticed by the Qt library code and taken as an
        // HTML/Rich-text formatting opening tag and has to be converted to
        // "&lt;":
        return qsl("&lt;");
    }
    return qsl("%1").arg(*byte);
}

/*
 * Formula to convert High+Low surrogate pairs to Unicode code-point:
 * (HighSurrogate - 0xD800) * 0x400 + (LowSurrogage - 0xDC00) + 0x10000
 */
void TTextEdit::slot_analyseSelection()
{
    if (!mpContextMenuAnalyser) {
        return;
    }
    if (const QString analysis = selectionAnalysisHtml(); !analysis.isEmpty()) {
        mpContextMenuAnalyser->setToolTip(analysis);
    }
}

void TTextEdit::slot_showSelectionAnalysis()
{
    if (!hasSelectedText()) {
        return;
    }
    QString analysis = selectionAnalysisHtml();
    if (analysis.isEmpty()) {
        return;
    }
    // In the text rather than a label beside it, so a screen reader reads it with the table
    if (mPA.y() != mPB.y()) {
        //: Note above the table in the window opened by the console context menu's "Analyse characters" entry, shown when more than one line was selected
        analysis.prepend(qsl("<p>%1</p>").arg(tr("Only the first line of the selection is analyzed.")));
    }

    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(qsl("consoleCharacterAnalysis"));
    //: Title of the window opened by the console context menu's "Analyse characters" entry
    dialog->setWindowTitle(tr("Character analysis"));

    auto* browser = new QTextBrowser(dialog);
    browser->setTextInteractionFlags(browser->textInteractionFlags() | Qt::TextSelectableByKeyboard);
    //: Accessible name of the text area in the window opened by the console context menu's "Analyse characters" entry
    browser->setAccessibleName(tr("Unicode codepoints in the selection"));
    browser->setHtml(analysis);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);

    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(browser);
    layout->addWidget(buttons);

    dialog->resize(800, 400);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    browser->setFocus();
}

QString TTextEdit::selectionAnalysisHtml()
{
    if (mpBuffer->lineBuffer.isEmpty()) {
        return {};
    }
    // If we get here we must at least have a line 0!

    // Get the smallest of the two lines in the range, but clamp it to the first
    // line which is zero and then the maximum line in existence:
    int line = qMin(qMax(qMin(mPA.y(), mPB.y()) - selectionLinesTrimmed(), 0), (mpBuffer->lineBuffer.size() - 1));

    int startColumn = -1;
    int endColumn = -1;
    // Hang on to the line length - we must never try to index a character
    // position equal to or more than this:
    const int lineLength = mpBuffer->lineBuffer.at(line).size();

    // Display the indexes as +1 so that the first character is at 1 not 0
    QString utf16indexes;
    QString utf16Vals;
    QString graphemes;
    QString utf8Indexes;
    QString utf8Vals;
    // utf8Vals converted from hex to decimal for non printable ASCII shown as
    // `\###` decimal codes or ASCII if it is in range - this is to match the
    // decimal numeric codes that lua uses for non-printable characters which
    // the user will need if they wish to enter a multi-byte character
    // (non-ASCII) into a literal string:
    QString luaCodes;
    QString completedRows;
    int rowItems = 0;
    QChar zero('0');
    // Start the UTF-8 indexing at 1 so that it directly maps to string indexing
    // in Lua.
    int16_t utf8Index = 1;
    char utf8Bytes[5];

    int total = 0;
    startColumn = mPA.x();
    if (mPA.y() == mPB.y()) {
        // The selection is from mPA.x() to mPB.x()
        endColumn = mPB.x();
        if (endColumn == -1) {
            // Handle the special case where -1 is used to mean "to the end of
            // the line":
            endColumn = lineLength - 1;
        }

    } else {
        startColumn = mPA.x();
        endColumn = lineLength - 1;
    }
    // total is now (that we only show the selected part of the first line and
    // not the whole line) the number of QChars/TChars to be shown:
    total = 1 + endColumn - startColumn;

    // We do not want more than around 16 code-points per row, but we also do
    // not want orphans (a few odd code-points) on the last row so deduce a
    // number of items to include in a row:
    const int rowsCount = qMax(1, qRound((total + 8.5) / 16.0));
    const int rowLimit = qMax(8, qRound(total * 1.0 / rowsCount));

    //: 1st Row heading for Text analyser output, table item is the count into the QChars/TChars that make up the text
    const QString utf16IndexHeading = tr("Index (UTF-16)");
    //: 2nd Row heading for Text analyser output, table item is the unicode code point (will be between 000001 and 10FFFF in hexadecimal)
    const QString codePointHeading = tr("U+<i>####</i> Unicode Code-point <i>(High:Low Surrogates)</i>");
    /*:
    3rd Row heading for Text analyser output, table item is a visual representation of the character/part of the character or a '{'...'}' wrapped letter
    code if the character is whitespace or otherwise unshowable
    */
    const QString visualHeading = tr("Visual");
    //: 4th Row heading for Text analyser output, table item is the count into the bytes that make up the UTF-8 form of the text that the Lua system uses
    const QString utf8IndexHeading = tr("Index (UTF-8)");
    //: 5th Row heading for Text analyser output, table item is the unsigned 8-bit integer for the particular byte in the UTF-8 form of the text that the Lua system uses
    const QString byteHeading = tr("Byte");
    /*:
    6th Row heading for Text analyser output, table item is either the ASCII character or the numeric code for the byte in the row about
    this item in the table, as displayed the thing shown can be used in a Lua string entry to reproduce this byte
    */
    const QString luaCodeHeading = tr("Lua character or code");
    // Every table carries the headings so a screen reader can say what each row of numbers is
    const auto table = [&]() {
        return qsl("<small><table border=\"1\" style=\"margin-top:5px; margin-bottom:5px; margin-left:5px; margin-right:5px;\" width=\"100%\" cellspacing=\"2\" cellpadding=\"0\">"
                   "<tr><th>%1</th>%2</tr>"
                   "<tr><th>%3</th>%4</tr>"
                   "<tr><th>%5</th>%6</tr>"
                   "<tr><th>%7</th>%8</tr>"
                   "<tr><th>%9</th>%10</tr>"
                   "<tr><th>%11</th>%12</tr>"
                   "</table></small>")
                .arg(utf16IndexHeading, utf16indexes, codePointHeading, utf16Vals, visualHeading, graphemes, utf8IndexHeading, utf8Indexes, byteHeading, utf8Vals, luaCodeHeading, luaCodes);
    };

    for (int index = 0; index < lineLength; ++index) {
        bool includeThisCodePoint = false;
        if (index >= startColumn && index <= endColumn) {
            includeThisCodePoint = true;
        }

        if (mpBuffer->lineBuffer.at(line).at(index).isHighSurrogate() && ((index + 1) < lineLength)) {
            const QByteArray utf8Data = mpBuffer->lineBuffer.at(line).mid(index, 2).toUtf8();
            const size_t utf8Width = utils::copyString(utf8Bytes, sizeof(utf8Bytes), utf8Data.constData(), utf8Data.size());
            quint8 columnsToUse = qMax(size_t{2}, utf8Width);

            if (includeThisCodePoint) {
                utf16indexes.append(qsl("<th colspan=\"%1\"><center>%2 & %3</center></th>").arg(QString::number(columnsToUse), QString::number(index + 1), QString::number(index + 2)));

                // The use of one qsl inside another is because it is
                // impossible to force an upper-case alphabet to Hex digits otherwise
                // just for that number (and not the rest of the resultant String):
                // &#8232; is the Unicode Line Separator.
                // The static casts are only needed since Qt 6.9.0 but they
                // shouldn't do any harm prior to that:
                utf16Vals.append(
                        qsl("<td colspan=\"%1\" style=\"white-space:nowrap; vertical-align:top\"><center>%2</center>&#8232;<center>(0x%3:0x%4)</center></td>")
                                .arg(QString::number(columnsToUse),
                                     qsl("%1")
                                             .arg(static_cast<uint32_t>(QChar::surrogateToUcs4(mpBuffer->lineBuffer.at(line).at(index), mpBuffer->lineBuffer.at(line).at(index + 1))), 4, 16, zero)
                                             .toUpper())
                                .arg(static_cast<uint16_t>(mpBuffer->lineBuffer.at(line).at(index).unicode()), 4, 16, zero)
                                .arg(static_cast<uint16_t>(mpBuffer->lineBuffer.at(line).at(index + 1).unicode()), 4, 16, zero));

                // Note the addition to the index here to jump over the low-surrogate:
                graphemes.append(qsl("<td colspan=\"%1\">%2</td>")
                                         .arg(QString::number(columnsToUse), convertWhitespaceToVisual(mpBuffer->lineBuffer.at(line).at(index), mpBuffer->lineBuffer.at(line).at(index + 1))));
            }

            switch (utf8Width) {
            case 4:
                if (includeThisCodePoint) {
                    utf8Indexes.append(qsl("<th><center>%1</center></th><td><center>%2</center></td><td><center>%3</center></td><td><center>%4</center></td>")
                                               .arg(QString::number(utf8Index), QString::number(utf8Index + 1), QString::number(utf8Index + 2), QString::number(utf8Index + 3)));
                    utf8Vals.append(qsl("<td><center>0x%1</center></td><td><center>0x%2</center></td><td><center>0x%3</center></td><td><center>0x%4</center></td>")
                                            .arg(static_cast<quint8>(utf8Bytes[0]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[1]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[2]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[3]), 2, 16, zero));
                    luaCodes.append(qsl("<td><center>%1</center></td><td><center>%2</center></td><td><center>%3</center></td><td><center>%4</center></td>")
                                            .arg(byteToLuaCodeOrChar(&utf8Bytes[0]), byteToLuaCodeOrChar(&utf8Bytes[1]), byteToLuaCodeOrChar(&utf8Bytes[2]), byteToLuaCodeOrChar(&utf8Bytes[3])));
                }
                utf8Index += 4;
                break;
            case 3:
                if (includeThisCodePoint) {
                    utf8Indexes.append(qsl("<th><center>%1</center></th><td><center>%2</center></td><td><center>%3</center></td>")
                                               .arg(QString::number(utf8Index), QString::number(utf8Index + 1), QString::number(utf8Index + 2)));
                    utf8Vals.append(qsl("<td><center>0x%1</center></td><td><center>0x%2</center></td><td><center>0x%3</center></td>")
                                            .arg(static_cast<quint8>(utf8Bytes[0]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[1]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[2]), 2, 16, zero));
                    luaCodes.append(qsl("<td><center>%1</center></td><td><center>%2</center></td><td><center>%3</center></td>")
                                            .arg(byteToLuaCodeOrChar(&utf8Bytes[0]), byteToLuaCodeOrChar(&utf8Bytes[1]), byteToLuaCodeOrChar(&utf8Bytes[2])));
                }
                utf8Index += 3;
                break;
            case 2:
                if (includeThisCodePoint) {
                    utf8Indexes.append(qsl("<th><center>%1</center></th><td><center>%2</center></td>").arg(QString::number(utf8Index), QString::number(utf8Index + 1)));
                    utf8Vals.append(qsl("<td><center>0x%1</center></td><td><center>0x%2</center></td>")
                                            .arg(static_cast<quint8>(utf8Bytes[0]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[1]), 2, 16, zero));
                    luaCodes.append(qsl("<td><center>%1</center></td><td><center>%2</center></td>").arg(byteToLuaCodeOrChar(&utf8Bytes[0]), byteToLuaCodeOrChar(&utf8Bytes[1])));
                }
                utf8Index += 2;
                break;
            default:
                if (includeThisCodePoint) {
                    utf8Indexes.append(qsl("<th><center>%1</center></th>").arg(QString::number(utf8Index)));
                    utf8Vals.append(qsl("<td><center>0x%1</center></td>").arg(static_cast<quint8>(utf8Bytes[0]), 2, 16, zero));
                    luaCodes.append(qsl("<td><center>%1</center></td>").arg(byteToLuaCodeOrChar(&utf8Bytes[0])));
                }
                ++utf8Index;
            }

            if (includeThisCodePoint) {
                rowItems += 2;
            }

            // Need to add an extra 1 to index to account for using 2 QChars
            // for the surrogate pair:
            index += 1;
        } else {
            const QByteArray utf8Data = mpBuffer->lineBuffer.at(line).mid(index, 1).toUtf8();
            const size_t utf8Width = utils::copyString(utf8Bytes, sizeof(utf8Bytes), utf8Data.constData(), utf8Data.size());
            quint8 columnsToUse = qMax(size_t{1}, utf8Width);

            if (includeThisCodePoint) {
                utf16indexes.append(qsl("<th colspan=\"%1\"><center>%2</center></th>").arg(QString::number(columnsToUse), QString::number(index + 1)));

                utf16Vals.append(qsl("<td colspan=\"%1\" style=\"white-space:nowrap; vertical-align:top\"><center>%2</center></td>")
                                         .arg(QString::number(columnsToUse))
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
                                         .arg(static_cast<uint16_t>(mpBuffer->lineBuffer.at(line).at(index).unicode()), 4, 16, QChar('0'))
                                         .toUpper());
#else
                                         .arg(mpBuffer->lineBuffer.at(line).at(index).unicode(), 4, 16, QChar('0'))
                                         .toUpper());
#endif

                graphemes.append(qsl("<td colspan=\"%1\">%2</td>").arg(QString::number(columnsToUse), convertWhitespaceToVisual(mpBuffer->lineBuffer.at(line).at(index))));
            }

            switch (utf8Width) {
            case 4: // Maybe a BMP character cannot use 4 utf-8 bytes?
                if (includeThisCodePoint) {
                    utf8Indexes.append(qsl("<th><center>%1</center></th><td><center>%2</center></td><td><center>%3</center></td><td><center>%4</center></td>")
                                               .arg(QString::number(utf8Index), QString::number(utf8Index + 1), QString::number(utf8Index + 2), QString::number(utf8Index + 3)));

                    utf8Vals.append(qsl("<td><center>0x%1</center></td><td><center>0x%2</center></td><td><center>0x%3</center></td><td><center>0x%4</center></td>")
                                            .arg(static_cast<quint8>(utf8Bytes[0]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[1]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[2]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[3]), 2, 16, zero));

                    luaCodes.append(qsl("<td><center>%1</center></td><td><center>%2</center></td><td><center>%3</center></td><td><center>%4</center></td>")
                                            .arg(byteToLuaCodeOrChar(&utf8Bytes[0]), byteToLuaCodeOrChar(&utf8Bytes[1]), byteToLuaCodeOrChar(&utf8Bytes[2]), byteToLuaCodeOrChar(&utf8Bytes[3])));
                }
                utf8Index += 4;
                break;
            case 3:
                if (includeThisCodePoint) {
                    utf8Indexes.append(qsl("<th><center>%1</center></th><td><center>%2</center></td><td><center>%3</center></td>")
                                               .arg(QString::number(utf8Index), QString::number(utf8Index + 1), QString::number(utf8Index + 2)));

                    utf8Vals.append(qsl("<td><center>0x%1</center></td><td><center>0x%2</center></td><td><center>0x%3</center></td>")
                                            .arg(static_cast<quint8>(utf8Bytes[0]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[1]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[2]), 2, 16, zero));

                    luaCodes.append(qsl("<td><center>%1</center></td><td><center>%2</center></td><td><center>%3</center></td>")
                                            .arg(byteToLuaCodeOrChar(&utf8Bytes[0]), byteToLuaCodeOrChar(&utf8Bytes[1]), byteToLuaCodeOrChar(&utf8Bytes[2])));
                }
                utf8Index += 3;
                break;

            case 2:
                if (includeThisCodePoint) {
                    utf8Indexes.append(qsl("<th><center>%1</center></th><td><center>%2</center></td>").arg(QString::number(utf8Index), QString::number(utf8Index + 1)));

                    utf8Vals.append(qsl("<td><center>0x%1</center></td><td><center>0x%2</center></td>")
                                            .arg(static_cast<quint8>(utf8Bytes[0]), 2, 16, zero)
                                            .arg(static_cast<quint8>(utf8Bytes[1]), 2, 16, zero));

                    luaCodes.append(qsl("<td><center>%1</center></td><td><center>%2</center></td>").arg(byteToLuaCodeOrChar(&utf8Bytes[0]), byteToLuaCodeOrChar(&utf8Bytes[1])));
                }
                utf8Index += 2;
                break;

            default:
                if (includeThisCodePoint) {
                    utf8Indexes.append(qsl("<th><center>%1</center></th>").arg(QString::number(utf8Index)));

                    utf8Vals.append(qsl("<td><center>0x%1</center></td>").arg(static_cast<quint8>(utf8Bytes[0]), 2, 16, zero));

                    luaCodes.append(qsl("<td><center>%1</center></td>").arg(byteToLuaCodeOrChar(&utf8Bytes[0])));
                }
                ++utf8Index;
            }

            if (includeThisCodePoint) {
                ++rowItems;
            }
        }

        if (rowItems > rowLimit) {
            completedRows.append(table() + qsl("<br>"));
            rowItems = 0;
            utf16indexes.clear();
            utf16Vals.clear();
            graphemes.clear();
            utf8Indexes.clear();
            utf8Vals.clear();
            luaCodes.clear();
        }
    }

    return completedRows + table();
}

void TTextEdit::slot_changeIsAmbigousWidthGlyphsToBeWide(const bool state)
{
    if (mWideAmbigousWidthGlyphs != state) {
        mWideAmbigousWidthGlyphs = state;
        update();
    }
}

void TTextEdit::slot_changeEnableBlinkText(const bool enable)
{
    if (mEnableBlinkText != enable) {
        mEnableBlinkText = enable;
        if (!mEnableBlinkText && mIsBlinkClientRegistered) {
            if (auto* pMudlet = mudlet::self()) {
                pMudlet->unregisterBlinkClient();
            }
            mIsBlinkClientRegistered = false;
        }
        update();
    }
}

// Up to six marks on one base stayed within the row above in every font tried,
// so three leaves room to spare.
bool TTextEdit::hasStackedMarks(const QString& text)
{
    if (lineBreakInfo::printableAscii(text)) {
        return false;
    }
    int marksInARow = 0;
    for (qsizetype i = 0, total = text.size(); i < total; ++i) {
        char32_t codePoint = text.at(i).unicode();
        if (QChar::isHighSurrogate(codePoint) && i + 1 < total && text.at(i + 1).isLowSurrogate()) {
            codePoint = QChar::surrogateToUcs4(text.at(i), text.at(i + 1));
            ++i;
        }
        // Spacing marks (Mc) sit beside their base rather than on it
        const QChar::Category category = QChar::category(codePoint);
        marksInARow = (category == QChar::Mark_NonSpacing || category == QChar::Mark_Enclosing) ? marksInARow + 1 : 0;
        if (marksInARow >= 3) {
            return true;
        }
    }
    return false;
}

bool TTextEdit::lineShowsBlinkingText(const int lineNumber) const
{
    static constexpr TChar::AttributeFlags blinkFlags = TChar::Blink | TChar::FastBlink;
    const TLineFormat& chars = mpBuffer->buffer.at(lineNumber);
    const bool anyBlinkFlag = std::any_of(chars.cbegin(), chars.cend(), [](const TChar& c) {
        return (c.allDisplayAttributes() & blinkFlags) || (c.hasSplitFormat() && (c.rightHalf().allDisplayAttributes() & blinkFlags));
    });
    if (!anyBlinkFlag) {
        return false;
    }
    // A flag only blinks if a glyph is drawn with it: a grapheme takes the style
    // of its first character, and a split format shows only on a wide one.
    const size_t timeStampsBefore = mLaidOutTimeStamps.size();
    // Outlives the layout, whose timestamp runs point at it
    const TChar timeStampStyle = timeStampCharStyle();
    LineLayout layout;
    layoutLine(lineNumber, 0, timeStampStyle, layout);
    const bool blinks = std::any_of(layout.cbegin(), layout.cend(), [](const GraphemeRun& run) {
        return run.style && ((run.rightHalf ? run.style->rightHalf() : *run.style).allDisplayAttributes() & blinkFlags);
    });
    mLaidOutTimeStamps.resize(timeStampsBefore);
    return blinks;
}

void TTextEdit::slot_blinkStateChanged()
{
    // A hidden pane is redrawn in full when it is shown again
    if (!mIsBlinkClientRegistered || !isVisible()) {
        return;
    }
    // A tick changes only the blinking glyphs' opacity, so only the rows holding
    // them need drawing again.
    const int lineOffset = imageTopLine();
    const int endLine = std::min({lineOffset + mScreenHeight, static_cast<int>(mpBuffer->buffer.size()), static_cast<int>(mpBuffer->lineBuffer.size())});
    int firstBlinkingLine = -1;
    int lastBlinkingLine = -1;
    for (int line = lineOffset; line < endLine; ++line) {
        if (hasStackedMarks(mpBuffer->lineBuffer.at(line))) {
            // Their ink can reach rows past a neighbour, which only a whole repaint redraws exactly
            forceUpdate();
            return;
        }
        if (lineShowsBlinkingText(line)) {
            if (firstBlinkingLine < 0) {
                firstBlinkingLine = line;
            }
            lastBlinkingLine = line;
        }
    }
    if (firstBlinkingLine < 0) {
        // Only a whole repaint lets drawForeground() find nothing blinking and stop the timer
        forceUpdate();
        return;
    }
    markLinesDirty(firstBlinkingLine, lastBlinkingLine);
    // The rows either side show the ink the blinking glyphs spill into them
    const int topRow = std::max(0, firstBlinkingLine - 1 - lineOffset);
    const int bottomRow = std::min(mScreenHeight - 1, lastBlinkingLine + 1 - lineOffset);
    // The bottom row's overflow shows in the part-row below it, down to the edge
    const int bandBottom = bottomRow == mScreenHeight - 1 ? height() : (bottomRow + 1) * mFontHeight;
    scheduleUpdate(QRect(0, topRow * mFontHeight, width(), bandBottom - topRow * mFontHeight));
}

void TTextEdit::slot_scrollStoppedTimeout()
{
    forceUpdate();
}

#if defined(DEBUG_CODEPOINT_PROBLEMS)
void TTextEdit::slot_changeDebugShowAllProblemCodepoints(const bool state)
{
    if (mShowAllCodepointIssues != state) {
        mShowAllCodepointIssues = state;
    }
}
#endif

void TTextEdit::slot_mouseAction(const QString& uniqueName)
{
    // The menu is non-modal, so a script can removeMouseEvent() while it is still open
    const QStringList mouseEvent = mpHost->mConsoleActions.value(uniqueName);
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
    for (const int coordinate : {mPA.x(), mPA.y(), mPB.x(), mPB.y()}) {
        event.mArgumentList.append(selected ? QString::number(coordinate) : QString());
        event.mArgumentTypeList.append(selected ? ARGUMENT_TYPE_NUMBER : ARGUMENT_TYPE_NIL);
    }
    mpHost->raiseEvent(event);
}


#if defined(DEBUG_CODEPOINT_PROBLEMS)
// Originally this was going to be part of the destructor - but it was unable
// to get the parent Console and Profile names at that point:
void TTextEdit::reportCodepointErrors()
{
    if (mIsLowerPane) {
        return;
    }

    if (!mProblemCodepoints.isEmpty()) {
        QList<uint> keyList{mProblemCodepoints.keys()};
        std::sort(keyList.begin(), keyList.end());
        qDebug().nospace().noquote() << "TTextEdit INFO - during the use of TTextEdit::getGraphemeWidth(...) for the \n"
                                     << "    \"" << mpConsole->mConsoleName << "\" console for the \"" << mpConsole->mProfileName << "\" profile\n"
                                     << "    the following awkward Unicode codepoints were detected with the frequency\n"
                                        "    indicated. Note that this does not precisely reflect how many times they\n"
                                        "    were seen in the MUD Game server output but instead how many times they\n"
                                        "    had to be redrawn so also depends on how much scrolling around was done.\n"
                                        "    Nevertheless the higher the number the more desirable to eliminate them\n"
                                        "    (if possible) it would be.\n"
                                        "    You may wish to consult with the Mudlet Makers via any of our support\n"
                                        "    channels to see if these problems are known about and can be fixed:\n";
        qDebug().nospace().noquote() << qsl("%1 %2 %3").arg(qsl("    Codepoint (Hex)")).arg(qsl("Count"), 7).arg(qsl("Reason"), -7);
        for (int i = 0, total = mProblemCodepoints.count(); i < total; ++i) {
            const auto key = keyList.at(i);
            const auto [count, reason] = mProblemCodepoints.value(key);
            if (key <= 0xffff) {
                // Within the BMP:
                qDebug().nospace().noquote() << qsl("             U+%1 %2 %3").arg(key, 4, 16, QLatin1Char('0')).arg(count, 7).arg(reason.c_str());
            } else {
                // Beyond the BMP:
                qDebug().nospace().noquote() << qsl("           U+%1 %2 %3").arg(key, 6, 16, QLatin1Char('0')).arg(count, 7).arg(reason.c_str());
            }
        }
        // Needed to put a blank line after the last entry:
        qDebug().nospace().noquote() << " ";
    }
}
#endif

void TTextEdit::moveCaretToLink(bool first)
{
    int line = 0;
    int column = 0;
    if (!mpBuffer || !mpBuffer->findNextLink(0, -1, line, column)) {
        return;
    }
    // Walked forward rather than searched back from the end, which would skip a link the end sits on
    int nextLine = line;
    int nextColumn = column;
    bool wrapped = false;
    while (!first && mpBuffer->findNextLink(line, column, nextLine, nextColumn, &wrapped) && !wrapped) {
        line = nextLine;
        column = nextColumn;
    }
    setCaretPosition(line, column);
}

void TTextEdit::setCaretPosition(int line, int column, const bool keepBankedColumn)
{
    // A column carried over from another line, or given by a screen reader, can land inside a character. Tab looks for
    // the next link after the one under the caret, so a link starting on a combining mark keeps the caret on that mark.
    if (mpBuffer && line >= 0 && line < mpBuffer->lineBuffer.size()) {
        const int start = characterStart(mpBuffer->lineBuffer.at(line), column);
        if (mpBuffer->getLinkIndexAt(line, start) == mpBuffer->getLinkIndexAt(line, column)) {
            column = start;
        }
    }
    if (!keepBankedColumn && (line != mCaretLine || column != mCaretColumn)) {
        mOldCaretColumn = 0;
    }
    mCaretLine = line;
    mCaretColumn = column;
    mCaretPlaced = true;

    if (!caretShown() || !mpBuffer) {
        return;
    }

    int linkIndex = mpBuffer->getLinkIndexAt(line, column);
    int previousFocusedLink = mpBuffer->getFocusedLink();

    if (linkIndex > 0) {
        if (previousFocusedLink != linkIndex) {
            mpBuffer->setFocusedLink(linkIndex);
            announceLinkFocus(linkIndex);
        }
    } else {
        if (previousFocusedLink != 0) {
            mpBuffer->setFocusedLink(0);
        }
    }

    updateCaret();
}

bool TTextEdit::caretShown() const
{
    return ownsCaret() ? hasFocus() : mpHost->caretEnabled();
}

// The central debug console has no command line and is shared by every profile, so its text keeps a
// caret of its own for reading by keyboard rather than following one profile's caret mode
bool TTextEdit::ownsCaret() const
{
    return !mIsLowerPane && mpConsole && mpConsole->getType() == TConsole::CentralDebugConsole;
}

void TTextEdit::initializeCaret()
{
    if (!mpBuffer) {
        return;
    }
    const int line = qMax(0, static_cast<int>(mpBuffer->lineBuffer.length()) - 2);
    setCaretPosition(line, 0);
}

void TTextEdit::updateCaret()
{
    int lineOffset = imageTopLine();

    if (!mIsLowerPane) {
        if (mCaretLine < lineOffset) {
            scrollTo(mCaretLine + 1);
        } else if (mCaretLine >= lineOffset + mScreenHeight) {
            // Turning caret mode on calls this before moving a caret that deleteLine() may have left on an emptied buffer
            const int emptyLastLine = !mpBuffer->lineBuffer.isEmpty() && mpBuffer->lineBuffer.last().isEmpty();
            if (mCaretLine == mpBuffer->lineBuffer.length() - 1 - emptyLastLine) {
                scrollTo(mCaretLine + 2);
            } else {
                scrollTo(mCaretLine + 1);
            }
        }
    }

    // FIXME: Update only the affected region.
    forceUpdate();

    if (QAccessible::isActive()) {
        QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(this);
        if (iface) {
            const QAccessibleTextInterface* ti = iface->textInterface();
            if (ti) {
                QAccessibleTextCursorEvent event(this, ti->cursorPosition());
                QAccessible::updateAccessibility(&event);
            }
        }
    }
}

void TTextEdit::announceLinkFocus(int linkIndex)
{
    if (!QAccessible::isActive() || linkIndex <= 0) {
        return;
    }
    if (!mpBuffer) {
        return;
    }

    if (auto* pMudlet = mudlet::self()) {
        pMudlet->announce(linkAnnouncement(linkIndex), QString(), true);
    }
}

QString TTextEdit::linkAnnouncement(const int linkIndex) const
{
    const QString tooltip = mpBuffer->getLinkTooltip(linkIndex);
    const QStringList commands = mpBuffer->mLinkStore.getLinksConst(linkIndex);
    const Mudlet::HyperlinkStyling styling = mpBuffer->getEffectiveHyperlinkStyling(linkIndex);
    const bool selected = mpBuffer->isLinkSelected(linkIndex);

    // A link is announced by what it does, which its appearance need not show
    QString role;
    if (mpBuffer->linkIsNote(linkIndex)) {
        //: Screen reader role for marked-up text from the game that does nothing when activated, such as text that only carries a tooltip
        role = tr("note");
    } else if (styling.isSpoiler && mpBuffer->isSpoilerUnrevealed(linkIndex)) {
        //: Screen reader role for a game's hidden text that activating the link reveals
        role = tr("button");
    } else if (styling.selection.hasSelectionSettings && styling.selection.exclusive) {
        if (selected) {
            //: Screen reader role for the selected link of a group where only one can be selected
            role = tr("radio button, checked");
        } else {
            //: Screen reader role for an unselected link of a group where only one can be selected
            role = tr("radio button, not checked");
        }
    } else if (styling.selection.hasSelectionSettings) {
        if (selected) {
            //: Screen reader role for a selected link that can be selected independently of any others
            role = tr("checkbox, checked");
        } else {
            //: Screen reader role for an unselected link that can be selected independently of any others
            role = tr("checkbox, not checked");
        }
    } else {
        //: Screen reader role for an ordinary link, announced after its tooltip or command, or alone when it has neither
        role = tr("link");
    }

    QString announcement;
    if (!tooltip.isEmpty()) {
        announcement = qsl("%1, %2").arg(tooltip, role);
    } else if (!commands.isEmpty() && !commands.first().isEmpty()) {
        announcement = qsl("%1, %2").arg(commands.first(), role);
    } else {
        announcement = role;
    }

    if (mpBuffer->isLinkVisited(linkIndex)) {
        //: Appended to link announcement when the link has been previously visited
        announcement += tr(", visited");
    }
    if (mpBuffer->getLinkState(linkIndex) == Mudlet::HyperlinkStyling::StateDisabled) {
        //: Appended to link announcement when the link is disabled
        announcement += tr(", disabled");
    }

    if (commands.size() > 1 || mpBuffer->mLinkStore.getHintsConst(linkIndex).size() > commands.size()) {
        //: Appended to link announcement when the link opens a menu
        announcement += tr(", has menu");
    }
    return announcement;
}

void TTextEdit::showKeyboardContextMenu()
{
    if (!mpBuffer) {
        return;
    }

    int focusedLink = mpBuffer->getFocusedLink();
    // A note takes no keys, so the Menu key on one opens what it would on any other text
    if (focusedLink <= 0 || mpBuffer->linkIsNote(focusedLink)) {
        // The central debug console builds its own menu in contextMenuEvent()
        if (!(mpConsole && mpConsole->getType() == TConsole::CentralDebugConsole)) {
            showContextMenu(caretGlobalPosition());
        }
        return;
    }

    Mudlet::HyperlinkStyling hyperlinkStyling = mpBuffer->getEffectiveHyperlinkStyling(focusedLink);

    // Handle spoiler revealing first (even for disabled links)
    if (hyperlinkStyling.isSpoiler && mpBuffer->isSpoilerUnrevealed(focusedLink)) {
        mpBuffer->revealSpoilerLink(focusedLink);
        forceUpdate();
        return;
    }

    if (hyperlinkStyling.selection.disabled) {
        return;
    }

    if (mpBuffer->mLinkStore.getLinksConst(focusedLink).isEmpty() || !mpConsole) {
        return;
    }

    if (!mpBuffer->mLinkStore.opensMenu(focusedLink)) {
        // No menu needed: one command and no extra hints means direct activation
        mpConsole->model().runLink(focusedLink, 0, false);
        return;
    }

    // Show popup at caret position (not mouse position) since this is keyboard-driven
    showLinkMenuAt(focusedLink, caretGlobalPosition());
}

void TTextEdit::showLinkMenuAt(const int linkIndex, const QPoint& globalPosition, const bool alreadyActivated)
{
    mPopupLinkAlreadyActivated = alreadyActivated;
    const Mudlet::HyperlinkStyling hyperlinkStyling = mpBuffer->getEffectiveHyperlinkStyling(linkIndex);
    auto popup = new QMenu(this);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setFont(font());

    if (!hyperlinkStyling.menuTitle.isEmpty()) {
        auto titleLabel = new QLabel(hyperlinkStyling.menuTitle, popup);
        // The server picks this text and QLabel defaults to Qt::AutoText,
        // which would render markup in it.
        titleLabel->setTextFormat(Qt::PlainText);
        titleLabel->setFont(font());

        QStringList styleProps;
        styleProps << qsl("padding: 4px 20px");

        if (hyperlinkStyling.menuTitleStyle.hasForegroundColor) {
            styleProps << qsl("color: %1").arg(hyperlinkStyling.menuTitleStyle.foregroundColor.name());
        } else {
            styleProps << qsl("color: #5fbdaf");
        }

        if (hyperlinkStyling.menuTitleStyle.hasBackgroundColor) {
            styleProps << qsl("background-color: %1").arg(hyperlinkStyling.menuTitleStyle.backgroundColor.name());
        }

        if (hyperlinkStyling.menuTitleStyle.isBold) {
            styleProps << qsl("font-weight: bold");
        }

        if (hyperlinkStyling.menuTitleStyle.isItalic) {
            styleProps << qsl("font-style: italic");
        }

        titleLabel->setStyleSheet(styleProps.join(qsl("; ")));
        auto titleWidgetAction = new QWidgetAction(popup);
        titleWidgetAction->setDefaultWidget(titleLabel);
        popup->addAction(titleWidgetAction);
        popup->addSeparator();
    }

    mPopupLinkIndex = linkIndex;
    mPopupLinkIssue = mpBuffer->mLinkStore.issueOf(linkIndex);
    const QList<TLinkStore::MenuItem> items = mpBuffer->mLinkStore.menuItems(linkIndex);
    for (int i = 0, total = items.size(); i < total; ++i) {
        QAction* pA = items.at(i).separator ? popup->addSeparator() : popup->addAction(items.at(i).label);
        pA->setData(i + 1);
        if (items.at(i).enabled) {
            connect(pA, &QAction::triggered, this, &TTextEdit::slot_popupMenu);
        } else {
            pA->setEnabled(false);
        }
    }

    popup->popup(globalPosition);
}

QPoint TTextEdit::caretGlobalPosition()
{
    const int lineOffset = imageTopLine();
    const int visibleLine = qBound(lineOffset, mCaretLine, lineOffset + mScreenHeight - 1);
    return mapToGlobal(QPoint(mCaretColumn * mFontWidth, (visibleLine - lineOffset + 1) * mFontHeight));
}

bool TTextEdit::focusNextPrevChild(bool next)
{
    Q_UNUSED(next)
    // In caret mode, prevent Qt from intercepting Tab/Backtab for focus
    // traversal so they reach keyPressEvent for link navigation
    if (!ownsCaret() && mpHost->caretEnabled()) {
        return false;
    }
    return QWidget::focusNextPrevChild(next);
}

bool TTextEdit::event(QEvent* event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        auto* ke = static_cast<QKeyEvent*>(event);
        // While caret mode is active its shortcut (Tab, Ctrl+Tab or F6) must
        // beat any application-wide QShortcut - the profile-switching ones
        // use Ctrl+Tab by default and all of them can be remapped onto these
        // keys - so claim it here, and on macOS post the KeyPress Cocoa
        // withholds, for the caret-toggling code in keyPressEvent():
        if (!ownsCaret() && mpHost->caretEnabled() && mpHost->caretShortcutMatches(ke)) {
            ke->accept();
            TCommandLine::pressClaimedControlTab(this, ke);
            return true;
        }
    }
    return QWidget::event(event);
}

void TTextEdit::keyPressEvent(QKeyEvent* event)
{
    const bool hasOwnCaret = ownsCaret();
    if (!hasOwnCaret && !mpHost->caretEnabled()) {
        QWidget::keyPressEvent(event);
        return;
    }

    if (!hasOwnCaret && mpHost->caretShortcutMatches(event)) {
        mpHost->setCaretEnabled(false);
        // Not passed to QWidget, which would ignore it and send a Tab up the
        // parents' focus chain - onto the main toolbar when it is shown
        if (mpConsole && mpConsole->mpCommandLine) {
            mpHost->setFocusOnHostActiveCommandLine();
            return;
        }
        QWidget::keyPressEvent(event);
        return;
    }

    // #7933 Auto-reditect focus to command line from output window when press alpha-numeric characters
    // skips ctrl,alt, etc. This improves experiencie and makes fast switch to screenreader users focusing on output
    // Space on a focused link is an activation, handled with Return below. The focus is only
    // refreshed when the caret moves, so deleteLine() or a buffer trim can leave it naming a
    // link that is no longer under the caret.
    const int focusedLinkIndex = mpBuffer->getFocusedLink();
    const bool activatesFocusedLink = event->key() == Qt::Key_Space && focusedLinkIndex > 0 && !mpBuffer->linkIsNote(focusedLinkIndex)
                                      && mpBuffer->getLinkIndexAt(mCaretLine, mCaretColumn) == focusedLinkIndex && !mpBuffer->mLinkStore.getLinksConst(focusedLinkIndex).isEmpty();
    if (!activatesFocusedLink && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) && !event->text().isEmpty() && event->text().front().isPrint()) {
        if (mpConsole && mpConsole->mpCommandLine) {
            mpHost->setCaretEnabled(false);
            mpHost->setFocusOnHostActiveCommandLine();
            QKeyEvent newEvent(event->type(), event->key(), event->modifiers(), event->text(), event->isAutoRepeat(), event->count());
            qApp->sendEvent(mpConsole->mpCommandLine, &newEvent);
            return;
        }
        // if not command line ignore
    }

    // deleteLine() can empty the buffer, or shorten it past the caret, without moving the caret
    if (mpBuffer->lineBuffer.isEmpty()) {
        switch (event->key()) {
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Home:
        case Qt::Key_End:
        case Qt::Key_PageUp:
        case Qt::Key_PageDown:
            return;
        default:
            break;
        }
    } else if (mCaretLine >= mpBuffer->lineBuffer.size()) {
        initializeCaret();
    }

    qsizetype newCaretLine = -1;
    qsizetype newCaretColumn = -1;

    auto adjustCaretColumn = [&]() {
        // If the new line is shorter, we need to adjust the column.
        qsizetype newLineLength = mpBuffer->line(newCaretLine).length();
        if (mCaretColumn >= newLineLength) {
            newCaretColumn = newLineLength == 0 ? 0 : newLineLength - 1;

            // Don't overwrite a previously saved old column value. We will want
            // to return to the original column that was selected by the user.
            if (mOldCaretColumn == 0) {
                mOldCaretColumn = mCaretColumn;
            }
        } else if (mOldCaretColumn != 0) {
            if (mOldCaretColumn < newLineLength) {
                // Now that the line is long enough again, restore the old column value.
                newCaretColumn = mOldCaretColumn;
                mOldCaretColumn = 0;
            } else {
                newCaretColumn = newLineLength - 1;
            }
        }
        // setCaretPosition() moves a column inside a character back to its start, so bank the one the user was in
        if (mOldCaretColumn == 0 && characterStart(mpBuffer->line(newCaretLine), static_cast<int>(newCaretColumn)) != newCaretColumn) {
            mOldCaretColumn = newCaretColumn;
        }
    };

    // True when it handed the focus on to the script buttons, which the key press then belongs to
    auto navigateToLink = [&](bool forward) -> bool {
        if (!mpBuffer) {
            return false;
        }
        int outLine = 0;
        int outCol = 0;
        bool wrapped = false;
        const bool found = forward ? mpBuffer->findNextLink(mCaretLine, mCaretColumn, outLine, outCol, &wrapped) : mpBuffer->findPreviousLink(mCaretLine, mCaretColumn, outLine, outCol, &wrapped);
        // Past either end of the links, or with none, the focus goes on to the script buttons instead of wrapping,
        // as a web page's controls follow its links
        if ((!found || wrapped) && !hasOwnCaret && mpHost->mainConsoleView() && mpHost->mainConsoleView()->focusKeyboardButton(forward)) {
            return true;
        }
        if (!found) {
            return false;
        }
        newCaretLine = outLine;
        newCaretColumn = outCol;
        if (wrapped) {
            if (auto* pMudlet = mudlet::self()) {
                QString message;
                if (forward) {
                    //: Screen-reader announcement when forward link navigation (Tab / Ctrl+]) wraps past the last link back to the first
                    message = tr("Wrapping to first link");
                } else {
                    //: Screen-reader announcement when backward link navigation (Shift+Tab / Ctrl+[) wraps past the first link back to the last
                    message = tr("Wrapping to last link");
                }
                pMudlet->announce(message, QString(), true);
            }
        }
        return false;
    };

    // Either end can be a column carried over from another line; mPB is the last QChar selected, so it takes the rest
    // of its character
    auto selectWholeCharacters = [&]() {
        if (mPA.y() >= 0 && mPA.y() < mpBuffer->lineBuffer.size()) {
            mPA.setX(characterStart(mpBuffer->lineBuffer.at(mPA.y()), mPA.x()));
        }
        if (mPB.y() >= 0 && mPB.y() < mpBuffer->lineBuffer.size()) {
            const QString& endLine = mpBuffer->lineBuffer.at(mPB.y());
            if (mPB.x() >= 0 && mPB.x() < endLine.size()) {
                mPB.setX(nextCharacter(endLine, mPB.x()) - 1);
            }
        }
    };

    auto updateSelection = [&](bool useNewColumn) {
        if (QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier) && !mShiftSelection) {
            mShiftSelection = true;
            mDragStart.setY(mCaretLine);
            mDragStart.setX(mCaretColumn);
            mDragSelectionEnd.setY(newCaretLine);
            // Anchor the moving end at the new caret position (mirroring the
            // continuation branch below). Using the old column here made the
            // first Shift+Arrow press produce a zero-width selection, so the
            // selection lagged one character/word behind the caret and an
            // immediate Ctrl+C copied nothing. Guard against the sentinel
            // newCaretColumn (-1) that Shift+Left leaves when the caret is
            // already at the top-left (0, 0), keeping the safe fallback.
            mDragSelectionEnd.setX(useNewColumn && newCaretColumn >= 0 ? newCaretColumn : mCaretColumn);
            unHighlight();
            normaliseSelection();
            selectWholeCharacters();
            highlightSelection();
        } else if (mShiftSelection) {
            if (!QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)) {
                mShiftSelection = false;
                unHighlight();
                mSelectedRegion = QRegion(0, 0, 0, 0);

                // keep cursor position as-is because it is only the selection that should be cleared
                newCaretLine = mCaretLine;
                newCaretColumn = mCaretColumn;
                return;
            }
            mDragSelectionEnd.setY(newCaretLine);
            mDragSelectionEnd.setX(useNewColumn ? newCaretColumn : mCaretColumn);

            unHighlight();
            normaliseSelection();
            selectWholeCharacters();
            highlightSelection();
        }
    };

    const int key = event->key();
    switch (key) {
    case Qt::Key_Up: {
        if (mCaretLine == 0) {
            newCaretLine = mCaretLine;
            newCaretColumn = 0;
        } else {
            newCaretLine = mCaretLine - 1;
            newCaretColumn = mCaretColumn;
        }

        adjustCaretColumn();
        updateSelection(true);
    } break;
    case Qt::Key_Down: {
        int emptyLastLine = mpBuffer->lineBuffer.last().isEmpty();
        if (mCaretLine >= mpBuffer->lineBuffer.length() - 1 - emptyLastLine) {
            newCaretLine = mCaretLine;
            newCaretColumn = mpBuffer->line(mCaretLine).length() - 1;
        } else {
            newCaretLine = mCaretLine + 1;
            newCaretColumn = mCaretColumn;
        }

        adjustCaretColumn();
        updateSelection(true);
    } break;
    case Qt::Key_Left: {
        bool jumpedLines = false;
        if (mCaretColumn > 0) {
            if (QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
                const auto& line = mpBuffer->line(mCaretLine);
                QTextBoundaryFinder finder(QTextBoundaryFinder::Word, line);
                finder.setPosition(mCaretColumn);
                int nextBoundary{};
                QString currentLetter{};

                do {
                    nextBoundary = finder.toPreviousBoundary();
                    currentLetter = line.mid(nextBoundary, 1);
                } while (nextBoundary != 0 && mCtrlSelectionIgnores.contains(currentLetter));

                newCaretLine = mCaretLine;
                newCaretColumn = nextBoundary;
            } else {
                newCaretLine = mCaretLine;
                newCaretColumn = previousCharacter(mpBuffer->lineBuffer.at(mCaretLine), mCaretColumn);
            }
        } else if (mCaretLine > 0) {
            newCaretLine = mCaretLine - 1;
            newCaretColumn = mpBuffer->lineBuffer.at(newCaretLine).length() - 1;
            jumpedLines = true;
        }

        // use newCaretColumn if we jumped lines or the selection extends to the left of the cursor
        const bool selectionBehindCursor = newCaretColumn < mCaretColumn;

        updateSelection(jumpedLines || selectionBehindCursor);
    } break;
    case Qt::Key_Right: {
        bool jumpedLines = false;
        const QString& caretLineText = mpBuffer->lineBuffer.at(mCaretLine);
        const int nextColumn = nextCharacter(caretLineText, mCaretColumn);
        if (nextColumn < caretLineText.length()) {
            if (QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
                const auto& line = mpBuffer->line(mCaretLine);
                QTextBoundaryFinder finder(QTextBoundaryFinder::Word, line);
                finder.setPosition(mCaretColumn);
                int nextBoundary{};
                QString currentLetter{};

                do {
                    nextBoundary = finder.toNextBoundary();
                    currentLetter = line.mid(nextBoundary, 1);
                } while (nextBoundary != line.length() && mCtrlSelectionIgnores.contains(currentLetter));

                nextBoundary = std::min<qsizetype>(nextBoundary, line.length() - 1);
                newCaretColumn = nextBoundary;
                newCaretLine = mCaretLine;
            } else {
                newCaretColumn = nextColumn;
                newCaretLine = mCaretLine;
            }
            // last line of the buffer is empty, so we need to check for that:
        } else if (mCaretLine < (mpBuffer->lineBuffer.length() - 2)) {
            newCaretLine = mCaretLine + 1;
            newCaretColumn = 0;
            jumpedLines = true;
        } else {
            // last line, last character in the buffer
            newCaretLine = mCaretLine;
            newCaretColumn = mCaretColumn;
        }

        // use newCaretColumn if we jumped lines or the selection extends to the right of the cursor
        const bool selectionBehindCursor = newCaretColumn > mCaretColumn;

        updateSelection(jumpedLines || selectionBehindCursor);
    } break;
    case Qt::Key_Home:
        if (QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
            newCaretLine = 0;
            newCaretColumn = 0;
            if (auto* app = mudlet::self()) {
                //: Screen-reader announcement when the user presses Ctrl+Home in caret mode to jump to the start of the buffer
                app->announce(tr("Jumped to start of buffer."), QString(), true);
            }
        } else {
            newCaretColumn = 0;
        }
        newCaretColumn = 0;
        break;
    case Qt::Key_End:
        if (QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
            const int emptyLastLine = mpBuffer->lineBuffer.last().isEmpty() ? 1 : 0;
            // A cleared buffer holds a single empty line, which is both the first and the trailing one
            newCaretLine = std::max(0, static_cast<int>(mpBuffer->lineBuffer.length()) - 1 - emptyLastLine);
            newCaretColumn = std::max(0, static_cast<int>(mpBuffer->lineBuffer[newCaretLine].length()) - 1);
            if (auto* app = mudlet::self()) {
                //: Screen-reader announcement when the user presses Ctrl+End in caret mode to jump to the latest (most recent) content in the buffer
                app->announce(tr("Jumped to latest content."), QString(), true);
            }
        } else {
            newCaretColumn = mpBuffer->lineBuffer.at(mCaretLine).length() - 1;
        }
        break;
    case Qt::Key_PageUp:
        newCaretLine = std::max(mCaretLine - mScreenHeight, 0);
        break;
    case Qt::Key_PageDown:
        newCaretLine = std::min<qsizetype>(mCaretLine + mScreenHeight, mpBuffer->lineBuffer.length() - 2);
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space: {
        int focusedLink = mpBuffer->getFocusedLink();
        if (focusedLink > 0 && mpConsole && !mpBuffer->linkIsNote(focusedLink)) {
            const TConsoleModel::LinkFollowed mayRun = mpConsole->model().linkMayRun(focusedLink);
            if (mayRun == TConsoleModel::LinkFollowed::revealedSpoiler || mayRun == TConsoleModel::LinkFollowed::disabled) {
                forceUpdate();
                return;
            }

            if (mpBuffer->mLinkStore.getLinksConst(focusedLink).isEmpty()) {
                QWidget::keyPressEvent(event);
                return;
            }

            mpConsole->model().runLink(focusedLink, 0, false);
            if (mpBuffer->linkOpensItsMenu(focusedLink)) {
                showLinkMenuAt(focusedLink, caretGlobalPosition(), true);
            }
            return;
        }
        break;
    }
    case Qt::Key_C:
        if (QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
            if (!QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)) {
                slot_copySelectionToClipboard();
            } else {
                slot_copySelectionToClipboardHTML();
            }
        }
        break;
    case Qt::Key_Tab: {
        if (!(event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier))) {
            if (navigateToLink(true)) {
                event->accept();
                return;
            }
        }
        break;
    }
    case Qt::Key_Backtab: {
        if (navigateToLink(false)) {
            event->accept();
            return;
        }
        break;
    }
    // Alternate forward/backward link navigation for cases where Tab or
    // Shift+Tab is consumed by the caret-mode toggle or reassigned by the user.
    case Qt::Key_BracketRight: {
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            if (navigateToLink(true)) {
                event->accept();
                return;
            }
        }
        break;
    }
    case Qt::Key_BracketLeft: {
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            if (navigateToLink(false)) {
                event->accept();
                return;
            }
        }
        break;
    }
    case Qt::Key_Menu: {
        showKeyboardContextMenu();
        return;
    }

    case Qt::Key_F10: {
        // Shift+F10 opens context menu on focused link (standard accessibility shortcut)
        if (event->modifiers() & Qt::ShiftModifier) {
            showKeyboardContextMenu();
            return;
        }
        break;
    }
    }

    // Did the key press change the caret position?
    if (newCaretLine == -1 && newCaretColumn == -1) {
        QWidget::keyPressEvent(event);
        return;
    }

    if (newCaretLine == -1) {
        newCaretLine = mCaretLine;
    }

    if (newCaretColumn == -1) {
        newCaretColumn = mCaretColumn;
    }

    const bool verticalMove = key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_PageUp || key == Qt::Key_PageDown;
    setCaretPosition(newCaretLine, newCaretColumn, verticalMove);
}

int TTextEdit::offsetForPosition(int line, int column) const
{
    int ret = 0;

    for (int i = 0; i < line; i++) {
        // The text() method adds a '\n' to the end of every line, so account
        // for it with the '+ 1' below.
        ret += mpBuffer->line(i).length() + 1;
    }

    ret += column;

    return ret;
}

// Lines lost off the front of a buffer at its limit shift every index down, while mPA and mPB
// stay on the old indexes until getSelectedText() catches them up
int TTextEdit::selectionLinesTrimmed() const
{
    const qsizetype lastLine = mpBuffer->lineBuffer.size() - 1;
    return (mPA.y() > lastLine || mPB.y() > lastLine) ? mpBuffer->mBatchDeleteSize : 0;
}

// The characters of the accessible text the selection covers, 0 for none: a double-click on a
// space or a triple-click on an empty line leaves a region but no cells. mPB is the last selected
// cell, and a whole-line selection leaves it on the newline cell (x == line length), which counts
// only when mPBTakingNewline says so. Walks just the selected lines, so it stays cheap however
// long the buffer is.
int TTextEdit::accessibleSelectionLength() const
{
    if (mSelectedRegion.isEmpty()) {
        return 0;
    }
    const int trimmed = selectionLinesTrimmed();
    const int firstLine = mPA.y() - trimmed;
    const int lastLine = mPB.y() - trimmed;
    const int lineCount = static_cast<int>(std::min(mpBuffer->lineBuffer.size(), static_cast<qsizetype>(mpBuffer->buffer.size())));
    if (firstLine < 0 || firstLine > lastLine || lastLine >= lineCount) {
        return 0;
    }
    const bool takesNewline = mPB == mPBTakingNewline;
    // the text has no newline after its last line
    if (takesNewline && lastLine == lineCount - 1) {
        return 0;
    }
    const int lastLineLength = static_cast<int>(mpBuffer->buffer.at(lastLine).size());
    int length = (takesNewline ? lastLineLength + 1 : std::min(mPB.x() + 1, lastLineLength)) - mPA.x();
    for (int y = firstLine; y < lastLine; ++y) {
        length += mpBuffer->line(y).length() + 1;
    }
    return std::max(length, 0);
}

// Start and one past the end, as the accessible text counts them, or (0, 0) for no selection
std::pair<int, int> TTextEdit::accessibleSelection() const
{
    const int length = accessibleSelectionLength();
    if (length == 0) {
        return {0, 0};
    }
    const int start = offsetForPosition(mPA.y() - selectionLinesTrimmed(), mPA.x());
    return {start, start + length};
}

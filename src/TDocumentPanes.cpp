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

#include "TDocumentPanes.h"

#include "Host.h"
#include "MudletApp.h"
#include "TBuffer.h"
#include "TConsole.h"
#include "TConsoleAnnouncements.h"
#include "TConsoleModel.h"
#include "TDocumentSections.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "TTextEdit.h"
#include "mudlet.h"

#include <QAccessible>
#include <QEvent>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>

#include <algorithm>
#include <limits>
#include <optional>

namespace {

std::optional<bool> switchValue(const QString& value)
{
    const QString word = value.trimmed().toLower();
    if (word == qsl("1") || word == qsl("true") || word == qsl("on") || word == qsl("yes")) {
        return true;
    }
    if (word == qsl("0") || word == qsl("false") || word == qsl("off") || word == qsl("no")) {
        return false;
    }
    return std::nullopt;
}

} // namespace

bool TDocumentPanes::wanted()
{
    QString source;
    QString value;
    if (qEnvironmentVariableIsSet("MUDLET_DOCUMENT_VIEW")) {
        source = qsl("MUDLET_DOCUMENT_VIEW");
        value = qEnvironmentVariable("MUDLET_DOCUMENT_VIEW");
    } else if (QSettings* settings = MudletApp::getQSettings(); settings && settings->contains(qsl("documentView"))) {
        source = qsl("documentView in Mudlet.ini");
        value = settings->value(qsl("documentView")).toString();
    } else {
        return false;
    }
    const std::optional<bool> on = switchValue(value);
    if (!on) {
        qWarning().noquote() << qsl("TDocumentPanes::wanted() - %1 is \"%2\", which is none of 1, true, on, yes, 0, false, off or no, so the view is left to the profile").arg(source, value);
    }
    return on.value_or(false);
}

TDocumentPanes::TDocumentPanes(TConsole* pConsole, QSplitter* pSplitter, QScrollBar* pScrollBar)
: QObject(pConsole)
, mpConsole(pConsole)
, mpSplitter(pSplitter)
, mpScrollBar(pScrollBar)
{
    mpUpper = new TDocumentView(pConsole, pSplitter, false);
    mpLower = new TDocumentView(pConsole, pSplitter, true);
    mpLower->useSectionsOf(*mpUpper);
    // After the views' own connections: their heights are right when the summary is brought into view, and a view
    // that moves the caret off a folded line speaks before the state is said
    connect(&mpUpper->sections(), &TDocumentSections::foldChanged, this, &TDocumentPanes::foldChanged);
    mpUpper->setObjectName(pConsole->mUpperPane->objectName().replace(qsl("upperPane"), qsl("upperDocument")));
    mpLower->setObjectName(pConsole->mLowerPane->objectName().replace(qsl("lowerPane"), qsl("lowerDocument")));
    for (TDocumentView* pView : {mpUpper, mpLower}) {
        pSplitter->addWidget(pView);
        pSplitter->setCollapsible(pSplitter->indexOf(pView), false);
        pView->setFocusProxy(pConsole->mUpperPane->focusProxy());
        pView->hide();
        connect(pView, &TDocumentView::selectionStarted, this, [this, pView]() {
            // Every selection starts with this, so the other view has had nothing to clear since it last came here
            if (mpLastSelected == pView) {
                return;
            }
            TDocumentView* pOther = pView == mpUpper ? mpLower.data() : mpUpper.data();
            if (pOther) {
                pOther->stopDragScroll();
                pOther->clearSelection();
            }
            mpLastSelected = pView;
        });
        connect(pView, &TDocumentView::selectionChanged, this, [this, pView]() {
            TDocumentView* pOther = pView == mpUpper ? mpLower.data() : mpUpper.data();
            if (pOther) {
                pOther->update();
            }
        });
        connect(pView, &TDocumentView::scrollWanted, this, [this](const int pixels) {
            if (pixels < 0) {
                scrollUpPixels(-pixels);
            } else {
                scrollDownPixels(pixels);
            }
        });
    }
    pSplitter->setStretchFactor(pSplitter->indexOf(mpUpper), 6);
    pSplitter->setStretchFactor(pSplitter->indexOf(mpLower), 1);
    mpUpper->installEventFilter(this);
    connect(mpUpper, &TDocumentView::rowWanted, this, &TDocumentPanes::showRow);
    connect(mpUpper, &TDocumentView::scrolled, this, [this]() {
        updateScrollBar();
        if (mShown && mpUpper->atTail()) {
            setCursorLine(mpConsole->buffer.size());
        }
    });
    if (pConsole->mpHost) {
        connect(pConsole->mpHost, &Host::signal_consoleFontChanged, this, &TDocumentPanes::restyle);
    }
}

TDocumentPanes::~TDocumentPanes()
{
    // The splitter owns the views, and may already have deleted them
    delete mpUpper;
    delete mpLower;
}

TDocumentView* TDocumentPanes::upper() const
{
    return mpUpper;
}

TDocumentView* TDocumentPanes::lower() const
{
    return mpLower;
}

void TDocumentPanes::setShown(const bool shown)
{
    if (shown == mShown) {
        return;
    }
    mShown = shown;
    if (shown) {
        mScrollBarConnection = connect(mpScrollBar, &QAbstractSlider::valueChanged, this, &TDocumentPanes::scrollBarMoved);
        mpLower->hide();
        mpUpper->show();
        mpSplitter->refresh();
        restyle();
        mpUpper->scrollToTail();
        afterScroll();
        // What is already on screen is not read out on showing
        mAnnouncedUpTo = mpConsole->buffer.getLastLineNumber() + mpConsole->buffer.linesTrimmedTotal();
        emit splitChanged();
        return;
    }
    closeSplit();
    mpUpper->hide();
    disconnect(mScrollBarConnection);
    mpSplitter->refresh();
    emit splitChanged();
}

int TDocumentPanes::lineHeight() const
{
    return std::max(1, mpUpper->style().bodyLineHeight);
}

bool TDocumentPanes::usesWheel(const bool up) const
{
    if (!mpLower->isHidden() || !mpUpper->atTail()) {
        return true;
    }
    // At the bottom only up goes anywhere, and with all of it on screen a split would only show it twice
    return up && mpUpper->documentHeight() > mpUpper->height();
}

bool TDocumentPanes::scrollUp(const int lines)
{
    if (!usesWheel(true)) {
        return false;
    }
    scrollUpPixels(lines * lineHeight());
    return true;
}

bool TDocumentPanes::scrollDown(const int lines)
{
    const bool scrolledBack = usesWheel(false);
    scrollDownPixels(lines * lineHeight());
    return scrolledBack;
}

void TDocumentPanes::scrollUpPixels(const int pixels)
{
    if (mpLower->isHidden()) {
        openSplit();
        // The lower pane now covers what the player was reading at the bottom, so that goes up above it
        mpUpper->scrollByPixels(-(mpLower->height() + pixels));
    } else {
        mpUpper->scrollByPixels(-pixels);
    }
    afterScroll();
}

void TDocumentPanes::scrollDownPixels(const int pixels)
{
    mpUpper->scrollByPixels(pixels);
    // Within the lower pane's height of the end, the two panes would show the same text
    if (!mpLower->isHidden() && (mpUpper->atTail() || mpUpper->scrollOffset() + mpLower->height() >= mpUpper->maximumScrollOffset())) {
        closeSplit();
        mpUpper->scrollToTail();
    }
    afterScroll();
}

// As the grid has it: the line before `line` goes at the bottom, and the buffer's cursor is left on `line`
void TDocumentPanes::scrollTo(const int line, const int column)
{
    TBuffer& buffer = mpConsole->buffer;
    if (line > buffer.getLastLineNumber()) {
        clearSplit();
        return;
    }
    openSplit();
    mpUpper->scrollToRow(std::max(0, line - 1), column);
    if (mpUpper->atTail()) {
        clearSplit();
        return;
    }
    setCursorLine(line);
    updateScrollBar();
}

void TDocumentPanes::revealRow(const int row)
{
    mpUpper->sections().reveal(mpConsole->buffer, row);
}

void TDocumentPanes::showRow(const int row, const int column)
{
    if (!mShown || row < 0 || row >= static_cast<int>(mpConsole->buffer.lineBuffer.size())) {
        return;
    }
    mpUpper->sections().reveal(mpConsole->buffer, row);
    auto span = mpUpper->rowSpan(row);
    // A row taller than the pane cannot have both its ends on screen, so the caret's own line is what is shown
    if (column >= 0 && span.second - span.first > mpUpper->height()) {
        span = mpUpper->rowSpan(row, column);
    }
    const auto [top, bottom] = span;
    const qint64 offset = mpUpper->scrollOffset();
    if (top >= offset && bottom <= offset + mpUpper->height()) {
        return;
    }
    if (top < offset) {
        if (mpLower->isHidden()) {
            openSplit();
        }
        mpUpper->scrollToOffset(top);
        afterScroll();
        return;
    }
    mpUpper->scrollToOffset(bottom - mpUpper->height());
    if (mpUpper->atTail()) {
        clearSplit();
        return;
    }
    afterScroll();
}

void TDocumentPanes::clearSplit()
{
    closeSplit();
    mpUpper->scrollToTail();
    afterScroll();
}

void TDocumentPanes::openSplit()
{
    if (!mpLower->isHidden()) {
        return;
    }
    mpLower->show();
    mpSplitter->refresh();
    emit splitChanged();
    if (!mSplitSized) {
        // The first time, as the grid's panes start; after that the splitter keeps the size the player dragged it to
        mSplitSized = true;
        QList<int> sizes = mpSplitter->sizes();
        const int upperIndex = mpSplitter->indexOf(mpUpper);
        const int lowerIndex = mpSplitter->indexOf(mpLower);
        const int total = sizes.at(upperIndex) + sizes.at(lowerIndex);
        sizes[upperIndex] = total * 3 / 4;
        sizes[lowerIndex] = total - sizes.at(upperIndex);
        mpSplitter->setSizes(sizes);
        mpSplitter->refresh();
    }
    mpLower->showNewLines();
    mpLower->scrollToTail();
    reportSize();
}

void TDocumentPanes::closeSplit()
{
    if (mpLower->isHidden()) {
        return;
    }
    mpLower->hide();
    mpSplitter->refresh();
    reportSize();
    emit splitChanged();
}

bool TDocumentPanes::followsNewLines() const
{
    return mpUpper->atTail() && mpLower->isHidden();
}

int TDocumentPanes::pageRows() const
{
    return std::max(1, mpUpper->height() / lineHeight());
}

QSize TDocumentPanes::nominalGridSize() const
{
    const TDocumentStyle& style = mpUpper->style();
    int height = mpUpper->height();
    if (!mpLower->isHidden()) {
        height += mpLower->height() + mpSplitter->handleWidth();
    }
    return QSize(style.monoCellWidth > 0 ? mpUpper->width() / style.monoCellWidth : 0, style.monoCellHeight > 0 ? height / style.monoCellHeight : 0);
}

void TDocumentPanes::afterScroll()
{
    setCursorLine(mpUpper->atTail() ? mpConsole->buffer.size() : mpUpper->lastVisibleRow() + 1);
    updateScrollBar();
}

void TDocumentPanes::setCursorLine(const int line)
{
    mpConsole->buffer.mCursorY = line;
    mpConsole->model().mUpperPaneCursorY = line;
}

bool TDocumentPanes::copySelection()
{
    TDocumentView* pView = mpLastSelected ? mpLastSelected.data() : mpUpper.data();
    return pView && pView->copySelection();
}

void TDocumentPanes::copySelectionToSearchBar()
{
    if (TDocumentView* pView = mpLastSelected ? mpLastSelected.data() : mpUpper.data()) {
        pView->copySelectionToSearchBar();
    }
}

void TDocumentPanes::clearSelection()
{
    mpUpper->clearSelection();
    mpLower->clearSelection();
}

void TDocumentPanes::updateScrollBar()
{
    if (!mShown || !mpScrollBar) {
        return;
    }
    mUpdatingScrollBar = true;
    const qint64 maximum = std::min<qint64>(mpUpper->maximumScrollOffset(), std::numeric_limits<int>::max());
    mpScrollBar->setRange(0, static_cast<int>(maximum));
    mpScrollBar->setPageStep(mpUpper->height());
    mpScrollBar->setSingleStep(lineHeight());
    mpScrollBar->setValue(static_cast<int>(std::min<qint64>(mpUpper->scrollOffset(), maximum)));
    mUpdatingScrollBar = false;
}

void TDocumentPanes::scrollBarMoved(const int value)
{
    if (mUpdatingScrollBar) {
        return;
    }
    if (value >= mpScrollBar->maximum()) {
        clearSplit();
        return;
    }
    openSplit();
    mpUpper->scrollToOffset(value);
    afterScroll();
}

void TDocumentPanes::showNewLines()
{
    if (!mShown) {
        return;
    }
    mpUpper->showNewLines();
    mpLower->showNewLines();
    if (mpUpper->atTail()) {
        setCursorLine(mpConsole->buffer.size());
    }
    announceNewLines();
}

namespace {

// Rows from first up to but not including end as they are read out: without those a folded section hides, and with
// its state after a folded section's summary
QString spokenRows(const TBuffer& buffer, TDocumentSections& sections, const int first, const int end)
{
    QString lines;
    for (int row = first; row < end; ++row) {
        if (sections.hidden(buffer, row)) {
            continue;
        }
        QString spoken = buffer.spokenLine(row);
        if (row == buffer.paragraphLast(row) && sections.folded(buffer, buffer.paragraphHead(row))) {
            spoken = TDocumentSections::spokenFoldedSummary(spoken);
        }
        lines.append(spoken);
        if (!spoken.isEmpty() || buffer.lineBuffer.value(row).isEmpty()) {
            lines.append(QChar::LineFeed);
        }
    }
    return lines.trimmed();
}

} // namespace

bool TDocumentPanes::readOut(const int row) const
{
    return row + mpConsole->buffer.linesTrimmedTotal() < mAnnouncedUpTo;
}

void TDocumentPanes::announceNewLines()
{
    TBuffer& buffer = mpConsole->buffer;
    const qint64 trimmed = buffer.linesTrimmedTotal();
    const int lastLine = buffer.getLastLineNumber();
    const int previous = static_cast<int>(std::max<qint64>(0, mAnnouncedUpTo - trimmed));
    mAnnouncedUpTo = lastLine + trimmed;
    if (!mpConsole->mpHost || !consoleAnnouncements::wanted(*mpConsole->mpHost, mpConsole->getType() == TConsole::MainConsole)) {
        return;
    }
    TDocumentSections& sections = mpUpper->sections();
    bool sectioned = false;
    for (int row = previous; sections.any(buffer) && row < lastLine && !sectioned; ++row) {
        const TMarkdownBlock* block = buffer.markdownBlock(row);
        sectioned = block && block->sectionId != 0;
    }
    if (sectioned) {
        if (TLuaInterpreter::speechSilenced()) {
            return;
        }
        if (const QString lines = spokenRows(buffer, sections, previous, lastLine); !lines.isEmpty()) {
            mudlet::self()->announce(lines, QString(), true);
        }
        return;
    }
    // A removal moves the caret of the view it is raised on to the end: the live one, as on the grid
    consoleAnnouncements::announceNewLines(mpLower->isVisible() ? mpLower.data() : mpUpper.data(), buffer, previous, lastLine);
}

void TDocumentPanes::foldChanged(const qint64 summaryLineId)
{
    const TBuffer& buffer = mpConsole->buffer;
    TDocumentSections& sections = mpUpper->sections();
    const qint64 row = summaryLineId - buffer.linesTrimmedTotal();
    if (!mShown || row < 0 || row >= buffer.lineBuffer.size() || !sections.summary(buffer, static_cast<int>(row))) {
        return;
    }
    // At the newest text the view would stay there, and a section longer than the window would open with its summary
    // and first lines already gone off the top
    if (!sections.folded(buffer, static_cast<int>(row))) {
        showRow(static_cast<int>(row), -1);
    }
    announceFold(static_cast<int>(row));
}

void TDocumentPanes::announceFold(const int summary)
{
    Host* pHost = mpConsole->mpHost;
    if (!QAccessible::isActive() || !pHost || mudlet::self()->getActiveHost() != pHost) {
        return;
    }
    const TBuffer& buffer = mpConsole->buffer;
    TDocumentSections& sections = mpUpper->sections();
    const bool folded = sections.folded(buffer, summary);
    QString said = TDocumentSections::spokenState(folded);
    // The state answers the key or the click; the lines an unfolding shows are text not yet heard, read as arriving
    // text is, and so only for a player who has that read
    if (!folded && !TLuaInterpreter::speechSilenced() && consoleAnnouncements::wanted(*pHost, mpConsole->getType() == TConsole::MainConsole)) {
        if (const QString lines = spokenRows(buffer, sections, buffer.paragraphLast(summary) + 1, sections.lastRowOf(buffer, summary) + 1); !lines.isEmpty()) {
            said += QChar::LineFeed + lines;
        }
    }
    mudlet::self()->announce(said, QString(), true);
}

void TDocumentPanes::dropLayouts()
{
    mpUpper->dropLayouts();
    mpLower->dropLayouts();
}

void TDocumentPanes::contentEdited()
{
    mpUpper->contentEdited();
    mpLower->contentEdited();
}

void TDocumentPanes::forceUpdate()
{
    mpUpper->update();
    mpLower->update();
}

void TDocumentPanes::rowsChanged(const int firstRow, const int lastRow)
{
    mpUpper->rowsChanged(firstRow, lastRow);
    mpLower->rowsChanged(firstRow, lastRow);
}

void TDocumentPanes::restyle()
{
    mpUpper->restyle();
    mpLower->restyle();
    reportSize();
}

void TDocumentPanes::reportSize()
{
    // A console hidden by a tab switch keeps views of a size the window may no longer have; it is told the size it
    // comes back to instead, and its views report again on being shown
    if (!mShown || !mpConsole || mpConsole->isHidden()) {
        return;
    }
    mpConsole->model().mGridSize = mpUpper->nominalGridSize();
    const QSize grid = nominalGridSize();
    if (mpConsole->getType() == TConsole::MainConsole && mpConsole->mpHost && grid.width() > 0 && grid.height() > 0) {
        mpConsole->mpHost->setScreenDimensions(grid.width(), grid.height());
        mpConsole->mpHost->updateDisplayDimensions();
    }
    mpConsole->raiseMudletResizeEvent();
}

bool TDocumentPanes::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == mpUpper && event->type() == QEvent::Resize) {
        // After the view has taken its new size, which the event has already given it
        QMetaObject::invokeMethod(this, &TDocumentPanes::reportSize, Qt::QueuedConnection);
    }
    return QObject::eventFilter(watched, event);
}

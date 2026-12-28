/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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

#include "THeadlessSession.h"

#include "Host.h"
#include "MudletApp.h"
#include "TConsoleModel.h"
#include "TLabelModel.h"
#include "TNullConsoleFrontend.h"
#include "TWindowRegistry.h"

#include <QFile>
#include <QPointer>

#include <utility>

std::optional<THeadlessSession::Link> THeadlessSession::link(const int id) const
{
    return windowLink(qsl("main"), id);
}

std::optional<THeadlessSession::Link> THeadlessSession::windowLink(const QString& window, const int id) const
{
    const TConsoleModel* pModel = windowTextModel(window);
    if (!pModel || !pModel->buffer.linkHeld(id)) {
        return std::nullopt;
    }
    const TConsoleModel& model = *pModel;
    const TBuffer& buffer = model.buffer;
    const TLinkStore& store = buffer.mLinkStore;
    const Mudlet::HyperlinkStyling styling = buffer.getEffectiveHyperlinkStyling(id);
    Link link;
    link.tooltip = store.tooltip(id);
    link.menu = store.opensMenu(id);
    link.menuTitle = styling.menuTitle;
    for (const TLinkStore::MenuItem& item : store.menuItems(id)) {
        link.items.append({item.label, item.enabled, item.separator});
    }
    link.spoiler = styling.isSpoiler;
    link.revealed = styling.isSpoiler && !buffer.isSpoilerUnrevealed(id);
    link.disabled = styling.selection.disabled || buffer.linkIsNote(id);
    link.concealed = model.mHyperlinkVisibilityManager.isLinkConcealed(id);
    link.visited = buffer.isLinkVisited(id);
    link.selected = buffer.isLinkSelected(id);
    // As TBuffer::drawingOf() turns the style into what goes on the characters
    if (styling.hasCustomStyling) {
        if (styling.hasForegroundColor) {
            link.foreground = styling.foregroundColor;
        }
        if (styling.hasBackgroundColor) {
            link.background = styling.backgroundColor;
        }
        TextStyles styles;
        const auto give = [&styles, &link](const TextStyle style, const bool names, const bool on) {
            if (names || on) {
                link.stylesGiven.setFlag(style);
                styles.setFlag(style, on);
            }
        };
        give(TextStyle::Bold, styling.namesBold, styling.isBold);
        give(TextStyle::Italic, styling.namesItalic, styling.isItalic);
        give(TextStyle::Underline, styling.namesUnderline, styling.isUnderlined);
        give(TextStyle::Overline, styling.namesOverline, styling.isOverlined);
        give(TextStyle::StrikeOut, styling.namesStrikeOut, styling.isStrikeOut);
        if (link.stylesGiven.toInt()) {
            link.styles = styles;
        }
    }
    return link;
}

THeadlessSession::LinkResult THeadlessSession::followLink(const int link, const std::optional<int> item)
{
    return followWindowLink(qsl("main"), link, item);
}

THeadlessSession::LinkResult THeadlessSession::followWindowLink(const QString& window, const int link, const std::optional<int> item)
{
    if (!usable()) {
        return LinkResult::refused;
    }
    TConsoleModel* pModel = windowTextModel(window);
    // Each console numbers its links apart, so the menu must have opened on this link of this one
    const MenuOpen menuOpen = std::exchange(mLinkWithMenuOpen, {});
    const bool selectionApplied = item && pModel && menuOpen.console == &pModel->mNotifier && menuOpen.link == link && menuOpen.issue == pModel->buffer.mLinkStore.issueOf(link);
    if (!pModel || !pModel->buffer.linkHeld(link)) {
        return LinkResult::unknown;
    }
    TConsoleModel& model = *pModel;
    const TLinkStore& store = model.buffer.mLinkStore;
    const QList<TLinkStore::MenuItem> items = store.menuItems(link);
    if (item && (*item < 0 || *item >= items.size())) {
        // A pick the menu could not have made leaves it open
        mLinkWithMenuOpen = menuOpen;
        return LinkResult::noSuchItem;
    }
    // Its characters are blanked and carry no link, so no click reaches it
    if (model.mHyperlinkVisibilityManager.isLinkConcealed(link)) {
        return LinkResult::concealed;
    }
    switch (model.linkMayRun(link)) {
    case TConsoleModel::LinkFollowed::ran:
        // As in the GUI, which takes no click or key on a note
        if (model.buffer.linkIsNote(link)) {
            return LinkResult::disabled;
        }
        break;
    case TConsoleModel::LinkFollowed::revealedSpoiler:
        return LinkResult::revealedSpoiler;
    case TConsoleModel::LinkFollowed::disabled:
        return LinkResult::disabled;
    case TConsoleModel::LinkFollowed::unknown:
        return LinkResult::unknown;
    }
    // A left click runs the first item whatever it holds, except on a local: link with a menu, where it runs nothing;
    // the GUI's menu greys out an item with nothing to run
    const bool fromMenu = item && store.opensMenu(link);
    if (fromMenu && !items.at(*item).enabled) {
        mLinkWithMenuOpen = menuOpen;
        return LinkResult::disabled;
    }
    if (model.gmcpCannotSend(link, item.value_or(0), fromMenu)) {
        return LinkResult::gmcpOff;
    }
    QString errorText;
    const auto errorCapture = connect(mpHost, &Host::signal_errorConsolePrint, this, [&errorText](const QString& text) {
        errorText = text;
    });
    const QPointer<THeadlessSession> self(this);
    const bool ran = model.runLink(link, item.value_or(0), fromMenu, selectionApplied);
    disconnect(errorCapture);
    if (ran) {
        if (self && mpHost && !item && model.buffer.linkOpensItsMenu(link)) {
            mLinkWithMenuOpen = {&model.mNotifier, link, store.issueOf(link)};
        }
        return LinkResult::ran;
    }
    if (self) {
        mErrorString = luaErrorOf(errorText);
    }
    return LinkResult::failed;
}

THeadlessSession::LinkResult THeadlessSession::followLabelLink(const QString& label, const QString& href)
{
    if (!usable()) {
        return LinkResult::refused;
    }
    auto* pView = dynamic_cast<TNullConsoleFrontend*>(mpHost->consoleFrontend());
    TLabelModel* pModel = pView && pView->labelRecord(label) ? mpHost->windowRegistry().labelModel(label) : nullptr;
    if (!pModel) {
        //: Error from a frontend with no window asked to follow a link in a label that the profile does not have; %1 is the name it gave
        mErrorString = tr("The profile has no label called \"%1\".").arg(label);
        return LinkResult::unknown;
    }
    // Only a link the label shows can be clicked; a pixmap or movie empties the text, and its links with it. Unlike
    // TLabel, also one while containsAnchorTag() finds no anchor, as an app drawing every link Qt reads shows it
    if (!TLabelModel::linkTargets(pModel->mText).contains(href)) {
        //: Error from a frontend with no window asked to follow a link in a label whose text has no link to that address; %1 is the label's name, %2 the link it gave
        mErrorString = tr("The label \"%1\" has no link to \"%2\".").arg(label, href);
        return LinkResult::unknown;
    }
    if (pModel->mClickThrough) {
        //: Error from a frontend with no window asked to follow a link in a label that passes clicks through to what is under it; %1 is the label's name
        mErrorString = tr("The label \"%1\" lets clicks through, so none reaches its links.").arg(label);
        return LinkResult::unknown;
    }
    // The GUI puts a prompt: link's text in its hidden-input box while the game hides what is typed; with no window
    // there is no such box, and the main command line takes nothing then, so the link is not followed at all
    if (mpHost->passwordEntryWanted() && TLabelModel::linkScheme(href) == qsl("prompt")) {
        //: Error from a frontend with no window asked to follow a prompt: link in a label, which puts text on the input line, while the game hides what is typed, as for a password
        mErrorString = tr("The game is hiding input, so the link's text was not put on the input line.");
        return LinkResult::failed;
    }
    // Its text is restyled only while containsAnchorTag() finds an anchor in it, so no link is marked visited otherwise
    if (TLabelModel::containsAnchorTag(pModel->mText)) {
        pView->visitLabelLink(label, href);
    }
    QString errorText;
    const auto errorCapture = connect(mpHost, &Host::signal_errorConsolePrint, this, [&errorText](const QString& text) {
        errorText = text;
    });
    const QPointer<THeadlessSession> self(this);
    // The Lua a link runs may delete the label, so the model is not read again after this
    const TLabelModel::LinkFollowed followed = pModel->followLink(href);
    disconnect(errorCapture);
    switch (followed) {
    case TLabelModel::LinkFollowed::sent:
    case TLabelModel::LinkFollowed::prompted:
    case TLabelModel::LinkFollowed::opened:
    case TLabelModel::LinkFollowed::ran:
        return LinkResult::ran;
    case TLabelModel::LinkFollowed::notOpened:
    case TLabelModel::LinkFollowed::notRun:
    case TLabelModel::LinkFollowed::failed:
        break;
    }
    if (self) {
        if (followed == TLabelModel::LinkFollowed::notOpened) {
            //: Error from a frontend with no window that followed a web link in a label which no application on the system opened; %1 is the link
            mErrorString = tr("Nothing opened the web link \"%1\".").arg(href.trimmed());
        } else {
            mErrorString = luaErrorOf(errorText);
        }
    }
    return LinkResult::failed;
}

void THeadlessSession::connectLinkRelays(Host* pHost, const unsigned int run)
{
    mChangedLinks.clear();
    mChangedLinkIds.clear();
    mLinksChangedPending = false;
    mDeliveredTimeStampsShown.reset();
    connect(
            &pHost->mainConsoleModel().mNotifier,
            &TConsoleModelNotifier::timeStampsToggled,
            this,
            [this, run]() {
                // A shutdown() runs the event loop as the profiles close
                if (mShuttingDown || run != mRun || !mpHost || !mDeliveredTimeStampsShown) {
                    return;
                }
                const bool shown = timeStampsShown();
                if (shown == *mDeliveredTimeStampsShown) {
                    return;
                }
                mDeliveredTimeStampsShown = shown;
                const QString profile = mProfileName;
                emit timeStampsShownChanged(profile, shown);
            },
            Qt::QueuedConnection);
    connect(&pHost->mainConsoleModel().mNotifier, &TConsoleModelNotifier::linkChanged, this, [this, run](const int linkIndex) {
        if (run != mRun) {
            return;
        }
        if (!mChangedLinkIds.contains(linkIndex)) {
            mChangedLinkIds.insert(linkIndex);
            mChangedLinks.append(linkIndex);
        }
        if (!mLinksChangedPending) {
            mLinksChangedPending = true;
            QMetaObject::invokeMethod(
                    this,
                    [this, run]() {
                        sendLinksChanged(run);
                    },
                    Qt::QueuedConnection);
        }
    });
}

void THeadlessSession::sendLinksChanged(const unsigned int run)
{
    // A later run gathers its own
    if (run != mRun) {
        return;
    }
    mLinksChangedPending = false;
    mChangedLinkIds.clear();
    const QList<int> links = std::exchange(mChangedLinks, {});
    // A shutdown() runs the event loop as the profiles close
    if (mShuttingDown || !mpHost || links.isEmpty()) {
        return;
    }
    const QString profile = mProfileName;
    emit linksChanged(profile, links);
}

bool THeadlessSession::timeStampsShown() const
{
    return mpHost && mpHost->mainConsoleModel().mShowTimeStamps;
}

bool THeadlessSession::setTimeStampsShown(const bool shown)
{
    if (!usable()) {
        return false;
    }
    mpHost->setWindowTimeStamps(qsl("main"), shown);
    // Host only warns where the choice could not be saved; the next load reads whether this exists
    const QString saved = MudletApp::getMudletPath(enums::profileDataItemPath, mpHost->getName(), qsl("autotimestamp"));
    if (QFile::exists(saved) != shown) {
        //: Error from a frontend with no window that showed or hid the main console's timestamps, as the GUI's timestamp button does, but could not save that for the profile's next load
        mErrorString = tr("The timestamps were shown or hidden, but that could not be saved for the profile's next load.");
        return false;
    }
    return true;
}

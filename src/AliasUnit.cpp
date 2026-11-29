/***************************************************************************
 *   Copyright (C) 2008-2012 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2022-2024, 2026 by Stephen Lyons                        *
 *                                               - slysven@virginmedia.com *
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


#include "AliasUnit.h"

#include "Host.h"
#include "TAlias.h"
#include "TLuaInterpreter.h"
#include "Tree.h"
#include "utils.h"

#include <memory>

#include <QDebug>
#include <QLatin1String>
#include <QMutableSetIterator>
#include <QScopeGuard>
#include <QStringList>

#include <functional>
#include <utility>

/* We need an explicit constructor in this file as the Host class is forward
 * declared in the header file and it is problematic to define any dereferencing
 * of it there:*/
AliasUnit::AliasUnit(Host* pHost)
: mpHost(pHost)
{
}

AliasUnit::~AliasUnit()
{
    // Set mpHost to null on all aliases (including children) to prevent them from trying to
    // unregister themselves during destruction (which would modify the list
    // we're iterating over and cause iterator invalidation)
    for (auto alias : mAliasRootNodeList) {
        alias->mpHost = nullptr;
        // Also set mpHost to null on all children recursively
        std::function<void(TAlias*)> nullifyChildren = [&nullifyChildren](TAlias* a) {
            for (auto* childNode : *a->mpMyChildrenList) {
                auto* child = static_cast<TAlias*>(childNode);
                child->mpHost = nullptr;
                nullifyChildren(child);
            }
        };
        nullifyChildren(alias);
    }
    for (auto alias : mAliasRootNodeList) {
        delete alias;
    }
}

void AliasUnit::_uninstall(TAlias* pChild, const QString& packageName)
{
    std::list<Tree<TAlias>*>* childrenList = pChild->mpMyChildrenList;
    for (auto* aliasNode : *childrenList) {
        auto* alias = static_cast<TAlias*>(aliasNode);
        _uninstall(alias, packageName);
        uninstallList.append(alias);
    }
}


void AliasUnit::uninstall(const QString& packageName)
{
    for (auto rootAlias : mAliasRootNodeList) {
        if (rootAlias->mPackageName == packageName) {
            _uninstall(rootAlias, packageName);
            uninstallList.append(rootAlias);
        }
    }
    // Re-entrant uninstall (#9337): an alias's own script (e.g. uninstallPackage())
    // is removing its package while match()/processDataStream() are still on the
    // stack for that alias. Deleting now would be a use-after-free, so defer to
    // doCleanup() at depth 0. Deactivating is enough to stop them firing for the
    // rest of this pass: processDataStream()'s loop skips deactivated items and
    // match() returns early on !isActive() for those reached via a parent.
    if (mProcessingDepth > 0) {
        for (auto alias : uninstallList) {
            alias->setIsActive(false);
            mCleanupSet.remove(alias); // keep the two deferred-delete paths disjoint
        }
        return;
    }
    for (auto& alias : uninstallList) {
        // in case the alias was also queued for the markCleanup()/doCleanup()
        // path - deleting it here would otherwise leave a dangling pointer there:
        mCleanupSet.remove(alias);
        delete alias;
    }
    uninstallList.clear();
}

void AliasUnit::compileAll()
{
    // Switched off ones as well: a reset has just closed the Lua state their
    // compiled functions lived in, and switching one back on later does
    // not compile it again
    for (auto alias : mAliasRootNodeList) {
        alias->compileAll();
    }
}

void AliasUnit::resetStats()
{
    statsItemsTotal = 0;
    statsTempItems = 0;
    statsActiveItems = 0;
}

void AliasUnit::addAliasRootNode(TAlias* pT, int parentPosition, int childPosition, bool moveAlias)
{
    if (!pT) {
        return;
    }
    if (!pT->getID()) {
        pT->setID(getNewID());
    }
    if ((parentPosition == -1) || (childPosition >= static_cast<int>(mAliasRootNodeList.size()))) {
        listRootNode(pT, mAliasRootNodeList.end());
    } else {
        // insert item at proper position
        int cnt = 0;
        for (auto it = mAliasRootNodeList.begin(); it != mAliasRootNodeList.end(); it++) {
            if (cnt >= childPosition) {
                listRootNode(pT, it);
                break;
            }
            cnt++;
        }
    }

    if (!moveAlias) {
        mAliasMap.insert(pT->getID(), pT);
    }
}

void AliasUnit::reParentAlias(int childID, int oldParentID, int newParentID, int parentPosition, int childPosition)
{
    TAlias* pOldParent = getAliasPrivate(oldParentID);
    TAlias* pNewParent = getAliasPrivate(newParentID);
    TAlias* pChild = getAliasPrivate(childID);

    if (!pChild) {
        return;
    }

    if (pOldParent) {
        pOldParent->popChild(pChild);
    } else {
        unlistRootNode(pChild);
    }

    if (pNewParent) {
        pNewParent->addChild(pChild, parentPosition, childPosition);
        pChild->setParent(pNewParent);
    } else {
        pChild->Tree<TAlias>::setParent(nullptr);
        addAliasRootNode(pChild, parentPosition, childPosition, true);
    }

    // The profile save skips a top-level module member and the module save only walks its own
    // folder, so an item moved out of a module that kept the mark would be saved nowhere
    pChild->updateModuleMembership();
}

void AliasUnit::reParentAlias(int childID, int oldParentID, int newParentID, TreeItemInsertMode mode, int position)
{
    if (mode == TreeItemInsertMode::Append) {
        reParentAlias(childID, oldParentID, newParentID, -1, -1);
    } else {
        // AtPosition mode - use 0 for parentPosition to enable position-based insertion
        reParentAlias(childID, oldParentID, newParentID, 0, position);
    }
}

void AliasUnit::removeAliasRootNode(TAlias* pT)
{
    if (!pT) {
        return;
    }
    // Names are not unique - the lookup table is a QMultiMap - so drop this one
    // alias' entry rather than every entry filed under the name. The
    // single-argument remove() used to be taken for temporary aliases, which
    // evicted live same-named aliases and left them unreachable by name for the
    // rest of the session
    mLookupTable.remove(pT->getName(), pT);
    mAliasMap.remove(pT->getID());
    unlistRootNode(pT);
}

void AliasUnit::listRootNode(TAlias* pT, std::list<TAlias*>::iterator before)
{
    if (!mRootNodePositions.contains(pT)) {
        mRootNodePositions.insert(pT, mAliasRootNodeList.insert(before, pT));
    }
}

void AliasUnit::unlistRootNode(TAlias* pT)
{
    const auto position = mRootNodePositions.constFind(pT);
    if (position != mRootNodePositions.cend()) {
        mAliasRootNodeList.erase(position.value());
        mRootNodePositions.erase(position);
    }
}

void AliasUnit::removeAllTempAliases()
{
    for (auto alias : mAliasRootNodeList) {
        if (alias->isTemporary()) {
            alias->setIsActive(false);
            markCleanup(alias);
        }
    }
}

TAlias* AliasUnit::getAlias(int id)
{
    if (mAliasMap.find(id) != mAliasMap.end()) {
        return mAliasMap.value(id);
    }
    return nullptr;
}

TAlias* AliasUnit::getAliasPrivate(int id)
{
    if (mAliasMap.find(id) != mAliasMap.end()) {
        return mAliasMap.value(id);
    }
    return nullptr;
}

bool AliasUnit::registerAlias(TAlias* pT)
{
    if (!pT) {
        return false;
    }

    if (pT->getParent()) {
        addAlias(pT);
        return true;
    }
    addAliasRootNode(pT);
    return true;
}

void AliasUnit::unregisterAlias(TAlias* pT)
{
    if (!pT) {
        return;
    }
    if (pT->getParent()) {
        removeAlias(pT);
        return;
    }
    removeAliasRootNode(pT);
}


void AliasUnit::addAlias(TAlias* pT)
{
    if (!pT) {
        return;
    }

    if (!pT->getID()) {
        pT->setID(getNewID());
    }

    mAliasMap.insert(pT->getID(), pT);
}

void AliasUnit::removeAlias(TAlias* pT)
{
    if (!pT) {
        return;
    }
    // see removeAliasRootNode(): one entry, not every same-named one
    mLookupTable.remove(pT->getName(), pT);

    mAliasMap.remove(pT->getID());
}


int AliasUnit::getNewID()
{
    return ++mMaxID;
}

bool AliasUnit::processDataStream(const QString& data)
{
    // Dropped rather than sent: every sibling expansion still pending would otherwise reach
    // the game as a command of its own
    if (mRunawayExpansionStopped) {
        return true;
    }
    if (mProcessingDepth >= scmMaxProcessingDepth) {
        mRunawayExpansionStopped = true;
        qWarning().nospace() << "AliasUnit::processDataStream(...) aborting: alias processing recursion reached the limit of " << scmMaxProcessingDepth
                             << " - probably an alias that expands into itself.";
        //: %1 is the command being expanded, %2 the depth limit. Shown in the game window when an alias keeps expanding into itself
        mpHost->postMessage(tr("[ ERROR ] - Alias processing stopped to prevent a crash: \"%1\" was expanded by an alias %2 times in a row, each time producing a command that matched an alias "
                               "again. It goes to the game unexpanded, and any other command an alias expands further along that chain is discarded. Send from "
                               "the alias with send() rather than expandAlias(), or give it a pattern that does not match what it sends.")
                                    .arg(data, QString::number(scmMaxProcessingDepth)));
        return false;
    }

    TLuaInterpreter* Lua = mpHost->getLuaInterpreter();
    if (Lua->buildingCaptureTables()) {
        qWarning().nospace() << "AliasUnit::processDataStream(...) WARNING - not expanding " << data
                             << " as a garbage collection finaliser sent it while the capture tables were being built; it goes to the game unexpanded.";
        return false;
    }
    Lua->setExpandedCommand(data);
    bool state = false;
    //Using copy fixes https://github.com/Mudlet/Mudlet/issues/4297
    const std::vector<TAlias*> copyOfNodeList(mAliasRootNodeList.cbegin(), mAliasRootNodeList.cend());
    // Encoded once for every alias; matching has always stopped at a NUL in the command
    QByteArray haystack = data.toUtf8();
    haystack.truncate(qstrlen(haystack.constData()));

    mProcessingDepth++;
    const auto processingGuard = qScopeGuard([this, Lua] {
        mProcessingDepth--;
        Q_ASSERT(mProcessingDepth >= 0);
        if (mProcessingDepth <= 1) {
            mRunawayExpansionStopped = false;
        }
        Lua->settleCommandAfterAliasPass();
        if (mProcessingDepth == 0) {
            doCleanup();
        }
    });

    for (auto alias : copyOfNodeList) {
        if (!alias->isActive() && !alias->shouldBeActive()) {
            continue;
        }
        // = data.replace( "\n", "" );
        if (alias->match(haystack)) {
            state = true;
        }
    }

    // the idea to get "command" after alias processing is finished and send its value
    // was too difficult for users because if multiple alias change the value of command it becomes too difficult to handle for many users
    // it's easier if we simply intercepts the command and hand responsibility for
    // sending a command to the user scripts.
    //data = Lua->get_lua_string( lua_command_string );
    return state;
}

static void hashPreviewState(const TAlias* pAlias, size_t& seed)
{
    if (!pAlias->mpMyChildrenList) {
        return;
    }
    // Contents rather than addresses, which the allocator reuses; the child count pins down the tree's shape
    seed = qHashMulti(seed,
                      pAlias->isActive(),
                      pAlias->shouldBeActive(),
                      pAlias->isFolder(),
                      pAlias->mpRegex.isNull(),
                      pAlias->mRegexJitCompiled,
                      pAlias->mRegexCode,
                      pAlias->mName,
                      pAlias->mpMyChildrenList->size());
    for (const auto* child : *pAlias->mpMyChildrenList) {
        hashPreviewState(static_cast<const TAlias*>(child), seed);
    }
}

// Everything previewMatches() depends on besides the command
size_t AliasUnit::previewStateHash() const
{
    size_t seed = 0;
    for (const auto* alias : mAliasRootNodeList) {
        hashPreviewState(alias, seed);
    }
    return seed;
}

std::vector<AliasPreviewMatch> AliasUnit::previewMatches(const QString& command) const
{
    std::vector<AliasPreviewMatch> matches;
    QByteArray haystack = command.toUtf8();
    haystack.truncate(qstrlen(haystack.constData()));
    if (haystack.isEmpty()) {
        return matches;
    }
    // One pair is enough for the span, and a match with more groups than fit still succeeds
    std::unique_ptr<pcre2_match_data, decltype(&pcre2_match_data_free)> matchData(pcre2_match_data_create(1, nullptr), &pcre2_match_data_free);
    std::unique_ptr<pcre2_match_context, decltype(&pcre2_match_context_free)> matchContext(pcre2_match_context_create(nullptr), &pcre2_match_context_free);
    if (!matchData || !matchContext) {
        return matches;
    }
    // This runs on every keystroke, so a pathological pattern gives up as "no match" long before sending would
    pcre2_set_match_limit(matchContext.get(), scmPreviewMatchLimit);
    for (const auto* alias : mAliasRootNodeList) {
        if (!alias->isActive() && !alias->shouldBeActive()) {
            continue;
        }
        alias->collectPreviewMatches(haystack, matchData.get(), matchContext.get(), matches);
    }
    return matches;
}

void AliasUnit::stopAllTriggers()
{
    for (auto alias : mAliasRootNodeList) {
        alias->disableFamily();
    }
}

void AliasUnit::reenableAllTriggers()
{
    for (auto alias : mAliasRootNodeList) {
        alias->enableFamily();
    }
}

TAlias* AliasUnit::findFirstAlias(const QString& name)
{
    auto it = mLookupTable.constFind(name);
    if (it != mLookupTable.cend() && it.key() == name) {
        return it.value();
    }
    return nullptr;
}

std::vector<int> AliasUnit::findItems(const QString& name, const bool exactMatch, const bool caseSensitive)
{
    std::vector<int> ids;
    const auto searchCaseSensitivity = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    if (exactMatch) {
        for (auto& item : std::as_const(mAliasMap)) {
            if (!item->getName().compare(name, searchCaseSensitivity)) {
                ids.push_back(item->getID());
            }
        }
    } else {
        for (auto& item : std::as_const(mAliasMap)) {
            if (item->getName().contains(name, searchCaseSensitivity)) {
                ids.push_back(item->getID());
            }
        }
    }
    return ids;
}

bool AliasUnit::pendingDeletion(TAlias* pItem) const
{
    if (!hasPendingDeletes()) {
        return false;
    }
    for (auto* pAncestor = pItem; pAncestor; pAncestor = pAncestor->getParent()) {
        if (mCleanupSet.contains(pAncestor) || uninstallList.contains(pAncestor)) {
            return true;
        }
    }
    return false;
}

bool AliasUnit::enableAlias(const QString& name)
{
    bool found = false;
    // equal_range visits every same-named alias; constFind() + (++it) can start
    // mid-run and skip duplicates on some QMultiMap implementations
    const auto [begin, end] = mLookupTable.equal_range(name);
    for (auto it = begin; it != end; ++it) {
        TAlias* pT = it.value();
        // An alias queued for deletion stays in the lookup table until
        // doCleanup() frees it - re-activating one resurrects a killAlias()ed
        // alias, or one whose package a script uninstalled mid-pass, and it
        // matches commands again.
        if (mCleanupSet.contains(pT) || uninstallList.contains(pT)) {
            continue;
        }
        pT->setIsActive(true);
        found = true;
        if (!pT->isTemporary() || pT->getParent()) {
            emit mpHost->signal_aliasToggled(pT->getID());
        }
    }
    return found;
}

bool AliasUnit::disableAlias(const QString& name)
{
    bool found = false;
    // equal_range visits every same-named alias; constFind() + (++it) can start
    // mid-run and skip duplicates on some QMultiMap implementations
    const auto [begin, end] = mLookupTable.equal_range(name);
    for (auto it = begin; it != end; ++it) {
        it.value()->setIsActive(false);
        found = true;
        if (!it.value()->isTemporary() || it.value()->getParent()) {
            emit mpHost->signal_aliasToggled(it.value()->getID());
        }
    }
    return found;
}


bool AliasUnit::killAlias(const QString& name)
{
    // By the lookup table rather than a walk of every alias; see TimerUnit::killTimer()
    const auto [begin, end] = mLookupTable.equal_range(name);
    for (auto it = begin; it != end; ++it) {
        TAlias* alias = it.value();
        // Only a top level item was ever killable: one inside a group goes with
        // its group, and freeing it separately as well would free it twice
        if (alias->getParent()) {
            continue;
        }
        // Names are not unique, so keep looking rather than give up on the first
        // same-named alias that cannot be killed - a permanent one would strand
        // a killable temporary
        if (!alias->isTemporary()) {
            // only temporary Aliases can be killed
            continue;
        }
        // An already killed alias is only unlinked from the lookup table once doCleanup()
        // gets to free it, which cannot happen while an alias script is on the
        // call stack - so until then it is still findable by name. Killing it a
        // second time achieves nothing:
        if (mCleanupSet.contains(alias) || uninstallList.contains(alias)) {
            continue;
        }
        alias->setIsActive(false);
        markCleanup(alias);
        return true;
    }
    return false;
}

void AliasUnit::assembleReport(TAlias* pItem)
{
    std::list<Tree<TAlias>*>* childrenList = pItem->mpMyChildrenList;
    for (auto* pChildNode : *childrenList) {
        auto* pChild = static_cast<TAlias*>(pChildNode);
        ++statsItemsTotal;
        if (pChild->isActive()) {
            ++statsActiveItems;
        }
        if (pChild->isTemporary()) {
            ++statsTempItems;
        }
        assembleReport(pChild);
    }
}

std::tuple<QString, int, int, int> AliasUnit::assembleReport()
{
    resetStats();
    for (auto pItem : mAliasRootNodeList) {
        ++statsItemsTotal;
        if (pItem->isActive()) {
            ++statsActiveItems;
        }
        if (pItem->isTemporary()) {
            ++statsTempItems;
        }
        assembleReport(pItem);
    }
    QStringList msg;
    msg << QLatin1String("Aliases current total: ") << QString::number(statsItemsTotal) << QLatin1String("\n") << QLatin1String("tempAliases current total: ") << QString::number(statsTempItems)
        << QLatin1String("\n") << QLatin1String("active Aliases: ") << QString::number(statsActiveItems) << QLatin1String("\n");
    return {msg.join(QString()), statsItemsTotal, statsTempItems, statsActiveItems};
}

void AliasUnit::doCleanup()
{
    if (mProcessingDepth > 0) {
        return;
    }

    if (!hasPendingDeletes()) {
        return;
    }

    QSet<TAlias*> deletedAliases;
    QMutableSetIterator<TAlias*> itAlias(mCleanupSet);
    while (itAlias.hasNext()) {
        auto pAlias = itAlias.next();
        itAlias.remove();
        deletedAliases.insert(pAlias);
        delete pAlias;
    }
    // The drain frees no buckets, so later flushes would re-scan an array sized for the largest batch
    // ever held. squeeze(), not clear(), keeps anything the drain left behind.
    mCleanupSet.squeeze();
    // Flush the deletes uninstall() deferred (#9337). uninstallList is ordered
    // children-before-parents and each ~Tree unlinks from its parent, so deleting
    // children first empties the parent's child list (no double free); the seen
    // set guards a node queued twice by re-entrant uninstalls and is shared with
    // the mCleanupSet loop above so an object that ended up in both containers is
    // freed once. It matches on pointer identity only: a node freed indirectly, as
    // a child of a queued parent, is not in the set (not reachable today - only
    // temporary root nodes are ever queued, and those have no children).
    for (auto alias : uninstallList) {
        if (!deletedAliases.contains(alias)) {
            deletedAliases.insert(alias);
            delete alias;
        }
    }
    uninstallList.clear();
}

void AliasUnit::markCleanup(TAlias* pT)
{
    mCleanupSet.insert(pT);
}

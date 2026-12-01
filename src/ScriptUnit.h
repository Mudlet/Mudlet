#ifndef MUDLET_SCRIPTUNIT_H
#define MUDLET_SCRIPTUNIT_H

/***************************************************************************
 *   Copyright (C) 2008-2011 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2022-2023, 2026 by Stephen Lyons                        *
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


#include "utils.h"

#include <QList>
#include <QMap>
#include <QPointer>
#include <QString>
#include <QtGlobal>

#include <list>
#include <tuple>
#include <vector>

class Host;
class TScript;

class ScriptUnit
{
    friend class XMLexport;
    friend class XMLimport;

public:
    explicit ScriptUnit(Host*);
    ~ScriptUnit();

    std::list<TScript*> getScriptRootNodeList() { return mScriptRootNodeList; }

    QMap<int, TScript*> getScriptList() { return mScriptMap; }

    TScript* getScript(int id);
    // Activates/deactivates every script with this name and refreshes its
    // editor tree icon - mirrors TriggerUnit::enableTrigger()/disableTrigger()
    // so every caller benefits, not just the Lua enableScript()/disableScript()
    // binding that used to do this inline.
    bool enableScript(const QString& name);
    bool disableScript(const QString& name);
    void compileAll(bool saveLoadingError = false);
    // compileAll() skips a switched off root, so a script under one may not have run its body in
    // this Lua state yet when it is switched on; only those still waiting are run
    void compileSwitchedOn(TScript* pScript);
    bool registerScript(TScript* pT);
    void unregisterScript(TScript* pT);
    void reParentScript(int childID, int oldParentID, int newParentID, int parentPosition = -1, int childPosition = -1);
    void reParentScript(int childID, int oldParentID, int newParentID, TreeItemInsertMode mode, int position = 0);
    void moveRootNodesToEnd(const std::vector<int>& ids);
    void stopAllTriggers();
    void uninstall(const QString&);
    void _uninstall(TScript* pChild, const QString& packageName);
    // Tracks Host::raiseEvent() dispatch nesting so that uninstall() can defer
    // deleting a package's scripts while one of their event handlers is still on
    // the call stack (e.g. a handler calling uninstallPackage() on its own
    // package) - deferred items are flushed by doCleanup() at depth 0:
    void beginProcessing() { ++mProcessingDepth; }
    void endProcessing()
    {
        --mProcessingDepth;
        Q_ASSERT(mProcessingDepth >= 0);
    }
    int processingDepth() const { return mProcessingDepth; }
    void doCleanup();
    int getNewID();
    std::vector<int> findItems(const QString& name, const bool exactMatch = true, const bool caseSensitive = true);
    void resetStats();
    std::tuple<QString, int, int, int> assembleReport();

    QList<TScript*> uninstallList;
    bool hasPendingDeletes() const { return !uninstallList.isEmpty(); }
    // Uninstalled, itself or through an ancestor, but kept until doCleanup()
    bool pendingDeletion(TScript* pItem) const;


private:
    ScriptUnit() = default;

    TScript* getScriptPrivate(int id);
    void addScriptRootNode(TScript* pT, int parentPosition = -1, int childPosition = -1);
    void addScript(TScript* pT);
    void removeScriptRootNode(TScript* pT);
    void removeScript(TScript*);
    void assembleReport(TScript*);

    QPointer<Host> mpHost;
    QMap<int, TScript*> mScriptMap;
    std::list<TScript*> mScriptRootNodeList;
    // > 0 whilst Host::raiseEvent() is dispatching to event handlers; uninstall()
    // and doCleanup() must not delete scripts then:
    int mProcessingDepth = 0;
    // Until compileAll() ends, compileSwitchedOn() runs only these roots and leaves the rest for
    // compileAll() to run in order, after the scripts before them
    std::vector<TScript*> mRootsCompiledThisPass;
    bool mCompilePassDone = false;
    std::vector<TScript*> mRootsBeingCompiled;
    int mMaxID = 0;
    int statsItemsTotal = 0;
    int statsTempItems = 0;
    int statsActiveItems = 0;
};

#endif // MUDLET_SCRIPTUNIT_H

/***************************************************************************
 *   Copyright (C) 2013 by Chris Mitchell                                  *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2021-2022 by Stephen Lyons - slysven@virginmedia..com   *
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


#include "VarUnit.h"

#include "TVar.h"
#include "utils.h"

#include <QDebug>
#include <QLocale>
#include <QVarLengthArray>

#include <limits>

extern "C" {
#if defined(INCLUDE_VERSIONED_LUA_HEADERS)
#include <lua5.1/lauxlib.h>
#include <lua5.1/lua.h>
#else
#include <lauxlib.h>
#include <lua.h>
#endif
}


VarUnit::VarUnit()
: base(nullptr)
{
}

// Never releases mHiddenTableAnchors: the profile's lua_State is closed before
// the LuaInterface owning this unit is replaced (see ~LuaInterface()), and an
// unref into a freed state would crash. The registry entry dies with the state.
VarUnit::~VarUnit() = default;

// A global may hold a dot in its own name - _G["mod.count"] - and the dotted name
// everything here is keyed by then reads exactly like the path of member "count"
// inside table "mod". Those are two different variables, so for such a root that
// name is not an identity: what a hiding walk recorded, and what a save was told
// to keep, was the member path, and answering the root from it hid the root out
// of the Variables view and gave it the member's saved state (#9954).
//
// Only the sets Mudlet itself writes are fenced off. hiddenByUser stays keyed by
// the colliding name because dlgTriggerEditor::slot_hideVariable() records the
// user's own hide through addHidden(var, 1), which writes that very string for a
// dotted root - refusing to answer it would make hiding such a root impossible,
// where the ambiguity that remains is between two hides the user asked for.
// A hidden table is also still recognised by identity in isHidden() below, which
// no name collision reaches.
bool VarUnit::rootNameReadsAsAMemberPath(TVar* var) const
{
    TVar* pParent = var ? var->getParent() : nullptr;
    return pParent && pParent->getName() == qsl("_G") && var->getName().contains(QLatin1Char('.'));
}

bool VarUnit::isHidden(TVar* var)
{
    if (var->getName() == qsl("_G")) { // we never hide global
        return false;
    }
    // By identity as well as by name: a saved variable holding one of Mudlet's
    // or a package's tables reaches it under a name of the user's own, which no
    // name-keyed lookup matches, and a profile save would then write out that
    // table's contents (#9769).
    if (var->pValue && hiddenTables.contains(var->pValue)) {
        if (hiddenTableStillAlive(var->pValue)) {
            return true;
        }
        // The table behind this address has been collected, so the address no
        // longer names a hidden table - typically it now names a fresh variable
        // of the user's. Forget the identity so it is not asked about again.
        forgetHiddenTableAddress(var->pValue);
    }
    const QString fullName = shortVarPath(var);
    if (hidden.contains(fullName) && !rootNameReadsAsAMemberPath(var)) {
        return true;
    }
    return hiddenByUser.contains(fullName);
}

// A hiding walk re-records every identity it finds, so the walk starts by
// dropping the stale ones - and the anchor table backing them - wholesale here,
// rather than pruning them one at a time as isHidden() queries them.
void VarUnit::clearHiddenTables()
{
    hiddenTables.clear();
    mHiddenTableByName.clear();
    mHiddenTableSlots.clear();
    if (mpAnchorState && mHiddenTableAnchors && mOwnsAnchors) {
        luaL_unref(mpAnchorState, LUA_REGISTRYINDEX, mHiddenTableAnchors);
    }
    mHiddenTableAnchors = 0;
}

// Holds the table at valueIndex in a weak-valued registry table, so that
// isHidden() can later ask whether its address still names it. Weak, so the
// anchor never keeps the table alive: its slot reads nil from the moment the
// table is collected, which is before Lua can hand the address to a new one.
void VarUnit::anchorHiddenTable(lua_State* L, int valueIndex, const void* table)
{
    if (!table) {
        return;
    }
    if (!lua_checkstack(L, 3)) {
        // Unanchored, the address would still be trusted long after the table
        // is gone, so the identity goes with the anchor - name-keyed hiding
        // still applies.
        qWarning() << "VarUnit::anchorHiddenTable() WARNING - the Lua stack could not be grown; this table is hidden by name only.";
        forgetHiddenTableAddress(table);
        return;
    }
    const int valueAt = (valueIndex > 0 || valueIndex <= LUA_REGISTRYINDEX) ? valueIndex : lua_gettop(L) + valueIndex + 1;
    mpAnchorState = L;
    // a table two hidden names reach is anchored under each; free the first
    // name's slot rather than stranding it until the next walk
    releaseAnchorSlot(mHiddenTableSlots.take(table));
    if (!mHiddenTableAnchors) {
        lua_newtable(L);
        lua_newtable(L);
        lua_pushstring(L, "v");
        lua_setfield(L, -2, "__mode");
        lua_setmetatable(L, -2);
        mHiddenTableAnchors = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, mHiddenTableAnchors);
    lua_pushvalue(L, valueAt);
    mHiddenTableSlots.insert(table, luaL_ref(L, -2));
    lua_pop(L, 1);
}

// The whole identity handoff for the save-time copy: which addresses are hidden
// and the anchors to answer liveness from. The anchors are borrowed, not owned -
// mOwnsAnchors keeps the copy from releasing the live unit's registry entries
// out from under it.
void VarUnit::shareHiddenTableAnchors(const VarUnit& source)
{
    hiddenTables = source.hiddenTables;
    mpAnchorState = source.mpAnchorState;
    mHiddenTableAnchors = source.mHiddenTableAnchors;
    mHiddenTableSlots = source.mHiddenTableSlots;
    mOwnsAnchors = false;
}

bool VarUnit::hiddenTableStillAlive(const void* table) const
{
    const int slot = mHiddenTableSlots.value(table, 0);
    if (!mpAnchorState || !mHiddenTableAnchors || !slot) {
        // Anchoring failed or never ran, so nothing can tell this address apart
        // from a recycled one. Not trusting it only costs hiding by identity -
        // hiding by name still stands - while trusting it can swallow a fresh
        // variable of the user's.
        qWarning() << "VarUnit::hiddenTableStillAlive() WARNING - a hidden table was never anchored; it is hidden by name only.";
        return false;
    }
    if (!lua_checkstack(mpAnchorState, 2)) {
        return true; // cannot look, so the identity stands as it did
    }
    lua_rawgeti(mpAnchorState, LUA_REGISTRYINDEX, mHiddenTableAnchors);
    if (!lua_istable(mpAnchorState, -1)) {
        // a lifecycle bug (released or clobbered registry ref), not a collected
        // table - do not start un-hiding over it
        qWarning() << "VarUnit::hiddenTableStillAlive() WARNING - the anchor table is gone; the identity stands as it did.";
        lua_pop(mpAnchorState, 1);
        return true;
    }
    lua_rawgeti(mpAnchorState, -1, slot);
    const bool alive = lua_istable(mpAnchorState, -1) && lua_topointer(mpAnchorState, -1) == table;
    lua_pop(mpAnchorState, 2);
    return alive;
}

// Only tables are worth an identity: nothing else has contents for a saved
// variable to drag into a profile save by holding it.
void VarUnit::rememberHiddenTable(TVar* var, const QString& fullName)
{
    if (var->getValueType() != LUA_TTABLE || !var->pValue) {
        return;
    }
    mHiddenTableByName.insert(fullName, var->pValue);
    hiddenTables.insert(var->pValue);
}

void VarUnit::forgetHiddenTable(const QString& fullName)
{
    const auto it = mHiddenTableByName.constFind(fullName);
    if (it == mHiddenTableByName.constEnd()) {
        return;
    }
    forgetHiddenTableAddress(it.value());
}

// Drops every trace of one remembered identity: the address, its anchor slot,
// and the names that would hand it back.
void VarUnit::forgetHiddenTableAddress(const void* table)
{
    hiddenTables.remove(table);
    releaseAnchorSlot(mHiddenTableSlots.take(table));
    mHiddenTableByName.removeIf([table](const auto& it) {
        return it.value() == table;
    });
}

void VarUnit::releaseAnchorSlot(int slot)
{
    if (!slot || !mOwnsAnchors || !mpAnchorState || !mHiddenTableAnchors) {
        return;
    }
    lua_rawgeti(mpAnchorState, LUA_REGISTRYINDEX, mHiddenTableAnchors);
    if (lua_istable(mpAnchorState, -1)) {
        luaL_unref(mpAnchorState, -1, slot);
    }
    lua_pop(mpAnchorState, 1);
}


bool VarUnit::hiddenOnlyByUser(TVar* var)
{
    if (var->pValue && hiddenTables.contains(var->pValue) && hiddenTableStillAlive(var->pValue)) {
        return false;
    }
    const QString fullName = shortVarPath(var);
    return hiddenByUser.contains(fullName) && !hidden.contains(fullName);
}

// A name on its own cannot say whether it is a dotted root's or a member path's,
// so this overload cannot make the distinction the TVar one does
bool VarUnit::isHidden(const QString& fullname)
{
    if (fullname == QLatin1String("_G")) { // we never hide global
        return false;
    }
    if (hidden.contains(fullname)) {
        return true;
    }
    return hiddenByUser.contains(fullname);
}

void VarUnit::addPointer(const void* pointer)
{
    mPointers.insert(pointer);
}

// Resets the seen-pointer set varExists() answers from. iterateTable() does this
// per saved root so a table two roots share is walked in full under each; within
// one walk that set is the cycle guard, with the depth cap as the backstop.
void VarUnit::clearPointers()
{
    mPointers.clear();
}

bool VarUnit::pointerSeen(const void* pointer) const
{
    return pointer && mPointers.contains(pointer);
}

bool VarUnit::shouldSave(TVar* var)
{
    if (var->getValueType() == 6 || var->isReference() || var->sameTableAs) {
        return false;
    }

    if (rootNameReadsAsAMemberPath(var)) {
        return false;
    }

    // Check if table is too large (max 10,000 items)
    if (var->getValueType() == LUA_TTABLE) {
        if (countTableItems(var, 10000) > 10000) {
            return false;
        }
    }

    return true;
}

// Stops once past limit, as every row of the Variables view asks this of its
// whole subtree
int VarUnit::countTableItems(TVar* var, const int limit)
{
    int count = 0;
    const QList<TVar*> children = var->getChildren(false);

    for (TVar* child : children) {
        // copies are capped on their own, and counting them here would drop the
        // branch they sit in, original and all
        if (child->aliasCopy) {
            continue;
        }
        // shown only, never saved
        if (child->sameTableAs) {
            continue;
        }
        count++;
        if (child->getValueType() == LUA_TTABLE) {
            count += countTableItems(child, limit - count);
        }
        if (count > limit) {
            break;
        }
    }

    return count;
}

QString VarUnit::getUnsaveableReason(TVar* var)
{
    if (var->sameTableAs) {
        //: Tooltip on a row in the editor's Variables view for a table member that holds the table it sits in or one enclosing that, such as t.self = t. %1 is that table's dotted path, such as t or t.inner.
        return tr("This is the table %1 again, which holds this member, so its contents are listed there and not repeated here. "
                  "A profile save leaves this member out.")
                .arg(shortVarPath(var->sameTableAs).toHtmlEscaped());
    }

    if (var->getValueType() == LUA_TFUNCTION) {
        //: Tooltip explaining why a Lua function cannot be saved
        return tr("Lua functions cannot be saved.");
    }

    if (var->isReference()) {
        //: Tooltip explaining why a referenced variable cannot be saved
        return tr("Referenced variables cannot be saved.");
    }

    if (rootNameReadsAsAMemberPath(var)) {
        //: Tooltip explaining why a global whose own name contains a dot cannot be saved
        return tr("Saved variables are remembered by their dotted path, so a global with a dot in its own name "
                  "cannot be told apart from a member of a table and cannot be saved.");
    }

    if (var->getValueType() == LUA_TTABLE) {
        const int itemCount = countTableItems(var, std::numeric_limits<int>::max());
        if (itemCount > 10000) {
            //: Tooltip explaining why a large table cannot be saved, recommending alternative methods
            return tr("This table has %1 items, exceeding the 10,000 item limit for saved variables. "
                      "Use <b>table.save()</b> and <b>table.load()</b> instead for better performance with large tables.")
                    .arg(QLocale::system().toString(itemCount));
        }
    }

    return QString();
}

QStringList VarUnit::shortVarName(TVar* var)
{
    QStringList names;
    if (!var || var->getName() == qsl("_G")) {
        names << "";
        return names;
    }
    names << var->getName();
    TVar* pParent = var->getParent();
    while (pParent && pParent->getName() != qsl("_G")) {
        names.insert(0, pParent->getName());
        pParent = pParent->getParent();
    }
    return names;
}

// shortVarName() joined with dots, built without the list: the Variables view
// asks this of every row twice
QString VarUnit::shortVarPath(TVar* var)
{
    QVarLengthArray<TVar*, 16> chain;
    qsizetype length = 0;
    for (TVar* pVar = var; pVar && pVar->getName() != qsl("_G"); pVar = pVar->getParent()) {
        chain.append(pVar);
        length += pVar->getName().size() + 1;
    }
    QString path;
    path.reserve(length);
    for (qsizetype i = chain.size() - 1; i >= 0; --i) {
        path.append(chain.at(i)->getName());
        if (i) {
            path.append(QLatin1Char('.'));
        }
    }
    return path;
}

// A member's key, escaped so that its text cannot read as another member's: a dot in the key itself becomes "\.",
// and a string that reads as a number or a boolean gets a "\" in front
QString VarUnit::savedPathPart(const QString& name, const int keyType)
{
    QString part = name;
    part.replace(QLatin1Char('\\'), qsl("\\\\")).replace(QLatin1Char('.'), qsl("\\."));
    if (keyType == LUA_TSTRING) {
        bool readsAsNumber = false;
        name.toDouble(&readsAsNumber);
        if (readsAsNumber || name == qsl("true") || name == qsl("false")) {
            part.prepend(QLatin1Char('\\'));
        }
    }
    return part;
}

static bool isTableMember(TVar* var)
{
    TVar* pParent = var ? var->getParent() : nullptr;
    return pParent && pParent->getName() != qsl("_G");
}

QString VarUnit::savedPath(TVar* var)
{
    if (!isTableMember(var)) {
        return shortVarPath(var);
    }
    return savedPath(var->getParent()) + QLatin1Char('.') + savedPathPart(var->getName(), var->getKeyType());
}

QString VarUnit::shortPathOfSavedPath(const QString& path)
{
    // The first part is a global's name, which is never escaped
    const qsizetype dot = path.indexOf(QLatin1Char('.'));
    if (dot == -1 || path.indexOf(QLatin1Char('\\'), dot) == -1) {
        return path;
    }
    QString shortPath = path.left(dot);
    for (qsizetype i = dot; i < path.size(); ++i) {
        if (path.at(i) == QLatin1Char('\\') && i + 1 < path.size()) {
            ++i;
        }
        shortPath.append(path.at(i));
    }
    return shortPath;
}

void VarUnit::addVariable(TVar* var)
{
    if (var->hidden) {
        const QString shortName = shortVarPath(var);
        hidden.insert(shortName);
        rememberHiddenTable(var, shortName);
    }
}

void VarUnit::addHidden(TVar* var, int user)
{
    var->hidden = true;
    const QString shortName = shortVarPath(var);
    if (user) {
        hiddenByUser.insert(shortName);
    } else {
        hidden.insert(shortName);
        rememberHiddenTable(var, shortName);
    }
}

void VarUnit::addHidden(const QString& var)
{
    hiddenByUser.insert(var);
}

void VarUnit::removeHidden(TVar* var)
{
    const QString fullName = shortVarPath(var);
    hidden.remove(fullName);
    hiddenByUser.remove(fullName);
    forgetHiddenTable(fullName);
    var->hidden = false;
}

void VarUnit::removeHidden(const QString& name)
{
    hidden.remove(name);
    hiddenByUser.remove(name);
    forgetHiddenTable(name);
    // does not remove the reference from TVar, similar to addHidden()
}

// The exact names the rename moves: the variable's own and its real
// descendants', read off the tree rather than matched as string prefixes. Hidden
// names are not escaped, so a sibling keyed "a.b" reads like a member of "a",
// and a prefix rule would move its marks too.
static void collectRenamedPaths(TVar* var, const QString& oldPath, const QString& newPath, const bool savedPaths, QHash<QString, QString>& renames)
{
    renames.insert(oldPath, newPath);
    for (TVar* child : var->getChildren(false)) {
        const QString part = QLatin1Char('.') + (savedPaths ? VarUnit::savedPathPart(child->getName(), child->getKeyType()) : child->getName());
        collectRenamedPaths(child, oldPath + part, newPath + part, savedPaths, renames);
    }
}

static void renameNameKeyedEntries(QSet<QString>& names, const QHash<QString, QString>& renames)
{
    for (auto it = renames.constBegin(); it != renames.constEnd(); ++it) {
        if (names.remove(it.key())) {
            names.insert(it.value());
        }
    }
}

// Inserted only once every name is read, so a new name that starts with the old
// path is not renamed a second time
static void renameByPrefix(QSet<QString>& names, const QString& oldPath, const QString& newPath)
{
    const QString oldPrefix = oldPath + QLatin1Char('.');
    QStringList renamed;
    names.removeIf([&oldPath, &oldPrefix, &newPath, &renamed](const QString& name) {
        if (name != oldPath && !name.startsWith(oldPrefix)) {
            return false;
        }
        renamed.append(newPath + name.mid(oldPath.size()));
        return true;
    });
    for (const QString& name : std::as_const(renamed)) {
        names.insert(name);
    }
}

// Everything name-keyed this unit remembers about a variable it remembers by the
// dotted name the tree gave it, so a rename has to take those memberships with
// it. Left behind, a saved, left-out or hidden mark keeps answering for the old
// name, and catches whichever unrelated variable is born under it next; the
// renamed variable meanwhile loses the mark the user put on it. Renaming a table
// moves what is remembered about its members as well - exactly its members,
// walked from the tree, so an entry that merely reads like a member's path stays
// put. The left-out list goes by prefix instead: a left-out member is not saved,
// so after a reload it has no TVar to walk until a script makes it again.
void VarUnit::renameVariableBookkeeping(TVar* var, const QString& oldFullName, const QString& newFullName)
{
    if (!var || oldFullName.isEmpty() || newFullName.isEmpty()) {
        return;
    }
    const QString oldSavedPath = savedPath(var);
    const QString newSavedPath = isTableMember(var) ? savedPath(var->getParent()) + QLatin1Char('.') + savedPathPart(var->getNewName(), var->getNewKeyType()) : newFullName;
    QHash<QString, QString> savedRenames;
    collectRenamedPaths(var, oldSavedPath, newSavedPath, true, savedRenames);
    renameNameKeyedEntries(savedVars, savedRenames);
    renameByPrefix(leftOutVars, oldSavedPath, newSavedPath);
    if (oldFullName == newFullName) {
        return;
    }
    QHash<QString, QString> renames;
    collectRenamedPaths(var, oldFullName, newFullName, false, renames);
    renameNameKeyedEntries(hidden, renames);
    renameNameKeyedEntries(hiddenByUser, renames);
    // Only the name has changed: the tables are the same tables, so their
    // addresses are still identities and their anchors still answer for them.
    // Forgetting the identities here instead would leave them hidden by name
    // alone.
    for (auto it = renames.constBegin(); it != renames.constEnd(); ++it) {
        const auto found = mHiddenTableByName.constFind(it.key());
        if (found != mHiddenTableByName.constEnd()) {
            const void* table = found.value();
            mHiddenTableByName.erase(found);
            mHiddenTableByName.insert(it.value(), table);
        }
    }
}

void VarUnit::addSavedVar(TVar* var)
{
    if (rootNameReadsAsAMemberPath(var)) {
        // savedVars would key it by the member path's name, so the entry would
        // mark that member saved instead. shouldSave() refuses such a root, so
        // the Variables view never offers this in the first place.
        return;
    }
    const QString fullName = savedPath(var);
    var->saved = true;
    savedVars.insert(fullName);
}

void VarUnit::removeSavedVar(TVar* var)
{
    var->saved = false;
    if (rootNameReadsAsAMemberPath(var)) {
        // ...and taking that entry out again would un-save the member, which
        // clicking such a root's row in the Variables view used to do
        return;
    }
    savedVars.remove(savedPath(var));
}

bool VarUnit::isSaved(TVar* var)
{
    if (rootNameReadsAsAMemberPath(var)) {
        // nothing keyed by this name is about this root: the entry belongs to
        // the member path, and addSavedVar() will not put such a root there
        return false;
    }
    const QString fullName = savedPath(var);
    return (savedVars.contains(fullName) || var->saved);
}

// Only a member has a table to be left out of; a global is written by its own entry or not at all, and one whose
// name reads like a member's path must not mark that member
void VarUnit::addLeftOut(TVar* var)
{
    if (isTableMember(var)) {
        leftOutVars.insert(savedPath(var));
    }
}

void VarUnit::removeLeftOut(TVar* var)
{
    if (isTableMember(var)) {
        leftOutVars.remove(savedPath(var));
    }
}

void VarUnit::removeLeftOutUnder(TVar* var)
{
    if (!var) {
        return;
    }
    const QString prefix = savedPath(var) + QLatin1Char('.');
    leftOutVars.removeIf([&prefix](const QString& name) {
        return name.startsWith(prefix);
    });
}

bool VarUnit::isLeftOut(TVar* var)
{
    return isTableMember(var) && leftOutVars.contains(savedPath(var));
}

// A member of a saved table is saved with it even without its own savedVars
// entry: a missing entry cannot be told apart from a member a script added
// after the table was marked saved, and those must not be silently dropped
// (#9517). A member the user unticked is kept out by its name in leftOutVars
// instead. The ride-along also skips Mudlet's own hidden internals and
// unsaveable variables (functions, references, oversized tables), though not a
// variable only the user hid, and it is off altogether for a variable the save
// cannot carry whole, see XMLexport::writeVariablePackage(). A variable with its
// own savedVars entry is written either way. The Variables view's boxes come
// from this same test, so a box and the save cannot differ over what the
// profile keeps.
bool VarUnit::saveWrites(TVar* var, const bool insideSavedTable, const bool rideAlongAllowed)
{
    return isSaved(var) || (insideSavedTable && rideAlongAllowed && ridesAlong(var));
}

bool VarUnit::ridesAlong(TVar* var)
{
    return shouldSave(var) && !isLeftOut(var) && (!isHidden(var) || hiddenOnlyByUser(var));
}

bool VarUnit::varExists(TVar* var)
{
    return ((var->pKey && mPointers.contains(var->pKey)) || (var->pValue && mPointers.contains(var->pValue)));
}

TVar* VarUnit::getBase()
{
    return base.get();
}

void VarUnit::setBase(TVar* pVariable)
{
    base.reset(pVariable);
}

quint64 VarUnit::nextTreeGeneration()
{
    static quint64 counter = 0;
    return ++counter;
}

void VarUnit::clear()
{
    mTreeGeneration = nextTreeGeneration();
    base.reset();
    mPointers.clear();
}

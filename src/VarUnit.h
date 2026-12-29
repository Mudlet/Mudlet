#ifndef MUDLET_VARUNIT_H
#define MUDLET_VARUNIT_H

/***************************************************************************
 *   Copyright (C) 2013 by Chris Mitchell                                  *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2021 by Stephen Lyons - slysven@virginmedia..com        *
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


#include <memory>

#include <QCoreApplication>
#include <QHash>
#include <QSet>
#include <QStringList>


class TVar;

struct lua_State;


class VarUnit
{
    Q_DECLARE_TR_FUNCTIONS(VarUnit) // Needed so we can use tr() even though VarUnit is NOT derived from QObject

public:
    VarUnit();
    ~VarUnit();
    QStringList shortVarName(TVar*);
    static QString shortVarPath(TVar*);
    // shortVarPath() with members' keys escaped so that no two members share a path; savedVars and leftOutVars go by it
    static QString savedPath(TVar*);
    static QString savedPathPart(const QString& name, int keyType);
    static QString shortPathOfSavedPath(const QString& path);
    bool varExists(TVar*);
    bool shouldSave(TVar*);
    void addVariable(TVar*);
    void setBase(TVar*);
    TVar* getBase();
    void clear();
    // Holders of TVar pointers compare this with the value they recorded to detect stale pointers.
    // Unique across VarUnits as well as clear()s: a profile reset makes a new VarUnit and a new tree.
    quint64 treeGeneration() const { return mTreeGeneration; }
    void addSavedVar(TVar*);
    void removeSavedVar(TVar*);
    void addHidden(TVar*, int);
    void addHidden(const QString&);
    bool isHidden(TVar* var);
    bool isHidden(const QString& fullname);
    // Hidden by the user's own switch and by nothing else, so not one of Mudlet's or a package's tables
    bool hiddenOnlyByUser(TVar* var);
    void removeHidden(TVar* var);
    void removeHidden(const QString& name);
    bool isSaved(TVar*);
    void addLeftOut(TVar*);
    void removeLeftOut(TVar*);
    // Every name under the variable, those of members that have had no TVar since a reload included
    void removeLeftOutUnder(TVar*);
    bool isLeftOut(TVar*);
    // Whether a profile save writes a variable it has reached: a global, or a member of a table it writes
    bool saveWrites(TVar*, bool insideSavedTable, bool rideAlongAllowed);
    // Whether a member goes into a save with a table the save writes, without an entry of its own
    bool ridesAlong(TVar*);
    void renameVariableBookkeeping(TVar*, const QString& oldFullName, const QString& newFullName);
    void addPointer(const void*);
    void clearPointers();
    bool pointerSeen(const void*) const;
    void clearHiddenTables();
    void anchorHiddenTable(lua_State*, int valueIndex, const void* table);
    void shareHiddenTableAnchors(const VarUnit&);
    QString getUnsaveableReason(TVar*);
    QSet<QString> hidden;
    QSet<QString> hiddenByUser;
    // The identity half of `hidden`: the Lua tables behind those names, so that
    // one of them reached under a name of the user's own is still recognised.
    // An address is only an identity while that table is alive, and Lua hands a
    // collected one's address back out, so a hidden table dropped since the last
    // hiding walk can name a live one - a fresh user variable landing on the
    // address would vanish from the Variables view and from profile saves.
    // isHidden() therefore checks the address against a weak anchor of the
    // table (anchorHiddenTable()) before trusting it, which asks Lua whether
    // that table is still alive without keeping it alive.
    // Never assign this on its own - an identity is only usable alongside its
    // anchor, so the save-time copy takes both at once through
    // shareHiddenTableAnchors().
    QSet<const void*> hiddenTables;
    QSet<QString> savedVars;
    // Members the user unticked in a table a save writes. Without an entry here or in savedVars a member goes into
    // the save with its table, as one a script added after the table was ticked has neither. Keyed by savedPath() like savedVars.
    QSet<QString> leftOutVars;

private:
    bool rootNameReadsAsAMemberPath(TVar*) const;
    int countTableItems(TVar*, int limit);
    void rememberHiddenTable(TVar*, const QString& fullName);
    void forgetHiddenTable(const QString& fullName);
    void forgetHiddenTableAddress(const void* table);
    void releaseAnchorSlot(int slot);
    bool hiddenTableStillAlive(const void* table) const;
    static quint64 nextTreeGeneration();
    quint64 mTreeGeneration = nextTreeGeneration();
    std::unique_ptr<TVar> base;
    QSet<const void*> mPointers;
    // what un-hiding a name has to hand back to hiddenTables
    QHash<QString, const void*> mHiddenTableByName;
    // The weak anchors behind hiddenTables: the interpreter they live in, the
    // registry reference of a weak-valued table holding each hidden table, and
    // which of its slots holds the table behind each address. 0 is not a value
    // luaL_ref() hands out, so it stands for "no anchor" in mHiddenTableAnchors
    // and in the slot values alike.
    lua_State* mpAnchorState = nullptr;
    int mHiddenTableAnchors = 0;
    QHash<const void*, int> mHiddenTableSlots;
    // false on a save-time copy, whose anchors are borrowed from the live unit
    // (shareHiddenTableAnchors()): releasing them would pull the live unit's
    // registry entries out from under it, so every luaL_unref is gated on this.
    bool mOwnsAnchors = true;
};

#endif // MUDLET_VARUNIT_H

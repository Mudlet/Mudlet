#ifndef MUDLET_MUDLETADDITEMCOMMAND_H
#define MUDLET_MUDLETADDITEMCOMMAND_H

/***************************************************************************
 *   Copyright (C) 2025 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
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

#include "EditorCommand.h"

class Host;

// Undo command for adding items. Undo exports to XML and deletes; redo recreates from XML.
// Tracks ID changes when items are recreated with new IDs.
class EditorAddItemCommand : public EditorCommand
{
public:
    EditorAddItemCommand(EditorViewType viewType, int itemID, int parentID, int positionInParent, bool isFolder, const QString& itemName, Host* host);

    void undo() override;
    void redo() override;
    EditorViewType viewType() const override { return mViewType; }
    QList<int> affectedItemIDs() const override { return {mItemID}; }
    void remapItemID(int oldID, int newID) override;
    int id() const override;
    bool mergeWith(const QUndoCommand* other) override;
    // Marks this add finished if the save was of its item; const as QUndoStack only hands out const commands
    void finishAdding(EditorViewType viewType, int itemID) const;
    bool adding(EditorViewType viewType, int itemID) const { return !mAddFinished && viewType == mViewType && addsItem(itemID); }
    // An item made inside the added one in the same step, such as the button a new toolbar was made to hold
    void addContainedItem(int itemID) { mContainedItemID = itemID; }

    // Check if item ID changed during redo (when item was recreated)
    bool didItemIDChange() const { return mOldItemID != -1 && mOldItemID != mItemID; }
    int getOldItemID() const { return mOldItemID; }
    int getNewItemID() const { return mItemID; }

    // Get all ID changes that occurred during redo (oldID -> newID mapping)
    // Includes the item itself and all its descendants
    QList<QPair<int, int>> getIDChanges() const { return mIDChanges; }

    // Get parent ID and position for selection handling when item is deleted (undo)
    int getParentID() const { return mParentID; }
    int getPositionInParent() const { return mPositionInParent; }

private:
    static QString generateText(EditorViewType viewType, const QString& itemName, bool isFolder);
    bool addsItem(int itemID) const { return itemID == mItemID || (mContainedItemID != -1 && itemID == mContainedItemID); }

    EditorViewType mViewType;
    int mItemID;
    int mContainedItemID = -1;
    int mOldItemID = -1; // Tracks old ID before redo, for ID remapping
    int mParentID;
    int mPositionInParent;
    bool mIsFolder;
    QString mItemName;
    QString mItemSnapshot;
    mutable bool mSkipFirstRedo = true; // Skip initial redo() called by QUndoStack::push()
    mutable bool mAddFinished = false;

    // Track ID changes for item and all descendants when recreated (oldID -> newID)
    QList<QPair<int, int>> mIDChanges;
    // Track all descendant IDs before deletion (for mapping to new IDs after recreation)
    QList<int> mOldDescendantIDs;
};

#endif // MUDLET_MUDLETADDITEMCOMMAND_H

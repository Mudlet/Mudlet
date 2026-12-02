/***************************************************************************
 *   Copyright (C) 2008-2010 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2022-2023 by Stephen Lyons - slysven1@pm.me             *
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


#include "TTreeWidget.h"

#include "Host.h"
#include "LuaInterface.h"
#include "TVar.h"
#include "VarUnit.h"
#include "VariableTreeDelegate.h"
#include "utils.h"

#include <QAccessible>
#include <QtEvents>
#include <QToolTip>

TTreeWidget::TTreeWidget(QWidget* pW)
: QTreeWidget(pW)
, mChildID()
{
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    viewport()->setAcceptDrops(true);
    setDragDropMode(QAbstractItemView::InternalMove);
    mIsDropAction = false;
    mpHost = nullptr;
    mOldParentID = 0;

    // QAccessibleTree caches an interface per visual row and Qt clears that cache after an expand but not a collapse,
    // so each row below a collapsed folder would reach a screen reader as the item that used to be there (Qt 6.11)
    connect(this, &QTreeView::collapsed, this, [this]() {
        if (QAccessible::isActive()) {
            QAccessibleTableModelChangeEvent event(this, QAccessibleTableModelChangeEvent::ModelReset);
            QAccessible::updateAccessibility(&event);
        }
    });
}

void TTreeWidget::setTreeType(TreeType type)
{
    mTreeType = type;

    // A variables tree is a view of what Lua holds, and moving an item in it
    // moves nothing in Lua - the item lands inside the table it was dropped on
    // while the variable stays where it was, so the view ends up showing
    // something that is not true (#9958). Until a move can be carried through to
    // Lua, the tree does not offer one.
    if (mTreeType == TreeType::Var) {
        setDragDropMode(QAbstractItemView::NoDragDrop);
        setDragEnabled(false);
        setAcceptDrops(false);
        setDropIndicatorShown(false);
        viewport()->setAcceptDrops(false);
    }
}

void TTreeWidget::setHost(Host* pH)
{
    mpHost = pH;
}

void TTreeWidget::getAllChildren(QTreeWidgetItem* pItem, QList<QTreeWidgetItem*>& list)
{
    list.append(pItem);
    for (int i = 0; i < pItem->childCount(); ++i) {
        getAllChildren(pItem->child(i), list);
    }
}

void TTreeWidget::reportCurrentRow()
{
    if (currentIndex().isValid()) {
        QTreeWidget::currentChanged(currentIndex(), QModelIndex());
    }
}

QStyleOptionViewItem TTreeWidget::viewItemOption() const
{
    QStyleOptionViewItem option;
    initViewItemOption(&option);
    return option;
}

void TTreeWidget::rowsAboutToBeRemoved(const QModelIndex& parent, int start, int end)
{
    // We only move one element (though it may have its own children) at a time
    // so end is always the same as start (?)
    Q_UNUSED(end)

    if (!mIsDropAction) {
        return;
    }

    // Store information about this item being moved
    MoveInfo moveInfo;
    moveInfo.oldPosition = start;

    if (parent.isValid()) {
        moveInfo.oldParentID = parent.data(Qt::UserRole).toInt();
    } else {
        moveInfo.oldParentID = 0;
    }

    if (!moveInfo.oldParentID) {
        moveInfo.oldParentID = parent.sibling(start, 0).data(Qt::UserRole).toInt();
    }

    if (parent.isValid()) {
        QModelIndex child = parent.model()->index(start, 0, parent);
        moveInfo.childID = child.data(Qt::UserRole).toInt();
        if (!moveInfo.childID) {
            if (parent.isValid()) {
                // This if seems redundant - as it has already been done once
                // and "parent" hasn't changed - so it will always be true:
                child = parent.model()->index(start, 0, QModelIndex());
            }

            if (child.isValid()) {
                moveInfo.childID = child.data(Qt::UserRole).toInt();
            } else {
                moveInfo.childID = 0;
            }
        }
    }

    // Add to the list of pending moves
    mPendingMoves.append(moveInfo);

    // Keep backward compatibility by setting the old member variables to the last item
    mChildID = moveInfo.childID;
    mOldParentID = moveInfo.oldParentID;
    mOldPosition = moveInfo.oldPosition;
}


void TTreeWidget::rowsInserted(const QModelIndex& parent, int start, int end)
{
    // determine position in parent list

    if (mIsDropAction && !mPendingMoves.isEmpty()) {
        // If parent.isValid() is false for the item being considered then that
        // item is a top-level item. The obsolete parent.child(start, 0) that we
        // used to use would return a null "QModelIndex" directly but now,
        // since we must get the (const QAbstractModel*) from parent.model()
        // and use that, we have to handle the case where that returns a
        // nullptr - see: https://github.com/Mudlet/Mudlet/issues/6313
        QModelIndex child = parent.isValid() ? parent.model()->index(start, 0, parent) : QModelIndex();
        int parentPosition = parent.row();
        int childPosition = child.row();

        int newParentID = parent.data(Qt::UserRole).toInt();

        // If moving multiple items, signal start of batch operation for undo system
        if (mPendingMoves.size() > 1) {
            emit batchMoveStarted();
        }

        // Make a copy to avoid iterator invalidation if signals cause re-entry or container reallocation
        const QList<MoveInfo> pendingMovesCopy = mPendingMoves;

        // Process all pending moves
        for (const MoveInfo& moveInfo : pendingMovesCopy) {
            int childID = moveInfo.childID;

            if (!childID) {
                if (!parent.model()) {
                    continue;
                }
                if (!mpHost) {
                    continue;
                }
                childID = parent.model()->index(start, 0).data(Qt::UserRole).toInt();
            }

            // Emit signal for undo system before performing the move
            emit itemMoved(childID, moveInfo.oldParentID, newParentID, moveInfo.oldPosition, childPosition);

            switch (mTreeType) {
            case TreeType::Trigger:
                mpHost->getTriggerUnit()->reParentTrigger(childID, moveInfo.oldParentID, newParentID, parentPosition, childPosition);
                break;
            case TreeType::Alias:
                mpHost->getAliasUnit()->reParentAlias(childID, moveInfo.oldParentID, newParentID, parentPosition, childPosition);
                break;
            case TreeType::Key:
                mpHost->getKeyUnit()->reParentKey(childID, moveInfo.oldParentID, newParentID, parentPosition, childPosition);
                break;
            case TreeType::Timer:
                mpHost->getTimerUnit()->reParentTimer(childID, moveInfo.oldParentID, newParentID, parentPosition, childPosition);
                break;
            case TreeType::Script:
                mpHost->getScriptUnit()->reParentScript(childID, moveInfo.oldParentID, newParentID, parentPosition, childPosition);
                break;
            case TreeType::Action:
                mpHost->getActionUnit()->reParentAction(childID, moveInfo.oldParentID, newParentID, parentPosition, childPosition);
                mpHost->getActionUnit()->updateAllToolbars();
                break;
            case TreeType::Var:
            case TreeType::None:
                qWarning().nospace().noquote() << "TTreeWidget::rowsInserted(...) WARNING - a TTreeWidget item which has not been classified as a mudlet type detected.";
                break;
            }
        }

        // If moving multiple items, signal end of batch operation for undo system
        if (pendingMovesCopy.size() > 1) {
            emit batchMoveEnded();
        }

        // Clear the pending moves list
        mPendingMoves.clear();

        // Reset backward compatibility variables
        mChildID = 0;
        mOldParentID = 0;
        mOldPosition = 0;
        mIsDropAction = false;
    }

    QTreeWidget::rowsInserted(parent, start, end);
}

Qt::DropActions TTreeWidget::supportedDropActions() const
{
    return Qt::MoveAction;
}


void TTreeWidget::dragEnterEvent(QDragEnterEvent* event)
{
    mIsDropAction = true;
    QTreeWidget::dragEnterEvent(event);
}

void TTreeWidget::dragLeaveEvent(QDragLeaveEvent* event)
{
    // Reset flag when drag is cancelled (user presses Esc, drags outside, etc.)
    mIsDropAction = false;
    QTreeWidget::dragLeaveEvent(event);
}

void TTreeWidget::dropEvent(QDropEvent* event)
{
    QTreeWidgetItem* pItem = itemAt(event->position().toPoint());

    if (!pItem || pItem == topLevelItem(0)) {
        event->setDropAction(Qt::IgnoreAction);
        event->ignore();
    }

    if (mTreeType == TreeType::Var) {
        LuaInterface* lI = mpHost->getLuaInterface();
        auto [isValid, errorMsg] = lI->validMove(variableForRow(lI->getVarUnit(), pItem));
        if (!isValid) {
            event->setDropAction(Qt::IgnoreAction);
            event->ignore();
            if (!errorMsg.isEmpty()) {
                QToolTip::showText(QCursor::pos(), errorMsg, this);
            }
            return;
        }
    }
    mIsDropAction = true;
    QTreeWidget::dropEvent(event);

    // Reset flag after drop completes
    mIsDropAction = false;
}

void TTreeWidget::beginInsertRows(const QModelIndex& parent, int first, int last)
{
    Q_UNUSED(parent)
    Q_UNUSED(first)
    Q_UNUSED(last)
}

void TTreeWidget::dragMoveEvent(QDragMoveEvent* e)
{
    QTreeWidget::dragMoveEvent(e);
}

void TTreeWidget::startDrag(Qt::DropActions supportedActions)
{
    QTreeWidget::startDrag(supportedActions);
}

bool TTreeWidget::dropMimeData(QTreeWidgetItem* parent, int index, const QMimeData* data, Qt::DropAction action)
{
    return QTreeWidget::dropMimeData(parent, index, data, action);
}

// Shared by every row of one walk: a table of tens of thousands of members
// would otherwise translate the same tooltip that many times
struct TTreeWidget::VariableRowLook
{
    QString saveToolTip;
    // A row can only be hidden once it is in the tree, and the walk attaches each table after its members
    QList<QTreeWidgetItem*> rowsToHide;
};

void TTreeWidget::buildVariableRows(VarUnit* pVarUnit, QTreeWidgetItem* pParent, TVar* pVariable, const VariableRowFilter& filter)
{
    // Old rows stand for variables this walk replaces, so drop them rather than re-validate by stamp
    clearVariableRows();
    mVariablesGeneration = pVarUnit->treeGeneration();
    //: Tooltip on a row in the editor's Variables view, offering to keep that variable between sessions
    VariableRowLook look{.saveToolTip = utils::richText(tr("Checked variables will be saved and loaded with your profile.")), .rowsToHide = {}};
    addVariableRows(pVarUnit, pParent, pVariable, filter, look);
    for (QTreeWidgetItem* pRow : std::as_const(look.rowsToHide)) {
        pRow->setHidden(true);
    }
}

void TTreeWidget::addVariableRows(VarUnit* pVarUnit, QTreeWidgetItem* pParent, TVar* pVariable, const VariableRowFilter& filter, VariableRowLook& look)
{
    QList<QTreeWidgetItem*> cList;
    // The heading the globals sit under has no box to follow them
    const bool underATable = pVariable != pVarUnit->getBase();
    for (TVar* child : pVariable->getChildren(true)) {
        const bool leftOut = !filter.showHidden && pVarUnit->isHidden(child);
        // A kept member the user hid gets a row for its table's box to follow. One that is not kept gets
        // none, and neither does one of Mudlet's own tables: selecting or ticking the table ticks every row
        // under it, which would write a member the profile does not keep into it
        if (leftOut && !(underATable && pVarUnit->isSaved(child) && pVarUnit->hiddenOnlyByUser(child))) {
            continue;
        }
        auto pItem = new QTreeWidgetItem(QStringList() << child->getName());
        pItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDropEnabled | Qt::ItemIsDragEnabled | Qt::ItemIsAutoTristate | Qt::ItemIsUserCheckable);
        pItem->setToolTip(0, look.saveToolTip);
        pItem->setCheckState(0, Qt::Unchecked);
        if (pVarUnit->isSaved(child)) {
            pItem->setCheckState(0, Qt::Checked);
        }
        if (!pVarUnit->shouldSave(child)) {
            // VariableTreeDelegate greys the row off this flag; a brush set here would keep the colour
            // of whichever theme the tree was built under
            pItem->setFlags(pItem->flags() & ~(Qt::ItemIsDropEnabled | Qt::ItemIsDragEnabled | Qt::ItemIsUserCheckable));
            const QString reason = pVarUnit->getUnsaveableReason(child);
            pItem->setToolTip(0, reason.isEmpty() ? QString() : utils::richText(reason));
        }
        uiDesign::VariableTreeDelegate::setVariableRowData(pItem, child, pVarUnit->isHidden(child));
        mVariableForRow.insert(pItem, child);
        cList.append(pItem);
        // Hidden, not left out: a table's box follows its member rows, so without them
        // a table of functions could be ticked and saved, then read unticked once they are listed
        if (leftOut || (!filter.showFunctions && child->getValueType() == LUA_TFUNCTION)) {
            look.rowsToHide.append(pItem);
        }
        // A hidden table stands as one row: its box reads from its own entry, and rows below it would be
        // built only to stay hidden
        if (child->getValueType() == LUA_TTABLE && !leftOut) {
            addVariableRows(pVarUnit, pItem, child, filter, look);
        }
    }
    pParent->addChildren(cList);
}

TTreeWidget::~TTreeWidget() = default;

void TTreeWidget::clearVariableRows()
{
    mVariableForRow.clear();
    mNewVariableForRow.clear();
}

// Rows outlive their variables: a profile reset frees every TVar without telling the editor,
// so rows only answer while the tree they were built from is current.
bool TTreeWidget::rowsStandForCurrentVariables(VarUnit* pVarUnit) const
{
    return pVarUnit->treeGeneration() == mVariablesGeneration;
}

void TTreeWidget::adoptVariableTree(VarUnit* pVarUnit)
{
    if (rowsStandForCurrentVariables(pVarUnit)) {
        return;
    }
    mVariableForRow.clear();
    mNewVariableForRow.clear();
    mVariablesGeneration = pVarUnit->treeGeneration();
}

TVar* TTreeWidget::variableForRow(VarUnit* pVarUnit, QTreeWidgetItem* pItem) const
{
    return rowsStandForCurrentVariables(pVarUnit) ? mVariableForRow.value(pItem) : nullptr;
}

TVar* TTreeWidget::newVariableForRow(VarUnit* pVarUnit, QTreeWidgetItem* pItem) const
{
    if (!rowsStandForCurrentVariables(pVarUnit)) {
        return nullptr;
    }
    const auto it = mNewVariableForRow.find(pItem);
    return it == mNewVariableForRow.end() ? nullptr : it->second.get();
}

void TTreeWidget::setVariableForRow(VarUnit* pVarUnit, QTreeWidgetItem* pItem, TVar* pVariable)
{
    adoptVariableTree(pVarUnit);
    mVariableForRow.insert(pItem, pVariable);
}

void TTreeWidget::setNewVariableForRow(VarUnit* pVarUnit, QTreeWidgetItem* pItem, std::unique_ptr<TVar> pVariable)
{
    adoptVariableTree(pVarUnit);
    mNewVariableForRow.insert_or_assign(pItem, std::move(pVariable));
}

void TTreeWidget::forgetRow(QTreeWidgetItem* pItem)
{
    mVariableForRow.remove(pItem);
    mNewVariableForRow.erase(pItem);
}

void TTreeWidget::forgetNewVariableForRow(QTreeWidgetItem* pItem)
{
    const auto it = mNewVariableForRow.find(pItem);
    if (it == mNewVariableForRow.end()) {
        return;
    }
    static_cast<void>(it->second.release());
    mNewVariableForRow.erase(it);
}

// The same question VarUnit::shouldSave() answers for a variable, asked of the
// row standing for it - so it has to give the same answer. It used to leave out
// the size limit, and Qt's tristate cascade ticks a child whose
// ItemIsUserCheckable flag buildVariableRows() stripped, so a table over the
// limit reached by ticking its parent stayed ticked, went into savedVars and was
// written into the profile (#9957).
bool TTreeWidget::rowCanBeSaved(VarUnit* pVarUnit, QTreeWidgetItem* pItem) const
{
    TVar* var = variableForRow(pVarUnit, pItem);

    return var && pVarUnit->shouldSave(var);
}

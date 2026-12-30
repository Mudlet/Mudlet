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
#include <QScopedValueRollback>
#include <QtEvents>
#include <QToolTip>

// A save still writes a kept table whose member rows are all unticked, so its box carries a dash rather than the
// empty box those rows would give it
class TTreeWidget::VariableRow : public QTreeWidgetItem
{
public:
    static constexpr int scmType = QTreeWidgetItem::UserType;

    explicit VariableRow(const QStringList& strings)
    : QTreeWidgetItem(strings, scmType)
    {
    }

    QVariant data(const int column, const int role) const override
    {
        if (role != Qt::CheckStateRole || column != 0 || !childCount()) {
            return QTreeWidgetItem::data(column, role);
        }
        const QVariant state = membersCheckState();
        const auto* pTree = static_cast<const TTreeWidget*>(treeWidget());
        if (!mSaveWritesIt || (pTree && !pTree->mKeptTablesDashed) || !state.isValid() || state.toInt() != Qt::Unchecked) {
            return state;
        }
        return static_cast<int>(Qt::PartiallyChecked);
    }

    void setData(const int column, const int role, const QVariant& value) override
    {
        if (role == Qt::CheckStateRole && column == 0) {
            mOwnCheckState = value;
        }
        QTreeWidgetItem::setData(column, role, value);
    }

    // Not a data role: setting one emits itemChanged, and slot_variableChanged() handles that as a click on the box
    bool mSaveWritesIt = false;

private:
    // Qt's own reckoning counts every member row, so a function's row, which no save writes and which has no box,
    // would keep a table holding one from ever reading ticked; and it gives no state at all if one row has none
    QVariant membersCheckState() const
    {
        if (!(flags() & Qt::ItemIsAutoTristate)) {
            return QTreeWidgetItem::data(0, Qt::CheckStateRole);
        }
        bool anyChecked = false;
        bool anyUnchecked = false;
        for (int i = 0; i < childCount(); ++i) {
            const QTreeWidgetItem* pMember = child(i);
            if (!(pMember->flags() & Qt::ItemIsUserCheckable)) {
                continue;
            }
            const QVariant memberState = pMember->data(0, Qt::CheckStateRole);
            if (!memberState.isValid()) {
                return {};
            }
            switch (static_cast<Qt::CheckState>(memberState.toInt())) {
            case Qt::Checked:
                anyChecked = true;
                break;
            case Qt::Unchecked:
                anyUnchecked = true;
                break;
            default:
                return static_cast<int>(Qt::PartiallyChecked);
            }
            if (anyChecked && anyUnchecked) {
                return static_cast<int>(Qt::PartiallyChecked);
            }
        }
        if (anyChecked) {
            return static_cast<int>(Qt::Checked);
        }
        if (anyUnchecked) {
            return static_cast<int>(Qt::Unchecked);
        }
        // Only rows no save writes under it, so the table's box is its own
        return mOwnCheckState;
    }

    QVariant mOwnCheckState;
};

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

void TTreeWidget::setMoveGuard(std::function<QString(QTreeWidgetItem* pItem, QTreeWidgetItem* pNewParent)> guard)
{
    mMoveGuard = std::move(guard);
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
    if (const QString refusal = moveRefusal(event->position().toPoint()); !refusal.isEmpty()) {
        event->setDropAction(Qt::IgnoreAction);
        event->ignore();
        mIsDropAction = false;
        QToolTip::showText(QCursor::pos(), refusal, this);
        return;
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
    if (!e->isAccepted()) {
        return;
    }
    // Most platforms deliver no drop over a target the drag was refused on, so the reason is shown now
    if (const QString refusal = moveRefusal(e->position().toPoint()); !refusal.isEmpty()) {
        e->ignore();
        QToolTip::showText(QCursor::pos(), refusal, this);
    } else {
        QToolTip::hideText();
    }
}

// The parent QAbstractItemView would drop onto, which it keeps private and works out only for a real drag
QTreeWidgetItem* TTreeWidget::dropParent(QTreeWidgetItem* pItem, const QPoint& pos) const
{
    const QRect rect = visualItemRect(pItem);
    const int margin = qBound(2, qRound(qreal(rect.height()) / 5.5), 12);
    const bool onItem = pos.y() - rect.top() >= margin && rect.bottom() - pos.y() >= margin && (pItem->flags() & Qt::ItemIsDropEnabled);
    return onItem ? pItem : pItem->parent();
}

QString TTreeWidget::moveRefusal(const QPoint& pos) const
{
    QTreeWidgetItem* pItem = itemAt(pos);
    if (!mMoveGuard || !pItem) {
        return {};
    }
    QTreeWidgetItem* pNewParent = dropParent(pItem, pos);
    for (QTreeWidgetItem* pDragged : selectedItems()) {
        if (QString refusal = mMoveGuard(pDragged, pNewParent); !refusal.isEmpty()) {
            return refusal;
        }
    }
    return {};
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
    // Lua may have changed since the last walk, and with it what the save can carry
    mGlobalsWithoutRideAlong.reset();
    addVariableRows(pVarUnit, pParent, pVariable, filter, look, false, QString());
    for (QTreeWidgetItem* pRow : std::as_const(look.rowsToHide)) {
        pRow->setHidden(true);
    }
}

// A row is ticked when a profile save writes its variable. tableWritten says whether the save writes the table
// pVariable stands for, and globalName which global that table is or sits in.
void TTreeWidget::addVariableRows(
        VarUnit* pVarUnit, QTreeWidgetItem* pParent, TVar* pVariable, const VariableRowFilter& filter, VariableRowLook& look, const bool tableWritten, const QString& globalName)
{
    QList<QTreeWidgetItem*> cList;
    // The heading the globals sit under has no box to follow them
    const bool underATable = pVariable != pVarUnit->getBase();
    for (TVar* child : pVariable->getChildren(true)) {
        const bool hidden = pVarUnit->isHidden(child);
        const bool leftOut = !filter.showHidden && hidden;
        // A member the user hid goes into a save with its table like any other, so it gets a row for its table's
        // box to follow. One of Mudlet's own tables gets none: ticking the table ticks every row under it, which
        // would write Mudlet's table into the profile
        if (leftOut && !(underATable && pVarUnit->hiddenOnlyByUser(child))) {
            continue;
        }
        auto pItem = new VariableRow(QStringList() << child->getName());
        pItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDropEnabled | Qt::ItemIsDragEnabled | Qt::ItemIsAutoTristate | Qt::ItemIsUserCheckable);
        pItem->setToolTip(0, look.saveToolTip);
        const bool ownEntry = pVarUnit->isSaved(child);
        // Asked only where it can matter, as the answer takes a walk of every saved global
        const bool rideAlong = !tableWritten || ownEntry || rideAlongAllowed(pVarUnit, globalName);
        const bool kept = pVarUnit->saveWrites(child, tableWritten, rideAlong);
        pItem->setCheckState(0, kept ? Qt::Checked : Qt::Unchecked);
        pItem->mSaveWritesIt = kept;
        if (!pVarUnit->shouldSave(child)) {
            // VariableTreeDelegate greys the row off this flag; a brush set here would keep the colour
            // of whichever theme the tree was built under
            pItem->setFlags(pItem->flags() & ~(Qt::ItemIsDropEnabled | Qt::ItemIsDragEnabled | Qt::ItemIsUserCheckable));
            const QString reason = pVarUnit->getUnsaveableReason(child);
            pItem->setToolTip(0, reason.isEmpty() ? QString() : utils::richText(reason));
        }
        uiDesign::VariableTreeDelegate::setVariableRowData(pItem, child, hidden);
        mVariableForRow.insert(pItem, child);
        cList.append(pItem);
        // Hidden, not left out: a table's box follows its member rows, so a hidden member the save writes still counts
        if (leftOut || (!filter.showFunctions && child->getValueType() == LUA_TFUNCTION)) {
            look.rowsToHide.append(pItem);
        }
        // A hidden table stands as one row: its box reads from its own entry, and rows below it would be
        // built only to stay hidden
        if (child->getValueType() == LUA_TTABLE && !leftOut) {
            // A member with an entry of its own is ticked under a table the save leaves out, but not written
            const bool written = kept && (tableWritten || !underATable);
            addVariableRows(pVarUnit, pItem, child, filter, look, written, underATable ? globalName : child->getName());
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

Qt::CheckState TTreeWidget::computedCheckState(QTreeWidgetItem* pItem)
{
    const QScopedValueRollback<bool> undashed(mKeptTablesDashed, false);
    return pItem->checkState(0);
}

void TTreeWidget::setOwnCheckState(QTreeWidgetItem* pItem, const Qt::CheckState state)
{
    const Qt::ItemFlags flags = pItem->flags();
    // Set on an auto-tristate row, the state goes to every row under it as well
    const bool handedOn = pItem->childCount() && (flags & Qt::ItemIsAutoTristate);
    if (handedOn) {
        pItem->setFlags(flags & ~Qt::ItemIsAutoTristate);
    }
    pItem->setCheckState(0, state);
    if (handedOn) {
        pItem->setFlags(flags);
    }
}

void TTreeWidget::setRowKeptAsSaved(VarUnit* pVarUnit, QTreeWidgetItem* pItem, TVar* pVariable)
{
    setOwnCheckState(pItem, keptBySave(pVarUnit, pVariable) ? Qt::Checked : Qt::Unchecked);
    refreshKeptTables(pVarUnit, {pItem});
}

void TTreeWidget::setRowsKeptAsSaved(VarUnit* pVarUnit, QTreeWidgetItem* pItem)
{
    TVar* pVariable = variableForRow(pVarUnit, pItem);
    if (!pVariable) {
        return;
    }
    const SaveReach reach = saveReachOf(pVarUnit, pVariable);
    setOwnCheckState(pItem, reach.kept ? Qt::Checked : Qt::Unchecked);
    if (pItem->type() == VariableRow::scmType) {
        static_cast<VariableRow*>(pItem)->mSaveWritesIt = reach.kept;
    }
    setMemberRowsKeptAsSaved(pVarUnit, pItem, reach.membersWritten, reach.globalName);
    QList<QTreeWidgetItem*> ancestors;
    for (QTreeWidgetItem* pAncestor = pItem->parent(); pAncestor; pAncestor = pAncestor->parent()) {
        ancestors.append(pAncestor);
    }
    refreshKeptTables(pVarUnit, ancestors);
    viewport()->update();
}

// Each member's tick as addVariableRows() works it out
void TTreeWidget::setMemberRowsKeptAsSaved(VarUnit* pVarUnit, QTreeWidgetItem* pItem, const bool tableWritten, const QString& globalName)
{
    if (!pItem->childCount()) {
        return;
    }
    // Under an auto-tristate table each member's change is reported as a change to the table too, and handling those
    // reports grows with the square of the table's size
    const Qt::ItemFlags flags = pItem->flags();
    pItem->setFlags(flags & ~Qt::ItemIsAutoTristate);
    for (int i = 0; i < pItem->childCount(); ++i) {
        QTreeWidgetItem* pMember = pItem->child(i);
        TVar* pVariable = variableForRow(pVarUnit, pMember);
        if (!pVariable) {
            continue;
        }
        const bool rideAlong = !tableWritten || pVarUnit->isSaved(pVariable) || rideAlongAllowed(pVarUnit, globalName);
        const bool kept = pVarUnit->saveWrites(pVariable, tableWritten, rideAlong);
        setOwnCheckState(pMember, kept ? Qt::Checked : Qt::Unchecked);
        if (pMember->type() == VariableRow::scmType) {
            static_cast<VariableRow*>(pMember)->mSaveWritesIt = kept;
        }
        setMemberRowsKeptAsSaved(pVarUnit, pMember, kept && tableWritten, globalName);
    }
    pItem->setFlags(flags);
}

void TTreeWidget::refreshKeptTables(VarUnit* pVarUnit, const QList<QTreeWidgetItem*>& rows)
{
    bool changed = false;
    for (QTreeWidgetItem* pItem : rows) {
        // A row addVar() makes is a plain one, and only a row with member rows can carry the dash
        if (!pItem || pItem->type() != VariableRow::scmType || !pItem->childCount()) {
            continue;
        }
        auto* pRow = static_cast<VariableRow*>(pItem);
        TVar* pVariable = variableForRow(pVarUnit, pItem);
        const bool written = pVariable && keptBySave(pVarUnit, pVariable);
        changed = changed || pRow->mSaveWritesIt != written;
        pRow->mSaveWritesIt = written;
    }
    if (changed) {
        // Qt is told of no change to the data, so nothing else repaints a dash this adds or takes away
        viewport()->update();
    }
}

// Taken from the walk a profile save makes (XMLexport::writeVariablePackage()) rather than from the rows: the
// view's walk takes in a table two globals share under the first of them only, the save's walk under each
bool TTreeWidget::rideAlongAllowed(VarUnit* pVarUnit, const QString& globalName)
{
    if (!mpHost) {
        return true;
    }
    if (!mGlobalsWithoutRideAlong || mSavedVarsRideAlongWasFoundFor != pVarUnit->savedVars) {
        LuaInterface saveTimeInterface(mpHost->getLuaInterface()->getState());
        saveTimeInterface.getSavedVarsOf(*pVarUnit);
        mGlobalsWithoutRideAlong = saveTimeInterface.savedRootsHoldingUnsaveableValues();
        saveTimeInterface.releaseVariableReferences();
        mSavedVarsRideAlongWasFoundFor = pVarUnit->savedVars;
    }
    return !mGlobalsWithoutRideAlong->contains(globalName);
}

// The tick a rebuild gives the variable's row, and whether the save writes its members along with it, worked out
// down from its global as the save reaches it
TTreeWidget::SaveReach TTreeWidget::saveReachOf(VarUnit* pVarUnit, TVar* pVariable)
{
    QList<TVar*> fromTheVariable;
    for (TVar* pVar = pVariable; pVar && pVar != pVarUnit->getBase(); pVar = pVar->getParent()) {
        fromTheVariable.append(pVar);
    }
    if (fromTheVariable.isEmpty()) {
        return {};
    }
    SaveReach reach{.globalName = fromTheVariable.constLast()->getName()};
    for (qsizetype i = fromTheVariable.size() - 1; i >= 0; --i) {
        TVar* pVar = fromTheVariable.at(i);
        const bool rideAlong = !reach.membersWritten || pVarUnit->isSaved(pVar) || rideAlongAllowed(pVarUnit, reach.globalName);
        reach.kept = pVarUnit->saveWrites(pVar, reach.membersWritten, rideAlong);
        reach.membersWritten = reach.kept && (reach.membersWritten || i == fromTheVariable.size() - 1);
    }
    return reach;
}

bool TTreeWidget::keptBySave(VarUnit* pVarUnit, TVar* pVariable)
{
    return saveReachOf(pVarUnit, pVariable).kept;
}

bool TTreeWidget::keptWithAllItCanSave(VarUnit* pVarUnit, QTreeWidgetItem* pItem)
{
    TVar* pVariable = variableForRow(pVarUnit, pItem);
    if (!pVariable) {
        return false;
    }
    const SaveReach reach = saveReachOf(pVarUnit, pVariable);
    return reach.kept && memberRowsKeptWhereSaveable(pVarUnit, pItem, reach.membersWritten, reach.globalName);
}

// One walk down, as setMemberRowsKeptAsSaved() makes, where keptBySave() would walk up again from every member
bool TTreeWidget::memberRowsKeptWhereSaveable(VarUnit* pVarUnit, QTreeWidgetItem* pItem, const bool tableWritten, const QString& globalName)
{
    for (int i = 0; i < pItem->childCount(); ++i) {
        QTreeWidgetItem* pMember = pItem->child(i);
        TVar* pVariable = variableForRow(pVarUnit, pMember);
        if (!pVariable) {
            continue;
        }
        const bool rideAlong = !tableWritten || pVarUnit->isSaved(pVariable) || rideAlongAllowed(pVarUnit, globalName);
        const bool kept = pVarUnit->saveWrites(pVariable, tableWritten, rideAlong);
        // Boxes drawn before Lua changed can read clear for members the save writes, as when deleting a global's only
        // function lets its other members ride along
        const bool shownKept = kept && (pMember->childCount() || pMember->checkState(0) == Qt::Checked);
        if (!shownKept && pVarUnit->shouldSave(pVariable)) {
            return false;
        }
        if (!memberRowsKeptWhereSaveable(pVarUnit, pMember, kept && tableWritten, globalName)) {
            return false;
        }
    }
    return true;
}

bool TTreeWidget::ridesAlongWithItsTable(VarUnit* pVarUnit, TVar* pVariable)
{
    TVar* pTable = pVariable ? pVariable->getParent() : nullptr;
    if (!pTable || pTable == pVarUnit->getBase()) {
        return false;
    }
    const SaveReach reach = saveReachOf(pVarUnit, pTable);
    return reach.membersWritten && rideAlongAllowed(pVarUnit, reach.globalName) && pVarUnit->ridesAlong(pVariable);
}

#ifndef MUDLET_TTREEWIDGET_H
#define MUDLET_TTREEWIDGET_H

/***************************************************************************
 *   Copyright (C) 2008-2009 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2022 by Stephen Lyons - slysven1@pm.me                  *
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


#include <QMap>
#include <QPointer>
#include <QSet>
#include <QStyleOptionViewItem>
#include <QTreeWidget>

#include <functional>
#include <map>
#include <memory>
#include <optional>

class Host;
class TVar;
class VarUnit;

enum class TreeType {
    None,
    Trigger,
    Alias,
    Timer,
    Script,
    Key,
    Action,
    Var
};

class TTreeWidget : public QTreeWidget
{
    Q_OBJECT

public:
    Q_DISABLE_COPY(TTreeWidget)
    explicit TTreeWidget(QWidget* pW);
    ~TTreeWidget() override;
    Qt::DropActions supportedDropActions() const override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void startDrag(Qt::DropActions supportedActions) override;
    bool dropMimeData(QTreeWidgetItem* parent, int index, const QMimeData* data, Qt::DropAction action) override;
    void rowsAboutToBeRemoved(const QModelIndex& parent, int start, int end) override;
    void rowsInserted(const QModelIndex& parent, int start, int end) override;
    // QAbstractItemView::initViewItemOption() is protected, and the delegates measure rows from outside the view
    [[nodiscard]] QStyleOptionViewItem viewItemOption() const;
    void setHost(Host* pH);
    void setTreeType(TreeType type);
    // Asked with each dragged row and the row it would land under; a non-empty answer refuses the drop and is shown to the user
    void setMoveGuard(std::function<QString(QTreeWidgetItem* pItem, QTreeWidgetItem* pNewParent)> guard);
    void beginInsertRows(const QModelIndex& parent, int first, int last);
    void getAllChildren(QTreeWidgetItem*, QList<QTreeWidgetItem*>&);
    // For a caller that made a row current with the selection model's signals blocked, which keeps the
    // view from telling a screen reader where its focus went
    void reportCurrentRow();

    // Which variables get a row; the defaults are the switches over the Variables tree as they start
    struct VariableRowFilter
    {
        bool showHidden = false;
        bool showFunctions = true;
    };

    // Variables view rows. They are this widget's children, so the bookkeeping dies with them.
    void buildVariableRows(VarUnit* pVarUnit, QTreeWidgetItem* pParent, TVar* pVariable, const VariableRowFilter& filter);
    void clearVariableRows();
    TVar* variableForRow(VarUnit* pVarUnit, QTreeWidgetItem* pItem) const;
    TVar* newVariableForRow(VarUnit* pVarUnit, QTreeWidgetItem* pItem) const;
    void setVariableForRow(VarUnit* pVarUnit, QTreeWidgetItem* pItem, TVar* pVariable);
    void setNewVariableForRow(VarUnit* pVarUnit, QTreeWidgetItem* pItem, std::unique_ptr<TVar> pVariable);
    void forgetRow(QTreeWidgetItem* pItem);
    // Gives up the row's unsaved variable without deleting it, for when the variable tree adopts it
    void forgetNewVariableForRow(QTreeWidgetItem* pItem);
    bool rowCanBeSaved(VarUnit* pVarUnit, QTreeWidgetItem* pItem) const;
    // The state Qt works out for a row's box from its member rows, without the dash a kept table carries
    // while none of them is ticked
    Qt::CheckState computedCheckState(QTreeWidgetItem* pItem);
    // Sets the row's own state to whether a profile save writes its variable, as a rebuild would, without
    // handing it on to the rows under it
    void setRowKeptAsSaved(VarUnit* pVarUnit, QTreeWidgetItem* pItem, TVar* pVariable);
    // Sets the boxes of the row and of every row under it as a rebuild would, once what a profile save writes changed
    void setRowsKeptAsSaved(VarUnit* pVarUnit, QTreeWidgetItem* pItem);
    // For each row, after savedVars or leftOutVars has changed under it: whether a profile save writes its variable,
    // with an entry of its own or along with its table, which is what gives a kept table its dash
    void refreshKeptTables(VarUnit* pVarUnit, const QList<QTreeWidgetItem*>& rows);
    // Whether a profile save writes the variable, which is the tick a rebuild gives its row
    bool keptBySave(VarUnit* pVarUnit, TVar* pVariable);
    // Whether a profile save writes the row's variable, and every row under it that could be saved, hidden ones
    // included, is written too and shown ticked
    bool keptWithAllItCanSave(VarUnit* pVarUnit, QTreeWidgetItem* pItem);
    // Whether a profile save writes the member along with its table without an entry of its own, so that only
    // leaving it out keeps it out of the save
    bool ridesAlongWithItsTable(VarUnit* pVarUnit, TVar* pVariable);

signals:
    void itemMoved(int itemID, int oldParentID, int newParentID, int oldPosition, int newPosition);
    void batchMoveStarted();
    void batchMoveEnded();

private:
    // Structure to hold information about items being moved
    struct MoveInfo {
        int childID;
        int oldParentID;
        int oldPosition;
    };

    class VariableRow;
    struct VariableRowLook;
    void addVariableRows(VarUnit* pVarUnit, QTreeWidgetItem* pParent, TVar* pVariable, const VariableRowFilter& filter, VariableRowLook& look, bool tableWritten, const QString& globalName);
    bool rowsStandForCurrentVariables(VarUnit* pVarUnit) const;
    void adoptVariableTree(VarUnit* pVarUnit);
    struct SaveReach
    {
        bool kept = false;
        bool membersWritten = false;
        QString globalName;
    };
    bool rideAlongAllowed(VarUnit* pVarUnit, const QString& globalName);
    SaveReach saveReachOf(VarUnit* pVarUnit, TVar* pVariable);
    static void setOwnCheckState(QTreeWidgetItem* pItem, Qt::CheckState state);
    void setMemberRowsKeptAsSaved(VarUnit* pVarUnit, QTreeWidgetItem* pItem, bool tableWritten, const QString& globalName);
    bool memberRowsKeptWhereSaveable(VarUnit* pVarUnit, QTreeWidgetItem* pItem, bool tableWritten, const QString& globalName);
    QTreeWidgetItem* dropParent(QTreeWidgetItem* pItem, const QPoint& pos) const;
    QString moveRefusal(const QPoint& pos) const;

    bool mIsDropAction;
    QPointer<Host> mpHost;
    QList<MoveInfo> mPendingMoves;  // Stores info for all items being moved
    int mOldParentID;  // Deprecated: kept for compatibility, will be removed
    int mOldPosition;  // Deprecated: kept for compatibility, will be removed
    int mChildID;      // Deprecated: kept for compatibility, will be removed
    TreeType mTreeType = TreeType::None;
    std::function<QString(QTreeWidgetItem*, QTreeWidgetItem*)> mMoveGuard;
    QMap<QTreeWidgetItem*, TVar*> mVariableForRow;
    // An unsaved new variable is in no table yet, so its row's entry is the only owner it has
    std::map<QTreeWidgetItem*, std::unique_ptr<TVar>> mNewVariableForRow;
    quint64 mVariablesGeneration = 0;
    // Off only inside computedCheckState()
    bool mKeptTablesDashed = true;
    // The saved globals a profile save writes no member of without an entry of its own
    // (LuaInterface::savedRootsHoldingUnsaveableValues()), and the savedVars they were found for
    std::optional<QSet<QString>> mGlobalsWithoutRideAlong;
    QSet<QString> mSavedVarsRideAlongWasFoundFor;
};

#endif // MUDLET_TTREEWIDGET_H

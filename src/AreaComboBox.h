#ifndef MUDLET_AREACOMBOBOX_H
#define MUDLET_AREACOMBOBOX_H

/***************************************************************************
 *   Copyright (C) 2026 by Jens Wegener - code@jenswegener.net             *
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


#include <QComboBox>
#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QSet>

class QAbstractItemDelegate;
class QKeyEvent;
class TRoomDB;

// The map's area selector. It stays a flat list of area names, so that everything that looks an area up by its name
// keeps working, but lists nested areas under their parent, indented, with branches that open and close. On opening,
// only the branches down to the area on show are open; typing searches closed branches too.
class AreaComboBox : public QComboBox
{
    Q_OBJECT

public:
    Q_DISABLE_COPY(AreaComboBox)
    explicit AreaComboBox(QWidget* parent = nullptr);

    static constexpr int scmAreaIdRole = Qt::UserRole;
    // 0 at the top level
    static constexpr int scmDepthRole = Qt::UserRole + 1;
    // 0 at the top level
    static constexpr int scmParentIdRole = Qt::UserRole + 2;
    static constexpr int scmHasChildrenRole = Qt::UserRole + 3;
    static constexpr int scmIndentPerLevel = 16;
    static constexpr int scmBranchWidth = 14;
    inline static const QString scmPathSeparator = QStringLiteral(" › ");
    // With nesting the list scrolls beyond this many rows rather than growing to the screen's height
    static constexpr int scmMaxShownRows = 20;

    // Replaces the items with the map's areas in TRoomDB::areasInListOrder(); the selection is left to the caller
    void setAreas(const TRoomDB&, bool showDefaultArea);
    // Whether any area is nested; without, the list keeps the style's own rows, with no indent and no branch arrows
    bool isNested() const { return mNested; }
    bool isAreaExpanded(int areaId) const { return mExpandedAreaIds.contains(areaId); }
    void setAreaExpanded(int areaId, bool expanded);
    // The width the open list is given with nesting: at least the box's, and enough for the longest name in any branch
    int popupWidthHint() const;

    // The area's name after those of the areas it is nested in
    QString areaPath(int row) const;
    // What the closed box shows: the path of the area on show, or if that does not fit, its name after "… › "
    QString displayedText() const;
    int displayedTextWidth() const;

    void showPopup() override;

protected:
    bool eventFilter(QObject*, QEvent*) override;
    void changeEvent(QEvent*) override;
    // Draws displayedText() in place of currentText(), which stays the bare name that callers look areas up by
    void paintEvent(QPaintEvent*) override;

private:
    void useTreeDelegate(bool);
    void updatePathToolTip();
    QStringList areaPathNames(int row) const;
    void updateHiddenRows();
    void placePopup();
    bool isRowShown(int row) const;
    int rowOfArea(int areaId) const { return mRowOfArea.value(areaId, -1); }
    void expandAncestorsOf(int row);
    void selectRow(int row);
    bool isBranchClick(const QPoint& viewportPos, int* row) const;
    bool handleKey(const QKeyEvent*);
    void searchFor(const QString&);

    bool mNested = false;
    QAbstractItemDelegate* mpTreeDelegate = nullptr;
    // Only compared, and as QObject: the filter also sees their events while they are destroyed, when a member
    // call or a downcast to the view's own type is undefined
    QPointer<QObject> mpFilteredView;
    QPointer<QObject> mpFilteredViewport;
    // The one QComboBox chose for the style, put back when the map no longer nests anything
    QPointer<QAbstractItemDelegate> mpStyleDelegate;
    // Only while the list is open: opening it starts again from the area on show
    QSet<int> mExpandedAreaIds;
    QHash<int, int> mRowOfArea;
    QString mSearch;
    QElapsedTimer mSearchTimer;
};

#endif // MUDLET_AREACOMBOBOX_H

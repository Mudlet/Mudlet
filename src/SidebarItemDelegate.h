#ifndef MUDLET_SIDEBARITEMDELEGATE_H
#define MUDLET_SIDEBARITEMDELEGATE_H

/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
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

#include <QStyledItemDelegate>

class QListWidget;
class QModelIndex;
class QPainter;
class QStyleOptionViewItem;

namespace uiDesign {

// A count of things waiting to be looked at, drawn over the corner of the row's icon so the rail shows it too
inline constexpr int scmRole_sidebarBadgeCount = Qt::UserRole + 100;

// The rail leaves the name out of the drawing, not the item's text, which is what
// a screen reader announces the row as.
class SidebarItemDelegate : public QStyledItemDelegate
{
public:
    explicit SidebarItemDelegate(QListWidget* pList);

    void initStyleOption(QStyleOptionViewItem* pOption, const QModelIndex& index) const override;
    void paint(QPainter* pPainter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    QListWidget* mpList = nullptr;
};

} // namespace uiDesign

#endif // MUDLET_SIDEBARITEMDELEGATE_H

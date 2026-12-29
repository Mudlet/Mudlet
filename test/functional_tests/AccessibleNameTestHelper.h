#ifndef MUDLET_ACCESSIBLENAMETESTHELPER_H
#define MUDLET_ACCESSIBLENAMETESTHELPER_H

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

#include <QAbstractItemView>
#include <QComboBox>
#include <QHeaderView>
#include <QStringList>

namespace TestAccessibility {

// The lists, tables and trees under pRoot that a screen reader would announce with no name when tabbed into.
// Headers and the popups of combo boxes are left out: Qt names those from their owner.
inline QStringList unnamedItemViews(const QWidget* pRoot)
{
    QStringList unnamed;
    for (const QAbstractItemView* pView : pRoot->findChildren<QAbstractItemView*>()) {
        if (qobject_cast<const QHeaderView*>(pView)) {
            continue;
        }
        bool inAComboBox = false;
        for (const QWidget* pAncestor = pView->parentWidget(); pAncestor && pAncestor != pRoot; pAncestor = pAncestor->parentWidget()) {
            if (qobject_cast<const QComboBox*>(pAncestor)) {
                inAComboBox = true;
                break;
            }
        }
        if (!inAComboBox && pView->accessibleName().isEmpty()) {
            unnamed << (pView->objectName().isEmpty() ? QString::fromLatin1(pView->metaObject()->className()) : pView->objectName());
        }
    }
    return unnamed;
}

} // namespace TestAccessibility

#endif // MUDLET_ACCESSIBLENAMETESTHELPER_H

/***************************************************************************
 *   Copyright (C) 2026 by Mike Conley - mike.conley@stickmud.com          *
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

#include "TTableColumns.h"

QList<int> TTableColumns::fit(const QList<int>& natural, const int available, const int minimum)
{
    if (natural.isEmpty() || available <= 0) {
        return {};
    }
    QList<int> widths = natural;
    QList<bool> settled(natural.size(), false);
    qint64 remaining = available;
    int unsettled = static_cast<int>(natural.size());
    // Columns that want no more than an equal share keep their width, which leaves more for the rest
    for (bool any = true; any && unsettled > 0;) {
        any = false;
        const qint64 share = remaining / unsettled;
        for (int column = 0; column < natural.size(); ++column) {
            if (!settled.at(column) && natural.at(column) <= share) {
                settled[column] = true;
                remaining -= natural.at(column);
                --unsettled;
                any = true;
            }
        }
    }
    if (unsettled == 0) {
        return widths;
    }
    const int share = static_cast<int>(remaining / unsettled);
    if (share < minimum) {
        return {};
    }
    for (int column = 0; column < natural.size(); ++column) {
        if (!settled.at(column)) {
            // A share worked out again for each column spreads the odd pixels, so none goes past its natural width
            widths[column] = static_cast<int>(remaining / unsettled--);
            remaining -= widths.at(column);
        }
    }
    return widths;
}

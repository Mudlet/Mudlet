#ifndef MUDLET_TWINDOWHANDOVER_H
#define MUDLET_TWINDOWHANDOVER_H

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

#include "TConsoleModel.h"
#include "TWindowRegistry.h"

#include <QRect>
#include <QString>

#include <memory>
#include <vector>

// The windows a profile's scripts made, between one view of the profile giving them up
// (TConsoleFrontend::releaseWindows()) and its other view taking them over (adoptWindows()). Each stays in
// TWindowRegistry under its name throughout, so a script finds it as before; only the owner of its model changes.
struct TWindowHandover
{
    struct SubConsole
    {
        QString name;
        TWindowRegistry::SubConsoleKind kind = TWindowRegistry::SubConsoleKind::MiniConsole;
        std::unique_ptr<TConsoleModel> pModel;
        // In the main window's area; a buffer has none
        QRect geometry;
        bool visible = false;
    };
    // The lowest in the stack first
    std::vector<SubConsole> subConsoles;
};

#endif // MUDLET_TWINDOWHANDOVER_H

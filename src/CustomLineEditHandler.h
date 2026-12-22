/***************************************************************************
 *   Copyright (C) 2025 by Piotr Wilczynski - delwing@gmail.com            *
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

#ifndef MUDLET_CUSTOMLINEEDITHANDLER_H
#define MUDLET_CUSTOMLINEEDITHANDLER_H

#include "T2DMap.h"

#include <optional>

class TArea;

class CustomLineEditHandler : public T2DMap::IInteractionHandler
{
public:
    explicit CustomLineEditHandler(T2DMap& mapWidget);

    bool matches(const T2DMap::MapInteractionContext& context) const override;
    bool handle(T2DMap::MapInteractionContext& context) override;

    struct LineHit
    {
        int roomId = 0;
        QString exit;
        // The point of the line, or -1 for between points
        int point = -1;
    };
    // The custom line at this point of the map; its points count only once a line is selected
    static std::optional<LineHit> lineAt(const T2DMap& mapWidget, const TArea& area, const QPointF& mapPoint);

private:
    bool handleMousePress(T2DMap::MapInteractionContext& context);
    bool handleMouseMove(T2DMap::MapInteractionContext& context);
    bool handleMouseRelease();
    void resetSelection();

    T2DMap& mMapWidget;
};

#endif // MUDLET_CUSTOMLINEEDITHANDLER_H

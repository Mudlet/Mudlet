/***************************************************************************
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

#pragma once

#include "T2DMap.h"
#include "TMapOverlays.h"

#include <QString>

// Clickable TMapOverlays overlays: a press on one starts no selection or pan, a right-click on one with a menu opens
// that menu, and the one under the pointer is lit. Which overlay was clicked reaches scripts through the map's own
// mouse events.
class MapOverlayHandler : public T2DMap::IInteractionHandler
{
public:
    explicit MapOverlayHandler(T2DMap& mapWidget);

    bool matches(const T2DMap::MapInteractionContext& context) const override;
    bool handle(T2DMap::MapInteractionContext& context) override;
    // The clickable overlay at the pixel in this view's area and level, or nullptr
    const TMapOverlays::Overlay* overlayAt(const QPoint& widgetPosition) const;
    // From hover events, which need no mouse tracking: lights the overlay under the pointer, a hand cursor and its
    // tooltip
    void hover(const QPoint& widgetPosition);
    void leave();
    // The id of the overlay lit in this view's area, empty for none
    QString hoveredId() const;

private:
    void showMenu(const TMapOverlays::Overlay& overlay, const QPoint& widgetPosition);

    T2DMap& mMapWidget;
    bool mCursorSet = false;
    // Per view, as two views may show the same area; by id, as a script may rebuild its overlays at any time
    QString mHoveredId;
    int mHoveredArea = -1;
};

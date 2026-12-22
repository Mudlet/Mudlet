/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers - mudlet@mudlet.org           *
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

#pragma once

#include "T2DMap.h"
#include "TMapOverlays.h"

#include <QString>

// Clickable TMapOverlays overlays, through their shapes drawn over the rooms: a press on one selects no room and starts
// no selection box, a right-click on one with a menu opens that menu, and the one under the pointer is lit. Which
// overlay was pressed reaches scripts through the map's own mouse events, and a click without a drag through
// sysMapWindowOverlayClicked.
class MapOverlayHandler : public T2DMap::IInteractionHandler
{
public:
    explicit MapOverlayHandler(T2DMap& mapWidget);

    bool matches(const T2DMap::MapInteractionContext& context) const override;
    bool handle(T2DMap::MapInteractionContext& context) override;
    // The clickable overlay at the pixel in this view's area and level, or nullptr
    const TMapOverlays::Overlay* overlayAt(const QPoint& widgetPosition) const;
    // Before every press: a press whose release never came, as a dialog opened in between, is not waited on
    void forgetPress();
    // Whether the last left press went to an overlay, so its double click walks nowhere even if the press moved the view
    bool pressWasOnOverlay() const;
    // A move past the drag distance makes the press a drag, even if it comes back
    void pointerMoved(const QPoint& widgetPosition);
    // At a release: the overlay a left click was on, pressed and let go on it without a drag, else empty
    QString takeClick(Qt::MouseButton button, const QPoint& widgetPosition);
    // From hover events, which need no mouse tracking: lights the overlay under the pointer, a hand cursor and its
    // tooltip
    void hover(const QPoint& widgetPosition);
    void leave();
    // After a paint: once the overlays changed, the one lit under a pointer that has not moved may be gone, moved or
    // replaced
    void checkHover();
    // The id of the overlay lit in this view's area, empty for none
    QString hoveredId() const;

private:
    void showMenu(const TMapOverlays::Overlay& overlay, const QPoint& widgetPosition);

    T2DMap& mMapWidget;
    bool mCursorSet = false;
    // The button whose press this handler took, so it takes that release and no other
    Qt::MouseButton mPressedButton = Qt::NoButton;
    QString mPressedId;
    int mPressedArea = -1;
    bool mPressOnOverlay = false;
    // The overlay a left press began a click on, also when the press began a pan
    QString mClickId;
    int mClickArea = -1;
    QPoint mClickStart;
    // Per view, as two views may show the same area; by id, as a script may rebuild its overlays at any time
    QString mHoveredId;
    int mHoveredArea = -1;
    quint64 mHoveredRevision = 0;
    QString mHoveredTooltip;
    QPoint mHoverPosition;
    quint64 mHoverChanges = 0;
};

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

#include "MapOverlayHandler.h"

#include "LabelInteractionHandler.h"
#include "TArea.h"
#include "TMap.h"
#include "TRoomDB.h"

#include <QApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QTimer>
#include <QToolTip>

MapOverlayHandler::MapOverlayHandler(T2DMap& mapWidget)
: mMapWidget(mapWidget)
{
}

const TMapOverlays::Overlay* MapOverlayHandler::overlayAt(const QPoint& widgetPosition) const
{
    TMap* pMap = mMapWidget.mpMap;
    if (!pMap || !pMap->mapOverlays()) {
        return nullptr;
    }
    const auto mapPoint = mMapWidget.mapPointAt(widgetPosition);
    if (!mapPoint) {
        return nullptr;
    }
    // A label drawn on top of the overlays is the map's to edit
    const TArea* pArea = pMap->mpRoomDB ? pMap->mpRoomDB->getArea(mMapWidget.mAreaID) : nullptr;
    if (!mMapWidget.mMapViewOnly && pArea && LabelInteractionHandler::aboveRoomsLabelAt(mMapWidget, *pArea, widgetPosition)) {
        return nullptr;
    }
    // The level last drawn, which a level change moves mMapCenterZ away from until it repaints
    return pMap->mapOverlays()->clickableAt(mMapWidget.mAreaID, mMapWidget.lastFrameZLevel(), *mapPoint);
}

bool MapOverlayHandler::pressWasOnOverlay() const
{
    return mPressOnOverlay;
}

void MapOverlayHandler::forgetPress()
{
    mPressedButton = Qt::NoButton;
    mPressedId.clear();
    mPressOnOverlay = false;
    mClickId.clear();
}

void MapOverlayHandler::pointerMoved(const QPoint& widgetPosition)
{
    if (!mClickId.isEmpty() && (widgetPosition - mClickStart).manhattanLength() >= QApplication::startDragDistance()) {
        mClickId.clear();
    }
}

QString MapOverlayHandler::takeClick(const Qt::MouseButton button, const QPoint& widgetPosition)
{
    if (button != Qt::LeftButton) {
        return {};
    }
    const QString id = std::exchange(mClickId, QString());
    if (id.isEmpty() || mClickArea != mMapWidget.mAreaID || (widgetPosition - mClickStart).manhattanLength() >= QApplication::startDragDistance()) {
        return {};
    }
    const TMapOverlays::Overlay* overlay = overlayAt(widgetPosition);
    return overlay && overlay->id == id ? id : QString();
}

bool MapOverlayHandler::matches(const T2DMap::MapInteractionContext& context) const
{
    if (!context.event) {
        return false;
    }
    const QEvent::Type type = context.event->type();
    // A release that ends a drag another handler began stays that handler's
    if (type == QEvent::MouseButtonRelease) {
        return mPressedButton != Qt::NoButton && context.button == mPressedButton;
    }
    if (type != QEvent::MouseButtonPress || context.isInteractionInProgress) {
        return false;
    }
    if (context.button != Qt::LeftButton && context.button != Qt::RightButton) {
        return false;
    }
    const TMapOverlays::Overlay* overlay = overlayAt(context.widgetPosition);
    if (!overlay) {
        return false;
    }
    // Without a menu of its own, a right-click opens the map's
    return context.button == Qt::LeftButton || mMapWidget.mpMap->mUserMenus.contains(overlay->menu);
}

bool MapOverlayHandler::handle(T2DMap::MapInteractionContext& context)
{
    const TMapOverlays::Overlay* overlay = overlayAt(context.widgetPosition);
    if (context.event->type() == QEvent::MouseButtonPress) {
        mPressOnOverlay = context.button == Qt::LeftButton;
        if (mPressOnOverlay && overlay) {
            mClickId = overlay->id;
            mClickArea = mMapWidget.mAreaID;
            mClickStart = context.widgetPosition;
        }
        // A drag from an overlay pans where a drag pans the map, as PanInteractionHandler's press starts it
        if (context.button == Qt::LeftButton && (context.modifiers.testFlag(Qt::AltModifier) || context.isMapViewOnly)) {
            mMapWidget.setCursor(Qt::ClosedHandCursor);
            mMapWidget.mpMap->mLeftDown = true;
            return true;
        }
        mPressedButton = context.button;
        mPressedId = overlay ? overlay->id : QString();
        mPressedArea = mMapWidget.mAreaID;
        return true;
    }
    const QString pressedId = std::exchange(mPressedId, QString());
    mPressedButton = Qt::NoButton;
    // Only the menu of the overlay both pressed and let go on, in the same area, as ids are only an area's own
    if (overlay && overlay->id == pressedId && mPressedArea == mMapWidget.mAreaID && context.button == Qt::RightButton && !overlay->menu.isEmpty()) {
        showMenu(*overlay, context.widgetPosition);
    }
    return true;
}

void MapOverlayHandler::hover(const QPoint& widgetPosition)
{
    // Not during a drag or while an editing tool is in use: those own the cursor
    const bool busy = QApplication::mouseButtons() != Qt::NoButton || mMapWidget.interactionInProgress();
    const TMapOverlays::Overlay* overlay = busy ? nullptr : overlayAt(widgetPosition);
    if (!overlay) {
        leave();
        return;
    }
    mHoverPosition = widgetPosition;
    mHoverChanges = mMapWidget.mpMap->mapOverlays()->changes();
    const bool sameOverlay = overlay->id == mHoveredId && mMapWidget.mAreaID == mHoveredArea;
    if (sameOverlay && overlay->revision == mHoveredRevision) {
        return;
    }
    mHoveredRevision = overlay->revision;
    if (!sameOverlay) {
        mHoveredId = overlay->id;
        mHoveredArea = mMapWidget.mAreaID;
        mMapWidget.setCursor(Qt::PointingHandCursor);
        mCursorSet = true;
    }
    // A script that sets the same overlay again on every prompt must not bring back a tooltip that timed out
    if (!sameOverlay || overlay->tooltip != mHoveredTooltip) {
        mHoveredTooltip = overlay->tooltip;
        if (overlay->tooltip.isEmpty()) {
            QToolTip::hideText();
        } else {
            QToolTip::showText(mMapWidget.mapToGlobal(widgetPosition), overlay->tooltip, &mMapWidget);
        }
    }
    mMapWidget.update();
}

void MapOverlayHandler::leave()
{
    // A pan or another tool may have put its own cursor up since
    if (mCursorSet && mMapWidget.cursor().shape() == Qt::PointingHandCursor) {
        mMapWidget.unsetCursor();
    }
    mCursorSet = false;
    if (mHoveredId.isEmpty()) {
        return;
    }
    QToolTip::hideText();
    mHoveredId.clear();
    mHoveredArea = -1;
    mHoveredRevision = 0;
    mHoveredTooltip.clear();
    mMapWidget.update();
}

void MapOverlayHandler::checkHover()
{
    const TMapOverlays* overlays = mMapWidget.mpMap ? mMapWidget.mpMap->mapOverlays() : nullptr;
    if (mHoveredId.isEmpty() || !overlays || overlays->changes() == mHoverChanges) {
        return;
    }
    mHoverChanges = overlays->changes();
    // Not from within the paint, which hover() may ask for again
    QTimer::singleShot(0, &mMapWidget, [this] {
        if (!mHoveredId.isEmpty()) {
            hover(mHoverPosition);
        }
    });
}

QString MapOverlayHandler::hoveredId() const
{
    return mHoveredArea == mMapWidget.mAreaID ? mHoveredId : QString();
}

void MapOverlayHandler::showMenu(const TMapOverlays::Overlay& overlay, const QPoint& widgetPosition)
{
    auto* popup = new QMenu(&mMapWidget);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    mMapWidget.registerContextMenu(popup);
    mMapWidget.populateUserContextMenus(*popup, T2DMap::OverlayMenu{overlay.menu, overlay.id, mMapWidget.mAreaID});
    if (popup->isEmpty()) {
        delete popup;
        return;
    }
    mMapWidget.mPopupMenu = true;
    popup->popup(mMapWidget.mapToGlobal(widgetPosition));
    mMapWidget.update();
}

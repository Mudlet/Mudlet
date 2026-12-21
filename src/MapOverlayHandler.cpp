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

#include "MapOverlayHandler.h"

#include "TMap.h"

#include <QApplication>
#include <QMenu>
#include <QMouseEvent>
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
    return mapPoint ? pMap->mapOverlays()->clickableAt(mMapWidget.mAreaID, mMapWidget.mMapCenterZ, *mapPoint) : nullptr;
}

bool MapOverlayHandler::matches(const T2DMap::MapInteractionContext& context) const
{
    if (!context.event || context.isDialogLocked || context.isCustomLineDrawing || context.isRoomBeingMoved || context.isSizingLabel || context.isMoveLabelActive) {
        return false;
    }
    const QEvent::Type type = context.event->type();
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease) {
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
    if (!overlay) {
        return false;
    }
    if (context.button == Qt::RightButton && context.event->type() == QEvent::MouseButtonRelease) {
        showMenu(*overlay, context.widgetPosition);
    }
    return true;
}

void MapOverlayHandler::hover(const QPoint& widgetPosition)
{
    // Not during a drag or while a room or label is being moved: those own the cursor
    const bool busy = QApplication::mouseButtons() != Qt::NoButton || mMapWidget.mRoomBeingMoved || mMapWidget.mMoveLabel;
    const TMapOverlays::Overlay* overlay = busy ? nullptr : overlayAt(widgetPosition);
    if (!overlay) {
        leave();
        return;
    }
    if (overlay->id == mHoveredId && mMapWidget.mAreaID == mHoveredArea) {
        return;
    }
    mHoveredId = overlay->id;
    mHoveredArea = mMapWidget.mAreaID;
    mMapWidget.setCursor(Qt::PointingHandCursor);
    mCursorSet = true;
    if (overlay->tooltip.isEmpty()) {
        QToolTip::hideText();
    } else {
        QToolTip::showText(mMapWidget.mapToGlobal(widgetPosition), overlay->tooltip, &mMapWidget);
    }
    mMapWidget.update();
}

void MapOverlayHandler::leave()
{
    if (mCursorSet) {
        mMapWidget.unsetCursor();
        mCursorSet = false;
    }
    if (mHoveredId.isEmpty()) {
        return;
    }
    QToolTip::hideText();
    mHoveredId.clear();
    mHoveredArea = -1;
    mMapWidget.update();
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

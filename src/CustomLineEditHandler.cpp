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

#include "CustomLineEditHandler.h"

#include "TMap.h"
#include "TArea.h"
#include "TRoom.h"
#include "TRoomDB.h"

#include <QEvent>
#include <QMouseEvent>
#include <QPointF>
#include <QLineF>
#include <QMapIterator>
#include <QSetIterator>

#include <cmath>

CustomLineEditHandler::CustomLineEditHandler(T2DMap& mapWidget)
: mMapWidget(mapWidget)
{
}

bool CustomLineEditHandler::matches(const T2DMap::MapInteractionContext& context) const
{
    if (!context.event || !mMapWidget.mpMap) {
        return false;
    }

    const QEvent::Type eventType = context.event->type();

    if (eventType == QEvent::MouseButtonPress) {
        if (context.button != Qt::LeftButton) {
            return false;
        }

        if (context.isMapViewOnly || context.hasMultiSelection || context.isCustomLineDrawing) {
            return false;
        }

        return true;
    }

    if (eventType == QEvent::MouseMove) {
        if (!(context.buttons & Qt::LeftButton)) {
            return false;
        }

        return mMapWidget.mCustomLineSelectedRoom != 0 && mMapWidget.mCustomLineSelectedPoint >= 0;
    }

    if (eventType == QEvent::MouseButtonRelease) {
        if (context.button != Qt::LeftButton) {
            return false;
        }

        return mMapWidget.mCustomLineSelectedPoint >= 0;
    }

    return false;
}

bool CustomLineEditHandler::handle(T2DMap::MapInteractionContext& context)
{
    if (!context.event) {
        return false;
    }

    const QEvent::Type eventType = context.event->type();

    if (eventType == QEvent::MouseButtonPress) {
        return handleMousePress(context);
    }

    if (eventType == QEvent::MouseMove) {
        return handleMouseMove(context);
    }

    if (eventType == QEvent::MouseButtonRelease) {
        return handleMouseRelease();
    }

    return false;
}

bool CustomLineEditHandler::handleMousePress(T2DMap::MapInteractionContext& context)
{
    if (!mMapWidget.mpMap || !mMapWidget.mpMap->mpRoomDB || !context.area) {
        resetSelection();
        return false;
    }

    const auto hit = lineAt(mMapWidget, *context.area, context.mapPoint);
    if (!hit) {
        resetSelection();
        return false;
    }

    // A point may be on a different line from the one selected so far.
    mMapWidget.mCustomLineSelectedRoom = hit->roomId;
    mMapWidget.mCustomLineSelectedExit = hit->exit;
    mMapWidget.mCustomLineSelectedPoint = hit->point;
    if (hit->point < 0) {
        mMapWidget.repaint();
    }
    return true;
}

std::optional<CustomLineEditHandler::LineHit> CustomLineEditHandler::lineAt(const T2DMap& mapWidget, const TArea& area, const QPointF& mapPoint)
{
    // Grid mode draws no custom lines, and neither does a hidden room
    if (area.gridMode) {
        return std::nullopt;
    }

    const float mx = static_cast<float>(mapPoint.x());
    const float my = static_cast<float>(mapPoint.y());

    QSetIterator<int> roomIterator(area.rooms);

    while (roomIterator.hasNext()) {
        const int currentRoomId = roomIterator.next();
        const TRoom* room = mapWidget.mpMap->mpRoomDB->getRoom(currentRoomId);
        // A line is drawn on its room's level only
        if (!room || room->isHidden() || room->z() != mapWidget.mMapCenterZ) {
            continue;
        }

        QMapIterator<QString, QList<QPointF>> lineIterator(room->customLines);
        while (lineIterator.hasNext()) {
            lineIterator.next();
            const QList<QPointF>& linePoints = lineIterator.value();
            if (linePoints.isEmpty()) {
                continue;
            }

            float oldX = 0.0F;
            float oldY = 0.0F;
            float newX = 0.0F;
            float newY = 0.0F;

            for (int pointIndex = 0; pointIndex < linePoints.size(); ++pointIndex) {
                if (pointIndex == 0) {
                    oldX = room->x();
                    oldY = room->y();
                    newX = static_cast<float>(linePoints[0].x());
                    newY = static_cast<float>(linePoints[0].y());
                } else {
                    oldX = newX;
                    oldY = newY;
                    newX = static_cast<float>(linePoints[pointIndex].x());
                    newY = static_cast<float>(linePoints[pointIndex].y());
                }

                if (mapWidget.mCustomLineSelectedRoom != 0) {
                    if (std::fabs(mx - newX) <= 0.25F && std::fabs(my - newY) <= 0.25F) {
                        return LineHit{room->getId(), lineIterator.key(), pointIndex};
                    }
                }

                const QLineF lineSegment(oldX, oldY, newX, newY);
                const QLineF normalVector = lineSegment.normalVector();

                QLineF testLine1;
                testLine1.setP1(mapPoint);
                testLine1.setAngle(normalVector.angle());
                testLine1.setLength(0.1);

                QLineF testLine2;
                testLine2.setP1(mapPoint);
                testLine2.setAngle(normalVector.angle());
                testLine2.setLength(-0.1);

                QPointF intersectionPoint;
                const auto intersection1 = lineSegment.intersects(testLine1, &intersectionPoint);
                const auto intersection2 = lineSegment.intersects(testLine2, &intersectionPoint);
                if (intersection1 == QLineF::BoundedIntersection || intersection2 == QLineF::BoundedIntersection) {
                    return LineHit{room->getId(), lineIterator.key(), -1};
                }
            }
        }
    }

    return std::nullopt;
}

bool CustomLineEditHandler::handleMouseMove(T2DMap::MapInteractionContext& context)
{
    if (!(context.buttons & Qt::LeftButton)) {
        return false;
    }

    if (!mMapWidget.mpMap || !mMapWidget.mpMap->mpRoomDB) {
        mMapWidget.mCustomLineSelectedPoint = -1;
        return false;
    }

    TRoom* room = mMapWidget.mpMap->mpRoomDB->getRoom(mMapWidget.mCustomLineSelectedRoom);
    if (!room) {
        mMapWidget.mCustomLineSelectedPoint = -1;
        return false;
    }

    if (!room->customLines.contains(mMapWidget.mCustomLineSelectedExit)) {
        mMapWidget.mCustomLineSelectedPoint = -1;
        return false;
    }

    QList<QPointF>& points = room->customLines[mMapWidget.mCustomLineSelectedExit];
    if (mMapWidget.mCustomLineSelectedPoint < 0 || mMapWidget.mCustomLineSelectedPoint >= points.size()) {
        mMapWidget.mCustomLineSelectedPoint = -1;
        return false;
    }

    QPointF newPoint = context.mapPoint;
    if (mMapWidget.isSnapCustomLinePointsToGridEnabled()) {
        newPoint = mMapWidget.snapPointToGrid(newPoint);
    }

    points[mMapWidget.mCustomLineSelectedPoint] = newPoint;
    room->calcRoomDimensions();
    mMapWidget.repaint();
    mMapWidget.mpMap->setUnsaved("CustomLineEditHandler::handleMouseMove");

    return true;
}

bool CustomLineEditHandler::handleMouseRelease()
{
    return false;
}

void CustomLineEditHandler::resetSelection()
{
    mMapWidget.mCustomLineSelectedRoom = 0;
    mMapWidget.mCustomLineSelectedExit.clear();
    mMapWidget.mCustomLineSelectedPoint = -1;
}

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

#include "LabelInteractionHandler.h"

#include "CustomLineEditHandler.h"
#include "TArea.h"
#include "TMap.h"
#include "TMapLabel.h"
#include "TRoomDB.h"

#include <QMap>
#include <QAction>
#include <QImage>
#include <QMenu>
#include <QMouseEvent>
#include <QMutableMapIterator>
#include <QRectF>
#include <QtGlobal>

#include <optional>

static QRectF labelClickRect(const T2DMap& mapWidget, const TMapLabel& label)
{
    const float labelX = label.pos.x() * mapWidget.mRoomWidth + mapWidget.mRX;
    const float labelY = label.pos.y() * mapWidget.mRoomHeight * -1 + mapWidget.mRY;
    return QRectF(labelX, labelY, label.clickSize.width(), label.clickSize.height());
}

// An SVG label rarely fills its rectangle, so it is hit only where its picture is drawn
static bool labelHit(const T2DMap& mapWidget, const TMapLabel& label, const QPointF& position)
{
    const QRectF rect = labelClickRect(mapWidget, label);
    if (!rect.contains(position)) {
        return false;
    }
    if (label.svg.isEmpty() || label.pix.isNull()) {
        return true;
    }
    return TMapLabel::isDrawnAt(label.hitImage(), QPointF((position.x() - rect.x()) / rect.width(), (position.y() - rect.y()) / rect.height()));
}

LabelInteractionHandler::LabelInteractionHandler(T2DMap& mapWidget)
: mMapWidget(mapWidget)
{
}

bool LabelInteractionHandler::matches(const T2DMap::MapInteractionContext& context) const
{
    if (!context.event || !mMapWidget.mpMap) {
        return false;
    }

    switch (context.event->type()) {
    case QEvent::MouseButtonPress:
        if (context.button == Qt::LeftButton && context.isMoveLabelActive) {
            return !context.isMapViewOnly;
        }

        if (!context.area || context.isCustomLineDrawing) {
            return false;
        }

        // Alt and the left button pan the map while editing too
        if (context.button == Qt::LeftButton) {
            return !context.isMapViewOnly && !context.modifiers.testFlag(Qt::AltModifier);
        }

        if (context.button == Qt::RightButton) {
            return !context.isMapViewOnly;
        }

        return false;
    case QEvent::MouseMove:
        return context.isLabelHighlighted || context.isMoveLabelActive;
    case QEvent::MouseButtonRelease:
        return false;
    default:
        return false;
    }
}

bool LabelInteractionHandler::handle(T2DMap::MapInteractionContext& context)
{
    if (!context.event) {
        return false;
    }

    switch (context.event->type()) {
    case QEvent::MouseButtonPress:
        return handleMousePress(context);
    case QEvent::MouseMove:
        return handleMouseMove(context);
    case QEvent::MouseButtonRelease:
        return handleMouseRelease(context);
    default:
        return false;
    }
}

bool LabelInteractionHandler::handleMousePress(T2DMap::MapInteractionContext& context) const
{
    auto* area = context.area;
    if (!area) {
        if (context.button == Qt::RightButton) {
            mMapWidget.mLabelHighlighted = false;
            mMapWidget.update();
        }
        context.isLabelHighlighted = false;
        return false;
    }

    std::optional<bool> coveredHere;
    // A label drawn under the rooms is their backdrop, so a room or custom line in front of it takes the click -
    // but not from a label being moved from its menu, which stays under the mouse
    const auto yields = [&](const TMapLabel& label) {
        if (label.showOnTop || (label.highlight && mMapWidget.mMoveLabel)) {
            return false;
        }
        if (!coveredHere) {
            coveredHere = mMapWidget.roomIdAtWidgetPosition(context.widgetPosition, area).has_value() || CustomLineEditHandler::lineAt(mMapWidget, *area, context.mapPoint).has_value();
        }
        return *coveredHere;
    };
    // The one drawn last of those under the click: by id, those above the rooms after those below
    const auto frontLabel = [&]() {
        std::optional<int> front;
        for (const auto& [id, label] : area->mMapLabels.asKeyValueRange()) {
            if (label.pos.z() != mMapWidget.mMapCenterZ || (front && !label.showOnTop && area->mMapLabels[*front].showOnTop)) {
                continue;
            }
            if (labelHit(mMapWidget, label, context.widgetPosition) && !yields(label)) {
                front = id;
            }
        }
        return front;
    };

    if (context.button == Qt::LeftButton) {
        if (mMapWidget.mMoveLabel) {
            mMapWidget.mMoveLabel = false;
            context.isMoveLabelActive = false;
            mMapWidget.setMouseTracking(false);
            mMapWidget.mLabelHighlighted = false;
            context.isLabelHighlighted = false;
            mMapWidget.mHelpMsg.clear();

            if (area && !area->mMapLabels.isEmpty()) {
                for (auto& mapLabel : area->mMapLabels) {
                    if (mapLabel.highlight) {
                        mapLabel.highlight = false;
                    }
                }
            }

            mMapWidget.update();
            return true;
        }

        if (area->mMapLabels.isEmpty() || mMapWidget.isLabelMovedInAnotherView()) {
            return false;
        }

        // A picked-up label under the click is put down, also over a room or another label; otherwise the front one
        // is picked up. Either way no other label stays picked up, as all of them would follow the mouse.
        std::optional<int> clicked;
        for (const auto& [id, mapLabel] : area->mMapLabels.asKeyValueRange()) {
            if (mapLabel.highlight && mapLabel.pos.z() == mMapWidget.mMapCenterZ && labelHit(mMapWidget, mapLabel, context.widgetPosition)) {
                clicked = id;
                break;
            }
        }
        if (!clicked) {
            clicked = frontLabel();
        }
        bool pickedUp = false;
        for (auto it = area->mMapLabels.begin(); it != area->mMapLabels.end(); ++it) {
            TMapLabel& mapLabel = it.value();
            if (clicked && it.key() == *clicked) {
                mapLabel.highlight = !mapLabel.highlight;
                pickedUp = mapLabel.highlight;
                mGrabOffset = QPointF(context.mapX - mapLabel.pos.x(), context.mapY - mapLabel.pos.y());
            } else {
                mapLabel.highlight = false;
            }
        }
        mMapWidget.mLabelHighlighted = pickedUp;
        context.isLabelHighlighted = pickedUp;
        mMapWidget.update();
        return clicked.has_value();
    }

    if (context.button == Qt::RightButton) {
        // The menu about to open is the selected line's, so a click on another line selects that one first
        if (mMapWidget.mCustomLineSelectedRoom != 0) {
            const auto hit = CustomLineEditHandler::lineAt(mMapWidget, *area, context.mapPoint);
            if (hit && (hit->roomId != mMapWidget.mCustomLineSelectedRoom || hit->exit != mMapWidget.mCustomLineSelectedExit)) {
                mMapWidget.mCustomLineSelectedRoom = hit->roomId;
                mMapWidget.mCustomLineSelectedExit = hit->exit;
                mMapWidget.mCustomLineSelectedPoint = hit->point;
                mMapWidget.update();
            }
        }
        if (mMapWidget.isLabelMovedInAnotherView()) {
            return false;
        }

        // Move and Delete act on every highlighted label
        const std::optional<int> clicked = frontLabel();
        const bool labelFound = clicked.has_value();
        for (auto it = area->mMapLabels.begin(); it != area->mMapLabels.end(); ++it) {
            it->highlight = labelFound && it.key() == *clicked;
        }
        mMapWidget.mLabelHighlighted = labelFound;
        context.isLabelHighlighted = labelFound;
        mMapWidget.update();

        if (!labelFound) {
            return false;
        }

        bool clearedRoomSelection = false;
        if (!mMapWidget.mMultiSelectionSet.isEmpty()) {
            mMapWidget.clearSelection();
            mMapWidget.mMultiSelectionSet.clear();
            clearedRoomSelection = true;
        }

        if (mMapWidget.mMultiSelectionHighlightRoomId != 0) {
            mMapWidget.mMultiSelectionHighlightRoomId = 0;
            clearedRoomSelection = true;
        }

        if (clearedRoomSelection) {
            mMapWidget.updateSelectionWidget();
        }

        auto* popup = new QMenu(&mMapWidget);
        popup->setToolTipsVisible(true);
        popup->setAttribute(Qt::WA_DeleteOnClose);
        mMapWidget.registerContextMenu(popup);

        //: 2D Mapper context menu (label) item
        auto* moveLabel = new QAction(mMapWidget.tr("Move"), popup);
        //: 2D Mapper context menu item (label) tooltip
        moveLabel->setToolTip(mMapWidget.tr("Move label"));
        QObject::connect(moveLabel, &QAction::triggered, &mMapWidget, &T2DMap::slot_moveLabel);

        //: 2D Mapper context menu (label) item
        auto* deleteLabel = new QAction(mMapWidget.tr("Delete"), popup);
        //: 2D Mapper context menu (label) item tooltip
        deleteLabel->setToolTip(mMapWidget.tr("Delete label"));
        QObject::connect(deleteLabel, &QAction::triggered, &mMapWidget, &T2DMap::slot_deleteLabel);

        popup->addAction(moveLabel);
        popup->addAction(deleteLabel);

        mMapWidget.mPopupMenu = true;
        popup->popup(mMapWidget.mapToGlobal(context.widgetPosition));
        mMapWidget.update();

        return true;
    }

    return false;
}

std::optional<int> LabelInteractionHandler::pickedUpLabel() const
{
    const TArea* area = mMapWidget.mpMap && mMapWidget.mpMap->mpRoomDB ? mMapWidget.mpMap->mpRoomDB->getArea(mMapWidget.mAreaID) : nullptr;
    if (area) {
        for (const auto& [id, label] : area->mMapLabels.asKeyValueRange()) {
            if (label.highlight) {
                return id;
            }
        }
    }
    return std::nullopt;
}

void LabelInteractionHandler::putDown(const int labelId)
{
    TArea* area = mMapWidget.mpMap->mpRoomDB->getArea(mMapWidget.mAreaID);
    if (area && area->mMapLabels.contains(labelId)) {
        area->mMapLabels[labelId].highlight = false;
    }
    mMapWidget.mLabelHighlighted = false;
}

QList<int> LabelInteractionHandler::belowRoomsLabelsAt(const T2DMap& mapWidget, const TArea& area, const QPoint& widgetPosition)
{
    QList<int> labelIds;
    for (const auto& [id, label] : area.mMapLabels.asKeyValueRange()) {
        if (!label.showOnTop && qRound(label.pos.z()) == mapWidget.mMapCenterZ && labelHit(mapWidget, label, widgetPosition)) {
            labelIds.prepend(id);
        }
    }
    return labelIds;
}

bool LabelInteractionHandler::handleMouseMove(T2DMap::MapInteractionContext& context) const
{
    if (!mMapWidget.mpMap || !mMapWidget.mpMap->mpRoomDB) {
        return false;
    }

    if (mMapWidget.mLabelHighlighted) {
        auto* area = mMapWidget.mpMap->mpRoomDB->getArea(mMapWidget.mAreaID);
        if (!area || area->mMapLabels.isEmpty()) {
            return false;
        }

        bool needUpdate = false;
        bool needToSave = false;
        QMapIterator<int, TMapLabel> iterator(area->mMapLabels);
        while (iterator.hasNext()) {
            iterator.next();
            auto mapLabel = iterator.value();
            if (qRound(mapLabel.pos.z()) != mMapWidget.mMapCenterZ) {
                continue;
            }
            if (!mapLabel.highlight) {
                continue;
            }

            // One moved from its menu has its corner at the mouse, as the menu put it there
            const QPointF offset = mMapWidget.mMoveLabel ? QPointF() : mGrabOffset;
            mapLabel.pos = QVector3D(static_cast<float>(context.mapX - offset.x()), static_cast<float>(context.mapY - offset.y()), static_cast<float>(mMapWidget.mMapCenterZ));
            area->mMapLabels[iterator.key()] = mapLabel;
            needUpdate = true;
            if (!mapLabel.temporary) {
                needToSave = true;
            }
        }
        if (needUpdate) {
            mMapWidget.update();
            if (needToSave) {
                mMapWidget.mpMap->setUnsaved(__func__);
            }
        }
        return true;
    }

    return false;
}

bool LabelInteractionHandler::handleMouseRelease(T2DMap::MapInteractionContext& context) const
{
    Q_UNUSED(context)
    return false;
}

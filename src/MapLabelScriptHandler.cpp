/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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

#include "MapLabelScriptHandler.h"

#include "Host.h"
#include "MiddleMousePanHandler.h"
#include "TArea.h"
#include "TLuaInterpreter.h"
#include "TMap.h"
#include "TMapLabel.h"
#include "TMapPainter.h"
#include "TRoomDB.h"

#include <QApplication>
#include <QCursor>
#include <QMenu>
#include <QMouseEvent>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <utility>

MapLabelScriptHandler::MapLabelScriptHandler(T2DMap& mapWidget)
: mMapWidget(mapWidget)
{
}

std::shared_ptr<TMapLabelScript> MapLabelScriptHandler::labelAt(const QPoint& widgetPosition, const Wanted wanted, int* labelId) const
{
    TMap* pMap = mMapWidget.mpMap;
    if (!pMap || !pMap->mpRoomDB || mMapWidget.mDialogLock || (!mMapWidget.mMapViewOnly && wanted != Wanted::ToolTip)) {
        return {};
    }
    auto wants = [this, wanted](const TMapLabelScript& script) {
        switch (wanted) {
        case Wanted::Clicks:
            return script.takesClicks();
        case Wanted::RightClicks:
            return script.click || opensMenu(script);
        case Wanted::Hover:
            return script.answersHover();
        case Wanted::ToolTip:
            return !script.toolTip.isEmpty();
        }
        return false;
    };
    TArea* pArea = pMap->mpRoomDB->getArea(mMapWidget.mAreaID);
    if (!pArea || pArea->mMapLabels.isEmpty()) {
        return {};
    }
    std::optional<bool> roomInFront;
    // The level last drawn, which a level change moves mMapCenterZ away from until it repaints
    const int z = mMapWidget.lastFrameZLevel();
    for (const bool onTop : {true, false}) {
        for (auto it = pArea->mMapLabels.end(); it != pArea->mMapLabels.begin();) {
            --it;
            TMapLabel& label = it.value();
            if (!label.script || label.showOnTop != onTop || label.pos.z() != z || label.size.isEmpty()) {
                continue;
            }
            if (!wants(*label.script)) {
                continue;
            }
            // The label's clickSize is from the view that drew it last
            const QSize size = TMapPainter::drawnLabelSize(label, mMapWidget.mRoomWidth, mMapWidget.mRoomHeight);
            const QRectF rect(label.pos.x() * mMapWidget.mRoomWidth + mMapWidget.mRX, label.pos.y() * mMapWidget.mRoomHeight * -1 + mMapWidget.mRY, size.width(), size.height());
            if (!rect.contains(widgetPosition)) {
                continue;
            }
            if (!onTop) {
                if (!roomInFront) {
                    roomInFront = mMapWidget.roomIdAtWidgetPosition(widgetPosition, pArea).has_value();
                }
                if (*roomInFront) {
                    return {};
                }
            }
            const QPointF fraction((widgetPosition.x() - rect.x()) / rect.width(), (widgetPosition.y() - rect.y()) / rect.height());
            if (label.script->drawnAt(label, fraction)) {
                if (labelId) {
                    *labelId = it.key();
                }
                return label.script;
            }
        }
    }
    return {};
}

// addMapEvent() takes a menu that was never added, so its entries say whether there is anything to open
bool MapLabelScriptHandler::opensMenu(const TMapLabelScript& script) const
{
    if (script.menu.isEmpty()) {
        return false;
    }
    const auto& menus = mMapWidget.mpMap->mUserMenus;
    const auto& actions = mMapWidget.mpMap->mUserActions;
    return std::any_of(menus.cbegin(),
                       menus.cend(),
                       [&script](const QStringList& menu) {
                           return menu.value(0) == script.menu;
                       })
           || std::any_of(actions.cbegin(), actions.cend(), [&script](const QStringList& action) {
                  return action.value(1) == script.menu;
              });
}

// A middle click pans on with no button held, and hides the cursor
bool MapLabelScriptHandler::isPanning() const
{
    return mMapWidget.mMiddleMousePanHandler && mMapWidget.mMiddleMousePanHandler->isActive();
}

void MapLabelScriptHandler::runCallback(const std::shared_ptr<TMapLabelScript>& script, int TMapLabelScript::* callback, const QEvent& event) const
{
    // The shared script keeps the function alive should the callback delete its own label
    if (script && script.get()->*callback && mMapWidget.mpHost) {
        mMapWidget.mpHost->getLuaInterpreter()->callLabelCallbackEvent(script.get()->*callback, &event);
    }
}

void MapLabelScriptHandler::pressed(const QMouseEvent& event)
{
    mPressed.reset();
    mPressedButton = Qt::NoButton;
    // A press while panning ends the pan, and is no more than that
    if (isPanning() || (event.button() != Qt::LeftButton && event.button() != Qt::RightButton)) {
        return;
    }
    if (auto script = labelAt(event.pos(), event.button() == Qt::RightButton ? Wanted::RightClicks : Wanted::Clicks)) {
        mPressed = script;
        mPressedButton = event.button();
        mPressStart = event.pos();
    }
}

void MapLabelScriptHandler::pointerMoved(const QPoint& widgetPosition)
{
    if (!mPressed.expired() && (widgetPosition - mPressStart).manhattanLength() >= QApplication::startDragDistance()) {
        mPressed.reset();
    }
}

void MapLabelScriptHandler::released(const QMouseEvent& event)
{
    auto pressed = mPressed.lock();
    mPressed.reset();
    if (!pressed || event.button() != mPressedButton || (event.pos() - mPressStart).manhattanLength() >= QApplication::startDragDistance()) {
        return;
    }
    int labelId = 0;
    if (labelAt(event.pos(), event.button() == Qt::RightButton ? Wanted::RightClicks : Wanted::Clicks, &labelId) != pressed) {
        return;
    }
    if (event.button() == Qt::RightButton && opensMenu(*pressed)) {
        showMenu(pressed, labelId, event.pos());
    } else {
        runCallback(pressed, &TMapLabelScript::click, event);
    }
}

bool MapLabelScriptHandler::doubleClicked(const QMouseEvent& event)
{
    mPressed.reset();
    auto script = labelAt(event.pos(), Wanted::Clicks);
    if (!script) {
        return false;
    }
    if (!script->doubleClick) {
        // Two quick clicks, then
        this->pressed(event);
        return true;
    }
    runCallback(script, &TMapLabelScript::doubleClick, event);
    return true;
}

bool MapLabelScriptHandler::matches(const T2DMap::MapInteractionContext& context) const
{
    if (!context.event || context.button != Qt::RightButton || mPressedButton != Qt::RightButton || mPressed.expired()) {
        return false;
    }
    return context.event->type() == QEvent::MouseButtonPress || context.event->type() == QEvent::MouseButtonRelease;
}

bool MapLabelScriptHandler::handle(T2DMap::MapInteractionContext& context)
{
    Q_UNUSED(context)
    return true;
}

void MapLabelScriptHandler::showMenu(const std::shared_ptr<TMapLabelScript>& script, const int labelId, const QPoint& widgetPosition)
{
    auto* popup = new QMenu(&mMapWidget);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    mMapWidget.registerContextMenu(popup);
    mMapWidget.populateUserContextMenus(*popup, T2DMap::LabelMenu{script->menu, mMapWidget.mAreaID, labelId, script});
    if (popup->isEmpty()) {
        delete popup;
        return;
    }
    mMapWidget.mPopupMenu = true;
    popup->popup(mMapWidget.mapToGlobal(widgetPosition));
    mMapWidget.update();
}

void MapLabelScriptHandler::hover(const QPoint& widgetPosition)
{
    // A drag keeps the label it began over, as the pan or tool it is owns the cursor
    if (QApplication::mouseButtons() != Qt::NoButton || isPanning()) {
        return;
    }
    // A click edits the label then, so nothing may promise that it runs the script. One carried from its menu needs no
    // tooltip under the pointer.
    if (!mMapWidget.mMapViewOnly) {
        dropHover();
        const auto named = mMapWidget.mMoveLabel ? nullptr : labelAt(widgetPosition, Wanted::ToolTip);
        showToolTip(named ? named->toolTip : QString(), widgetPosition);
        return;
    }
    int labelId = -1;
    auto script = labelAt(widgetPosition, Wanted::Hover, &labelId);
    if (!script) {
        leave();
        return;
    }
    if (script != mHovered) {
        leave();
        mHovered = script;
        const QEnterEvent enter(widgetPosition, widgetPosition, mMapWidget.mapToGlobal(widgetPosition));
        runCallback(script, &TMapLabelScript::onEnter, enter);
    }
    setLit(script->hasHoverPicture() ? labelId : -1);
    if (script->cursor) {
        mMapWidget.setCursor(*script->cursor);
        mCursorSet = true;
    } else if (mCursorSet) {
        mMapWidget.unsetCursor();
        mCursorSet = false;
    }
    showToolTip(script->toolTip, widgetPosition);
}

void MapLabelScriptHandler::showToolTip(const QString& text, const QPoint& widgetPosition)
{
    // A script that sets the same tooltip again on every prompt must not bring back one that timed out
    if (text == mToolTipShown) {
        return;
    }
    mToolTipShown = text;
    if (text.isEmpty()) {
        QToolTip::hideText();
    } else {
        QToolTip::showText(mMapWidget.mapToGlobal(widgetPosition), text, &mMapWidget);
    }
}

void MapLabelScriptHandler::setLit(const int labelId)
{
    if (labelId != mLitLabelId || mMapWidget.mAreaID != mLitAreaId) {
        mLitLabelId = labelId;
        mLitAreaId = mMapWidget.mAreaID;
        mMapWidget.update();
    }
}

void MapLabelScriptHandler::leave()
{
    showToolTip(QString(), QPoint());
    dropHover();
}

void MapLabelScriptHandler::forget()
{
    mPressed.reset();
    mHovered.reset();
    leave();
}

void MapLabelScriptHandler::dropHover()
{
    setLit(-1);
    if (mCursorSet) {
        // A pan has put its own in place, and takes it away itself
        if (!isPanning()) {
            mMapWidget.unsetCursor();
        }
        mCursorSet = false;
    }
    if (const auto hovered = std::exchange(mHovered, nullptr)) {
        runCallback(hovered, &TMapLabelScript::onLeave, QEvent(QEvent::Leave));
    }
}

void MapLabelScriptHandler::checkHover()
{
    if (mHoverCheckPending || !mMapWidget.underMouse()) {
        return;
    }
    mHoverCheckPending = true;
    // Not from within the paint, as a callback may ask for another
    QTimer::singleShot(0, &mMapWidget, [this] {
        mHoverCheckPending = false;
        if (mMapWidget.underMouse()) {
            hover(mMapWidget.mapFromGlobal(QCursor::pos()));
        }
    });
}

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

#pragma once

#include "T2DMap.h"

#include <memory>

class TMapLabelScript;
class QMouseEvent;

// Map labels a script gave callbacks, a tooltip or a cursor, while the map is being viewed rather than edited. A press
// and release on one without a drag is its click, so a drag from it still pans; a right press on one that takes
// clicks opens no map menu. Only where the label's picture is drawn counts, and a label drawn below the rooms gives
// way to a room in front of it. A right click on one with a menu that has entries opens that menu. While editing, only
// the tooltip shows.
class MapLabelScriptHandler : public T2DMap::IInteractionHandler
{
public:
    explicit MapLabelScriptHandler(T2DMap& mapWidget);

    bool matches(const T2DMap::MapInteractionContext& context) const override;
    bool handle(T2DMap::MapInteractionContext& context) override;

    // Only ToolTip finds one while the map is being edited
    enum class Wanted { Clicks, RightClicks, Hover, ToolTip };
    // The script of the topmost label at the pixel on the level shown that wants it
    std::shared_ptr<TMapLabelScript> labelAt(const QPoint& widgetPosition, Wanted wanted, int* labelId = nullptr) const;
    // Before every press is dispatched
    void pressed(const QMouseEvent& event);
    // A move past the drag distance makes the press a drag, even if it comes back
    void pointerMoved(const QPoint& widgetPosition);
    // After a release is dispatched: the click callback or the menu of the label pressed and let go on without a drag
    void released(const QMouseEvent& event);
    // Whether a label took the double click, which then walks nowhere
    bool doubleClicked(const QMouseEvent& event);
    // From hover events, which need no mouse tracking
    void hover(const QPoint& widgetPosition);
    void leave();
    // Without telling the scripts, whose Lua state is about to close
    void forget();
    // After a paint: the label under a pointer that has not moved may have gone, moved or been given other callbacks
    void checkHover();
    // The label under the pointer drawn with its hover picture, or -1
    int litLabelId(int areaId) const { return areaId == mLitAreaId ? mLitLabelId : -1; }

private:
    void showToolTip(const QString& text, const QPoint& widgetPosition);
    // All of a hover but its tooltip: the hover picture, the cursor and the leave callback
    void dropHover();
    void setLit(int labelId);
    bool opensMenu(const TMapLabelScript& script) const;
    bool isPanning() const;
    void showMenu(const std::shared_ptr<TMapLabelScript>& script, int labelId, const QPoint& widgetPosition);
    void runCallback(const std::shared_ptr<TMapLabelScript>& script, int TMapLabelScript::* callback, const QEvent& event) const;

    T2DMap& mMapWidget;
    std::weak_ptr<TMapLabelScript> mPressed;
    Qt::MouseButton mPressedButton = Qt::NoButton;
    QPoint mPressStart;
    // Kept from a label deleted under the pointer until its leave callback has run
    std::shared_ptr<TMapLabelScript> mHovered;
    bool mHoverCheckPending = false;
    bool mCursorSet = false;
    QString mToolTipShown;
    int mLitLabelId = -1;
    int mLitAreaId = -1;
};

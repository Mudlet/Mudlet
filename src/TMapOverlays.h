#ifndef MUDLET_TMAPOVERLAYS_H
#define MUDLET_TMAPOVERLAYS_H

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

#include <QColor>
#include <QHash>
#include <QList>
#include <QPainterPath>
#include <QPolygonF>
#include <QString>

#include <functional>
#include <optional>

// Shapes that scripts lay over an area's 2D view, kept per area and never saved with the map. What they mean is the
// script's business: Mudlet draws them, lights a clickable one under the pointer and says which was clicked.
class TMapOverlays
{
public:
    struct Shape
    {
        // Room units, y northward as room coordinates are
        QPolygonF points;
        // A closed shape is an outline that can be filled; an open one is a line through its points
        bool closed = false;
        // Rounds a closed shape's corners, in room units
        qreal radius = 0.0;
        // No fill when invalid
        QColor fill;
        // The outline or line; none when invalid
        QColor color{Qt::white};
        // In room units
        qreal width = 0.05;
        bool dash = false;
        // Centred on the shape, as large as its height allows and shrunk to its width
        QString text;
        QColor textColor{Qt::white};
        // Drawn under exits and rooms instead of over them
        bool under = false;
    };

    struct Overlay
    {
        QString id;
        int z = 0;
        QString tooltip;
        // Lit whole under the pointer and named in the map's mouse events; a clickable overlay is hit inside its closed shapes
        bool clickable = false;
        // An addMapMenu() menu to open on a right-click, instead of the map's own
        QString menu;
        QList<Shape> shapes;
        // Set anew by set(), so what was drawn from an older version is known to be stale
        quint64 revision = 0;

        // Inside one of its closed shapes drawn over the rooms
        bool contains(const QPointF& mapPoint) const;
        // Clickable, with a closed shape drawn over the rooms to click
        bool canBeClicked() const;
    };

    // Replaces the overlay with that id, which keeps its place in the drawing order
    void set(int areaId, const Overlay& overlay);
    bool remove(int areaId, const QString& id);
    // All areas' overlays when areaId is nullopt: also when the map is cleared or another is loaded
    void clear(std::optional<int> areaId = std::nullopt);
    const QList<Overlay>& overlays(int areaId) const;
    // The topmost clickable overlay on that level at the point, drawn last, or nullptr; shapes under the rooms are
    // only drawn, so the rooms, lines and labels over them keep their clicks
    const Overlay* clickableAt(int areaId, int z, const QPointF& mapPoint) const;
    // Whether an overlay that can be clicked opens that menu, which then stays out of the map's own right-click menu
    bool opensMenu(const QString& menu) const;
    // Counts every set, removal and clear, so a view can tell its overlays changed since it last looked
    quint64 changes() const { return mChanges; }

    // A closed shape's outline, its corners rounded, through the point transform given
    static QPainterPath outline(const Shape& shape, const std::function<QPointF(const QPointF&)>& toWidget, qreal radiusScale);

private:
    QHash<int, QList<Overlay>> mOverlays;
    quint64 mChanges = 0;
};

#endif // MUDLET_TMAPOVERLAYS_H

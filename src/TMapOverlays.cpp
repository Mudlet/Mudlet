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

#include "TMapOverlays.h"

#include <QLineF>

#include <algorithm>

static bool takesClicks(const TMapOverlays::Shape& shape)
{
    return !shape.under && shape.closed && shape.points.size() > 2;
}

bool TMapOverlays::Overlay::contains(const QPointF& mapPoint) const
{
    return std::any_of(shapes.cbegin(), shapes.cend(), [&mapPoint](const Shape& shape) {
        if (!takesClicks(shape) || !shape.points.boundingRect().contains(mapPoint)) {
            return false;
        }
        // A rounded corner's cut-off point is outside what is drawn
        if (shape.radius > 0.0) {
            return outline(
                           shape,
                           [](const QPointF& point) {
                               return point;
                           },
                           1.0)
                    .contains(mapPoint);
        }
        return shape.points.containsPoint(mapPoint, Qt::OddEvenFill);
    });
}

bool TMapOverlays::Overlay::canBeClicked() const
{
    return clickable && std::any_of(shapes.cbegin(), shapes.cend(), takesClicks);
}

void TMapOverlays::set(const int areaId, const Overlay& overlay)
{
    static quint64 nextRevision = 0;
    ++mChanges;
    QList<Overlay>& list = mOverlays[areaId];
    for (Overlay& existing : list) {
        if (existing.id == overlay.id) {
            existing = overlay;
            existing.revision = ++nextRevision;
            return;
        }
    }
    list.append(overlay);
    list.last().revision = ++nextRevision;
}

bool TMapOverlays::remove(const int areaId, const QString& id)
{
    auto it = mOverlays.find(areaId);
    if (it == mOverlays.end()) {
        return false;
    }
    const bool removed = it->removeIf([&id](const Overlay& overlay) {
        return overlay.id == id;
    }) > 0;
    if (removed) {
        ++mChanges;
    }
    return removed;
}

void TMapOverlays::clear(const std::optional<int> areaId)
{
    if (areaId ? !overlays(*areaId).isEmpty() : !mOverlays.isEmpty()) {
        ++mChanges;
    }
    if (areaId) {
        mOverlays.remove(*areaId);
    } else {
        mOverlays.clear();
    }
}

const QList<TMapOverlays::Overlay>& TMapOverlays::overlays(const int areaId) const
{
    static const QList<Overlay> cNone;
    auto it = mOverlays.constFind(areaId);
    return it == mOverlays.cend() ? cNone : it.value();
}

const TMapOverlays::Overlay* TMapOverlays::clickableAt(const int areaId, const int z, const QPointF& mapPoint) const
{
    const QList<Overlay>& list = overlays(areaId);
    for (auto it = list.crbegin(); it != list.crend(); ++it) {
        if (it->clickable && it->z == z && it->contains(mapPoint)) {
            return &*it;
        }
    }
    return nullptr;
}

bool TMapOverlays::opensMenu(const QString& menu) const
{
    if (menu.isEmpty()) {
        return false;
    }
    for (const QList<Overlay>& list : mOverlays) {
        for (const Overlay& overlay : list) {
            if (overlay.menu == menu && overlay.canBeClicked()) {
                return true;
            }
        }
    }
    return false;
}

QPainterPath TMapOverlays::outline(const Shape& shape, const std::function<QPointF(const QPointF&)>& toWidget, const qreal radiusScale)
{
    QPolygonF points;
    for (const QPointF& point : shape.points) {
        points.append(toWidget(point));
    }
    QPainterPath path;
    const qsizetype count = points.size();
    const qreal radius = shape.radius * radiusScale;
    if (count < 3 || radius <= 0.0) {
        path.addPolygon(points);
        path.closeSubpath();
        return path;
    }
    // Each corner cut back along both its sides, at most halfway, and bent through the corner
    for (qsizetype i = 0; i < count; ++i) {
        const QPointF corner = points.at(i);
        const QPointF before = points.at((i + count - 1) % count);
        const QPointF after = points.at((i + 1) % count);
        const qreal toBefore = QLineF(corner, before).length();
        const qreal toAfter = QLineF(corner, after).length();
        const qreal cut = std::min({radius, toBefore / 2.0, toAfter / 2.0});
        const QPointF start = toBefore > 0.0 ? corner + (before - corner) * (cut / toBefore) : corner;
        const QPointF end = toAfter > 0.0 ? corner + (after - corner) * (cut / toAfter) : corner;
        if (i == 0) {
            path.moveTo(start);
        } else {
            path.lineTo(start);
        }
        path.quadTo(corner, end);
    }
    path.closeSubpath();
    return path;
}

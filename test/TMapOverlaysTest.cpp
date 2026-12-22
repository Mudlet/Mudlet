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

#include "GroupedTest.h"
#include <TMapOverlays.h>

#include <QtTest/QtTest>

// TMapOverlays is pure data: what scripts lay over an area's view, kept per area
class TMapOverlaysTest : public QObject
{
    Q_OBJECT

    static TMapOverlays::Shape rectangle(const QRectF& rect)
    {
        TMapOverlays::Shape shape;
        shape.points = QPolygonF({rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()});
        shape.closed = true;
        return shape;
    }

    static TMapOverlays::Overlay box(const QString& id, const QRectF& rect, const int z = 0, const bool clickable = true)
    {
        TMapOverlays::Overlay overlay;
        overlay.id = id;
        overlay.z = z;
        overlay.clickable = clickable;
        overlay.shapes.append(rectangle(rect));
        return overlay;
    }

private slots:
    void setReplacesTheSameIdInPlace()
    {
        TMapOverlays overlays;
        overlays.set(1, box(QStringLiteral("a"), QRectF(0, 0, 1, 1)));
        overlays.set(1, box(QStringLiteral("b"), QRectF(2, 0, 1, 1)));
        TMapOverlays::Overlay moved = box(QStringLiteral("a"), QRectF(5, 5, 1, 1));
        moved.tooltip = QStringLiteral("moved");
        overlays.set(1, moved);

        const QList<TMapOverlays::Overlay>& list = overlays.overlays(1);
        QCOMPARE(list.size(), 2);
        QCOMPARE(list.at(0).id, QStringLiteral("a"));
        QCOMPARE(list.at(0).tooltip, QStringLiteral("moved"));
        QVERIFY(list.at(0).contains(QPointF(5.5, 5.5)));
    }

    void areasAreKeptApart()
    {
        TMapOverlays overlays;
        overlays.set(1, box(QStringLiteral("a"), QRectF(0, 0, 1, 1)));
        overlays.set(2, box(QStringLiteral("a"), QRectF(0, 0, 1, 1)));
        QVERIFY(overlays.remove(1, QStringLiteral("a")));
        QVERIFY(overlays.overlays(1).isEmpty());
        QCOMPARE(overlays.overlays(2).size(), 1);
        QVERIFY(!overlays.remove(1, QStringLiteral("a")));
        QVERIFY(!overlays.remove(3, QStringLiteral("a")));
        QVERIFY(overlays.overlays(3).isEmpty());
    }

    void onlyClosedShapesAreHit()
    {
        TMapOverlays::Overlay overlay;
        TMapOverlays::Shape line;
        line.points = QPolygonF({QPointF(0, 0), QPointF(2, 0), QPointF(2, 2)});
        overlay.shapes.append(line);
        QVERIFY(!overlay.contains(QPointF(1.5, 0.5)));
        line.closed = true;
        overlay.shapes[0] = line;
        QVERIFY(overlay.contains(QPointF(1.5, 0.5)));
        QVERIFY(!overlay.contains(QPointF(0.5, 1.5)));
    }

    void clickableAtFindsTheTopmostOnTheLevel()
    {
        TMapOverlays overlays;
        overlays.set(1, box(QStringLiteral("first"), QRectF(0, 0, 2, 2)));
        overlays.set(1, box(QStringLiteral("second"), QRectF(1, 1, 2, 2)));
        overlays.set(1, box(QStringLiteral("upstairs"), QRectF(0, 0, 4, 4), 1));
        overlays.set(1, box(QStringLiteral("inert"), QRectF(0, 0, 4, 4), 0, false));

        QCOMPARE(overlays.clickableAt(1, 0, QPointF(1.5, 1.5))->id, QStringLiteral("second"));
        QCOMPARE(overlays.clickableAt(1, 0, QPointF(0.5, 0.5))->id, QStringLiteral("first"));
        QVERIFY(!overlays.clickableAt(1, 0, QPointF(3.5, 3.5)));
        QCOMPARE(overlays.clickableAt(1, 1, QPointF(3.5, 3.5))->id, QStringLiteral("upstairs"));
        QVERIFY(!overlays.clickableAt(2, 0, QPointF(1.5, 1.5)));
    }

    // A shape under the rooms is only drawn, even when added after one over them
    void shapesUnderTheRoomsTakeNoClicks()
    {
        TMapOverlays overlays;
        TMapOverlays::Overlay under = box(QStringLiteral("under"), QRectF(0, 0, 4, 4));
        under.shapes[0].under = true;
        overlays.set(1, box(QStringLiteral("over"), QRectF(0, 0, 2, 2)));
        overlays.set(1, under);
        QCOMPARE(overlays.clickableAt(1, 0, QPointF(1, 1))->id, QStringLiteral("over"));
        QVERIFY(!overlays.clickableAt(1, 0, QPointF(3, 3)));
    }

    void opensMenuLooksAtEveryArea()
    {
        TMapOverlays overlays;
        TMapOverlays::Overlay overlay = box(QStringLiteral("a"), QRectF(0, 0, 1, 1));
        overlay.menu = QStringLiteral("exits");
        overlays.set(2, overlay);
        QVERIFY(overlays.opensMenu(QStringLiteral("exits")));
        QVERIFY(!overlays.opensMenu(QStringLiteral("other")));
        QVERIFY(!overlays.opensMenu(QString()));

        // One that cannot be clicked leaves its menu to the map's own
        TMapOverlays::Overlay inert = box(QStringLiteral("b"), QRectF(0, 0, 1, 1), 0, false);
        inert.menu = QStringLiteral("inert");
        overlays.set(2, inert);
        TMapOverlays::Overlay underOnly = box(QStringLiteral("c"), QRectF(0, 0, 1, 1));
        underOnly.menu = QStringLiteral("under");
        underOnly.shapes[0].under = true;
        overlays.set(2, underOnly);
        QVERIFY(!overlays.opensMenu(QStringLiteral("inert")));
        QVERIFY(!overlays.opensMenu(QStringLiteral("under")));
        overlays.clear(2);
        QVERIFY(!overlays.opensMenu(QStringLiteral("exits")));
    }

    // A deleted area's overlays must not reach a later area given the same id
    void clearTakesOneAreaOrAll()
    {
        TMapOverlays overlays;
        overlays.set(1, box(QStringLiteral("a"), QRectF(0, 0, 1, 1)));
        overlays.set(2, box(QStringLiteral("b"), QRectF(0, 0, 1, 1)));
        overlays.clear(1);
        QVERIFY(overlays.overlays(1).isEmpty());
        QCOMPARE(overlays.overlays(2).size(), 1);
        overlays.clear();
        QVERIFY(overlays.overlays(2).isEmpty());
    }

    void roundedCornersStayInsideTheShape()
    {
        TMapOverlays::Shape shape = rectangle(QRectF(0, 0, 4, 2));
        const auto identity = [](const QPointF& point) {
            return point;
        };
        const QPainterPath square = TMapOverlays::outline(shape, identity, 1.0);
        QVERIFY(square.contains(QPointF(0.05, 0.05)));

        shape.radius = 0.5;
        const QPainterPath rounded = TMapOverlays::outline(shape, identity, 1.0);
        QVERIFY(!rounded.contains(QPointF(0.05, 0.05)));
        QVERIFY(rounded.contains(QPointF(2, 1)));
        QCOMPARE(rounded.boundingRect(), QRectF(0, 0, 4, 2));

        // A radius larger than the shape is cut back to half its shorter side
        shape.radius = 10.0;
        QCOMPARE(TMapOverlays::outline(shape, identity, 1.0).boundingRect(), QRectF(0, 0, 4, 2));
    }

    // A click in the corner a rounding cut off is not on the overlay, which is drawn without it
    void aRoundedCornerTakesNoClick()
    {
        TMapOverlays::Overlay overlay = box(QStringLiteral("rounded"), QRectF(0, 0, 4, 2));
        QVERIFY(overlay.contains(QPointF(0.05, 0.05)));
        overlay.shapes[0].radius = 0.5;
        QVERIFY(!overlay.contains(QPointF(0.05, 0.05)));
        QVERIFY(overlay.contains(QPointF(0.5, 0.5)));
        QVERIFY(overlay.contains(QPointF(2, 1)));
    }

    // Every set, removal and clear counts, and a removal of nothing does not
    void changesCountWhatAltersTheOverlays()
    {
        TMapOverlays overlays;
        const quint64 before = overlays.changes();
        overlays.set(1, box(QStringLiteral("a"), QRectF(0, 0, 1, 1)));
        QCOMPARE(overlays.changes(), before + 1);
        QVERIFY(!overlays.remove(1, QStringLiteral("nothing")));
        QCOMPARE(overlays.changes(), before + 1);
        QVERIFY(overlays.remove(1, QStringLiteral("a")));
        QCOMPARE(overlays.changes(), before + 2);
        overlays.set(1, box(QStringLiteral("b"), QRectF(0, 0, 1, 1)));
        overlays.clear(2);
        QCOMPARE(overlays.changes(), before + 3);
        overlays.clear();
        QCOMPARE(overlays.changes(), before + 4);
    }
};

MUDLET_GROUPED_TEST_GUILESS_MAIN(TMapOverlaysTest)

#include "TMapOverlaysTest.moc"

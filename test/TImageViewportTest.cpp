/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 ***************************************************************************/

#include "GroupedTest.h"
#include "TImageViewport.h"
#include "utils.h"

#include <QColor>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class TImageViewportTest : public QObject
{
    Q_OBJECT

private slots:
    void test_setSourceFallbackAndMissing()
    {
        TImageViewport viewport(nullptr, qsl("test_map"));

        const auto [missingOk, missingErr] = viewport.setSource(qsl("/nonexistent/path/map.png"), 0, 0);
        QVERIFY(!missingOk);
        QVERIFY(!missingErr.isEmpty());

        const auto [fallbackOk, fallbackErr] = viewport.setSource(qsl("/nonexistent/path/map.png"), 128, 64);
        QVERIFY2(fallbackOk, qPrintable(fallbackErr));
        QCOMPARE(viewport.sceneRect().size(), QSizeF(128, 64));
    }

    void test_paintTileAndSaveImage()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // Left half red, right half green so tile source-rect cropping is verified on reload.
        QImage tileset(32, 16, QImage::Format_ARGB32_Premultiplied);
        tileset.fill(Qt::red);
        for (int y = 0; y < 16; ++y) {
            for (int x = 16; x < 32; ++x) {
                tileset.setPixelColor(x, y, Qt::green);
            }
        }
        const QString tilesetPath = tempDir.filePath(qsl("tileset.png"));
        QVERIFY(tileset.save(tilesetPath, "PNG"));

        TImageViewport viewport(nullptr, qsl("tile_map"));

        const auto [uninitOk, uninitErr] = viewport.paintTile(0, 0, tilesetPath, 0, 0, 16, 16);
        QVERIFY(!uninitOk);
        QVERIFY(!uninitErr.isEmpty());

        QVERIFY(viewport.setSource(QString(), 64, 64).first);
        QVERIFY(viewport.paintTile(0, 0, tilesetPath, 0, 0, 16, 16).first);
        QVERIFY(viewport.paintTile(16, 0, tilesetPath, 16, 0, 16, 16).first);

        const QString savedPath = tempDir.filePath(qsl("saved_map.png"));
        const auto [saveOk, saveErr] = viewport.saveImage(savedPath);
        QVERIFY2(saveOk, qPrintable(saveErr));

        QImage reloaded(savedPath);
        QVERIFY(!reloaded.isNull());
        QCOMPARE(reloaded.size(), QSize(64, 64));
        QCOMPARE(reloaded.pixelColor(4, 4), QColor(Qt::red));
        QCOMPARE(reloaded.pixelColor(20, 4), QColor(Qt::green));
        QCOMPARE(reloaded.pixelColor(48, 48), QColor(Qt::black));
    }

    void test_markersAddReplaceRemoveClear()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        TImageViewport viewport(nullptr, qsl("marker_map"));
        QVERIFY(viewport.setSource(QString(), 256, 256).first);

        QVERIFY(!viewport.addMarker(QString(), 10, 10, qsl("@")).first);

        const int baseItemCount = viewport.scene()->items().size();
        QVERIFY(viewport.addMarker(qsl("player"), 50, 60, qsl("@"), true).first);
        QCOMPARE(viewport.scene()->items().size(), baseItemCount + 1);

        // Replacing an existing ID must update in place without leaking duplicate scene items.
        QVERIFY(viewport.addMarker(qsl("player"), 70, 80, qsl("P"), false).first);
        QCOMPARE(viewport.scene()->items().size(), baseItemCount + 1);

        // A corrupt icon file must fail without erasing the existing marker.
        const QString badIconPath = tempDir.filePath(qsl("corrupt.png"));
        QFile badFile(badIconPath);
        QVERIFY(badFile.open(QIODevice::WriteOnly));
        badFile.write("not a valid png");
        badFile.close();
        QVERIFY(!viewport.addMarker(qsl("player"), 90, 90, badIconPath, false).first);
        QCOMPARE(viewport.scene()->items().size(), baseItemCount + 1);

        QVERIFY(viewport.addMarker(qsl("city"), 120, 140, qsl("Calais"), false).first);
        QCOMPARE(viewport.scene()->items().size(), baseItemCount + 2);

        QVERIFY(viewport.removeMarker(qsl("player")));
        QVERIFY(!viewport.removeMarker(qsl("player")));
        QCOMPARE(viewport.scene()->items().size(), baseItemCount + 1);

        viewport.clearMarkers();
        QCOMPARE(viewport.scene()->items().size(), baseItemCount);
    }

    void test_zoomBoundsAndCentering()
    {
        TImageViewport viewport(nullptr, qsl("zoom_map"));
        viewport.resize(200, 200);
        QVERIFY(viewport.setSource(QString(), 1000, 1000).first);

        viewport.setZoom(100.0);
        QCOMPARE(viewport.getZoom(), 16.0);

        viewport.setZoom(0.01);
        QCOMPARE(viewport.getZoom(), 0.25);

        // Tightening the range must immediately clamp the active zoom level.
        viewport.setZoomRange(0.5, 4.0);
        QCOMPARE(viewport.getZoom(), 0.5);

        viewport.centerOnMap(500, 500, 2.0);
        QCOMPARE(viewport.getZoom(), 2.0);
    }
};

#include "TImageViewportTest.moc"
MUDLET_GROUPED_TEST_MAIN(TImageViewportTest)

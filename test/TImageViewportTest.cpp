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

#include <QColor>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class TImageViewportTest : public QObject
{
    Q_OBJECT

private slots:
    void test_setSourceFallbackAndMissing()
    {
        TImageViewport viewport(nullptr, QStringLiteral("test_map"));

        // Missing file without fallback dimensions must fail cleanly
        const auto [missingOk, missingErr] = viewport.setSource(QStringLiteral("/nonexistent/path/map.png"), 0, 0);
        QVERIFY(!missingOk);
        QVERIFY(!missingErr.isEmpty());

        // Missing file with positive fallback dimensions creates a black canvas
        const auto [fallbackOk, fallbackErr] = viewport.setSource(QStringLiteral("/nonexistent/path/map.png"), 128, 64);
        QVERIFY2(fallbackOk, qPrintable(fallbackErr));
        QCOMPARE(viewport.sceneRect().size(), QSizeF(128, 64));
    }

    void test_paintTileAndSaveImage()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // Build a 32x16 tileset: left 16x16 is pure red, right 16x16 is pure green
        QImage tileset(32, 16, QImage::Format_ARGB32_Premultiplied);
        tileset.fill(Qt::red);
        for (int y = 0; y < 16; ++y) {
            for (int x = 16; x < 32; ++x) {
                tileset.setPixelColor(x, y, Qt::green);
            }
        }
        const QString tilesetPath = tempDir.filePath(QStringLiteral("tileset.png"));
        QVERIFY(tileset.save(tilesetPath, "PNG"));

        TImageViewport viewport(nullptr, QStringLiteral("tile_map"));

        // Painting before initializing a canvas must fail
        const auto [uninitOk, uninitErr] = viewport.paintTile(0, 0, tilesetPath, 0, 0, 16, 16);
        QVERIFY(!uninitOk);
        QVERIFY(!uninitErr.isEmpty());

        // Initialize a 64x64 black canvas and blit red tile at (0, 0) and green tile at (16, 0)
        QVERIFY(viewport.setSource(QString(), 64, 64).first);
        QVERIFY(viewport.paintTile(0, 0, tilesetPath, 0, 0, 16, 16).first);
        QVERIFY(viewport.paintTile(16, 0, tilesetPath, 16, 0, 16, 16).first);

        // Save to disk and verify pixel colors
        const QString savedPath = tempDir.filePath(QStringLiteral("saved_map.png"));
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
        TImageViewport viewport(nullptr, QStringLiteral("marker_map"));
        QVERIFY(viewport.setSource(QString(), 256, 256).first);

        // Empty marker ID is rejected
        QVERIFY(!viewport.addMarker(QString(), 10, 10, QStringLiteral("@")).first);

        // Add text marker and verify scene item count increases by 1 (base pixmap + 1 marker)
        const int baseItemCount = viewport.scene()->items().size();
        QVERIFY(viewport.addMarker(QStringLiteral("player"), 50, 60, QStringLiteral("@"), true).first);
        QCOMPARE(viewport.scene()->items().size(), baseItemCount + 1);

        // Adding with the same ID replaces in-place without leaking duplicate items
        QVERIFY(viewport.addMarker(QStringLiteral("player"), 70, 80, QStringLiteral("P"), false).first);
        QCOMPARE(viewport.scene()->items().size(), baseItemCount + 1);

        // Add a second marker, remove one, then clear the rest
        QVERIFY(viewport.addMarker(QStringLiteral("city"), 120, 140, QStringLiteral("Calais"), false).first);
        QCOMPARE(viewport.scene()->items().size(), baseItemCount + 2);

        QVERIFY(viewport.removeMarker(QStringLiteral("player")));
        QVERIFY(!viewport.removeMarker(QStringLiteral("player")));
        QCOMPARE(viewport.scene()->items().size(), baseItemCount + 1);

        viewport.clearMarkers();
        QCOMPARE(viewport.scene()->items().size(), baseItemCount);
    }

    void test_zoomBoundsAndCentering()
    {
        TImageViewport viewport(nullptr, QStringLiteral("zoom_map"));
        viewport.resize(200, 200);
        QVERIFY(viewport.setSource(QString(), 1000, 1000).first);

        // Default range is [0.25, 16.0]
        viewport.setZoom(100.0);
        QCOMPARE(viewport.getZoom(), 16.0);

        viewport.setZoom(0.01);
        QCOMPARE(viewport.getZoom(), 0.25);

        // Tighter zoom range clamps current zoom immediately
        viewport.setZoomRange(0.5, 4.0);
        QCOMPARE(viewport.getZoom(), 0.5);

        viewport.centerOnMap(500, 500, 2.0);
        QCOMPARE(viewport.getZoom(), 2.0);
    }
};

#include "TImageViewportTest.moc"
MUDLET_GROUPED_TEST_MAIN(TImageViewportTest)

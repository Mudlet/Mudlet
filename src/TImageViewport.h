#ifndef MUDLET_TIMAGEVIEWPORT_H
#define MUDLET_TIMAGEVIEWPORT_H

/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 ***************************************************************************/

#include <QGraphicsView>
#include <QHash>
#include <QImage>
#include <QPointer>
#include <QString>

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

class Host;
class QGraphicsItem;
class QGraphicsPixmapItem;
class QGraphicsScene;
class QMouseEvent;
class QPaintEvent;
class QWheelEvent;

class TImageViewport : public QGraphicsView
{
    Q_OBJECT

public:
    Q_DISABLE_COPY(TImageViewport)
    explicit TImageViewport(Host* pHost, const QString& name, QWidget* pParent = nullptr);
    ~TImageViewport() override;

    QString getName() const { return mName; }

    // Map image lifecycle (RAM-first)
    std::pair<bool, QString> setSource(const QString& imagePath, int fallbackWidth = 0, int fallbackHeight = 0);
    std::pair<bool, QString> paintTile(int destX, int destY, const QString& tilesetPath, int srcX, int srcY, int width, int height);
    std::pair<bool, QString> saveImage(const QString& filePath);
    void clearTilesetCache() { mTilesetCache.clear(); }

    // Overlay markers (scene-pinned above base terrain)
    std::pair<bool, QString> addMarker(const QString& markerId, int x, int y, const QString& iconOrText, bool ignoreZoom = false);
    bool removeMarker(const QString& markerId);
    void clearMarkers();

    // Camera & interaction
    void centerOnMap(int x, int y, double zoom = 0.0);
    void setZoom(double zoom);
    double getZoom() const { return mZoom; }
    void setZoomRange(double minZoom, double maxZoom);
    void setClickCallback(int ref);
    void clearClickCallback();

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    void flushPendingPixmap();

    QPointer<Host> mpHost;
    QString mName;

    QGraphicsScene* mpScene = nullptr;
    QGraphicsPixmapItem* mpBaseMapItem = nullptr;

    QImage mBaseImage;
    bool mPixmapDirty = false;
    QHash<QString, QImage> mTilesetCache;
    QHash<QString, QGraphicsItem*> mMarkers;

    double mZoom = 1.0;
    double mMinZoom = 0.25;
    double mMaxZoom = 16.0;

    int mClickCallbackRef = LUA_NOREF;
    QPoint mPressPos;
};

#endif // MUDLET_TIMAGEVIEWPORT_H

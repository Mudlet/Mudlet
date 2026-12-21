/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 ***************************************************************************/

#include "TImageViewport.h"

#include "Host.h"
#include "TLuaInterpreter.h"

#include <QFileInfo>
#include <QFont>
#include <QGraphicsSimpleTextItem>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

namespace {
// Custom QGraphicsItem data slot index used to store each marker's string ID
// so click hit-testing can identify which marker was clicked.
constexpr int kMarkerIdRole = 0;

// Z-order layers in the QGraphicsScene: markers always render above the base map.
constexpr double kBaseMapZ = 0.0;
constexpr double kMarkerZ = 10.0;

// Multiplicative zoom step per standard mouse wheel notch (1.25x in, 0.8x = 1/1.25 out),
// ensuring zooming in and out by the same number of notches returns to the exact scale.
constexpr double kWheelZoomInFactor = 1.25;
constexpr double kWheelZoomOutFactor = 0.8;

// Maximum Manhattan pixel distance the mouse can move between press and release
// and still count as a click rather than a map-panning drag gesture.
constexpr int kClickDragThresholdPx = 4;
}

TImageViewport::TImageViewport(Host* pHost, const QString& name, QWidget* pParent)
: QGraphicsView(pParent)
, mpHost(pHost)
, mName(name)
, mpScene(new QGraphicsScene(this))
, mpBaseMapItem(new QGraphicsPixmapItem())
{
    setScene(mpScene);
    setFrameShape(QFrame::NoFrame);
    setBackgroundBrush(Qt::black);

    // Enable built-in click-and-drag panning and keep the point under the mouse
    // cursor stationary while zooming with the scroll wheel.
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);

    // Disable bilinear smoothing so pixel-art map tiles remain crisp when zoomed in.
    setRenderHint(QPainter::Antialiasing, false);
    setRenderHint(QPainter::SmoothPixmapTransform, false);

    // Hide scrollbars because navigation is handled via drag-panning and centerOnMap().
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    mpBaseMapItem->setZValue(kBaseMapZ);
    mpBaseMapItem->setTransformationMode(Qt::FastTransformation);
    mpScene->addItem(mpBaseMapItem);
}

TImageViewport::~TImageViewport()
{
    clearClickCallback();
}

// Loads imagePath into RAM as mBaseImage, or creates a blank black canvas of
// fallbackWidth x fallbackHeight if the file does not exist yet.
// Returns {true, ""} on success, or {false, errorReason} if loading fails.
std::pair<bool, QString> TImageViewport::setSource(const QString& imagePath, int fallbackWidth, int fallbackHeight)
{
    if (!imagePath.isEmpty() && QFileInfo::exists(imagePath)) {
        QImage loaded(imagePath);
        if (loaded.isNull()) {
            return {false, qsl("failed to decode image '%1'").arg(imagePath)};
        }
        // Premultiplied ARGB32 gives QPainter the fastest software blitting path in Qt6.
        mBaseImage = loaded.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    } else if (fallbackWidth > 0 && fallbackHeight > 0) {
        mBaseImage = QImage(fallbackWidth, fallbackHeight, QImage::Format_ARGB32_Premultiplied);
        mBaseImage.fill(Qt::black);
    } else {
        return {false, qsl("image '%1' not found and no fallback dimensions provided").arg(imagePath)};
    }

    mpBaseMapItem->setPixmap(QPixmap::fromImage(mBaseImage));
    mpScene->setSceneRect(mBaseImage.rect());
    return {true, QString()};
}

// Blits a single tile rectangle from tilesetPath onto mBaseImage in RAM at (destX, destY)
// and refreshes only the modified rectangle on screen.
// Returns {true, ""} on success, or {false, errorReason} if the canvas or tileset is invalid.
std::pair<bool, QString> TImageViewport::paintTile(int destX, int destY, const QString& tilesetPath, int srcX, int srcY, int width, int height)
{
    if (mBaseImage.isNull()) {
        return {false, qsl("viewport '%1' has no active canvas initialized").arg(mName)};
    }
    if (width <= 0 || height <= 0) {
        return {false, qsl("tile width and height must be positive")};
    }

    // Load the tileset from disk once and keep it in mTilesetCache for subsequent calls.
    auto it = mTilesetCache.constFind(tilesetPath);
    if (it == mTilesetCache.cend()) {
        QImage tileset(tilesetPath);
        if (tileset.isNull()) {
            return {false, qsl("failed to load tileset '%1'").arg(tilesetPath)};
        }
        it = mTilesetCache.insert(tilesetPath, tileset.convertToFormat(QImage::Format_ARGB32_Premultiplied));
    }

    QPainter painter(&mBaseImage);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.drawImage(QPoint(destX, destY), it.value(), QRect(srcX, srcY, width, height));
    painter.end();

    mpBaseMapItem->setPixmap(QPixmap::fromImage(mBaseImage));
    mpBaseMapItem->update(QRectF(destX, destY, width, height));
    return {true, QString()};
}

// Writes the current in-RAM base canvas (mBaseImage) to disk as a PNG file.
// Returns {true, ""} on success, or {false, errorReason} if writing fails.
std::pair<bool, QString> TImageViewport::saveImage(const QString& filePath)
{
    if (mBaseImage.isNull()) {
        return {false, qsl("viewport '%1' has no image in memory to save").arg(mName)};
    }
    if (filePath.isEmpty()) {
        return {false, qsl("save path cannot be empty")};
    }
    if (!mBaseImage.save(filePath, "PNG")) {
        return {false, qsl("failed to save PNG to '%1'").arg(filePath)};
    }
    return {true, QString()};
}

// Adds or replaces an overlay marker at map pixel coordinates (x, y) above the base image.
// Returns {true, ""} on success, or {false, errorReason} if markerId is empty or an icon fails to load.
std::pair<bool, QString> TImageViewport::addMarker(const QString& markerId, int x, int y, const QString& iconOrText, bool ignoreZoom)
{
    if (markerId.isEmpty()) {
        return {false, qsl("markerId cannot be empty")};
    }

    // Replace any existing marker with the same ID so updates are idempotent.
    removeMarker(markerId);

    QGraphicsItem* pItem = nullptr;
    if (!iconOrText.isEmpty() && QFileInfo::exists(iconOrText)) {
        QPixmap pix(iconOrText);
        if (pix.isNull()) {
            return {false, qsl("failed to load marker icon '%1'").arg(iconOrText)};
        }
        auto* pPixItem = new QGraphicsPixmapItem(pix);
        pPixItem->setTransformationMode(Qt::FastTransformation);
        // Offset by half-size so the icon's center sits directly on (x, y).
        pPixItem->setOffset(-pix.width() / 2.0, -pix.height() / 2.0);
        pItem = pPixItem;
    } else {
        auto* pTextItem = new QGraphicsSimpleTextItem(iconOrText);
        // High-contrast gold text color for readability over dark wilderness tiles.
        pTextItem->setBrush(QColor(255, 215, 0));
        QFont font = pTextItem->font();
        font.setBold(true);
        pTextItem->setFont(font);
        pItem = pTextItem;
    }

    pItem->setPos(x, y);
    pItem->setZValue(kMarkerZ);
    pItem->setData(kMarkerIdRole, markerId);
    if (ignoreZoom) {
        pItem->setFlag(QGraphicsItem::ItemIgnoresTransformations, true);
    }

    mpScene->addItem(pItem);
    mMarkers.insert(markerId, pItem);
    return {true, QString()};
}

bool TImageViewport::removeMarker(const QString& markerId)
{
    auto* pItem = mMarkers.take(markerId);
    if (!pItem) {
        return false;
    }
    mpScene->removeItem(pItem);
    delete pItem;
    return true;
}

void TImageViewport::clearMarkers()
{
    for (auto* pItem : std::as_const(mMarkers)) {
        mpScene->removeItem(pItem);
        delete pItem;
    }
    mMarkers.clear();
}

void TImageViewport::centerOnMap(int x, int y, double zoom)
{
    if (zoom > 0.0) {
        setZoom(zoom);
    }
    centerOn(x, y);
}

void TImageViewport::setZoom(double zoom)
{
    const double clamped = qBound(mMinZoom, zoom, mMaxZoom);
    if (qFuzzyCompare(clamped, mZoom)) {
        return;
    }
    const double relativeFactor = clamped / mZoom;
    mZoom = clamped;
    scale(relativeFactor, relativeFactor);
}

void TImageViewport::setZoomRange(double minZoom, double maxZoom)
{
    if (minZoom > 0.0 && maxZoom >= minZoom) {
        mMinZoom = minZoom;
        mMaxZoom = maxZoom;
        setZoom(mZoom);
    }
}

void TImageViewport::wheelEvent(QWheelEvent* event)
{
    const int delta = event->angleDelta().y();
    if (delta == 0) {
        QGraphicsView::wheelEvent(event);
        return;
    }

    const double factor = (delta > 0) ? kWheelZoomInFactor : kWheelZoomOutFactor;
    setZoom(mZoom * factor);
    event->accept();
}

void TImageViewport::mousePressEvent(QMouseEvent* event)
{
    mPressPos = event->pos();
    QGraphicsView::mousePressEvent(event);
}

void TImageViewport::mouseReleaseEvent(QMouseEvent* event)
{
    QGraphicsView::mouseReleaseEvent(event);

    // Ignore release events if no Lua callback is registered or if the user dragged to pan.
    if (!mpHost || !mpLuaState || mClickCallbackRef == LUA_NOREF || mClickCallbackRef == LUA_REFNIL) {
        return;
    }
    if ((event->pos() - mPressPos).manhattanLength() > kClickDragThresholdPx) {
        return;
    }

    const QPointF scenePos = mapToScene(event->pos());
    QString clickedMarkerId;
    if (QGraphicsItem* pItem = itemAt(event->pos())) {
        if (pItem != mpBaseMapItem) {
            clickedMarkerId = pItem->data(kMarkerIdRole).toString();
        }
    }

    QString buttonName = qsl("left");
    if (event->button() == Qt::RightButton) {
        buttonName = qsl("right");
    } else if (event->button() == Qt::MiddleButton) {
        buttonName = qsl("middle");
    }

    lua_State* L = mpLuaState;
    lua_rawgeti(L, LUA_REGISTRYINDEX, mClickCallbackRef);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return;
    }

    // Push the exact 4 arguments your viewport expects: (markerId, x, y, button)
    lua_pushstring(L, clickedMarkerId.toUtf8().constData());
    lua_pushinteger(L, qRound(scenePos.x()));
    lua_pushinteger(L, qRound(scenePos.y()));
    lua_pushstring(L, buttonName.toUtf8().constData());

    mpHost->mLuaInterpreter.callReference(L, qsl("TImageViewport:%1 click").arg(mName), 4);
}

void TImageViewport::setClickCallback(lua_State* L, int ref)
{
    clearClickCallback();
    mpLuaState = L;
    mClickCallbackRef = ref;
}

void TImageViewport::clearClickCallback()
{
    if (mpLuaState && mClickCallbackRef != LUA_NOREF && mClickCallbackRef != LUA_REFNIL) {
        luaL_unref(mpLuaState, LUA_REGISTRYINDEX, mClickCallbackRef);
    }
    mpLuaState = nullptr;
    mClickCallbackRef = LUA_NOREF;
}

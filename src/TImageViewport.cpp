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
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QWheelEvent>

namespace {
constexpr int kMarkerIdRole = 0;
constexpr double kBaseMapZ = 0.0;
constexpr double kMarkerZ = 10.0;
constexpr double kWheelZoomInFactor = 1.25;
constexpr double kWheelZoomOutFactor = 0.8;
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

    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);

    // Disable bilinear smoothing so pixel-art map tiles remain crisp when zoomed in.
    setRenderHint(QPainter::Antialiasing, false);
    setRenderHint(QPainter::SmoothPixmapTransform, false);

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

void TImageViewport::flushPendingPixmap()
{
    if (!mPixmapDirty || mBaseImage.isNull()) {
        return;
    }
    mpBaseMapItem->setPixmap(QPixmap::fromImage(mBaseImage));
    mPixmapDirty = false;
}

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

    mPixmapDirty = false;
    mpBaseMapItem->setPixmap(QPixmap::fromImage(mBaseImage));
    mpScene->setSceneRect(mBaseImage.rect());
    return {true, QString()};
}

std::pair<bool, QString> TImageViewport::paintTile(int destX, int destY, const QString& tilesetPath, int srcX, int srcY, int width, int height)
{
    if (mBaseImage.isNull()) {
        return {false, qsl("viewport '%1' has no active canvas initialized").arg(mName)};
    }
    if (width <= 0 || height <= 0) {
        return {false, qsl("tile width and height must be positive")};
    }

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

    // Defer QImage->QPixmap conversion until paintEvent so burst tile draws convert once per frame.
    mPixmapDirty = true;
    viewport()->update();
    return {true, QString()};
}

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

std::pair<bool, QString> TImageViewport::addMarker(const QString& markerId, int x, int y, const QString& iconOrText, bool ignoreZoom)
{
    if (markerId.isEmpty()) {
        return {false, qsl("markerId cannot be empty")};
    }

    // Build and validate the replacement item first so a failed icon load preserves any existing marker.
    QGraphicsItem* pItem = nullptr;
    if (!iconOrText.isEmpty() && QFileInfo::exists(iconOrText)) {
        QPixmap pix(iconOrText);
        if (pix.isNull()) {
            return {false, qsl("failed to load marker icon '%1'").arg(iconOrText)};
        }
        auto* pPixItem = new QGraphicsPixmapItem(pix);
        pPixItem->setTransformationMode(Qt::FastTransformation);
        pPixItem->setOffset(-pix.width() / 2.0, -pix.height() / 2.0);
        pItem = pPixItem;
    } else {
        auto* pTextItem = new QGraphicsSimpleTextItem(iconOrText);
        pTextItem->setBrush(QColor(255, 215, 0));
        QFont font = pTextItem->font();
        font.setBold(true);
        pTextItem->setFont(font);
        const QRectF bounds = pTextItem->boundingRect();
        // Center single-glyph pins (@, ◆) on (x, y); anchor multi-char labels on their leading ◆ glyph.
        const double offsetX = (iconOrText.length() <= 2) ? (-bounds.width() / 2.0) : -6.0;
        pTextItem->setTransform(QTransform::fromTranslate(offsetX, -bounds.height() / 2.0));
        pItem = pTextItem;
    }

    removeMarker(markerId);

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

void TImageViewport::paintEvent(QPaintEvent* event)
{
    flushPendingPixmap();
    QGraphicsView::paintEvent(event);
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

    if (!mpHost || mClickCallbackRef == LUA_NOREF || mClickCallbackRef == LUA_REFNIL) {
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

    lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
    if (!L) {
        return;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, mClickCallbackRef);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return;
    }

    lua_pushstring(L, clickedMarkerId.toUtf8().constData());
    lua_pushinteger(L, qRound(scenePos.x()));
    lua_pushinteger(L, qRound(scenePos.y()));
    lua_pushstring(L, buttonName.toUtf8().constData());

    mpHost->mLuaInterpreter.callReference(L, qsl("TImageViewport:%1 click").arg(mName), 4);
}

void TImageViewport::setClickCallback(int ref)
{
    clearClickCallback();
    mClickCallbackRef = ref;
}

void TImageViewport::clearClickCallback()
{
    if (mpHost && mClickCallbackRef != LUA_NOREF && mClickCallbackRef != LUA_REFNIL) {
        if (lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState()) {
            luaL_unref(L, LUA_REGISTRYINDEX, mClickCallbackRef);
        }
    }
    mClickCallbackRef = LUA_NOREF;
}

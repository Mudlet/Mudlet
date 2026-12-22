#ifndef MUDLET_TMAPPAINTER_H
#define MUDLET_TMAPPAINTER_H

/***************************************************************************
 *   Copyright (C) 2008-2012 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2016, 2018-2019, 2022-2023, 2025 by Stephen Lyons       *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2021-2022 by Piotr Wilczynski - delwing@gmail.com       *
 *   Copyright (C) 2022 by Lecker Kebap - Leris@mudlet.org                 *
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

#include <QCache>
#include <QColor>
#include <QFont>
#include <QGradient>
#include <QList>
#include <QMap>
#include <QPixmap>
#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QSize>
#include <QString>

#include <functional>
#include <optional>
#include <utility>

class Host;
class QElapsedTimer;
class QLineF;
class QObject;
class QPainter;
class QPen;
class QRect;
class TArea;
class TMap;
class TMapLabel;
class TRoom;
struct MapInfoProperties;

// What a TMapPainter draws: the map, which part of it and at what size, and the state of the view that marks it.
// The fields keep the names of T2DMap's members they are copied from, so the drawing code reads them unchanged.
struct TMapPainterView
{
    TMap* mpMap = nullptr;
    Host* mpHost = nullptr;
    // What is painted on, T2DMap's widget for one
    QSize mSize;
    // These are the on-screen width and height pixel numbers of the area for a
    // room symbol, (for the non-grid map mode case what gets filled in is
    // multiplied by rsize which is 1.0 to exactly fill space between adjacent
    // coordinates):
    float mRoomWidth = 0.0f;
    float mRoomHeight = 0.0f;
    // Where the map's origin is drawn
    int mRX = 0;
    int mRY = 0;
    double rSize = 0.5;
    double mBSize = 3.0;
    int mAreaID = 0;
    int mMapCenterZ = 0;
    bool mShowRoomID = false;
    // Digits in the drawn area's highest room id
    quint8 mMaxRoomIdDigits = 0;
    bool mBubbleMode = false;
    bool mMapperUseAntiAlias = true;
    bool mLargeAreaExitArrows = false;
    bool mDirectionalExitLines = false;
    double eSize = 3.0;
    // The room the view was last centred on, and whether it has since been panned away from the player
    int mRoomID = 0;
    bool mShiftMode = false;
    qreal mMapCenterX = 0.0;
    qreal mMapCenterY = 0.0;
    // A secondary view does not follow the player
    bool mIsSecondaryView = false;
    // This view's own mode, as each map window keeps one: viewing keeps the map's rooms in view
    bool mMapViewOnly = false;
    // The area sysMapAreaChanged was last raised for
    int mLastViewedAreaID = -2;
    // The script overlay under the pointer in this view, lit; empty for none
    QString mHoveredOverlayId;
    qreal xyzoom = 0.0;
    float xspan = 0.0f;
    float yspan = 0.0f;

    // The map coordinates at a pixel of mSize, x eastward and y northward, as the rooms are drawn: none until a frame
    // has laid out rooms
    std::optional<QPointF> mapPointAt(const QPointF& pixel) const
    {
        if (!(mRoomWidth > 0.0f) || !(mRoomHeight > 0.0f)) {
            return std::nullopt;
        }
        return QPointF((pixel.x() - mRX) / mRoomWidth, (mRY - pixel.y()) / mRoomHeight);
    }
    // The room size the symbol and label pixmaps were cached at
    float mPrevRoomWidth = 0.0f;
    float mPrevRoomHeight = 0.0f;
    // The TArea::getRoomsVersion() mMaxRoomIdDigits was counted at
    quint32 mCachedRoomIdDigitsVersion = 0;
    bool mDrawUpperLowerLevels = false;
    bool mShowGrid = false;
    bool mRoomBeingMoved = false;
    // The rectangle being dragged out, to select rooms or to size a label
    bool mMultiSelection = false;
    bool mSizeLabel = false;
    QRectF mMultiRect;
    int mMultiSelectionHighlightRoomId = 0;
    // The selection's room list, which the map info box is drawn to the right of
    bool mSelectionListVisible = false;
    int mSelectionListX = 0;
    int mSelectionListWidth = 0;
    QGradientStops mPlayerRoomColorGradientStops;
    // Leaves an empty map's area blank rather than saying why
    bool mSuppressEmptyStateMessage = false;
    QString mHelpMsg;
    int mFontHeight = 20;
    bool isCenterViewCall = false;
    // Drawn over the map but under the map info box
    std::function<void(QPainter&)> mPaintBelowInfoBox;
    // Cleared for a caller that shows the map info box itself: the frame leaves it out, and PaintResult::mapInfo
    // holds its lines
    bool mPaintMapInfo = true;
    // A click at mPHighlight that the drawing of a room resolves: it clears mPick, and mStartSpeedWalk when the
    // room it lands on is one to speedwalk to
    QPoint mPHighlight;
    bool mPick = false;
    bool mStartSpeedWalk = false;
    QSet<int> mMultiSelectionSet;
    // The custom line being drawn, or the one selected
    int mCustomLinesRoomTo = 0;
    int mCustomLineSelectedRoom = 0;
    QString mCustomLineSelectedExit;
    int mCustomLineSelectedPoint = -1;
    // Test-only: forces the every-room loop so a test can check the index path draws the same frame,
    // i.e. never hands over too few rooms.
    bool mLodExitIndexDisabled = false;
    // Lays the rooms out at xyzoom, leaving the area's zoom be: a click on a frame already drawn hits what it showed,
    // though the area's zoom has changed since
    bool mKeepZoom = false;
};

// Draws the 2D map onto any QPainter, with QtGui alone, for T2DMap and for an app that draws the map itself.
class TMapPainter : private TMapPainterView
{
public:
    using View = TMapPainterView;

    void setView(const View& view) { static_cast<View&>(*this) = view; }
    const View& view() const { return *this; }

    // One contributor's part of the map info box
    struct MapInfoLine
    {
        QString text;
        bool bold = false;
        bool italic = false;
        QColor color;
    };
    // What painting a view resolved, for its caller to act on: no Lua runs in here but the map info contributors'
    struct PaintResult
    {
        // The view as the frame left it: centred on the player, zoomed to the area's zoom, the click used up
        View view;
        // The area shown changed, from the second to the first: the caller raises sysMapAreaChanged
        std::optional<std::pair<int, int>> areaChanged;
        // A click to speedwalk from the first room to the second
        std::optional<std::pair<int, int>> pendingSpeedWalk;
        // Rooms outside the area now shown left the selection, so its room list is stale
        bool selectionPruned = false;
        int lodExitIndexRoomsHandedOver = -1;
        // The frame laid the area out, so the view's scale and origin are this frame's: not when it had no area to show
        bool laidOut = false;
        // The map info box of a view that does not paint it (View::mPaintMapInfo)
        QList<MapInfoLine> mapInfo;
    };
    // Paints the whole view, the map info box included, at view.mSize. viewSettled is handed the frame's view just
    // before the info box's contributors run, so the Lua they run can read this frame's area and zoom from its caller.
    void paintView(QPainter&, const View&, PaintResult&, const std::function<void(const View&)>& viewSettled = {});
    // What the profile's enabled map info contributors give for the room, in the order the box shows them, but for
    // those that give no text; each runs here, a script's in Lua. infoColor is the colour of one that gives none.
    static QList<MapInfoLine> mapInfo(Host* pHost, TMap* pMap, int roomID, int displayAreaId, int selectionSize, QColor& infoColor);
    // Returns where the box ends, down from the top
    static int paintMapInfo(const QElapsedTimer& renderTimer,
                            QPainter& painter,
                            Host* pHost,
                            TMap* pMap,
                            int roomID,
                            int displayAreaId,
                            int selectionSize,
                            QColor& infoColor,
                            int xOffset,
                            int yOffset,
                            int widgetWidth,
                            int fontHeight,
                            // Invalid for the profile's info box background
                            const QColor& background = QColor(),
                            // Empty for the profile's display font's
                            const QString& fontFamily = QString());
    static int paintMapInfoContributor(QPainter& painter, int xOffset, int yOffset, const MapInfoProperties& properties, QColor bgColor, int fontHeight, int widgetWidth);
    // Whether any selected room was dropped
    static bool pruneSelectionToArea(TMap*, QSet<int>& selection, int& highlightRoomId, int areaId);
    // The selected room nearest the selection's mean position, 0 when none is left
    static int selectionCentreRoom(TMap*, const QSet<int>& selection);
    // What the mouse does to a view, for T2DMap and for an app that draws the map itself:
    // the rooms of the view's area and level under a click
    static QList<int> roomsAtPoint(const View&, const TArea&, const QPoint& position);
    // A click's rooms added to the selection: Ctrl toggles a room in or out, unless Shift is held as well
    static void addRoomsToSelection(TMap*, QSet<int>& selection, bool& multiSelection, int& highlightRoomId, const QList<int>& rooms, Qt::KeyboardModifiers);
    // A wheel turn's zoom, keeping the point under the pointer in place: none for less than half a notch, else whether
    // the zoom changed
    static std::optional<bool>
    zoomAtPoint(TArea&, qreal& xyzoom, qreal& mapCenterX, qreal& mapCenterY, const QSize& size, const QPointF& position, const QPoint& angleDelta, Qt::KeyboardModifiers, bool invertZoom);
    static void startSpeedWalk(Host*, TMap*, int fromRoomId, int toRoomId);
    // What a press or double click on the map was on, which the event passes on after its name
    struct MousePlace
    {
        Qt::MouseButton button = Qt::NoButton;
        int areaId = 0;
        // In room units, as room coordinates are; none before a frame has laid the area out
        std::optional<QPointF> point;
        int z = 0;
        std::optional<int> roomId;
        // The clickable overlay hit, empty for none
        QString overlayId;
    };
    // Without a place, only the event's name: the views that do not hit-test overlays
    static void raiseMousePressEvent(Host*, const std::optional<MousePlace>& place = std::nullopt);
    static void raiseMouseDoubleClickEvent(Host*, const MousePlace& place);
    // A left click on a clickable overlay, pressed and let go on it without a drag
    static void raiseOverlayClickEvent(Host*, const MousePlace& place);

    // A highlight reaches over the rooms around it but stays under their symbols, ids, names and exit markers, so
    // with one in view every room's body is drawn first, then the highlights, then everything else.
    enum class RoomDrawPass { Whole, Body, Highlight, Labels };
    // Carries the room to save the drawing pass a second room-database probe per exit.
    // Valid only within the paintRoomExits() room iteration that gathered it.
    struct ExitToPaint
    {
        const TRoom* destination = nullptr;
        int destinationId = 0;
        // The destination's reverse exit doesn't lead back - with mDirectionalExitLines, no exit back pairs with it (wayBack()).
        // Not the sole arrow test: an exit also gets an arrow when a sibling exit to the same room is one-way.
        bool oneWay = false;
        // A straight custom line between the two rooms draws this exit's line, but not this room's door on it.
        bool drawnByCustomLine = false;
        int direction = 0;
        // The destination draws its way back as a custom line, which then also draws this exit when it is bent
        bool returnDrawnByCustomLine = false;
    };

    // Below this many pixels per room, both room loops just fill the environment colour, dropping border,
    // symbol, name and vertical-exit markers: still visible, but far too costly there (see the note on
    // QPainterPath::addRect() in drawGridModeRooms()).
    static constexpr float cLodPixelThreshold = 4.0f;
    static int clampedToIntRange(double value);
    static QRect viewportRoomBounds(float rx0, float ry0, float roomWidth, float roomHeight, float widgetWidth, float widgetHeight);
    static bool sizeFontToFitTextInRect(QFont&, const QRectF&, const QString&, const quint8 percentageMargin = 10, const qreal minFontSize = 7.0);
    static void drawPixmapScaledTo(QPainter& painter, const QRectF& target, const QPixmap& pixmap);
    static void paintLabelHighlight(QPainter& painter, QRectF labelPaintRectangle, const QSizeF& clickSize);
    static int customLineDestination(const TRoom& room, const QString& key);
    // Whether room gets the dot for its special exits: for any of them in grid mode, where the 2D map draws no exit
    // lines, and otherwise for one that no custom line of its own shows
    static bool specialExitDotNeeded(const TRoom& room, bool gridMode);
    static bool customLineRunsStraightTo(const TRoom& owner, const TRoom& other);
    // The compass exit of exit's destination that pairs with exit, the same pair seen from either room: a reverse exit
    // first, then the others in direction order, each exit back pairing once; 0 if none is left for it. An exit into its
    // own room pairs only with the reverse exit, and only if that loops too
    static int wayBack(const TRoom& room, const ExitToPaint& exit);
    // Whether exit's destination draws its way back as a custom line reaching room, which then shows the two-way
    // connection a bent plain line would draw again beside it
    static bool returnExitHasCustomLine(const TRoom& room, const ExitToPaint& exit);
    // Whether exit is drawn as one-way: its destination's reverse exit does not lead back, nor, with directional lines,
    // an exit that pairs with it. The map and its exported image decide alike
    static bool exitIsOneWay(const TRoom& room, const ExitToPaint& exit, bool directionalExitLines);
    // directionalExitLines in Mudlet.ini, on unless set to false there; read when a view is made
    static bool directionalExitLinesEnabled();

    void flushSymbolPixmapCache() { mSymbolPixmapCache.clear(); }
    qsizetype symbolPixmapCacheCount() const { return mSymbolPixmapCache.size(); }
    void addSymbolToPixmapCache(const QString, const QString, const QColor, const bool);
    void resetSymbolFontSize() { mSymbolFontSize = 1; }
    void flushTextLabelPixmapCache()
    {
        mTextLabelPixmapCache.clear();
        mTextLabelPixmapCache.setMaxCost(mTextLabelPixmapBudgetKiB);
        mTextLabelPixmapFrameKiB = 0;
        mTextLabelPixmapLastFrameKiB = 0;
    }
    void startTextLabelFrame();
    qsizetype textLabelPixmapCacheCount() const { return mTextLabelPixmapCache.size(); }
    static constexpr qsizetype scmTextLabelPixmapBudgetKiB = 32 * 1024;
    void setTextLabelPixmapBudgetKiB(qsizetype budgetKiB)
    {
        mTextLabelPixmapBudgetKiB = budgetKiB;
        flushTextLabelPixmapCache();
    }
    // Costed in KiB, not entries, which thrash once more labels are on screen; grows past
    // the budget to hold those, up to four labels of the largest size it caches.
    static constexpr qsizetype scmTextLabelPixmapCeilingKiB = 256 * 1024;
    void setTextLabelPixmapCeilingKiB(qsizetype ceilingKiB)
    {
        mTextLabelPixmapCeilingKiB = ceilingKiB;
        flushTextLabelPixmapCache();
    }
    // Which pixmap the cache holds for a label of that area drawn at this size, 0 for none
    qint64 textLabelPixmapCacheKey(int areaId, int labelId, const QSize& size) const
    {
        const LabelPixmap* cached = mTextLabelPixmapCache.object(LabelPixmapKey{areaId, labelId, size});
        return cached ? cached->pixmap.cacheKey() : 0;
    }
    void drawScaledLabel(QPainter& painter, const QPointF& position, TMapLabel& label, int labelKey, const QRectF& paintRect);

    void drawRoom(QPainter&,
                  QFont&,
                  QFont&,
                  QPen&,
                  TRoom*,
                  const bool isGridMode,
                  const bool areRoomIdsLegible,
                  const bool showRoomNames,
                  const int,
                  const float,
                  const float,
                  const bool showRoomCollision,
                  const RoomDrawPass pass = RoomDrawPass::Whole);
    void drawRoomHighlightsAndLabels(QPainter&,
                                     QFont& roomVNumFont,
                                     QFont& mapNameFont,
                                     QPen&,
                                     const QList<QPair<TRoom*, QPointF>>& rooms,
                                     const bool isGridMode,
                                     const bool areRoomIdsLegible,
                                     const bool showRoomNames,
                                     const int speedWalkStartRoomId);
    bool anyRoomHighlighted(const QList<int>& roomIds) const;
    // The grid and reduced-detail loops draw their highlights before the player's room is drawn, so they put its body under them first
    void drawPlayerRoomBody(QPainter&, TRoom* pPlayerRoom, const QPointF& roomCenter, const bool isGridMode, const bool showRoomCollision);
    // Batch rendering for large grid mode areas - draws rooms grouped by color
    void drawGridModeRooms(QPainter&,
                           const TArea* pDrawnArea,
                           const int zLevel,
                           const int playerRoomId,
                           const float mRX,
                           const float mRY,
                           const float mRoomWidth,
                           const float mRoomHeight,
                           const float widgetWidth,
                           const float widgetHeight,
                           QFont& roomVNumFont,
                           bool& isPlayerRoomVisible,
                           QPointF& playerRoomOnWidgetCoordinates,
                           bool& isPlayerRoomBodyDrawn,
                           bool areRoomIdsLegible,
                           QString* profileOutput = nullptr);
    // The non-grid room loop for zooms where a room is a few pixels across.
    void drawNonGridModeRoomsLod(QPainter&,
                                 const TArea* pDrawnArea,
                                 int zLevel,
                                 int playerRoomId,
                                 const QList<int>& viewportRooms,
                                 float widgetWidth,
                                 float widgetHeight,
                                 bool& isPlayerRoomVisible,
                                 QPointF& playerRoomOnWidgetCoordinates,
                                 bool& isPlayerRoomBodyDrawn,
                                 QString* profileOutput = nullptr);
    QColor environmentColor(int environmentId) const;
    QSize lodRoomBlobSize() const;
    // Whether drawRoom() strokes a border around the room's fill outside grid mode, bar a collision's
    bool roomBorderShown(const TRoom&) const;
    // Width in pixels of the border drawRoom() strokes around a room's fill
    int roomBorderWidth(const TRoom&) const;
    void paintRoomExits(QPainter&, QPen&, QList<ExitToPaint>& exitList, const TArea*, int zLevel, const QRect& roomBounds, const QList<int>& viewportRooms, float exitWidth, QMap<int, QPointF>&);
    void drawDoor(QPainter&, const TRoom&, const QString&, const QLineF&);
    // The overlays scripts laid over the area shown, on its z level: those under the rooms or those over them
    void paintMapOverlays(QPainter&, int areaId, int z, bool under);
    // Under every other exit line and door, as each room's stubs were when it painted its own
    void paintExitStubs(QPainter&, const QList<int>& roomsToPaint, const std::function<bool(const TRoom*)>& exitsReachWidget);
    // From the room's center to the destination's: straight, or, with mDirectionalExitLines, leaving each end in its
    // exit's direction when the other room does not lie that way
    QVector<QPointF> exitLinePath(const TRoom& room, const ExitToPaint& exit, const QPointF& from, const QPointF& to, bool* leavesByStub = nullptr) const;
    // An exit back into its own room has no line to draw, so it is a hollow ring just outside the room in its direction -
    // hollow, unlike a stub's dot. Returns the line from the room's centre to the ring's, for a door to sit on.
    QLineF drawLoopExit(QPainter&, const QPointF& centre, int direction, qreal cellWidth, qreal cellHeight, qreal borderWidth) const;

    // Draws an area at a size of its own into an image file, written on a pool thread; how that goes is reported to
    // the profile. The returned pair says whether the export started, or why not.
    std::pair<bool, QString> exportArea(int areaId, const QString& filePath, std::optional<int> zLevel, qreal zoom, bool exportAllZLevels, QObject* saveOwner);

    // A double-clicked room's speedwalk runs Lua, which may delete rooms, so it waits until no room is held for drawing
    std::optional<std::pair<int, int>> takePendingSpeedWalk() { return std::exchange(mPendingSpeedWalk, std::nullopt); }
    // Rooms the exit index handed paintRoomExits() last frame, -1 if unused
    int lodExitIndexRoomsHandedOver() const { return mLodExitIndexRoomsHandedOver; }

private:
    void paintFrame(QPainter&, PaintResult&, const std::function<void(const View&)>& viewSettled);
    void resolveAreaExitClick(QPainter&, const QMap<int, QPointF>& areaExitsMap, const int speedWalkStartRoomId);
    void spendClick();
    // Why the save failed, empty when it did not
    static QString performImageSave(const QImage& image, const QString& filePath, const QString& format);
    int width() const { return mSize.width(); }
    int height() const { return mSize.height(); }

    std::optional<std::pair<int, int>> mPendingSpeedWalk;
    int mLodExitIndexRoomsHandedOver = -1;

    QCache<QString, QPixmap> mSymbolPixmapCache;
    // The round-room setting the symbol pixmaps were drawn for
    bool mCachedBubbleMode = false;
    // The device pixel ratio of what the symbol pixmaps were drawn for
    qreal mSymbolPixmapDevicePixelRatio = 1.0;
    ushort mSymbolFontSize = 1;
    QFont mMapSymbolFont;

    struct LabelPixmapKey
    {
        int areaId = 0;
        int labelId = 0;
        QSize size;

        friend bool operator==(const LabelPixmapKey&, const LabelPixmapKey&) = default;
        friend size_t qHash(const LabelPixmapKey& key, size_t seed = 0) noexcept { return qHashMulti(seed, key.areaId, key.labelId, key.size.width(), key.size.height()); }
    };
    // A label drawn at its zoomed size, with what it was drawn from so an edited
    // label is redrawn rather than served stale.
    struct LabelPixmap
    {
        QPixmap pixmap;
        QString text;
        QFont font;
        QRgb fgColor = 0;
        QRgb bgColor = 0;
        QRgb outlineColor = 0;
        qint64 sourcePixmapKey = 0;
        qreal devicePixelRatio = 1.0;
        qsizetype costKiB = 1;
    };
    static bool labelPixmapIsCurrent(const LabelPixmap& cached, const TMapLabel& label, qreal devicePixelRatio);
    const LabelPixmap* addTextLabelToCache(const LabelPixmapKey& key, const TMapLabel& label, qreal devicePixelRatio);
    qsizetype mTextLabelPixmapBudgetKiB = scmTextLabelPixmapBudgetKiB;
    qsizetype mTextLabelPixmapCeilingKiB = scmTextLabelPixmapCeilingKiB;
    QCache<LabelPixmapKey, LabelPixmap> mTextLabelPixmapCache{scmTextLabelPixmapBudgetKiB};
    qsizetype mTextLabelPixmapFrameKiB = 0;
    qsizetype mTextLabelPixmapLastFrameKiB = 0;

    // The shapes of an overlay drawn either under or over the rooms
    struct OverlayPixmapKey
    {
        int areaId = 0;
        QString id;
        bool under = false;
        // Sixteenths of a device pixel the pixmap sits into one, which only a fractional scale has
        int phaseX = 0;
        int phaseY = 0;

        friend bool operator==(const OverlayPixmapKey&, const OverlayPixmapKey&) = default;
        friend size_t qHash(const OverlayPixmapKey& key, size_t seed = 0) noexcept { return qHashMulti(seed, key.areaId, key.id, key.under, key.phaseX, key.phaseY); }
    };
    // Those shapes drawn once at a zoom, so a pan only moves them; with no pixmap, the zoom they were last seen at
    struct OverlayPixmap
    {
        // Where the pixmap goes, relative to the map's origin on the widget
        QRect rect;
        QPixmap pixmap;
        quint64 revision = 0;
        float roomWidth = 0.0f;
        float roomHeight = 0.0f;
        qreal devicePixelRatio = 1.0;
    };
    static constexpr qsizetype scmOverlayPixmapCeilingKiB = 256 * 1024;
    void paintOverlayShapes(QPainter&, const TMapOverlays::Overlay&, bool under, bool isLit, const std::function<QPointF(const QPointF&)>& toPixel, const QRectF& visible) const;
    QCache<OverlayPixmapKey, OverlayPixmap> mOverlayPixmapCache{scmOverlayPixmapCeilingKiB};
    qreal mOverlayFrameKiB = 0.0;
};

#endif // MUDLET_TMAPPAINTER_H

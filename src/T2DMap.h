#ifndef MUDLET_T2DMAP_H
#define MUDLET_T2DMAP_H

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

#include "TMapPainter.h"
#include "dlgMapLabel.h"
#include "dlgRoomProperties.h"

#include <QCache>
#include <QColor>
#include <QFont>
#include <QPixmap>
#include <QPointer>
#include <QPointF>
#include <QString>
#include <QTreeWidget>
#include <QWidget>

#include <QList>
#include <memory>
#include <optional>
#include <utility>

class Host;
class TArea;
class TMap;
class TMapLabel;
class TRoom;
struct MapInfoProperties;
class CustomLineDrawContextMenuHandler;
class CustomLineDrawHandler;
class CustomLineEditContextMenuHandler;
class CustomLineEditHandler;
class CustomLineSession;
class MapOverlayHandler;
class MiddleMousePanHandler;
class RoomMoveActivationHandler;
class RoomMoveDragHandler;
class RoomContextMenuHandler;

class QCheckBox;
class QComboBox;
class QElapsedTimer;
class QListWidgetItem;
class QPushButton;
class QTimer;
class QTreeWidgetItem;
class QMouseEvent;
class QMenu;
class QOpenGLWidget;


class T2DMap : public QWidget
{
    Q_OBJECT

public:
    Q_DISABLE_COPY(T2DMap)
    explicit T2DMap(QWidget* parent = nullptr);
    ~T2DMap() override;
    QSize sizeHint() const override;
    std::pair<bool, QString> setMapZoom(const qreal zoom, const int areaId = 0);
    void init();
    // Public so MapRenderBenchmark need not copy the arithmetic.
    static QRect viewportRoomBounds(float rx0, float ry0, float roomWidth, float roomHeight, float widgetWidth, float widgetHeight)
    {
        return TMapPainter::viewportRoomBounds(rx0, ry0, roomWidth, roomHeight, widgetWidth, widgetHeight);
    }
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    bool event(QEvent* event) override;
    void wheelEvent(QWheelEvent*) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

    friend class CustomLineDrawContextMenuHandler;
    friend class CustomLineDrawHandler;
    friend class CustomLineEditContextMenuHandler;
    friend class CustomLineEditHandler;
    friend class CustomLineSession;
    friend class LabelInteractionHandler;
    friend class RoomMoveActivationHandler;
    friend class RoomContextMenuHandler;
    friend class RoomMoveDragHandler;
    friend class SelectionRectangleHandler;
    friend class PanInteractionHandler;
    friend class MiddleMousePanHandler;
    friend class MapOverlayHandler;

    friend class MapMouseInteractionTest;
    friend class MapViewCueTest;

    struct MapInteractionContext
    {
        QMouseEvent* event = nullptr;
        Qt::MouseButtons buttons = Qt::NoButton;
        Qt::MouseButton button = Qt::NoButton;
        Qt::KeyboardModifiers modifiers = Qt::NoModifier;
        QPoint widgetPosition;
        QPointF widgetPositionF;
        qreal mapX = 0.0;
        qreal mapY = 0.0;
        QPointF mapPoint;
        TArea* area = nullptr;
        const QSet<int>* multiSelectionSet = nullptr;
        bool hasMultiSelection = false;
        bool isMapViewOnly = false;
        bool isMultiSelectionActive = false;
        bool isSizingLabel = false;
        bool isLabelHighlighted = false;
        bool isRoomBeingMoved = false;
        bool isMoveLabelActive = false;
        bool isCustomLineDrawing = false;
        bool isDialogLocked = false;
        // interactionInProgress(): what starts on a press under the pointer, as an overlay click, waits until it ends
        bool isInteractionInProgress = false;
        int customLinesRoomFrom = 0;
        QString customLinesRoomExit;
        int customLineSelectedRoom = 0;
        QString customLineSelectedExit;
        int customLineSelectedPoint = -1;
        bool hasClickedRoom = false;
        int clickedRoomId = 0;
    };

    class IInteractionHandler
    {
    public:
        virtual ~IInteractionHandler() = default;
        virtual bool matches(const MapInteractionContext& context) const = 0;
        virtual bool handle(MapInteractionContext& context) = 0;
    };

    /**
     * Register an interaction handler that can respond to map input.
     *
     * The handler pointer must remain valid for as long as it is registered.
     * Handlers are evaluated in descending priority order: higher priority
     * values run first, so they can intercept interactions before lower
     * priority (fallback) handlers. Registering the same handler again updates
     * its position in the priority list.
     */
    void registerInteractionHandler(IInteractionHandler* handler, int priority);
    // Clicks outside the menu that land on clickTarget (this map when nullptr) close it and go on to that widget
    void registerContextMenu(QMenu* menu, QWidget* clickTarget = nullptr);
    bool eventFilter(QObject* watched, QEvent* event) override;
    void prepareSingleClickSelection(MapInteractionContext& context);
    // A click on a room (0 for none) in another view of this map, such as the 3D one, with the same modifiers as here
    void selectRoomFromOtherView(int roomId, Qt::KeyboardModifiers modifiers);
    // Another view of this map starts a selection rectangle on a room (0 for none) here, as a press on this map
    // does; apply and end serve both, with Ctrl toggling the rooms covered and Shift adding them
    void beginRectangleSelection(int roomId, Qt::KeyboardModifiers modifiers);
    void applyRectangleSelection(const QSet<int>& rectangleSelection, Qt::KeyboardModifiers modifiers);
    void endRectangleSelection();
    // As a press in editing mode on roomId, one of the rooms clicked: those become the rooms to move,
    // unless roomId is already selected, when the whole selection moves
    void selectRoomsToMove(const QSet<int>& clickedRoomIds, int roomId);
    void moveSelectedRoomsBy(int dx, int dy);
    void updateSelectionWidget();
    std::optional<int> roomIdAtWidgetPosition(const QPoint& widgetPosition, const TArea* area) const;
    // A map tool in use or a dialog holding the map; a new tool's state belongs here
    bool interactionInProgress() const;
    QSet<int> roomIdsAtWidgetPosition(const QPoint& widgetPosition, const TArea* area) const;
    // The addMapMenu() menu an overlay opens, whose events then name the overlay and its area
    struct OverlayMenu
    {
        QString menu;
        QString overlayId;
        int areaId = 0;
    };
    // The map's own right-click menu leaves out the menus overlays open; with an overlay's, only that menu's entries
    void populateUserContextMenus(QMenu& menu, const std::optional<OverlayMenu>& overlayMenu = std::nullopt);
    // What a press or double click at the pixel is on, for the map's mouse events
    TMapPainter::MousePlace mousePlaceAt(const QPoint& widgetPosition, Qt::MouseButton button) const;

    // Was getTopLeft() which returned an index into mMultiSelectionList but that
    // has been been changed to mMultiSelectionSet which cannot be accessed via
    // an index in the same way - this function now sets
    // mMultiSelectionHighlightRoomId and returns a (bool) on success or failure
    // to do so.
    bool getCenterSelection();
    int getCenterSelectedRoomId() const { return mMultiSelectionHighlightRoomId; }

    void setRoomSize(double);
    void setExitSize(double);
    void setBorderSize(double);
    void createLabel(QRectF labelRectangle);
    // Clears cache so new symbols are built at next paintEvent():
    void flushSymbolPixmapCache() { mPainter.flushSymbolPixmapCache(); }
    // How many symbols that cache is holding - the only way from outside to
    // tell that a flush reached this particular 2D map, of which there is one
    // per secondary map view as well as the mapper's own:
    qsizetype symbolPixmapCacheCount() const { return mPainter.symbolPixmapCacheCount(); }
    void addSymbolToPixmapCache(const QString, const QString, const QColor, const bool);
    void flushTextLabelPixmapCache() { mPainter.flushTextLabelPixmapCache(); }
    void startTextLabelFrame() { mPainter.startTextLabelFrame(); }
    qsizetype textLabelPixmapCacheCount() const { return mPainter.textLabelPixmapCacheCount(); }
    static constexpr qsizetype scmTextLabelPixmapBudgetKiB = TMapPainter::scmTextLabelPixmapBudgetKiB;
    void setTextLabelPixmapBudgetKiB(qsizetype budgetKiB) { mPainter.setTextLabelPixmapBudgetKiB(budgetKiB); }
    static constexpr qsizetype scmTextLabelPixmapCeilingKiB = TMapPainter::scmTextLabelPixmapCeilingKiB;
    void setTextLabelPixmapCeilingKiB(qsizetype ceilingKiB) { mPainter.setTextLabelPixmapCeilingKiB(ceilingKiB); }
    // Which pixmap the cache holds for a label of this area drawn at this size, 0 for none
    qint64 textLabelPixmapCacheKey(int labelId, const QSize& size) const { return mPainter.textLabelPixmapCacheKey(mAreaID, labelId, size); }
    void drawScaledLabel(QPainter& painter, const QPointF& position, TMapLabel& label, int labelKey, const QRectF& paintRect);
    void setPlayerRoomStyle(const int style);
    void switchArea(const QString& newAreaName);
    void switchArea(int areaId);
    // Moves the rooms into the area, then shows that area centred on the selection
    void moveRoomsToArea(const QSet<int>& roomIds, const int areaId);
    void clearSelection();
    void forgetDeletedRoom(int roomId);
    void pruneRoomSelectionToArea(int areaId);
    void initiateSpeedWalk(const int speedWalkStartRoomId, const int speedWalkTargetRoomId);

    // Schedules a repaint through a single-shot timer, coalescing multiple
    // rapid requests (e.g. during mouse wheel zoom or pan drag) into at most
    // one repaint per csmRenderThrottleMs.  Use this instead of update() for
    // continuously-firing input events; call update() directly for discrete
    // user actions where an immediate repaint is expected.
    void scheduleRender();

    // Secondary view support (for multiple map views feature)
    void setSecondaryView(bool isSecondary) { mIsSecondaryView = isSecondary; }
    bool isSecondaryView() const { return mIsSecondaryView; }
    // The 3D view a secondary view's map window shows in its place, which changes of area here move;
    // the mapper's own 3D view is the map's
    void setCompanion3DView(QOpenGLWidget* view);

    // View state getters
    int getAreaId() const { return mAreaID; }
    int getCenterRoomId() const { return mRoomID; }
    qreal getZoom() const { return xyzoom; }
    int getZLevel() const { return mMapCenterZ; }
    // The map coordinates at a pixel of this widget, as its last frame drew them
    std::optional<QPointF> mapPointAt(const QPoint& pixel) const;
    int lastFrameZLevel() const { return mLastFrameZLevel; }

    // Center view on a room. For secondary views, skips raising sysMapAreaChanged events. The main view is panned
    // there, leaving the player's room alone, and follows the player again once they move.
    std::pair<bool, QString> centerview(int roomId);
    // The nearest levels above and below the one shown that hold rooms of the area shown
    std::pair<std::optional<int>, std::optional<int>> roomLevelsBeside() const;
    // Set by the mapper while its 3D view shows, which its level buttons step a level at a time: this map then steps
    // with it, viewing or not, so both show the same level when the 2D map comes back
    bool mStepsWith3DView = false;
    std::pair<bool, QString> exportAreaToImage(int areaId, const QString& filePath, std::optional<int> zLevel = std::nullopt, qreal zoom = 2.0, bool exportAllZLevels = false);


    TMap* mpMap = nullptr;
    QPointer<Host> mpHost;
    qreal xyzoom;
    int mRX = 0;
    int mRY = 0;
    QPoint mPHighlight;
    bool mPick = false;
    int mTargetRoomId = 0;
    bool mStartSpeedWalk = false;

    bool mRoomBeingMoved = false;
    QPointF mRoomMoveLastMapPoint;
    bool mHasRoomMoveLastMapPoint = false;
    QSet<int> mAreasMovedByDrag;
    bool mRoomMoveViaContextMenu = false;
    // These are the on-screen width and height pixel numbers of the area for a
    // room symbol, (for the non-grid map mode case what gets filled in is
    // multiplied by rsize which is 1.0 to exactly fill space between adjacent
    // coordinates):
    float mRoomWidth = 0.0f;
    float mRoomHeight = 0.0f;
    float mPrevRoomWidth = 0.0f;
    float mPrevRoomHeight = 0.0f;
    float xspan = 0.0f;
    float yspan = 0.0f;

    // Flag that the "drag to select rectangle"
    // (mMultiRect) is active and is being *resized*
    // by dragging
    bool mMultiSelection = false;

    QRectF mMultiRect;
    bool mPopupMenu = false;
    QPointer<QMenu> mActiveContextMenu;
    QPointer<QWidget> mContextMenuClickTarget;
    QSet<int> mMultiSelectionSet;
    QSet<int> mMultiSelectionBaseSet;
    QSet<int> mMultiSelectionAnchorSet;
    bool mNewMoveAction = false;
    QRect mMapInfoRect;
    int mFontHeight = 20;
    bool mShowRoomID = false;
    bool mShowGrid = false;
    QMap<int, QPixmap> mPixMap;
    double rSize = 0.5;
    double eSize = 3.0;
    double mBSize = 3.0;
    // When a Lua centerview(...) is called this assigns the room ID value to
    // this member and (switching areas if necessary) pans the map to be
    // centered on this room:
    int mRoomID = 0;
    // This is the area of the map that is being shown, it need not be that
    // which contains the player room:
    int mAreaID = 0;
    // These represent the map center coordinates.
    // The first two are non-integer to enable flexible zooming:
    qreal mMapCenterX = 0.0;
    qreal mMapCenterY = 0.0;
    int mMapCenterZ = 0;
    // Gets set when pan controls are used to move the map away from being
    // centered on mRoomID - it seems to be needed if the room concerned
    // is being moved by the mouse as part of a selection:
    bool mShiftMode = false;
    // Rooms the exit index handed paintRoomExits() last frame, -1 if unused. For tests, which would
    // otherwise pass just as well on the every-room fallback.
    int mLodExitIndexRoomsHandedOver = -1;
    // Whether the last frame laid an area out, so that mapPointAt() reads this frame's scale and origin
    bool mLastFrameLaidOut = false;
    // The level that frame drew, which mMapCenterZ may have left already, as a level change does before its repaint
    int mLastFrameZLevel = 0;
    // Test-only: forces the every-room loop so a test can check the index path draws the same frame,
    // i.e. never hands over too few rooms.
    bool mLodExitIndexDisabled = false;
    QPointer<QComboBox> arealist_combobox;
    QPointer<QDialog> mpCustomLinesDialog;
    int mCustomLinesRoomFrom = 0;
    int mCustomLinesRoomTo = 0;
    QString mCustomLinesRoomExit;

    // Pointers to controls that hold the settings
    QPointer<QComboBox> mpCurrentLineStyle;
    QPointer<QPushButton> mpCurrentLineColor;
    QPointer<QCheckBox> mpCurrentLineArrow;

    // Variables that hold the current or last used setting:
    Qt::PenStyle mCurrentLineStyle = Qt::SolidLine;
    QColor mCurrentLineColor = QColorConstants::Red;
    bool mCurrentLineArrow = true;

    bool mBubbleMode = false;
    bool mMapperUseAntiAlias = true;

    // Toggled by dlgMapper so its overlays don't stack on the painted empty-state text.
    bool mSuppressEmptyStateMessage = false;

    // Controls if the mapper is in view-only mode
    bool mMapViewOnly = true;

    bool mLabelHighlighted = false;
    bool mMoveLabel = false;
    int mCustomLineSelectedRoom = 0;
    QString mCustomLineSelectedExit;
    int mCustomLineSelectedPoint = -1;
    QTreeWidget mMultiSelectionListWidget;
    bool mSizeLabel = false;
    bool isCenterViewCall = false;
    QString mHelpMsg;
    // Introduced as a side effect of #4608 the larger area exit arrows don't
    // always work well on existing maps - so allow for them to be reverted
    // almost back to how they were before that PR:
    bool mLargeAreaExitArrows = false;
    bool mDirectionalExitLines = false;

signals:
    // After each frame: whether the level buttons have a level to go to, which viewing is only one with rooms
    void signal_levelButtonsEnabled(bool up, bool down);

public slots:
    void slot_roomSelectionChanged();
    void slot_deleteCustomExitLine();
    void slot_moveLabel();
    void slot_deleteLabel();
    void slot_editLabel();
    void slot_setPlayerLocation();
    void slot_toggleMapViewOnly();
    void slot_configureAreas();
    void slot_createLabel();
    void slot_customLineColor();
    void slot_shiftZup();
    void slot_shiftZdown();
    void slot_shiftUp();
    void slot_shiftDown();
    void slot_shiftLeft();
    void slot_shiftRight();
    void slot_showPropertiesDialog();
    void slot_setRoomUserData(QMap<QString, std::optional<QString>> changes, QSet<int> roomIds);
    void slot_setRoomHash(int roomId, QString hash);
    void slot_setRoomsArea(int areaId, QSet<int> roomIds);
    void slot_setRoomProperties(bool changeName,
                                QString newName,
                                bool changeRoomColor,
                                int newRoomColor,
                                bool changeSymbol,
                                QString newSymbol,
                                bool changeSymbolColor,
                                QColor newSymbolColor,
                                bool changeWeight,
                                int newWeight,
                                bool changeLockStatus,
                                std::optional<bool> newLockStatus,
                                bool changeHiddenStatus,
                                std::optional<bool> newHiddenStatus,
                                bool changeBorderColor,
                                QColor newBorderColor,
                                bool changeBorderThickness,
                                int newBorderThickness,
                                QSet<int> roomIds);
    void slot_previewBorderProperties(QSet<int> roomIds);
    void slot_setImage();
    void slot_movePosition();
    void slot_moveRoom();
    void slot_deleteRoom();
    void slot_spread();
    void slot_shrink();
    void slot_setExits();
    void slot_setUserData();
    void slot_setArea();
    void slot_setCustomLine();
    void slot_setCustomLine2();
    void slot_userAction(QString);
    void slot_overlayAction(const QString& uniqueName, const QString& overlayId, int areaId);
    void slot_setCustomLine2B(QTreeWidgetItem*, int);
    void slot_undoCustomLineLastPoint();
    void slot_doneCustomLine();
    void slot_customLineProperties();
    void slot_customLineAddPoint();
    void slot_customLineRemovePoint();
    void slot_setSnapCustomLinePointsToGrid(bool enabled);
    void slot_moveCustomLineLastPointToTargetRoom();
    bool canMoveSelectedCustomLineLastPointToTargetRoom() const;
    bool canMoveCustomLineLastPointToTargetRoom(const TRoom& room, const QString& exitKey) const;
    void slot_cancelCustomLineDialog();
    void slot_loadMap();
    void slot_newMap();
    void slot_exportAreaToImage();

private:
    void set3DViewCenter(int areaId, int x, int y, int z);
    void takeFocusAwayFromTheCommandLine(Qt::FocusReason);

    class InteractionDispatcher
    {
    public:
        void registerHandler(IInteractionHandler* handler, int priority);
        bool dispatch(MapInteractionContext& context) const;

    private:
        struct HandlerEntry
        {
            int priority = 0;
            IInteractionHandler* handler = nullptr;
        };

        QList<HandlerEntry> mHandlers;
    };

    std::unique_ptr<CustomLineSession> mCustomLineSession;
    InteractionDispatcher mInteractionDispatcher;
    std::unique_ptr<IInteractionHandler> mCustomLineDrawContextMenuHandler;
    std::unique_ptr<IInteractionHandler> mCustomLineDrawInteractionHandler;
    std::unique_ptr<IInteractionHandler> mCustomLineEditContextMenuHandler;
    std::unique_ptr<IInteractionHandler> mCustomLineEditInteractionHandler;
    std::unique_ptr<IInteractionHandler> mRoomContextMenuHandler;
    std::unique_ptr<IInteractionHandler> mRoomMoveActivationHandler;
    std::unique_ptr<IInteractionHandler> mRoomMoveDragHandler;
    std::unique_ptr<IInteractionHandler> mSelectionRectangleInteractionHandler;
    std::unique_ptr<IInteractionHandler> mLabelInteractionHandler;
    std::unique_ptr<MiddleMousePanHandler> mMiddleMousePanHandler;
    // Typed, as T2DMap hands it the hover events the dispatcher does not carry
    std::unique_ptr<MapOverlayHandler> mMapOverlayHandler;
    std::unique_ptr<IInteractionHandler> mPanInteractionHandler;

    MapInteractionContext buildInteractionContext(QMouseEvent* event);

    void resizeMultiSelectionWidget();
    void hideSelectionWidget();
    void pruneDeletedRoomsFromSelectionWidget();
    std::pair<int, int> getMousePosition();
    bool isSnapCustomLinePointsToGridEnabled() const;
    QPointF snapPointToGrid(const QPointF& point) const;
    bool checkButtonIsForGivenDirection(const QPushButton*, const QString&, const int&);
    using RoomDrawPass = TMapPainter::RoomDrawPass;
    using ExitToPaint = TMapPainter::ExitToPaint;
    // The view the painter draws, from this widget's state
    TMapPainter::View painterView() const;
    // What drawing the rooms resolved: the click it used up, and how the exits were gathered
    void takePainterResults();
    void startPendingSpeedWalk();
    void applyPaintedView(const TMapPainter::View& before, const TMapPainter::View& after);
    void applyPaintResult(const TMapPainter::View& before, const TMapPainter::PaintResult&);
    void addClickedRoomsToSelection(const QList<int>& hitRooms, Qt::KeyboardModifiers modifiers);
    void updateMapLabel(QRectF labelRectangle, QVector3D mapPosition, QSizeF mapSize, int labelId, int areaId, TArea* pArea);

    bool mDialogLock = false;
    struct ClickPosition
    {
        int x;
        int y;
    } mContextMenuClickPosition;

    // Throttle repaint requests from continuous mouse events (pan drag, scroll
    // wheel zoom) to avoid saturating the main thread at high event rates.
    // Maximum of one repaint per csmRenderThrottleMs is allowed via scheduleRender().
    static constexpr int csmRenderThrottleMs = 16; // ~60 fps cap
    QTimer* mpRenderThrottleTimer = nullptr;

    // This holds the ID of the room highlighted in yellow when multiple
    // rooms are selected. It is either the first selected room, or the
    // room at the center of the selection. This indicates the room that
    // will be modified by actions like spread, shrink, set exits, move position, etc.
    int mMultiSelectionHighlightRoomId = 0;

    bool mIsSelectionSorting = true;
    bool mIsSelectionSortByNames = false;
    QSet<int> mRoomsToDropFromSelectionWidget;

    // Used to keep track of if sorting the multiple
    // room listing/selection widget, and by what,
    // as we now show room names (if present) as well.
    bool mIsSelectionUsingNames = false;
    TMapPainter mPainter;
    // Whether the mapper's area box names the area this map shows
    bool mAreaWidgetValid = true;
    // in the players current area, how many digits does the biggest room number have?
    quint8 mMaxRoomIdDigits = 0;
    // Cache for the above: recomputing it is a scan of every room in the area,
    // so it is only redone when this differs from the drawn area's current
    // TArea::getRoomsVersion(). That single comparison is enough on its own -
    // the version comes from a counter shared by every TArea, so no two TArea
    // instances, past or present, are ever stamped with the same value, and it
    // both identifies which area a cached value belongs to and invalidates on
    // a room-membership change. 0 is never handed out to a real TArea, so it
    // doubles as this cache's own "nothing cached yet" starting value.
    quint32 mCachedRoomIdDigitsVersion = 0;

    // Holds the QRadialGradient details to use for the player room:
    QGradientStops mPlayerRoomColorGradientStops;

    QPointer<dlgRoomProperties> mpDlgRoomProperties;
    QPointer<dlgMapLabel> mpDlgMapLabel;
    // Track the area last viewed so we can raise an event when it changes,
    // initialised to an invalid area that is different to the one that mAreaID
    // is initialised to - so that the xyzoom gets read for the first area that
    // is shown - because the value of these two are different:
    int mLastViewedAreaID = -2;

    bool mIsSecondaryView = false;
    QPointer<QOpenGLWidget> mpCompanion3DView;

private slots:
    void slot_createRoom();
};

#endif // MUDLET_T2DMAP_H

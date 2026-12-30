#ifndef MUDLET_TMAP_H
#define MUDLET_TMAP_H

/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2014-2016, 2018-2023 by Stephen Lyons - slysven1@pm.me  *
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


#include "TAstar.h"
#include "utils.h"

#include <QColor>
#include <QElapsedTimer>
#include <QFont>
#include <QJsonObject>
#include <QMap>
#include <QNetworkReply>
#include <QPointer>
#include <QSet>
#include <QVector3D>
#include <stdlib.h>
#include <memory>
#include <optional>

#define DIR_NORTH 1
#define DIR_NORTHEAST 2
#define DIR_NORTHWEST 3
#define DIR_EAST 4
#define DIR_WEST 5
#define DIR_SOUTH 6
#define DIR_SOUTHEAST 7
#define DIR_SOUTHWEST 8
#define DIR_UP 9
#define DIR_DOWN 10
#define DIR_IN 11
#define DIR_OUT 12
#define DIR_OTHER 13

class dlgMapper;
class TMapViewFrontend;
class TMapViewsFrontend;
class TNullMapViews;
class Host;
#if defined(INCLUDE_3DMAPPER)
class QOpenGLWidget;
#endif
class TArea;
class TAreaGraph;
class TMapViewManager;
class TRoom;
class TRoomDB;
class TMapLabel;
class QFile;
class QNetworkAccessManager;
class MapInfoContributorManager;

class TMap : public QObject
{
    Q_OBJECT

    // Allows the functional test to put recording map views in place of the GUI's:
    friend class FrontendRoutingContractTest;
    friend class MapMouseInteractionTest;
    // Allows it to press OK while a map operation is under way:
    friend class AreaPropertiesDialogTest;

public:
    // Host settings the 2D map keeps a copy of to draw with, and those a 3D view sets itself up from
    enum class MapperSetting { RoomSize, ExitSize, BorderSize, RoundRooms, ShowRoomIds, ShowGrid, Style, BackgroundColor };

signals:
    void signal_saveErrorChanged(bool hasError);
    void signal_areaChanged(int areaId);
    void signal_mmpMapLocationChanged();
    void signal_mapSymbolFontChanged();
    // Reaches every 2D map showing this map, the mapper's and each secondary view's
    void signal_roomDeleted(int roomId);

    // Cues for the mapper drawing this map (mpMapper); the colour, symbol
    // cache, repaint and mapper-setting ones also reach every secondary map view.
    void signal_mapperColoursChanged();
    void signal_mapCleared();
    void signal_mapLabelsChanged();
    void signal_labelScriptsDropped();
    void signal_mapLoaded(bool showPlayerArea);
    void signal_mapperShowRequested();
    void signal_mapDownloadEnded();
    // A download that downloadMap() began has ended, once for each: loaded, or
    // not, with the message the console was given saying why, which can be empty;
    // after its progress has closed, where it had started. For a URL that is not
    // valid or not a web address, or a map folder that cannot be made, it comes
    // before downloadMap() returns.
    void signal_mapDownloadFinished(bool loaded, const QString& reason);
    void signal_symbolCachesStale();
    void signal_playerRoomStyleChanged();
    void signal_areaListChanged();
    void signal_areaRenamed(const QString& oldName, const QString& newName);
    void signal_playerAreaShowRequested();
    void signal_defaultAreaVisibilitySet(bool wasShown);
    void signal_mapInfoContributorsChanged();
    void signal_mapRepaintRequested();
    void signal_mapperSettingChanged(TMap::MapperSetting setting);

    // Map-progress seam for the libmudlet split (#8681, #9011): the map engine
    // must stay free of Qt Widgets, so it emits these pre-translated payloads for
    // the frontend (TMainConsole) to render as a QProgressDialog. Cancellation
    // returns through slot_mapProgressDialogCancelled().
    void signal_mapTransferProgressStart(const QString& title, const QString& label, const QString& cancelButtonText);
    void signal_mapJsonProgressStart(const QString& title, const QString& label, const QString& cancelButtonText, int maximum);
    void signal_mapProgressSetLabel(const QString& text);
    void signal_mapProgressSetRange(int minimum, int maximum);
    void signal_mapProgressSetValue(int value);
    void signal_mapProgressDisableCancel();
    void signal_mapProgressClose();
    // A long operation has a moment for a window showing its progress to repaint, and to take an Abort. Only a view
    // that has one connects it; nothing else should run the event loop here, as the operation is still on the stack.
    void signal_mapProgressRepaintWanted();

private:
    QString mDefaultAreaName;
    QString mUnnamedAreaName;

public:
    Q_DISABLE_COPY(TMap)
    TMap(Host*, const QString&);
    ~TMap();
    void mapClear();
    // Empties the map for deleteMap() and the Delete map button, then raises sysMapDeleted
    void deleteMap();
    void refreshMapperColours();
    // Returns the new label's id, -1 for an unknown area, or scmUnreadableImageLabel for an image that cannot be read.
    int createMapImageLabel(int area, QString filePath, float x, float y, float z, float width, float height, float zoom, bool showOnTop, bool temporary);
    static constexpr int scmUnreadableImageLabel = -2;
    // The labels stay, without the callbacks, tooltips, cursors, menus and hover pictures scripts gave them
    void dropLabelScripts();
    bool hasLabelWithMenu(const QString& menu) const;
    int createMapLabel(int area,
                       const QString& text,
                       float x,
                       float y,
                       float z,
                       QColor fg,
                       QColor bg,
                       bool showOnTop = true,
                       bool noScaling = true,
                       bool temporary = false,
                       qreal zoom = 30.0,
                       int fontSize = 50,
                       std::optional<QString> fontName = std::nullopt,
                       QColor outline = Qt::black);
    void deleteMapLabel(int area, int labelID);
    bool addRoom(int id = 0);
    bool setRoomArea(int id, int area);
    void deleteArea(int id);
    int createNewRoomID(int minimumId = 1);
    void logError(const QString&);
    bool setExit(int from, int to, int dir);
    bool setRoomCoordinates(int id, int x, int y, int z);
    // After a change to the map: also counts its revision up
    void updateArea(int areaId);
    // For when only what views read afresh on every paint changed, such as the player's room: unlike updateArea(),
    // not taken as a change to how the area looks, so a view need not remake what it keeps of it
    void updatePlayerArea(int areaId);
    // For updateMap() and a new speedwalk: what a view keeps of the area's look is remade, but the map's revision
    // stays, as the rooms and exits themselves did not change
    void refreshArea(int areaId);
    // For a whole map read in outside TMap, as XMLimport does:
    void announceMapLoaded(bool showPlayerArea);
    // Last step of a load that succeeded, once the map views have caught up, so a handler's centerview() stays put
    void raiseMapLoaded();
    void requestMapperShown();
    // For changes the Lua API makes to the map or to the mapper's settings:
    // Announced once the current event has been handled, however often a script changed the areas meanwhile
    void announceAreaListChanged();
    // For whatever selects an area by name, which may be one a still running script has just made
    void deliverAreaListChange();
    void announceAreaRenamed(const QString& oldName, const QString& newName);
    void requestPlayerAreaShown();
    void announceDefaultAreaVisibilitySet(bool wasShown);
    void announceMapInfoContributorsChanged();
    void requestMapRepaint();
    void announceMapperSettingChanged(MapperSetting setting);

    void audit();
    inline static bool smShowMapAuditErrors = false;

    QList<int> detectRoomCollisions(int id);
    void setRoom(int);
    bool findPath(int from, int to);
    bool gotoRoom(int);
    bool gotoRoom(int, int);
    bool serialize(QDataStream&, int saveVersion = 0);
    static bool listLengthFits(QDataStream&, qint64 minBytesPerElement);
    bool restore(QString location);
    static void restoreLabelFontFromUserData(TMapLabel&, int labelId, QMap<QString, QString>& userData);
    static void restoreLabelOutlineColorFromUserData(TMapLabel&, int labelId, QMap<QString, QString>& userData);
    static void restoreLabelSvgFromUserData(TMapLabel&, int labelId, QMap<QString, QString>& userData);
    bool retrieveMapFileStats(QString, QString*, int*, int*, qsizetype*, qsizetype*);
    void initGraph();
    QString connectExitStubByDirection(const int fromRoomId, const int dirType);
    QString connectExitStubByToId(const int fromRoomId, const int toRoomId);
    QString connectExitStubByDirectionAndToId(const int fromRoomId, const int dirType, const int toRoomId);
    void postMessage(QString text);

    void appendRoomErrorMsg(int, QString, bool isToSetFileViewingRecommended = false);
    void appendAreaErrorMsg(int, QString, bool isToSetFileViewingRecommended = false);
    void appendErrorMsg(QString, bool isToSetFileViewingRecommended = false);
    void appendErrorMsgWithNoLf(QString, bool isToSetFileViewingRecommended = false);

    // If the argument is true does not write out any thing if there is no data
    // to dump, intended to be used before an operation like a map load so that
    // any messages previously recorded are not associated with a "fresh" batch
    // from the operation.
    void pushErrorMessagesToFile(QString, bool isACleanup = false);

    // Downloads a map, then installs it via readXmlMapFile().
    // Protected from running twice by 'mImportRunning' flag: false where it
    // refused for that, or for an import or export running, which it says in the
    // console; otherwise signal_mapDownloadFinished() follows.
    bool downloadMap(const QString& remoteUrl = QString(), const QString& localFileName = QString());

    // like 'downloadMap' but for local files:
    bool importMap(QFile&, QString* errMsg = nullptr);

    // Used at end of downloadMap(...) OR as part of importMap(...)
    bool readXmlMapFile(QFile&, QString* errMsg = nullptr);

    // Use progress dialog for post-download operations.
    void reportStringToProgressDialog(QString);

    // Use progress dialog for post-download operations.
    void reportProgressToProgressDialog(int, int);

    // Download/import progress helpers. Use the inline progress widget in the
    // mapper when it is visible, otherwise ask the frontend for a standalone
    // progress dialog via signal_mapTransferProgressStart(). Do NOT use these
    // from the JSON export/import paths - those drive their own frontend dialog
    // through signal_mapJsonProgressStart().
    void createTransferProgress(const QString& title, const QString& label, bool cancelable);
    void updateTransferProgressLabel(const QString& text);
    void updateTransferProgressRange(int minimum, int maximum);
    void updateTransferProgressValue(int value);
    int transferProgressMaximum() const;
    bool hasActiveTransferProgress() const;
    void disableTransferProgressCancel();
    void clearTransferProgress();

    // True while a map import, export or download is on the stack. The desktop GUI pumps
    // the event loop from signal_mapProgressRepaintWanted() to keep its progress dialog alive, so anything
    // delivered from an event loop can find itself running nested inside one -
    // and destroying this map's Host from there would free the operation's own
    // "this" (#9520). Whoever would do that has to wait for this to go false.
    bool mapOperationInProgress() const { return mMapOperationDepth > 0; }
    // A map download or XML import is under way, which downloadMap() and importMap() refuse a second of
    bool importRunning() const { return mImportRunning; }
    // Ask an operation that is in progress to stop at its next opportunity, so
    // that a caller waiting on the above does not wait for a whole map. Only the
    // JSON import and export poll this; an XML import or a download runs to its
    // own end. Asking twice does nothing, which mapOperationAbortRequested()
    // also lets a caller polling in a loop see.
    void requestMapOperationAbort();
    bool mapOperationAbortRequested() const { return mMapOperationAbortRequested; }

    // Held while Lua runs from inside C++ that keeps raw TRoom/TArea pointers across the call (the
    // exit weight filter while the graph is built, map info contributors while the map is painted),
    // so the Lua functions that free rooms or areas must refuse while this is held.
    class ScriptCallbackScope
    {
    public:
        explicit ScriptCallbackScope(TMap* pMap)
        : mpMap(pMap)
        {
            ++mpMap->mScriptCallbackDepth;
        }
        ~ScriptCallbackScope() { --mpMap->mScriptCallbackDepth; }
        ScriptCallbackScope(const ScriptCallbackScope&) = delete;
        ScriptCallbackScope& operator=(const ScriptCallbackScope&) = delete;

    private:
        TMap* mpMap = nullptr;
    };
    bool scriptCallbackInProgress() const { return mScriptCallbackDepth > 0; }
    // initGraph() runs the exit weight filter, which must not start another search mid-build.
    bool graphBuildInProgress() const { return mGraphBuildInProgress; }

    // Show which rooms have which symbols:
    QHash<QString, QSet<int>> roomSymbolsHash();

    void setMmpMapLocation(const QString& location);
    QString getMmpMapLocation() const;
    // The URL downloadMap() fetches a game's MMP map location from, or an empty
    // one where that would not be a web (http or https) URL with a host
    static QUrl mmpMapUrl(const QString& location);

    // has setRoomNamesShown ever been called on this map?
    bool getRoomNamesPresent();
    // show room labels on the map?
    bool getRoomNamesShown();
    void setRoomNamesShown(bool shown);

    // The 2D map room symbol settings, shared by the preferences dialog and
    // the Lua API. Each returns whether the setting actually changed:
    QFont getSymbolFont() const { return mMapSymbolFont; }
    bool setSymbolFont(const QFont&);
    bool getOnlySymbolFontUsed() const { return mIsOnlyMapSymbolFontToBeUsed; }
    bool setOnlySymbolFontUsed(bool);
    qreal getSymbolFontFudgeFactor() const { return mMapSymbolFontFudgeFactor; }
    bool setSymbolFontFudgeFactor(qreal);
    // The range setSymbolFontFudgeFactor() accepts; also what the preferences
    // spin-box offers. Zero and below blanks every symbol (issue #10176):
    static constexpr qreal scmMinimumSymbolFontFudgeFactor = 0.50;
    static constexpr qreal scmMaximumSymbolFontFudgeFactor = 2.00;
    // The 2D zoom a new area starts at, and the smallest one a view accepts:
    static constexpr qreal scmDefaultXYZoom = 20.0;
    static constexpr qreal scmMinXYZoom = 3.0;
    // Why a script's 2D zoom can't be used, or empty when it can
    static QString zoomError(qreal zoom);
    // What an image export to the file is written as, from its suffix
    static QString exportImageFormat(const QString& filePath);
    // Why an image export of the area would be refused before it is drawn, or empty when it would not;
    // for every z level, levelExports takes each level and the file it is written to
    QString areaExportProblem(int areaId, const QString& filePath, qreal zoom, bool exportAllZLevels, QList<std::pair<int, QString>>& levelExports) const;
    // Which of the symbols in use would be drawn as the replacement character
    // if the given font were the symbol font:
    QStringList symbolsNotInFont(const QFont&);

    std::pair<bool, QString> writeJsonMapFile(const QString&);
    std::pair<bool, QString> readJsonMapFile(const QString&, const bool translatableTexts = false);
    std::pair<bool, QString> importJsonMapFile(const QString&);
    qsizetype getCurrentProgressRoomCount() const { return mProgressDialogRoomsCount; }
    bool incrementJsonProgressDialog(const bool isExportNotImport, const bool isRoomNotLabel, const int increment = 1);
    // TRoomDB calls this before it deletes an area or clears the map.
    void areasAboutToBeDeleted();
    QString getDefaultAreaName() const { return mDefaultAreaName; }
    QString getUnnamedAreaName() const { return mUnnamedAreaName; }

    QColor getColor(int id);

    static void writeJsonColor(QJsonObject&, const QColor&);
    static QColor readJsonColor(const QJsonObject&);
    void restore16ColorSet();

    // These trivial methods are to prevent casual modification to the
    // underlying flag (and by setting a breakpoint on setUnsave() we can
    // determine which bit of code is responsible for changing the flag!)
    void setUnsaved(const char*);
    // For a change no cache is made from, so nothing is rebuilt for it; a view that may show it still needs asking to repaint
    void setUnsavedKeepingRevisions(const char*);
    void resetUnsaved() { mUnsavedMap = false; }
    // Counts up on every change to the map's contents (bar setUnsavedKeepingRevisions() ones) or to the colors it is drawn in, so that a view can tell
    // whether what it worked out from them last frame still holds
    quint64 revision() const { return mRevision; }
    bool isUnsaved() const { return mUnsavedMap; }
    // Bumped by setUnsaved() and whenever the whole map is replaced, so a cache can tell it is stale.
    quint64 mapRevision() const { return mMapRevision; }
    // Bumped by updateArea(), for changes such as a room highlighted that mapRevision() misses
    quint64 appearanceRevision() const { return mAppearanceRevision; }
    // Bumped by initGraph(), as room locks and exit weights change what findPath() finds without bumping mapRevision()
    quint64 pathGraphRevision() const { return mPathGraphRevision; }
    // Call TAreaGraph::refresh() before reading it.
    TAreaGraph* areaGraph() const { return mpAreaGraph.get(); }
    void setSaveError(bool state);
    bool hasSaveError() const { return mSaveError; }
    void setDefaultAreaShown(bool);
    bool getDefaultAreaShown() { return mShowDefaultArea; }


    std::unique_ptr<TRoomDB> mpRoomDB;
    // Made by the GUI when it gives the profile a console, so null without one.
    // Non-owning: Qt parent-child system (TMap as parent) handles lifetime.
    TMapViewManager* mpViewManager = nullptr;
    QMap<int, int> mEnvColors;
    QPointer<Host> mpHost;
    QString mProfileName;

    TMapViewManager* getViewManager() { return mpViewManager; }
    // Defined in TMapViewManager.cpp, which can see that TMapViewManager is a TMapViewsFrontend.
    void setViewManager(TMapViewManager* pViewManager);
    // mpViewManager as core code drives it. Never null: with no manager, mpNullViews, or in the GUI a
    // frontend that has no views and can make none.
    TMapViewsFrontend* mapViewsFrontend() const;

    // Was a single int mRoomId but that breaks things when maps are
    // copied/shared between profiles - so now we track the profile name
    QHash<QString, int> mRoomIdHash;
    bool m2DPanMode = false;
    bool mLeftDown = false;
    bool mRightDown = false;
    QPointF m2DPanStart;
    int mTargetID = 0;
    QList<int> mPathList;
    QList<QString> mDirList;
    QList<int> mWeightList;
    QMap<int, QColor> mCustomEnvColors;
    inline static const QMap<int, QVector3D> scmUnitVectors = {{DIR_NORTH, {0, -1, 0}},
                                                               {DIR_NORTHEAST, {1, -1, 0}},
                                                               {DIR_NORTHWEST, {-1, -1, 0}},
                                                               {DIR_EAST, {1, 0, 0}},
                                                               {DIR_WEST, {-1, 0, 0}},
                                                               {DIR_SOUTH, {0, 1, 0}},
                                                               {DIR_SOUTHEAST, {1, 1, 0}},
                                                               {DIR_SOUTHWEST, {-1, 1, 0}},
                                                               {DIR_UP, {0, 0, 1}},
                                                               {DIR_DOWN, {0, 0, -1}}};

    // contains complementary directions of DIR_XXXX
    inline static const QMap<int, int> scmReverseDirections = {{DIR_NORTH, DIR_SOUTH},
                                                               {DIR_NORTHEAST, DIR_SOUTHWEST},
                                                               {DIR_NORTHWEST, DIR_SOUTHEAST},
                                                               {DIR_EAST, DIR_WEST},
                                                               {DIR_WEST, DIR_EAST},
                                                               {DIR_SOUTH, DIR_NORTH},
                                                               {DIR_SOUTHEAST, DIR_NORTHWEST},
                                                               {DIR_SOUTHWEST, DIR_NORTHEAST},
                                                               {DIR_UP, DIR_DOWN},
                                                               {DIR_DOWN, DIR_UP},
                                                               {DIR_IN, DIR_OUT},
                                                               {DIR_OUT, DIR_IN}};

#if defined(INCLUDE_3DMAPPER)
    QPointer<QOpenGLWidget> mpM;
#endif
    // Defined in dlgMapper.cpp: both need dlgMapper complete, setMapper() to see it is a TMapViewFrontend.
    dlgMapper* mapper() const;
    void setMapper(dlgMapper* pMapper);
    // mapper() as core code drives it; null when that is.
    TMapViewFrontend* mapViewFrontend() const { return mpMapViewObject.isNull() ? nullptr : mpMapViewFrontend; }
    QHash<int, int> roomidToIndex;

    // User-registered mapper context menu entries (addMapEvent()/addMapMenu());
    // session-only state, never saved with the map.
    // string list: 0 is event name, 1 is menu it is under if it is
    QMap<QString, QStringList> mUserActions;
    // unique name, List:parent name ("" if null), display name
    QMap<QString, QStringList> mUserMenus;
    // Those setMapLabelMenu() gave a label, which stay off the map's own menu, also once no label has them
    QSet<QString> mLabelMenus;
    // setMapMenuPriority() values by unique name, shared by a menu and an event of the same name; session-only
    // like the above, and kept when the entry is removed so that re-adding it puts it back in place.
    QHash<QString, int> mUserMenuPriorities;
    // Built-in context menu items hidden with hideMapMenuItem(); session-only like the above.
    QSet<QString> mHiddenMenuItems;
    static const QStringList& builtInMenuItemNames();
    bool menuItemShown(const QString& itemName) const;
    // The area of the player's room, which a map view opened on no area shows
    std::optional<int> playerAreaId() const;

    typedef boost::adjacency_list<boost::vecS, boost::vecS, boost::directedS, boost::no_property, boost::property<boost::edge_weight_t, cost>> mygraph_t;
    typedef boost::property_map<mygraph_t, boost::edge_weight_t>::type WeightMap;
    typedef mygraph_t::vertex_descriptor vertex;
    typedef mygraph_t::edge_descriptor edge_descriptor;
    mygraph_t g;
    QHash<QPair<unsigned int, unsigned int>, route> edgeHash; // For Mudlet to decode BGL edges
    std::vector<location> locations;
    // Set by initGraph() from the graph it builds, so it is only valid alongside that graph.
    heuristicScale mHeuristicScale;
    bool mMapGraphNeedsUpdate = true;
    bool mNewMove = true;
    // mNewMove as a count, so each TNullMapView follows a move once although the first to see the flag clears it
    quint64 mNewMoves = 0;

    // WARNING: Do not change this value without careful consideration - increasing
    // the default map format makes it difficult for players to share maps with
    // others who may be using older Mudlet versions.
    const int mDefaultVersion = 20;

    // Normally the same as mDefaultVersion but can be higher for development
    // builds and is the maximum version the development build can parse, it is
    // thus the maximum version of the map format that this Mudlet can
    // understand and will allow the user to load:
    /*
     * WARNING: There is new code that will be activated when this is incremented
     * above 20:
     * * The room special exits (QMap<QString, int>) and special exit locks data
     *   QSet<QString> will be stored directly in those new container elements
     *   replacing the backwards compatible combination (a QMultiMap<int, QString>)
     *   that prefixed a '1' for a locked exit or '0' for an unlocked one onto the
     *   special exit name (stored in the VALUE) in the old format.
     * It has been tested and *seems* to work. SlySven - 2020/12
     * * The 2D Map labels are now stored in each TArea instead of in the TMap
     *   this makes it easier to delete them and their area. SlySven - 2021/01
     * * The 2D Map zoom now persists for each area and that value will be stored
     *   directly into the TArea class serialization - for lower map versions it
     *   is placed into a "system.fallback_map2DZoom" value in the Area userdata.
     *   SlySven - 2023/03
     * * Version 22 adds the 'hidden' property to rooms, allowing rooms and their
     *   exits to be hidden from display in the mapper.
     */
    const int mMaxVersion = 20;

    // Ideally would be the same as mDefaultVersion but we have it lower,
    // particularly for release builds and is the minimum version allowed for
    // saving, which would perhaps be one less than mDefaultVersion to permit
    // sharing of a map with users of an older version "in the field"!
    const int mMinVersion = 17;

    // what to use when saving the map, defaults to mDefaultVersion but can be
    // overridden by control in mapper tab on profile preference dialog using
    // the limits set by mMinVersion and mMaxVersion:
    int mSaveVersion = mDefaultVersion;

    // Loaded map file format version - overwritten during a map load to the
    // value for that file:
    int mVersion = mDefaultVersion;

    QMap<QString, QString> mUserData;

    // This is the font that the map file or user *wants* to use - what actually
    // gets used may be different, and will be stored in the T2DMap class.
    QFont mMapSymbolFont = QFont(qsl("Bitstream Vera Sans Mono"), 12, QFont::Normal);
    // For 2D mapper: the symbol text is scaled to fill a rectangle based upone
    // the room symbol with this scaling factor. This may be needed because
    // different users could have differing requirement for symbol sizing
    // depending on font usage, language, symbol choice, etc. but this has not
    // (yet) made (user) adjustable:
    qreal mMapSymbolFontFudgeFactor = 1.0;
    // Disables font substitution if set:
    bool mIsOnlyMapSymbolFontToBeUsed = false;

    // location of an MMP map provided by the game
    QString mMmpMapLocation;

    // Base color(s) for the player room in the mappers:
    QColor mPlayerRoomOuterColor;
    QColor mPlayerRoomInnerColor;
    // These three are actually set to values from the Host class but initialising
    // them to the same defaults here keeps Coverity happy:
    // Mode selected - 0 is closest to original style:
    quint8 mPlayerRoomStyle = 0;
    // Percentage of the room size (actually width) for the outer diameter of
    // the circular marking, integer percentage clamped in the preferences
    // between 200 and 50 - default 120:
    quint8 mPlayerRoomOuterDiameterPercentage = 120;
    // Percentage of the outer size for the inner diameter of the circular
    // marking, integer percentage clamped in the preferences between 83 and 0,
    // with a default of 70. NOT USED FOR "Original" style marking (the 0'th
    // one):
    quint8 mPlayerRoomInnerDiameterPercentage = 70;

    MapInfoContributorManager* mMapInfoContributorManager;

public slots:
    void slot_setDownloadProgress(qint64, qint64);
    void slot_downloadCancel();
    void slot_downloadError(QNetworkReply::NetworkError);
    void slot_replyFinished(QNetworkReply*);
    // Called by the frontend when the user cancels the standalone map-progress
    // dialog it owns on our behalf.
    void slot_mapProgressDialogCancelled();


private:
    void clearRoutes();
    void resetSearchState(const std::size_t roomCount);

    // The same object as mpViewManager, set with it by setViewManager().
    TMapViewsFrontend* mpViewsFrontend = nullptr;
    // The secondary views of a profile made with no main window, else null. A child, so Qt deletes it.
    TNullMapViews* mpNullViews = nullptr;
    QPointer<dlgMapper> mpMapper;
    // The same object as mpMapper, set with it by setMapper(); read only while mpMapViewObject is set.
    TMapViewFrontend* mpMapViewFrontend = nullptr;
    // mpMapViewFrontend as a QObject, so it clears when the view goes. Not mpMapper, so a view that
    // is not a dlgMapper can stand in its place.
    QPointer<QObject> mpMapViewObject;

    // A* leaving the route in mSearchPredecessor; see the definition for why not boost::astar_search().
    bool searchGraph(const vertex start, const vertex goal);

    // Kept between searches. The first three have one entry per room; mSearchTouched lists only
    // the rooms the last search wrote, so the next resets just those. initGraph() must resync all four.
    std::vector<vertex> mSearchPredecessor;
    std::vector<cost> mSearchDistance;
    std::vector<quint8> mSearchState;
    std::vector<vertex> mSearchTouched;

    // Held for the whole of a map operation, under which the GUI pumps the event
    // loop, so that mapOperationInProgress() can tell anything re-entered from
    // that pump that this map is on the stack. Nested operations are counted, not
    // flagged: restore() reads a JSON map from within its own operation.
    class MapOperationScope
    {
    public:
        explicit MapOperationScope(TMap* pMap)
        : mpMap(pMap)
        {
            if (!mpMap->mMapOperationDepth) {
                mpMap->mMapOperationAbortRequested = false;
            }
            ++mpMap->mMapOperationDepth;
        }
        // A load replaces rooms and user data without going through setUnsaved().
        ~MapOperationScope()
        {
            --mpMap->mMapOperationDepth;
            ++mpMap->mMapRevision;
        }
        MapOperationScope(const MapOperationScope&) = delete;
        MapOperationScope& operator=(const MapOperationScope&) = delete;

    private:
        TMap* mpMap = nullptr;
    };

    int mMapOperationDepth = 0;
    // requestMapOperationAbort() is asked again on every retry of a deferred
    // profile close, and asking twice would abort a network reply twice over.
    bool mMapOperationAbortRequested = false;
    int mScriptCallbackDepth = 0;
    bool mGraphBuildInProgress = false;
    quint64 mMapRevision = 0;
    quint64 mAppearanceRevision = 0;
    quint64 mPathGraphRevision = 0;
    // Per map, not per process, or one profile's pending update swallows another's
    std::optional<int> mPendingAreaId;
    std::unique_ptr<TAreaGraph> mpAreaGraph;

    void addDirectionalRoute(std::vector<std::pair<int, route>>& bestRoutes,
                             const QMap<QString, int>& exitWeights,
                             bool recheckTargetLocks,
                             unsigned int source,
                             TRoom* pSourceR,
                             int target,
                             quint8 direction,
                             const QString& exitKey);
    const QString createFileHeaderLine(QString, QChar);
    void warnIfMapProgressUnwired(const char* context, bool transferPath);
    void writeJsonUserData(QJsonObject&) const;
    static QMap<QString, QString> readJsonUserData(const QJsonObject&);
    bool validatePotentialMapFile(QFile&, QDataStream&);
    void flushSymbolCaches();

    QStringList mStoredMessages;

    // Key is room number (where renumbered is the original one), Value is the errors, appended as they are found
    QMap<int, QList<QString>> mMapAuditRoomErrors;

    // As for the Room ones but with key as the area number
    QMap<int, QList<QString>> mMapAuditAreaErrors;

    // For the whole map
    QList<QString> mMapAuditErrors;

    // Are things so bad the user needs to check the log (ignored if messages ARE already sent to screen)
    bool mIsFileViewingRecommended = false;

    // Moved and revised from dlgMapper:
    QNetworkAccessManager* mpNetworkAccessManager = nullptr;

    QNetworkReply* mpNetworkReply = nullptr;
    QString mLocalMapFileName;
    int mExpectedFileSize = 0;
    bool mImportRunning = false;
    // Why the download running failed, as slot_downloadError() or
    // slot_downloadCancel() said, for signal_mapDownloadFinished()
    QString mDownloadFailure;

    // Engine-side mirror of the frontend-owned dialog, which the engine can't
    // read back. mMapProgressStandalone also serves as the "import/export already
    // running" guard (see writeJsonMapFile()/readJsonMapFile()).
    bool mMapProgressStandalone = false;
    bool mMapProgressIsTransfer = false;
    bool mMapProgressCancelRequested = false;
    int mMapProgressStandaloneMaximum = 0;
    bool mJsonExportInProgress = false;
    bool mJsonExportLostAnArea = false;
    // Using during updates of text in progress dialog partially from other
    // classes:
    qsizetype mProgressDialogAreasTotal = 0;
    qsizetype mProgressDialogAreasCount = 0;
    qsizetype mProgressDialogRoomsTotal = 0;
    qsizetype mProgressDialogRoomsCount = 0;
    qsizetype mProgressDialogLabelsTotal = 0;
    qsizetype mProgressDialogLabelsCount = 0;
    // When incrementJsonProgressDialog() last showed the counts; invalid until it first does:
    QElapsedTimer mJsonProgressShown;

    // Used to flag whether the map auto-save needs to be done after the next interval:
    bool mUnsavedMap = false;
    bool mAreaListChangePending = false;
    quint64 mRevision = 0;
    // Used to indicate that the last map save attempt failed:
    bool mSaveError = false;
    // Used to hide the default area from casual viewing for those MUDs that
    // want to script a "fog-of-war" system by hiding rooms in the -1 area:
    bool mShowDefaultArea = true;
};

#endif // MUDLET_TMAP_H

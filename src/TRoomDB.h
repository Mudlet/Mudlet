#ifndef MUDLET_TROOMDB_H
#define MUDLET_TROOMDB_H

/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2015-2016, 2022 by Stephen Lyons                        *
 *                                               - slysven@virginmedia.com *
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


#include <QHash>
#include <QList>
#include <QMap>
#include <QString>

#include <optional>
#include <tuple>

#include "utils.h"

class TArea;
class TMap;
class TRoom;

// well-known userData tags
extern const QString ROOM_UI_SHOWNAME;
extern const QString ROOM_UI_NAMEPOS;
extern const QString ROOM_UI_NAMEFONT;  // global only
extern const QString ROOM_UI_NAMESIZE;  // TODO
extern const QString ROOM_UI_NAMECOLOR;
extern const QString ROOM_UI_BORDERCOLOR;
extern const QString ROOM_UI_BORDERTHICKNESS;

class TRoomDB
{
    Q_DECLARE_TR_FUNCTIONS(TRoomDB) // Needed so we can use tr() even though TRoomDB is NOT derived from QObject

public:
    explicit TRoomDB(TMap*);
    ~TRoomDB();

    TRoom* getRoom(int id);
    TArea* getArea(int id);
    bool addRoom(int id);
    int size() const { return rooms.size(); }
    bool isEmpty() const { return rooms.isEmpty(); }
    bool removeRoom(int);
    void removeRoom(QSet<int>&);
    bool removeArea(int id);
    bool removeArea(const QString& name);
    void removeArea(TArea*);
    bool addArea(int id);
    int addArea(QString name);
    bool addArea(int id, QString name);
    bool addArea(TArea*, const int, const QString&);
    bool setAreaName(int areaID, QString name);

    enum class AreaParentResult { Changed, Unchanged, NoSuchArea, NoSuchParent, OwnParent, ParentInside, DefaultAreaAsParent, DefaultAreaNested };
    // Nests an area in another, or puts it back at the top level for std::nullopt; raises sysAreaParentChanged
    // on a change. Either area may so far have only a name
    AreaParentResult setAreaParent(int areaId, std::optional<int> parentId);
    // std::nullopt at the top level, and for a parent that no longer exists
    std::optional<int> getAreaParent(int areaId) const;
    // Sorted by ID; with recursive, each child is followed by its own subtree. std::nullopt lists the top level
    QList<int> getAreaChildren(std::optional<int> areaId, bool recursive) const;

    // How much of an area is mapped: its rooms, and the exits in it known to exist but not mapped yet (exit stubs)
    struct AreaExploration
    {
        int rooms = 0;
        int openExits = 0;
        // Sorted by ID
        QList<int> roomsWithOpenExits;
    };
    // std::nullopt for an area that does not exist or so far only has a name
    std::optional<AreaExploration> areaExploration(int areaId);
    struct AreaPassage
    {
        int from = 0;
        int to = 0;
        QString exit;
        bool operator<(const AreaPassage& other) const { return std::tie(from, exit, to) < std::tie(other.from, other.exit, other.to); }
    };
    // A one-way link has only one of the two; both sorted
    struct AreaNeighbour
    {
        QList<AreaPassage> exits;
        QList<AreaPassage> entrances;
    };
    // Each area this one has an exit to or an entrance from, by its ID; std::nullopt as for areaExploration()
    std::optional<QMap<int, AreaNeighbour>> areaConnections(int areaId);

    const QList<TRoom*> getRoomPtrList() const;
    const QList<TArea*> getAreaPtrList() const;
    const QHash<int, TRoom*>& getRoomMap() const { return rooms; }
    const QMap<int, TArea*>& getAreaMap() const { return areas; }
    QList<int> getRoomIDList();
    // 0 when every ID from minimumId upwards is taken
    int lowestFreeRoomId(int minimumId);
    bool hasRoom(int id) const { return rooms.contains(id); }
    QList<int> getAreaIDList();
    const QMap<int, QString>& getAreaNamesMap() const { return areaNamesMap; }
    // Whether an area is already using this name, without areaNamesMap.values()'s
    // full copy of every area name just to scan it once.
    bool hasAreaName(const QString& name) const;
    QString unusedUnnamedAreaName() const;
    // Gives the children of an area about to go to that area's own parent; returns them, sorted by ID
    QList<int> reparentChildrenOf(int areaId);
    // Sets isZone from whether any area is nested in this one; nothing for an area that so far only has a name
    void updateIsZone(int areaId);
    // After a whole map is read in: isZone follows from the zoneAreaRefs, so it is worked out rather than trusted
    void updateAllIsZone();
    // After a whole map is read in, before updateAllIsZone(): clears a parent that is not in the map or is the area
    // itself, and cuts a loop of parents
    void repairAreaParents();
    void updateEntranceMap(TRoom*, bool isMapLoading = false);
    void updateEntranceMap(int);
    const QMultiHash<int, int>& getEntranceHash() const { return entranceMap; }
    void deleteValuesFromEntranceMap(int);
    void deleteValuesFromEntranceMap(QSet<int>&);
    void reserveEntrances(qsizetype roomCount);

    void buildAreas();
    void clearMapDB();
    // Bumped on every clear; a database that replaces another starts one past that one's. Holders of room/area/label ids that
    // can outlive either (e.g. a dialog open across loadMap()) compare it to detect stale ids, since the next map reuses them.
    unsigned int mapGeneration() const { return mMapGeneration; }
    // For one that replaces another, so that the ids held from that one read as stale here too
    void continueGenerationOf(const TRoomDB& previous) { mMapGeneration = previous.mMapGeneration + 1; }
    // Bumped whenever the entrance map is refreshed, which every exit change of a room in an area does.
    quint64 exitsRevision() const { return mExitsRevision; }
    void auditRooms(QHash<int, int>&, QHash<int, int>&);
    bool addRoom(int id, TRoom* pR, bool isMapLoading = false);
    int getAreaID(TArea* pA);
    void restoreAreaMap(QDataStream&);
    void restoreSingleArea(int, TArea*);
    bool restoreSingleRoom(int, TRoom*);
    qreal get2DMapZoom(const int areaId) const;
    bool set2DMapZoom(const int areaId, const qreal zoom) const;

    // This is for muds that provide hashes to rooms instead of IDs.
    // If it exists, we delete the info when deleting a room.
    // But we rely on the user to add the data, don't do any checking,
    // and it isn't audited.
    // It should be a QHash, but changing it would break loading from files
    // saved under the old version.
    QMap<QString, int> hashToRoomID;
    QMap<int, QString> roomIDToHash;
    // Gives the room this hash, taking it from any other room that had it; an empty hash clears the room's. Returns
    // whether anything changed.
    bool setRoomHash(const int roomId, const QString& hash);


private:
    TRoomDB() = default;

    int createNewAreaID();
    void roomIdFreed(int id);
    bool forgetLocationsInRooms(const QSet<int>& ids);
    void deleteDisplacedArea(int, TArea*);
    bool __removeRoom(int id);
    void setAreaRooms(int, const QSet<int>&); // Used by XMLImport to fix rooms data after import
    // Appends areaId and everything nested in it to subtree, skipping areas already in listed
    static void appendAreaSubtree(int areaId, const QHash<int, QList<int>>& childrenOf, QList<int>& subtree, QSet<int>& listed);
    // After an area is gone: its parent may have lost its last child, and each of its children moved up a level
    void afterAreaRemoved(int areaId, std::optional<int> parentId, const QList<int>& movedChildren);
    // Static, as a handler may delete the database that raised it
    static void raiseAreaParentChanged(TMap*, int areaId, std::optional<int> oldParentId, std::optional<int> newParentId);

    QHash<int, TRoom*> rooms;
    QMultiHash<int, int> entranceMap; // key is exit target, value is exit source
    // Mirrors entranceMap with key and value swapped (key is exit source, value
    // is exit target), kept in lockstep at every entranceMap mutation. Lets
    // deleteValuesFromEntranceMap() find the handful of entries a room
    // contributed directly, rather than scanning every entry in entranceMap to
    // find them - though each entranceMap.remove(target, value) still walks
    // that target's own chain, so the real bound is this room's own exits plus
    // the entries under each of their targets, not O(1) per exit. Still far
    // cheaper than the O(exits in the whole map) scan this replaced.
    QMultiHash<int, int> entranceMapBySource;
    QMap<int, TArea*> areas;
    QMap<int, QString> areaNamesMap;
    // Where createNewAreaID() resumes searching from, so repeated area
    // creation does not rescan every already-taken ID from 1 every time. Only
    // advances while this map is loaded (clearMapDB() resets it to 1), so an
    // ID freed by removing an area is not reused within that load - see
    // createNewAreaID()'s definition for why that trade is intentional, and
    // for the explicit-ID paths that bypass this hint entirely.
    int mNextAreaIdHint = 1;
    // Every room ID below this is in use; lowered whenever a room ID is freed
    int mLowestFreeRoomIdHint = 1;
    TMap* mpMap;
    QSet<int>* mpTempRoomDeletionSet{nullptr}; // Used during bulk room deletion
    // While removeArea() deletes the area's rooms, whose exits from other areas then go rather than becoming stubs
    bool mRemovingArea = false;
    // Flag to prevent expensive individual cleanup during bulk destruction
    bool mBulkDeletionMode = false;
    unsigned int mMapGeneration = 0;
    quint64 mExitsRevision = 0;

    friend class TRoom;
    friend class TArea;
    friend class XMLexport;
    friend class XMLimport;
};

// helpers to get/set bools from userdata, required for storing some bool
// values there instead of upticking the map format
bool getUserDataBool(const QMap<QString, QString>& userData, const QString& key, bool defaultValue = false);

// this needs to be inlined due to a compiler and/or Qt bug.
static inline void setUserDataBool(QMap<QString, QString>& userData, const QString& key, bool value)
{
    if (value) {
        userData[key] = qsl("1");
    } else {
        userData[key] = qsl("0");
    }
}

#endif // MUDLET_TROOMDB_H

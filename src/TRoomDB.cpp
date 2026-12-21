/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2014-2019, 2023 by Stephen Lyons - slysven1@pm.me       *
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

#include "TRoomDB.h"

#include "Host.h"
#include "TArea.h"
#include "TAreaGraph.h"
#include "TEvent.h"
#include "TMap.h"
#include "TMapOverlays.h"

#include <QDataStream>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QVarLengthArray>

#include <algorithm>
#include <limits>

const QString ROOM_UI_SHOWNAME = qsl("room.ui_showName");
const QString ROOM_UI_NAMEPOS = qsl("room.ui_nameOffset");
const QString ROOM_UI_NAMEFONT = qsl("room.ui_nameFont");
const QString ROOM_UI_NAMESIZE = qsl("room.ui_nameSize");
const QString ROOM_UI_NAMECOLOR = qsl("room.ui_nameColor");
const QString ROOM_UI_BORDERCOLOR = qsl("room.ui_borderColor");
const QString ROOM_UI_BORDERTHICKNESS = qsl("room.ui_borderThickness");

TRoomDB::TRoomDB(TMap* pMap)
: mpMap(pMap)
{
    // Ensure the default area is created, the area/areaName items that get
    // created here will get blown away when a map is loaded but that is expected...
    addArea(-1, mpMap->getDefaultAreaName());
}

TRoomDB::~TRoomDB()
{
    mBulkDeletionMode = true;

    // Get all pointers before clearing containers to prevent lookup issues
    QList<TRoom*> const roomList = getRoomPtrList();
    QList<TArea*> const areaList = getAreaPtrList();

    // Clear all containers first - this prevents individual destructors
    // from trying to remove themselves from the containers (O(n²) behavior)
    rooms.clear();
    areas.clear();
    entranceMap.clear();
    entranceMapBySource.clear();
    areaNamesMap.clear();
    hashToRoomID.clear();
    roomIDToHash.clear();

    // Now delete all objects - their destructors will see mBulkDeletionMode=true
    // and skip the expensive cleanup operations
    for (auto room : roomList) {
        delete room;
    }
    for (auto area : areaList) {
        delete area;
    }
}

TRoom* TRoomDB::getRoom(int id)
{
    if (id < 0) {
        return nullptr;
    }
    const auto i = rooms.constFind(id);
    if (i != rooms.constEnd() && i.key() == id) {
        return i.value();
    }
    return nullptr;
}

bool TRoomDB::addRoom(int id)
{
    if (!rooms.contains(id) && id > 0) {
        rooms[id] = new TRoom(this);
        rooms[id]->setId(id);
        // there is no point in updating the entranceMap here, as the room has no exit information
        return true;
    }
    if (id <= 0) {
        mpMap->logError(tr("Room not created. RoomID %1 is not allowed as room numbers must be greater than zero!").arg(QString::number(id)));
    }
    return false;
}

bool TRoomDB::addRoom(int id, TRoom* pR, bool isMapLoading)
{
    if (!rooms.contains(id) && id > 0 && pR) {
        rooms[id] = pR;
        pR->setId(id);
        updateEntranceMap(pR, isMapLoading);
        return true;
    }
    if (rooms.contains(id)) {
        qWarning() << "TRoomDB::addRoom() - Room" << id << "already exists";
    }
    if (id <= 0) {
        qWarning() << "TRoomDB::addRoom() - Invalid room id:" << id;
    }
    if (!pR) {
        qWarning() << "TRoomDB::addRoom() - Null room pointer for id:" << id;
    }
    return false;
}

void TRoomDB::deleteValuesFromEntranceMap(int value)
{
    // entranceMapBySource.values(value) is exactly the set of targets `value`
    // was filed under in entranceMap, so each can be removed directly instead
    // of scanning entranceMap for entries whose value happens to match.
    const QList<int> targets = entranceMapBySource.values(value);
    for (const int target : targets) {
        entranceMap.remove(target, value);
    }
    entranceMapBySource.remove(value);
}

void TRoomDB::deleteValuesFromEntranceMap(QSet<int>& valueSet)
{
    for (const int value : valueSet) {
        const QList<int> targets = entranceMapBySource.values(value);
        for (const int target : targets) {
            entranceMap.remove(target, value);
        }
        entranceMapBySource.remove(value);
    }
}

// QMultiHash::reserve() counts keys, and each map holds about one per room
void TRoomDB::reserveEntrances(const qsizetype roomCount)
{
    entranceMap.reserve(roomCount);
    entranceMapBySource.reserve(roomCount);
}

void TRoomDB::updateEntranceMap(int id)
{
    TRoom* pR = getRoom(id);
    updateEntranceMap(pR);
}

void TRoomDB::updateEntranceMap(TRoom* pR, bool isMapLoading)
{
    ++mExitsRevision;
    static const bool showDebug = false; // Enable this at runtime (set a breakpoint on it) for debugging!

    // entranceMap maps the room to rooms it has a viable exit to. So if room b and c both have
    // an exit to room a, upon deleting room a we want a map that allows us to find
    // room b and c efficiently.
    // So we create a mapping like: {room_a: room_b, room_a: room_c}. This allows us to delete
    // rooms and know which other rooms are impacted by this change in a single lookup.
    if (pR) {
        const int id = pR->getId();
        QString values;
        // to update this we need to iterate the entire entranceMap and remove invalid
        // connections. I'm not sure if this is efficient for every update, and given
        // that we check for rooms existence when the map is used, we'll deal with
        // possible spurious exits for now.
        // entranceMap.remove(id); // <== not what is wanted
        // We need to remove all values == id NOT keys == id, so try and do that
        // now. SlySven

        if (!isMapLoading) {
            deleteValuesFromEntranceMap(id); // When LOADING a map, will never need to do this
        }
        // This room has no entries left at this point, so only its own exits can
        // repeat one - a room can have more than one exit to the same room:
        QVarLengthArray<int, 16> filedTargets;
        const auto addEntrance = [&](const int toExit) {
            if (showDebug) {
                values.append(qsl("%1,").arg(toExit));
            }
            if (std::find(filedTargets.cbegin(), filedTargets.cend(), toExit) != filedTargets.cend()) {
                return;
            }
            filedTargets.append(toExit);
            entranceMap.insert(toExit, id);
            entranceMapBySource.insert(id, toExit);
        };
        for (int direction = DIR_NORTH; direction <= DIR_OUT; ++direction) {
            if (const int toExit = pR->getExit(direction); toExit != -1) {
                addEntrance(toExit);
            }
        }
        for (const int toExit : pR->getSpecialExits()) {
            addEntrance(toExit);
        }
        if (showDebug) {
            if (!values.isEmpty()) {
                values.chop(1);
            }
            if (values.isEmpty()) {
                qDebug() << "TRoomDB::updateEntranceMap(TRoom * pR) called for room with id:" << id << ", it is not an Entrance for any Rooms.";
            } else {
                qDebug() << "TRoomDB::updateEntranceMap(TRoom * pR) called for room with id:" << id << ", it is an Entrance for Room(s):" << values << ".";
            }
        }
    }
}

// this is call by TRoom destructor only
bool TRoomDB::__removeRoom(int id)
{
    TRoom* pR = getRoom(id);
    // This will FAIL during map deletion as TRoomDB::rooms has already been
    // zapped, so can use to skip everything...
    if (pR) {
        const bool isBulkDelete = mpTempRoomDeletionSet && mpTempRoomDeletionSet->size() > 1;

        // FIXME: make a proper exit controller so we don't need to do all these if statements
        // Remove the links from the rooms entering this room. entranceMap.values(id)
        // only walks this key's own bucket, not the whole map, so this list is cheap
        // regardless of overall map size - unlike the QMultiHash-wide deep copy this
        // used to take, which made every single-room deletion cost O(every exit on the
        // map). The list also holds its own values rather than referencing entranceMap,
        // so removeAllSpecialExitsToRoom() below - which calls updateEntranceMap() on
        // the entering room - is free to mutate the live entranceMap, including
        // removing the very (id, enteringRoomId) pair this loop is currently on,
        // without disturbing the iteration - see "Implicit sharing iterator problem"
        // in "Container Class | Qt 5.x Core" for why an iterator into entranceMap
        // itself could not have tolerated that.
        const QList<int> enteringRoomIds = entranceMap.values(id);
        // mapDeletedRoomExitsAsStubs: an exit that led here still leads somewhere, just not to this room
        // Not for a whole area going, often to be built again or imported anew: stubs would only clutter the areas around
        const bool exitsBecomeStubs = mpMap->mpHost && mpMap->mpHost->mMapperDeletedRoomExitsAsStubs && !mRemovingArea;
        for (const int enteringRoomId : enteringRoomIds) {
            if (enteringRoomId == id || (isBulkDelete && mpTempRoomDeletionSet->contains(enteringRoomId))) {
                continue; // Bypass rooms we know are also to be deleted
            }
            TRoom* r = getRoom(enteringRoomId);
            if (r) {
                // Made a stub before its extras go: removeExitExtras() keeps a door and a lock only on a stub
                const auto dropExitExtras = [r, exitsBecomeStubs](const int direction) {
                    if (exitsBecomeStubs) {
                        r->setExitStub(direction, true);
                    }
                    r->removeExitExtras(direction);
                };
                if (r->getNorth() == id) {
                    r->setNorth(-1);
                    dropExitExtras(DIR_NORTH);
                }
                if (r->getNortheast() == id) {
                    r->setNortheast(-1);
                    dropExitExtras(DIR_NORTHEAST);
                }
                if (r->getNorthwest() == id) {
                    r->setNorthwest(-1);
                    dropExitExtras(DIR_NORTHWEST);
                }
                if (r->getEast() == id) {
                    r->setEast(-1);
                    dropExitExtras(DIR_EAST);
                }
                if (r->getWest() == id) {
                    r->setWest(-1);
                    dropExitExtras(DIR_WEST);
                }
                if (r->getSouth() == id) {
                    r->setSouth(-1);
                    dropExitExtras(DIR_SOUTH);
                }
                if (r->getSoutheast() == id) {
                    r->setSoutheast(-1);
                    dropExitExtras(DIR_SOUTHEAST);
                }
                if (r->getSouthwest() == id) {
                    r->setSouthwest(-1);
                    dropExitExtras(DIR_SOUTHWEST);
                }
                if (r->getUp() == id) {
                    r->setUp(-1);
                    dropExitExtras(DIR_UP);
                }
                if (r->getDown() == id) {
                    r->setDown(-1);
                    dropExitExtras(DIR_DOWN);
                }
                if (r->getIn() == id) {
                    r->setIn(-1);
                    dropExitExtras(DIR_IN);
                }
                if (r->getOut() == id) {
                    r->setOut(-1);
                    dropExitExtras(DIR_OUT);
                }
                r->removeAllSpecialExitsToRoom(id);
                // The plain setters above do not touch the area exit records,
                // which still name the room that is going away:
                if (TArea* pEnteringRoomArea = getArea(r->getArea())) {
                    pEnteringRoomArea->determineAreaExitsOfRoom(r->getId());
                }
            }
        }
        const int areaID = pR->getArea();
        TArea* pA = getArea(areaID);
        if (pA) {
            // removeRoom needs the TRoom to be present in the DB so it can look
            // up coordinates for index maintenance; call it before removing the
            // room from the rooms hash.
            pA->removeRoom(id);
        }
        rooms.remove(id);
        roomIdFreed(id);
        if (roomIDToHash.contains(id)) {
            const QString hash = roomIDToHash[id];
            roomIDToHash.remove(id);
            hashToRoomID.remove(hash);
        }
        if ((!mpTempRoomDeletionSet) || mpTempRoomDeletionSet->size() == 1) { // if NOT deleting multiple rooms
            // Entries under key id name the rooms that had an exit into id (its
            // sources); entranceMapBySource needs those removed too, so read
            // them out before the key removal below drops them from entranceMap.
            const QList<int> sourcesIntoRoom = entranceMap.values(id);
            entranceMap.remove(id); // Only removes matching keys
            for (const int source : sourcesIntoRoom) {
                entranceMapBySource.remove(source, id);
            }
            deleteValuesFromEntranceMap(id); // Needed to remove matching values
        }
        emit mpMap->signal_roomDeleted(id);
        // Because we clear the graph in initGraph which will be called
        // if mMapGraphNeedsUpdate is true -- we don't need to
        // remove the vertex using clear_vertex and remove_vertex here
        mpMap->mMapGraphNeedsUpdate = true;
        return true;
    }
    return false;
}

bool TRoomDB::removeRoom(int id)
{
    if (rooms.contains(id) && id > 0) {
        if (forgetLocationsInRooms({id})) {
            mpMap->updateArea(-1);
        }
        TRoom* pR = getRoom(id);
        if (pR) {
            delete pR;
        }
        return true;
    }
    return false;
}

// A player or speedwalk target left on a deleted room ID would follow whichever room reuses it.
// Returns whether this profile's player was in one of them; the caller announces the change.
bool TRoomDB::forgetLocationsInRooms(const QSet<int>& ids)
{
    const bool playerRoomDeleted = ids.contains(mpMap->mRoomIdHash.value(mpMap->mProfileName));
    for (int& playerRoomId : mpMap->mRoomIdHash) {
        if (ids.contains(playerRoomId)) {
            playerRoomId = 0;
        }
    }
    if (ids.contains(mpMap->mTargetID)) {
        mpMap->mTargetID = 0;
    }
    return playerRoomDeleted;
}

void TRoomDB::removeRoom(QSet<int>& ids)
{
    QElapsedTimer timer;
    timer.start();
    QSet<int> deletedRoomIds;
    mpTempRoomDeletionSet = &ids; // Will activate "bulk room deletion" code
                                  // When used by TLuaInterpreter::deleteArea()
                                  // via removeArea(int) the list of rooms to
                                  // delete - as supplied by the reference
                                  // type argument IS NOT CONSTANT - it is
                                  // ALTERED by TArea::removeRoom( int room )
                                  // for each room that is removed
    quint64 const roomcount = mpTempRoomDeletionSet->size();
    // Not taken from the front of the set each time: a QHash does not shrink as it
    // is emptied, so finding its first entry walks ever more empty buckets
    const QList<int> roomIdsToDelete = mpTempRoomDeletionSet->values();
    for (const int deleteRoomId : roomIdsToDelete) {
        TRoom* pR = getRoom(deleteRoomId);
        if (pR) {
            deletedRoomIds.insert(deleteRoomId);
            delete pR;
        }
        mpTempRoomDeletionSet->remove(deleteRoomId);
    }
    for (auto deleteRoomId : deletedRoomIds) {
        // As in __removeRoom(): capture the sources filed under this key before
        // the key removal drops them from entranceMap, so entranceMapBySource
        // can be kept in step.
        const QList<int> sourcesIntoRoom = entranceMap.values(deleteRoomId);
        entranceMap.remove(deleteRoomId); // This has been deferred from __removeRoom()
        for (const int source : sourcesIntoRoom) {
            entranceMapBySource.remove(source, deleteRoomId);
        }
    }
    deleteValuesFromEntranceMap(deletedRoomIds);
    forgetLocationsInRooms(deletedRoomIds);
    mpTempRoomDeletionSet->clear();
    mpTempRoomDeletionSet = nullptr;
    qDebug() << "TRoomDB::removeRoom(QList<int>) run time for" << roomcount << "rooms:" << timer.nsecsElapsed() * 1.0e-9 << "sec.";
}

bool TRoomDB::removeArea(int id)
{
    // Not handed on to a later area given its id
    if (mpMap->mapOverlays()) {
        mpMap->mapOverlays()->clear(id);
    }
    if (TArea* pA = areas.value(id)) {
        const std::optional<int> parentId = getAreaParent(id);
        const QList<int> movedChildren = reparentChildrenOf(id);
        mpMap->areasAboutToBeDeleted();
        mpMap->areaGraph()->forgetArea(id);
        if (!rooms.isEmpty()) {
            // During map deletion rooms will already
            // have been cleared so this would not
            // be wanted to be done in that case.
            const QScopedValueRollback removingArea(mRemovingArea, true);
            removeRoom(pA->rooms);
        }
        // During map deletion areaNamesMap will
        // already have been cleared !!!
        areaNamesMap.remove(id);
        // This means areas.clear() is not needed during map
        // deletion
        areas.remove(id);
        // Prevent TArea::~TArea() from re-entrantly calling removeArea(this),
        // mirroring the pattern in TRoom::~TRoom()
        pA->mpRoomDB = nullptr;
        delete pA;

        mpMap->mMapGraphNeedsUpdate = true;
        afterAreaRemoved(id, parentId, movedChildren);
        return true;
    }
    if (areaNamesMap.contains(id)) {
        // Handle corner case where the area name was created but not used
        const QList<int> movedChildren = reparentChildrenOf(id);
        areaNamesMap.remove(id);
        mpMap->areaGraph()->forgetArea(id);
        afterAreaRemoved(id, std::nullopt, movedChildren);
        return true;
    }
    return false;
}

bool TRoomDB::removeArea(const QString& name)
{
    if (hasAreaName(name)) {
        return removeArea(areaNamesMap.key(name)); // i.e. call the removeArea(int) method
    }
    return false;
}

void TRoomDB::removeArea(TArea* pA)
{
    if (!pA) {
        qWarning() << "TRoomDB::removeArea(TArea *) Warning - attempt to remove an area with a NULL TArea pointer!";
        return;
    }

    const int areaId = areas.key(pA, 0);
    if (areaId == areas.key(pA, -1)) {
        // By testing twice with different default keys to return if value NOT
        // found, we can be certain we have an actual valid value
        removeArea(areaId);
    } else {
        qWarning() << "TRoomDB::removeArea(TArea *) Warning - attempt to remove an area NOT in TRoomDB::areas!";
    }
}

int TRoomDB::getAreaID(TArea* pA)
{
    return areas.key(pA);
}

void TRoomDB::buildAreas()
{
    QElapsedTimer timer;
    timer.start();
    QHashIterator<int, TRoom*> it(rooms);
    while (it.hasNext()) {
        it.next();
        const int id = it.key();
        TRoom* pR = getRoom(id);
        if (!pR) {
            continue;
        }
        TArea* pA = getArea(pR->getArea());
        if (!pA) {
            areas[pR->getArea()] = new TArea(mpMap, this);
        }
    }

    // if the area has been created without any rooms add the area ID
    QMapIterator<int, QString> it2(areaNamesMap);
    while (it2.hasNext()) {
        it2.next();
        const int id = it2.key();
        if (!areas.contains(id)) {
            areas[id] = new TArea(mpMap, this);
        }
    }
    qDebug() << "TRoomDB::buildAreas() run time:" << timer.nsecsElapsed() * 1.0e-9 << "sec.";
}


const QList<TRoom*> TRoomDB::getRoomPtrList() const
{
    return rooms.values();
}

QList<int> TRoomDB::getRoomIDList()
{
    return rooms.keys();
}

TArea* TRoomDB::getArea(int id)
{
    //area id of -1 is a room in the "void", 0 is a failure
    if (id > 0 || id == -1) {
        return areas.value(id, nullptr);
    }
    return nullptr;
}

bool TRoomDB::setAreaName(int areaID, QString name)
{
    if (areaID < 1) {
        qWarning() << "TRoomDB::setAreaName((int)areaID, (QString)name): WARNING: Suspect area id:" << areaID << "supplied.";
        return false;
    }
    if (name.isEmpty()) {
        qWarning() << "TRoomDB::setAreaName((int)areaID, (QString)name): WARNING: Empty name supplied.";
        return false;
    }
    if (areaNamesMap.values().count(name) > 0) {
        // That name is already IN the areaNamesMap
        if (areaNamesMap.value(areaID) == name) {
            // The trivial case, the given areaID already IS that name
            return true;
        }
        qWarning() << "TRoomDB::setAreaName((int)areaID, (QString)name): WARNING: Duplicate name supplied" << name << "- that is not permitted any longer!";
        return false;
    }
    areaNamesMap[areaID] = name;
    // This creates a NEW area name with given areaID if the ID was not
    // previously used - but the TArea only gets created if the user manually
    // creates it with TLuaInterpreter::addArea(areaId), OR moves a room to the
    // area with either a Lua command or GUI action.
    return true;
}

bool TRoomDB::addArea(int id)
{
    if (!areas.contains(id)) {
        areas[id] = new TArea(mpMap, this);
        if (!areaNamesMap.contains(id)) {
            // Must provide a name for this new area
            areaNamesMap.insert(id, unusedUnnamedAreaName());
        }
        return true;
    }
    mpMap->logError(tr("Area not added. An area with AreaID %1 already exists!").arg(QString::number(id)));
    return false;
}

QString TRoomDB::unusedUnnamedAreaName() const
{
    QString newAreaName = mpMap->getUnnamedAreaName();
    if (hasAreaName(newAreaName)) {
        // We already have an "unnamed area"
        uint deduplicateSuffix = 0;
        do {
            newAreaName = qsl("%1_%2").arg(mpMap->getUnnamedAreaName()).arg(++deduplicateSuffix, 3, 10, QLatin1Char('0'));
        } while (hasAreaName(newAreaName));
    }
    return newAreaName;
}

std::optional<int> TRoomDB::getAreaParent(const int areaId) const
{
    const TArea* pA = areas.value(areaId);
    if (!pA || pA->zoneAreaRef < 1 || !areaNamesMap.contains(pA->zoneAreaRef)) {
        return std::nullopt;
    }
    return pA->zoneAreaRef;
}

TRoomDB::AreaParentResult TRoomDB::setAreaParent(const int areaId, const std::optional<int> parentId)
{
    if (!areaNamesMap.contains(areaId)) {
        return AreaParentResult::NoSuchArea;
    }
    if (parentId.has_value()) {
        if (areaId < 1) {
            // It holds the rooms of no area, and belongs under none either
            return AreaParentResult::DefaultAreaNested;
        }
        if (!areaNamesMap.contains(*parentId)) {
            return AreaParentResult::NoSuchParent;
        }
        if (*parentId < 1) {
            // zoneAreaRef keeps 0 for the top level, and nothing nests in the default area
            return AreaParentResult::DefaultAreaAsParent;
        }
        if (*parentId == areaId) {
            return AreaParentResult::OwnParent;
        }
        // Up from the new parent: meeting the area on the way means the parent is inside it. The seen set ends a
        // loop a hand-edited map file might hold
        QSet<int> seen;
        for (std::optional<int> ancestor = parentId; ancestor.has_value() && !seen.contains(*ancestor); ancestor = getAreaParent(*ancestor)) {
            if (*ancestor == areaId) {
                return AreaParentResult::ParentInside;
            }
            seen.insert(*ancestor);
        }
    }

    const std::optional<int> oldParentId = getAreaParent(areaId);
    if (oldParentId == parentId) {
        return AreaParentResult::Unchanged;
    }
    // An area named by setAreaName() has no TArea, so nowhere to keep its parent, or to be marked a zone, until it
    // gets one here
    for (const std::optional<int>& id : {std::optional<int>(areaId), parentId}) {
        if (id.has_value() && !areas.contains(*id)) {
            addArea(*id);
        }
    }
    areas.value(areaId)->zoneAreaRef = parentId.value_or(0);
    for (const std::optional<int>& id : {oldParentId, parentId}) {
        if (id.has_value()) {
            updateIsZone(*id);
        }
    }
    mpMap->setUnsaved(__func__);
    raiseAreaParentChanged(mpMap, areaId, oldParentId, parentId);
    return AreaParentResult::Changed;
}

void TRoomDB::raiseAreaParentChanged(TMap* pMap, const int areaId, const std::optional<int> oldParentId, const std::optional<int> newParentId)
{
    if (!pMap->mpHost) {
        return;
    }
    TEvent event{};
    event.mArgumentList << qsl("sysAreaParentChanged") << QString::number(areaId);
    event.mArgumentTypeList << ARGUMENT_TYPE_STRING << ARGUMENT_TYPE_NUMBER;
    for (const std::optional<int>& id : {oldParentId, newParentId}) {
        event.mArgumentList << (id.has_value() ? QString::number(*id) : QString());
        event.mArgumentTypeList << (id.has_value() ? ARGUMENT_TYPE_NUMBER : ARGUMENT_TYPE_NIL);
    }
    pMap->mpHost->raiseEvent(event);
}

QList<TRoomDB::AreaListEntry> TRoomDB::areasInListOrder(const bool showDefaultArea) const
{
    QHash<int, QList<int>> childrenOf;
    for (auto it = areaNamesMap.cbegin(); it != areaNamesMap.cend(); ++it) {
        if (it.key() == -1 && !showDefaultArea) {
            continue;
        }
        childrenOf[getAreaParent(it.key()).value_or(0)].append(it.key());
    }
    const auto byName = [this](const int left, const int right) {
        const int compared = QString::compare(areaNamesMap.value(left), areaNamesMap.value(right), Qt::CaseInsensitive);
        return compared ? compared < 0 : left < right;
    };
    for (auto& children : childrenOf) {
        std::sort(children.begin(), children.end(), byName);
    }

    QList<AreaListEntry> entries;
    entries.reserve(areaNamesMap.size());
    QSet<int> listed;
    // Depth first, with an explicit stack: a map can nest deeper than the call stack should go
    QList<AreaListEntry> pending;
    const auto pushChildren = [&](const int parentId, const int depth) {
        const QList<int> children = childrenOf.value(parentId);
        for (auto it = children.crbegin(); it != children.crend(); ++it) {
            pending.append({*it, depth, parentId, false});
        }
    };
    const auto walk = [&]() {
        while (!pending.isEmpty()) {
            AreaListEntry entry = pending.takeLast();
            // repairAreaParents() cuts loops when a map is read, but this must not hang should one get through
            if (listed.contains(entry.areaId)) {
                continue;
            }
            listed.insert(entry.areaId);
            entry.hasChildren = childrenOf.contains(entry.areaId);
            entries.append(entry);
            pushChildren(entry.areaId, entry.depth + 1);
        }
    };
    pushChildren(0, 0);
    walk();
    // An area only a loop leads to is listed at the top, so that none goes missing
    QList<int> unreached;
    for (const QList<int>& children : std::as_const(childrenOf)) {
        for (const int areaId : children) {
            if (!listed.contains(areaId)) {
                unreached.append(areaId);
            }
        }
    }
    std::sort(unreached.begin(), unreached.end(), byName);
    for (const int areaId : std::as_const(unreached)) {
        pending.append({areaId, 0, 0, false});
        walk();
    }
    return entries;
}

QList<int> TRoomDB::getAreaChildren(const std::optional<int> areaId, const bool recursive) const
{
    QList<int> children;
    // areaNamesMap is ordered by ID, and holds the areas that so far have only a name as well
    for (auto it = areaNamesMap.cbegin(); it != areaNamesMap.cend(); ++it) {
        if (getAreaParent(it.key()) == areaId) {
            children << it.key();
        }
    }
    if (!recursive) {
        return children;
    }
    // Every area's children in one pass, rather than a scan of all areas for each area in the subtree
    QHash<int, QList<int>> childrenOf;
    for (auto it = areaNamesMap.cbegin(); it != areaNamesMap.cend(); ++it) {
        if (const std::optional<int> parentId = getAreaParent(it.key())) {
            childrenOf[*parentId] << it.key();
        }
    }
    QList<int> subtree;
    QSet<int> listed;
    if (areaId.has_value()) {
        listed.insert(*areaId);
    }
    for (const int child : std::as_const(children)) {
        appendAreaSubtree(child, childrenOf, subtree, listed);
    }
    return subtree;
}

void TRoomDB::appendAreaSubtree(const int areaId, const QHash<int, QList<int>>& childrenOf, QList<int>& subtree, QSet<int>& listed)
{
    // An explicit stack, as neither setAreaParent() nor a map file limits the depth; children are pushed last
    // first, so that each is listed before its next sibling, with its own subtree in between
    QList<int> pending{areaId};
    while (!pending.isEmpty()) {
        const int id = pending.takeLast();
        // setAreaParent() refuses a loop, but a map file could still hold one: an area already listed ends it
        if (listed.contains(id)) {
            continue;
        }
        listed.insert(id);
        subtree << id;
        const QList<int> children = childrenOf.value(id);
        for (auto it = children.crbegin(); it != children.crend(); ++it) {
            pending << *it;
        }
    }
}

QList<int> TRoomDB::reparentChildrenOf(const int areaId)
{
    const std::optional<int> grandParentId = getAreaParent(areaId);
    QList<int> movedChildren;
    for (auto it = areas.cbegin(); it != areas.cend(); ++it) {
        if (it.value() && it.value()->zoneAreaRef == areaId) {
            it.value()->zoneAreaRef = grandParentId.value_or(0);
            movedChildren << it.key();
        }
    }
    std::sort(movedChildren.begin(), movedChildren.end());
    return movedChildren;
}

void TRoomDB::afterAreaRemoved(const int areaId, const std::optional<int> parentId, const QList<int>& movedChildren)
{
    // Only now that the area is gone does its parent stop counting it as a child
    if (parentId.has_value()) {
        updateIsZone(*parentId);
    }
    // A handler may load another map, which deletes this database, or delete the map, which clears it: the loop reads
    // only its own copies, and stops once either has happened, as the children it would report are no longer in the
    // map. Both move the map's generation on, and a database loaded in place of this one carries it on.
    TMap* pMap = mpMap;
    const TRoomDB* pThisRoomDB = this;
    const unsigned int generation = mMapGeneration;
    for (const int childId : movedChildren) {
        if (pMap->mpRoomDB.get() != pThisRoomDB || pMap->mpRoomDB->mapGeneration() != generation) {
            return;
        }
        // A handler may have moved this child on already, and that move was reported by itself
        const TArea* pChild = areas.value(childId);
        if (!pChild || pChild->zoneAreaRef != parentId.value_or(0)) {
            continue;
        }
        raiseAreaParentChanged(pMap, childId, areaId, parentId);
    }
}

void TRoomDB::updateIsZone(const int areaId)
{
    if (TArea* pA = areas.value(areaId)) {
        pA->isZone = std::any_of(areas.cbegin(), areas.cend(), [areaId](const TArea* pOther) {
            return pOther && pOther->zoneAreaRef == areaId;
        });
    }
}

void TRoomDB::dropParentsThatAreNoZone()
{
    for (TArea* pA : std::as_const(areas)) {
        if (!pA || pA->zoneAreaRef <= 0) {
            continue;
        }
        const TArea* pParent = areas.value(pA->zoneAreaRef);
        if (!pParent || !pParent->isZone) {
            pA->zoneAreaRef = 0;
        }
    }
}

void TRoomDB::repairAreaParents()
{
    // Left as they are, an area later given a missing parent's ID would adopt the children, and the areas in a loop
    // would be listed under no top level area
    // The default area holds the rooms of no area, and setAreaParent() nests it nowhere; a file can still give it a parent
    for (auto it = areas.cbegin(); it != areas.cend(); ++it) {
        TArea* pA = it.value();
        if (pA && pA->zoneAreaRef > 0 && (it.key() < 1 || !areaNamesMap.contains(pA->zoneAreaRef))) {
            pA->zoneAreaRef = 0;
        }
    }
    // By ID, so the same link of a loop is cut each time the map is read
    for (auto it = areas.cbegin(); it != areas.cend(); ++it) {
        QSet<int> seen{it.key()};
        for (std::optional<int> ancestor = getAreaParent(it.key()); ancestor.has_value(); ancestor = getAreaParent(*ancestor)) {
            if (*ancestor == it.key()) {
                it.value()->zoneAreaRef = 0;
                break;
            }
            // A loop above this area, cut when its own turn comes
            if (seen.contains(*ancestor)) {
                break;
            }
            seen.insert(*ancestor);
        }
    }
}

void TRoomDB::updateAllIsZone()
{
    for (TArea* pA : std::as_const(areas)) {
        if (pA) {
            pA->isZone = false;
        }
    }
    for (const TArea* pA : std::as_const(areas)) {
        if (pA && pA->zoneAreaRef > 0) {
            if (TArea* pParent = areas.value(pA->zoneAreaRef)) {
                pParent->isZone = true;
            }
        }
    }
}

// Deliberately does not hand back an ID an area used to have but no longer
// does: rescanning from 1 every call to find the lowest free ID made bulk
// area creation quadratic in the area count (a script creating areas one at a
// time was the common way to hit it). Unlike TMap::createNewRoomID(), which
// always hands back the lowest free ID, mNextAreaIdHint resumes
// from just past the last ID it handed out here, resetting to 1 whenever
// clearMapDB() runs (map load or clear) - below the hint, within one loaded
// map, an ID is not revisited by this function. Other paths that take an
// explicit ID - restoreSingleArea() on binary load, addArea(int)/addArea(int,
// QString) from XML import, TRoom::setArea(), and addArea(TArea*, id, name)
// from JSON - don't move the hint, so an ID they use can still be handed out
// again by a later call here.
int TRoomDB::createNewAreaID()
{
    // An area named by setAreaName() has no TArea until a room moves into it
    while (areas.contains(mNextAreaIdHint) || areaNamesMap.contains(mNextAreaIdHint)) {
        ++mNextAreaIdHint;
    }
    return mNextAreaIdHint++;
}

int TRoomDB::lowestFreeRoomId(int minimumId)
{
    const bool searchFromHint = minimumId <= mLowestFreeRoomIdHint;
    int id = searchFromHint ? mLowestFreeRoomIdHint : minimumId;
    while (rooms.contains(id)) {
        if (id == std::numeric_limits<int>::max()) {
            return 0;
        }
        ++id;
    }
    if (searchFromHint) {
        mLowestFreeRoomIdHint = id;
    }
    return id;
}

// IDs below one only exist mid-load, before the audit renumbers them
void TRoomDB::roomIdFreed(int id)
{
    mLowestFreeRoomIdHint = std::clamp(id, 1, mLowestFreeRoomIdHint);
}

bool TRoomDB::hasAreaName(const QString& name) const
{
    for (auto it = areaNamesMap.cbegin(), end = areaNamesMap.cend(); it != end; ++it) {
        if (it.value() == name) {
            return true;
        }
    }
    return false;
}

int TRoomDB::addArea(QString name)
{
    // reject it if area name already exists or is empty
    if (name.isEmpty()) {
        mpMap->logError(tr("Area not added. An unnamed area (empty area name) is (no longer) permitted!"));
        return 0;
    }
    if (hasAreaName(name)) {
        mpMap->logError(tr("Area not added. An area called \"%1\" already exists!").arg(name));
        return 0;
    }

    const int areaID = createNewAreaID();
    if (addArea(areaID)) {
        areaNamesMap[areaID] = name;
        // This will overwrite the "Unnamed Area_###" that addArea( areaID )
        // will generate - but that is fine.
        return areaID;
    }
    return 0; //fail
}

// this func is called by the xml map importer
// NOTE: we no longer accept duplicate IDs or duplicate area names
//       duplicate definitions are ignored
//       Unless the area name is empty, in which case we provide one!
bool TRoomDB::addArea(int id, QString name)
{
    if (((!name.isEmpty()) && hasAreaName(name)) || areaNamesMap.contains(id)) {
        return false;
    }
    if (addArea(id)) {
        // This will generate an "Unnamed Area_###" area name which we should
        // overwrite only if we have a name!
        if (!name.isEmpty()) {
            areaNamesMap[id] = name;
        }
        return true;
    }
    return false;
}

// Used by TMap::readJsonMapFile(...) to insert an already populated area in:
bool TRoomDB::addArea(TArea* pA, const int id, const QString& name)
{
    if (name.isEmpty()) {
        return false;
    }

    deleteDisplacedArea(id, pA);
    areas.insert(id, pA);
    areaNamesMap.insert(id, name);
    // Need to force recalculation of limits:
    pA->mIsDirty = true;
    return true;
}

const QList<TArea*> TRoomDB::getAreaPtrList() const
{
    return areas.values();
}

QList<int> TRoomDB::getAreaIDList()
{
    return areas.keys();
}

/*
 * Tasks to perform
 * 1) Validate all room Ids and remap any problem ones ( <1 ), retaining
 *    remappings for fixups later on
 * 2) Find all areas that the rooms demand
 * 3) Find all areas that the areanames demand
 * 4) Validate all existing area Ids and remap any problem one
 * 5) Merge in area Ids that rooms and areanames demand, remapping any problem
 *    ones
 * 6) If rooms have been remapped, fixup rooms' exits' to use the new room Ids
 * 7) If areas have been remapped, fixup rooms to use new area Ids
 * 8) Validate area::rooms - adding or removing roomId based on the rooms' idea
 *    of the area they should be in - not forgetting any remappings of area/room
 *    Ids..
 * 9) Validate TRoom elements: exits, stubs (beware of duplicate QList<T>
 *    elements), doors (must have a real or stub in that direction), custom
 *    lines (no key for an normal or special exit that isn't there), locks
 *    (beware of duplicate QList<T> elements), room and exit weights (can only
 *    have a weight on an actual exit).
 * 10) Validate TArea elements: zLevels (beware of duplicate QList<T> elements)
 */
void TRoomDB::auditRooms(QHash<int, int>& roomRemapping, QHash<int, int>& areaRemapping)
{
    QSet<int> validUsedAreaIds; // Used good ids (>= 1)

    // START OF TASK 1 & 2:
    // Scan through all rooms and record their idea of which area they
    // should be in.  Note invalid room Ids those will be fixed up later...
    QMultiHash<int, int> areaRoomMultiHash; // Key: areaId, ValueS: rooms that believe they belong there

    { // Block this code to limit scope of iterator
        QMutableHashIterator<int, TRoom*> itRoom(rooms);
        while (itRoom.hasNext()) {
            itRoom.next();
            TRoom* pR = itRoom.value();
            if (!pR) {
                if (TMap::smShowMapAuditErrors) {
                    const QString warnMsg = tr("[ WARN ]  - Problem with data structure associated with room id: %1 - that\n"
                                               "room's data has been lost so the id is now being deleted.  This\n"
                                               "suggests serious problems with the currently running version of\n"
                                               "Mudlet - is your system running out of memory?")
                                                    .arg(itRoom.key());
                    mpMap->postMessage(warnMsg);
                }
                mpMap->appendRoomErrorMsg(itRoom.key(),
                                          tr("[ WARN ]  - Problem with data structure associated with this room."
                                             "  The room's data has been lost so the id is now being deleted."
                                             "  This suggests serious problems with the currently running version of Mudlet"
                                             " - is your system running out of memory?"),
                                          true);
                roomIdFreed(itRoom.key());
                itRoom.remove();
                continue;
            }
            if (itRoom.key() < 1) {
                roomRemapping.insert(itRoom.key(), itRoom.key());
                //Store them for now, will assign new values when we have the
                // set of good ones already used
            }

            areaRoomMultiHash.insert(pR->getArea(), itRoom.key());
        }
    }

    // Check for existence of all areas needed by rooms
    QList<int> areaIdsFromRoomsList{areaRoomMultiHash.uniqueKeys()};
    QSet<int> areaIdSet{areaIdsFromRoomsList.begin(), areaIdsFromRoomsList.end()};

    // START OF TASK 3
    // Throw in the area Ids from the areaNamesMap:
    if (!areaNamesMap.isEmpty()) {
        QList<int> areaIdsFromAreaNamesList{areaNamesMap.keys()};
        QSet<int> const areaIdsFromAreaNamesSet{areaIdsFromAreaNamesList.begin(), areaIdsFromAreaNamesList.end()};
        areaIdSet.unite(areaIdsFromAreaNamesSet);
    }

    // Check the set of area Ids against the ones we actually have:
    QSetIterator<int> itUsedArea(areaIdSet);
    // This is a later fix, as I forgot to handle wanted area ids that are +ve
    // (and thus valid) but absent:
    QList<int> missingAreasNeeded;
    while (itUsedArea.hasNext()) {
        const int usedAreaId = itUsedArea.next();
        if (usedAreaId < -1 || !usedAreaId) {
            areaRemapping.insert(usedAreaId, usedAreaId); // Will find new value to use later
        } else {
            validUsedAreaIds.insert(usedAreaId);
        }

        if (!areas.contains(usedAreaId)) {
            if (TMap::smShowMapAuditErrors) {
                const QString warnMsg = tr("[ ALERT ] - Area with id: %1 expected but not found, will be created.").arg(usedAreaId);
                mpMap->postMessage(warnMsg);
            }
            mpMap->appendAreaErrorMsg(usedAreaId, tr("[ ALERT ] - Area with this id expected but not found, will be created."), true);
            missingAreasNeeded.append(usedAreaId);
        }
    }

    // START OF TASK 4
    // Check for any problem Id in original areas
    QMapIterator<int, TArea*> itArea(areas);
    while (itArea.hasNext()) {
        itArea.next();
        const int areaId = itArea.key();
        if (areaId < -1 || !areaId) {
            areaRemapping.insert(areaId, areaId); // Will find new value to use later
        } else {
            validUsedAreaIds.insert(areaId);
        }
    }

    // START OF TASK 5.0 (previously omitted) - add in areas that we have an id
    // for but no actual TArea, at this point:
    // * id WILL be in validUsedAreaIds
    // * id WILL NOT be in areaRemapping, but represents a id number that cannot be
    // remapped as a new area id
    // * id MAY be in TRoomDB::areaNamesMap
    // * id MAY be used by rooms which will have to be added to it at some point
    // * WILL NOT be in TRoomDB::areas - as that is the source of the error this
    // bit of the task being addressed here is fixing
    if (!missingAreasNeeded.isEmpty()) {
        if (TMap::smShowMapAuditErrors) {
            const QString alertMsg = tr("[ ALERT ] - %n area(s) detected as missing in map: adding it/them in.\n"
                                        "Look for further messages related to the rooms that are supposed\n"
                                        "to be in this/these area(s)...",
                                        "Making use of %n to allow quantity dependent message form 8-) !",
                                        missingAreasNeeded.count());
            mpMap->postMessage(alertMsg);
        }
        mpMap->appendErrorMsgWithNoLf(tr("[ ALERT ] - %n area(s) detected as missing in map: adding it/them in.\n"
                                         "Look for further messages related to the rooms that is/are supposed to\n"
                                         "be in this/these area(s)...",
                                         "Making use of %n to allow quantity dependent message form 8-) !",
                                         missingAreasNeeded.count()),
                                      true);

        QString infoMsg;
        if (TMap::smShowMapAuditErrors) {
            infoMsg = tr("[ INFO ]  - The missing area(s) are now called:\n"
                         "(ID) ==> \"name\"",
                         "Making use of %n to allow quantity dependent message form 8-) !",
                         missingAreasNeeded.count());
        }

        if (missingAreasNeeded.count() > 1) {
            // Sort the ids so that the reporting is ordered, which could be
            // helpful if there is a large number of faults
            std::sort(missingAreasNeeded.begin(), missingAreasNeeded.end());
        }

        for (const int newAreaId : missingAreasNeeded) {
            // This will create a new "Default" area name if there is not one
            // already for this id - and we do not anticipate that it could ever
            // fail and return false...
            addArea(newAreaId);
            infoMsg.append(qsl("\n%1 ==> \"%2\"").arg(QString::number(newAreaId), areaNamesMap.value(newAreaId)));
        }

        // Didn't really needed to be done, but as we have finished with it
        // now, clearing it may make tracking the overall processes going on
        // in the debugger a little clearer...
        missingAreasNeeded.clear();

        if (TMap::smShowMapAuditErrors) {
            mpMap->postMessage(infoMsg);
        }
        mpMap->appendErrorMsg(infoMsg, true);
    }

    // START OF TASK 5.1
    // Now process problem areaIds
    if (!areaRemapping.isEmpty()) {
        if (TMap::smShowMapAuditErrors) {
            const QString alertMsg = tr("[ ALERT ] - Bad, (less than +1 and not the reserved -1) area ids found (count: %1)\n"
                                        "in map, now working out what new id numbers to use...")
                                             .arg(areaRemapping.count());
            mpMap->postMessage(alertMsg);
        }
        mpMap->appendErrorMsg(tr("[ ALERT ] - Bad, (less than +1 and not the reserved -1) area ids found (count: %1) in map!"
                                 "  Look for further messages related to this for each affected area ...")
                                      .arg(areaRemapping.count()),
                              true);

        QString infoMsg;
        if (TMap::smShowMapAuditErrors) {
            infoMsg = tr("[ INFO ]  - The renumbered area ids will be:\n"
                         "Old ==> New");
        }

        QMutableHashIterator<int, int> itRemappedArea(areaRemapping);
        while (itRemappedArea.hasNext()) {
            itRemappedArea.next();
            const int faultyAreaId = itRemappedArea.key();
            int replacementAreaId = 0;
            while (areas.contains(++replacementAreaId)) {
                // No-op, increment done in test
            }
            // Insert replacement value into hash
            itRemappedArea.setValue(replacementAreaId);
            if (TMap::smShowMapAuditErrors) {
                infoMsg.append(qsl("\n%1 ==> %2").arg(QString::number(faultyAreaId), QString::number(replacementAreaId)));
            }

            mpMap->appendAreaErrorMsg(faultyAreaId, tr("[ INFO ]  - The area with this bad id was renumbered to: %1.").arg(replacementAreaId), true);
            mpMap->appendAreaErrorMsg(replacementAreaId, tr("[ INFO ]  - This area was renumbered from the bad id: %1.").arg(faultyAreaId), true);

            TArea* pA = nullptr;
            if (areas.contains(faultyAreaId)) {
                pA = areas.take(faultyAreaId);
            } else {
                pA = new TArea(mpMap, this);
            }
            if (areaNamesMap.contains(faultyAreaId)) {
                const QString areaName = areaNamesMap.value(faultyAreaId);
                areaNamesMap.remove(faultyAreaId);
                areaNamesMap.insert(replacementAreaId, areaName);
            } else {
                // I think this is unlikely but better provide code to cover it
                // if it does arise that we need a new area but do not have a
                // provided name
                QString newAreaName = mpMap->getUnnamedAreaName();
                if (hasAreaName(newAreaName)) {
                    // We already have an "unnamed area"
                    uint deduplicateSuffix = 0;
                    do {
                        newAreaName = qsl("%1_%2").arg(mpMap->getUnnamedAreaName()).arg(++deduplicateSuffix, 3, 10, QLatin1Char('0'));
                    } while (hasAreaName(newAreaName));
                }
                areaNamesMap.insert(replacementAreaId, newAreaName);
            }
            pA->mUserData.insert(qsl("audit.remapped_id"), QString::number(faultyAreaId));
            validUsedAreaIds.insert(replacementAreaId);
            areas.insert(replacementAreaId, pA);
            // Task 8 checks each area's room list against the rooms that name
            // it, so those rooms have to be found under the new id or they
            // are all taken out of the list as ones that do not belong there:
            const QList<int> roomsNamingFaultyArea{areaRoomMultiHash.values(faultyAreaId)};
            areaRoomMultiHash.remove(faultyAreaId);
            for (const int roomId : roomsNamingFaultyArea) {
                areaRoomMultiHash.insert(replacementAreaId, roomId);
            }

            pA->mIsDirty = true;
        }
        if (TMap::smShowMapAuditErrors) {
            mpMap->postMessage(infoMsg);
        }
    } else {
        if (TMap::smShowMapAuditErrors) {
            const QString infoMsg = tr("[ INFO ]  - Area id numbering is satisfactory.");
            mpMap->postMessage(infoMsg);
        }
        mpMap->appendErrorMsg(tr("[ INFO ]  - Area id numbering is satisfactory."), false);
    }
    // END OF TASK 2,3,4,5 - all needed areas exist and remap details are in
    // areaRemapping - still need to update rooms and areaNames

    // Now complete TASK 1 - find the new room Ids to use
    if (!roomRemapping.isEmpty()) {
        if (TMap::smShowMapAuditErrors) {
            const QString alertMsg = tr("[ ALERT ] - Bad, (less than +1) room ids found (count: %1) in map, now working\n"
                                        "out what new id numbers to use.")
                                             .arg(roomRemapping.count());
            mpMap->postMessage(alertMsg);
        }
        mpMap->appendErrorMsg(tr("[ ALERT ] - Bad, (less than +1) room ids found (count: %1) in map!"
                                 "  Look for further messages related to this for each affected room ...")
                                      .arg(roomRemapping.count()),
                              true);

        QString infoMsg;
        if (TMap::smShowMapAuditErrors) {
            infoMsg = qsl("%1\n").arg(tr("[ INFO ]  - The renumbered rooms will be:"));
        }
        // The rooms are not renumbered until all the new ids are chosen
        QSet<int> newRoomIds;
        QMutableHashIterator<int, int> itRenumberedRoomId(roomRemapping);
        while (itRenumberedRoomId.hasNext()) {
            itRenumberedRoomId.next();
            int newRoomId = 0;
            while (rooms.contains(++newRoomId) || newRoomIds.contains(newRoomId)) {
                // No-op - needed increment is done in test condition!
            }

            itRenumberedRoomId.setValue(newRoomId); // Update the QHash
            newRoomIds.insert(newRoomId);
            if (TMap::smShowMapAuditErrors) {
                infoMsg.append(qsl("%1 ==> %2").arg(QString::number(itRenumberedRoomId.key()), QString::number(itRenumberedRoomId.value())));
            }

            mpMap->appendRoomErrorMsg(itRenumberedRoomId.key(), tr("[ INFO ]  - This room with the bad id was renumbered to: %1.").arg(itRenumberedRoomId.value()), true);
            mpMap->appendRoomErrorMsg(itRenumberedRoomId.value(), tr("[ INFO ]  - This room was renumbered from the bad id: %1.").arg(itRenumberedRoomId.key()), true);
        }
        if (TMap::smShowMapAuditErrors) {
            mpMap->postMessage(infoMsg);
        }

        QSet<TRoom*> holdingSet;
        { // Block this code to limit scope of iterator
            QMutableHashIterator<int, TRoom*> itRoom(rooms);
            // Although this is "mutable" we can only changed the VALUE not the KEY
            // Also we cannot directly change the collection being iterated over -
            // though we can REMOVE items via the iterator - so pull the
            // affected TRoom instances out of the Hash, renumber them and then
            // hold onto them before reinserting them after we have finished
            // this iteration
            while (itRoom.hasNext()) {
                itRoom.next();
                TRoom* pR = itRoom.value();
                if (roomRemapping.contains(itRoom.key())) {
                    pR->userData.insert(qsl("audit.remapped_id"), QString::number(itRoom.key()));
                    pR->setId(roomRemapping.value(itRoom.key()));
                    if (roomIDToHash.contains(itRoom.key())) {
                        const QString hash{roomIDToHash.take(itRoom.key())};
                        roomIDToHash.insert(pR->getId(), hash);
                        hashToRoomID.insert(hash, pR->getId());
                    }
                    roomIdFreed(itRoom.key());
                    itRoom.remove();
                    holdingSet.insert(pR);
                }
            }
        }

        // Now stuff the modified values back in under the new key values
        QSetIterator<TRoom*> itModifiedRoom(holdingSet);
        while (itModifiedRoom.hasNext()) {
            TRoom* pR = itModifiedRoom.next();
            const int newRoomId = pR->getId();
            rooms.insert(newRoomId, pR);
        }
    } else {
        if (TMap::smShowMapAuditErrors) {
            const QString infoMsg = tr("[ INFO ]  - Room id numbering is satisfactory.");
            mpMap->postMessage(infoMsg);
        }
        mpMap->appendErrorMsg(tr("[ INFO ]  - Room id numbering is satisfactory."), false);
    }
    // END OF TASK 1

    // START OF TASK 6,7 & 9
    { // Block the following code to limit the scope of the itRoom iterator
        QMutableHashIterator<int, TRoom*> itRoom(rooms);
        while (itRoom.hasNext()) {
            itRoom.next();
            TRoom* pR = itRoom.value();

            // Purges any duplicates that a QList structure DOES permit, but a QSet does NOT.
            // These next few construction of a QSet from a QList or vice versa
            // are probably safe as both iterators refer to the SAME instance
            // that is persistent. A list too short to hold a duplicate is left
            // alone: building even an empty QSet allocates its buckets, and
            // walking those is costly per room.
            // Exit stubs:
            if (pR->exitStubs.count() > 1) {
                const int stubCount = pR->exitStubs.count();
                const QSet<int> _set{pR->exitStubs.begin(), pR->exitStubs.end()};
                if (_set.count() < stubCount) {
                    if (TMap::smShowMapAuditErrors) {
                        const QString infoMsg = tr("[ INFO ]  - Duplicate exit stub identifiers found in room id: %1, this is an\n"
                                                   "anomaly but has been cleaned up easily.")
                                                        .arg(itRoom.key());
                        mpMap->postMessage(infoMsg);
                    }
                    mpMap->appendRoomErrorMsg(itRoom.key(), tr("[ INFO ]  - Duplicate exit stub identifiers found in room, this is an anomaly but has been cleaned up easily."), false);
                }
                pR->exitStubs = QList<int>{_set.begin(), _set.end()};
            }

            // Exit locks:
            if (pR->exitLocks.count() > 1) {
                const int lockCount = pR->exitLocks.count();
                const QSet<int> _set{pR->exitLocks.begin(), pR->exitLocks.end()};
                if (_set.count() < lockCount) {
                    if (TMap::smShowMapAuditErrors) {
                        const QString infoMsg = tr("[ INFO ]  - Duplicate exit lock identifiers found in room id: %1, this is an\n"
                                                   "anomaly but has been cleaned up easily.")
                                                        .arg(itRoom.key());
                        mpMap->postMessage(infoMsg);
                    }
                    mpMap->appendRoomErrorMsg(itRoom.key(), tr("[ INFO ]  - Duplicate exit lock identifiers found in room, this is an anomaly but has been cleaned up easily."), false);
                }
                pR->exitLocks = QList<int>{_set.begin(), _set.end()};
            }

            // TASK 9 IS DONE INSIDE THIS METHOD:
            pR->audit(roomRemapping, areaRemapping);
        }
    }
    // END OF TASK 6,7 & 9

    // START TASK 8
    {
        QMapIterator<int, TArea*> itArea(areas);
        while (itArea.hasNext()) {
            itArea.next();
            TArea* pA = itArea.value();
            QSet<int> replacementRoomsSet;
            { // Block code to limit scope of iterator, find and pull out renumbered rooms
                QMutableSetIterator<int> itAreaRoom(pA->rooms);
                if (!roomRemapping.isEmpty()) {
                    while (itAreaRoom.hasNext()) {
                        const int originalRoomId = itAreaRoom.next();
                        if (roomRemapping.contains(originalRoomId)) {
                            itAreaRoom.remove();
                            replacementRoomsSet.insert(roomRemapping.value(originalRoomId));
                        }
                    }
                }
            }
            // Merge back in the renumbered rooms
            if (!replacementRoomsSet.isEmpty()) {
                pA->rooms.unite(replacementRoomsSet);
                // The area's indexes still file them under their old ids:
                pA->mIsDirty = true;
            }

            // Now compare pA->rooms to areaRoomMultiHash.values(itArea.key()),
            // which was filled in before task 1 renumbered any rooms:
            QSet<int> foundRooms;
            for (const int roomId : areaRoomMultiHash.values(itArea.key())) {
                foundRooms.insert(roomRemapping.value(roomId, roomId));
            }

            QSetIterator<int> itFoundRoom(foundRooms);
            // Original form of code which was slower because the two sets of rooms were
            // compared TWICE:
            //            extraRooms = pA->rooms;
            //            extraRooms.subtract( foundRooms );
            //            missingRooms = foundRooms;
            //            missingRooms.subtract( pA->rooms );

            // Revised code that only makes one pass
            QSet<int> extraRooms(pA->rooms); //Take common rooms from here so that any left are the "extras"
            extraRooms.detach();             // We'll need a deep copy so might as well explicitly say so to make the copy
            QSet<int> missingRooms;          // Add rooms not in pA->room to here
            int checkRoom;
            while (itFoundRoom.hasNext()) {
                checkRoom = itFoundRoom.next();
                if (pA->rooms.contains(checkRoom)) {
                    extraRooms.remove(checkRoom);
                } else {
                    missingRooms.insert(checkRoom);
                }
            }

            // Report differences:
            if (!missingRooms.isEmpty()) {
                QStringList roomList;
                QList<int> missingRoomsList{missingRooms.begin(), missingRooms.end()};
                if (missingRoomsList.size() > 1) {
                    // The on-screen listing are clearer if we sort the rooms
                    std::sort(missingRoomsList.begin(), missingRoomsList.end());
                }
                QListIterator<int> itMissingRoom(missingRoomsList);
                while (itMissingRoom.hasNext()) {
                    const int missingRoomId = itMissingRoom.next();
                    roomList.append(QString::number(missingRoomId));
                    mpMap->appendRoomErrorMsg(missingRoomId,
                                              tr("[ INFO ]  - This room claims to be in area id: %1, but that did not have a record of it."
                                                 "  The area has been updated to include this room.")
                                                      .arg(itArea.key()),
                                              true);
                }
                if (TMap::smShowMapAuditErrors) {
                    //: %1 is the area id, %n how many rooms were missing and %2 the list of their ids
                    const QString infoMsg = tr("[ INFO ]  - In area with id: %1 there were %n room(s) missing from those it\n"
                                               "should be recording as possessing, they were:\n%2\nthey have been added.",
                                               nullptr,
                                               missingRooms.count())
                                                    .arg(itArea.key())
                                                    .arg(roomList.join(qsl(", ")));
                    mpMap->postMessage(infoMsg);
                }
                mpMap->appendAreaErrorMsg(itArea.key(),
                                          //: %n is how many rooms were missing and %1 the list of their ids
                                          tr("[ INFO ]  - In this area there were %n room(s) missing from those it should be recorded as possessing."
                                             "  They are: %1."
                                             "  They have been added.",
                                             nullptr,
                                             missingRooms.count())
                                                  .arg(roomList.join(qsl(", "))),
                                          true);

                pA->mIsDirty = true;
            }

            if (!extraRooms.isEmpty()) {
                QStringList roomList;
                QList<int> extraRoomsList{extraRooms.begin(), extraRooms.end()};
                if (extraRoomsList.size() > 1) {
                    std::sort(extraRoomsList.begin(), extraRoomsList.end());
                }
                QListIterator<int> itExtraRoom(extraRoomsList);
                while (itExtraRoom.hasNext()) {
                    const int extraRoomId = itExtraRoom.next();
                    roomList.append(QString::number(extraRoomId));
                    mpMap->appendRoomErrorMsg(extraRoomId,
                                              tr("[ INFO ]  - This room was claimed by area id: %1, but it does not belong there."
                                                 "  The area has been updated to not include this room.")
                                                      .arg(itArea.key()),
                                              true);
                }
                if (TMap::smShowMapAuditErrors) {
                    //: %1 is the area id, %n how many extra rooms there were and %2 the list of their ids
                    const QString infoMsg = tr("[ INFO ]  - In area with id: %1 there were %n extra room(s) compared to those it\n"
                                               "should be recording as possessing, they were:\n%2\nthey have been removed.",
                                               nullptr,
                                               extraRooms.count())
                                                    .arg(itArea.key())
                                                    .arg(roomList.join(qsl(", ")));
                    mpMap->postMessage(infoMsg);
                }
                mpMap->appendAreaErrorMsg(itArea.key(),
                                          //: %n is how many extra rooms there were and %1 the list of their ids
                                          tr("[ INFO ]  - In this area there were %n extra room(s) that it should not be recorded as possessing."
                                             "  They were: %1."
                                             "  They have been removed.",
                                             nullptr,
                                             extraRooms.count())
                                                  .arg(roomList.join(qsl(", "))),
                                          true);
                pA->mIsDirty = true;
            }
            pA->rooms = foundRooms;
            pA->bumpRoomsVersion();
        }
    }
    // END OF TASK 8

    // Loading filed the renumbered rooms, and every exit to one, under the ids
    // they had in the file
    if (!roomRemapping.isEmpty()) {
        entranceMap.clear();
        entranceMapBySource.clear();
        reserveEntrances(rooms.size());
        for (TRoom* pR : std::as_const(rooms)) {
            updateEntranceMap(pR, true);
        }
    }

    // Maps saved by a Mudlet whose setRoomIDbyHash() took any room id or an
    // empty hash can still carry those entries
    int droppedHashCount = 0;
    QMutableMapIterator<QString, int> itHash(hashToRoomID);
    while (itHash.hasNext()) {
        itHash.next();
        if (itHash.key().isEmpty() || !rooms.contains(itHash.value())) {
            if (roomIDToHash.value(itHash.value()) == itHash.key()) {
                roomIDToHash.remove(itHash.value());
            }
            itHash.remove();
            ++droppedHashCount;
        }
    }
    if (droppedHashCount) {
        //: Map audit message, a room hash is the identifier a game gives a room so that a script can find it in the map
        const QString infoMsg = tr("[ INFO ]  - %n room hash(es) that named a room which does not exist, or that were empty, have been removed.", nullptr, droppedHashCount);
        if (TMap::smShowMapAuditErrors) {
            mpMap->postMessage(infoMsg);
        }
        mpMap->appendErrorMsg(infoMsg, false);
    }
}

void TRoomDB::clearMapDB()
{
    QElapsedTimer timer;
    timer.start();

    ++mMapGeneration;
    mpMap->areasAboutToBeDeleted();
    if (mpMap->mapOverlays()) {
        mpMap->mapOverlays()->clear();
    }

    // Set bulk deletion mode to prevent expensive individual cleanup
    mBulkDeletionMode = true;

    QList<TRoom*> const rPtrL = getRoomPtrList();
    QList<TArea*> const areaList = getAreaPtrList();

    // Clear all containers first - this prevents individual destructors
    // from trying to remove themselves from the containers (O(n²) behavior)
    rooms.clear(); // Prevents any further use of TRoomDB::getRoom(int) !!!
    areas.clear();
    entranceMap.clear();
    entranceMapBySource.clear();
    areaNamesMap.clear();
    hashToRoomID.clear();
    roomIDToHash.clear();
    mNextAreaIdHint = 1;
    mLowestFreeRoomIdHint = 1;

    // Now delete all objects - their destructors will see mBulkDeletionMode=true
    // and skip the expensive cleanup operations
    for (auto room : rPtrL) {
        delete room;
    }

    for (auto area : areaList) {
        delete area;
    }
    assert(areas.empty());

    mBulkDeletionMode = false;

    // Must now reinsert areaId -1 name = "Default Area"
    addArea(-1, mpMap->getDefaultAreaName());
    qDebug() << "TRoomDB::clearMapDB() run time:" << timer.nsecsElapsed() * 1.0e-9 << "sec.";
}

void TRoomDB::restoreAreaMap(QDataStream& ifs)
{
    QMap<int, QString> areaNamesMapWithPossibleEmptyOrDuplicateItems;
    ifs >> areaNamesMapWithPossibleEmptyOrDuplicateItems;
    restoreAreaNames(areaNamesMapWithPossibleEmptyOrDuplicateItems);
}

void TRoomDB::restoreAreaNames(QMap<int, QString> areaNamesMapWithPossibleEmptyOrDuplicateItems)
{
    areaNamesMap.clear(); // Following code assumes areaNamesMap is empty but
                          // under some situations this has not been the case...

    // Validate names: name nameless areas and rename duplicates
    QMultiMap<QString, QString> renamedMap; // For warning message, holds renamed area map
    QMapIterator<int, QString> itArea = areaNamesMapWithPossibleEmptyOrDuplicateItems;
    bool isMatchingSuffixAlreadyPresent = false;
    bool isEmptyAreaNamePresent = false;
    while (itArea.hasNext()) {
        itArea.next();
        QString nonEmptyAreaName;
        if (itArea.value().isEmpty()) {
            isEmptyAreaNamePresent = true;
            nonEmptyAreaName = mpMap->getUnnamedAreaName();
            // Will trip following if more than one
        } else {
            nonEmptyAreaName = itArea.value();
        }
        if (hasAreaName(nonEmptyAreaName)) {
            // Oh dear, we have a duplicate
            if (nonEmptyAreaName.contains(QRegularExpression(qsl(R"(_\d\d\d$)")))) {
                // the areaName already is of form "something_###" where # is a
                // digit, have to strip that off and remember so warning message
                // can include advice on this change
                isMatchingSuffixAlreadyPresent = true;
                nonEmptyAreaName.chop(4); // Take off existing suffix
            }
            uint deduplicateSuffix = 0;
            QString replacementName;
            do {
                replacementName = qsl("%1_%2").arg(nonEmptyAreaName).arg(++deduplicateSuffix, 3, 10, QLatin1Char('0'));
            } while (hasAreaName(replacementName));
            // Only an area that had this name in the file keeps it unchanged; one renamed to it already has its entry
            if ((!itArea.value().isEmpty()) && (!renamedMap.contains(itArea.value())) && areaNamesMapWithPossibleEmptyOrDuplicateItems.value(areaNamesMap.key(itArea.value())) == itArea.value()) {
                // if the renamedMap does not contain the first, unaltered value
                // that a subsequent match has been found for, then include it
                // in the data so the user can see the UNCHANGED one as well
                // Only have to do this once for each duplicate area name, hence
                // the test conditions above
                renamedMap.insert(itArea.value(), itArea.value());
            }
            renamedMap.insert(itArea.value(), replacementName);
            areaNamesMap.insert(itArea.key(), replacementName);
        } else {
            if (itArea.value().isEmpty()) {
                renamedMap.insert(itArea.value(), nonEmptyAreaName);
            }
            areaNamesMap.insert(itArea.key(), nonEmptyAreaName);
        }
    }
    if (!renamedMap.empty() || isEmptyAreaNamePresent) {
        QString alertText;
        QString informativeText;
        QString extraTextForMatchingSuffixAlreadyUsed;
        QString detailText;
        if (isMatchingSuffixAlreadyPresent) {
            extraTextForMatchingSuffixAlreadyUsed = tr(
                    R"(It has been detected that "_###" form suffixes have already been used, for simplicity in the renaming algorithm these will have been removed and possibly changed as Mudlet sorts this matter out, if a number assigned in this way <b>is</b> important to you, you can change it back, provided you rename the area that has been allocated the suffix that was wanted first...!</p>)");
        }
        if (!renamedMap.empty()) {
            detailText = qsl("%1\n").arg(tr("[  OK  ]  - The changes made are:\n"
                                            "(ID) \"old name\" ==> \"new name\""));
            QMultiMapIterator<QString, QString> itRemappedNames = renamedMap;
            itRemappedNames.toBack();
            // Seems to look better if we iterate through backwards!
            while (itRemappedNames.hasPrevious()) {
                itRemappedNames.previous();
                const QString oldName = itRemappedNames.key().isEmpty() ? tr("<nothing>") : itRemappedNames.key();
                detailText.append(qsl("(%1) \"%2\" ==> \"%3\"\n").arg(areaNamesMap.key(itRemappedNames.value())).arg(oldName, itRemappedNames.value()));
                mpMap->appendAreaErrorMsg(areaNamesMap.key(itRemappedNames.value()),
                                          tr(R"([ INFO ]  - Area name changed to prevent duplicates or unnamed ones; old name: "%1", new name: "%2".)").arg(oldName, itRemappedNames.value()),
                                          true);
            }
            detailText.chop(1); // Trim last "\n" off
        }
        if (!renamedMap.empty() && isEmptyAreaNamePresent) {
            // At least one unnamed area and at least one duplicate area name
            // - may be the same items
            alertText = tr("[ ALERT ] - Empty and duplicate area names detected in Map file!");
            informativeText = tr("[ INFO ]  - Mudlet had previously allowed the map to have more than one area\n"
                                 "with the same or no name. To resolve these cases, an area without a name\n"
                                 "here (or created in the future) will automatically be assigned the name \"%1\".\n"
                                 "Duplicated area names will cause all but the first encountered one to gain a\n"
                                 "\"_###\" style suffix.\n"
                                 "%2")
                                      .arg(mpMap->getUnnamedAreaName(), extraTextForMatchingSuffixAlreadyUsed);
        } else if (!renamedMap.empty()) {
            // Duplicates but no unnnamed area
            alertText = tr("[ ALERT ] - Duplicate area names detected in the Map file!");
            informativeText = tr("[ INFO ]  - Due to some situations not being checked in the past, Mudlet had\n"
                                 "allowed the user to have more than one area with the same name.\n"
                                 "These make some things confusing and are now disallowed.\n"
                                 "  Duplicated area names will cause all but the first encountered one\n"
                                 "to gain a \"_###\" style suffix where each \"###\" is an increasing\n"
                                 "number; you may wish to change these, perhaps by replacing them with\n"
                                 "a \"(sub-area name)\" but it is entirely up to you how you do this,\n"
                                 "other then you will not be able to set one area's name to that of\n"
                                 "another that exists at the time.\n"
                                 "  If there were more than one area without a name then all but the\n"
                                 "first will also gain a suffix in this manner.\n"
                                 "%1)")
                                      .arg(extraTextForMatchingSuffixAlreadyUsed);
        } else {
            // A single unnamed area found
            alertText = tr("[ ALERT ] - An empty area name was detected in the Map file!");
            // Use OK for this one because it is the last part and indicates the
            // successful end of something, whereas INFO is an intermediate step
            informativeText = tr("[  OK  ]  - Due to some situations not being checked in the past, Mudlet had\n"
                                 "allowed the map to have an area with no name. This can make some\n"
                                 "things confusing and is now disallowed.\n"
                                 "  To resolve this case, the area without a name here (or one created\n"
                                 "in the future) will automatically be assigned the name \"%1\".\n"
                                 "  If this happens more then once the duplication of area names will\n"
                                 "cause all but the first encountered one to gain a \"_###\" style\n"
                                 "suffix where each \"###\" is an increasing number; you may wish to\n"
                                 "change these, perhaps by adding more meaningful area names but it is\n"
                                 "entirely up to you what is used, other then you will not be able to\n"
                                 "set one area's name to that of another that exists at the time.")
                                      .arg(mpMap->getUnnamedAreaName());
        }
        mpMap->mpHost->postMessage(alertText);
        mpMap->appendErrorMsgWithNoLf(alertText, true);
        mpMap->mpHost->postMessage(informativeText);
        mpMap->appendErrorMsgWithNoLf(informativeText, true);
        if (!detailText.isEmpty()) {
            mpMap->mpHost->postMessage(detailText);
        }
    }

    if (!areaNamesMap.contains(-1)) {
        areaNamesMap.insert(-1, mpMap->getDefaultAreaName());
        const QString defaultAreaNameInsertionMsg = tr("[ INFO ]  - Default (reset) area name (for rooms that have not been assigned to an\n"
                                                       "area) not found, adding \"%1\" against the reserved -1 id.")
                                                            .arg(mpMap->getDefaultAreaName());
        mpMap->mpHost->postMessage(defaultAreaNameInsertionMsg);
        mpMap->appendErrorMsgWithNoLf(defaultAreaNameInsertionMsg, false);
    }
}

void TRoomDB::restoreSingleArea(int areaID, TArea* pA)
{
    deleteDisplacedArea(areaID, pA);
    areas[areaID] = pA;
}

// The default (-1) area created by our constructor gets overwritten when a
// map that contains it is loaded - delete the displaced TArea so it does not
// leak:
void TRoomDB::deleteDisplacedArea(int areaID, TArea* pA)
{
    TArea* pExisting = areas.value(areaID);
    if (!pExisting || pExisting == pA) {
        return;
    }
    // A map file is read into a database that is not yet the map's, and nothing walks its areas
    if (mpMap->mpRoomDB.get() == this) {
        mpMap->areasAboutToBeDeleted();
    }
    // Prevent TArea::~TArea() from re-entrantly calling removeArea(this),
    // mirroring the pattern in TRoomDB::removeArea(int)
    pExisting->mpRoomDB = nullptr;
    delete pExisting;
}

bool TRoomDB::restoreSingleRoom(int i, TRoom* pT)
{
    if (i < 1 && pT && !rooms.contains(i)) {
        // addRoom() refuses an id below one, but the audit that follows the
        // load gives such a room a new one, so it is kept rather than lost:
        rooms.insert(i, pT);
        pT->setId(i);
        updateEntranceMap(pT, true);
        return true;
    }

    if (addRoom(i, pT, true)) {
        return true;
    }

    // addRoom() refuses an id that is already taken and takes no ownership when
    // it does, so this room has to go here or it leaks - a file holding the same
    // id twice, or restoring onto a map that still holds rooms, reaches this.
    // TRoom::restore() or readJsonRoom() has already put the colliding id on it,
    // and ~TRoom() would use that id to remove the room legitimately holding it,
    // so unhook it first - the same dance deleteDisplacedArea() does for an area.
    pT->mpRoomDB = nullptr;
    delete pT;
    return false;
}

// Used by XMLimport to fix TArea::rooms data after import
void TRoomDB::setAreaRooms(const int areaId, const QSet<int>& roomIds)
{
    TArea* pA = areas.value(areaId);
    if (!pA) {
        qWarning() << "TRoomDB::setAreaRooms(" << areaId << ", ... ) ERROR - Non-existent area Id given...!";
        return;
    }

    pA->addRooms(roomIds);
}

bool getUserDataBool(const QMap<QString, QString>& userData, const QString& key, bool defaultValue)
{
    if (!userData.contains(key)) {
        return defaultValue;
    }
    QString value = userData.value(key);
    if (value.isEmpty()) {
        return defaultValue;
    }
    switch (value[0].unicode()) {
    case 'y':
    case 'Y':
    case 't':
    case 'T':
    case '1':
        return true;
    case 'n':
    case 'N':
    case 'f':
    case 'F':
    case '0':
        return false;
    default:
        return defaultValue;
    }
}

bool TRoomDB::set2DMapZoom(const int areaId, const qreal zoom) const
{
    auto pA = areas.value(areaId);
    if (!pA) {
        return false;
    }
    if (zoom < TMap::scmMinXYZoom) {
        return false;
    }
    pA->set2DMapZoom(zoom);
    return true;
}

bool TRoomDB::setRoomHash(const int roomId, const QString& hash)
{
    if (roomIDToHash.value(roomId) == hash && (hash.isEmpty() || hashToRoomID.value(hash, -1) == roomId)) {
        return false;
    }
    if (roomIDToHash.contains(roomId)) {
        hashToRoomID.remove(roomIDToHash.take(roomId));
    }
    if (!hash.isEmpty()) {
        if (hashToRoomID.contains(hash)) {
            roomIDToHash.remove(hashToRoomID[hash]);
        }
        hashToRoomID[hash] = roomId;
        roomIDToHash[roomId] = hash;
    }
    return true;
}

qreal TRoomDB::get2DMapZoom(const int areaId) const
{
    auto pA = areas.value(areaId);
    if (!pA) {
        return TMap::scmDefaultXYZoom;
    }
    return pA->get2DMapZoom();
}

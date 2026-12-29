/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2014-2016, 2020-2023, 2025 by Stephen Lyons             *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2025 by Lecker Kebap - Leris@mudlet.org                 *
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


#include "TArea.h"


#include "Host.h"
#include "TRoomDB.h"

#include <QBuffer>

#include <algorithm>
#include <array>
#include <limits>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <vector>

// Previous direction #defines here did not match the DIR_ defines in TRoom.h,
// but as they are stored in the map file they ought not to be redefined without
// a map file change - however the data that was stored - though wrong was not
// actually used internally so we will just fix it and carry on!  We will use
// the (supplimented by the addition of a code for OTHER) DIR_**** values set
// in the top of TRoom.h.
// FIXME: Modify mapper "painter" code to use "exits" rather than deriving the
// same information each time it is run ???

static const QColor defaultLabelForeground(QColor(0, 0, 0));
static const QColor defaultLabelBackground(QColor(0, 0, 0));
static const int kPixmapDataLineSize = 64;

// The span index files y negated. INT_MIN has no negation in an int, so it saturates to INT_MAX, which
// leaves the area's extent one row short of a room at INT_MIN; the extents are ints in the map file.
static int spanIndexY(const int y)
{
    return y == std::numeric_limits<int>::min() ? std::numeric_limits<int>::max() : -y;
}


TArea::TArea(TMap* pMap, TRoomDB* pRDB)
: mpRoomDB(pRDB)
, mpMap(pMap)
, mLast2DMapZoom(TMap::scmDefaultXYZoom)
{
}

TArea::~TArea()
{
    if (!mpRoomDB) {
        return;
    }
    if (!mpRoomDB->mBulkDeletionMode) {
        mpRoomDB->removeArea(this);
    }
}

int TArea::getAreaID()
{
    if (mpRoomDB) {
        return mpRoomDB->getAreaID(this);
    }
    qDebug() << "ERROR: TArea::getAreaID() instance has no mpRoomDB, returning -1 as ID";
    return -1;
}

QList<int> TArea::getRoomsByPosition(int x, int y, int z)
{
    // The grid index already files this area's rooms by cell, so this reads one
    // cell rather than every room in the area - scripts that build maps ask
    // about the neighbouring cells of each new room. A room deleted out from
    // under its area can leave an entry behind until the next calcSpan(), so
    // each one is checked against the room itself:
    QList<int> dL;
    for (const int roomId : mGridIndex.roomsAt(z, x, y)) {
        const TRoom* pR = mpRoomDB->getRoom(roomId);
        if (pR && rooms.contains(roomId) && pR->x() == x && pR->y() == y && pR->z() == z) {
            dL.push_back(roomId);
        }
    }
    // Only used by TLuaInterpreter::getRoomsByPosition(), so might as well sort
    // results
    if (dL.size() > 1) {
        std::sort(dL.begin(), dL.end());
    }
    return dL;
}

QList<std::tuple<int, int, int>> TArea::getCollisionNodes()
{
    std::vector<std::tuple<int, int, int>> locations;
    locations.reserve(rooms.size());
    for (const auto id : std::as_const(rooms)) {
        if (const auto room = mpRoomDB->getRoom(id)) {
            // Stored (z,y,x) so that sorting yields the z, y, x order getCollisionNodes() promises
            locations.emplace_back(room->z(), room->y(), room->x());
        }
    }
    std::sort(locations.begin(), locations.end());

    QList<std::tuple<int, int, int>> problems;
    for (std::size_t i = 1; i < locations.size(); ++i) {
        if (locations[i] != locations[i - 1]) {
            continue;
        }
        const auto& [z, y, x] = locations[i];
        if (problems.isEmpty() || problems.constLast() != std::make_tuple(x, y, z)) {
            problems << std::make_tuple(x, y, z);
        }
    }
    return problems;
}

void TArea::determineAreaExitsOfRoom(int id)
{
    if (!mpRoomDB) {
        return;
    }

    TRoom* pR = mpRoomDB->getRoom(id);
    if (!pR) {
        return;
    }

    mAreaExits.remove(id);
    int exitId = pR->getNorth();
    // The second term in the ifs below looks for exit room id in TArea
    // instance's own list of rooms which will fail (with a -1 if it is NOT in
    // the list and hence the area.
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_NORTH);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getNortheast();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_NORTHEAST);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getEast();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_EAST);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getSoutheast();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_SOUTHEAST);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getSouth();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_SOUTH);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getSouthwest();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_SOUTHWEST);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getWest();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_WEST);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getNorthwest();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_NORTHWEST);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getUp();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_UP);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getDown();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_DOWN);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getIn();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_IN);
        mAreaExits.insert(id, p);
    }
    exitId = pR->getOut();
    if (exitId > 0 && !rooms.contains(exitId)) {
        QPair<int, int> const p = QPair<int, int>(exitId, DIR_OUT);
        mAreaExits.insert(id, p);
    }
    const QMap<QString, int>& specialExits = pR->getSpecialExits();
    if (specialExits.isEmpty()) {
        return;
    }

    const int areaId = getAreaID();
    QMapIterator<QString, int> it(specialExits);
    while (it.hasNext()) {
        it.next();
        TRoom* pO = mpRoomDB->getRoom(it.value());
        if (pO) {
            if (pO->getArea() != areaId) {
                QPair<int, int> const p = QPair<int, int>(pO->getId(), DIR_OTHER);
                mAreaExits.insert(id, p);
            }
        }
    }
}

void TArea::refreshAreaExitsToRoom(int id)
{
    if (!mpRoomDB) {
        return;
    }

    // Rooms with an exit to this one are the only ones whose area exit records
    // can have changed; the map-wide entrance hash finds them without a scan.
    const QList<int> enteringRoomIds = mpRoomDB->getEntranceHash().values(id);
    for (const int enteringRoomId : enteringRoomIds) {
        if (enteringRoomId != id && rooms.contains(enteringRoomId)) {
            determineAreaExitsOfRoom(enteringRoomId);
        }
    }
}

void TArea::determineAreaExits()
{
    mAreaExits.clear();
    QSetIterator<int> itRoom(rooms);
    while (itRoom.hasNext()) {
        const int id = itRoom.next();
        TRoom* pR = mpRoomDB->getRoom(id);
        if (!pR) {
            continue;
        }

        int exitId = pR->getNorth();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_NORTH);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getNortheast();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_NORTHEAST);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getEast();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_EAST);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getSoutheast();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_SOUTHEAST);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getSouth();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_SOUTH);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getSouthwest();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_SOUTHWEST);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getWest();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_WEST);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getNorthwest();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_NORTHWEST);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getUp();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_UP);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getDown();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_DOWN);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getIn();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_IN);
            mAreaExits.insert(id, p);
        }
        exitId = pR->getOut();
        if (exitId > 0 && !rooms.contains(exitId)) {
            QPair<int, int> const p = QPair<int, int>(exitId, DIR_OUT);
            mAreaExits.insert(id, p);
        }
        QMapIterator<QString, int> itSpecialExit(pR->getSpecialExits());
        while (itSpecialExit.hasNext()) {
            itSpecialExit.next();
            TRoom* pO = mpRoomDB->getRoom(itSpecialExit.value());

            if (pO) {
                if (pO->getArea() != getAreaID()) {
                    QPair<int, int> const p = QPair<int, int>(pO->getId(), DIR_OTHER);
                    mAreaExits.insert(id, p);
                }
            }
        }
    }
}

void TArea::addRoom(int id)
{
    TRoom* pR = mpRoomDB->getRoom(id);
    if (pR) {
        if (!rooms.contains(id)) {
            rooms.insert(id);
            bumpRoomsVersion();
            mZLevelIndex.addRoom(id, pR->z());
            mGridIndex.addRoom(id, pR->z(), pR->x(), pR->y());
            if (!pR->customLines.empty()) {
                mCustomLineIndex.addRoom(id, pR->z());
            }
            if (mSpanIndex.addRoom(pR->x(), spanIndexY(pR->y()), pR->z())) {
                publishSpanForZ(pR->z());
            }
            // Rooms here with exits to the new room were treating it as another area's:
            updateLodExitRoomAndEntrances(id);
        } else {
            qDebug() << "TArea::addRoom(" << id << ") No creation! room already exists";
        }
    } else {
        const QString error = tr("roomID=%1 does not exist, can not set properties of a non-existent room!").arg(id);
        mpMap->mpHost->printSystemMessage(error);
    }
}

void TArea::addRooms(const QSet<int>& ids)
{
    bool added = false;
    for (const int id : ids) {
        if (!mpRoomDB->getRoom(id)) {
            const QString error = tr("roomID=%1 does not exist, can not set properties of a non-existent room!").arg(id);
            mpMap->mpHost->printSystemMessage(error);
        } else if (rooms.contains(id)) {
            qDebug() << "TArea::addRooms(" << id << ") No creation! room already exists";
        } else {
            rooms.insert(id);
            added = true;
        }
    }
    if (added) {
        bumpRoomsVersion();
    }
    calcSpan();
}

void TArea::addRoomWithCustomLines(int id, int z)
{
    if (!rooms.contains(id)) {
        // Rooms are read before being handed to an area; calcSpan() picks them up later.
        // Claiming one now could paint another area's room.
        return;
    }
    mCustomLineIndex.addRoom(id, z);
}

void TArea::removeRoomWithCustomLines(int id, int z)
{
    mCustomLineIndex.removeRoom(id, z);
}

void TArea::moveRoom(int id, int fromZ, int fromX, int fromY, int toZ, int toX, int toY)
{
    if (!rooms.contains(id)) {
        // A room that is not in this area has no entries here to move, and
        // adding them would leave the indexes claiming a room they will never
        // be told to drop:
        return;
    }

    mZLevelIndex.moveRoom(id, fromZ, toZ);
    mGridIndex.moveRoom(id, fromZ, fromX, fromY, toZ, toX, toY);
    // moveRoom() adds to the destination unconditionally:
    if (mCustomLineIndex.roomsForZ(fromZ).contains(id)) {
        mCustomLineIndex.moveRoom(id, fromZ, toZ);
    }
    const bool fromExtremesMoved = mSpanIndex.removeRoom(fromX, spanIndexY(fromY), fromZ);
    const bool toExtremesMoved = mSpanIndex.addRoom(toX, spanIndexY(toY), toZ);
    if (fromExtremesMoved) {
        publishSpanForZ(fromZ);
    }
    if (toExtremesMoved) {
        publishSpanForZ(toZ);
    }
    updateLodExitRoomAndEntrances(id);
}

void TArea::publishSpan()
{
    xminForZ.clear();
    xmaxForZ.clear();
    yminForZ.clear();
    ymaxForZ.clear();
    zLevels = mSpanIndex.zLevels();
    for (const int z : zLevels) {
        const TAreaSpanIndex::Extremes extremes = mSpanIndex.extremesForZ(z);
        xminForZ.insert(z, extremes.minX);
        xmaxForZ.insert(z, extremes.maxX);
        yminForZ.insert(z, extremes.minY);
        ymaxForZ.insert(z, extremes.maxY);
    }
    publishOverallSpan();
}

void TArea::publishSpanForZ(int z)
{
    if (mSpanIndex.hasZ(z)) {
        const TAreaSpanIndex::Extremes extremes = mSpanIndex.extremesForZ(z);
        xminForZ.insert(z, extremes.minX);
        xmaxForZ.insert(z, extremes.maxX);
        yminForZ.insert(z, extremes.minY);
        ymaxForZ.insert(z, extremes.maxY);
        if (!zLevels.contains(z)) {
            zLevels.insert(std::lower_bound(zLevels.cbegin(), zLevels.cend(), z), z);
        }
    } else {
        xminForZ.remove(z);
        xmaxForZ.remove(z);
        yminForZ.remove(z);
        ymaxForZ.remove(z);
        zLevels.removeOne(z);
    }
    publishOverallSpan();
}

void TArea::publishOverallSpan()
{
    if (mSpanIndex.empty()) {
        // With no rooms to derive them from, an emptied area keeps whatever
        // extremes it last had:
        return;
    }

    const TAreaSpanIndex::Extremes extremes = mSpanIndex.overallExtremes();
    min_x = extremes.minX;
    max_x = extremes.maxX;
    min_y = extremes.minY;
    max_y = extremes.maxY;
    min_z = mSpanIndex.minZ();
    max_z = mSpanIndex.maxZ();
}

// Rebuilds every index from the area's room set, which is what callers that
// change TArea::rooms wholesale (map loading, the map auditor) rely on.
void TArea::calcSpan()
{
    mSpanIndex.clear();

    // Group the rooms by Z level in a single pass, which is the form mZLevelIndex
    // keeps them in, so it needs no second iteration. Also collect the full z/x/y data
    // so the grid index can be rebuilt at the same time.
    QHash<int, QSet<int>> zToRoomIds;
    QHash<int, QHash<int, QPair<int, int>>> zToRoomXY;
    QHash<int, int> customLineRoomIdToZ;

    QSetIterator<int> itRoom(rooms);
    while (itRoom.hasNext()) {
        const int id = itRoom.next();
        TRoom* pR = mpRoomDB->getRoom(id);
        if (!pR) {
            continue;
        }

        zToRoomIds[pR->z()].insert(id);
        zToRoomXY[pR->z()].insert(id, {pR->x(), pR->y()});
        mSpanIndex.addRoom(pR->x(), spanIndexY(pR->y()), pR->z());
        if (!pR->customLines.empty()) {
            customLineRoomIdToZ.insert(id, pR->z());
        }
    }

    publishSpan();

    mZLevelIndex.replace(std::move(zToRoomIds));
    mGridIndex.rebuild(zToRoomXY);
    mCustomLineIndex.rebuild(customLineRoomIdToZ);
    mLodExitIndex.markDirty();
}

// Must agree with what the renderer drops. An other-area exit (fixed-size marker) or a 2D exit stub
// draws at any zoom, so gives cAlwaysVisibleSpan. positions, if given, answers lookups for this area's rooms.
int TArea::lodExitSpanOfRoom(const TRoom* pR, const QList<LodRoomPos>* positions) const
{
    for (const int direction : pR->exitStubs) {
        if (direction >= DIR_NORTH && direction <= DIR_SOUTHWEST) {
            return TAreaLodExitIndex::cAlwaysVisibleSpan;
        }
    }
    qint64 span = 0;
    const std::array<int, 8> planarExits{pR->getNorth(), pR->getNortheast(), pR->getEast(), pR->getSoutheast(), pR->getSouth(), pR->getSouthwest(), pR->getWest(), pR->getNorthwest()};
    for (const int exitId : planarExits) {
        if (exitId <= 0) {
            continue;
        }
        qint64 exitX = 0;
        qint64 exitY = 0;
        if (positions && exitId < positions->size() && positions->at(exitId).present) {
            const LodRoomPos& pos = positions->at(exitId);
            if (pos.area != pR->getArea()) {
                return TAreaLodExitIndex::cAlwaysVisibleSpan;
            }
            exitX = pos.x;
            exitY = pos.y;
        } else {
            // No table, or the destination is outside this area or dangling; only the room
            // database can tell which. Rare enough on real maps to be worth the lookup.
            const TRoom* pE = mpRoomDB->getRoom(exitId);
            if (!pE) {
                continue;
            }
            if (pE->getArea() != pR->getArea()) {
                return TAreaLodExitIndex::cAlwaysVisibleSpan;
            }
            exitX = pE->x();
            exitY = pE->y();
        }
        // qint64 so a delta between extreme coordinates cannot overflow:
        span = qMax(span, qMax(qAbs(exitX - pR->x()), qAbs(exitY - pR->y())));
    }
    // Saturate: a span too large for an int cannot be skipped by any threshold either.
    return static_cast<int>(qMin<qint64>(span, TAreaLodExitIndex::cAlwaysVisibleSpan));
}

// Only whole-area changes come here, about once per map load; single-room changes re-file that room.
void TArea::rebuildLodExitIndex() const
{
    mLodExitIndex.beginRebuild();

    // A table indexed by room id, not the room database hash: up to eight lookups per room, and on a
    // large area that hash dwarfs any cache. Capped for very sparse ids, where the hash wins.
    int highestRoomId = 0;
    for (const int roomId : rooms) {
        highestRoomId = qMax(highestRoomId, roomId);
    }
    QList<LodRoomPos> positions;
    const qsizetype tableSize = qsizetype{highestRoomId} + 1;
    if (highestRoomId > 0 && tableSize <= 8 * rooms.size() + 1024) {
        positions.resize(tableSize);
    }

    QList<const TRoom*> areaRooms;
    areaRooms.reserve(rooms.size());
    for (const int roomId : rooms) {
        const TRoom* pR = mpRoomDB->getRoom(roomId);
        if (!pR) {
            continue;
        }
        areaRooms.append(pR);
        if (!positions.isEmpty()) {
            positions[roomId] = LodRoomPos{pR->x(), pR->y(), pR->getArea(), true};
        }
    }
    const QList<LodRoomPos>* const pPositions = positions.isEmpty() ? nullptr : &positions;
    for (const TRoom* pR : std::as_const(areaRooms)) {
        mLodExitIndex.insertRoom(pR->getId(), pR->z(), lodExitSpanOfRoom(pR, pPositions));
    }
    mLodExitIndex.endRebuild();
}

void TArea::updateLodExitRoom(const int roomId)
{
    if (mLodExitIndex.needsRebuild()) {
        return;
    }
    const TRoom* pR = rooms.contains(roomId) ? mpRoomDB->getRoom(roomId) : nullptr;
    if (!pR) {
        mLodExitIndex.removeRoom(roomId);
        return;
    }
    mLodExitIndex.updateRoom(roomId, pR->z(), lodExitSpanOfRoom(pR, nullptr));
}

// Rooms with exits here measure them against this room's position. The entrance map finds them
// without a pass over the area; the same exit setters that call this keep it current.
void TArea::refreshLodExitEntrances(const int roomId)
{
    const QMultiHash<int, int>& entrances = mpRoomDB->getEntranceHash();
    for (auto it = entrances.constFind(roomId); it != entrances.constEnd() && it.key() == roomId; ++it) {
        if (it.value() != roomId) {
            updateLodExitRoom(it.value());
        }
    }
}

void TArea::updateLodExitRoomAndEntrances(const int roomId)
{
    if (mLodExitIndex.needsRebuild()) {
        return;
    }
    updateLodExitRoom(roomId);
    refreshLodExitEntrances(roomId);
}

void TArea::dropLodExitRoom(const int roomId)
{
    if (mLodExitIndex.needsRebuild()) {
        return;
    }
    mLodExitIndex.removeRoom(roomId);
}

QList<int> TArea::lodVisibleExitRooms(const int z, const int maxSkippableSpan) const
{
    if (mLodExitIndex.needsRebuild()) {
        rebuildLodExitIndex();
    }
    QList<int> result;
    mLodExitIndex.appendRoomsSpanningBeyond(z, maxSkippableSpan, result);
    return result;
}

qsizetype TArea::lodVisibleExitRoomCount(const int z, const int maxSkippableSpan) const
{
    if (mLodExitIndex.needsRebuild()) {
        rebuildLodExitIndex();
    }
    return mLodExitIndex.roomCountSpanningBeyond(z, maxSkippableSpan);
}

void TArea::removeRoom(int room)
{
    TRoom* pR = mpRoomDB->getRoom(room);
    if (pR && rooms.contains(room)) {
        mZLevelIndex.removeRoom(room, pR->z());
        mGridIndex.removeRoom(room, pR->z(), pR->x(), pR->y());
        mCustomLineIndex.removeRoom(room, pR->z());
        if (mSpanIndex.removeRoom(pR->x(), spanIndexY(pR->y()), pR->z())) {
            publishSpanForZ(pR->z());
        }
    } else if (!pR && rooms.contains(room)) {
        // The indexes are keyed on the room's coordinates, so without the room
        // its entries are stuck here until something calls calcSpan():
        qWarning() << "TArea::removeRoom(" << room << ") the room is no longer in the map, so this area's indexes cannot be updated";
    }
    if (rooms.remove(room)) {
        bumpRoomsVersion();
    }
    mAreaExits.remove(room);
    // Exits here from remaining rooms are left to the remover: TRoomDB::__removeRoom() clears them via
    // the exit setters, TRoom::setArea() refreshes once the new area is set. Here is too early: the
    // room still claims this area.
    dropLodExitRoom(room);
}

// Reconstruct the area exit data in a format that actually makes sense - only
// needed until the TRoom & TArea classes can be restructured to store exits
// using the exit direction as a key and the to room as a value instead of vice-versa
const QMultiMap<int, QPair<QString, int>> TArea::getAreaExitRoomData() const
{
    QMultiMap<int, QPair<QString, int>> results;
    QSet<int> roomsWithOtherAreaSpecialExits;

    QMultiMapIterator<int, QPair<int, int>> itAreaExit = mAreaExits;
    // First parse the normal exits and also find the rooms where there is at
    // least one special area exit
    while (itAreaExit.hasNext()) {
        itAreaExit.next();
        QPair<QString, int> exitData;
        exitData.second = itAreaExit.value().first;
        switch (itAreaExit.value().second) {
        case DIR_NORTH:
            exitData.first = QString("north");
            break;
        case DIR_NORTHEAST:
            exitData.first = QString("northeast");
            break;
        case DIR_NORTHWEST:
            exitData.first = QString("northwest");
            break;
        case DIR_SOUTH:
            exitData.first = QString("south");
            break;
        case DIR_WEST:
            exitData.first = QString("west");
            break;
        case DIR_EAST:
            exitData.first = QString("east");
            break;
        case DIR_SOUTHEAST:
            exitData.first = QString("southeast");
            break;
        case DIR_SOUTHWEST:
            exitData.first = QString("southwest");
            break;
        case DIR_UP:
            exitData.first = QString("up");
            break;
        case DIR_DOWN:
            exitData.first = QString("down");
            break;
        case DIR_IN:
            exitData.first = QString("in");
            break;
        case DIR_OUT:
            exitData.first = QString("out");
            break;
        case DIR_OTHER:
            roomsWithOtherAreaSpecialExits.insert(itAreaExit.key());
            break;
        default:
            qWarning("TArea::getAreaExitRoomData() Warning: unrecognised exit code %i found for exit from room %i to room %i.", itAreaExit.value().second, itAreaExit.key(), itAreaExit.value().first);
        }
        if (!exitData.first.isEmpty()) {
            results.insert(itAreaExit.key(), exitData);
        }
    }
    // Now have to find the special area exits in the rooms where we know there
    // IS one
    QSetIterator<int> itRoomWithOtherAreaSpecialExit = roomsWithOtherAreaSpecialExits;
    while (itRoomWithOtherAreaSpecialExit.hasNext()) {
        const int fromRoomId = itRoomWithOtherAreaSpecialExit.next();
        TRoom* pFromRoom = mpRoomDB->getRoom(fromRoomId);
        if (pFromRoom) {
            QMapIterator<QString, int> itSpecialExit(pFromRoom->getSpecialExits());
            while (itSpecialExit.hasNext()) {
                itSpecialExit.next();
                QPair<QString, int> exitData;
                exitData.first = itSpecialExit.key();
                exitData.second = itSpecialExit.value();
                TRoom* pToRoom = mpRoomDB->getRoom(exitData.second);
                if (pToRoom && mpRoomDB->getArea(pToRoom->getArea()) != this) {
                    // Note that pToRoom->getArea() is misnamed, should be getAreaId() !
                    if (!exitData.first.isEmpty()) {
                        results.insert(fromRoomId, exitData);
                    }
                }
            }
        }
    }
    return results;
}

int TArea::createLabelId() const
{
    if (mMapLabels.isEmpty()) {
        return 0;
    }
    // The keys are sorted: when they fill 0..n-1 the lowest free id is n,
    // otherwise it is the first one out of step
    if (mMapLabels.firstKey() >= 0 && mMapLabels.lastKey() == mMapLabels.size() - 1) {
        return mMapLabels.lastKey() + 1;
    }
    int labelId = 0;
    for (auto it = mMapLabels.lowerBound(0); it != mMapLabels.cend() && it.key() == labelId; ++it) {
        ++labelId;
    }
    return labelId;
}

void TArea::writeJsonArea(QJsonArray& array) const
{
    QJsonObject areaObj;
    const int id = mpRoomDB->getAreaID(const_cast<TArea*>(this));
    areaObj.insert(QLatin1String("id"), static_cast<double>(id));

    const QJsonValue areaNameValue{mpRoomDB->getAreaNamesMap().value(id)};
    areaObj.insert(QLatin1String("name"), areaNameValue);

    if (gridMode) {
        areaObj.insert(QLatin1String("gridMode"), true);
    }

    if (mLast2DMapZoom != TMap::scmDefaultXYZoom) {
        areaObj.insert(QLatin1String("zoom2D"), static_cast<double>(mLast2DMapZoom));
    }

    // Only the parent: isZone follows from it, and is worked out again on reading
    if (zoneAreaRef > 0) {
        areaObj.insert(QLatin1String("parentArea"), static_cast<double>(zoneAreaRef));
    }

    writeJsonUserData(areaObj);

    QList<int> roomList{rooms.begin(), rooms.end()};
    const int roomCount = roomList.count();
    if (roomCount > 1) {
        std::sort(roomList.begin(), roomList.end());
    }
    areaObj.insert(QLatin1String("roomCount"), roomCount);

    QJsonArray roomsArray;
    int currentRoomCount = 0;
    for (auto roomId : roomList) {
        auto pR = mpRoomDB->getRoom(roomId);
        if (pR) {
            ++currentRoomCount;
            pR->writeJsonRoom(roomsArray);
            if (currentRoomCount % 10 == 0) {
                if (mpMap->incrementJsonProgressDialog(true, true, 10)) {
                    // Cancel has been hit - so give up straight away:
                    return;
                }
            }
        }
    }
    if (currentRoomCount % 10 != 0) {
        // Must add on any remainder otherwise the total will be wrong:
        if (mpMap->incrementJsonProgressDialog(true, true, currentRoomCount % 10)) {
            return;
        }
    }
    const QJsonValue roomsValue{roomsArray};
    areaObj.insert(QLatin1String("rooms"), roomsValue);

    // Process the labels after the rooms so that the first area shows something
    // quickly (from the rooms) even if it has a number of labels to do.

    writeJsonLabels(areaObj);
    const QJsonValue areaValue{areaObj};
    array.append(areaValue);
}

std::pair<int, QString> TArea::readJsonArea(const QJsonArray& array, const int areaIndex, QStringList& droppedRoomWarnings)
{
    const QJsonObject areaObj{array.at(areaIndex).toObject()};
    const int id = areaObj.value(QLatin1String("id")).toInt();
    const QString name{areaObj.value(QLatin1String("name")).toString()};
    gridMode = areaObj.value(QLatin1String("gridMode")).toBool();
    // Missing in a map without nesting, and in one saved by a Mudlet that had none
    zoneAreaRef = areaObj.value(QLatin1String("parentArea")).toInt(0);
    readJsonUserData(areaObj.value(QLatin1String("userData")).toObject());
    // An export by an older Mudlet can have the binary format's fallbacks in the user data
    const QString fallbackZoom = mUserData.take(QLatin1String("system.fallback_map2DZoom"));
    const QJsonValue zoomValue{areaObj.value(QLatin1String("zoom2D"))};
    if (zoomValue.isDouble()) {
        set2DMapZoom(zoomValue.toDouble());
    } else if (!fallbackZoom.isEmpty()) {
        // an export by Mudlet 5.0.1 or older after a format 20 binary save holds the zoom only here
        set2DMapZoom(fallbackZoom.toDouble());
    }
    int roomCount = 0;
    for (int roomIndex = 0, total = areaObj.value(QLatin1String("rooms")).toArray().count(); roomIndex < total; ++roomIndex) {
        TRoom* pR = new TRoom(mpRoomDB);
        const int roomId = pR->readJsonRoom(areaObj.value(QLatin1String("rooms")).toArray(), roomIndex, id);
        // This also sets the room id for the TRoom, keeps one whose id is below
        // one for the audit to renumber and frees one whose id is taken:
        if (mpRoomDB->restoreSingleRoom(roomId, pR)) {
            rooms.insert(roomId);
        } else {
            // A missing or non-integer id reads as 0, so a clash on 0 may be with a room the file gives no id:
            const QJsonValue idValue = areaObj.value(QLatin1String("rooms")).toArray().at(roomIndex).toObject().value(QLatin1String("id"));
            if (roomId != 0 && idValue.isDouble() && idValue.toDouble() == roomId) {
                //: Shown when a JSON map file holds two rooms with the same id. %1 is the room id, %2 the id of the area the dropped room was in.
                droppedRoomWarnings.append(
                        tr("[ WARN ]  - The map file has more than one room with id %1, so the one in area %2 has been left out.").arg(QString::number(roomId), QString::number(id)));
            } else {
                //: Shown when a JSON map file holds more than one room whose "id" is missing, not a whole number or 0; only the first is kept. %1 is the id of the area the dropped room was in.
                droppedRoomWarnings.append(tr("[ WARN ]  - The map file has more than one room without a valid id, so one in area %1 has been left out.").arg(QString::number(id)));
            }
        }
        if (++roomCount % 10 == 0) {
            if (mpMap->incrementJsonProgressDialog(false, true, 10)) {
                // Cancel has been hit - so give up straight away:
                return {0, {}};
            }
        }
    }
    if (roomCount % 10 != 0) {
        // Must add on any remainder otherwise the total will be wrong:
        mpMap->incrementJsonProgressDialog(false, true, roomCount % 10);
    }

    if (areaObj.contains(QLatin1String("labels")) && areaObj.value(QLatin1String("labels")).isArray()) {
        readJsonLabels(areaObj);
    }
    // only once the labels have taken the outline colors an older export left here
    dropFileOnlyUserData(mUserData);
    return {id, name};
}

void TArea::writeJsonUserData(QJsonObject& obj) const
{
    QJsonObject userDataObj;
    // A binary save replaces a script's value under these keys, so an import must not apply it to a label or read it back as the zoom
    QMap<QString, QString> userData{mUserData};
    dropFileOnlyUserData(userData);
    if (userData.isEmpty()) {
        // Skip creating a user data array if it will be empty:
        return;
    }
    QMapIterator<QString, QString> itDataItem(userData);
    while (itDataItem.hasNext()) {
        itDataItem.next();
        const QJsonValue userDataValue{itDataItem.value()};
        userDataObj.insert(itDataItem.key(), userDataValue);
    }
    const QJsonValue userDatasValue{userDataObj};
    obj.insert(QLatin1String("userData"), userDatasValue);
}

// The binary format keeps an area's zoom (below format 21) and its labels'
// fonts, outline colors and SVGs as user data under these keys. They mean nothing in
// the live map, and a map file can hold them for labels that no longer exist.
void TArea::dropFileOnlyUserData(QMap<QString, QString>& userData)
{
    // exactly the form a save writes, so "_007" or "_+5" stay a script's own
    const auto labelKey = [](const QString& key, const QLatin1String prefix) {
        if (!key.startsWith(prefix)) {
            return false;
        }
        const QStringView suffix = QStringView(key).mid(prefix.size());
        bool isNumber = false;
        const int labelId = suffix.toInt(&isNumber);
        return isNumber && suffix == QString::number(labelId);
    };
    userData.removeIf([&labelKey](const QMap<QString, QString>::iterator& it) {
        return it.key() == QLatin1String("system.fallback_map2DZoom") || labelKey(it.key(), QLatin1String("system.labelFont_")) || labelKey(it.key(), QLatin1String("system.labelOutlineColor_"))
               || labelKey(it.key(), QLatin1String("system.labelSvg_")) || labelKey(it.key(), QLatin1String("system.labelName_")) || labelKey(it.key(), QLatin1String("system.labelPicture_"));
    });
}

// Takes a userData object and parses all its elements
void TArea::readJsonUserData(const QJsonObject& obj)
{
    if (obj.isEmpty()) {
        // Skip doing anything more if there is nothing to do:
        return;
    }

    for (auto& key : obj.keys()) {
        if (obj.value(key).isString()) {
            mUserData.insert(key, obj.value(key).toString());
        }
    }
}

void TArea::writeJsonLabels(QJsonObject& obj) const
{
    if (mMapLabels.isEmpty()) {
        // No labels in this area - so nothing to do
        return;
    }

    QJsonArray labelArray;
    QMapIterator<int, TMapLabel> itMapLabel(mMapLabels);
    while (itMapLabel.hasNext()) {
        itMapLabel.next();
        if (!itMapLabel.value().temporary) {
            writeJsonLabel(labelArray, itMapLabel.key(), &itMapLabel.value());
            if (mpMap->incrementJsonProgressDialog(true, false, 1)) {
                // Cancel has been hit - so give up straight away:
                return;
            }
        }
    }
    const QJsonValue labelsValue{labelArray};
    obj.insert(QLatin1String("labels"), labelsValue);
}

// obj is the (area) container that contains the label array
void TArea::readJsonLabels(const QJsonObject& obj)
{
    const QJsonArray labelsArray = obj.value(QLatin1String("labels")).toArray();

    if (labelsArray.isEmpty()) {
        // No labels at all in this area
        return;
    }

    for (const auto labelValue : labelsArray) {
        readJsonLabel(labelValue.toObject());
        if (mpMap->incrementJsonProgressDialog(false, false, 1)) {
            // Cancel has been hit - so give up straight away:
            return;
        }
    }
}

void TArea::writeJsonLabel(QJsonArray& array, const int id, const TMapLabel* pLabel) const
{
    QJsonObject labelObj;

    labelObj.insert(QLatin1String("id"), static_cast<double>(id));

    writeJson3DCoordinates(labelObj, QLatin1String("coordinates"), pLabel->pos);

    writeJsonSize(labelObj, QLatin1String("size"), pLabel->size);

    //: Default text if a label is created in mapper with no text
    if (!(pLabel->text.isEmpty() || !pLabel->text.compare(tr("no text")))) {
        // Don't include the text if it is am image:
        const QJsonValue textValue{pLabel->text};
        labelObj.insert(QLatin1String("text"), textValue);
    }

    if (!(pLabel->fgColor.red() == defaultLabelForeground.red() && pLabel->fgColor.green() == defaultLabelForeground.green() && pLabel->fgColor.blue() == defaultLabelForeground.blue()
          && pLabel->fgColor.alpha() == defaultLabelForeground.alpha() && pLabel->bgColor.red() == defaultLabelBackground.red() && pLabel->bgColor.green() == defaultLabelBackground.green()
          && pLabel->bgColor.blue() == defaultLabelBackground.blue() && pLabel->bgColor.alpha() == defaultLabelBackground.alpha())) {
        // For an image the colors are not used and tend to be set to black, if
        // so skip them. Unfortunately because of the way QColour s are
        // assembled the operator== is too picky for our purposes as even the
        // way the colour was put together (color spec type) can make them NOT
        // seem to be the same when we'd think they were...
        QJsonArray colorsArray;
        QJsonObject foregroundColorObj;
        QJsonObject backgroundColorObj;
        TMap::writeJsonColor(foregroundColorObj, pLabel->fgColor);
        TMap::writeJsonColor(backgroundColorObj, pLabel->bgColor);
        const QJsonValue foregroundColorValue{foregroundColorObj};
        const QJsonValue backgroundColorValue{backgroundColorObj};
        colorsArray.append(foregroundColorValue);
        colorsArray.append(backgroundColorValue);
        const QJsonValue colorsValue{colorsArray};
        labelObj.insert(QLatin1String("colors"), colorsValue);
    }

    QList<QByteArray> const pixmapData = convertImageToBase64Data(pLabel->pix);
    QJsonArray imageArray;
    for (auto imageLine : pixmapData) {
        const QJsonValue imageLineValue{imageLine.data()};
        imageArray.append(imageLineValue);
    }
    const QJsonValue imageValue{imageArray};
    labelObj.insert(QLatin1String("image"), imageValue);
    if (!pLabel->svg.isEmpty()) {
        labelObj.insert(QLatin1String("svg"), QString::fromLatin1(pLabel->svg.toBase64()));
    }
    if (!pLabel->name.isEmpty()) {
        labelObj.insert(QLatin1String("name"), pLabel->name);
    }

    // (bool) pLabel->highlight is not saved as it is only used during editing
    labelObj.insert(QLatin1String("showOnTop"), pLabel->showOnTop);
    // Invert the logic here as we are saying "scaled" rather than "unscaled":
    labelObj.insert(QLatin1String("scaledels"), !pLabel->noScaling);

    QJsonObject outlineColorObj;
    TMap::writeJsonColor(outlineColorObj, pLabel->outlineColor);
    labelObj.insert(QLatin1String("outlineColor"), outlineColorObj);

    if (!pLabel->font.family().isEmpty()) {
        QJsonObject fontObj;
        fontObj.insert(QLatin1String("family"), pLabel->font.family());
        fontObj.insert(QLatin1String("pointSize"), pLabel->font.pointSize());
        fontObj.insert(QLatin1String("weight"), pLabel->font.weight());
        fontObj.insert(QLatin1String("italic"), pLabel->font.italic());
        labelObj.insert(QLatin1String("font"), fontObj);
    }

    const QJsonValue labelValue{labelObj};
    array.append(labelValue);
}

void TArea::readJsonLabel(const QJsonObject& labelObj)
{
    TMapLabel label;

    const int labelId = labelObj.value(QLatin1String("id")).toInt();

    label.pos = readJson3DCoordinates(labelObj, QLatin1String("coordinates"));

    label.size = readJsonSize(labelObj, QLatin1String("size"));

    if (labelObj.contains(QLatin1String("text")) && labelObj.value(QLatin1String("text")).isString()) {
        label.text = labelObj.value(QLatin1String("text")).toString();
    }

    if (labelObj.contains(QLatin1String("colors")) && labelObj.value(QLatin1String("colors")).isArray() && labelObj.value(QLatin1String("colors")).toArray().size() == 2) {
        // For an image the colors are not used and tend to be set to black, if
        // so skip them. Unfortunately because of the way QColour s are
        // assembled the operator== is too picky for our purposes as even the
        // way the colour was put together (color spec type) can make them NOT
        // seem to be the same when we'd think they were...
        const QJsonArray colorsArray = labelObj.value(QLatin1String("colors")).toArray();
        label.fgColor = TMap::readJsonColor(colorsArray.at(0).toObject());
        label.bgColor = TMap::readJsonColor(colorsArray.at(1).toObject());
    } else {
        label.fgColor = defaultLabelForeground;
        label.bgColor = defaultLabelBackground;
    }

    QList<QByteArray> pixmapData;
    for (const auto& image : labelObj.value(QLatin1String("image")).toArray()) {
        pixmapData.append(image.toString().toLatin1());
    }
    label.pix = convertBase64DataToImage(pixmapData);
    if (const QByteArray svg = QByteArray::fromBase64(labelObj.value(QLatin1String("svg")).toString().toLatin1()); TMapLabel::usableSvg(svg)) {
        label.svg = svg;
    }
    label.name = labelObj.value(QLatin1String("name")).toString();

    label.showOnTop = labelObj.value(QLatin1String("showOnTop")).toBool();

    label.noScaling = !labelObj.value(QLatin1String("scaledels")).toBool(true);

    const QColor outlineColor = TMap::readJsonColor(labelObj.value(QLatin1String("outlineColor")).toObject());
    if (outlineColor.isValid()) {
        label.outlineColor = outlineColor;
    } else {
        // The field is missing (older Mudlet wrote none) or unreadable: exports
        // after a binary save carried the binary format's copy in the user data
        TMap::restoreLabelOutlineColorFromUserData(label, labelId, mUserData);
    }

    if (labelObj.contains(QLatin1String("font"))) {
        const QJsonObject fontObj = labelObj.value(QLatin1String("font")).toObject();
        label.font = QFont(fontObj.value(QLatin1String("family")).toString(),
                           fontObj.value(QLatin1String("pointSize")).toInt(),
                           fontObj.value(QLatin1String("weight")).toInt(),
                           fontObj.value(QLatin1String("italic")).toBool());
    } else {
        // A default QFont has the application's family, which would give the
        // label a font it never had. Every writer emits a font only for a label
        // with a family, so a font key in the area's user data is an earlier label's.
        label.font = QFont(QString());
    }

    mMapLabels.insert(labelId, label);
}

void TArea::writeTwinValues(QJsonObject& obj, const QString& title, const QPointF& point) const
{
    QJsonArray valueArray;
    valueArray.append(static_cast<double>(point.x()));
    valueArray.append(static_cast<double>(point.y()));
    const QJsonValue valuesValue{valueArray};
    obj.insert(title, valuesValue);
}

void TArea::writeJsonSize(QJsonObject& obj, const QString& title, const QSizeF& size) const
{
    QJsonArray valueArray;
    valueArray.append(static_cast<double>(size.width()));
    valueArray.append(static_cast<double>(size.height()));
    const QJsonValue valuesValue{valueArray};
    obj.insert(title, valuesValue);
}

QSizeF TArea::readJsonSize(const QJsonObject& obj, const QString& title) const
{
    QSizeF size;
    if (!obj.value(title).isArray() || obj.value(title).toArray().size() != 2) {
        return size;
    }

    const QJsonArray valueArray = obj.value(title).toArray();
    if (valueArray.at(0).isDouble()) {
        size.setWidth(valueArray.at(0).toDouble());
    }
    if (valueArray.at(1).isDouble()) {
        size.setHeight(valueArray.at(1).toDouble());
    }
    return size;
}

void TArea::writeJson3DCoordinates(QJsonObject& obj, const QString& title, const QVector3D& vector) const
{
    QJsonArray valueArray;
    valueArray.append(static_cast<double>(vector.x()));
    valueArray.append(static_cast<double>(vector.y()));
    valueArray.append(static_cast<double>(vector.z()));
    const QJsonValue valuesValue{valueArray};
    obj.insert(title, valuesValue);
}

QVector3D TArea::readJson3DCoordinates(const QJsonObject& obj, const QString& title) const
{
    QVector3D position;
    if (!obj.value(title).isArray() || obj.value(title).toArray().size() != 3) {
        return position;
    }

    const QJsonArray valueArray = obj.value(title).toArray();
    if (valueArray.at(0).isDouble()) {
        position.setX(valueArray.at(0).toDouble());
    }
    if (valueArray.at(1).isDouble()) {
        position.setY(valueArray.at(1).toDouble());
    }
    if (valueArray.at(2).isDouble()) {
        position.setZ(valueArray.at(2).toDouble());
    }
    return position;
}

// Serialize a QPixmap in a format that can be conveyed in a text file...
QList<QByteArray> TArea::convertImageToBase64Data(const QPixmap& pixmap) const
{
    QBuffer imageInputBuffer;

    if (!imageInputBuffer.open(QIODevice::WriteOnly)) {
        qWarning() << "TArea::convertImageToBase64Data() ERROR: failed to open image input buffer for writing";
        return {};
    }
    // Go for maximum compression - for the smallest amount of data, the second
    // argument is a const char[] so does not require a QString wrapper:
    pixmap.save(&imageInputBuffer, "PNG", 0);
    QBuffer imageOutputBuffer;
    QByteArray encodedImageArray{imageInputBuffer.buffer().toBase64()};
    imageInputBuffer.close();
    imageOutputBuffer.setBuffer(&encodedImageArray);
    if (!imageOutputBuffer.open(QIODevice::ReadOnly)) {
        qWarning() << "TArea::convertImageToBase64Data() ERROR: failed to open image output buffer for reading";
        return {};
    }

    QList<QByteArray> pixmapArray;
    // Extract the image into lines of bytes (unsigned chars):
    char lineBuffer[kPixmapDataLineSize + 1];
    qint64 bytesRead = kPixmapDataLineSize;
    for (int i = 0, total = imageOutputBuffer.size(); bytesRead == kPixmapDataLineSize && i < total; i += kPixmapDataLineSize) {
        bytesRead = imageOutputBuffer.read(lineBuffer, kPixmapDataLineSize);
        if (bytesRead) {
            lineBuffer[bytesRead] = '\0';
            pixmapArray.append(lineBuffer);
        }
    }

    return pixmapArray;
}

QPixmap TArea::convertBase64DataToImage(const QList<QByteArray>& pixmapArray) const
{
    QByteArray decodedImageArray = QByteArray::fromBase64(pixmapArray.join());
    QPixmap pixmap;
    // Mudlet saves a PNG here. An SVG would be drawn whatever that takes.
    if (QBuffer buffer(&decodedImageArray); buffer.open(QIODevice::ReadOnly) && QImageReader::imageFormat(&buffer).startsWith("svg")) {
        qWarning() << "TArea::convertBase64DataToImage() ERROR - an SVG is not usable as the picture of a label";
        return pixmap;
    }
    if (!pixmap.loadFromData(decodedImageArray)) {
        qWarning() << "TArea::convertBase64DataToImage() ERROR - failed to load pixmap from base64 data, data size:" << decodedImageArray.size() << "bytes";
    }

    return pixmap;
}

QList<int> TArea::getPermanentLabelIds() const
{
    QMapIterator<int, TMapLabel> itLabel(mMapLabels);
    QList<int> permanentLabels;
    while (itLabel.hasNext()) {
        itLabel.next();
        if (!itLabel.value().temporary) {
            permanentLabels.append(itLabel.key());
        }
    }
    return permanentLabels;
}

bool TArea::hasPermanentLabels() const
{
    QMapIterator<int, TMapLabel> itLabel(mMapLabels);
    while (itLabel.hasNext()) {
        itLabel.next();
        if (!itLabel.value().temporary) {
            return true;
        }
    }
    return false;
}

void TArea::set2DMapZoom(const qreal zoom)
{
    if (qIsFinite(zoom) && zoom >= TMap::scmMinXYZoom) {
        mLast2DMapZoom = zoom;
    }
}

void TArea::clean()
{
    if (mIsDirty) {
        determineAreaExits();
        calcSpan();
        mIsDirty = false;
    }
}

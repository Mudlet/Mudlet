/***************************************************************************
 *   Copyright (C) 2026 by Jens Wegener - code@jenswegener.net             *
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

/*
 * Nesting an area keeps its two map file fields in the meaning they have
 * everywhere: zoneAreaRef is the area it is nested in (0 at the top level), and
 * isZone marks an area that has others nested in it. The Lua side is covered by
 * MapAreaHierarchy_spec.lua; these check what lands in the fields.
 */

#include <QSaveFile>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest/QtTest>

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "SettingsTestHelper.h"
#include "TArea.h"
#include "TMap.h"
#include "TRoomDB.h"
#include "mudlet.h"

#include "GroupedTest.h"

class MapAreaNestingTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("MapAreaNesting-Test");

    TMap* map() const { return mpHost->mpMap.data(); }
    TRoomDB* roomDB() const { return mpHost->mpMap->mpRoomDB.get(); }
    TArea* area(const int id) const { return roomDB()->getArea(id); }

    int newArea(const QString& name) const
    {
        const int id = roomDB()->addArea(name);
        Q_ASSERT(id > 0);
        return id;
    }

    bool saveBinaryMap(const QString& fileName) const
    {
        QSaveFile file(fileName);
        if (!file.open(QIODevice::WriteOnly)) {
            return false;
        }
        QDataStream out(&file);
        out.setVersion(QDataStream::Qt_5_12);
        return map()->serialize(out, map()->mDefaultVersion) && file.commit();
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        TestSettings::deleteProfileDirectory(mProfileName);

        auto* hostManager = HostManager::self();
        QVERIFY2(hostManager->addHost(mProfileName, qsl("23"), QString(), QString()), "failed to create the Host");
        mpHost = hostManager->getHost(mProfileName);
        QVERIFY(mpHost);
        QVERIFY(map());
    }

    void cleanupTestCase()
    {
        if (mudlet::self()) {
            TestSettings::deleteProfileDirectory(mProfileName);
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void cleanup()
    {
        for (const int id : roomDB()->getAreaNamesMap().keys()) {
            if (id > 0) {
                roomDB()->removeArea(id);
            }
        }
    }

    void aNewAreaIsNeitherNestedNorAZone()
    {
        const int id = newArea(qsl("Plain"));

        QCOMPARE(area(id)->zoneAreaRef, 0);
        QVERIFY(!area(id)->isZone);
    }

    void nestingMarksTheChildByItsRefAndTheParentAsAZone()
    {
        const int continent = newArea(qsl("Continent"));
        const int zone = newArea(qsl("Zone"));

        QCOMPARE(roomDB()->setAreaParent(zone, continent), TRoomDB::AreaParentResult::Changed);

        QCOMPARE(area(zone)->zoneAreaRef, continent);
        QVERIFY2(!area(zone)->isZone, "the child has nothing nested in it");
        QVERIFY(area(continent)->isZone);
        QCOMPARE(area(continent)->zoneAreaRef, 0);
    }

    void aZoneStaysOneUntilItsLastChildLeaves()
    {
        const int continent = newArea(qsl("Continent"));
        const int first = newArea(qsl("First"));
        const int second = newArea(qsl("Second"));
        roomDB()->setAreaParent(first, continent);
        roomDB()->setAreaParent(second, continent);

        roomDB()->setAreaParent(first, std::nullopt);
        QVERIFY(area(continent)->isZone);
        QCOMPARE(area(first)->zoneAreaRef, 0);

        roomDB()->setAreaParent(second, std::nullopt);
        QVERIFY(!area(continent)->isZone);
    }

    void movingAChildMakesItsNewParentTheZone()
    {
        const int oldParent = newArea(qsl("Old parent"));
        const int newParent = newArea(qsl("New parent"));
        const int child = newArea(qsl("Child"));
        roomDB()->setAreaParent(child, oldParent);

        roomDB()->setAreaParent(child, newParent);

        QVERIFY(!area(oldParent)->isZone);
        QVERIFY(area(newParent)->isZone);
    }

    void aZoneCanItselfBeNested()
    {
        const int continent = newArea(qsl("Continent"));
        const int zone = newArea(qsl("Zone"));
        const int subzone = newArea(qsl("Subzone"));
        roomDB()->setAreaParent(zone, continent);
        roomDB()->setAreaParent(subzone, zone);

        QVERIFY(area(zone)->isZone);
        QCOMPARE(area(zone)->zoneAreaRef, continent);
    }

    void aParentThatOnlyHadANameGetsAnAreaToBeAZone()
    {
        const int named = 4242;
        QVERIFY(roomDB()->setAreaName(named, qsl("Named only")));
        QVERIFY(!area(named));
        const int child = newArea(qsl("Child"));

        QCOMPARE(roomDB()->setAreaParent(child, named), TRoomDB::AreaParentResult::Changed);

        QVERIFY(area(named));
        QVERIFY(area(named)->isZone);
    }

    void theDefaultAreaCannotBeAParent()
    {
        const int child = newArea(qsl("Child"));

        QCOMPARE(roomDB()->setAreaParent(child, -1), TRoomDB::AreaParentResult::DefaultAreaAsParent);
        QCOMPARE(area(child)->zoneAreaRef, 0);
    }

    void deletingAZoneHandsItsChildrenToItsOwnParent()
    {
        const int continent = newArea(qsl("Continent"));
        const int middle = newArea(qsl("Middle"));
        const int child = newArea(qsl("Child"));
        roomDB()->setAreaParent(middle, continent);
        roomDB()->setAreaParent(child, middle);

        QVERIFY(roomDB()->removeArea(middle));

        QCOMPARE(area(child)->zoneAreaRef, continent);
        QVERIFY(area(continent)->isZone);
    }

    void deletingATopLevelZoneLeavesItsChildrenAtTheTopLevel()
    {
        const int continent = newArea(qsl("Continent"));
        const int child = newArea(qsl("Child"));
        roomDB()->setAreaParent(child, continent);

        QVERIFY(roomDB()->removeArea(continent));

        QCOMPARE(area(child)->zoneAreaRef, 0);
        QVERIFY(!area(child)->isZone);
    }

    void deletingAZonesOnlyChildLeavesItNoZone()
    {
        const int continent = newArea(qsl("Continent"));
        const int child = newArea(qsl("Child"));
        roomDB()->setAreaParent(child, continent);

        QVERIFY(roomDB()->removeArea(child));

        QVERIFY2(!area(continent)->isZone, "the deleted child still counted");
    }

    // setAreaParent() refuses a loop, but a map file can hold one
    void aLoopFromAMapFileEndsTheSubtree()
    {
        const int first = newArea(qsl("First"));
        const int second = newArea(qsl("Second"));
        area(first)->zoneAreaRef = second;
        area(second)->zoneAreaRef = first;

        QCOMPARE(roomDB()->getAreaChildren(first, true), QList<int>{second});
        QCOMPARE(roomDB()->getAreaChildren(second, true), QList<int>{first});
    }

    // Left in place, an area later given the missing parent's ID would adopt the child, and a loop is under no top level
    // Neither setAreaParent() nor a map file limits the depth, so walking the subtree must not take a call per level
    void aVeryDeeplyNestedMapIsWalkedWithoutRunningOutOfStack()
    {
        // Deep enough to overflow the small stack the walk is given below with a call per level, and shallow enough
        // for cleanup(), which removes the areas one by one
        constexpr int depth = 5000;
        const int root = newArea(qsl("Root"));
        int parent = root;
        QList<int> expected;
        for (int level = 1; level <= depth; ++level) {
            const int id = root + level;
            auto* pArea = new TArea(map(), roomDB());
            pArea->zoneAreaRef = parent;
            QVERIFY(roomDB()->addArea(pArea, id, qsl("Level %1").arg(level)));
            expected << id;
            parent = id;
        }

        // A thread with a stack of its own size, so that the result does not depend on the platform's default one
        QList<int> subtree;
        QThread* pWalker = QThread::create([this, root, &subtree]() {
            subtree = roomDB()->getAreaChildren(root, true);
        });
        pWalker->setStackSize(128 * 1024);
        pWalker->start();
        QVERIFY(pWalker->wait(30000));
        delete pWalker;
        QCOMPARE(subtree, expected);
    }

    void aMapFilesBrokenParentsAreClearedWhenItIsRead()
    {
        const int orphan = newArea(qsl("Orphan"));
        const int ownParent = newArea(qsl("Own parent"));
        const int first = newArea(qsl("First"));
        const int second = newArea(qsl("Second"));
        area(orphan)->zoneAreaRef = 9999;
        area(ownParent)->zoneAreaRef = ownParent;
        area(first)->zoneAreaRef = second;
        area(second)->zoneAreaRef = first;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(qsl("broken.json"));

        QVERIFY(map()->writeJsonMapFile(path).first);
        QVERIFY(map()->readJsonMapFile(path).first);

        QCOMPARE(area(orphan)->zoneAreaRef, 0);
        QCOMPARE(area(ownParent)->zoneAreaRef, 0);
        // One link of the loop is cut, by ID, and the other kept
        QCOMPARE(area(first)->zoneAreaRef, 0);
        QCOMPARE(area(second)->zoneAreaRef, first);
        QVERIFY(roomDB()->getAreaChildren(std::nullopt, true).contains(second));
    }

    void aBinaryMapsBrokenParentsAreClearedWhenItIsRead()
    {
        const int orphan = newArea(qsl("Orphan"));
        const int ownParent = newArea(qsl("Own parent"));
        const int first = newArea(qsl("First"));
        const int second = newArea(qsl("Second"));
        area(orphan)->zoneAreaRef = 9999;
        area(ownParent)->zoneAreaRef = ownParent;
        area(first)->zoneAreaRef = second;
        area(second)->zoneAreaRef = first;
        // Marked as zones, as a map saved with these parents would have them, so only the repair can clear them
        for (const int id : {ownParent, first, second}) {
            area(id)->isZone = true;
        }
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(qsl("broken.dat"));

        QVERIFY(saveBinaryMap(path));
        QVERIFY(map()->restore(path));

        QCOMPARE(area(orphan)->zoneAreaRef, 0);
        QCOMPARE(area(ownParent)->zoneAreaRef, 0);
        QCOMPARE(area(first)->zoneAreaRef, 0);
        QCOMPARE(area(second)->zoneAreaRef, first);
        const QList<int> reachable = roomDB()->getAreaChildren(std::nullopt, true);
        for (const int id : {orphan, ownParent, first, second}) {
            QVERIFY2(reachable.contains(id), qPrintable(qsl("area %1 is under no top level area").arg(id)));
        }
        QVERIFY(!area(ownParent)->isZone);
        QVERIFY(area(first)->isZone);
        QVERIFY(!area(second)->isZone);
    }

    // An older Mudlet deletes a parent without clearing its children's zoneAreaRef, and a new area can then take
    // the parent's ID; it is not marked as a zone, so the children are not nested in it
    void aBinaryMapIgnoresAParentThatIsNoZone()
    {
        const int reused = newArea(qsl("Reused ID"));
        const int stale = newArea(qsl("Stale child"));
        const int parent = newArea(qsl("Parent"));
        const int child = newArea(qsl("Child"));
        area(stale)->zoneAreaRef = reused;
        QCOMPARE(roomDB()->setAreaParent(child, parent), TRoomDB::AreaParentResult::Changed);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(qsl("reused.dat"));

        QVERIFY(saveBinaryMap(path));
        QVERIFY(map()->restore(path));

        QCOMPARE(area(stale)->zoneAreaRef, 0);
        QVERIFY(!area(reused)->isZone);
        QCOMPARE(area(child)->zoneAreaRef, parent);
        QVERIFY(area(parent)->isZone);
    }

    // An older Mudlet can give a deleted parent's ID to a name that has no rooms yet, which saves no area for it
    void aBinaryMapIgnoresAParentThatIsOnlyAName()
    {
        const int stale = newArea(qsl("Stale child"));
        const int nameOnly = roomDB()->getAreaNamesMap().lastKey() + 1;
        QVERIFY(roomDB()->setAreaName(nameOnly, qsl("Name only")));
        QVERIFY(!area(nameOnly));
        area(stale)->zoneAreaRef = nameOnly;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(qsl("nameonly.dat"));

        QVERIFY(saveBinaryMap(path));
        QVERIFY(map()->restore(path));

        QCOMPARE(area(stale)->zoneAreaRef, 0);
    }

    void aJsonMapStoresTheParentAndTheZonesFollowFromIt()
    {
        const int continent = newArea(qsl("Continent"));
        const int zone = newArea(qsl("Zone"));
        roomDB()->setAreaParent(zone, continent);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(qsl("nesting.json"));

        QVERIFY(map()->writeJsonMapFile(path).first);
        roomDB()->setAreaParent(zone, std::nullopt);
        QVERIFY(map()->readJsonMapFile(path).first);

        QCOMPARE(area(zone)->zoneAreaRef, continent);
        QVERIFY(area(continent)->isZone);
        QVERIFY(!area(zone)->isZone);
    }
};

#include "MapAreaNestingTest.moc"
MUDLET_GROUPED_TEST_MAIN(MapAreaNestingTest)

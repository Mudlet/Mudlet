/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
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
 * A map view opened with createMapView() lists the areas in its own dropdown,
 * so the Lua functions that add, rename or delete an area have to refresh it as
 * well as the mapper's, and move a view off an area that is deleted.
 *
 * The dropdown is private to the view and has no Lua getter, so this cannot be
 * a busted spec.
 *
 * Run with: ctest -R MapViewAreaListTest -V
 */

#include <QApplication>
#include <QComboBox>
#include <QScopeGuard>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest/QtTest>

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "T2DMap.h"
#include "TLuaInterpreter.h"
#include "TMap.h"
#include "TMapView.h"
#include "TMapViewManager.h"
#include "TRoomDB.h"
#include "mudlet.h"

#include "GroupedTest.h"

class MapViewAreaListTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("MapViewAreaList-Test");

    static bool portableMarkerPresent()
    {
        return QFileInfo::exists(qsl("%1/portable.txt").arg(QCoreApplication::applicationDirPath())) || QFileInfo::exists(qsl("%1/.config/mudlet/portable.txt").arg(QDir::homePath()));
    }

    TMap* map() const { return mpHost->mpMap.data(); }
    TRoomDB* roomDB() const { return mpHost->mpMap->mpRoomDB.get(); }
    TMapViewManager* viewManager() const { return mpHost->mpMap->getViewManager(); }
    bool runLua(const QString& code) const { return mpHost->getLuaInterpreter()->compileAndExecuteScript(code); }

    void deleteProfileDirectory() const
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, mProfileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

    int addAreaWithRoom(const QString& name, const int roomId)
    {
        const int areaId = roomDB()->addArea(name);
        if (areaId > 0 && map()->addRoom(roomId)) {
            map()->setRoomArea(roomId, areaId);
            map()->setRoomCoordinates(roomId, 0, 0, 0);
        }
        return areaId;
    }

    TMapView* openView(const int areaId) const
    {
        const auto [viewId, message] = viewManager()->createView(areaId);
        return viewId ? viewManager()->getView(viewId) : nullptr;
    }

    static QStringList areaListOf(TMapView* pView)
    {
        QStringList names;
        if (auto* comboBox = pView->findChild<QComboBox*>()) {
            for (int i = 0; i < comboBox->count(); ++i) {
                names << comboBox->itemText(i);
            }
        }
        return names;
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
        deleteProfileDirectory();

        auto* hostManager = HostManager::self();
        QVERIFY2(hostManager->addHost(mProfileName, qsl("23"), QString(), QString()), "failed to create the Host");
        mpHost = hostManager->getHost(mProfileName);
        QVERIFY(mpHost);
        QVERIFY(map());
        // A Host added without a console gets no view manager from mudlet::addConsoleForNewHost()
        map()->setViewManager(new TMapViewManager(mpHost, map()));
        QVERIFY(viewManager());
    }

    void cleanupTestCase()
    {
        if (mpHost && viewManager()) {
            viewManager()->closeAllViews();
        }
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            deleteProfileDirectory();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void test_luaAreaChangesReachEveryMapView()
    {
        map()->mapClear();
        const int alpha = addAreaWithRoom(qsl("Alpha"), 1);
        const int doomed = addAreaWithRoom(qsl("Doomed"), 2);
        const int old = roomDB()->addArea(qsl("OldName"));
        QVERIFY(alpha > 0 && doomed > 0 && old > 0);

        QPointer<TMapView> alphaView = openView(alpha);
        QPointer<TMapView> doomedView = openView(doomed);
        QVERIFY(alphaView && doomedView);
        QCOMPARE(doomedView->getCurrentAreaId(), doomed);
        QVERIFY(areaListOf(alphaView).contains(qsl("Doomed")));

        QVERIFY(runLua(qsl("assert(addAreaName('NewArea'))")));
        // Relisted once the script has run
        QCoreApplication::processEvents();
        QVERIFY2(areaListOf(alphaView).contains(qsl("NewArea")) && areaListOf(doomedView).contains(qsl("NewArea")), "a view's area list is missing an area added from Lua");
        QVERIFY(runLua(qsl("assert(setAreaName(%1, 'NewName'))").arg(old)));
        for (const auto& view : {alphaView, doomedView}) {
            const QStringList names = areaListOf(view);
            QVERIFY2(names.contains(qsl("NewName")) && !names.contains(qsl("OldName")), qPrintable(qsl("a view's area list missed a rename from Lua: %1").arg(names.join(qsl(", ")))));
        }
        // The rename's redraw goes out first, so as not to be taken for the delete's
        QCoreApplication::processEvents();
        const QSignalSpy repaints(map(), &TMap::signal_areaChanged);
        // By name, as the id it switches views off has to be looked up first
        QVERIFY(runLua(qsl("assert(deleteArea('Doomed'))")));
        QCoreApplication::processEvents();
        // Every view redraws, as one on another area may have had exits into the rooms deleted
        QVERIFY(repaints.contains(QVariantList{-1}));

        QStringList expected{qsl("Alpha"), qsl("NewArea"), qsl("NewName")};
        if (map()->getDefaultAreaShown()) {
            expected << map()->getDefaultAreaName();
        }
        expected.sort(Qt::CaseInsensitive);
        QCOMPARE(areaListOf(alphaView), expected);
        QCOMPARE(areaListOf(doomedView), expected);
        QCOMPARE(alphaView->getCurrentAreaId(), alpha);
        QVERIFY2(doomedView->getCurrentAreaId() != doomed, "the view is still on the deleted area");
        QVERIFY(roomDB()->getAreaNamesMap().contains(doomedView->getCurrentAreaId()));
    }

    // Relisting a view on every call froze the client for seconds on a large map
    void test_aScriptsAreaChangesRelistEveryMapViewOnce()
    {
        map()->mapClear();
        const int alpha = addAreaWithRoom(qsl("Alpha"), 1);
        QVERIFY(alpha > 0);
        QPointer<TMapView> view = openView(alpha);
        QVERIFY(view);
        auto* comboBox = view->findChild<QComboBox*>();
        QVERIFY(comboBox);
        // Each relisting empties the list first
        const QSignalSpy relistings(comboBox->model(), &QAbstractItemModel::rowsRemoved);

        QVERIFY(runLua(qsl("for i = 1, 20 do addAreaName('Batch ' .. i) end for i = 1, 10 do deleteArea('Batch ' .. i) end")));
        QCoreApplication::processEvents();

        QCOMPARE(relistings.count(), 1);
        const QStringList names = areaListOf(view);
        QVERIFY2(names.contains(qsl("Batch 20")) && !names.contains(qsl("Batch 10")), qPrintable(names.join(qsl(", "))));
        QCOMPARE(view->getCurrentAreaId(), alpha);
    }

    // Area names are unique only as written, so two can differ in case alone
    void test_areasWhoseNamesDifferOnlyInCaseAreBothListed()
    {
        map()->mapClear();
        const int upper = addAreaWithRoom(qsl("Forest"), 1);
        const int lower = addAreaWithRoom(qsl("forest"), 2);
        QVERIFY(upper > 0 && lower > 0);

        QPointer<TMapView> view = openView(upper);
        QVERIFY(view);
        const QStringList names = areaListOf(view);
        QVERIFY2(names.contains(qsl("Forest")) && names.contains(qsl("forest")), qPrintable(qsl("the view's area list lost one of them: %1").arg(names.join(qsl(", ")))));
        auto* comboBox = view->findChild<QComboBox*>();
        QVERIFY(comboBox);
        QCOMPARE(comboBox->currentText(), qsl("Forest"));

        emit comboBox->activated(comboBox->findText(qsl("forest")));
        QCOMPARE(view->getCurrentAreaId(), lower);
        emit comboBox->activated(comboBox->findText(qsl("Forest")));
        QCOMPARE(view->getCurrentAreaId(), upper);

        QPointer<TMapView> lowerView = openView(lower);
        QVERIFY(lowerView);
        auto* lowerComboBox = lowerView->findChild<QComboBox*>();
        QVERIFY(lowerComboBox);
        QCOMPARE(lowerComboBox->currentText(), qsl("forest"));
        QCOMPARE(lowerView->getCurrentAreaId(), lower);

        // A view whose area goes falls back to the first listed, which the headless view must pick too
        const int firstTwin = addAreaWithRoom(qsl("aardvark"), 3);
        const int secondTwin = addAreaWithRoom(qsl("Aardvark"), 4);
        const int doomed = addAreaWithRoom(qsl("Zulu"), 5);
        QVERIFY(firstTwin > 0 && secondTwin > 0 && doomed > 0);
        QPointer<TMapView> doomedView = openView(doomed);
        QVERIFY(doomedView);
        QVERIFY(runLua(qsl("assert(deleteArea('Zulu'))")));
        QCOMPARE(doomedView->getCurrentAreaId(), firstTwin);
    }

    // Viewing, a map view's level buttons are off where there is no level with rooms to go to, as the main mapper's are
    void test_aViewsLevelButtonsGoOnlyToLevelsWithRooms()
    {
        map()->mapClear();
        const int areaId = addAreaWithRoom(qsl("Levels"), 1);
        QVERIFY(areaId > 0);
        QVERIFY(map()->addRoom(2));
        map()->setRoomArea(2, areaId);
        map()->setRoomCoordinates(2, 1, 0, 5);
        QPointer<TMapView> view = openView(areaId);
        QVERIFY(view);
        auto* pMap = view->findChild<T2DMap*>();
        QToolButton* pUp = nullptr;
        QToolButton* pDown = nullptr;
        for (QToolButton* pButton : view->findChildren<QToolButton*>()) {
            if (pButton->text() == qsl("+")) {
                pUp = pButton;
            } else if (pButton->text() == qsl("-")) {
                pDown = pButton;
            }
        }
        QVERIFY(pMap && pUp && pDown);
        QVERIFY(pMap->mMapViewOnly);
        pMap->resize(300, 200);

        pMap->grab();
        QCOMPARE(pMap->getZLevel(), 0);
        QVERIFY2(pUp->isEnabled(), "level 5 has a room to go up to");
        QVERIFY2(!pDown->isEnabled(), "nothing below level 0 has rooms");

        pUp->click();
        pMap->grab();
        QCOMPARE(pMap->getZLevel(), 5);
        QVERIFY2(!pUp->isEnabled(), "nothing above level 5 has rooms");
        QVERIFY2(pDown->isEnabled(), "level 0 has a room to go down to");
    }

    // Once the application palette carries a resolve mask, the view's own
    // setPalette() pins it, so the view has to be told when the scheme changes.
    void test_aColourSchemeChangeReachesEveryMapView()
    {
        const QPalette original = QApplication::palette();
        auto restorePalette = qScopeGuard([&original]() {
            QApplication::setPalette(original);
        });
        QApplication::setPalette(QPalette(QColor(10, 20, 30)));

        map()->mapClear();
        const int areaId = addAreaWithRoom(qsl("Colours"), 1);
        QVERIFY(areaId > 0);
        QPointer<TMapView> view = openView(areaId);
        QVERIFY(view);
        QCOMPARE(view->palette().color(QPalette::Window), QColor(10, 20, 30));

        QApplication::setPalette(QPalette(QColor(200, 210, 220)));
        map()->refreshMapperColours();

        QCOMPARE(view->palette().color(QPalette::Window), QColor(200, 210, 220));
    }
};

#include "MapViewAreaListTest.moc"
MUDLET_GROUPED_TEST_MAIN(MapViewAreaListTest)

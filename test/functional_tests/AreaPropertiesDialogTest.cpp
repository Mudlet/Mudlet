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
 * dlgAreaProperties chooses the area an area is nested in: which areas it offers, what OK nests, and that a choice the
 * map no longer allows by OK, as scripts changed it meanwhile, is refused rather than kept.
 */

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QtTest>

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "TArea.h"
#include "TMap.h"
#include "TRoomDB.h"
#include "dlgAreaProperties.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class AreaPropertiesDialogTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("AreaPropertiesDialog-Test");
    int mContinentId = 0;
    int mZoneId = 0;
    QPointer<dlgAreaProperties> mpDialog;

    static bool portableMarkerPresent()
    {
        return QFileInfo::exists(qsl("%1/portable.txt").arg(QCoreApplication::applicationDirPath())) || QFileInfo::exists(qsl("%1/.config/mudlet/portable.txt").arg(QDir::homePath()));
    }

    TMap* map() const { return mpHost->mpMap.data(); }
    TRoomDB* roomDB() const { return mpHost->mpMap->mpRoomDB.get(); }

    void deleteProfileDirectory() const
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, mProfileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

    // A zone inside a continent
    void buildMap()
    {
        map()->mapClear();
        mContinentId = roomDB()->addArea(qsl("Continent"));
        mZoneId = roomDB()->addArea(qsl("Zone"));
        QVERIFY(mContinentId > 0 && mZoneId > 0);
        QCOMPARE(roomDB()->setAreaParent(mZoneId, mContinentId), TRoomDB::AreaParentResult::Changed);
    }

    dlgAreaProperties* openDialog()
    {
        mpDialog = new dlgAreaProperties(map(), mZoneId);
        return mpDialog;
    }

    QComboBox* parentList() const { return mpDialog->findChild<QComboBox*>(qsl("areaPropertiesParent")); }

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
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory();

        auto* hostManager = HostManager::self();
        QVERIFY2(hostManager->addHost(mProfileName, qsl("23"), QString(), QString()), "failed to create the Host");
        mpHost = hostManager->getHost(mProfileName);
        QVERIFY(mpHost);
        QVERIFY(map());
    }

    // The dialog deletes itself on close, which may already be queued
    void cleanup()
    {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        delete mpDialog.data();
    }

    void cleanupTestCase()
    {
        if (mudlet::self()) {
            deleteProfileDirectory();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // Says what it was told on OK, answering the message box from its own event loop
    QString textOfTheMessageOnOk()
    {
        QString told;
        QTimer answer;
        answer.setInterval(20ms);
        connect(&answer, &QTimer::timeout, this, [&]() {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                told = box->text();
                answer.stop();
                box->accept();
            }
        });
        answer.start();
        mpDialog->accept();
        return told;
    }

    // The area deleted, and another made under its ID, while the dialog is open: that one is not the area edited
    void okNestsNothingOnceTheAreaIsReplaced()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        openDialog();
        mpDialog->show();
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        QVERIFY(roomDB()->removeArea(mZoneId));
        QVERIFY(roomDB()->addArea(mZoneId, qsl("Another zone")));

        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.contains(qsl("changed")), qPrintable(told));
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::nullopt);
    }

    // The area deleted while the dialog is open: the choice has nowhere to go, and the player is told so
    void okSaysSoOnceTheAreaIsDeleted()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        openDialog();
        mpDialog->show();
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        QVERIFY(roomDB()->removeArea(mZoneId));

        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.contains(qsl("deleted")), qPrintable(told));
        QVERIFY(!mpDialog || !mpDialog->isVisible());
    }

    // As setAreaParent() is refused while a map is loaded or saved, so is OK, and the choice stays for later
    void okWaitsWhileTheMapIsLoadedOrSaved()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        openDialog();
        mpDialog->show();
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        QString told;
        {
            const TMap::MapOperationScope operation(map());
            told = textOfTheMessageOnOk();
        }

        QVERIFY2(told.contains(qsl("loaded or saved")), qPrintable(told));
        QVERIFY(mpDialog && mpDialog->isVisible());
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::optional<int>(mContinentId));

        mpDialog->accept();
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::optional<int>(islandId));
    }

    // Nothing chosen, nothing lost: OK closes without a message, whatever happened to the area meanwhile
    void okOnAnUntouchedDialogSaysNothingOnceTheAreaIsDeleted()
    {
        buildMap();
        openDialog();
        mpDialog->show();
        QVERIFY(roomDB()->removeArea(mZoneId));

        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.isEmpty(), qPrintable(told));
        QVERIFY(!mpDialog || !mpDialog->isVisible());
    }

    // An area made with Create has only a name until it has rooms, and a group such as a continent may never have any:
    // it can be nested, and be a parent, all the same
    void anAreaWithOnlyANameCanBeNested()
    {
        buildMap();
        const int groupId = mZoneId + 10;
        QVERIFY(roomDB()->setAreaName(groupId, qsl("Group")));
        QVERIFY(!roomDB()->getArea(groupId));
        mpDialog = new dlgAreaProperties(map(), groupId);
        QVERIFY(parentList());
        parentList()->setCurrentIndex(parentList()->findData(mContinentId));
        mpDialog->accept();
        QCOMPARE(roomDB()->getAreaParent(groupId), std::optional<int>(mContinentId));
    }

    // Any area can be the parent but the area itself, the ones inside it, which would make a loop, and the default
    // area; the one it is in is chosen
    void theParentAreaListOffersOnlyAreasThatMakeNoLoop()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        const int villageId = roomDB()->addArea(qsl("Village"));
        QCOMPARE(roomDB()->setAreaParent(villageId, mZoneId), TRoomDB::AreaParentResult::Changed);
        openDialog();
        QComboBox* pParent = parentList();
        QVERIFY(pParent);
        QStringList offered;
        for (int i = 0; i < pParent->count(); ++i) {
            offered << pParent->itemText(i);
        }
        QCOMPARE(offered, (QStringList{qsl("(none, top level)"), qsl("Continent"), qsl("Island")}));
        QCOMPARE(pParent->currentData().toInt(), mContinentId);
        QCOMPARE(pParent->findData(islandId), 2);
        QCOMPARE(pParent->accessibleName(), qsl("Parent area"));
    }

    void okNestsTheAreaInTheParentChosenOrPutsItAtTheTop()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        openDialog();
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        mpDialog->accept();
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::optional<int>(islandId));

        cleanup();
        openDialog();
        parentList()->setCurrentIndex(0);
        mpDialog->accept();
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::nullopt);
    }

    // The area selectors list nested areas under their parent, so a new parent has to reach them
    void okRefreshesTheAreaSelectorsOnlyWhenTheParentChanges()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        QSignalSpy areaListSpy(map(), &TMap::signal_areaListChanged);
        openDialog();
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        mpDialog->accept();
        QCoreApplication::processEvents();
        QCOMPARE(areaListSpy.count(), 1);

        cleanup();
        openDialog();
        mpDialog->accept();
        QCoreApplication::processEvents();
        QCOMPARE(areaListSpy.count(), 1);
    }

    // The default area holds the rooms of no area and cannot be nested, so it has nothing to edit
    void theDefaultAreaOffersNoParent()
    {
        buildMap();
        mpDialog = new dlgAreaProperties(map(), -1);
        QVERIFY(!parentList());
        auto* pButtons = mpDialog->findChild<QDialogButtonBox*>(qsl("areaPropertiesButtons"));
        QVERIFY(pButtons && pButtons->button(QDialogButtonBox::Close) && !pButtons->button(QDialogButtonBox::Ok));
    }

    // A script may move the area chosen inside this one while the dialog is open: OK then refuses it rather than make a
    // loop, and says why
    void okRefusesAParentMovedInsideTheAreaMeanwhile()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        openDialog();
        mpDialog->show();
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        QCOMPARE(roomDB()->setAreaParent(islandId, mZoneId), TRoomDB::AreaParentResult::Changed);
        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.contains(qsl("Island")) && told.contains(qsl("inside")), qPrintable(told));
        QVERIFY(mpDialog->isVisible());
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::optional<int>(mContinentId));
    }

    // The parent chosen deleted, and another area made under its ID, while the dialog is open: that one is not the
    // area the list named, so OK refuses it
    void okRefusesAParentDeletedMeanwhile()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        openDialog();
        mpDialog->show();
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        QVERIFY(roomDB()->removeArea(islandId));
        QVERIFY(roomDB()->addArea(islandId, qsl("Swamp")));
        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.contains(qsl("Island")) && told.contains(qsl("deleted")), qPrintable(told));
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::optional<int>(mContinentId));
    }

    // Left alone, the parent row keeps whatever the area is in by OK, though a script moved it meanwhile
    void okOnAnUntouchedParentKeepsWhereAScriptMovedTheArea()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        openDialog();
        QCOMPARE(roomDB()->setAreaParent(mZoneId, islandId), TRoomDB::AreaParentResult::Changed);
        mpDialog->accept();
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::optional<int>(islandId));
    }

    // A map loaded while the dialog is open has other areas under these IDs: the parent chosen is not nested in either
    void okNestsNothingOnceTheMapIsReplaced()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        openDialog();
        mpDialog->show();
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        map()->mapClear();
        QVERIFY(roomDB()->addArea(mZoneId, qsl("Another zone")));
        QVERIFY(roomDB()->addArea(islandId, qsl("Another island")));
        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.contains(qsl("replaced")), qPrintable(told));
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::nullopt);
    }
};

#include "AreaPropertiesDialogTest.moc"
MUDLET_GROUPED_TEST_MAIN(AreaPropertiesDialogTest)

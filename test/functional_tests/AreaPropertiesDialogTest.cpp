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
 * dlgAreaProperties edits one area's values for the fields its map defines (TAreaFields): what it shows for each, what
 * OK keeps, and that a value it cannot keep stops OK rather than being written or lost; and what it shows of how much
 * of the area is mapped.
 */

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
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
#include "TAreaFields.h"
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
    TArea* zone() const { return roomDB()->getArea(mZoneId); }

    void deleteProfileDirectory() const
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, mProfileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

    // A zone inside a continent, and a field of each type
    void buildMap(const bool withFields = true)
    {
        map()->mapClear();
        mContinentId = roomDB()->addArea(qsl("Continent"));
        mZoneId = roomDB()->addArea(qsl("Zone"));
        QVERIFY(mContinentId > 0 && mZoneId > 0);
        QCOMPARE(roomDB()->setAreaParent(mZoneId, mContinentId), TRoomDB::AreaParentResult::Changed);
        QMap<QString, TAreaFields::Field> fields;
        if (withFields) {
            fields.insert(qsl("levelRange"), TAreaFields::Field{qsl("levelRange"), qsl("Level range"), TAreaFields::Type::Range, true, {}});
            fields.insert(qsl("noMagic"), TAreaFields::Field{qsl("noMagic"), qsl("No magic"), TAreaFields::Type::YesNo, true, {}});
            fields.insert(qsl("population"), TAreaFields::Field{qsl("population"), qsl("Population"), TAreaFields::Type::Number, false, {}});
            fields.insert(qsl("terrain"), TAreaFields::Field{qsl("terrain"), qsl("Terrain"), TAreaFields::Type::Choice, false, {qsl("forest"), qsl("swamp")}});
        }
        TAreaFields::setFields(*map(), fields);
    }

    dlgAreaProperties* openDialog()
    {
        mpDialog = new dlgAreaProperties(map(), mZoneId);
        return mpDialog;
    }

    QWidget* editorFor(const QString& key) const
    {
        for (QWidget* pEditor : mpDialog->findChildren<QWidget*>(qsl("areaPropertiesField"))) {
            if (pEditor->property("areaField").toString() == key) {
                return pEditor;
            }
        }
        return nullptr;
    }
    QLineEdit* lineFor(const QString& key) const { return qobject_cast<QLineEdit*>(editorFor(key)); }
    QComboBox* listFor(const QString& key) const { return qobject_cast<QComboBox*>(editorFor(key)); }
    QComboBox* parentList() const { return mpDialog->findChild<QComboBox*>(qsl("areaPropertiesParent")); }
    QString shown(const QString& objectName) const
    {
        const auto* pLabel = mpDialog->findChild<QLabel*>(objectName);
        return pLabel ? pLabel->text() : qsl("(no %1)").arg(objectName);
    }

    // Two zone rooms, three exits in them not mapped yet, a way out to the continent and back, and a way in from an
    // island that does not lead back
    int buildMappedZone()
    {
        buildMap(false);
        const int islandId = roomDB()->addArea(qsl("Island"));
        const QList<std::pair<int, int>> rooms{{1, mZoneId}, {2, mZoneId}, {3, mContinentId}, {4, islandId}};
        for (const auto& [roomId, areaId] : rooms) {
            if (!map()->addRoom(roomId) || !map()->setRoomArea(roomId, areaId)) {
                return 0;
            }
        }
        map()->setExit(1, 2, DIR_EAST);
        map()->setExit(2, 1, DIR_WEST);
        map()->setExit(2, 3, DIR_EAST);
        map()->setExit(3, 2, DIR_WEST);
        roomDB()->getRoom(4)->setSpecialExit(1, qsl("swim ashore"));
        map()->updateArea(islandId);
        roomDB()->getRoom(1)->setExitStub(DIR_NORTH, true);
        roomDB()->getRoom(1)->setExitStub(DIR_SOUTH, true);
        roomDB()->getRoom(2)->setExitStub(DIR_UP, true);
        return islandId;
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

    void aMapWithNoFieldsSaysHowToDefineThem()
    {
        buildMap(false);
        auto* pDialog = openDialog();
        QCOMPARE(pDialog->fieldCount(), 0);
        auto* pNone = pDialog->findChild<QLabel*>(qsl("areaPropertiesNoFields"));
        QVERIFY(pNone);
        QVERIFY(pNone->text().contains(qsl("setMapAreaFields")));
    }

    void eachFieldShowsTheAreasOwnValue()
    {
        buildMap();
        zone()->mUserData = {{qsl("levelRange"), qsl("10-20")}, {qsl("noMagic"), qsl("false")}, {qsl("population"), qsl("1200")}, {qsl("terrain"), qsl("swamp")}};
        openDialog();
        QCOMPARE(mpDialog->fieldCount(), 4);
        QCOMPARE(lineFor(qsl("levelRange"))->text(), qsl("10-20"));
        QCOMPARE(lineFor(qsl("population"))->text(), qsl("1200"));
        QCOMPARE(listFor(qsl("noMagic"))->currentData().toString(), qsl("false"));
        QCOMPARE(listFor(qsl("terrain"))->currentText(), qsl("swamp"));
        QCOMPARE(lineFor(qsl("levelRange"))->accessibleName(), qsl("Level range"));
    }

    // An inherited field the zone has no value for shows what it takes from the continent, and where from
    void anInheritedFieldShowsTheParentAreasValue()
    {
        buildMap();
        roomDB()->getArea(mContinentId)->mUserData = {{qsl("levelRange"), qsl("1-50")}, {qsl("noMagic"), qsl("true")}};
        openDialog();
        QCOMPARE(lineFor(qsl("levelRange"))->text(), QString());
        QCOMPARE(lineFor(qsl("levelRange"))->placeholderText(), qsl("1-50 (from Continent)"));
        QCOMPARE(listFor(qsl("noMagic"))->currentText(), qsl("(from Continent: Yes)"));
        QVERIFY(!listFor(qsl("noMagic"))->currentData().isValid());
    }

    void okKeepsWhatWasEnteredAndRemovesWhatWasEmptied()
    {
        buildMap();
        zone()->mUserData = {{qsl("population"), qsl("1200")}, {qsl("other"), qsl("left alone")}};
        openDialog();
        lineFor(qsl("levelRange"))->setText(qsl(" 10-20 "));
        lineFor(qsl("population"))->clear();
        listFor(qsl("noMagic"))->setCurrentIndex(listFor(qsl("noMagic"))->findData(qsl("true")));
        listFor(qsl("terrain"))->setCurrentText(qsl("forest"));
        mpDialog->accept();

        QCOMPARE(zone()->mUserData,
                 (QMap<QString, QString>{{qsl("levelRange"), qsl("10-20")}, {qsl("noMagic"), qsl("true")}, {qsl("terrain"), qsl("forest")}, {qsl("other"), qsl("left alone")}}));
    }

    // Nothing is written while one value does not fit: the player is told which, and the dialog stays open
    void okRefusesAValueThatDoesNotFitAndKeepsNothing()
    {
        buildMap();
        openDialog();
        mpDialog->show();
        lineFor(qsl("population"))->setText(qsl("many"));
        lineFor(qsl("levelRange"))->setText(qsl("10-20"));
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

        QVERIFY2(told.contains(qsl("Population")), qPrintable(told));
        QVERIFY(mpDialog->isVisible());
        QVERIFY(zone()->mUserData.isEmpty());
    }

    // A script's value that does not fit is kept as it is while it is left alone, so opening the dialog and pressing OK
    // changes nothing
    void aValueThatDoesNotFitIsKeptWhileUnchanged()
    {
        buildMap();
        zone()->mUserData = {{qsl("population"), qsl("lots")}, {qsl("terrain"), qsl("mountains")}};
        openDialog();
        QCOMPARE(lineFor(qsl("population"))->text(), qsl("lots"));
        QCOMPARE(listFor(qsl("terrain"))->currentText(), qsl("mountains"));
        mpDialog->accept();
        QCOMPARE(zone()->mUserData, (QMap<QString, QString>{{qsl("population"), qsl("lots")}, {qsl("terrain"), qsl("mountains")}}));
    }

    // OK on a row nobody touched leaves its text as the area had it, to the byte, though the dialog would write it
    // otherwise: without the spaces, and "true" for "yes"
    void anUntouchedValueIsKeptExactly()
    {
        buildMap();
        zone()->mUserData = {{qsl("population"), qsl(" 1200 ")}, {qsl("noMagic"), qsl("yes")}};
        openDialog();
        mpDialog->accept();
        QCOMPARE(zone()->mUserData, (QMap<QString, QString>{{qsl("population"), qsl(" 1200 ")}, {qsl("noMagic"), qsl("yes")}}));
    }

    // An entered value is kept in the form setAreaFieldValue() gives it, so a script reads the same text either way
    void anEnteredValueIsKeptAsTheLuaApiKeepsIt()
    {
        buildMap();
        openDialog();
        lineFor(qsl("population"))->setText(qsl("1e3"));
        lineFor(qsl("levelRange"))->setText(qsl("10 - 20"));
        listFor(qsl("noMagic"))->setCurrentIndex(listFor(qsl("noMagic"))->findData(qsl("true")));
        mpDialog->accept();

        QCOMPARE(zone()->mUserData, (QMap<QString, QString>{{qsl("population"), qsl("1000")}, {qsl("levelRange"), qsl("10-20")}, {qsl("noMagic"), qsl("true")}}));
    }

    // What OK keeps is redrawn, as a value set by setAreaFieldValue() is; nothing kept leaves the drawing alone
    void okRedrawsTheAreaOnlyWhenItKeptSomething()
    {
        buildMap();
        openDialog();
        const quint64 untouched = map()->appearanceRevision();
        mpDialog->accept();
        QCOMPARE(map()->appearanceRevision(), untouched);

        openDialog();
        lineFor(qsl("population"))->setText(qsl("1200"));
        const quint64 beforeOk = map()->appearanceRevision();
        mpDialog->accept();
        QVERIFY2(map()->appearanceRevision() > beforeOk, "keeping a value left the area as it was drawn");
    }

    void aTextValueKeepsItsSpaces()
    {
        buildMap();
        TAreaFields::setFields(*map(), {{qsl("notes"), TAreaFields::Field{qsl("notes"), qsl("Notes"), TAreaFields::Type::Text, false, {}}}});
        openDialog();
        lineFor(qsl("notes"))->setText(qsl("  indented"));
        mpDialog->accept();

        QCOMPARE(zone()->mUserData, (QMap<QString, QString>{{qsl("notes"), qsl("  indented")}}));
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
    void okWritesNothingOnceTheAreaIsReplaced()
    {
        buildMap();
        openDialog();
        mpDialog->show();
        lineFor(qsl("population"))->setText(qsl("1200"));
        QVERIFY(roomDB()->removeArea(mZoneId));
        QVERIFY(roomDB()->addArea(mZoneId, qsl("Another zone")));

        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.contains(qsl("changed")), qPrintable(told));
        QVERIFY(zone()->mUserData.isEmpty());
    }

    // The area deleted while the dialog is open: the edits have nowhere to go, and the player is told so
    void okSaysSoOnceTheAreaIsDeleted()
    {
        buildMap();
        openDialog();
        mpDialog->show();
        lineFor(qsl("population"))->setText(qsl("1200"));
        QVERIFY(roomDB()->removeArea(mZoneId));

        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.contains(qsl("deleted")), qPrintable(told));
        QVERIFY(!mpDialog || !mpDialog->isVisible());
    }

    // As setAreaFieldValue() is refused while a map is loaded or saved, so is OK, and the edits stay for later
    void okWaitsWhileTheMapIsLoadedOrSaved()
    {
        buildMap();
        openDialog();
        mpDialog->show();
        lineFor(qsl("population"))->setText(qsl("1200"));
        QString told;
        {
            const TMap::MapOperationScope operation(map());
            told = textOfTheMessageOnOk();
        }

        QVERIFY2(told.contains(qsl("loaded or saved")), qPrintable(told));
        QVERIFY(mpDialog && mpDialog->isVisible());
        QVERIFY(zone()->mUserData.isEmpty());

        mpDialog->accept();
        QCOMPARE(zone()->mUserData, (QMap<QString, QString>{{qsl("population"), qsl("1200")}}));
    }

    // Deleted and named anew under its ID, the area is still listed, so it was changed rather than deleted
    void okSaysTheAreaChangedOnceItIsNamedAnewUnderItsId()
    {
        buildMap();
        openDialog();
        mpDialog->show();
        lineFor(qsl("population"))->setText(qsl("1200"));
        QVERIFY(roomDB()->removeArea(mZoneId));
        QVERIFY(roomDB()->setAreaName(mZoneId, qsl("Another zone")));
        QVERIFY(!roomDB()->getArea(mZoneId));

        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.contains(qsl("changed")), qPrintable(told));
    }

    // Nothing typed, nothing lost: OK closes without a message, whatever happened to the area meanwhile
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

    // The fields defined anew while the dialog is open: its rows were checked against the old ones
    void okWritesNothingOnceTheFieldsAreRedefined()
    {
        buildMap();
        openDialog();
        mpDialog->show();
        lineFor(qsl("population"))->setText(qsl("1200"));
        TAreaFields::setFields(*map(), {{qsl("population"), TAreaFields::Field{qsl("population"), qsl("Population"), TAreaFields::Type::Choice, false, {qsl("few"), qsl("many")}}}});

        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.contains(qsl("changed")), qPrintable(told));
        QVERIFY(zone()->mUserData.isEmpty());
    }

    // A map loaded or deleted while the dialog is open may hold an area of the same ID, which is another area: OK
    // writes nothing to it, and says so
    void okWritesNothingOnceTheMapIsReplaced()
    {
        buildMap();
        openDialog();
        mpDialog->show();
        lineFor(qsl("population"))->setText(qsl("1200"));
        map()->mapClear();
        QVERIFY(roomDB()->addArea(mZoneId, qsl("Another zone")));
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

        QVERIFY2(told.contains(qsl("replaced")), qPrintable(told));
        QVERIFY(zone()->mUserData.isEmpty());
        QVERIFY(!mpDialog || !mpDialog->isVisible());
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

    // Nesting needs no fields, so a map without any still offers it, with OK to keep it
    void aMapWithNoFieldsStillOffersTheParentArea()
    {
        buildMap(false);
        const int islandId = roomDB()->addArea(qsl("Island"));
        openDialog();
        QVERIFY(parentList());
        QVERIFY(parentList()->isVisibleTo(mpDialog));
        auto* pButtons = mpDialog->findChild<QDialogButtonBox*>(qsl("areaPropertiesButtons"));
        QVERIFY(pButtons && pButtons->button(QDialogButtonBox::Ok));
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        mpDialog->accept();
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::optional<int>(islandId));
    }

    // The default area holds the rooms of no area and cannot be nested, so it has nothing to edit without fields
    void theDefaultAreaOffersNoParent()
    {
        buildMap(false);
        mpDialog = new dlgAreaProperties(map(), -1);
        QVERIFY(!parentList());
        auto* pButtons = mpDialog->findChild<QDialogButtonBox*>(qsl("areaPropertiesButtons"));
        QVERIFY(pButtons && pButtons->button(QDialogButtonBox::Close) && !pButtons->button(QDialogButtonBox::Ok));
    }

    // What an inherited field would take follows the parent chosen, before OK; choosing it writes no value
    void anInheritedFieldFollowsTheParentChosen()
    {
        buildMap();
        roomDB()->getArea(mContinentId)->mUserData = {{qsl("levelRange"), qsl("1-50")}, {qsl("noMagic"), qsl("true")}};
        const int islandId = roomDB()->addArea(qsl("Island"));
        roomDB()->getArea(islandId)->mUserData = {{qsl("levelRange"), qsl("5-10")}};
        openDialog();
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        QCOMPARE(lineFor(qsl("levelRange"))->placeholderText(), qsl("5-10 (from Island)"));
        QCOMPARE(listFor(qsl("noMagic"))->currentText(), qsl("(not set)"));
        parentList()->setCurrentIndex(0);
        QCOMPARE(lineFor(qsl("levelRange"))->placeholderText(), qsl("e.g. 10-20"));
        parentList()->setCurrentIndex(parentList()->findData(mContinentId));
        QCOMPARE(listFor(qsl("noMagic"))->currentText(), qsl("(from Continent: Yes)"));

        parentList()->setCurrentIndex(parentList()->findData(islandId));
        mpDialog->accept();
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::optional<int>(islandId));
        QVERIFY(zone()->mUserData.isEmpty());
    }

    // A script may move the area chosen inside this one while the dialog is open: OK then refuses it rather than make a
    // loop, says why, and keeps nothing else either
    void okRefusesAParentMovedInsideTheAreaMeanwhile()
    {
        buildMap();
        const int islandId = roomDB()->addArea(qsl("Island"));
        openDialog();
        mpDialog->show();
        parentList()->setCurrentIndex(parentList()->findData(islandId));
        lineFor(qsl("population"))->setText(qsl("1200"));
        QCOMPARE(roomDB()->setAreaParent(islandId, mZoneId), TRoomDB::AreaParentResult::Changed);
        const QString told = textOfTheMessageOnOk();

        QVERIFY2(told.contains(qsl("Island")) && told.contains(qsl("inside")), qPrintable(told));
        QVERIFY(mpDialog->isVisible());
        QCOMPARE(roomDB()->getAreaParent(mZoneId), std::optional<int>(mContinentId));
        QVERIFY(zone()->mUserData.isEmpty());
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

    void itShowsHowMuchOfTheAreaIsMapped()
    {
        QVERIFY(buildMappedZone() > 0);
        openDialog();
        QCOMPARE(shown(qsl("areaPropertiesRooms")), qsl("2"));
        QCOMPARE(shown(qsl("areaPropertiesUnexplored")), qsl("3 in 2 room(s)"));
    }

    // Sorted by name; a one-way link counts only the way it goes. Without a translation loaded the plurals read "(s)"
    void itShowsTheNeighbouringAreasAndTheWaysOutAndIn()
    {
        QVERIFY(buildMappedZone() > 0);
        openDialog();
        const QString neighbours = qsl("Continent (1 way(s) out, 1 way(s) in)\nIsland (1 way(s) in)");
        QCOMPARE(shown(qsl("areaPropertiesNeighbours")), neighbours);
        // The words beside it name it to a screen reader
        auto* pValue = mpDialog->findChild<QLabel*>(qsl("areaPropertiesNeighbours"));
        const QList<QLabel*> labels = mpDialog->findChildren<QLabel*>();
        QVERIFY(std::any_of(labels.cbegin(), labels.cend(), [pValue](QLabel* pLabel) { return pLabel->buddy() == pValue && pLabel->text() == qsl("Neighbouring areas"); }));
    }

    // Only the ID tells two neighbours of the same name apart, and it orders them too
    void neighboursSharingANameShowTheirIds()
    {
        const int islandId = buildMappedZone();
        QVERIFY(islandId > 0);
        // setAreaName() refuses a name in use; a map file read in can still hold two
        QVERIFY(roomDB()->addArea(roomDB()->getArea(mContinentId), mContinentId, qsl("Island")));
        openDialog();
        QCOMPARE(shown(qsl("areaPropertiesNeighbours")),
                 qsl("Island (ID %1) (1 way(s) out, 1 way(s) in)\nIsland (ID %2) (1 way(s) in)").arg(QString::number(mContinentId), QString::number(islandId)));
    }

    // An area that so far only has a name has no rooms to count
    void anAreaWithOnlyANameShowsNothingMapped()
    {
        buildMap(false);
        const int namedId = mZoneId + 10;
        QVERIFY(roomDB()->setAreaName(namedId, qsl("Named only")));
        QVERIFY(!roomDB()->getArea(namedId));
        mpDialog = new dlgAreaProperties(map(), namedId);
        QCOMPARE(shown(qsl("areaPropertiesRooms")), qsl("0"));
        QCOMPARE(shown(qsl("areaPropertiesUnexplored")), qsl("none"));
        QCOMPARE(shown(qsl("areaPropertiesNeighbours")), qsl("none"));
    }

    // The continent has no rooms, so nothing to count
    void anAreaWithNoRoomsShowsNothingMapped()
    {
        buildMap(false);
        mpDialog = new dlgAreaProperties(map(), mContinentId);
        QCOMPARE(shown(qsl("areaPropertiesRooms")), qsl("0"));
        QCOMPARE(shown(qsl("areaPropertiesUnexplored")), qsl("none"));
        QCOMPARE(shown(qsl("areaPropertiesNeighbours")), qsl("none"));
    }
};

#include "AreaPropertiesDialogTest.moc"
MUDLET_GROUPED_TEST_MAIN(AreaPropertiesDialogTest)

/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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
 * The connection dialog draws each entry of its games list as an icon and
 * nothing else - the name is carried in the item's data, not its text. An entry
 * whose icon never gets set is therefore invisible and takes no room: still
 * selectable from the keyboard, still filling in the connection details beside
 * the list, but with nothing at all to see or click.
 *
 * For the "Mudlet self-test" entry that is the intent. It is a testing aid
 * rather than a game - it runs on Busted, which players do not have installed -
 * so it is listed and can be selected, yet is given no artwork of its own and
 * so is not put in front of players; a developer reaches it with
 * --profile="Mudlet self-test" or, with the keyboard, from the extra "My games"
 * entry a debug build offers. See https://github.com/Mudlet/Mudlet/issues/6443.
 *
 * Artwork that is named but cannot be read is a different matter: that entry
 * would vanish because something is broken, so it is given a plate carrying its
 * name, a tooltip line saying why, and a warning in the log.
 *
 * So this test pins both halves: no plate where artwork was never offered, a
 * plate where it was offered and would not load. It also checks the invisible
 * entry takes no room in the grid, so it cannot show up as a gap.
 *
 * A spec cannot reach this: the connection dialog is C++ only, with no Lua way
 * to open it or to read its list.
 *
 * Run with: ctest -R SelfTestProfileIconTest -V
 */

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QtTest/QtTest>

#include <QListWidget>
#include <QScopeGuard>
#include <QScrollBar>
#include <QTabBar>
#include <QToolButton>

#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "TGameDetails.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class SelfTestProfileIconTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    const QString mSelfTest = dlgConnectionProfiles::scmSelfTestProfile;
    const QString mGameWithArtwork = qsl("Mudlet Tutorial");
    const QString mArtworkPath = qsl(":/icons/mudlet-tutorial.png");

    QListWidgetItem* listedItem(dlgConnectionProfiles* pDialog, const QString& game) const
    {
        const auto items = pDialog->findData(*pDialog->listWidget_profiles, game, dlgConnectionProfiles::csmNameRole);
        return items.isEmpty() ? nullptr : items.first();
    }

    void verifyEntryIsListedWithoutArtwork(dlgConnectionProfiles* pDialog, const QString& game, const QString& where)
    {
        QListWidgetItem* pItem = listedItem(pDialog, game);
        QVERIFY2(pItem, qPrintable(qsl("'%1' is not listed under %2 at all").arg(game, where)));
        QVERIFY2(pItem->icon().isNull(), qPrintable(qsl("'%1' is drawn under %2, which shows a developers' testing aid to everybody").arg(game, where)));
        QVERIFY2(!pItem->toolTip().contains(qsl("could not be read")),
                 qPrintable(qsl("'%1' is reported under %2 as having artwork that broke, but it is meant to have none: '%3'").arg(game, where, pItem->toolTip())));
    }

    void verifyPlateCanBeReadFrom(const QListWidgetItem* pItem, const QString& what)
    {
        const QIcon icon = pItem->icon();
        QVERIFY2(!icon.isNull(), qPrintable(qsl("%1 was left without an icon, so nothing is drawn for it").arg(what)));

        // a plate the user can read the entry from, rather than a flat fill:
        // the list draws no text, so this is all there is to tell rows apart
        const QImage plate = icon.pixmap(QSize(120, 30)).toImage();
        QCOMPARE(plate.size(), QSize(120, 30));
        QSet<QRgb> colors;
        for (int y = 0; y < plate.height(); ++y) {
            for (int x = 0; x < plate.width(); ++x) {
                colors.insert(plate.pixel(x, y));
            }
        }
        QVERIFY2(colors.size() > 4, qPrintable(qsl("%1 draws %2 color(s), so its row still identifies nothing").arg(what, QString::number(colors.size()))));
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
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        MudletApp::getQSettings()->setValue(qsl("deletedDefaultMuds"), QStringList{});

        QVERIFY2(TGameDetails::keys().contains(mSelfTest), "the self-test entry is missing from the games catalog");
        if (!(*TGameDetails::findGame(mSelfTest)).icon.isEmpty()) {
            QSKIP("the self-test entry has been given artwork of its own, so it is no longer the artwork-less case this checks");
        }
    }

    void cleanupTestCase()
    {
        if (mudlet::self()) {
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // with the profile on disk the entry comes from the games catalog, which is
    // where an entry without artwork is left without an icon
    void test_theSelfTestEntryIsListedWithoutArtworkWithProfileDataOnDisk()
    {
        // an entry the catalog gives no artwork is not a failure, so it must
        // not be reported as one
        QTest::failOnWarning(QRegularExpression(qsl("doesn't have a valid icon")));
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, mSelfTest)));

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();
        auto* pTabBar = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        QVERIFY(pTabBar);

        pTabBar->setCurrentIndex(0); // "My profiles"
        pDialog->fillout_form();
        verifyEntryIsListedWithoutArtwork(pDialog, mSelfTest, qsl("'My profiles'"));

        // Player-facing Discover games excludes the self-test ghost slot by default
        MudletApp::getQSettings()->remove(qsl("connectionDialogShowSelfTest"));
        pTabBar->setCurrentIndex(1); // "Discover games"
        pDialog->fillout_form();
        QVERIFY2(!listedItem(pDialog, mSelfTest), "Discover games must not show a ghost self-test slot unless connectionDialogShowSelfTest is enabled");

        // Explicit developer preference surfaces it cleanly without artwork or warning
        MudletApp::getQSettings()->setValue(qsl("connectionDialogShowSelfTest"), true);
        pDialog->fillout_form();
        verifyEntryIsListedWithoutArtwork(pDialog, mSelfTest, qsl("'Discover games' (developer opt-in)"));
        MudletApp::getQSettings()->remove(qsl("connectionDialogShowSelfTest"));

        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // and with nothing on disk it is added by the debug-build-only branch of
    // fillout_form(), which must leave it just as unadorned
    void test_theSelfTestEntryIsListedWithoutArtworkWithNoProfileDataOnDisk()
    {
        QTest::failOnWarning(QRegularExpression(qsl("doesn't have a valid icon")));
        QDir(MudletApp::getMudletPath(enums::profileHomePath, mSelfTest)).removeRecursively();
        QVERIFY(!QDir(MudletApp::getMudletPath(enums::profileHomePath, mSelfTest)).exists());

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();
        auto* pTabBar = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        QVERIFY(pTabBar);

        pTabBar->setCurrentIndex(0); // "My games"
        pDialog->fillout_form();
#if defined(QT_DEBUG)
        verifyEntryIsListedWithoutArtwork(pDialog, mSelfTest, qsl("'My games'"));
#else
        QVERIFY2(!listedItem(pDialog, mSelfTest), "outside a debug build 'My games' lists the self-test entry only once it has profile data on disk - 'All games' lists it either way");
#endif

        // Discover games excludes the ghost self-test slot by default; developer opt-in shows it without artwork
        MudletApp::getQSettings()->remove(qsl("connectionDialogShowSelfTest"));
        pTabBar->setCurrentIndex(1); // "Discover games"
        pDialog->fillout_form();
        QVERIFY2(!listedItem(pDialog, mSelfTest), "Discover games must exclude the ghost self-test slot by default");

        MudletApp::getQSettings()->setValue(qsl("connectionDialogShowSelfTest"), true);
        pDialog->fillout_form();
        verifyEntryIsListedWithoutArtwork(pDialog, mSelfTest, qsl("'Discover games' (developer opt-in)"));
        MudletApp::getQSettings()->remove(qsl("connectionDialogShowSelfTest"));

        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // Drawn as nothing, the entry has to take up no room either, or it shows as a blank cell
    // that pushes every profile after it along
    void test_theSelfTestEntryLeavesNoGapInTheGrid()
    {
        const QString profileName = qsl("Test-GridPacking");
        const QStringList profiles{profileName, profileName + qsl("1"), profileName + qsl("2")};
        const auto removeFolders = qScopeGuard([this, profiles]() {
            MudletApp::getQSettings()->remove(qsl("connectionDialogViewModeMy"));
            for (const QString& name : profiles) {
                QDir(MudletApp::getMudletPath(enums::profileHomePath, name)).removeRecursively();
            }
            QDir(MudletApp::getMudletPath(enums::profileHomePath, mSelfTest)).removeRecursively();
        });
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profileName)));
        // on disk, so "My games" lists it in a release build as well
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, mSelfTest)));

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();
        QVERIFY(QTest::qWaitForWindowExposed(pDialog));
        auto* pTabBar = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        QVERIFY(pTabBar);
        pTabBar->setCurrentIndex(0); // "My profiles"
        pDialog->fillout_form();
        QListWidget* pList = pDialog->listWidget_profiles;

        QListWidgetItem* pSelfTestItem = listedItem(pDialog, mSelfTest);
        QListWidgetItem* pProfileItem = listedItem(pDialog, profileName);
        QVERIFY(pSelfTestItem);
        QVERIFY(pProfileItem);

        pList->setCurrentItem(pProfileItem);
        for (int copy = 0; copy < 2; ++copy) {
            pDialog->slot_copyProfile();
            QVERIFY(QTest::qWaitFor(
                    [pDialog]() {
                        return !pDialog->mCopyingProfile;
                    },
                    10s));
        }

        // First verify default List mode: the self-test entry takes zero height and leaves no gap
        pSelfTestItem = listedItem(pDialog, mSelfTest);
        QVERIFY(pSelfTestItem);
        {
            const QSignalBlocker blocker(pList);
            pList->insertItem(0, pList->takeItem(pList->row(pSelfTestItem)));
        }
        pList->doItemsLayout();
        QVERIFY2(pList->visualRect(pList->indexFromItem(pSelfTestItem)).isEmpty(), "the self-test entry takes space in List mode");
        QList<QRect> listRects;
        for (const QString& name : profiles) {
            QListWidgetItem* pItem = listedItem(pDialog, name);
            QVERIFY2(pItem, qPrintable(qsl("'%1' is not listed under 'My profiles' at all").arg(name)));
            listRects << pList->visualRect(pList->indexFromItem(pItem));
        }
        QVERIFY2(listRects.first().top() == 0, qPrintable(qsl("'%1' starts %2 pixels down, so a blank row sits before it").arg(profileName).arg(listRects.first().top())));

        // Then verify Cards (IconMode) grid packing even when the self-test entry sits at row 0
        auto* pCardsBtn = pDialog->findChild<QToolButton*>(qsl("connectionDensityCards"));
        QVERIFY(pCardsBtn);
        pCardsBtn->click();
        QCoreApplication::processEvents();
        {
            const QSignalBlocker blocker(pList);
            pList->insertItem(0, pList->takeItem(pList->row(pSelfTestItem)));
        }
        pList->doItemsLayout();
        QCOMPARE(pList->row(pSelfTestItem), 0);

        QList<QRect> rects;
        for (const QString& name : profiles) {
            QListWidgetItem* pItem = listedItem(pDialog, name);
            QVERIFY2(pItem, qPrintable(qsl("'%1' is not listed under 'My profiles' at all").arg(name)));
            rects << pList->visualRect(pList->indexFromItem(pItem));
        }
        const int cellWidth = rects.first().width();
        const QRect selfTestRect = pList->visualRect(pList->indexFromItem(pSelfTestItem));
        QVERIFY2(selfTestRect.width() < cellWidth / 2, qPrintable(qsl("the self-test entry draws nothing yet is %1 pixels wide, against %2 for a profile").arg(selfTestRect.width()).arg(cellWidth)));
        QVERIFY2(rects.first().left() < cellWidth, qPrintable(qsl("'%1' starts %2 pixels in, so a blank cell sits before it").arg(profileName).arg(rects.first().left())));
        // Even as the first item, the invisible self-test entry keeps a row's height so grid scrolling stays a row per step
        QCOMPARE(selfTestRect.height(), rects.first().height());
        QVERIFY2(pList->verticalScrollBar()->singleStep() > 0, qPrintable(qsl("the list's vertical scroll step collapsed to %1").arg(pList->verticalScrollBar()->singleStep())));

        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // the size a style gives an empty item carries any padding a style sheet puts on the list's items
    void test_theSelfTestEntryTakesNoRoomUnderAStyleSheet()
    {
        const QString profileName = qsl("Test-GridStyleSheet");
        const auto removeFolders = qScopeGuard([this, profileName]() {
            QDir(MudletApp::getMudletPath(enums::profileHomePath, profileName)).removeRecursively();
            QDir(MudletApp::getMudletPath(enums::profileHomePath, mSelfTest)).removeRecursively();
        });
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profileName)));
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, mSelfTest)));

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();
        QVERIFY(QTest::qWaitForWindowExposed(pDialog));
        auto* pTabBar = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        QVERIFY(pTabBar);
        pTabBar->setCurrentIndex(0); // "My profiles"
        QListWidget* pList = pDialog->listWidget_profiles;
        pList->setStyleSheet(qsl("QListView::item { padding: 6px; }"));
        pDialog->fillout_form();

        QListWidgetItem* pSelfTestItem = listedItem(pDialog, mSelfTest);
        QListWidgetItem* pProfileItem = listedItem(pDialog, profileName);
        QVERIFY(pSelfTestItem);
        QVERIFY(pProfileItem);
        {
            const QSignalBlocker blocker(pList);
            pList->insertItem(0, pList->takeItem(pList->row(pSelfTestItem)));
        }
        pList->doItemsLayout();
        QVERIFY2(pList->row(pSelfTestItem) < pList->row(pProfileItem), "SETUP: the self-test entry is listed after the profile, so it has nothing to push along");
        const QRect selfTestRect = pList->visualRect(pList->indexFromItem(pSelfTestItem));
        const QRect profileRect = pList->visualRect(pList->indexFromItem(pProfileItem));
        QVERIFY2(selfTestRect.isEmpty(), qPrintable(qsl("under a style sheet the self-test entry is %1x%2 instead of empty").arg(selfTestRect.width()).arg(selfTestRect.height())));
        QVERIFY2(profileRect.top() == selfTestRect.top(),
                 qPrintable(qsl("under a style sheet the self-test entry is %1 pixels tall and pushes '%2' that far down").arg(profileRect.top() - selfTestRect.top()).arg(profileName)));

        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    void test_theSelfTestEntryGivenAnIconGetsACellOfItsOwn_data()
    {
        QTest::addColumn<QString>("how");
        QTest::newRow("custom color") << qsl("color");
        QTest::newRow("renamed from the keyboard") << qsl("keyboard");
        QTest::newRow("renamed by clicking the next game") << qsl("click");
    }

    // Resizing an iconless item where it stands must not overlap the next entry; and a click
    // on that next game that commits a rename must still land on that game without shifting it
    void test_theSelfTestEntryGivenAnIconGetsACellOfItsOwn()
    {
        QFETCH(QString, how);
        const QString profileName = qsl("Test-GridIconGiven");
        const QString renamed = qsl("Test-RenamedSelfTest");
        const auto restore = qScopeGuard([this, profileName, renamed]() {
            for (const QString& name : {profileName, renamed, mSelfTest}) {
                QDir(MudletApp::getMudletPath(enums::profileHomePath, name)).removeRecursively();
            }
            MudletApp::getQSettings()->setValue(qsl("deletedDefaultMuds"), QStringList{});
        });
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profileName)));
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, mSelfTest)));

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();
        QVERIFY(QTest::qWaitForWindowExposed(pDialog));
        auto* pTabBar = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        QVERIFY(pTabBar);
        pTabBar->setCurrentIndex(0); // "My profiles"
        pDialog->fillout_form();
        QListWidget* pList = pDialog->listWidget_profiles;

        QListWidgetItem* pSelfTestItem = listedItem(pDialog, mSelfTest);
        QVERIFY(pSelfTestItem);
        QVERIFY(listedItem(pDialog, profileName));
        {
            const QSignalBlocker blocker(pList);
            pList->insertItem(0, pList->takeItem(pList->row(pSelfTestItem)));
        }
        pList->doItemsLayout();
        QVERIFY2(pList->row(pSelfTestItem) < pList->row(listedItem(pDialog, profileName)), "SETUP: the self-test entry is listed after the profile, so it has nothing to land on");
        pList->setCurrentItem(pSelfTestItem);
        QVERIFY2(pList->visualRect(pList->indexFromItem(pSelfTestItem)).isEmpty(), "SETUP: the self-test entry already takes room, so there is nothing for an icon to change");
        const QRect profileRectBefore = pList->visualRect(pList->indexFromItem(listedItem(pDialog, profileName)));

        const QString shownName = how == qsl("color") ? mSelfTest : renamed;
        if (how == qsl("color")) {
            pDialog->setIconOfListedProfile(mSelfTest, pDialog->customIcon(mSelfTest, QColor(Qt::red)));
        } else {
            pDialog->activateWindow();
            QVERIFY(QTest::qWaitForWindowActive(pDialog));
            pDialog->profile_name_entry->setFocus();
            QVERIFY(QTest::qWaitFor(
                    [pDialog]() {
                        return pDialog->profile_name_entry->hasFocus();
                    },
                    5s));
            pDialog->profile_name_entry->setText(renamed);
            if (how == qsl("keyboard")) {
                QTest::keyClick(pDialog->profile_name_entry, Qt::Key_Tab);
            } else {
                QTest::mouseClick(pList->viewport(), Qt::LeftButton, Qt::NoModifier, profileRectBefore.center());
            }
            QVERIFY2(!pDialog->profile_name_entry->hasFocus(), "SETUP: the name field kept the focus, so the rename was never committed");
        }
        QCoreApplication::processEvents();

        QListWidgetItem* pGivenItem = listedItem(pDialog, shownName);
        QListWidgetItem* pProfileItem = listedItem(pDialog, profileName);
        QVERIFY2(pGivenItem, qPrintable(qsl("'%1' is not listed under 'My profiles' at all").arg(shownName)));
        QVERIFY(pProfileItem);
        QVERIFY2(!pGivenItem->icon().isNull(), "SETUP: the entry was not given an icon");
        const QRect givenRect = pList->visualRect(pList->indexFromItem(pGivenItem));
        const QRect profileRect = pList->visualRect(pList->indexFromItem(pProfileItem));
        QVERIFY2(givenRect.size() == profileRect.size() && !givenRect.intersects(profileRect),
                 qPrintable(qsl("'%1' at %2,%3 is not given a cell of its own beside '%4' at %5,%6")
                                    .arg(shownName)
                                    .arg(givenRect.left())
                                    .arg(givenRect.top())
                                    .arg(profileName)
                                    .arg(profileRect.left())
                                    .arg(profileRect.top())));
        if (how == qsl("click")) {
            QVERIFY2(pList->currentItem() == pProfileItem, qPrintable(qsl("the click that committed the rename did not pick '%1', the game it was aimed at").arg(profileName)));
            QVERIFY2(profileRect == profileRectBefore, qPrintable(qsl("committing the rename moved '%1' from under the click").arg(profileName)));
        } else {
            // where the selection already is, so it stays in view
            QVERIFY2(pList->currentItem() == pGivenItem, qPrintable(qsl("'%1' is no longer the current entry").arg(shownName)));
            QVERIFY2(profileRect.left() == givenRect.left() && profileRect.top() == givenRect.bottom() + 1,
                     qPrintable(qsl("'%1' did not get its row where it was listed, before '%2'").arg(shownName, profileName)));
        }

        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // When a predefined catalog game with no folder is listed alongside user profiles
    // (such as in a dedicated single-game build), renaming a profile to that game's name
    // must give the new plate to the renamed entry rather than redrawing the catalog entry
    void test_aProfileRenamedAfterAListedGameGetsThePlate()
    {
        const QString profileName = qsl("Test-RenamedOntoGame");
        const QString gameName = qsl("Achaea");
        const QStringList savedPredefined = mudlet::self()->mOnlyShownPredefinedProfiles;
        const auto restore = qScopeGuard([profileName, gameName, savedPredefined]() {
            mudlet::self()->mOnlyShownPredefinedProfiles = savedPredefined;
            QDir(MudletApp::getMudletPath(enums::profileHomePath, profileName)).removeRecursively();
            QDir(MudletApp::getMudletPath(enums::profileHomePath, gameName)).removeRecursively();
        });
        QVERIFY2(TGameDetails::keys().contains(gameName), "SETUP: the game is no longer in the catalog");
        QVERIFY2(!QDir(MudletApp::getMudletPath(enums::profileHomePath, gameName)).exists(), "SETUP: the game has a folder, so its name is refused");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profileName)));

        mudlet::self()->mOnlyShownPredefinedProfiles = {gameName};
        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();
        pDialog->fillout_form();
        QListWidget* pList = pDialog->listWidget_profiles;

        const int gameRow = pList->row(listedItem(pDialog, gameName));
        const int profileRow = pList->row(listedItem(pDialog, profileName));
        QVERIFY2(gameRow >= 0 && gameRow < profileRow, "SETUP: the game is not listed ahead of the profile, so a look-up by name finds the profile anyway");
        const QImage gameArtwork = pList->item(gameRow)->icon().pixmap(QSize(120, 30)).toImage();
        const QImage oldPlate = pList->item(profileRow)->icon().pixmap(QSize(120, 30)).toImage();

        pList->setCurrentRow(profileRow);
        pDialog->profile_name_entry->setText(gameName);
        pDialog->slot_saveName();
        QCOMPARE(pList->item(profileRow)->data(dlgConnectionProfiles::csmNameRole).toString(), gameName);

        QVERIFY2(pList->item(gameRow)->icon().pixmap(QSize(120, 30)).toImage() == gameArtwork, qPrintable(qsl("renaming a profile to '%1' redrew that game's own entry").arg(gameName)));
        QVERIFY2(pList->item(profileRow)->icon().pixmap(QSize(120, 30)).toImage() != oldPlate, "the renamed profile still shows the plate with its old name");

        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // the plate stands in for artwork that is missing, and for nothing else
    void test_aGameWithArtworkStillDrawsIt()
    {
        const QPixmap artwork(mArtworkPath);
        QVERIFY2(!artwork.isNull(), "SETUP: the artwork resource did not load, so this case compares nothing");

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();
        auto* pTabBar = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        QVERIFY(pTabBar);
        pTabBar->setCurrentIndex(1); // "All games"
        pDialog->fillout_form();

        QListWidgetItem* pItem = listedItem(pDialog, mGameWithArtwork);
        QVERIFY2(pItem, qPrintable(qsl("'%1' is not listed under 'All games' at all").arg(mGameWithArtwork)));
        const QImage drawn = pItem->icon().pixmap(QSize(120, 30)).toImage().convertToFormat(QImage::Format_ARGB32);
        const QImage expected =
                (artwork.width() == 120 ? artwork : artwork.scaled(QSize(120, 30), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)).toImage().convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(drawn.size(), expected.size());
        // The chip is cut to the design's corner and framed by a 1px tokens.border hairline,
        // so the 1px outer frame and four corner squares are left out of the raw pixel comparison
        const int radius = uiDesign::scmRadiusChip;
        int differing = 0;
        for (int y = 1; y < drawn.height() - 1; ++y) {
            for (int x = 1; x < drawn.width() - 1; ++x) {
                const bool inCornerSquare = (x < radius || x >= drawn.width() - radius) && (y < radius || y >= drawn.height() - radius);
                if (!inCornerSquare && drawn.pixel(x, y) != expected.pixel(x, y)) {
                    ++differing;
                }
            }
        }
        QVERIFY2(differing == 0, qPrintable(qsl("'%1' is no longer drawn with its own artwork: %2 pixels inside its border differ").arg(mGameWithArtwork, QString::number(differing))));

        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // artwork that fails to load is drawn as a plate rather than left invisible,
    // so nothing in the dialog would show that a game lost its own
    void test_everyGameInTheCatalogHasArtworkThatLoads()
    {
        for (const auto& game : TGameDetails::scmDefaultGames) {
            if (game.icon.isEmpty()) {
                QCOMPARE(game.name, mSelfTest); // the only entry the catalog gives no artwork
                continue;
            }
            QVERIFY2(!QPixmap(game.icon).isNull(), qPrintable(qsl("'%1' names artwork at '%2' that does not load").arg(game.name, game.icon)));
        }
    }

    // artwork that was named but could not be read is a fault, not an entry
    // without artwork: the row is still drawn, but the failure is reported
    void test_artworkThatCannotBeReadIsDrawnAsAPlateAndReported()
    {
        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("doesn't have a valid icon")));
        auto* pItem = new QListWidgetItem();
        pDialog->setupMudProfile(pItem, qsl("Broken Artwork Game"), QString(), qsl(":/icons/there-is-no-such-icon.png"));

        verifyPlateCanBeReadFrom(pItem, qsl("a game whose artwork could not be read"));
        QVERIFY2(pItem->toolTip().contains(qsl("artwork")), qPrintable(qsl("nothing in the entry says its artwork is broken, only the tooltip '%1'").arg(pItem->toolTip())));

        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // hasCustomIcon() can only tell that the file is there, so a profileicon
    // that is empty or is not an image reaches the same dead end
    void test_aProfileIconThatCannotBeReadIsDrawnAsAPlateAndReported()
    {
        const QString profileName = qsl("Test-BrokenProfileIcon");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profileName)));
        QFile iconFile(MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profileicon")));
        QVERIFY(iconFile.open(QIODevice::WriteOnly));
        iconFile.close();
        QVERIFY2(iconFile.size() == 0, "SETUP: the stand-in for a corrupt icon file is not empty");

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("has an icon file that could not be read")));
        auto* pItem = new QListWidgetItem();
        pDialog->setupMudProfile(pItem, profileName, QString(), QString());

        verifyPlateCanBeReadFrom(pItem, qsl("a profile whose stored icon could not be read"));
        QVERIFY2(pItem->toolTip().contains(qsl("artwork")), qPrintable(qsl("nothing in the entry says its icon is broken, only the tooltip '%1'").arg(pItem->toolTip())));

        QDir(MudletApp::getMudletPath(enums::profileHomePath, profileName)).removeRecursively();
        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // an entry with no artwork named is left alone, wherever it comes from -
    // the self-test entry is the catalog's only one today, and a plate here
    // would show it, and any later one, to everybody
    void test_anEntryWithNoArtworkNamedIsNotGivenAPlate()
    {
        QTest::failOnWarning(QRegularExpression(qsl("doesn't have a valid icon")));

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();

        auto* pItem = new QListWidgetItem();
        pDialog->setupMudProfile(pItem, qsl("Game Without Artwork"), qsl("A game that brought no artwork"), QString());

        QVERIFY2(pItem->icon().isNull(), "an entry that named no artwork was given a plate, so it is drawn after all");
        QVERIFY2(!pItem->toolTip().contains(qsl("could not be read")), qPrintable(qsl("an entry that named no artwork is reported as having broken artwork: '%1'").arg(pItem->toolTip())));

        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // "Set custom color" is offered on a game with artwork too, so the colour
    // picked there has to be what the entry shows the next time it is listed
    void test_aCustomColorReplacesTheArtworkUntilItIsReset()
    {
        const QColor picked(qsl("#123456"));
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, mGameWithArtwork)));
        QFile colorFile(MudletApp::getMudletPath(enums::profileDataItemPath, mGameWithArtwork, qsl("profilecolor")));
        QVERIFY(colorFile.open(QIODevice::WriteOnly | QIODevice::Text));
        colorFile.write(picked.name().toUtf8());
        colorFile.close();

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();
        auto* pTabBar = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        QVERIFY(pTabBar);
        pTabBar->setCurrentIndex(1); // "All games"
        pDialog->fillout_form();

        QListWidgetItem* pItem = listedItem(pDialog, mGameWithArtwork);
        QVERIFY2(pItem, qPrintable(qsl("'%1' is not listed under 'All games' at all").arg(mGameWithArtwork)));
        // A custom color tints the compact monogram badge rather than flooding the entire chip
        const QColor expectedBadgeBg = dlgConnectionProfiles::badgeBackgroundFor(mGameWithArtwork, picked, uiDesign::themeTokens());
        const QImage drawn = pItem->icon().pixmap(QSize(120, 30)).toImage();
        QCOMPARE(pItem->data(dlgConnectionProfiles::csmCustomColorRole).value<QColor>(), picked);
        QVERIFY2(pItem->data(dlgConnectionProfiles::csmIconPathRole).toString().isEmpty(), "custom color should replace the catalog banner artwork");
        // Inside the top-left of the 22x22 monogram badge (4,4..26,26), clear of the 1px frame and initials
        QVERIFY2(
                drawn.pixelColor(6, 6).rgb() == expectedBadgeBg.rgb(),
                qPrintable(qsl("'%1' was given the color %2 (badge wash %3) but badge interior reads %4").arg(mGameWithArtwork, picked.name(), expectedBadgeBg.name(), drawn.pixelColor(6, 6).name())));

        pDialog->listWidget_profiles->setCurrentItem(pItem);
        pDialog->slot_resetCustomIcon();
        QVERIFY2(!colorFile.exists(), "resetting the icon left the custom color behind, so the artwork can never come back");
        pItem = listedItem(pDialog, mGameWithArtwork);
        QVERIFY(pItem);
        QVERIFY2(!pItem->data(dlgConnectionProfiles::csmCustomColorRole).isValid(), "resetting the icon kept the custom color role");
        QCOMPARE(pItem->data(dlgConnectionProfiles::csmIconPathRole).toString(), mArtworkPath);

        QDir(MudletApp::getMudletPath(enums::profileHomePath, mGameWithArtwork)).removeRecursively();
        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // the picture is gone once resetProfileIcon() returns, so a color that will
    // not go must not leave the list still drawing that picture
    void test_aResetThatCannotRemoveTheColorStillDropsThePicture()
    {
        const QString profileName = qsl("Test-ResetWithStuckColor");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profileName)));
        const QString iconPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profileicon"));
        QVERIFY(QFile::copy(mArtworkPath, iconPath));
        // the copy takes the resource's read-only permissions, and Windows will not delete a read-only file
        QVERIFY(QFile::setPermissions(iconPath, QFile::ReadOwner | QFile::WriteOwner));
        QVERIFY2(QFileInfo(iconPath).permissions().testFlag(QFile::WriteOwner), "SETUP: the picture is read-only, so a reset on Windows cannot remove it");
        // a non-empty folder in its place is something QFile::remove() cannot delete
        const QString colorPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profilecolor"));
        QVERIFY(QDir().mkpath(colorPath));
        QFile blocker(qsl("%1/blocker").arg(colorPath));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();
        auto* pTabBar = pDialog->findChild<QTabBar*>(qsl("gamesTabBar"));
        QVERIFY(pTabBar);
        pTabBar->setCurrentIndex(0); // "My games"
        pDialog->fillout_form();
        QListWidgetItem* pItem = listedItem(pDialog, profileName);
        QVERIFY2(pItem, qPrintable(qsl("'%1' is not listed under 'My games' at all").arg(profileName)));
        const QImage pictureShown = pItem->icon().pixmap(QSize(120, 30)).toImage();

        pDialog->listWidget_profiles->setCurrentItem(pItem);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("couldn't remove custom color file")));
        pDialog->slot_resetCustomIcon();
        QVERIFY2(!QFileInfo::exists(iconPath), "SETUP: the reset did not remove the picture, so this case checks nothing");
        pItem = listedItem(pDialog, profileName);
        QVERIFY(pItem);
        QVERIFY2(pItem->icon().pixmap(QSize(120, 30)).toImage() != pictureShown, "the picture was deleted but the list still draws it");

        QDir(MudletApp::getMudletPath(enums::profileHomePath, profileName)).removeRecursively();
        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // the tooltip is rich text, and a description is the plain words of whoever
    // wrote it: markup left in one must not be able to eat the warning that
    // follows it, nor be acted on instead of shown
    void test_aDescriptionWithMarkupCannotSwallowTheArtworkWarning()
    {
        // an unclosed comment is the worst case - everything after it, the
        // warning included, becomes part of the comment
        const QString description = qsl("A friendly MUD <!-- blurb needs a rewrite");

        auto* pDialog = new dlgConnectionProfiles();
        pDialog->show();

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("doesn't have a valid icon")));
        auto* pItem = new QListWidgetItem();
        pDialog->setupMudProfile(pItem, qsl("Marked Up Game"), description, qsl(":/icons/there-is-no-such-icon.png"));

        const QString tooltip = pItem->toolTip();
        // a tooltip is shown through a label in Qt::AutoText mode, which asks
        // Qt::mightBeRichText(); the wrapper is what settles that either way
        QVERIFY2(Qt::mightBeRichText(tooltip), qPrintable(qsl("the tooltip is not rich text, so its own markup is shown raw: '%1'").arg(tooltip)));

        QTextDocument rendered;
        rendered.setHtml(tooltip);
        const QString shown = rendered.toPlainText();
        QVERIFY2(shown.contains(qsl("could not be read")), qPrintable(qsl("the description's markup swallowed the artwork warning - all the user sees is '%1'").arg(shown)));
        QVERIFY2(shown.contains(description), qPrintable(qsl("the description is not shown as the plain text it is - the user sees '%1'").arg(shown)));

        pDialog->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
};

#include "SelfTestProfileIconTest.moc"
MUDLET_GROUPED_TEST_MAIN(SelfTestProfileIconTest)

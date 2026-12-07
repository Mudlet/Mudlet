/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers - mudlet@mudlet.org           *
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
 * The settings dialog stays open while scripts and the game move the settings on
 * underneath it. Coming back to its window is when it re-reads them.
 *
 * Re-reading is indistinguishable from discarding whatever it writes over, so
 * every case here asks the same question: whose value is on the control. The
 * dialog's own, and the settings win; the user's, and they do. And re-reading
 * must never turn into writing: a spin box shown a value it cannot hold exactly
 * must not answer with the rounded one.
 *
 * Run with: ctest -R SettingsLiveSyncTest -V
 */

#include <memory>

#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <QCheckBox>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "SettingsTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "TBuffer.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TMap.h"
#include "TelnetServerStub.h"
#include "dlgProfilePreferences.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class SettingsLiveSyncTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    QByteArray mSavedNoThemeDownload;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    dlgProfilePreferences* mpPreferences = nullptr;
    const QString mProfileName = qsl("SettingsLiveSync-Test");
    QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
    const QString mLocalhost = qsl("localhost");


    static void deleteProfileDirectory(const QString& profileName) { TestSettings::deleteProfileDirectory(profileName); }


    void openPreferences()
    {
        mpPreferences = new dlgProfilePreferences(mudlet::self(), mpHost);
        mpPreferences->resize(1060, 760);
        mpPreferences->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpPreferences));
    }

    // Every list on the page that a profile fills, counted in one string so
    // that a failure names which of them grew rather than only that one did
    QString listLengths() const
    {
        return qsl("%1 search engine(s), %2 log name format(s), %3 encoding(s), %4 dictionary/-ies, "
                   "%5 map save format(s), %6 map history entry/-ies, %7 editor theme(s), %8 previewable script(s)")
                .arg(QString::number(mpPreferences->search_engine_combobox->count()),
                     QString::number(mpPreferences->comboBox_logFileNameFormat->count()),
                     QString::number(mpPreferences->comboBox_encoding->count()),
                     QString::number(mpPreferences->comboBox_dictionary->count()),
                     QString::number(mpPreferences->comboBox_mapFileSaveFormatVersion->count()),
                     QString::number(mpPreferences->comboBox_mapHistory->count()),
                     QString::number(mpPreferences->code_editor_theme_selection_combobox->count()),
                     QString::number(mpPreferences->script_preview_combobox->count()));
    }

    // The user coming back to the window. Sent rather than driven through the
    // window manager so that every case says the same thing on every platform;
    // test_theRealWindowActivationIsWhatCarriesIt drives the real one once, to
    // prove the handler is on the event a window manager actually delivers.
    void returnToTheDialog()
    {
        QEvent activation(QEvent::WindowActivate);
        QCoreApplication::sendEvent(mpPreferences, &activation);
        QCoreApplication::processEvents();
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own - see the same block in
        // DialogTeardownTest for why sharing the developer's one does not work
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        // Settings already on file read as a returning player, the one the migration banner is for
        {
            QSettings settings(qsl("%1/mudlet/Mudlet.ini").arg(mConfigDir.path()), QSettings::IniFormat);
            settings.setValue(qsl("telnetHandlerAsked"), true);
            settings.sync();
            QCOMPARE(settings.status(), QSettings::NoError);
        }
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());
        // Re-reading the settings takes the dialog through the Editor page's
        // theme list every time, and that is the one population step that can
        // reach the network
        mSavedNoThemeDownload = qgetenv("MUDLET_TEST_NO_THEME_DOWNLOAD");
        qputenv("MUDLET_TEST_NO_THEME_DOWNLOAD", "1");

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0); // ephemeral OS-assigned port avoids collisions across concurrent test runs
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        QVERIFY2(mudlet::self()->experiencedMudletPlayer(), "the migration banner case needs a returning player");
        deleteProfileDirectory(mProfileName);

        mpHost = TestProfile::create(mProfileName, mLocalhost, mPort);
        QVERIFY2(mpHost, "No active host after profile creation");
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            deleteProfileDirectory(mProfileName);
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
        mSavedNoThemeDownload.isNull() ? qunsetenv("MUDLET_TEST_NO_THEME_DOWNLOAD") : qputenv("MUDLET_TEST_NO_THEME_DOWNLOAD", mSavedNoThemeDownload);
    }

    void cleanup()
    {
        delete mpPreferences;
        mpPreferences = nullptr;
    }

    // The dialog was populated when it opened; a script has moved two settings
    // on since. Coming back to the window is what it takes to see them.
    void test_aSettingChangedElsewhereShowsWhenTheUserComesBackToTheDialog()
    {
        openPreferences();
        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), mpHost->mWrapAt);

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        const int wrapFromAScript = mpHost->mWrapAt + 23;
        mpHost->mWrapAt = wrapFromAScript;
        mpHost->mCommandSeparator = qsl("!!");
        QVERIFY2(mpPreferences->wrap_at_spinBox->value() != wrapFromAScript, "the dialog showed the new value before it was told to look again");

        returnToTheDialog();

        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), wrapFromAScript);
        QCOMPARE(mpPreferences->command_separator_lineedit->text(), qsl("!!"));
        QVERIFY2(!applySpy.wait(TestSettings::scmQuietWindow), "re-reading the settings applied them");
    }

    // ...and it is the activation a window manager delivers that does it, not
    // only the event this file synthesises for the cases above
    void test_theRealWindowActivationIsWhatCarriesIt()
    {
        openPreferences();
        // Something else has to hold the activation first, or activating the
        // dialog it already has changes nothing and delivers no event
        auto pOther = std::make_unique<QWidget>();
        pOther->resize(200, 200);
        pOther->show();
        QVERIFY(QTest::qWaitForWindowExposed(pOther.get()));
        pOther->activateWindow();
        if (!QTest::qWaitForWindowActive(pOther.get())) {
            QSKIP("this platform does not hand window activation around, so the real path cannot be driven here");
        }

        const int wrapFromAScript = mpHost->mWrapAt + 17;
        mpHost->mWrapAt = wrapFromAScript;

        mpPreferences->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(mpPreferences));
        QCoreApplication::processEvents();

        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), wrapFromAScript);
    }

    // The user changed a control and walked away inside the 400ms debounce.
    // What they left on the control is theirs until it has been written, so
    // coming back must not replace it with the value it is about to overwrite.
    void test_anEditWaitingToBeAppliedIsNotOverwritten()
    {
        openPreferences();

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        const int wrapTheUserTyped = mpHost->mWrapAt + 5;
        mpPreferences->wrap_at_spinBox->setValue(wrapTheUserTyped);
        mpHost->mWrapAt = wrapTheUserTyped + 40;

        returnToTheDialog();

        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), wrapTheUserTyped);
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");
        QCOMPARE(mpHost->mWrapAt, wrapTheUserTyped);
    }

    // The same thing one keystroke at a time: a field being typed into is not
    // "dirty" as far as the apply is concerned - that is what stops a shared
    // debounce committing half a word - so it has to be asked about separately
    void test_aWordHalfTypedSurvivesTheUserComingBack()
    {
        openPreferences();

        QLineEdit* pSeparator = mpPreferences->command_separator_lineedit;
        pSeparator->setFocus();
        QVERIFY2(pSeparator->hasFocus(), "the command separator field could not be given the focus, so nothing here is mid-edit");
        QTest::keyClicks(pSeparator, qsl("::"));
        QVERIFY(pSeparator->isModified());
        const QString halfTyped = pSeparator->text();
        mpHost->mCommandSeparator = qsl("&&");
        QVERIFY(halfTyped != mpHost->mCommandSeparator);

        returnToTheDialog();

        QCOMPARE(pSeparator->text(), halfTyped);
    }

    // Re-reading a setting must not be a way of writing it. The room size is a
    // qreal shown on a 1-11 integer scale, so a value a script set between two
    // of those steps is exactly what a control answering its own population
    // would round away.
    void test_readingASettingBackDoesNotWriteTheRoundedValueOut()
    {
        mpHost->mRoomSize = 0.5;
        openPreferences();
        QCOMPARE(mpPreferences->spinBox_roomSize->value(), 5);

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        // Between the 7 and the 8 the scale offers, so the step the box moves
        // to is not the value it was moved there by
        const double sizeFromAScript = 0.75;
        mpHost->mRoomSize = sizeFromAScript;

        returnToTheDialog();

        QCOMPARE(mpPreferences->spinBox_roomSize->value(), 8);
        QCOMPARE(mpHost->mRoomSize, sizeFromAScript);
        QVERIFY2(!applySpy.wait(TestSettings::scmQuietWindow), "re-reading the settings applied them");
    }

    // The re-read after an apply must land on the step the box was moved to:
    // a size stored as a float tenth reads back a hair below 7 or 9
    void test_aRoomSizeSetFromTheBoxReadsBackAsTheSameStep()
    {
        const double priorRoomSize = mpHost->mRoomSize;
        mpHost->mRoomSize = 0.5;
        openPreferences();

        for (const int step : {7, 9}) {
            QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
            mpPreferences->spinBox_roomSize->setValue(step);
            QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the room size back");
            QCoreApplication::processEvents();
            QCOMPARE(mpPreferences->spinBox_roomSize->value(), step);
        }

        // As setConfig("mapRoomSize", 7) stores it
        mpHost->mRoomSize = 0.7f;
        returnToTheDialog();
        QCOMPARE(mpPreferences->spinBox_roomSize->value(), 7);
        mpHost->mRoomSize = priorRoomSize;
    }

    // An apply is the other moment nothing of the user's is outstanding, so the
    // settings are re-read once it has finished - here, a change made from a
    // script while the debounce for an unrelated edit was running
    void test_theSettingsAreRereadOnceAnApplyHasFinished()
    {
        openPreferences();

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->checkBox_echoLuaErrors->click();
        const int wrapFromAScript = mpHost->mWrapAt + 31;
        mpHost->mWrapAt = wrapFromAScript;

        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");
        QCoreApplication::processEvents();

        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), wrapFromAScript);
        // ...and the edit that started the apply still reached the profile
        QCOMPARE(mpHost->mEchoLuaErrors, mpPreferences->checkBox_echoLuaErrors->isChecked());
    }

    // Re-reading the settings walks the same population that fills the lists a
    // profile decides the contents of. Nothing clears them in between - the
    // host-swap path has clearHostDetails() for that and this one has nothing -
    // so each of those lists has to be rebuilt rather than added to.
    void test_readingTheSettingsBackDoesNotGrowTheDialogsLists()
    {
        openPreferences();
        const QString whenOpened = listLengths();

        returnToTheDialog();
        returnToTheDialog();

        QCOMPARE(listLengths(), whenOpened);
    }

    // A subpage is a page like any other as far as the stack is concerned, but
    // it is the one the sidebar cannot get back to, so a repopulation that
    // navigated anywhere would strand the user on the parent category
    void test_aSubpageIsStillShowingAfterTheSettingsAreReread()
    {
        openPreferences();
        mpPreferences->setTab(qsl("connection/protocols"));
        QCoreApplication::processEvents();
        auto* pStack = TestSettings::stack(mpPreferences);
        QVERIFY(pStack);
        QCOMPARE(pStack->currentWidget()->objectName(), qsl("settingsPage_connection_protocols"));

        const bool msspFromAScript = !mpHost->mEnableMSSP;
        mpHost->mEnableMSSP = msspFromAScript;
        returnToTheDialog();

        QCOMPARE(pStack->currentWidget()->objectName(), qsl("settingsPage_connection_protocols"));
        auto* pMssp = mpPreferences->findChild<QCheckBox*>(qsl("checkBox_enableMSSP"));
        QVERIFY2(pMssp, "the MSSP checkbox is not on the protocols subpage");
        QCOMPARE(pMssp->isChecked(), msspFromAScript);
    }

    // The banner belongs to no category: it is lent to the top of whichever
    // page is showing. Re-reading the settings must neither take it off that
    // page nor leave a second one behind it.
    void test_theMigrationBannerStaysWhereItWasAfterTheSettingsAreReread()
    {
        openPreferences();
        QFrame* pBanner = mpPreferences->findChild<QFrame*>(qsl("settingsMigrationBanner"));
        QVERIFY2(pBanner, "the migration banner was not built, so this case is watching nothing");
        auto* pStack = TestSettings::stack(mpPreferences);
        QWidget* pColumn = qobject_cast<QScrollArea*>(pStack->currentWidget())->widget();
        QCOMPARE(pColumn->layout()->indexOf(pBanner), 0);

        const int wrapFromAScript = mpHost->mWrapAt + 11;
        mpHost->mWrapAt = wrapFromAScript;
        returnToTheDialog();
        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), wrapFromAScript); // ...so the refresh this is watching did happen

        QCOMPARE(mpPreferences->findChildren<QFrame*>(qsl("settingsMigrationBanner")).size(), 1);
        QVERIFY2(pBanner->isVisible(), "re-reading the settings hid the migration banner");
        QCOMPARE(pColumn->layout()->indexOf(pBanner), 0);
    }

    // A deep link outlines the card it meant for a second or two. The pulse is
    // an overlay parented to the column the re-read then re-measures, so this
    // is the one moment where re-reading meets something animating over it.
    void test_aSpotlightPulseSurvivesTheSettingsBeingReread()
    {
        openPreferences();
        mpPreferences->setTab(qsl("mapper/groupBox_playerRoomStyle"));
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return mpPreferences->findChild<QWidget*>(qsl("settingsSpotlight")) != nullptr;
                         },
                         2s),
                 "the deep link never spotlighted anything, so this case is watching nothing");

        const int wrapFromAScript = mpHost->mWrapAt + 13;
        mpHost->mWrapAt = wrapFromAScript;
        returnToTheDialog();

        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), wrapFromAScript);
        QVERIFY2(mpPreferences->findChild<QWidget*>(qsl("settingsSpotlight")), "re-reading the settings took the spotlight off the card mid-pulse");
        // ...and it still ends by itself rather than being left on the page
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return mpPreferences->findChild<QWidget*>(qsl("settingsSpotlight")) == nullptr;
                         },
                         5s),
                 "the spotlight outlived its pulse once the settings had been re-read");
    }

    // A query is an interaction in progress like any other. Re-reading the
    // settings replaces the text the search index was built from, and the only
    // honest way to fix that up is to clear the query - which is the user's.
    void test_aQueryStandingInTheSearchFieldSurvivesTheUserComingBack()
    {
        openPreferences();
        QLineEdit* pSearch = mpPreferences->findChild<QLineEdit*>(qsl("settingsSearchField"));
        QVERIFY2(pSearch, "the settings shell has no search field");
        auto* pStack = TestSettings::stack(mpPreferences);
        QVERIFY(pStack);

        QVERIFY2(TestSettings::search(mpPreferences, qsl("color")), "the search never ran");
        const int resultsPage = pStack->currentIndex();
        QCOMPARE(pStack->widget(resultsPage)->objectName(), qsl("settingsPage_searchResults"));

        mpHost->mWrapAt = mpHost->mWrapAt + 7;
        returnToTheDialog();

        QCOMPARE(pSearch->text(), qsl("color"));
        QCOMPARE(pStack->currentIndex(), resultsPage);
    }
    // The map history list is rebuilt with the rest of the page, and picking
    // an entry is itself a change that schedules the re-read, so the pick has
    // to come through it or the older map can never be loaded
    void test_aPickedOlderMapStaysPickedAfterTheSettingsAreReread()
    {
        const QString mapsPath = MudletApp::getMudletPath(enums::profileMapsPath, mProfileName);
        QVERIFY(QDir().mkpath(mapsPath));
        const QString olderMap = qsl("%1/2026-01-01#10-00-00map.dat").arg(mapsPath);
        const QString newerMap = qsl("%1/2026-01-02#10-00-00map.dat").arg(mapsPath);
        const auto removeMaps = qScopeGuard([olderMap, newerMap]() {
            QFile::remove(olderMap);
            QFile::remove(newerMap);
        });
        for (const auto& [fileName, age] : {std::pair{olderMap, 2h}, std::pair{newerMap, 1h}}) {
            QFile file(fileName);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-std::chrono::seconds(age).count()), QFileDevice::FileModificationTime));
        }
        openPreferences();
        auto* pHistory = mpPreferences->comboBox_mapHistory;
        const int olderIndex = pHistory->findData(QVariant(QFileInfo(olderMap).absoluteFilePath()));
        QVERIFY2(olderIndex > 0, qPrintable(qsl("the older map is not below the newest in the history list: %1").arg(olderIndex)));

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        pHistory->setCurrentIndex(olderIndex);
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");
        returnToTheDialog();

        QCOMPARE(pHistory->currentData().toString(), QFileInfo(olderMap).absoluteFilePath());
    }

    // Only an older pick is kept, as Load would otherwise pass over a map
    // saved after the dialog opened
    void test_aMapSavedWhileTheDialogIsOpenBecomesTheDefaultPick()
    {
        const QString mapsPath = MudletApp::getMudletPath(enums::profileMapsPath, mProfileName);
        QVERIFY(QDir().mkpath(mapsPath));
        const QString olderMap = qsl("%1/2026-01-01#10-00-00map.dat").arg(mapsPath);
        const QString newerMap = qsl("%1/2026-01-02#10-00-00map.dat").arg(mapsPath);
        const auto removeMaps = qScopeGuard([olderMap, newerMap]() {
            QFile::remove(olderMap);
            QFile::remove(newerMap);
        });
        {
            QFile file(olderMap);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-3600), QFileDevice::FileModificationTime));
        }
        openPreferences();
        auto* pHistory = mpPreferences->comboBox_mapHistory;
        QCOMPARE(pHistory->currentData().toString(), QFileInfo(olderMap).absoluteFilePath());

        {
            QFile file(newerMap);
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->checkBox_echoLuaErrors->click();
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");
        returnToTheDialog();

        QCOMPARE(pHistory->currentIndex(), 0);
        QCOMPARE(pHistory->currentData().toString(), QFileInfo(newerMap).absoluteFilePath());
    }

    // The destinations live only in the menu, which a re-read rebuilds from
    // the profiles on disk
    void test_tickedCopyMapDestinationsSurviveTheSettingsBeingReread()
    {
        const QString otherProfile = qsl("SettingsLiveSync-Destination");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, otherProfile)));
        const auto removeOtherProfile = qScopeGuard([otherProfile]() {
            deleteProfileDirectory(otherProfile);
        });
        openPreferences();
        QMenu* pMenu = mpPreferences->pushButton_chooseProfiles->menu();
        QVERIFY(pMenu);
        QAction* pDestination = nullptr;
        for (auto* pAction : pMenu->actions()) {
            if (pAction->text() == otherProfile) {
                pDestination = pAction;
            }
        }
        QVERIFY2(pDestination, "the other profile is not offered as a destination");
        pDestination->trigger();
        QVERIFY(mpPreferences->pushButton_copyMap->isEnabled());

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->checkBox_echoLuaErrors->click();
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");
        returnToTheDialog();

        QStringList ticked;
        for (const auto* pAction : mpPreferences->pushButton_chooseProfiles->menu()->actions()) {
            if (pAction->isChecked()) {
                ticked << pAction->text();
            }
        }
        QCOMPARE(ticked, QStringList{otherProfile});
        QVERIFY2(mpPreferences->pushButton_copyMap->isEnabled(), "the copy button greyed out though a destination is still ticked");
    }

    // Filling the preview list walks every scripted item in the profile, which
    // stalls a large one for a quarter of a second, too long to pay on every
    // change and every return to the window
    void test_theScriptPreviewListIsNotRebuiltWhenTheSettingsAreReread()
    {
        mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("permRegexTrigger('previewProbe', '', {'^preview probe$'}, 'local x = 1')"));
        openPreferences();
        QVERIFY2(mpPreferences->script_preview_combobox->findText(qsl("previewProbe (trigger)")) >= 0, "the scripted trigger is not offered for preview");
        QSignalSpy removals(mpPreferences->script_preview_combobox->model(), &QAbstractItemModel::rowsAboutToBeRemoved);

        returnToTheDialog();
        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->checkBox_echoLuaErrors->click();
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");

        QCOMPARE(removals.count(), 0);
    }

    // The box is the main window's timestamp button by another route: the
    // button lights up with it, the choice is saved for the profile's next load,
    // and the dialog shows it when opened again
    void test_theTimeStampsBoxTurnsTheMainConsolesTimeStampsOnAndOff()
    {
        TMainConsole* pConsole = mpHost->mainConsoleView();
        QVERIFY(pConsole);
        const bool before = mpHost->mainConsoleShowsTimeStamps();
        const auto restore = qScopeGuard([this, before]() {
            mpHost->setWindowTimeStamps(qsl("main"), before);
        });
        const QString sentinel = MudletApp::getMudletPath(enums::profileDataItemPath, mProfileName, qsl("autotimestamp"));
        openPreferences();
        QCOMPARE(mpPreferences->checkBox_showTimeStamps->isChecked(), before);

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->checkBox_showTimeStamps->click();
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");

        QCOMPARE(mpHost->mainConsoleShowsTimeStamps(), !before);
        QCOMPARE(pConsole->timeStampButton->isChecked(), !before);
        QCOMPARE(QFile::exists(sentinel), !before);

        delete mpPreferences;
        mpPreferences = nullptr;
        openPreferences();
        QCOMPARE(mpPreferences->checkBox_showTimeStamps->isChecked(), !before);
    }

    // ...and the button, pressed while the dialog is in front, shows in the box
    // at once, without that writing anything back or counting as an edit of the
    // user's that would stop the dialog re-reading the settings
    void test_theTimeStampButtonShowsInTheDialog()
    {
        TMainConsole* pConsole = mpHost->mainConsoleView();
        QVERIFY(pConsole);
        const bool before = mpHost->mainConsoleShowsTimeStamps();
        const auto restore = qScopeGuard([this, before]() {
            mpHost->setWindowTimeStamps(qsl("main"), before);
        });
        openPreferences();
        QCOMPARE(mpPreferences->checkBox_showTimeStamps->isChecked(), before);

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        pConsole->timeStampButton->click();

        QCOMPARE(mpHost->mainConsoleShowsTimeStamps(), !before);
        QCOMPARE(mpPreferences->checkBox_showTimeStamps->isChecked(), !before);
        QVERIFY2(!applySpy.wait(TestSettings::scmQuietWindow), "following the button applied the settings");

        const int priorWrapAt = mpHost->mWrapAt;
        const int wrapFromAScript = priorWrapAt + 17;
        mpHost->mWrapAt = wrapFromAScript;
        returnToTheDialog();
        mpHost->mWrapAt = priorWrapAt;
        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), wrapFromAScript);
    }

    // With Fit to window on, a timestamp toggle moves the wrap: the dialog shows the move and applies nothing
    void test_aWrapFittedToTheWindowFollowsItInTheDialog()
    {
        TMainConsole* pConsole = mpHost->mainConsoleView();
        QVERIFY(pConsole);
        const bool timeStampsBefore = mpHost->mainConsoleShowsTimeStamps();
        const auto restore = qScopeGuard([this, timeStampsBefore]() {
            mpHost->setWindowTimeStamps(qsl("main"), timeStampsBefore);
            mpHost->setMainConsoleWrapAt(100);
        });
        mpHost->setWrapToWindow(true);
        openPreferences();
        auto* pFit = mpPreferences->findChild<QCheckBox*>(qsl("settingsWrapToWindow"));
        auto* pColumns = mpPreferences->findChild<QLabel*>(qsl("settingsWindowColumns"));
        QVERIFY(pFit && pColumns);
        QVERIFY(pFit->isChecked());
        QVERIFY(!mpPreferences->wrap_at_spinBox->isEnabled());
        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), mpHost->mWrapAt);
        QVERIFY2(pColumns->text().contains(QString::number(mpHost->windowColumns())), qPrintable(pColumns->text()));

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        const int wrapBefore = mpHost->mWrapAt;
        pConsole->timeStampButton->click();
        QCOMPARE(mpHost->mWrapAt, wrapBefore + (timeStampsBefore ? 1 : -1) * static_cast<int>(TBuffer::smTimeStampFormat.size()));
        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), mpHost->mWrapAt);
        QVERIFY2(pColumns->text().contains(QString::number(mpHost->windowColumns())), qPrintable(pColumns->text()));
        QVERIFY2(!applySpy.wait(TestSettings::scmQuietWindow), "following the wrap applied the settings");
        QVERIFY(mpHost->mWrapToWindow);
    }

    // Unticking it keeps the wrap the window had, and a script's setWindowWrap() unticks it
    void test_unfittingTheWrapKeepsItAndAScriptUnticksIt()
    {
        const auto restore = qScopeGuard([this]() {
            mpHost->setMainConsoleWrapAt(100);
        });
        mpHost->setWrapToWindow(true);
        openPreferences();
        auto* pFit = mpPreferences->findChild<QCheckBox*>(qsl("settingsWrapToWindow"));
        QVERIFY(pFit);
        const int fitted = mpHost->mWrapAt;

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        pFit->setChecked(false);
        QVERIFY(mpPreferences->wrap_at_spinBox->isEnabled());
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");
        QVERIFY(!mpHost->mWrapToWindow);
        QCOMPARE(mpHost->mWrapAt, fitted);

        mpHost->setWrapToWindow(true);
        QVERIFY(pFit->isChecked());
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 61)")));
        QVERIFY(!pFit->isChecked());
        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), 61);

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 47)")));
        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), 47);
    }

    // Ticking it fits the window at once, over a wrap a script set
    void test_tickingFitToWindowFitsTheWrap()
    {
        const auto restore = qScopeGuard([this]() {
            mpHost->setMainConsoleWrapAt(100);
        });
        mpHost->setMainConsoleWrapAt(61);
        openPreferences();
        auto* pFit = mpPreferences->findChild<QCheckBox*>(qsl("settingsWrapToWindow"));
        QVERIFY(pFit);
        QVERIFY(!pFit->isChecked());
        QVERIFY(mpHost->windowColumns() != 61);

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        pFit->setChecked(true);
        QVERIFY(!mpPreferences->wrap_at_spinBox->isEnabled());
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");
        QVERIFY(mpHost->mWrapToWindow);
        QCOMPARE(mpHost->mWrapAt, mpHost->windowColumns());
        QCOMPARE(mpHost->mainConsoleModel().mWrapAt, mpHost->windowColumns());
        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), mpHost->mWrapAt);
    }

    // A resize while a tick of the box waits out the debounce moves the window's
    // columns, not the player's choice, so the tick is still applied
    void test_aResizeKeepsATickNotYetApplied()
    {
        const QSize sizeBefore = mudlet::self()->size();
        const auto restore = qScopeGuard([this, sizeBefore]() {
            mpHost->setMainConsoleWrapAt(100);
            mudlet::self()->resize(sizeBefore);
        });
        mpHost->setMainConsoleWrapAt(61);
        openPreferences();
        auto* pFit = mpPreferences->findChild<QCheckBox*>(qsl("settingsWrapToWindow"));
        QVERIFY(pFit);

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        pFit->setChecked(true);
        const int columnsBefore = mpHost->mScreenWidth;
        mudlet::self()->resize(sizeBefore.width() - 120, sizeBefore.height());
        QTRY_VERIFY_WITH_TIMEOUT(mpHost->mScreenWidth != columnsBefore, 5s);
        QVERIFY2(pFit->isChecked(), "the resize put the box back before the tick was applied");
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");
        QVERIFY(mpHost->mWrapToWindow);
        QCOMPARE(mpHost->mWrapAt, mpHost->windowColumns());
    }

    // The window moving its columns is no reason to replace a width the player is typing, or one entered
    // after unticking Fit to window while the untick waits out the debounce
    void test_aWindowWrapChangeKeepsAWidthBeingEntered()
    {
        const auto restore = qScopeGuard([this]() {
            mpHost->setMainConsoleWrapAt(100);
        });
        mpHost->setMainConsoleWrapAt(61);
        openPreferences();
        mpPreferences->setTab(qsl("mainDisplay"));
        QSpinBox* pWrap = mpPreferences->wrap_at_spinBox;
        pWrap->setFocus();
        QTRY_VERIFY(pWrap->hasFocus());
        pWrap->selectAll();
        QTest::keyClicks(pWrap, qsl("1"));
        emit mpHost->signal_mainConsoleWrapChanged();
        QCOMPARE(pWrap->cleanText(), qsl("1"));
        pWrap->selectAll();
        QTest::keyClicks(pWrap, qsl("61"));
        QTest::keyClick(pWrap, Qt::Key_Return);

        mpHost->setWrapToWindow(true);
        auto* pFit = mpPreferences->findChild<QCheckBox*>(qsl("settingsWrapToWindow"));
        QVERIFY(pFit && pFit->isChecked());
        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        pFit->setChecked(false);
        pWrap->setFocus();
        pWrap->selectAll();
        QTest::keyClicks(pWrap, qsl("77"));
        QTest::keyClick(pWrap, Qt::Key_Return);
        QVERIFY(mpHost->mWrapToWindow);
        emit mpHost->signal_mainConsoleWrapChanged();
        QCOMPARE(pWrap->value(), 77);
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");
        QVERIFY(!mpHost->mWrapToWindow);
        QCOMPARE(mpHost->mWrapAt, 77);
    }

    // A dialog not yet shown has had no activation to re-read on, so it must hold the profile's wrap from the start
    void test_aDialogNotYetShownHoldsTheProfilesWrap()
    {
        const auto restore = qScopeGuard([this]() {
            mpHost->setMainConsoleWrapAt(100);
        });
        mpHost->setMainConsoleWrapAt(73);
        auto pFixed = std::make_unique<dlgProfilePreferences>(mudlet::self(), mpHost);
        auto* pFit = pFixed->findChild<QCheckBox*>(qsl("settingsWrapToWindow"));
        QVERIFY(pFit);
        QVERIFY(!pFit->isChecked());
        QCOMPARE(pFixed->wrap_at_spinBox->value(), 73);
        pFixed.reset();

        mpHost->setWrapToWindow(true);
        auto pFitted = std::make_unique<dlgProfilePreferences>(mudlet::self(), mpHost);
        pFit = pFitted->findChild<QCheckBox*>(qsl("settingsWrapToWindow"));
        QVERIFY(pFit);
        QVERIFY2(pFit->isChecked(), "a profile fitting its wrap to the window opened the dialog with the box unticked");
        QCOMPARE(pFitted->wrap_at_spinBox->value(), mpHost->mWrapAt);
    }

    // The window moving a fitted wrap behind the dialog is no edit of the player's, so coming back still re-reads the rest
    void test_aFittedWrapMovedByTheWindowLeavesTheDialogReReading()
    {
        const QSize sizeBefore = mudlet::self()->size();
        const QString separatorBefore = mpHost->mCommandSeparator;
        const auto restore = qScopeGuard([this, sizeBefore, separatorBefore]() {
            mpHost->mCommandSeparator = separatorBefore;
            mpHost->setMainConsoleWrapAt(100);
            mudlet::self()->resize(sizeBefore);
        });
        mpHost->setWrapToWindow(true);
        openPreferences();
        const int wrapBefore = mpHost->mWrapAt;
        mudlet::self()->resize(sizeBefore.width() - 120, sizeBefore.height());
        QTRY_VERIFY_WITH_TIMEOUT(mpHost->mWrapAt != wrapBefore, 5s);
        QCOMPARE(mpPreferences->wrap_at_spinBox->value(), mpHost->mWrapAt);

        mpHost->mCommandSeparator = qsl("!!");
        returnToTheDialog();
        QCOMPARE(mpPreferences->command_separator_lineedit->text(), qsl("!!"));
    }

    // A tick of the box still waiting out the debounce is older than a press of
    // the button after it, so the apply must not put the box's value back
    void test_theTimeStampButtonWinsOverATickNotYetApplied()
    {
        TMainConsole* pConsole = mpHost->mainConsoleView();
        QVERIFY(pConsole);
        const bool before = mpHost->mainConsoleShowsTimeStamps();
        const auto restore = qScopeGuard([this, before]() {
            mpHost->setWindowTimeStamps(qsl("main"), before);
        });
        openPreferences();

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->checkBox_showTimeStamps->click();
        QCOMPARE(mpHost->mainConsoleShowsTimeStamps(), before);
        pConsole->timeStampButton->click();
        pConsole->timeStampButton->click();
        QCOMPARE(mpHost->mainConsoleShowsTimeStamps(), before);
        QCOMPARE(mpPreferences->checkBox_showTimeStamps->isChecked(), before);

        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");
        QCOMPARE(mpHost->mainConsoleShowsTimeStamps(), before);
        QCOMPARE(pConsole->timeStampButton->isChecked(), before);
    }

    // A colour typed into its field, or chosen in the colours window, is the
    // profile's at once, so neither is an edit waiting to be applied: coming
    // back to the dialog still re-reads what a script moved meanwhile, and a
    // colour a script moved shows in its field
    void test_aColourTypedOrChosenLeavesTheSettingsToBeReread()
    {
        QVERIFY2(mpHost->mpMap, "the profile has no map, so the player room marker's colours cannot be reached");
        const QColor priorLightRed = mpHost->mLightRed;
        const QColor priorLightGreen = mpHost->mLightGreen;
        const QColor priorGrid = mpHost->mMapGridColor;
        const QColor priorOuterRing = mpHost->mpMap->mPlayerRoomOuterColor;
        const quint8 priorStyle = mpHost->mpMap->mPlayerRoomStyle;
        const int priorWrap = mpHost->mWrapAt;
        const auto restore = qScopeGuard([=, this]() {
            mpHost->mLightRed = priorLightRed;
            mpHost->mLightGreen = priorLightGreen;
            mpHost->mMapGridColor = priorGrid;
            mpHost->mpMap->mPlayerRoomOuterColor = priorOuterRing;
            mpHost->mpMap->mPlayerRoomStyle = priorStyle;
            mpHost->mWrapAt = priorWrap;
        });
        // The custom ring, so its colours are on offer as the dialog opens
        mpHost->mpMap->mPlayerRoomStyle = 3;
        openPreferences();

        const auto rereadAfter = [this](const char* what) {
            mpHost->mWrapAt += 3;
            const int wrapFromAScript = mpHost->mWrapAt;
            returnToTheDialog();
            QVERIFY2(mpPreferences->wrap_at_spinBox->value() == wrapFromAScript, what);
        };
        // A field the focus leaves hands its editingFinished to the apply, whose own re-read would hide one that never
        // came, so each step starts with the focus where it acts and that apply been and gone
        const auto focusAndSettle = [this](QWidget* pWidget) {
            QVERIFY2(pWidget, "there is no such control");
            QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
            pWidget->setFocus();
            applySpy.wait(TestSettings::scmQuietWindow);
        };
        const auto typeInto = [](QWidget* pField, const QString& typed) {
            if (auto* pSpinBox = qobject_cast<QSpinBox*>(pField)) {
                pSpinBox->selectAll();
            } else {
                static_cast<QLineEdit*>(pField)->selectAll();
            }
            QTest::keyClicks(pField, typed);
            QTest::keyClick(pField, Qt::Key_Return);
        };

        // Chosen in the colours window, see-through, so the opacity box moves with the field
        mpPreferences->setTab(qsl("mapper"));
        focusAndSettle(mpPreferences->pushButton_mapGridColor);
        QPointer<QTimer> pPicker = TestSettings::pickInTheNextColorDialog(this, QColor(7, 8, 9, 51));
        mpPreferences->pushButton_mapGridColor->click();
        delete pPicker;
        QCOMPARE(mpHost->mMapGridColor, QColor(7, 8, 9, 51));
        rereadAfter("a see-through colour chosen in the colours window kept the dialog from re-reading the settings");

        mpPreferences->setTab(qsl("mainDisplay"));
        focusAndSettle(mpPreferences->pushButton_lGreen);
        pPicker = TestSettings::pickInTheNextColorDialog(this, QColor(4, 5, 6));
        mpPreferences->pushButton_lGreen->click();
        delete pPicker;
        QCOMPARE(mpHost->mLightGreen, QColor(4, 5, 6));
        rereadAfter("a colour chosen in the colours window kept the dialog from re-reading the settings");

        auto* pLightRed = mpPreferences->findChild<QLineEdit*>(qsl("settingsColour_lRed"));
        focusAndSettle(pLightRed);
        typeInto(pLightRed, qsl("#102030"));
        QCOMPARE(mpHost->mLightRed, QColor(0x10, 0x20, 0x30));
        rereadAfter("a typed colour kept the dialog from re-reading the settings");

        mpPreferences->setTab(qsl("mapper"));
        auto* pOuterRing = mpPreferences->findChild<QLineEdit*>(qsl("settingsPlayerRoomOuterColour"));
        focusAndSettle(pOuterRing);
        typeInto(pOuterRing, qsl("#405060"));
        QCOMPARE(mpHost->mpMap->mPlayerRoomOuterColor.rgb(), QColor(0x40, 0x50, 0x60).rgb());
        rereadAfter("a typed ring colour kept the dialog from re-reading the settings");

        mpPreferences->setTab(qsl("mainDisplay"));
        focusAndSettle(mpPreferences->pushButton_lGreen);
        mpHost->mLightRed = QColor(1, 2, 3);
        returnToTheDialog();
        QCOMPARE(mpPreferences->findChild<QLineEdit*>(qsl("settingsColour_lRed"))->text(), qsl("#010203"));
    }
};

#include "SettingsLiveSyncTest.moc"
MUDLET_GROUPED_TEST_MAIN(SettingsLiveSyncTest)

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
 * The settings can be opened with no profile loaded, and a profile can appear or
 * go away underneath an open dialog. Four hand-maintained lists of widget
 * pointers grey the profile settings out and back in again; the shell moves every
 * one of those widgets onto a different page, so a reparenting mistake breaks
 * them silently - a control on the wrong page still looks fine.
 *
 * Repopulating for a profile that has just appeared also has to stay under the
 * populate guard, or writing several hundred controls would schedule an apply.
 *
 * Run with: ctest -R SettingsHostLifecycleTest -V
 */

#include <QDir>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <QBoxLayout>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QScopeGuard>
#include <QScrollArea>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStackedWidget>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "SettingsTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "MudletProxyStyle.h"
#include "TelnetServerStub.h"
#include "dlgProfilePreferences.h"
#include "mudlet.h"

#include "GroupedTest.h"

class SettingsHostLifecycleTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    dlgProfilePreferences* mpPreferences = nullptr;
    dlgProfilePreferences* mpSecondPreferences = nullptr;
    const QString mProfileName = qsl("SettingsHostLifecycle-Test");
    QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
    const QString mLocalhost = qsl("localhost");


    static void deleteProfileDirectory(const QString& profileName) { TestSettings::deleteProfileDirectory(profileName); }


    // Takes the dialog to write by reference rather than returning it, because
    // QVERIFY expands to a bare return and so needs a void function - and the
    // exposure wait belongs here, where no case can leave it out
    void openPreferences(dlgProfilePreferences*& pDialog, Host* pHost)
    {
        pDialog = new dlgProfilePreferences(mudlet::self(), pHost);
        pDialog->resize(1060, 760);
        pDialog->show();
        QVERIFY(QTest::qWaitForWindowExposed(pDialog));
    }

    // Where every card on every category page sits - the search lends cards to
    // a results page, and a profile arriving while it is showing has to find
    // them all back home
    QStringList cardPlacements() const
    {
        QStringList placements;
        QStackedWidget* pStack = TestSettings::stack(mpPreferences);
        for (int page = 0, pages = pStack->count(); page < pages; ++page) {
            auto* pScrollArea = qobject_cast<QScrollArea*>(pStack->widget(page));
            if (!pScrollArea || pScrollArea->objectName() == qsl("settingsPage_searchResults")) {
                continue;
            }
            QWidget* pColumn = pScrollArea->widget();
            auto* pColumnLayout = qobject_cast<QBoxLayout*>(pColumn->layout());
            for (int item = 0, items = pColumnLayout->count(); item < items; ++item) {
                QWidget* pCard = pColumnLayout->itemAt(item)->widget();
                if (!pCard) {
                    continue;
                }
                placements << qsl("%1[%2] = %3, parented to %4").arg(pColumn->objectName(), QString::number(item), pCard->objectName(), pCard->parentWidget()->objectName());
            }
        }
        return placements;
    }

    // Everything a profile brings with it or fills up, counted in one string so
    // that a failure names which of them doubled rather than only that one did
    QString controlInventory() const
    {
        return qsl("%1 map symbol scaling spin box(es), %2 shortcut editor(s), %3 item(s) in the shortcuts grid, "
                   "%4 search engine(s), %5 log name format(s), %6 encoding(s), %7 dictionary/-ies, "
                   "%8 map save format(s), %9 map history entry/-ies")
                .arg(QString::number(mpPreferences->groupBox_mapSymbols->findChildren<QDoubleSpinBox*>().size()),
                     QString::number(mpPreferences->groupBox_main_window_shortcuts->findChildren<QKeySequenceEdit*>().size()),
                     QString::number(mpPreferences->gridLayout_groupBox_shortcuts->count()),
                     QString::number(mpPreferences->search_engine_combobox->count()),
                     QString::number(mpPreferences->comboBox_logFileNameFormat->count()),
                     QString::number(mpPreferences->comboBox_encoding->count()),
                     QString::number(mpPreferences->comboBox_dictionary->count()),
                     QString::number(mpPreferences->comboBox_mapFileSaveFormatVersion->count()),
                     QString::number(mpPreferences->comboBox_mapHistory->count()));
    }

    // The "Show icons on menus" entries in the order they are offered, each with the state Mudlet.ini keeps for it
    static QList<std::pair<Qt::CheckState, QString>> showIconsOnMenusChoices()
    {
        return {{Qt::PartiallyChecked, qsl("Follow the system")}, {Qt::Checked, qsl("Always")}, {Qt::Unchecked, qsl("Never")}};
    }

    static QString saidAs(const QString& text, const QVariant& state)
    {
        return qsl("\"%1\" = %2").arg(text, state.isValid() ? QString::number(static_cast<int>(state.value<Qt::CheckState>())) : qsl("no state"));
    }

    static QStringList offeredEntries(const QComboBox* pChoice)
    {
        QStringList offered;
        for (int index = 0, total = pChoice->count(); index < total; ++index) {
            offered << saidAs(pChoice->itemText(index), pChoice->itemData(index));
        }
        return offered;
    }

    static void verifyNoProfileNoticeIs(const dlgProfilePreferences* pDialog, const bool shown)
    {
        QLabel* pNotice = pDialog->findChild<QLabel*>(qsl("settingsNoProfileNotice"));
        QVERIFY2(pNotice, "the settings shell has no notice for when no profile is open");
        QVERIFY2(!pNotice->text().isEmpty(), "the notice was never given its text");
        QCOMPARE(pNotice->isVisible(), shown);
        QCOMPARE(pDialog->accessibleDescription(), shown ? pNotice->text() : QString());
    }

    // What disableHostDetails() greys out, and what it deliberately leaves
    // alone because it is application-wide rather than a profile's
    void verifyProfileSettingsAre(const bool enabled)
    {
        QCOMPARE(mpPreferences->groupBox_logOptions->isEnabled(), enabled);
        QCOMPARE(mpPreferences->groupBox_input->isEnabled(), enabled);
        QCOMPARE(mpPreferences->groupBox_font->isEnabled(), enabled);
        QCOMPARE(mpPreferences->comboBox_encoding->isEnabled(), enabled);
        QCOMPARE(mpPreferences->groupBox_main_window_shortcuts->isEnabled(), enabled);
        // The ones that disableHostDetails() has to name one by one:
        QCOMPARE(mpPreferences->doubleclick_ignore_lineedit->isEnabled(), enabled);
        QCOMPARE(mpPreferences->checkBox_enableOSC8Hyperlinks->isEnabled(), enabled);
        QCOMPARE(mpPreferences->checkBox_echoLuaErrors->isEnabled(), enabled);
        QCOMPARE(mpPreferences->checkBox_showTimeStamps->isEnabled(), enabled);
        QCOMPARE(mpPreferences->checkBox_f3SearchEnabled->isEnabled(), enabled);
        QCOMPARE(mpPreferences->groupBox_MMCPOptions->isEnabled(), enabled);

        // ...and the dialog says why, on screen and to a screen reader
        verifyNoProfileNoticeIs(mpPreferences, !enabled);

        // ...and the application-wide settings stay usable either way
        QVERIFY2(mpPreferences->comboBox_appearance->isEnabled(), "the theme selector is not a profile setting and must stay usable");
        QVERIFY2(mpPreferences->groupBox_iconsAndToolbars->isEnabled(), "the icon and toolbar options are not profile settings and must stay usable");
        QVERIFY2(mpPreferences->comboBox_guiLanguage->isEnabled(), "the interface language is not a profile setting and must stay usable");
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
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0); // ephemeral OS-assigned port avoids collisions across concurrent test runs
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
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
    }

    void cleanup()
    {
        delete mpSecondPreferences;
        mpSecondPreferences = nullptr;
        delete mpPreferences;
        mpPreferences = nullptr;
    }

    // Opening the settings from the profile chooser: nothing belonging to a
    // profile can be edited, but the application's own settings still can be
    void test_aDialogWithNoProfileGreysOutTheProfileSettings()
    {
        openPreferences(mpPreferences, nullptr);

        verifyProfileSettingsAre(false);
    }

    // Handling telnet:// links is the application's choice rather than a
    // profile's, so it has to show and keep its state with no profile open too
    void test_theTelnetLinkHandlerOptionWorksWithNoProfile()
    {
        MudletApp::getQSettings()->setValue(qsl("telnetHandlerEnabled"), true);
        openPreferences(mpPreferences, nullptr);
        QVERIFY2(mpPreferences->telnetHandlerEnabled->isEnabled(), "the telnet:// handler option is not a profile setting and must stay usable");
        QVERIFY2(mpPreferences->telnetHandlerEnabled->isChecked(), "the telnet:// handler option does not show what is stored");

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->telnetHandlerEnabled->click();
        const bool applied = TestSettings::waitForApply(applySpy);
        const bool stored = MudletApp::getQSettings()->value(qsl("telnetHandlerEnabled")).toBool();
        MudletApp::getQSettings()->remove(qsl("telnetHandlerEnabled"));

        QVERIFY2(applied, "the debounce never wrote the settings back");
        QVERIFY2(!stored, "unticking the telnet:// handler option with no profile open was not saved");
    }

    // So is whether Alt on its own moves focus to the menu bar, and a screen
    // reader user whose reader goes undetected needs it before any profile is open
    void test_theAltKeyMenuBarOptionWorksWithNoProfile()
    {
        MudletProxyStyle::setAltKeyNavigation(enums::MenuBarAltKeyNavigation::Never);
        openPreferences(mpPreferences, nullptr);
        QComboBox* pAltKey = mpPreferences->comboBox_menuBarAltKeyNavigation;
        QVERIFY2(pAltKey->isEnabled(), "the Alt key menu bar option is not a profile setting and must stay usable");
        QCOMPARE(pAltKey->currentIndex(), static_cast<int>(enums::MenuBarAltKeyNavigation::Never));

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        pAltKey->setCurrentIndex(static_cast<int>(enums::MenuBarAltKeyNavigation::Always));
        const bool applied = TestSettings::waitForApply(applySpy);
        const enums::MenuBarAltKeyNavigation stored = MudletProxyStyle::altKeyNavigation();
        MudletProxyStyle::setAltKeyNavigation(enums::MenuBarAltKeyNavigation::WhenScreenReaderRunning);

        QVERIFY2(applied, "the debounce never wrote the settings back");
        QCOMPARE(stored, enums::MenuBarAltKeyNavigation::Always);
    }

    // Each entry carries the state it stands for, so its place in the list says nothing about what is stored
    void test_theShowIconsOnMenusDropdownOffersEachStateOnce()
    {
        openPreferences(mpPreferences, nullptr);
        QComboBox* pChoice = mpPreferences->comboBox_showIconsOnMenus;
        QVERIFY2(pChoice->isEnabled(), "showing icons on menus is not a profile setting and must stay usable");

        QStringList wanted;
        for (const auto& [state, text] : showIconsOnMenusChoices()) {
            wanted << saidAs(text, QVariant::fromValue(state));
        }
        QCOMPARE(offeredEntries(pChoice), wanted);
    }

    // What Mudlet.ini holds is read into mShowIconsOnMenuCheckedState at startup, and the dialog opens on its entry
    void test_theShowIconsOnMenusDropdownOpensOnTheStoredState()
    {
        mudlet* pMudlet = mudlet::self();
        const Qt::CheckState wasState = pMudlet->mShowIconsOnMenuCheckedState;
        auto restore = qScopeGuard([wasState]() {
            mudlet::self()->mShowIconsOnMenuCheckedState = wasState;
        });

        QStringList misses;
        for (const auto& [state, text] : showIconsOnMenusChoices()) {
            pMudlet->mShowIconsOnMenuCheckedState = state;
            openPreferences(mpPreferences, nullptr);
            if (const QString shown = mpPreferences->comboBox_showIconsOnMenus->currentText(); shown != text) {
                misses << qsl("stored as %1, it opens on \"%2\" rather than \"%3\"").arg(QString::number(static_cast<int>(state)), shown, text);
            }
            delete mpPreferences;
            mpPreferences = nullptr;
        }
        QVERIFY2(misses.isEmpty(), qPrintable(misses.join(qsl("; "))));
    }

    // Picked by its words, as a player picks it, so an entry carrying another entry's state is caught. A second
    // dialog follows through signal_showIconsOnMenusChanged.
    void test_choosingAShowIconsOnMenusEntryStoresItsState()
    {
        mudlet* pMudlet = mudlet::self();
        const Qt::CheckState wasState = pMudlet->mShowIconsOnMenuCheckedState;
        auto restore = qScopeGuard([wasState]() {
            mudlet::self()->setShowIconsOnMenu(wasState);
        });
        pMudlet->setShowIconsOnMenu(Qt::PartiallyChecked);
        openPreferences(mpPreferences, mpHost);
        openPreferences(mpSecondPreferences, nullptr);
        QComboBox* pChoice = mpPreferences->comboBox_showIconsOnMenus;

        QStringList misses;
        // Starting at the default, so each pick is a change
        for (const auto& [state, text] : {std::pair{Qt::Checked, qsl("Always")}, std::pair{Qt::Unchecked, qsl("Never")}, std::pair{Qt::PartiallyChecked, qsl("Follow the system")}}) {
            const int index = pChoice->findText(text);
            QVERIFY2(index >= 0, qPrintable(qsl("there is no \"%1\" to choose").arg(text)));
            QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
            pChoice->setCurrentIndex(index);
            QVERIFY2(TestSettings::waitForApply(applySpy), qPrintable(qsl("the debounce never wrote \"%1\" back").arg(text)));
            if (pMudlet->mShowIconsOnMenuCheckedState != state) {
                misses << qsl("choosing \"%1\" stored %2 rather than %3").arg(text, QString::number(static_cast<int>(pMudlet->mShowIconsOnMenuCheckedState)), QString::number(static_cast<int>(state)));
            }
            if (const QString followed = mpSecondPreferences->comboBox_showIconsOnMenus->currentText(); followed != text) {
                misses << qsl("choosing \"%1\" left the other dialog on \"%2\"").arg(text, followed);
            }
        }
        QVERIFY2(misses.isEmpty(), qPrintable(misses.join(qsl("; "))));
    }

    // The entries are made in code, so a language change has to reword them rather than add three more
    void test_aLanguageChangeRewordsTheShowIconsOnMenusEntries()
    {
        openPreferences(mpPreferences, nullptr);
        QComboBox* pChoice = mpPreferences->comboBox_showIconsOnMenus;
        const int chosen = pChoice->currentIndex();

        TestSettings::BracketingTranslator translator;
        QCoreApplication::installTranslator(&translator);
        mpPreferences->slot_guiLanguageChanged(MudletApp::getInterfaceLanguage());
        // Read before the translator goes, so a failure cannot leave it installed
        const QStringList offered = offeredEntries(pChoice);
        const int chosenAfter = pChoice->currentIndex();
        const QString toolTip = pChoice->toolTip();
        QCoreApplication::removeTranslator(&translator);

        QStringList wanted;
        for (const auto& [state, text] : showIconsOnMenusChoices()) {
            wanted << saidAs(qsl("[%1]").arg(text), QVariant::fromValue(state));
        }
        QCOMPARE(offered, wanted);
        QCOMPARE(chosenAfter, chosen);
        QVERIFY2(toolTip.contains(qsl("<b>[Always]</b>")), qPrintable(qsl("the tooltip does not name the entries in the new language: %1").arg(toolTip)));
    }

    // The notice is also the dialog's description, which has to follow it into
    // a new language or a screen reader keeps announcing the old one
    void test_aLanguageChangeRewordsTheNoProfileNoticeForScreenReadersToo()
    {
        openPreferences(mpPreferences, nullptr);

        TestSettings::BracketingTranslator translator;
        QCoreApplication::installTranslator(&translator);
        mpPreferences->slot_guiLanguageChanged(MudletApp::getInterfaceLanguage());
        // Read before the translator goes, so a failure cannot leave it installed
        const QString notice = mpPreferences->findChild<QLabel*>(qsl("settingsNoProfileNotice"))->text();
        const QString description = mpPreferences->accessibleDescription();
        QCoreApplication::removeTranslator(&translator);

        QVERIFY2(notice.startsWith(QLatin1Char('[')), "the notice was not retranslated");
        QCOMPARE(description, notice);
    }

    // A keyboard user tabbing out of the sidebar reaches the explanation before the greyed-out page
    void test_tabFromTheSidebarReachesTheNoProfileNotice()
    {
        openPreferences(mpPreferences, nullptr);
        mpPreferences->setTab(qsl("accessibility"));

        QWidget* pNextStop = TestSettings::sidebar(mpPreferences)->nextInFocusChain();
        // The sidebar's own collapse chevron, drawn on its seam, is the sidebar's last stop rather than one after it
        while (!(pNextStop->isVisible() && pNextStop->isEnabled() && (pNextStop->focusPolicy() & Qt::TabFocus)) || pNextStop->objectName() == qsl("settingsSidebarToggle")) {
            pNextStop = pNextStop->nextInFocusChain();
        }
        QCOMPARE(pNextStop->objectName(), qsl("settingsNoProfileNotice"));
    }

    // The profile chooser's dialog is still up when a profile is opened, and
    // has to come to life around it - without that counting as an edit
    void test_aProfileAppearingEnablesTheDialogWithoutApplying()
    {
        openPreferences(mpPreferences, nullptr);
        verifyProfileSettingsAre(false);

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->slot_handleHostAddition(mpHost, 1);

        verifyProfileSettingsAre(true);
        QCOMPARE(mpPreferences->command_separator_lineedit->text(), mpHost->getCommandSeparator());
        QCOMPARE(mpPreferences->checkBox_highlightHistory->isChecked(), mpHost->mHighlightHistory);
        QVERIFY2(!applySpy.wait(TestSettings::scmQuietWindow), "repopulating the dialog for a profile that had just appeared applied the settings");
    }

    // ...and the mirror image: the profile is closed while its settings are
    // open, which puts the dialog back into the state above
    void test_aProfileGoingAwayGreysTheDialogOutAgain()
    {
        openPreferences(mpPreferences, nullptr);
        mpPreferences->slot_handleHostAddition(mpHost, 1);
        verifyProfileSettingsAre(true);

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->slot_handleHostDeletion(mpHost);

        verifyProfileSettingsAre(false);
        QVERIFY2(!applySpy.wait(TestSettings::scmQuietWindow), "clearing the dialog for a profile that had gone away applied the settings");
    }

    // Coming back to the dialog re-reads the settings unless it holds unsaved edits, and the profile's shortcuts
    // leaving with it are not one - or an application setting changed in another window never shows here again
    void test_aDialogWhoseProfileWentAwayStillRereadsTheApplicationSettings()
    {
        openPreferences(mpPreferences, mpHost);
        const auto editors = mpPreferences->groupBox_main_window_shortcuts->findChildren<QKeySequenceEdit*>();
        QVERIFY2(std::any_of(editors.cbegin(),
                             editors.cend(),
                             [](const QKeySequenceEdit* pEditor) {
                                 return !pEditor->keySequence().isEmpty();
                             }),
                 "no shortcut editor holds a sequence, so the profile going away leaves nothing behind in them");
        mpPreferences->slot_handleHostDeletion(mpHost);

        const bool handlerWas = mpPreferences->telnetHandlerEnabled->isChecked();
        MudletApp::getQSettings()->setValue(qsl("telnetHandlerEnabled"), !handlerWas);
        auto restore = qScopeGuard([]() {
            MudletApp::getQSettings()->remove(qsl("telnetHandlerEnabled"));
        });
        QEvent activation(QEvent::WindowActivate);
        QCoreApplication::sendEvent(mpPreferences, &activation);
        QCoreApplication::processEvents();

        QCOMPARE(mpPreferences->telnetHandlerEnabled->isChecked(), !handlerWas);
    }

    // One dialog per profile plus the profile chooser's own means two can be up
    // at once, and an application-wide setting changed in either has to reach
    // the other - which is what mudlet's settings signals are for
    void test_twoOpenDialogsStillSyncTheApplicationSettings()
    {
        openPreferences(mpPreferences, mpHost);
        openPreferences(mpSecondPreferences, nullptr);
        verifyNoProfileNoticeIs(mpPreferences, false);
        verifyNoProfileNoticeIs(mpSecondPreferences, true);

        // applied live rather than through the debounce, so the second dialog
        // hears about it as the box is ticked
        const bool indicatorsBefore = mpPreferences->checkBox_showTabConnectionIndicators->isChecked();
        QCOMPARE(mpSecondPreferences->checkBox_showTabConnectionIndicators->isChecked(), indicatorsBefore);
        mpPreferences->checkBox_showTabConnectionIndicators->click();
        QCOMPARE(mpSecondPreferences->checkBox_showTabConnectionIndicators->isChecked(), !indicatorsBefore);

        // ...and one that only reaches the application when the debounce runs
        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        const int iconSizeBefore = mpPreferences->MainIconSize->value();
        const int iconSize = (iconSizeBefore % mpPreferences->MainIconSize->maximum()) + 1;
        QVERIFY(iconSize != iconSizeBefore);
        mpPreferences->MainIconSize->setValue(iconSize);
        QVERIFY2(TestSettings::waitForApply(applySpy), "the debounce never wrote the settings back");

        QCOMPARE(mpSecondPreferences->MainIconSize->value(), iconSize);
    }

    // applyShellStyle()'s palette fix-ups run at construction, so the controls a
    // profile brings with it when it appears afterwards have to be taken through
    // them too - the map symbol scaling factor is one of those controls.
    void test_controlsAProfileBringsWithItAreStyledLikeTheRest()
    {
        openPreferences(mpPreferences, nullptr);
        QVERIFY2(mpPreferences->groupBox_mapSymbols->findChildren<QDoubleSpinBox*>().isEmpty(),
                 "the map symbol scaling factor is there without a profile, so this case is not watching a control a profile brought with it");

        mpPreferences->slot_handleHostAddition(mpHost, 1);

        const auto fudgeBoxes = mpPreferences->groupBox_mapSymbols->findChildren<QDoubleSpinBox*>();
        QCOMPARE(fudgeBoxes.size(), 1);
        const QPalette shellStyled = mpPreferences->topBorderHeight->palette();
        QCOMPARE(fudgeBoxes.constFirst()->palette().color(QPalette::PlaceholderText), shellStyled.color(QPalette::PlaceholderText));
        QCOMPARE(fudgeBoxes.constFirst()->palette().color(QPalette::Window), shellStyled.color(QPalette::Window));
    }

    // The dialog outlives profiles, so everything it builds for one - the map
    // symbol scaling spin box, the shortcut editors - and every list it fills
    // from one has to be built and filled once however many profiles come and
    // go. Without that the second profile leaves a second set below the first,
    // laid out and visible and still wired to write through, and every list on
    // the page holds two of everything.
    void test_aProfileArrivingASecondTimeDoesNotDoubleTheDialogsControls()
    {
        openPreferences(mpPreferences, nullptr);
        mpPreferences->slot_handleHostAddition(mpHost, 1);
        const QString afterFirstProfile = controlInventory();

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->slot_handleHostDeletion(mpHost);
        mpPreferences->slot_handleHostAddition(mpHost, 1);

        QCOMPARE(controlInventory(), afterFirstProfile);
        QVERIFY2(!applySpy.wait(TestSettings::scmQuietWindow), "walking a profile out and back in again applied the settings");
    }

    // A profile can arrive while the search results are showing, and those
    // results hold cards that have been moved off their own pages. They have to
    // be home before anything walks those pages for the profile - which is what
    // repopulating for it does, several hundred controls at a time.
    void test_aProfileAppearingMidSearchSendsEveryCardHome()
    {
        openPreferences(mpPreferences, nullptr);
        QLineEdit* pSearch = mpPreferences->findChild<QLineEdit*>(qsl("settingsSearchField"));
        QVERIFY2(pSearch, "the settings shell has no search field");

        const QStringList before = cardPlacements();
        QVERIFY2(TestSettings::search(mpPreferences, qsl("color")), "the search never ran");
        QVERIFY2(cardPlacements() != before, "the search borrowed no cards at all, so sending them home proves nothing");

        QSignalSpy applySpy(mpPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        mpPreferences->slot_handleHostAddition(mpHost, 1);

        QVERIFY2(pSearch->text().isEmpty(), "the profile arriving left the query standing in the search field");
        QCOMPARE(cardPlacements(), before);
        QVERIFY2(!applySpy.wait(TestSettings::scmQuietWindow), "repopulating for a profile that arrived mid-search applied the settings");
    }
};

#include "SettingsHostLifecycleTest.moc"
MUDLET_GROUPED_TEST_MAIN(SettingsHostLifecycleTest)

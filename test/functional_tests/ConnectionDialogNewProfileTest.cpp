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
 * A new profile carries a placeholder name until its own is committed, and it
 * gets its folder on disk only then - so an address and port typed before that
 * are written under the placeholder, into a folder that is not there yet, and
 * quietly dropped. Committing the name has to write them out again, which is
 * what PR #6805 added; without it a profile filled in from the bottom up opened
 * with no server address. See issue #2919.
 *
 * Run with: ctest -R ConnectionDialogNewProfileTest -V
 */

#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

#include <QtTest/QtTest>

#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabBar>

#include "GroupedTest.h"

using namespace std::chrono_literals;

class ConnectionDialogNewProfileTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mXdgDir;
    QByteArray mSavedXdg;

    const QString mProfileName = qsl("ConnDialogNewProfile-Test");
    const QString mProfileUrl = qsl("mudlet.org");
    const QString mProfilePort = qsl("4000");

    dlgConnectionProfiles* dialog() const { return mudlet::self()->mpConnectionDialog.data(); }

    QString profileFolder() const { return MudletApp::getMudletPath(enums::profileHomePath, mProfileName); }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - cannot redirect the config dir for this test");
        }

        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        QVERIFY(mXdgDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mXdgDir.path()))); // profiles/ = XDG opt-in
        qputenv("XDG_CONFIG_HOME", mXdgDir.path().toUtf8());

        mudlet::start();
        mudlet::self()->setupConfig();
        QVERIFY(MudletApp::getMudletPath(enums::profilesPath).startsWith(mXdgDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        mudlet::self()->startAutoLogin({});
        QVERIFY(QTest::qWaitFor(
                []() {
                    return mudlet::self()->mpConnectionDialog && mudlet::self()->mpConnectionDialog->isVisible();
                },
                5s));
    }

    void cleanupTestCase()
    {
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
        delete mudlet::self();
    }

    // A profile filled in from the bottom up: address and port first, name
    // last. PR #6805.
    void test_theAddressTypedBeforeTheNameIsSaved()
    {
        auto* pDialog = dialog();
        QVERIFY2(pDialog, "No connection dialog to test against");

        pDialog->slot_addProfile();
        const QString placeholderName = pDialog->profile_name_entry->text();
        pDialog->host_name_entry->setText(mProfileUrl);
        pDialog->port_entry->setText(mProfilePort);
        // the writes above go under the placeholder name, and are only dropped
        // while that profile has no folder - if one ever appears the rename
        // below carries them over and this case stops proving anything
        QVERIFY2(!QDir(MudletApp::getMudletPath(enums::profileHomePath, placeholderName)).exists(), "The placeholder profile has a folder on disk, so the writes above had somewhere to go");
        QVERIFY2(pDialog->readProfileData(placeholderName, qsl("url")).isEmpty(), "The address reached disk before the name was committed, so there is nothing left to redo");

        pDialog->profile_name_entry->setText(mProfileName);
        pDialog->slot_saveName();

        QVERIFY2(QDir(profileFolder()).exists(), "Committing the name did not create the profile folder");
        QCOMPARE(pDialog->readProfileData(mProfileName, qsl("url")), mProfileUrl);
        QCOMPARE(pDialog->readProfileData(mProfileName, qsl("port")), mProfilePort);
        QCOMPARE(pDialog->readProfileData(mProfileName, qsl("ssl_tsl")), qsl("0"));
    }

    void test_thePortMustBeOneAGameServerCanUse_data()
    {
        QTest::addColumn<QString>("port");
        QTest::addColumn<QString>("refusal");
        QTest::newRow("1") << qsl("1") << QString();
        QTest::newRow("65535") << qsl("65535") << QString();
        QTest::newRow("65536") << qsl("65536") << qsl("Port number must be 65535 or less.");
        // Past INT_MAX, so they do not convert to an int at all
        QTest::newRow("2147483648") << qsl("2147483648") << qsl("Port number must be 65535 or less.");
        QTest::newRow("99999999999") << qsl("99999999999") << qsl("Port number must be 65535 or less.");
        QTest::newRow("-1") << qsl("-1") << qsl("You have to enter a number. Other characters are not permitted.");
        // The tutorial's profile is given 0
        QTest::newRow("0") << qsl("0") << QString();
    }

    void test_thePortMustBeOneAGameServerCanUse()
    {
        QFETCH(QString, port);
        QFETCH(QString, refusal);
        auto* pDialog = dialog();
        QVERIFY2(pDialog, "No connection dialog to test against");
        pDialog->slot_addProfile();
        pDialog->host_name_entry->setText(mProfileUrl);
        pDialog->port_entry->setText(port);
        const QString shown = pDialog->notificationAreaMessageBox->text();
        if (refusal.isEmpty()) {
            QVERIFY2(!shown.contains(qsl("Port number")) && !shown.contains(qsl("enter a number")), qPrintable(shown));
        } else {
            QVERIFY2(shown.contains(refusal), qPrintable(shown));
            QVERIFY2(refusal.startsWith(qsl("Port number")) || !shown.contains(qsl("Port number")), qPrintable(shown));
        }
    }

    // The name and address New asks for are on the "Connect to" tab, so New
    // has to bring it forward from whichever tab the last game was shown on
    void test_newShowsTheFieldsToFillIn()
    {
        auto* pDialog = dialog();
        QVERIFY2(pDialog, "No connection dialog to test against");
        pDialog->tabWidget_connectionInfo->setCurrentWidget(pDialog->tab_options);

        pDialog->slot_addProfile();

        QCOMPARE(pDialog->tabWidget_connectionInfo->currentWidget(), pDialog->tab_connection_info);
    }

    // While the name is still the placeholder the Offline button is off, so
    // the dialog must not offer it as the way to open the profile
    void test_anUnnamedNewProfileIsAskedForItsName()
    {
        auto* pDialog = dialog();
        QVERIFY2(pDialog, "No connection dialog to test against");

        pDialog->slot_addProfile();

        QString shown = pDialog->notificationAreaMessageBox->text();
        QVERIFY2(!pDialog->offline_button->isEnabled(), "Offline was offered for a profile with only the placeholder name");
        QVERIFY2(!pDialog->connect_button->isEnabled(), "Connect was offered for a profile with only the placeholder name");
        QVERIFY2(!shown.contains(qsl("Offline button")), qPrintable(shown));
        auto* pDraftSubtitle = pDialog->findChild<QLabel*>(qsl("connectionInspectorSubtitleLabel"));
        QVERIFY(pDraftSubtitle);
        QVERIFY2(pDraftSubtitle->text().contains(qsl("name your profile"), Qt::CaseInsensitive), qPrintable(pDraftSubtitle->text()));

        pDialog->host_name_entry->setText(mProfileUrl);
        shown = pDialog->notificationAreaMessageBox->text();
        QVERIFY2(shown.contains(qsl("Please enter a name for this profile.")), qPrintable(shown));
        QVERIFY2(!pDialog->connect_button->isEnabled(), "Connect was offered for a profile with only the placeholder name");

        pDialog->host_name_entry->clear();
        pDialog->profile_name_entry->setText(qsl("ConnDialogNewProfile-Named"));
        shown = pDialog->notificationAreaMessageBox->text();
        QVERIFY2(pDialog->offline_button->isEnabled(), "A named profile could not be opened offline");
        QVERIFY2(shown.contains(qsl("Offline button")), qPrintable(shown));
    }

    void test_aNewProfilesTileFollowsTheNameTyped()
    {
        auto* pDialog = dialog();
        QVERIFY2(pDialog, "No connection dialog to test against");
        pDialog->slot_addProfile();
        QListWidgetItem* pItem = pDialog->listWidget_profiles->currentItem();
        QVERIFY(pItem);
        const QSize size = pDialog->listWidget_profiles->iconSize();
        auto tileShows = [&](const QString& name) {
            return pItem->icon().pixmap(size).toImage() == pDialog->customIcon(name, std::nullopt).pixmap(size).toImage();
        };
        QVERIFY2(tileShows(pDialog->profile_name_entry->text()), "The new profile's tile does not show the placeholder to begin with");

        const QString typed = qsl("ConnDialogNewProfile-Tile");
        pDialog->profile_name_entry->setText(typed);

        QVERIFY2(tileShows(typed), "The new profile's tile did not follow the name typed");

        QVERIFY2(!pDialog->mProfileList.isEmpty(), "No existing profile to clash with");
        pDialog->profile_name_entry->setText(pDialog->mProfileList.constFirst());
        QVERIFY2(tileShows(dlgConnectionProfiles::tr("new profile name")), "The new profile's tile shows a name another profile already has");
    }

    // A profile saved under the placeholder's text keeps the artwork it was given
    void test_aSavedProfileNamedLikeThePlaceholderKeepsItsTile()
    {
        auto* pDialog = dialog();
        QVERIFY2(pDialog, "No connection dialog to test against");
        const QString placeholderName = dlgConnectionProfiles::tr("new profile name");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, placeholderName)));
        pDialog->mpTabBar->setCurrentIndex(dlgConnectionProfiles::scmMyGamesTab);
        pDialog->fillout_form();
        const auto saved = pDialog->findData(*pDialog->listWidget_profiles, placeholderName, dlgConnectionProfiles::csmNameRole);
        QVERIFY2(!saved.isEmpty(), "The saved profile is not listed");
        pDialog->listWidget_profiles->setCurrentItem(saved.first());
        QPixmap artwork(pDialog->listWidget_profiles->iconSize());
        artwork.fill(Qt::magenta);
        saved.first()->setIcon(QIcon(artwork));

        pDialog->profile_name_entry->setText(qsl("%1 renamed").arg(placeholderName));

        QVERIFY2(saved.first()->icon().pixmap(artwork.size()).toImage() == artwork.toImage(), "A saved profile's artwork was replaced by a generated tile");
        pDialog->profile_name_entry->setText(placeholderName);
        QVERIFY(QDir(MudletApp::getMudletPath(enums::profileHomePath, placeholderName)).removeRecursively());
        pDialog->fillout_form();
    }

    // Its address and port are how Mudlet recognises the tutorial, not a server
    // to reach, and it has no character to sign in as
    void test_theTutorialIsShownAsBuiltIntoMudlet()
    {
        auto* pDialog = dialog();
        QVERIFY2(pDialog, "No connection dialog to test against");
        pDialog->mpTabBar->setCurrentIndex(dlgConnectionProfiles::scmAllGamesTab);
        const auto tutorials = pDialog->findData(*pDialog->listWidget_profiles, qsl("Mudlet Tutorial"), dlgConnectionProfiles::csmNameRole);
        QVERIFY2(!tutorials.isEmpty(), "The catalog does not list the Mudlet Tutorial");
        const QList<QWidget*> serverDetails{pDialog->host_name_entry, pDialog->port_entry, pDialog->port_ssl_tsl, pDialog->label_serverUrl, pDialog->label_port};
        const QList<QWidget*> signIn{pDialog->login_entry, pDialog->character_password_entry, pDialog->label_characterName, pDialog->label_password};

        pDialog->listWidget_profiles->setCurrentItem(tutorials.first());

        QCOMPARE(pDialog->host_name_entry->text(), qsl("localhost"));
        QVERIFY2(!pDialog->mpTutorialBuiltInLabel->isHidden(), "The tutorial is not said to be built into Mudlet");
        for (QWidget* pWidget : serverDetails + signIn) {
            QVERIFY2(pWidget->isHidden(), qPrintable(qsl("%1 is offered for the tutorial").arg(pWidget->objectName())));
        }

        // Renamed, it is no longer the tutorial, and its address is what it will connect to
        const QSize size = pDialog->listWidget_profiles->iconSize();
        const QImage tileBefore = tutorials.first()->icon().pixmap(size).toImage();
        pDialog->profile_name_entry->setText(qsl("My tutorial"));
        QVERIFY2(tutorials.first()->icon().pixmap(size).toImage() == tileBefore, "Only a new profile's tile should follow the name typed");
        QVERIFY2(pDialog->mpTutorialBuiltInLabel->isHidden(), "A renamed tutorial is still said to be built into Mudlet");
        for (QWidget* pWidget : serverDetails + signIn) {
            QVERIFY2(!pWidget->isHidden(), qPrintable(qsl("%1 is missing from a renamed tutorial").arg(pWidget->objectName())));
        }
        pDialog->profile_name_entry->setText(qsl("Mudlet Tutorial"));

        pDialog->slot_addProfile();

        QVERIFY2(pDialog->mpTutorialBuiltInLabel->isHidden(), "A new profile is said to be built into Mudlet");
        for (QWidget* pWidget : serverDetails + signIn) {
            QVERIFY2(!pWidget->isHidden(), qPrintable(qsl("%1 is missing from a new profile").arg(pWidget->objectName())));
        }
    }
};

#include "ConnectionDialogNewProfileTest.moc"
MUDLET_GROUPED_TEST_MAIN(ConnectionDialogNewProfileTest)

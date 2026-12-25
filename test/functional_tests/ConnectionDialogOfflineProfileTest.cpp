/***************************************************************************
 *   Copyright (C) 2026 by Michael Conley - sousesider@gmail.com           *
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
 * Whether the connection dialog offers to open a profile that has no game server
 * address, and says why Connect is unavailable. Loading one was never the broken
 * half - "--profile <name> --offline" against a profile with no url already
 * worked - so what is measured here is what the dialog makes reachable, not the
 * load path behind the button: the dialog creates such profiles itself, and
 * dimming Offline left them listed under My games and unreachable, with nothing
 * said, as a disabled button cannot show its own tooltip. See issue #10756.
 * It also holds the dialog's "Copy settings only" carriage return case (#10631).
 *
 * Also that showing a game from the catalog writes nothing into its folder, and
 * that what the folder then lacks still comes from the catalog wherever the
 * profile's details are read, copied or renamed.
 *
 * Run with: ctest -R ConnectionDialogOfflineProfileTest -V
 */

#include "PortableModeTestHelper.h"
#include "CredentialManager.h"
#include "MudletInstanceCoordinator.h"
#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "TGameDetails.h"
#include "TelnetUri.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

#include <QtTest/QtTest>

#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>
#include <algorithm>

#if defined(INCLUDE_OWN_QT6_KEYCHAIN)
#include <qtkeychain/keychain.h>
#else
#include <qt6keychain/keychain.h>
#endif

#include "GroupedTest.h"

using namespace std::chrono_literals;

class ConnectionDialogOfflineProfileTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mXdgDir;
    QByteArray mSavedXdg;

    // A folder and nothing else, which is what the dialog's own New button
    // leaves behind when the name is committed and the address never filled in
    const QString mAddresslessProfile = qsl("Addressless-ConnDialogOffline");
    // A game from the catalog with an empty folder, whose details all come from the catalog
    const QString mCatalogProfile = qsl("Achaea");
    // A catalog game the catalog turns TLS on for
    const QString mSecureCatalogProfile = qsl("StickMUD");
    // More catalog games with empty folders, one per case that changes what is in its folder
    const QString mPortEditedSecureCatalogProfile = qsl("Icesus");
    const QString mCopiedSecureCatalogProfile = qsl("Accursed Lands");
    const QString mRenamedCatalogProfile = qsl("Aardwolf");
    const QString mAddressSavedCatalogProfile = qsl("Slothmud");
    const QString mUncopyableCatalogProfile = qsl("Materia Magica");
    const QString mAutoLoginSecureCatalogProfile = qsl("MorgenGrauen");
    const QString mAutoLoginIreCatalogProfile = qsl("Lusternia");
    // A catalog game with no folder at all
    const QString mUnopenedCatalogProfile = qsl("3Scapes");
    // Not from the catalog, with every detail saved
    const QString mSavedProfile = qsl("Saved-ConnDialogOffline");
    // Every checkbox the dialog saves ticked, and no address: showing a profile after this one
    // changes each box, and validation along the way finds no address to connect to
    const QString mTickedProfile = qsl("Ticked-ConnDialogOffline");
    // Not from the catalog, with saves made at different times
    const QString mSavesProfile = qsl("Saves-ConnDialogOffline");

    dlgConnectionProfiles* dialog() const { return mudlet::self()->mpConnectionDialog.data(); }

    void selectTestProfile() { selectProfile(mAddresslessProfile); }

    void selectProfile(const QString& name)
    {
        auto* pDialog = dialog();
        const auto items = pDialog->findData(*pDialog->listWidget_profiles, name, dlgConnectionProfiles::csmNameRole);
        QVERIFY2(!items.isEmpty(), qPrintable(qsl("%1 is missing from the games list").arg(name)));
        pDialog->listWidget_profiles->setCurrentItem(items.first());
    }

    QString saved(const QString& profile, const QString& item) const { return MudletApp::readProfileData(profile, item); }

    bool savedAtAll(const QString& profile, const QString& item) const { return QFileInfo::exists(MudletApp::getMudletPath(enums::profileDataItemPath, profile, item)); }

    bool passwordLoadScheduled() const
    {
        return std::ranges::any_of(dialog()->findChildren<QTimer*>(), [](const QTimer* timer) {
            return timer->isActive() && timer->property("profileName").isValid();
        });
    }

    QStringList profileDirsOnDisk() const { return QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot); }

    QStringList profileDirsMadeSince(const QStringList& before) const
    {
        QStringList made;
        for (const QString& name : profileDirsOnDisk()) {
            if (!before.contains(name)) {
                made << name;
            }
        }
        return made;
    }

    // what each case that queues a copy leaves behind, should it fail before the copy is made
    void releaseQueuedCopy() const
    {
        dialog()->mKeychainOperationProfile.clear();
        dialog()->dropPendingCopy(dialog()->mPendingCopyProfile);
        dialog()->clearKeychainWait();
        mudlet::self()->setStorePasswordsSecurely(false);
    }

    bool waitForPasswordReadsToSettle() const
    {
        return QTest::qWaitFor(
                [this]() {
                    return dialog()->mKeychainOperationProfile.isEmpty() && !passwordLoadScheduled();
                },
                5s);
    }

    bool waitForTheCopy() const
    {
        return QTest::qWaitFor(
                [this]() {
                    return !dialog()->mCopyingProfile;
                },
                10s);
    }

    // A copy chosen before the keychain has answered for the source's password has to wait for it, as
    // the password it copies is the one in the field
    void copyDuringThePasswordRead(const QString& profile, void (dlgConnectionProfiles::*copy)())
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString copiedProfile = profile + qsl("1");
        const QString password = qsl("pending-read-secret");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        mudlet::self()->setStorePasswordsSecurely(true);
        const auto restore = qScopeGuard([this, profile, copiedProfile]() {
            releaseQueuedCopy();
            CredentialManager::removeCredential(profile, qsl("character"));
            CredentialManager::removeCredential(copiedProfile, qsl("character"));
        });
        QVERIFY(CredentialManager::storeCredential(profile, qsl("character"), password));
        QVERIFY(MudletApp::writeProfileData(profile, qsl("url"), qsl("example.org")).first);
        QVERIFY(MudletApp::writeProfileData(profile, qsl("port"), qsl("4000")).first);
        dialog()->fillout_form();
        selectTestProfile();
        QVERIFY(waitForPasswordReadsToSettle());
        selectProfile(profile);
        // stands in for the read slot_loadPasswordAsync() starts, which then finds this one in flight and leaves it be
        dialog()->mKeychainOperationProfile = profile;
        QVERIFY2(dialog()->character_password_entry->text().isEmpty(), "the password is already in the field, so this proves nothing");

        (dialog()->*copy)();
        QTest::qWait(50ms);
        dialog()->passwordRetrieved(profile, true, password, QString());

        QVERIFY2(waitForTheCopy(), "the copy never finished");
        QTRY_COMPARE(dialog()->profile_name_entry->text(), copiedProfile);
        QCOMPARE(dialog()->character_password_entry->text(), password);
        QTRY_COMPARE(CredentialManager::retrieveCredential(copiedProfile, qsl("character")), password);
        QVERIFY2(!dialog()->mKeychainWaitShown && dialog()->listWidget_profiles->isEnabled(), "the dialog was left waiting for the keychain");
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - cannot redirect the config dir for this test");
        }

        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        QVERIFY(mXdgDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mXdgDir.path()))); // profiles/ = XDG opt-in
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles/%2").arg(mXdgDir.path(), mAddresslessProfile)));
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles/%2").arg(mXdgDir.path(), mCatalogProfile)));
        for (const QString& name : {mSecureCatalogProfile,
                                    mPortEditedSecureCatalogProfile,
                                    mCopiedSecureCatalogProfile,
                                    mRenamedCatalogProfile,
                                    mAddressSavedCatalogProfile,
                                    mUncopyableCatalogProfile,
                                    mAutoLoginSecureCatalogProfile,
                                    mAutoLoginIreCatalogProfile,
                                    mSavedProfile,
                                    mTickedProfile,
                                    mSavesProfile}) {
            QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles/%2").arg(mXdgDir.path(), name)));
        }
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
        // only now, as a profile set to log in on its own would have been opened instead of the dialog
        for (const QString& item : {qsl("ssl_tsl"), qsl("autologin"), qsl("autoreconnect")}) {
            QVERIFY(MudletApp::writeProfileData(mTickedProfile, item, QString::number(Qt::Checked)).first);
        }
        QVERIFY(MudletApp::writeProfileData(mSavedProfile, qsl("url"), qsl("example.org")).first);
        QVERIFY(MudletApp::writeProfileData(mSavedProfile, qsl("port"), qsl("4000")).first);
        QVERIFY(MudletApp::writeProfileData(mSavedProfile, qsl("ssl_tsl"), QString::number(Qt::Checked)).first);
    }

    void cleanupTestCase()
    {
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
        delete mudlet::self();
    }

    void test_copyingSettingsOnlyKeepsACarriageReturn()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString source = qsl("CarriageReturn-ConnDialogOffline");
        const QString copy = qsl("CarriageReturnCopy-ConnDialogOffline");
        const QDir sourceDir(MudletApp::getMudletPath(enums::profileXmlFilesPath, source));
        QVERIFY(sourceDir.mkpath(sourceDir.absolutePath()));
        QFile saved(sourceDir.absoluteFilePath(qsl("2026-01-01#00-00-00.xml")));
        QVERIFY(saved.open(QFile::WriteOnly));
        saved.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE MudletPackage>\n<MudletPackage version=\"1.001\">\n"
                    "<HostPackage><Host><mCommandSeparator>a&#13;b</mCommandSeparator></Host></HostPackage>\n</MudletPackage>\n");
        saved.close();

        dialog()->copyProfileSettingsOnly(source, copy);

        QFile copied(QDir(MudletApp::getMudletPath(enums::profileXmlFilesPath, copy)).absoluteFilePath(qsl("Copied profile (settings only).xml")));
        QVERIFY2(copied.open(QFile::ReadOnly), qPrintable(copied.fileName()));
        const QByteArray contents = copied.readAll();
        const qsizetype start = contents.indexOf("<mCommandSeparator>");
        QVERIFY2(start >= 0, contents.constData());
        const qsizetype end = contents.indexOf("</mCommandSeparator>", start);
        QVERIFY2(end >= 0, contents.constData());
        const QByteArray element = contents.mid(start, end - start);
        QVERIFY2(!element.contains('\r'), qPrintable(qsl("raw CR in the copy: %1").arg(QString::fromLatin1(element.toHex(' ')))));
        QVERIFY2(element.contains("a&#13;b"), element.constData());
    }

    void test_offlineIsOfferedForAProfileWithNoServerAddress()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        selectTestProfile();

        QVERIFY2(dialog()->host_name_entry->text().trimmed().isEmpty(), "The test profile has an address after all, so this proves nothing");
        QVERIFY2(dialog()->offline_button->isEnabled(), "A profile with no server address cannot be opened offline");
        QVERIFY2(!dialog()->connect_button->isEnabled(), "Connect was offered for a profile with nowhere to connect to");
    }

    // The reason lived only in the disabled button's tooltip, and Qt does not
    // deliver a tooltip to a disabled widget - so the dialog said nothing at all
    void test_theMissingAddressIsExplainedWhereItCanBeRead()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        selectTestProfile();

        QVERIFY2(dialog()->notificationArea->isVisible(), "Nothing on screen says why this profile cannot be connected to");
        QVERIFY2(!dialog()->notificationAreaMessageBox->text().trimmed().isEmpty(), "The notification area is showing, but with no text in it");
    }

    // Typing an address and taking it away again goes through a different path
    // from selecting the profile, and that one dimmed both buttons by hand
    void test_clearingTheAddressLeavesOfflineAvailable()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        selectTestProfile();

        dialog()->host_name_entry->setText(qsl("localhost"));
        QVERIFY2(dialog()->connect_button->isEnabled(), "An address was entered and Connect stayed dimmed");
        QVERIFY2(dialog()->offline_button->isEnabled(), "An address was entered and Offline stayed dimmed");

        dialog()->host_name_entry->clear();
        QVERIFY2(!dialog()->connect_button->isEnabled(), "Connect stayed available with the address taken away");
        QVERIFY2(dialog()->offline_button->isEnabled(), "Taking the address away took the Offline button with it");
    }

    // Showing a profile is not editing it, so the catalog's details must not be written into the
    // folder, where they would outlive any later change to the catalog
    void test_selectingACatalogGameWritesNothingIntoItsFolder()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        selectProfile(mTickedProfile);
        QVERIFY2(dialog()->autologin_checkBox->isChecked() && dialog()->auto_reconnect->isChecked() && dialog()->port_ssl_tsl->isChecked(),
                 "The profile shown first has a box unticked, so showing the game next changes nothing in it and this proves nothing");
        QVERIFY2(!dialog()->connect_button->isEnabled(), "The profile shown first can be connected to, so Connect being offered next proves nothing");
        selectProfile(mCatalogProfile);

        QVERIFY2(!dialog()->host_name_entry->text().isEmpty(), "The catalog gave the game no address, so this proves nothing");
        QVERIFY2(!dialog()->port_entry->text().isEmpty(), "The catalog gave the game no port, so this proves nothing");
        for (const QString& item : {qsl("url"), qsl("port"), qsl("ssl_tsl"), qsl("description"), qsl("autologin"), qsl("autoreconnect")}) {
            QVERIFY2(!QFileInfo::exists(MudletApp::getMudletPath(enums::profileDataItemPath, mCatalogProfile, item)), qPrintable(qsl("selecting the game wrote its %1 file").arg(item)));
        }
        QVERIFY2(dialog()->connect_button->isEnabled(), "the catalog's details were not validated once the form was filled in");
    }

    // Editing a catalog game's port saves only the port, and that must not cost it the catalog's Secure
    void test_savingOnlyThePortOfASecureCatalogGameKeepsItSecure()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const auto game = TGameDetails::findGame(mPortEditedSecureCatalogProfile);
        QVERIFY2(game != TGameDetails::scmDefaultGames.end() && (*game).tlsEnabled, "The game is not one the catalog turns TLS on for, so this proves nothing");
        selectTestProfile();
        selectProfile(mPortEditedSecureCatalogProfile);
        QVERIFY2(dialog()->port_ssl_tsl->isChecked(), "the catalog turns TLS on for the game, and showing it showed Secure off");

        const QString editedPort = QString::number((*game).port + 1);
        dialog()->port_entry->setText(editedPort);
        QVERIFY2(saved(mPortEditedSecureCatalogProfile, qsl("port")) == editedPort, "editing the port did not save it, so this proves nothing");
        QVERIFY2(!savedAtAll(mPortEditedSecureCatalogProfile, qsl("ssl_tsl")), "editing the port saved Secure as well, so this proves nothing");
        selectTestProfile();
        selectProfile(mPortEditedSecureCatalogProfile);
        QVERIFY2(dialog()->port_ssl_tsl->isChecked(), "once its port was saved the game was shown with Secure off, so it would connect in plain text");

        dialog()->slot_copyProfile();
        QVERIFY2(waitForTheCopy(), "the copy never finished");
        const QString copy = mPortEditedSecureCatalogProfile + qsl("1");
        QCOMPARE(saved(copy, qsl("port")), editedPort);
        QCOMPARE(saved(copy, qsl("ssl_tsl")), QString::number(Qt::Checked));
        selectTestProfile();
        selectProfile(copy);
        QVERIFY2(dialog()->port_ssl_tsl->isChecked(), "the copy of the game was shown with Secure off");
    }

    // The player's own Secure choice is kept in ssl_tsl, which the catalog's default must not override
    void test_aSavedSecureChoiceBeatsTheCatalogs()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        QVERIFY(MudletApp::writeProfileData(mSecureCatalogProfile, qsl("ssl_tsl"), QString::number(Qt::Unchecked)).first);
        selectTestProfile();
        selectProfile(mSecureCatalogProfile);

        QVERIFY2(!dialog()->port_entry->text().isEmpty(), "The catalog gave the game no port, so this proves nothing");
        QVERIFY2(!dialog()->port_ssl_tsl->isChecked(), "the catalog's TLS default replaced the Secure choice saved for the profile");
    }

    // A copy's name is not in the catalog, so it has to be given the details the original only had from there
    void test_aCopyOfACatalogGameKeepsItsDetails()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const auto game = TGameDetails::findGame(mSecureCatalogProfile);
        QVERIFY(game != TGameDetails::scmDefaultGames.end());
        QVERIFY(MudletApp::writeProfileData(mSecureCatalogProfile, qsl("ssl_tsl"), QString::number(Qt::Unchecked)).first);
        selectTestProfile();
        selectProfile(mSecureCatalogProfile);

        dialog()->slot_copyProfile();
        const QString copy = mSecureCatalogProfile + qsl("1");
        QVERIFY2(waitForTheCopy(), "the copy never finished");
        QCOMPARE(saved(copy, qsl("url")), (*game).hostUrl);
        QCOMPARE(saved(copy, qsl("port")), QString::number((*game).port));
        QVERIFY2(saved(copy, qsl("ssl_tsl")) == QString::number(Qt::Unchecked), "the copy did not keep the TLS the player had turned off");
        QCOMPARE(saved(copy, qsl("description")), (*game).description);

        selectProfile(mSecureCatalogProfile);
        dialog()->slot_copyOnlySettingsOfProfile();
        const QString settingsCopy = mSecureCatalogProfile + qsl("2");
        QCOMPARE(saved(settingsCopy, qsl("url")), (*game).hostUrl);
        QCOMPARE(saved(settingsCopy, qsl("port")), QString::number((*game).port));
        QVERIFY2(saved(settingsCopy, qsl("ssl_tsl")) == QString::number(Qt::Unchecked), "the settings copy did not keep the TLS the player had turned off");
        QCOMPARE(saved(settingsCopy, qsl("description")), (*game).description);
    }

    // What the copy is given comes from the catalog, not from a form that may hold an edit refused as invalid
    void test_aCopyOfAnUntouchedCatalogGameGetsTheCatalogsDetails()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const auto game = TGameDetails::findGame(mCopiedSecureCatalogProfile);
        QVERIFY2(game != TGameDetails::scmDefaultGames.end() && (*game).tlsEnabled && !(*game).websiteInfo.isEmpty(), "The game is not one this case can tell anything from");
        selectTestProfile();
        selectProfile(mCopiedSecureCatalogProfile);
        dialog()->port_entry->setText(qsl("70000"));
        QVERIFY2(!savedAtAll(mCopiedSecureCatalogProfile, qsl("port")), "the out of range port was saved, so this proves nothing");

        dialog()->slot_copyProfile();
        QVERIFY2(waitForTheCopy(), "the copy never finished");
        const QString copy = mCopiedSecureCatalogProfile + qsl("1");
        QCOMPARE(saved(copy, qsl("url")), (*game).hostUrl);
        QCOMPARE(saved(copy, qsl("port")), QString::number((*game).port));
        QCOMPARE(saved(copy, qsl("ssl_tsl")), QString::number(Qt::Checked));
        QCOMPARE(saved(copy, qsl("description")), (*game).description);
        QCOMPARE(saved(copy, qsl("website")), (*game).websiteInfo);
    }

    // Opening a profile loads its newest save by modification time, so the copy has to keep the time of each save
    void test_aCopyOpensTheSameSaveAsTheOriginal()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QDir saves(MudletApp::getMudletPath(enums::profileXmlFilesPath, mSavesProfile));
        QVERIFY(saves.mkpath(saves.absolutePath()));
        const QString newest = qsl("2026-01-02#00-00-00.xml");
        // the editor's autosave sorts, and so is copied, after the dated saves
        const QList<QPair<QString, int>> savesAndAgeInDays{{qsl("2026-01-01#00-00-00.xml"), 2}, {newest, 1}, {qsl("autosave.xml"), 30}};
        for (const auto& [name, ageInDays] : savesAndAgeInDays) {
            QFile save(saves.absoluteFilePath(name));
            QVERIFY(save.open(QIODevice::WriteOnly));
            QVERIFY(save.write("<MudletPackage/>") > 0);
            QVERIFY(save.flush());
            QVERIFY(save.setFileTime(QDateTime::currentDateTime().addDays(-ageInDays), QFileDevice::FileModificationTime));
        }
        QCOMPARE(saves.entryList({qsl("*.xml")}, QDir::Files, QDir::Time).first(), newest);
        selectTestProfile();
        selectProfile(mSavesProfile);

        dialog()->slot_copyProfile();
        QVERIFY2(waitForTheCopy(), "the copy never finished");
        const QDir copiedSaves(MudletApp::getMudletPath(enums::profileXmlFilesPath, mSavesProfile + qsl("1")));
        for (const auto& save : savesAndAgeInDays) {
            QCOMPARE(QFileInfo(copiedSaves.absoluteFilePath(save.first)).lastModified(), QFileInfo(saves.absoluteFilePath(save.first)).lastModified());
            QCOMPARE(QFileInfo(copiedSaves.absoluteFilePath(save.first)).size(), QFileInfo(saves.absoluteFilePath(save.first)).size());
        }
        QCOMPARE(copiedSaves.entryList({qsl("*.xml")}, QDir::Files, QDir::Time).first(), newest);
    }

    // ssl_tsl is one of the connection details a settings copy carries over, with the address and port
    void test_aSettingsCopyKeepsTheSecureChoice()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        selectTestProfile();
        selectProfile(mSavedProfile);
        QVERIFY2(dialog()->port_ssl_tsl->isChecked(), "Secure is not shown ticked for the profile, so this proves nothing");

        dialog()->slot_copyOnlySettingsOfProfile();
        const QString settingsCopy = mSavedProfile + qsl("1");
        QCOMPARE(saved(settingsCopy, qsl("port")), qsl("4000"));
        QCOMPARE(saved(settingsCopy, qsl("ssl_tsl")), QString::number(Qt::Checked));
    }

    // With passwords stored securely the "password" file a settings copy takes is empty, so the copy has to be given the password itself
    void test_aSettingsCopyKeepsASecurelyStoredPassword()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString profile = qsl("SecurePassword-ConnDialogOffline");
        const QString settingsCopy = profile + qsl("1");
        const QString password = qsl("settings-copy-secret");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        mudlet::self()->setStorePasswordsSecurely(true);
        const auto restore = qScopeGuard([profile, settingsCopy]() {
            mudlet::self()->setStorePasswordsSecurely(false);
            CredentialManager::removeCredential(profile, qsl("character"));
            CredentialManager::removeCredential(settingsCopy, qsl("character"));
        });
        QVERIFY(CredentialManager::storeCredential(profile, qsl("character"), password));
        QVERIFY(MudletApp::writeProfileData(profile, qsl("url"), qsl("example.org")).first);
        QVERIFY(MudletApp::writeProfileData(profile, qsl("port"), qsl("4000")).first);
        dialog()->fillout_form();
        selectTestProfile();
        selectProfile(profile);
        QTRY_COMPARE(dialog()->character_password_entry->text(), password);
        // an invalid port is not saved, so the copy does not have it and must not keep its error
        dialog()->port_entry->setText(qsl("70000"));
        QVERIFY(dialog()->notificationAreaMessageBox->text().contains(qsl("65535")));

        dialog()->slot_copyOnlySettingsOfProfile();
        QCOMPARE(dialog()->profile_name_entry->text(), settingsCopy);
        QCOMPARE(dialog()->character_password_entry->text(), password);
        QTRY_COMPARE(CredentialManager::retrieveCredential(settingsCopy, qsl("character")), password);
        QVERIFY2(!dialog()->mCopyingProfile, "the settings copy left the copying flag up");
        QCOMPARE(saved(settingsCopy, qsl("port")), qsl("4000"));
        QVERIFY2(!dialog()->notificationAreaMessageBox->text().contains(qsl("65535")), qPrintable(dialog()->notificationAreaMessageBox->text()));

        // a copy that cannot be made, here for want of a name, must lower the flag too
        selectProfile(profile);
        dialog()->profile_name_entry->clear();
        dialog()->slot_copyOnlySettingsOfProfile();
        QVERIFY2(!dialog()->mCopyingProfile, "a settings copy that was not made left the copying flag up");
    }

    void test_aSettingsCopyMadeDuringThePasswordReadGetsThePassword()
    {
        copyDuringThePasswordRead(qsl("PendingReadSettings-ConnDialogOffline"), &dlgConnectionProfiles::slot_copyOnlySettingsOfProfile);
    }

    void test_aCopyMadeDuringThePasswordReadGetsThePassword() { copyDuringThePasswordRead(qsl("PendingReadCopy-ConnDialogOffline"), &dlgConnectionProfiles::slot_copyProfile); }

    // The games tabs stay out of reach while a copy waits, as switching them picks another profile, which the copy would take instead
    void test_aQueuedCopyKeepsItsSourceAcrossTheGamesTabs()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString game = qsl("ZombieMUD");
        const QString password = qsl("tab-switch-secret");
        QVERIFY(!QDir(MudletApp::getMudletPath(enums::profileHomePath, game)).exists());
        mudlet::self()->setStorePasswordsSecurely(true);
        const int shownTab = dialog()->mpTabBar->currentIndex();
        const QStringList listedBefore = profileDirsOnDisk();
        const auto restore = qScopeGuard([this, game, shownTab, listedBefore]() {
            releaseQueuedCopy();
            CredentialManager::removeCredential(game, qsl("character"));
            for (const QString& made : profileDirsMadeSince(listedBefore)) {
                CredentialManager::removeCredential(made, qsl("character"));
                QDir(MudletApp::getMudletPath(enums::profileHomePath, made)).removeRecursively();
            }
            dialog()->mpTabBar->setCurrentIndex(shownTab);
        });
        dialog()->mpTabBar->setCurrentIndex(dlgConnectionProfiles::scmAllGamesTab);
        selectProfile(mUnopenedCatalogProfile);
        QVERIFY(waitForPasswordReadsToSettle());
        selectProfile(game);
        dialog()->mKeychainOperationProfile = game;

        dialog()->slot_copyProfile();
        // what a click on the other tab does, if it can be clicked
        if (dialog()->mpTabBar->isEnabled()) {
            dialog()->mpTabBar->setCurrentIndex(dlgConnectionProfiles::scmMyGamesTab);
        }
        QTest::qWait(50ms);
        dialog()->passwordRetrieved(game, true, password, QString());
        QVERIFY2(waitForTheCopy(), "the copy never finished");
        QTest::qWait(50ms);

        QCOMPARE(profileDirsMadeSince(listedBefore), QStringList{game + qsl("1")});
        QTRY_COMPARE(CredentialManager::retrieveCredential(game + qsl("1"), qsl("character")), password);
        QVERIFY2(!dialog()->mKeychainWaitShown, "the dialog was left waiting for the keychain");
    }

    // A read that never answered leaves nothing to copy, and the player has to be told rather than handed a copy without its password
    void test_aCopyWaitingOnAReadThatTimesOutSaysSo()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString profile = qsl("TimedOutRead-ConnDialogOffline");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        mudlet::self()->setStorePasswordsSecurely(true);
        const auto restore = qScopeGuard([this]() {
            releaseQueuedCopy();
        });
        dialog()->fillout_form();
        selectTestProfile();
        QVERIFY(waitForPasswordReadsToSettle());
        selectProfile(profile);
        dialog()->mKeychainOperationProfile = profile;

        dialog()->slot_copyOnlySettingsOfProfile();
        dialog()->passwordRetrieved(profile, false, QString(), qsl("Operation timed out"), true);

        QVERIFY2(!QDir(MudletApp::getMudletPath(enums::profileHomePath, profile + qsl("1"))).exists(), "a copy was made without the password that could not be read");
        QVERIFY2(dialog()->notificationArea->isVisible() && dialog()->notificationAreaMessageBox->text().contains(qsl("copied")), qPrintable(dialog()->notificationAreaMessageBox->text()));
        QVERIFY2(!dialog()->mKeychainWaitShown && dialog()->listWidget_profiles->isEnabled(), "the dialog was left waiting for the keychain");
    }

    // Another profile's read answering first must neither unlock the form nor run a copy waiting on its own profile's deferred read
    void test_aCopyWaitsForItsDeferredPasswordLoad()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString profile = qsl("DeferredReadCopy-ConnDialogOffline");
        const QString settingsCopy = profile + qsl("1");
        const QString password = qsl("deferred-copy-secret");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        mudlet::self()->setStorePasswordsSecurely(true);
        const auto restore = qScopeGuard([this, profile, settingsCopy]() {
            dialog()->mDeferredPasswordLoadProfile.clear();
            releaseQueuedCopy();
            CredentialManager::removeCredential(profile, qsl("character"));
            CredentialManager::removeCredential(settingsCopy, qsl("character"));
        });
        QVERIFY(CredentialManager::storeCredential(profile, qsl("character"), password));
        dialog()->fillout_form();
        selectTestProfile();
        QVERIFY(waitForPasswordReadsToSettle());
        dialog()->mKeychainOperationProfile = qsl("profile-being-read");
        selectProfile(profile);
        QTRY_COMPARE(dialog()->mDeferredPasswordLoadProfile, profile);

        dialog()->slot_copyOnlySettingsOfProfile();
        QVERIFY2(dialog()->mKeychainWaitShown, "the copy did not wait for the deferred read");
        dialog()->passwordRetrieved(qsl("profile-being-read"), false, QString(), qsl("No stored credentials found"));
        QVERIFY2(dialog()->mKeychainWaitShown && !dialog()->listWidget_profiles->isEnabled(), "the other profile's answer unlocked the form under the queued copy");
        QVERIFY2(!QDir(MudletApp::getMudletPath(enums::profileHomePath, settingsCopy)).exists(), "the copy ran before its own profile's password was read");

        QTRY_COMPARE(dialog()->profile_name_entry->text(), settingsCopy);
        QTRY_COMPARE(CredentialManager::retrieveCredential(settingsCopy, qsl("character")), password);
        QVERIFY2(!dialog()->mKeychainWaitShown && dialog()->listWidget_profiles->isEnabled(), "the dialog was left waiting for the keychain");
    }

    // An unreadable saved password is not copied as an empty one, and the dialog says why there is no copy
    void test_aCopyWaitingOnAnUnreadablePasswordSaysSo()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString profile = qsl("UnreadableRead-ConnDialogOffline");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        mudlet::self()->setStorePasswordsSecurely(true);
        const auto restore = qScopeGuard([this]() {
            releaseQueuedCopy();
        });
        dialog()->fillout_form();
        selectTestProfile();
        QVERIFY(waitForPasswordReadsToSettle());
        selectProfile(profile);
        dialog()->mKeychainOperationProfile = profile;

        dialog()->slot_copyProfile();
        dialog()->passwordRetrieved(profile, false, QString(), CredentialManager::unreadableFileError(profile));

        QVERIFY2(!QDir(MudletApp::getMudletPath(enums::profileHomePath, profile + qsl("1"))).exists(), "a copy was made without the password that could not be read");
        QVERIFY2(dialog()->notificationAreaMessageBox->text().contains(qsl("copied")), qPrintable(dialog()->notificationAreaMessageBox->text()));
        QVERIFY2(!dialog()->mKeychainWaitShown && dialog()->listWidget_profiles->isEnabled(), "the dialog was left waiting for the keychain");
    }

    // A keychain refusing the read, as when its prompt is dismissed, leaves no password to copy either
    void test_aCopyWaitingOnARefusedKeychainReadSaysSo()
    {
#if defined(Q_OS_ANDROID)
        QSKIP("the KeyStore never refuses a read outright");
#endif
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString profile = qsl("RefusedRead-ConnDialogOffline");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        const QByteArray testMode = qgetenv("MUDLET_TEST_MODE");
        const auto restore = qScopeGuard([this, testMode]() {
            CredentialManager::jobStartHookForTesting() = nullptr;
            CredentialManager::forgetStoreRefusal();
            if (testMode.isNull()) {
                qunsetenv("MUDLET_TEST_MODE");
            } else {
                qputenv("MUDLET_TEST_MODE", testMode);
            }
            releaseQueuedCopy();
        });
        mudlet::self()->setStorePasswordsSecurely(true);
        dialog()->fillout_form();
        selectTestProfile();
        QVERIFY(waitForPasswordReadsToSettle());
        // in test mode the credential store never asks the keychain
        qunsetenv("MUDLET_TEST_MODE");
        CredentialManager::jobStartHookForTesting() = [](QKeychain::Job* job) {
            const QKeychain::Error error = qobject_cast<QKeychain::ReadPasswordJob*>(job) ? QKeychain::AccessDenied : QKeychain::NoError;
            QTimer::singleShot(100ms, job, [job, error]() {
                job->emitFinishedWithError(error, qsl("synthetic: refused"));
            });
            return false;
        };
        selectProfile(profile);
        QTRY_COMPARE(dialog()->mKeychainOperationProfile, profile);

        dialog()->slot_copyProfile();
        QTRY_VERIFY_WITH_TIMEOUT(dialog()->mKeychainOperationProfile.isEmpty(), 10000);

        QVERIFY2(!QDir(MudletApp::getMudletPath(enums::profileHomePath, profile + qsl("1"))).exists(), "a copy was made without the password the keychain would not give");
        QVERIFY2(dialog()->notificationAreaMessageBox->text().contains(qsl("copied")), qPrintable(dialog()->notificationAreaMessageBox->text()));
        QVERIFY2(!dialog()->mKeychainWaitShown && dialog()->listWidget_profiles->isEnabled(), "the dialog was left waiting for the keychain");
    }

    // A copy whose folder cannot be made must not be left listed, showing a password nothing saved
    void test_aSettingsCopyWithNoFolderSaysSo()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString profile = qsl("NoFolderCopy-ConnDialogOffline");
        const QString settingsCopy = profile + qsl("1");
        const QString blocker = MudletApp::getMudletPath(enums::profileHomePath, settingsCopy);
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        mudlet::self()->setStorePasswordsSecurely(true);
        const auto restore = qScopeGuard([profile, blocker]() {
            mudlet::self()->setStorePasswordsSecurely(false);
            CredentialManager::removeCredential(profile, qsl("character"));
            QFile::remove(blocker);
        });
        QVERIFY(CredentialManager::storeCredential(profile, qsl("character"), qsl("no-folder-secret")));
        // a file where the copy's folder belongs makes it impossible to create
        QFile blockingFile(blocker);
        QVERIFY(blockingFile.open(QIODevice::WriteOnly));
        blockingFile.close();
        dialog()->fillout_form();
        selectTestProfile();
        selectProfile(profile);
        QTRY_COMPARE(dialog()->character_password_entry->text(), qsl("no-folder-secret"));

        dialog()->slot_copyOnlySettingsOfProfile();
        QVERIFY2(dialog()->findData(*dialog()->listWidget_profiles, settingsCopy, dlgConnectionProfiles::csmNameRole).isEmpty(), "the copy that was not made is still listed");
        QVERIFY2(dialog()->notificationArea->isVisible() && dialog()->notificationAreaMessageBox->text().contains(qsl("folder")), qPrintable(dialog()->notificationAreaMessageBox->text()));
        QVERIFY(!dialog()->mCopyingProfile);
    }

    // A password the copy could not be given has to say so, not be cleared by the copy's own validation
    void test_aSettingsCopyThatCannotSaveThePasswordSaysSo()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString profile = qsl("UnsavablePassword-ConnDialogOffline");
        const QString settingsCopy = profile + qsl("1");
        const QString keyDir = qsl("%1/profiles/%2").arg(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation), settingsCopy);
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        mudlet::self()->setStorePasswordsSecurely(true);
        const auto restore = qScopeGuard([profile, keyDir]() {
            mudlet::self()->setStorePasswordsSecurely(false);
            CredentialManager::removeCredential(profile, qsl("character"));
            QDir(keyDir).removeRecursively();
        });
        QVERIFY(CredentialManager::storeCredential(profile, qsl("character"), qsl("unsavable-secret")));
        dialog()->fillout_form();
        selectTestProfile();
        selectProfile(profile);
        QTRY_COMPARE(dialog()->character_password_entry->text(), qsl("unsavable-secret"));
        // a directory where the copy's key file belongs makes it impossible to write
        QVERIFY(QDir().mkpath(keyDir + qsl("/encryption_key")));

        dialog()->slot_copyOnlySettingsOfProfile();
        QVERIFY2(dialog()->notificationArea->isVisible() && dialog()->notificationAreaMessageBox->text().contains(settingsCopy), qPrintable(dialog()->notificationAreaMessageBox->text()));
    }

    // Without secure storage the copy's password is the "password" file it took, so that is what its field has to show
    void test_aSettingsCopyShowsThePasswordItSaved()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString profile = qsl("FilePassword-ConnDialogOffline");
        const QString settingsCopy = profile + qsl("1");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        QVERIFY(MudletApp::writeProfileData(profile, qsl("password"), qsl("saved-secret")).first);
        dialog()->fillout_form();
        selectTestProfile();
        selectProfile(profile);
        QTRY_COMPARE(dialog()->character_password_entry->text(), qsl("saved-secret"));
        // an edit still waiting for its debounced save when the copy is made
        dialog()->character_password_entry->setText(qsl("unsaved-secret"));

        dialog()->slot_copyOnlySettingsOfProfile();
        QCOMPARE(dialog()->profile_name_entry->text(), settingsCopy);
        QCOMPARE(saved(settingsCopy, qsl("password")), qsl("saved-secret"));
        QTRY_COMPARE(dialog()->character_password_entry->text(), qsl("saved-secret"));
    }

    // A copy is picked in the list before its details are on disk, so the form has to show them once they are
    void test_aCopyShowsItsDetailsOnceMade_data()
    {
        QTest::addColumn<bool>("settingsOnly");
        QTest::newRow("copy") << false;
        QTest::newRow("settings only") << true;
    }

    void test_aCopyShowsItsDetailsOnceMade()
    {
        QFETCH(bool, settingsOnly);
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString profile = settingsOnly ? qsl("ShownSettingsCopy-ConnDialogOffline") : qsl("ShownCopy-ConnDialogOffline");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        QVERIFY(MudletApp::writeProfileData(profile, qsl("url"), qsl("shown.example.org")).first);
        QVERIFY(MudletApp::writeProfileData(profile, qsl("port"), qsl("4321")).first);
        QVERIFY(MudletApp::writeProfileData(profile, qsl("login"), qsl("shown-login")).first);
        dialog()->fillout_form();
        selectTestProfile();
        selectProfile(profile);
        QTRY_COMPARE(dialog()->host_name_entry->text(), qsl("shown.example.org"));

        const QString copy = profile + qsl("1");
        if (settingsOnly) {
            dialog()->slot_copyOnlySettingsOfProfile();
        } else {
            dialog()->slot_copyProfile();
        }
        QVERIFY2(waitForTheCopy(), "the copy never finished");
        QTRY_COMPARE(dialog()->profile_name_entry->text(), copy);
        QCOMPARE(saved(copy, qsl("url")), qsl("shown.example.org"));
        QTRY_COMPARE(dialog()->host_name_entry->text(), qsl("shown.example.org"));
        QCOMPARE(dialog()->port_entry->text(), qsl("4321"));
        QCOMPARE(dialog()->login_entry->text(), qsl("shown-login"));
        // as copyProfileWidget() left it, so typing renames the copy
        QCOMPARE(dialog()->profile_name_entry->selectedText(), copy);
    }

    // A settings copy of a game with no folder yet must leave a running full copy's flag up, as every other settings copy does
    void test_aSettingsCopyOfAnUnopenedGameKeepsAFullCopyRunning()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString profile = qsl("FullCopyRunning-ConnDialogOffline");
        // not one the other cases use, as its copy will match the game's address
        const QString unopenedGame = qsl("Clessidra");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
        QVERIFY(!QDir(MudletApp::getMudletPath(enums::profileHomePath, unopenedGame)).exists());
        dialog()->fillout_form();
        selectTestProfile();
        selectProfile(profile);

        dialog()->slot_copyProfile();
        QVERIFY(dialog()->mCopyingProfile);
        const int shownTab = dialog()->mpTabBar->currentIndex();
        const auto restore = qScopeGuard([this, shownTab, unopenedGame]() {
            // the button, not the flag: should this case fail, the flag is already down while the copy still runs
            QTest::qWaitFor(
                    [this]() {
                        return dialog()->mpCopyProfile->isEnabled();
                    },
                    10s);
            QDir(MudletApp::getMudletPath(enums::profileHomePath, unopenedGame + qsl("1"))).removeRecursively();
            dialog()->mpTabBar->setCurrentIndex(shownTab);
        });
        // only "All games" lists a game that has no folder
        dialog()->mpTabBar->setCurrentIndex(dlgConnectionProfiles::scmAllGamesTab);
        selectProfile(unopenedGame);
        dialog()->slot_copyOnlySettingsOfProfile();
        QVERIFY2(QDir(MudletApp::getMudletPath(enums::profileHomePath, unopenedGame + qsl("1"))).exists(), "the settings copy was not made");
        QVERIFY2(dialog()->mCopyingProfile, "the settings copy cleared the flag of the full copy still running");
        // and so must one of a profile that has a folder
        selectProfile(profile);
        dialog()->slot_copyOnlySettingsOfProfile();
        QVERIFY2(QDir(MudletApp::getMudletPath(enums::profileHomePath, profile + qsl("2"))).exists(), "the settings copy was not made");
        QVERIFY2(dialog()->mCopyingProfile, "the settings copy cleared the flag of the full copy still running");
        QVERIFY2(waitForTheCopy(), "the copy never finished");
    }

    // A renamed catalog game's new name is not in the catalog either
    void test_aRenamedCatalogGameKeepsItsDetails()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const auto game = TGameDetails::findGame(mRenamedCatalogProfile);
        QVERIFY(game != TGameDetails::scmDefaultGames.end());
        selectTestProfile();
        selectProfile(mRenamedCatalogProfile);

        const QString renamed = mRenamedCatalogProfile + qsl("-renamed");
        dialog()->profile_name_entry->setText(renamed);
        dialog()->slot_saveName();
        QVERIFY2(QDir(MudletApp::getMudletPath(enums::profileHomePath, renamed)).exists(), "the game's folder was not renamed");
        QCOMPARE(saved(renamed, qsl("url")), (*game).hostUrl);
        QCOMPARE(saved(renamed, qsl("port")), QString::number((*game).port));
        QCOMPARE(saved(renamed, qsl("description")), (*game).description);
        QCOMPARE(saved(renamed, qsl("website")), (*game).websiteInfo);
        selectTestProfile();
        selectProfile(renamed);
        QCOMPARE(dialog()->mud_description_textedit->toPlainText(), (*game).description);
    }

    // A copy that could not be made has to say so
    void test_aCopyThatCannotBeMadeSaysSo()
    {
        QVERIFY2(dialog(), "No connection dialog to test against");
        const QString copyPath = MudletApp::getMudletPath(enums::profileHomePath, mUncopyableCatalogProfile + qsl("1"));
        // a file where the copy's folder would go
        QFile blocker(copyPath);
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        selectTestProfile();
        selectProfile(mUncopyableCatalogProfile);

        dialog()->slot_copyProfile();
        QVERIFY2(waitForTheCopy(), "the copy never finished");
        QVERIFY2(!QDir(copyPath).exists(), "the copy's folder was made after all, so this proves nothing");
        QVERIFY2(dialog()->notificationArea->isVisible() && dialog()->notificationAreaMessageBox->text().contains(qsl("copy"), Qt::CaseInsensitive), "the copy could not be made and nothing said so");
        QVERIFY(QFile::remove(copyPath));
    }

    // A telnet:// link has to find a catalog game whose folder holds none of its details
    void test_aTelnetLinkFindsACatalogGameByTheCatalogsAddress()
    {
        auto* pMudlet = mudlet::self();
        const auto game = TGameDetails::findGame(mCatalogProfile);
        QVERIFY(game != TGameDetails::scmDefaultGames.end());
        QVERIFY2(!savedAtAll(mCatalogProfile, qsl("url")) && !savedAtAll(mCatalogProfile, qsl("port")), "The game's folder holds its address, so this proves nothing");
        QCOMPARE(pMudlet->findMatchingProfile((*game).hostUrl, (*game).port), mCatalogProfile);

        // with no folder there is no profile to open, so the link has to make one
        const auto unopened = TGameDetails::findGame(mUnopenedCatalogProfile);
        QVERIFY(unopened != TGameDetails::scmDefaultGames.end());
        QVERIFY(!QDir(MudletApp::getMudletPath(enums::profileHomePath, mUnopenedCatalogProfile)).exists());
        QVERIFY2(pMudlet->findMatchingProfile((*unopened).hostUrl, (*unopened).port).isEmpty(), "a link was matched to a catalog game that has no profile");

        // an address the player saved replaces the catalog's
        const auto addressSaved = TGameDetails::findGame(mAddressSavedCatalogProfile);
        QVERIFY(addressSaved != TGameDetails::scmDefaultGames.end());
        QVERIFY(MudletApp::writeProfileData(mAddressSavedCatalogProfile, qsl("url"), qsl("elsewhere.example")).first);
        QVERIFY2(pMudlet->findMatchingProfile((*addressSaved).hostUrl, (*addressSaved).port).isEmpty(), "the catalog's address was matched although the player saved another");
        QCOMPARE(pMudlet->findMatchingProfile(qsl("elsewhere.example"), (*addressSaved).port), mAddressSavedCatalogProfile);
    }

    // A link to an IP address names its profile after the whole address, in characters a profile name may have
    void test_aTelnetLinkToAnIpAddressMakesAUsableProfileName_data()
    {
        QTest::addColumn<QString>("host");
        QTest::addColumn<QString>("expectedName");

        QTest::newRow("IPv6") << qsl("2001:db8::1") << qsl("2001-db8--1");
        QTest::newRow("IPv6 loopback") << qsl("::1") << qsl("--1");
        QTest::newRow("IPv4") << qsl("192.0.2.10") << qsl("192.0.2.10");
        QTest::newRow("IPv6 zone ID") << qsl("fe80::1%a..b") << qsl("Fe80--1");
        QTest::newRow("host name") << qsl("game.example.com") << qsl("Game");
    }

    void test_aTelnetLinkToAnIpAddressMakesAUsableProfileName()
    {
        QFETCH(QString, host);
        QFETCH(QString, expectedName);
        TelnetUriData uriData;
        uriData.host = host;
        uriData.port = 4000;

        const QString name = mudlet::self()->createProfileForUri(uriData);
        const auto removeProfile = qScopeGuard([&name] {
            QDir(MudletApp::getMudletPath(enums::profileHomePath, name)).removeRecursively();
        });
        QCOMPARE(name, expectedName);
        QVERIFY2(MudletApp::firstInvalidProfileNameChar(name).isNull() && MudletApp::profileNameUsableAsIs(name), qPrintable(name));
        QCOMPARE(mudlet::self()->findMatchingProfile(host, 4000), name);
    }

    // Opening a profile without the dialog, as autologin, --profile and telnet:// links do, keeps the
    // saved address and Secure choice over the catalog's just as the dialog does. These last, as they load profiles
    void test_openingWithoutTheDialogKeepsTheSavedDetails()
    {
        const auto game = TGameDetails::findGame(mAutoLoginSecureCatalogProfile);
        QVERIFY2(game != TGameDetails::scmDefaultGames.end() && (*game).tlsEnabled, "The game is not one the catalog turns TLS on for, so this proves nothing");
        const QString savedUrl = qsl("elsewhere.example");
        const int savedPort = (*game).port + 1;
        QVERIFY(savedUrl != (*game).hostUrl);
        QVERIFY(MudletApp::writeProfileData(mAutoLoginSecureCatalogProfile, qsl("url"), savedUrl).first);
        QVERIFY(MudletApp::writeProfileData(mAutoLoginSecureCatalogProfile, qsl("port"), QString::number(savedPort)).first);
        QVERIFY(MudletApp::writeProfileData(mAutoLoginSecureCatalogProfile, qsl("ssl_tsl"), QString::number(Qt::Unchecked)).first);

        mudlet::self()->doAutoLogin(mAutoLoginSecureCatalogProfile, true);
        Host* pHost = HostManager::self()->getHost(mAutoLoginSecureCatalogProfile);
        QVERIFY2(pHost, "the profile was not opened");
        QVERIFY2(!pHost->mSslTsl, "the catalog's TLS default replaced the Secure choice saved for the profile");
        QCOMPARE(pHost->getUrl(), savedUrl);
        QCOMPARE(pHost->getPort(), savedPort);
    }

    // What a game's first load sets up for it is still chosen for the game
    void test_aSavedAddressStillGetsTheGamesFirstLoadSetup()
    {
        const auto game = TGameDetails::findGame(mAutoLoginIreCatalogProfile);
        QVERIFY2(game != TGameDetails::scmDefaultGames.end() && (*game).hostUrl == qsl("lusternia.com"), "The game is not an IRE one, so this proves nothing");
        QVERIFY(MudletApp::writeProfileData(mAutoLoginIreCatalogProfile, qsl("url"), qsl("localhost")).first);

        mudlet::self()->doAutoLogin(mAutoLoginIreCatalogProfile, true);
        Host* pHost = HostManager::self()->getHost(mAutoLoginIreCatalogProfile);
        QVERIFY2(pHost, "the profile was not opened");
        QCOMPARE(pHost->getUrl(), qsl("localhost"));
        QVERIFY2(pHost->mUSE_IRE_DRIVER_BUGFIX, "the IRE workaround was chosen for the saved address instead of for the game");
        QVERIFY2(pHost->mInstalledPackages.contains(qsl("mudlet-mapper")), qPrintable(qsl("the game's mapper was not installed, only: %1").arg(pHost->mInstalledPackages.join(qsl(", ")))));
        QVERIFY2(!pHost->mInstalledPackages.contains(qsl("generic_mapper")), "the generic mapper was chosen for the saved address instead of the game's own");
    }

    void test_openingAnUntouchedCatalogGameUsesTheCatalogsAddress()
    {
        const auto game = TGameDetails::findGame(mCatalogProfile);
        QVERIFY(game != TGameDetails::scmDefaultGames.end());
        QVERIFY2(!savedAtAll(mCatalogProfile, qsl("url")) && !savedAtAll(mCatalogProfile, qsl("port")), "The game's folder holds its address, so this proves nothing");

        mudlet::self()->doAutoLogin(mCatalogProfile, true);
        Host* pHost = HostManager::self()->getHost(mCatalogProfile);
        QVERIFY2(pHost, "the profile was not opened");
        QCOMPARE(pHost->getUrl(), (*game).hostUrl);
        QCOMPARE(pHost->getPort(), (*game).port);
    }
};

MUDLET_GROUPED_TEST_MAIN(ConnectionDialogOfflineProfileTest)
#include "ConnectionDialogOfflineProfileTest.moc"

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

#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TLuaInterpreter.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "dlgPackageManager.h"
#include "dlgSystemMessageArea.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// The Package Manager removes every package the user selected in one go, and
// an uninstall can be refused for two quite different reasons: a profile save
// is running, or the package is not installed any more. Only the first is
// something the user can wait out. The second one happens within this very
// loop - a package's sysUninstall handler is free to take a sibling away, and
// the rows were drawn before any of that.
//
// A spec cannot reach this: the dialog is C++ only, with no Lua way to open it
// or to run its removal.
class PackageManagerRemovalTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = "Test-PackageManagerRemoval";
    QString mpPort;
    const QString mpLocalhost = "localhost";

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
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mpLocalhost, 0);
        mpPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mpHostname);
    }

    void cleanup()
    {
        if (auto* self = mudlet::self()) {
            if (auto* host = self->getActiveHost()) {
                QTest::qWait(50ms);
                host->waitForProfileSave();
            }
        }
        delete mpServer;
        mpServer = nullptr;
        delete mudlet::self();
        deleteProfileDirectory(mpHostname);
    }

    // The one a sibling's sysUninstall handler took away first. It is gone,
    // which is what the user asked for, so telling them to wait for a save that
    // is not running sends them back to a dialog that will say the same thing
    // for as long as they keep trying.
    void test_aPackageAHandlerRemovedIsNotBlamedOnAProfileSave()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");

        host->mInstalledPackages << qsl("removal-a") << qsl("removal-b");
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(qsl("function pkgRemovalSibling(_, name)\n"
                                                                        "  if name == 'removal-a' then uninstallPackage('removal-b') end\n"
                                                                        "end\n"
                                                                        "registerAnonymousEventHandler('sysUninstall', 'pkgRemovalSibling')\n")),
                 "The sysUninstall handler could not be registered");

        auto* manager = new dlgPackageManager(nullptr, host);
        QStringList removed;
        const QString msg = manager->removePackages(QStringList({qsl("removal-a"), qsl("removal-b")}), &removed);
        delete manager;

        QVERIFY2(!host->mInstalledPackages.contains(qsl("removal-a")), "SETUP: the package the user named was not removed at all");
        QVERIFY2(!host->mInstalledPackages.contains(qsl("removal-b")), "SETUP: the handler never took the sibling away, so nothing was refused");
        QVERIFY2(!host->currentlySavingProfile(), "SETUP: a profile save really was running, so the save wording would be right");
        QVERIFY2(!msg.isEmpty(), "SETUP: the second removal was not refused, so there is no wording to check");

        QVERIFY2(!msg.contains(qsl("being saved")), qPrintable(qsl("A package a handler had already removed was blamed on a profile save: %1").arg(msg)));
        QVERIFY2(msg.contains(qsl("no longer installed")) && msg.contains(qsl("removal-b")), qPrintable(qsl("The package that had gone was not named as such: %1").arg(msg)));
        // The notice names these, and must not also claim the one the box says there was nothing to remove of
        QCOMPARE(removed, QStringList{qsl("removal-a")});
    }

    // The other half of the same wording: a save really running is still the
    // thing to say, and it names every package it turned away.
    void test_aRemovalRefusedByASaveStillSaysSo()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");

        host->mInstalledPackages << qsl("removal-c") << qsl("removal-d");
        host->saveProfile();
        QVERIFY2(host->currentlySavingProfile(), "SETUP: the save had already finished, so nothing would be refused for it");

        auto* manager = new dlgPackageManager(nullptr, host);
        const QString msg = manager->removePackages(QStringList({qsl("removal-c"), qsl("removal-d")}));
        delete manager;

        QVERIFY2(msg.contains(qsl("being saved")), qPrintable(qsl("A removal refused by a running save did not say so: %1").arg(msg)));
        QVERIFY2(msg.contains(qsl("removal-c")) && msg.contains(qsl("removal-d")), qPrintable(qsl("Not every package the save turned away was named: %1").arg(msg)));
        QVERIFY2(!msg.contains(qsl("no longer installed")), qPrintable(qsl("A package still installed was reported as gone: %1").arg(msg)));

        host->waitForProfileSave();
    }

    // An import asked for while the profile is saving still says why it failed,
    // not just in the console behind this window once the save is over
    void test_aFailedImportDuringASaveSaysWhy()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");

        auto* manager = new dlgPackageManager(nullptr, host);
        host->saveProfile();
        QVERIFY2(host->currentlySavingProfile(), "SETUP: the save had already finished, so the import would not have been put off");
        const QString msg = manager->installPackageFiles(QStringList({qsl("%1/no-such-package.xml").arg(mConfigDir.path())}));
        host->waitForProfileSave();
        delete manager;

        QVERIFY2(msg.contains(qsl("could not open file")), qPrintable(qsl("The notice did not say why the file was refused: %1").arg(msg)));
    }

    // The reason a file was refused otherwise goes only to the main console, behind the dialog
    void test_aFailedImportSaysWhy()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");

        auto* manager = new dlgPackageManager(nullptr, host);
        const QString msg = manager->installPackageFiles(QStringList({qsl("%1/no<such>package.xml").arg(mConfigDir.path()), qsl("%1/also-missing.xml").arg(mConfigDir.path())}));
        delete manager;

        // One line per file, and the notice is rich text, so only <br> breaks a line
        // The reason repeats the path, so check the name where the line leads with it
        QVERIFY2(msg.contains(qsl("Failed to import also-missing.xml: ")), qPrintable(qsl("The second refused file was not named: %1").arg(msg)));
        QVERIFY2(msg.count(qsl("<br>")) == 1, qPrintable(qsl("The two refusals are not on lines of their own: %1").arg(msg)));

        QVERIFY2(msg.contains(qsl("Failed to import no&lt;such&gt;package.xml: ")), qPrintable(qsl("The refused file was not named, or not escaped for the rich-text notice: %1").arg(msg)));
        QVERIFY2(!msg.contains(qsl("<such>")), qPrintable(qsl("Part of the notice was not escaped for rich text: %1").arg(msg)));
        QVERIFY2(msg.contains(qsl("could not open file")), qPrintable(qsl("The notice did not say why the file was refused: %1").arg(msg)));
    }

    // A package taken away by a script leaves the listing with it: the dialog
    // hears Host::signal_packageListChanged itself, so no row stays behind to
    // offer a removal that can only be refused.
    void test_aPackageUninstalledElsewhereLeavesTheListing()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");

        host->mInstalledPackages << qsl("listing-a") << qsl("listing-b") << qsl("listing-c");
        auto* manager = new dlgPackageManager(nullptr, host);
        QCOMPARE(rowNames(manager).filter(qsl("listing-")), QStringList({qsl("listing-a"), qsl("listing-b"), qsl("listing-c")}));

        QVERIFY2(host->uninstallPackage(qsl("listing-b"), enums::PackageModuleType::Package), "The seeded package could not be uninstalled");
        QVERIFY2(!host->mInstalledPackages.contains(qsl("listing-b")), "The package was answered yes but is still listed by the profile");

        QCOMPARE(rowNames(manager).filter(qsl("listing-")), QStringList({qsl("listing-a"), qsl("listing-c")}));
        delete manager;
        host->waitForProfileSave();
    }

    // Removal takes effect at once, with no box to confirm it, so the window has to say what went
    // and, for a package from the online listing, where it can be had again
    void test_aRemovalSaysWhatWentAndWhereToGetItBack()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");

        QFile index(MudletApp::getMudletPath(enums::profileHomePath, mpHostname + QDir::separator() + qsl("mpkg.packages.json")));
        QVERIFY(index.open(QIODevice::WriteOnly));
        QVERIFY(index.write(R"({"packages": [{"mpackage": "removal-listed"}, {"mpackage": "removal-pair-a"}, {"mpackage": "removal-pair-b"}]})") > 0);
        index.close();

        host->mInstalledPackages << qsl("removal-listed") << qsl("removal-local<b>") << qsl("removal-pair-a") << qsl("removal-pair-b");
        auto* manager = new dlgPackageManager(nullptr, host);
        manager->show();
        auto* notice = manager->findChild<dlgSystemMessageArea*>(qsl("packagesNotice"));
        QVERIFY(notice);

        const auto removeRow = [manager](const QString& name) {
            const auto rows = manager->packageList->findItems(name, Qt::MatchExactly);
            if (rows.size() != 1) {
                return false;
            }
            manager->packageList->setCurrentItem(rows.constFirst(), QItemSelectionModel::ClearAndSelect);
            manager->pushButton_remove->click();
            return true;
        };

        QVERIFY2(removeRow(qsl("removal-listed")), "SETUP: the listed package is not in the Installed view");
        QVERIFY2(!host->mInstalledPackages.contains(qsl("removal-listed")), "SETUP: the package was not removed");
        QVERIFY2(notice->isVisible(), "a removal says nothing about what was removed");
        QVERIFY2(notice->notificationAreaIconLabelInformation->isVisibleTo(notice), "a removal that went as asked is shown as a warning");
        const QString listedMessage = notice->notificationAreaMessageBox->text();
        QVERIFY2(listedMessage.contains(qsl("Removed removal-listed.")), qPrintable(listedMessage));
        QVERIFY2(listedMessage.contains(qsl("href=\"explore\"")), qPrintable(qsl("a package from the online listing is not linked back to Explore: %1").arg(listedMessage)));

        emit notice->notificationAreaMessageBox->linkActivated(qsl("explore"));
        QVERIFY2(manager->pushButton_explore->isChecked(), "the link does not open Explore");
        QCOMPARE(manager->lineEdit_searchBar->text(), qsl("removal-listed"));
        QCOMPARE(rowNames(manager), QStringList{qsl("removal-listed")});
        QVERIFY2(manager->pushButton_installRepo->isEnabled(), "the package the link found is not chosen, so Install cannot act on it");
        QVERIFY2(!notice->isVisible(), "the notice stays after its link was followed");

        manager->pushButton_installed->click();
        QVERIFY2(removeRow(qsl("removal-local<b>")), "SETUP: the local package is not in the Installed view");
        const QString localMessage = notice->notificationAreaMessageBox->text();
        QVERIFY2(localMessage.contains(qsl("Removed removal-local&lt;b&gt;.")), qPrintable(qsl("the name was not given, or not escaped for the rich-text notice: %1").arg(localMessage)));
        QVERIFY2(!localMessage.contains(qsl("explore")), qPrintable(qsl("a package the online listing does not hold is sent to Explore: %1").arg(localMessage)));

        // Several at once: every one named, and the link has no single package to look for
        manager->packageList->clearSelection();
        for (const QString& name : {qsl("removal-pair-a"), qsl("removal-pair-b")}) {
            const auto rows = manager->packageList->findItems(name, Qt::MatchExactly);
            QCOMPARE(rows.size(), 1);
            rows.constFirst()->setSelected(true);
        }
        QCOMPARE(manager->packageList->selectedItems().size(), 2);
        manager->pushButton_remove->click();
        const QString pairMessage = notice->notificationAreaMessageBox->text();
        QVERIFY2(pairMessage.contains(qsl("removal-pair-a")) && pairMessage.contains(qsl("removal-pair-b")) && pairMessage.contains(qsl("href=\"explore\"")), qPrintable(pairMessage));
        QVERIFY2(!pairMessage.contains(qsl("removal-local")), qPrintable(qsl("the notice still carries an earlier removal: %1").arg(pairMessage)));
        emit notice->notificationAreaMessageBox->linkActivated(qsl("explore"));
        QVERIFY2(manager->pushButton_explore->isChecked(), "the link does not open Explore");
        QVERIFY2(manager->lineEdit_searchBar->text().isEmpty(), qPrintable(qsl("the link searched for '%1' after several packages went").arg(manager->lineEdit_searchBar->text())));

        delete manager;
        host->waitForProfileSave();
    }

private:
    QStringList rowNames(dlgPackageManager* manager) const
    {
        QStringList names;
        for (int row = 0; row < manager->packageList->count(); ++row) {
            names << manager->packageList->item(row)->text();
        }
        return names;
    }

    Host* startProfile()
    {
        auto host = TestProfile::create(mpHostname, mpLocalhost, mpPort);
        if (!host) {
            return nullptr;
        }
        QSignalSpy connected(&(host->mTelnet), &cTelnet::signal_connected);
        if (!connected.wait(2s)) {
            return nullptr;
        }
        return mudlet::self()->getActiveHost();
    }

    void deleteProfileDirectory(const QString& profileName) { TestProfile::removeProfileDirectory(profileName); }
};

#include "PackageManagerRemovalTest.moc"
MUDLET_GROUPED_TEST_MAIN(PackageManagerRemovalTest)

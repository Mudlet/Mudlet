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
 * Help > Play the Mudlet Tutorial opens the tutorial's profile, creating it
 * with the tutorial installed the first time, switching to it when it is
 * already open, and putting the tutorial back into a profile it was removed
 * from.
 *
 * Run with: ctest -R HelpMenuTutorialTest -V
 */

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "TDetachedWindow.h"
#include "TTabBar.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

#include "GroupedTest.h"

#include <QAction>
#include <QMenu>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace std::chrono_literals;

class HelpMenuTutorialTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    const QString mTutorial = qsl("Mudlet Tutorial");
    const QString mOtherProfile = qsl("HelpMenuTutorial-Other");

    QAction* tutorialAction() const
    {
        const auto actions = mudlet::self()->menuHelp->actions();
        for (QAction* action : actions) {
            if (action->objectName() == qsl("dactionTutorial")) {
                return action;
            }
        }
        return nullptr;
    }

    bool startTutorialFromTheMenu() const
    {
        QAction* action = tutorialAction();
        if (!action) {
            return false;
        }
        action->trigger();
        return true;
    }

    bool tutorialInstalled(Host* host) const { return host->mInstalledPackages.contains(mTutorial); }

    inline static int sFailedInstalls = 0;
    inline static QtMessageHandler sPreviousHandler = nullptr;

    static void countFailedInstalls(QtMsgType type, const QMessageLogContext& context, const QString& message)
    {
        if (message.contains(qsl("installPackage()")) && message.contains(qsl("failed"))) {
            ++sFailedInstalls;
        }
        sPreviousHandler(type, context, message);
    }

    static bool connectionDialogShowing() { return mudlet::self()->mpConnectionDialog && mudlet::self()->mpConnectionDialog->isVisible(); }

    // The dialog is put on screen from a queued call
    static bool showConnectionDialog()
    {
        mudlet::self()->slot_showConnectionDialog();
        return QTest::qWaitFor(connectionDialogShowing, 5s);
    }

    static QString newestSave(const QString& profile)
    {
        const QDir dir(MudletApp::getMudletPath(enums::profileXmlFilesPath, profile));
        const QStringList saves = dir.entryList(QStringList{qsl("*.xml")}, QDir::Files, QDir::Time);
        if (saves.isEmpty()) {
            return QString();
        }
        QFile file(dir.filePath(saves.first()));
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }

    void closeProfile(const QString& name)
    {
        QPointer<Host> host = HostManager::self()->getHost(name);
        QVERIFY(host);
        host->mFORCE_SAVE_ON_EXIT = true;
        QVERIFY(mudlet::self()->requestProfileClose(name));
        QTRY_VERIFY2_WITH_TIMEOUT(host.isNull(), "the profile never closed", 30s);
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
        // Read as an existing player, so the first-run UI tour stays out of the way
        MudletApp::getQSettings()->setValue(qsl("uiTourShown"), true);
        MudletApp::getQSettings()->sync();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
    }

    void cleanupTestCase()
    {
        delete mudlet::self();
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void test_theHelpMenuOffersTheTutorialAfterTheTour()
    {
        QAction* action = tutorialAction();
        QVERIFY2(action, "the Help menu has no tutorial entry");
        const auto actions = mudlet::self()->menuHelp->actions();
        QCOMPARE(actions.indexOf(action), actions.indexOf(mudlet::self()->dactionUiTour) + 1);
        QVERIFY(!action->text().isEmpty());
    }

    void test_aFirstStartCreatesTheTutorialProfileWithTheTutorialInstalled()
    {
        QVERIFY(!HostManager::self()->getHost(mTutorial));
        QVERIFY(!QDir(MudletApp::getMudletPath(enums::profileHomePath, mTutorial)).exists());
        QVERIFY(showConnectionDialog());

        QVERIFY2(startTutorialFromTheMenu(), "the Help menu has no tutorial entry");

        QVERIFY2(!connectionDialogShowing(), "the connection dialog was left over the tutorial");
        Host* host = HostManager::self()->getHost(mTutorial);
        QVERIFY2(host, "the tutorial profile was not opened");
        QVERIFY2(host->mainConsoleView(), "the tutorial profile was loaded but never given its console");
        QCOMPARE(host->getUrl(), qsl("localhost"));
        QVERIFY2(tutorialInstalled(host), qPrintable(host->mInstalledPackages.join(qsl(", "))));
        QCOMPARE(mudlet::self()->getActiveHost(), host);
    }

    void test_startingItAgainSwitchesToTheOpenProfile()
    {
        QVERIFY(mudlet::self()->openProfile(mOtherProfile, false));
        Host* other = HostManager::self()->getHost(mOtherProfile);
        QVERIFY(other);
        QVERIFY(mudlet::self()->setActiveProfileTab(mOtherProfile));
        QCOMPARE(mudlet::self()->getActiveHost(), other);
        Host* tutorial = HostManager::self()->getHost(mTutorial);
        QVERIFY(tutorial);
        const int hostsBefore = HostManager::self()->getHostCount();
        // installPackage() refuses one that is already installed with an error to the player, leaving the list as it was
        sFailedInstalls = 0;
        sPreviousHandler = qInstallMessageHandler(countFailedInstalls);

        QVERIFY2(startTutorialFromTheMenu(), "the Help menu has no tutorial entry");

        QCOMPARE(HostManager::self()->getHostCount(), hostsBefore);
        QCOMPARE(mudlet::self()->getActiveHost(), tutorial);
        QCOMPARE(tutorial->mInstalledPackages.count(mTutorial), 1);
        // An install asked for during a save runs, and reports, once the save is done
        QTRY_VERIFY_WITH_TIMEOUT(!tutorial->currentlySavingProfile(), 10s);
        QTest::qWait(100);
        qInstallMessageHandler(sPreviousHandler);
        QCOMPARE(sFailedInstalls, 0);
    }

    void test_startingItClosesTheConnectionDialogWhenTheProfileIsOpen()
    {
        QVERIFY(HostManager::self()->getHost(mTutorial));
        QVERIFY(showConnectionDialog());

        QVERIFY2(startTutorialFromTheMenu(), "the Help menu has no tutorial entry");

        QVERIFY2(!connectionDialogShowing(), "the connection dialog was left over the tutorial");
    }

    void test_startingItBringsBackATutorialInADetachedWindow()
    {
        Host* tutorial = HostManager::self()->getHost(mTutorial);
        QVERIFY(tutorial);
        const int tabIndex = mudlet::self()->mpTabBar->tabIndex(mTutorial);
        QVERIFY(tabIndex >= 0);
        mudlet::self()->slot_tabDetachRequested(tabIndex, QPoint(200, 200));
        QPointer<TDetachedWindow> detached = mudlet::self()->getDetachedWindows().value(mTutorial);
        QVERIFY2(detached, "the tutorial could not be detached");
        detached->showMinimized();
        QVERIFY(mudlet::self()->setActiveProfileTab(mOtherProfile));
        QCOMPARE(mudlet::self()->getActiveHost(), HostManager::self()->getHost(mOtherProfile));

        QVERIFY2(startTutorialFromTheMenu(), "the Help menu has no tutorial entry");

        QCOMPARE(mudlet::self()->getActiveHost(), tutorial);
        QVERIFY2(detached, "the detached window went away");
        QVERIFY2(!detached->isMinimized(), "the detached tutorial window was left minimized");
        QCOMPARE(mudlet::self()->getDetachedWindows().value(mTutorial), detached);

        // The detached window has a Help menu of its own
        QVERIFY(mudlet::self()->setActiveProfileTab(mOtherProfile));
        auto detachedEntry = detached->findChild<QAction*>(qsl("helpMenuTutorial"));
        QVERIFY2(detachedEntry, "the detached window's Help menu has no tutorial entry");
        detachedEntry->trigger();
        QCOMPARE(mudlet::self()->getActiveHost(), tutorial);

        mudlet::self()->slot_reattachAllDetachedWindows();
        QTRY_VERIFY_WITH_TIMEOUT(mudlet::self()->getDetachedWindows().isEmpty(), 5s);
    }

    void test_startingItPutsBackATutorialRemovedFromTheOpenProfile()
    {
        Host* host = HostManager::self()->getHost(mTutorial);
        QVERIFY(host);
        QVERIFY(host->uninstallPackage(mTutorial, enums::PackageModuleType::Package, true));
        QVERIFY(!tutorialInstalled(host));

        QVERIFY2(startTutorialFromTheMenu(), "the Help menu has no tutorial entry");

        QVERIFY2(tutorialInstalled(host), "the tutorial was not put back");
    }

    void test_startingItPutsBackATutorialRemovedFromAClosedProfile()
    {
        Host* host = HostManager::self()->getHost(mTutorial);
        QVERIFY(host);
        QVERIFY(host->uninstallPackage(mTutorial, enums::PackageModuleType::Package, true));
        closeProfile(mTutorial);
        const QString save = newestSave(mTutorial);
        QVERIFY2(save.contains(qsl("<mInstalledPackages>")), "the profile was not saved on close");
        QVERIFY2(!save.contains(qsl("<string>%1</string>").arg(mTutorial)), "the save still lists the tutorial, so reopening it proves nothing");

        QVERIFY2(startTutorialFromTheMenu(), "the Help menu has no tutorial entry");

        host = HostManager::self()->getHost(mTutorial);
        QVERIFY2(host, "the saved tutorial profile was not opened");
        QVERIFY2(tutorialInstalled(host), "the tutorial was not put back into the saved profile");
    }
};

#include "HelpMenuTutorialTest.moc"
MUDLET_GROUPED_TEST_MAIN(HelpMenuTutorialTest)

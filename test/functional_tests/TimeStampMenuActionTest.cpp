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
 * Options > Timestamps has to show whether the active profile's main console is
 * showing time stamps, whichever way that was switched and whichever profile is
 * in front.
 *
 * Run with: ctest -R TimeStampMenuActionTest -V
 */

#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <memory>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "ProfileTestHelper.h"
#include "TDetachedWindow.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "mudlet.h"

#include "GroupedTest.h"

class TimeStampMenuActionTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    QPointer<Host> mpFirstHost;
    QPointer<Host> mpSecondHost;
    QString mPort;
    const QString mLocalhost = qsl("localhost");
    const QString mFirstHostname = qsl("TimeStampMenuAction-First");
    const QString mSecondHostname = qsl("TimeStampMenuAction-Second");

    static bool portableMarkerPresent()
    {
        return QFileInfo::exists(qsl("%1/portable.txt").arg(QCoreApplication::applicationDirPath())) || QFileInfo::exists(qsl("%1/.config/mudlet/portable.txt").arg(QDir::homePath()));
    }

    static QAction* menuAction() { return mudlet::self()->dactionToggleTimeStamp; }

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

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        mpFirstHost = startProfile(mFirstHostname);
        QVERIFY(mpFirstHost);
        mpSecondHost = startProfile(mSecondHostname);
        QVERIFY(mpSecondHost);
    }

    void cleanupTestCase()
    {
        delete mpServer;
        mpServer = nullptr;
        if (mudlet::self()) {
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        QVERIFY(mpFirstHost && mpSecondHost);
        mpFirstHost->setWindowTimeStamps(qsl("main"), false);
        mpSecondHost->setWindowTimeStamps(qsl("main"), false);
        mudlet::self()->activateProfile(mpFirstHost);
        QCOMPARE(mudlet::self()->getActiveHost(), mpFirstHost.data());
    }

    void test_theMenuItemIsCheckable() { QVERIFY2(menuAction()->isCheckable(), "Options > Timestamps cannot show whether time stamps are on"); }

    void test_theMenuItemFollowsEachProfileAcrossSwitches()
    {
        menuAction()->trigger();
        QVERIFY2(mpFirstHost->mainConsoleView()->showTimeStamps(), "the menu item did not switch the first profile's time stamps on");
        QVERIFY2(menuAction()->isChecked(), "time stamps are on but the menu item is not ticked");

        mudlet::self()->activateProfile(mpSecondHost);
        QVERIFY2(!menuAction()->isChecked(), "the second profile shows no time stamps but the menu item stayed ticked from the first");

        menuAction()->trigger();
        QVERIFY(mpSecondHost->mainConsoleView()->showTimeStamps());
        QVERIFY(menuAction()->isChecked());
        menuAction()->trigger();
        QVERIFY(!mpSecondHost->mainConsoleView()->showTimeStamps());
        QVERIFY2(!menuAction()->isChecked(), "switching time stamps back off left the menu item ticked");

        mudlet::self()->activateProfile(mpFirstHost);
        QVERIFY2(menuAction()->isChecked(), "coming back to the first profile, whose time stamps are on, left the menu item unticked");
    }

    void test_theMenuItemFollowsTheConsoleButtonAndScripts()
    {
        mpFirstHost->mainConsoleView()->timeStampButton->click();
        QVERIFY(mpFirstHost->mainConsoleView()->showTimeStamps());
        QVERIFY2(menuAction()->isChecked(), "the console's own time stamp button left the menu item unticked");

        mpFirstHost->setWindowTimeStamps(qsl("main"), false);
        QVERIFY2(!menuAction()->isChecked(), "a script switching time stamps off left the menu item ticked");
    }

    void test_aProfileInTheBackgroundDoesNotMoveTheMenuItem()
    {
        mpSecondHost->setWindowTimeStamps(qsl("main"), true);
        QVERIFY2(!menuAction()->isChecked(), "a profile not in front ticked the menu item for the one that is");
    }

    void test_aDetachedWindowTicksItsOwnItemAndLeavesTheMainOneAlone()
    {
        mudlet::self()->slot_tabDetachRequested(1, QPoint(200, 200));
        QPointer<TDetachedWindow> pWindow = mudlet::self()->getDetachedWindows().value(mSecondHostname);
        QVERIFY2(pWindow, "detaching tab 1 produced no window for the second profile");
        auto reattach = qScopeGuard([this]() {
            if (mudlet::self()->getDetachedWindows().contains(mSecondHostname)) {
                mudlet::self()->slot_tabReattachRequested(mSecondHostname);
            }
        });
        mudlet::self()->activateProfile(mpFirstHost);
        QCOMPARE(mudlet::self()->getActiveHost(), mpFirstHost.data());

        QAction* pDetachedItem = pWindow->findChild<QAction*>(qsl("menuToggleTimeStamps"));
        QVERIFY(pDetachedItem);
        QVERIFY2(pDetachedItem->isCheckable(), "the detached window's Timestamps item cannot show whether time stamps are on");

        pDetachedItem->trigger();
        QVERIFY(mpSecondHost->mainConsoleView()->showTimeStamps());
        QVERIFY2(pDetachedItem->isChecked(), "the detached profile's time stamps are on but its item is not ticked");
        QVERIFY2(!menuAction()->isChecked(), "the detached window's item ticked the main window's one for a profile showing no time stamps");
    }

private:
    Host* startProfile(const QString& hostname)
    {
        Host* pHost = TestProfile::create(hostname, mLocalhost, mPort);
        if (!pHost || !TestProfile::waitForConnection(pHost)) {
            return nullptr;
        }
        return pHost;
    }
};

#include "TimeStampMenuActionTest.moc"
MUDLET_GROUPED_TEST_MAIN(TimeStampMenuActionTest)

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
 * TestProfile::create() hands back the profile it made, even when another
 * profile is activated while it loads - as the queued activateProfile() a click
 * on a console posts can do. See issue #13097.
 *
 * Run with: ctest -R TestProfileCreateHostTest -V
 */

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TelnetServerStub.h"
#include "mudlet.h"

#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "GroupedTest.h"

class TestProfileCreateHostTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    QString mPort;
    const QString mLocalhost = qsl("127.0.0.1");
    const QString mFirstProfile = qsl("CreateHost-First");
    const QString mSecondProfile = qsl("CreateHost-Second");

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
        QVERIFY2(mpServer->serverPort() != 0, "the telnet stub did not start listening");
        mPort = QString::number(mpServer->serverPort());

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
    }

    void cleanupTestCase()
    {
        delete mpServer;
        mpServer = nullptr;
        delete mudlet::self();
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void test_createReturnsItsOwnProfileWhenAnotherIsActivatedDuringTheLoad()
    {
        Host* first = TestProfile::create(mFirstProfile, mLocalhost, mPort);
        QVERIFY2(first, "Could not create the first profile");
        QVERIFY2(TestProfile::waitForConnection(first), "Could not connect the first profile to the stub server");

        const auto connection = connect(mudlet::self(), &mudlet::signal_profileLoaded, this, [first]() {
            mudlet::self()->activateProfile(first);
        });
        Host* second = TestProfile::create(mSecondProfile, mLocalhost, mPort);
        disconnect(connection);

        QVERIFY2(second, "Could not create the second profile");
        QVERIFY2(mudlet::self()->getActiveHost() == first, "SETUP: the first profile was not activated during the load, so nothing tells the two apart");
        QCOMPARE(second, HostManager::self()->getHost(mSecondProfile));
    }
};

#include "TestProfileCreateHostTest.moc"
MUDLET_GROUPED_TEST_MAIN(TestProfileCreateHostTest)

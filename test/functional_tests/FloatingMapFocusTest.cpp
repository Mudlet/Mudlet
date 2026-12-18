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
 * A floating map is a window of its own, and showing one must not take the
 * keys from the command line (#7458). The offscreen platform these tests run
 * on activates every window it shows, so this checks the hint the macOS,
 * Windows and X11 platforms read instead: WA_ShowWithoutActivating, which Qt
 * hands each native window as its _q_showWithoutActivating property. Lua
 * cannot see either, so this cannot be a busted spec.
 *
 * Run with: ctest -R FloatingMapFocusTest -V
 */

#include <QDir>
#include <QDockWidget>
#include <QTemporaryDir>
#include <QWindow>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "mudlet.h"

#include "GroupedTest.h"

class FloatingMapFocusTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("FloatingMapFocus-Test");
    const QString mLocalhost = qsl("localhost");

    void deleteProfileDirectory() const
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, mProfileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

    QString runLua(const QString& code) const
    {
        lua_State* L = mpHost->getLuaInterpreter()->getLuaGlobalState();
        if (luaL_dostring(L, code.toUtf8().constData()) == 0) {
            return QString();
        }
        const QString error = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        return error;
    }

    QDockWidget* mapDock() const { return mpHost->mainConsoleView()->mpDockableMapWidget.data(); }

    // Floating gives the dock a new native window, so the hint is looked for on the one it has now
    static bool floatsWithoutActivating(QDockWidget* pDock)
    {
        if (!pDock || !pDock->isFloating() || !QTest::qWaitForWindowExposed(pDock)) {
            return false;
        }
        const QWindow* pWindow = pDock->windowHandle();
        return pWindow && pWindow->property("_q_showWithoutActivating").toBool();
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

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        mudlet::self()->mSkipDefaultPackageInstall = true;
        deleteProfileDirectory();

        mpHost = TestProfile::create(mProfileName, mLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY(mpHost);
        QVERIFY2(TestProfile::waitForConnection(mpHost), "could not connect to the telnet stub");
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        if (mudlet::self()) {
            deleteProfileDirectory();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void test_openMapWidgetFloatingDoesNotActivate()
    {
        QVERIFY(!mapDock());
        QCOMPARE(runLua(qsl("openMapWidget('floating')")), QString());
        QVERIFY(floatsWithoutActivating(mapDock()));
    }

    void test_reopeningAFloatingMapDoesNotActivate()
    {
        QCOMPARE(runLua(qsl("openMapWidget('floating')")), QString());
        QCOMPARE(runLua(qsl("closeMapWidget()")), QString());
        QCOMPARE(runLua(qsl("openMapWidget()")), QString());
        QVERIFY(floatsWithoutActivating(mapDock()));
    }

    void test_showMapOnAFloatingMapDoesNotActivate()
    {
        QCOMPARE(runLua(qsl("openMapWidget('floating')")), QString());
        mpHost->showHideOrCreateMapper(true);
        QVERIFY(!mpHost->mapperShown());
        mpHost->showHideOrCreateMapper(true);
        QVERIFY(mpHost->mapperShown());
        QVERIFY(floatsWithoutActivating(mapDock()));
    }

    // The toolbar's Map button makes a map dock of its own, apart from the one openMapWidget() shows
    void test_theMapButtonsFloatingMapDoesNotActivate()
    {
        mudlet::self()->slot_showMapperDialog();
        auto* pDock = mudlet::self()->findChild<QDockWidget*>(qsl("dockMap_%1_main").arg(mProfileName));
        QVERIFY(pDock && pDock->isVisible() && pDock != mapDock());
        pDock->setFloating(true);
        QVERIFY(floatsWithoutActivating(pDock));

        mudlet::self()->slot_showMapperDialog();
        QVERIFY(!pDock->isVisible());
        mudlet::self()->slot_showMapperDialog();
        QVERIFY(floatsWithoutActivating(pDock));
    }
};

#include "FloatingMapFocusTest.moc"
MUDLET_GROUPED_TEST_MAIN(FloatingMapFocusTest)

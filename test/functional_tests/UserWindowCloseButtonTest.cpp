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
 * Closing a floating user window from its title bar must not leave Qt thinking
 * the window is still being dragged. The press on the close button reaches Qt as
 * the start of a title bar drag, which no script can produce.
 *
 * Run with: ctest -R UserWindowCloseButtonTest -V
 */

#include <QDockWidget>
#include <QRubberBand>
#include <QSignalSpy>
#include <QtTest/QtTest>
#include <chrono>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "TDockWidget.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

extern "C" {
#if defined(INCLUDE_VERSIONED_LUA_HEADERS)
#include <lua5.1/lauxlib.h>
#include <lua5.1/lua.h>
#else
#include <lauxlib.h>
#include <lua.h>
#endif
}

#include "GroupedTest.h"

using namespace std::chrono_literals;

class UserWindowCloseButtonTest : public QObject
{
    Q_OBJECT

private:
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("UserWindowCloseButton-Test-Host");
    QString mPort;
    const QString mLocalhost = qsl("localhost");
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdgConfigHome;

    // Returns the Lua error, or a null QString when the chunk ran
    QString runLua(const QString& code) const
    {
        lua_State* L = mpHost->getLuaInterpreter()->getLuaGlobalState();
        if (luaL_dostring(L, code.toUtf8().constData()) == 0) {
            return QString();
        }
        const char* message = lua_tostring(L, -1);
        const QString error = message ? QString::fromUtf8(message) : qsl("(a Lua error that is not a string)");
        lua_pop(L, 1);
        return error;
    }

    QDockWidget* userWindow(const QString& name) const { return mpHost->mainConsoleView()->dockWidget(name); }

    // Returns where in the window the press landed
    static QPoint clickCloseButton(QDockWidget* pDock)
    {
        const QRect geometry = pDock->geometry();
        const QPoint closeButton(geometry.right() - 5, geometry.top() - 1);
        const QPoint pressedAt = pDock->mapFromGlobal(closeButton);
        QMouseEvent press(QEvent::NonClientAreaMouseButtonPress, pressedAt, closeButton, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(pDock, &press);
        pDock->close();
        return pressedAt;
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - cannot redirect the config dir for this test");
        }
        QVERIFY(mConfigDir.isValid());
        // setupConfig() only adopts $XDG_CONFIG_HOME once the profiles
        // directory under it is there to be adopted
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdgConfigHome = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        QVERIFY2(mpServer->serverPort() != 0, "the telnet stub did not start listening");
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        // a settings file that already holds something is how mudletUsedBefore()
        // recognises an existing player, which keeps the first-run tour and the
        // starter UI package away from this profile
        MudletApp::getQSettings()->setValue(qsl("uiTourShown"), true);
        MudletApp::getQSettings()->sync();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        const QString path = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
        QDir(path).removeRecursively();

        QTimer::singleShot(0ms, qApp, [this]() {
            mudlet::self()->startAutoLogin({});
            QTest::qWait(100ms);
            QTest::mouseClick(mudlet::self()->mpConnectionDialog->new_profile_button, Qt::LeftButton);
            QTest::qWait(100ms);
            QTest::keyClicks(QApplication::focusWidget(), mHostname);
            QTest::qWait(100ms);
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
            QTest::qWait(100ms);
            QTest::keyClicks(QApplication::focusWidget(), mLocalhost);
            QTest::qWait(100ms);
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
            QTest::qWait(100ms);
            QTest::keyClicks(QApplication::focusWidget(), mPort);
            QTest::qWait(100ms);
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        });

        QSignalSpy spy(mudlet::self(), &mudlet::signal_profileLoaded);
        if (!spy.wait(1s)) {
            QFAIL("Profile took too long to load.");
        }
        mpHost = mudlet::self()->getActiveHost();
        if (!mpHost) {
            QFAIL("No active host available for the test.");
        }
    }

    void cleanupTestCase()
    {
        delete mpServer;
        mpServer = nullptr;
        mpHost = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            const QString path = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
            QDir(path).removeRecursively();
            delete mudlet::self();
        }
        if (mSavedXdgConfigHome.isEmpty()) {
            qunsetenv("XDG_CONFIG_HOME");
        } else {
            qputenv("XDG_CONFIG_HOME", mSavedXdgConfigHome);
        }
    }

    void test_movingAWindowClosedFromItsTitleBarDoesNotDockIt()
    {
        QVERIFY(runLua(qsl("openUserWindow('closed', false, true, 'f')")).isNull());
        QDockWidget* pDock = userWindow(qsl("closed"));
        QVERIFY(pDock && pDock->isFloating() && pDock->isVisible());
        QVERIFY2(pDock->frameGeometry().top() < pDock->geometry().top(), "the window has no title bar to press");

        const QPoint pressedAt = clickCloseButton(pDock);
        QVERIFY(!pDock->isVisible());

        // wide enough that Qt has room to dock the window
        mudlet::self()->resize(1400, 900);
        QVERIFY(runLua(qsl("showWindow('closed')")).isNull());
        QVERIFY(pDock->isVisible());
        // Qt looks for a place to dock under the point that was pressed, not under the window's corner
        const QRect mainWindow = mudlet::self()->geometry();
        const QPoint target = QPoint(mainWindow.left() + 10, mainWindow.center().y()) - pressedAt;
        QVERIFY(runLua(qsl("moveWindow('closed', %1, %2)").arg(target.x()).arg(target.y())).isNull());
        auto pDockingGuide = mudlet::self()->findChild<QRubberBand*>(qsl("qt_rubberband"));
        QVERIFY2(!pDockingGuide || !pDockingGuide->isVisible(), "a window nobody is dragging is offered a place to dock");

        // With the drag left open this frees the window's layout item twice, which crashes or has AddressSanitizer report it
        QVERIFY(mudlet::self()->saveWindowLayout());
        QVERIFY(mudlet::self()->loadWindowLayout());
        QVERIFY(runLua(qsl("assert(deleteMiniConsole('closed'))")).isNull());
    }

    void test_aWindowClosedFromItsTitleBarReopensWhereItWas()
    {
        QVERIFY(runLua(qsl("openUserWindow('kept', false, true, 'f')")).isNull());
        QDockWidget* pDock = userWindow(qsl("kept"));
        QVERIFY(pDock && pDock->isFloating());
        QVERIFY(runLua(qsl("resizeWindow('kept', 310, 220) moveWindow('kept', 140, 160)")).isNull());
        const QRect before = pDock->geometry();

        pDock->close();
        QVERIFY(!pDock->isVisible());
        QVERIFY(pDock->isFloating());
        QVERIFY(runLua(qsl("showWindow('kept')")).isNull());
        QCOMPARE(pDock->geometry(), before);
    }
};

#include "UserWindowCloseButtonTest.moc"
MUDLET_GROUPED_TEST_MAIN(UserWindowCloseButtonTest)

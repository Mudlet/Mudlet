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

#include <QFileInfo>
#include <QtTest/QtTest>

#include <chrono>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "TAppFrontend.h"
#include "HostDialogs.h"
#include "MudletInstanceCoordinator.h"
#include "TCommandLine.h"
#include "TConsoleFrontend.h"
#include "TMainConsole.h"
#include "T2DMap.h"
#include "TMap.h"
#include "TRoomDB.h"
#include "HostManager.h"
#include "TTabBar.h"
#include "TTrigger.h"
#include "TriggerUnit.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "dlgMapper.h"
#include "dlgNotepad.h"
#include "dlgProfilePreferences.h"
#include "dlgTriggerEditor.h"
#include "mudlet.h"
#include "utils.h"

#include "edbee/models/texteditorconfig.h"
#include "edbee/texteditorwidget.h"

#include <QApplication>
#include <QDialog>
#include <QDockWidget>
#include <QFontMetrics>
#include <QLabel>
#include <QMenuBar>
#include <QToolBar>
#include <QTemporaryDir>

#include <zip.h>

#if defined(Q_OS_LINUX)
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/sockios.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#endif

extern "C" {
#if defined(INCLUDE_VERSIONED_LUA_HEADERS)
#include <lua5.1/lua.h>
#else
#include <lua.h>
#endif
}

#include "GroupedTest.h"

using namespace std::chrono_literals;

// The unpacking dialog is parentless, so only an application-wide filter sees it shown.
class UnpackingDialogShowCounter : public QObject
{
public:
    int mShown = 0;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Show && watched->objectName() == QLatin1String("package_manager_unpack")) {
            ++mShown;
        }
        return false;
    }
};

// Exercises the widget-free seams introduced when Host was de-widgeted: the
// dockable map widget is now created and owned by the profile's main console
// (TMainConsole), and the mapping-script reminder and package-unpacking dialogs
// are shown by the frontend in response to Host signals carrying already
// translated strings. These tests verify that ownership moved and that the
// signals drive the frontend widgets as expected.
class HostWidgetDecouplingTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mHostname = "Test-Host-Widget-Decoupling";
    const QString mSecondHostname = "Test-Host-Widget-Decoupling-Second";
    const QString mLocalhost = "localhost";
    QString mPort;
    const QString mFirstAreaName = qsl("AAArea");
    const QString mPlayerAreaName = qsl("QAArea");

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own. Sharing the developer's
        // ~/.config/mudlet means sharing a profile list, so a second copy of
        // this test running at the same time is told the name it types is
        // already in use and never gets an enabled Connect button. Since #9712
        // the opt-in that makes setupConfig() adopt a directory is
        // $XDG_CONFIG_HOME/mudlet/profiles, not the mudlet directory alone.
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        // Bind an ephemeral OS-assigned port so parallel test runs (e.g. across
        // git worktrees) do not collide on a shared fixed port.
        mpServer->start(mLocalhost, 0);
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mHostname);
        deleteProfileDirectory(mSecondHostname);
    }

    // The dockable map widget used to be a QDockWidget member of Host; it now
    // lives on (and is owned by) the profile's TMainConsole. Creating the mapper
    // must populate that console-owned pointer.
    void test_dockableMapperOwnedByConsole()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        QVERIFY2(!host->mainConsoleView()->mpDockableMapWidget, "A fresh profile must not have a dockable map widget yet.");

        host->showHideOrCreateMapper(true);

        QVERIFY2(host->mainConsoleView()->mpDockableMapWidget, "Creating the mapper must give the console a dockable map widget it owns.");
        QCOMPARE(host->mainConsoleView()->mpDockableMapWidget->objectName(), qsl("dockMap_%1").arg(host->getName()));
    }

    // setMapperTitle is still a Host-facing (Lua) call, but it now drives the
    // console-owned dock: it must fail when there is no dock and set the window
    // title on the console's dock once one exists.
    void test_setMapperTitleDrivesConsoleDock()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        auto [okWithoutDock, messageWithoutDock] = host->setMapperTitle(qsl("anything"));
        QVERIFY2(!okWithoutDock, "setMapperTitle must fail when there is no dockable map widget.");

        host->showHideOrCreateMapper(true);
        QVERIFY2(host->mainConsoleView()->mpDockableMapWidget, "The mapper dock was not created.");

        auto [okWithDock, messageWithDock] = host->setMapperTitle(qsl("Custom map title"));
        QVERIFY2(okWithDock, qPrintable(messageWithDock));
        QCOMPARE(host->mainConsoleView()->mpDockableMapWidget->windowTitle(), qsl("Custom map title"));
    }

    // closeMapWidget tells three states apart and Lua reads the difference from
    // the message, so a dock that was never made must not report as one that has
    // already been put away.
    void test_closeMapWidgetTellsNeverMadeFromAlreadyClosed()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        auto [neverMade, neverMadeMessage] = host->closeMapWidget();
        QVERIFY2(!neverMade, "closeMapWidget must fail on a profile that never made a map widget.");
        QCOMPARE(neverMadeMessage, qsl("no map widget found to close"));

        host->showHideOrCreateMapper(true);
        QVERIFY2(host->mainConsoleView()->mpDockableMapWidget, "The mapper dock was not created.");

        auto [closed, closedMessage] = host->closeMapWidget();
        QVERIFY2(closed, qPrintable(closedMessage));

        auto [alreadyClosed, alreadyClosedMessage] = host->closeMapWidget();
        QVERIFY2(!alreadyClosed, "Closing an already closed map widget must fail.");
        QCOMPARE(alreadyClosedMessage, qsl("map widget already closed"));
    }

    // The appearance switch used to walk into every profile's console, mapper
    // and sub-consoles from the host manager; the profile does that walk
    // itself now. Driven from the entry point that changed, with all three
    // limbs painted an unmistakably wrong colour first, so a limb that stops
    // being reached goes red on its own rather than riding on another's work.
    void test_appearanceChangeRepaintsConsoleMapperAndSubConsoles()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        host->showHideOrCreateMapper(true);
        auto mapper = host->mpMap->mapper();
        QVERIFY2(mapper, "The mapper was not created.");

        const QString miniName = qsl("colourRefreshMini");
        auto [miniMade, miniMessage] = host->createMiniConsole(QString(), miniName, 0, 0, 100, 100);
        QVERIFY2(miniMade, qPrintable(miniMessage));
        auto mini = host->mainConsoleView()->subConsoleWidget(miniName);
        QVERIFY2(mini, "The mini console was not created.");

        auto commandLine = host->mainConsoleView()->mpCommandLine;
        QVERIFY2(commandLine, "The main console has no command line.");

        const QColor wrongColour(1, 2, 3);
        // Whether the mapper's Window role ends up on the application colour or
        // inherited from its parent depends on the platform theme's resolve
        // mask, so record what it settles on rather than predicting it.
        const QColor settledMapperColour = mapper->palette().color(QPalette::Window);
        QVERIFY2(settledMapperColour != wrongColour, "The sabotage colour must differ from the mapper's own, or the test proves nothing.");
        QVERIFY2(host->mCommandLineBgColor != wrongColour, "The sabotage colour must differ from the command line background.");

        const auto paint = [](QWidget* widget, QPalette::ColorRole role, const QColor& colour) {
            QPalette palette = widget->palette();
            palette.setColor(role, colour);
            widget->setPalette(palette);
        };

        paint(mapper, QPalette::Window, wrongColour);
        paint(commandLine, QPalette::Base, wrongColour);
        paint(mini->mpMainFrame, QPalette::Window, wrongColour);
        QCOMPARE(mapper->palette().color(QPalette::Window), wrongColour);
        QCOMPARE(commandLine->palette().color(QPalette::Base), wrongColour);
        QCOMPARE(mini->mpMainFrame->palette().color(QPalette::Window), wrongColour);

        HostManager::self()->changeAllHostColour(host);

        QCOMPARE(mapper->palette().color(QPalette::Window), settledMapperColour);
        QCOMPARE(commandLine->palette().color(QPalette::Base), host->mCommandLineBgColor);
        QCOMPARE(mini->mpMainFrame->palette().color(QPalette::Window), QColor(0, 0, 0, 0));
    }

    // changeAllHostColour() walks the whole pool, so a profile whose console
    // has gone must not take the appearance switch down with it.
    void test_appearanceChangeSkipsAProfileWithNoConsole()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");

        host->setMainConsoleView(nullptr);
        HostManager::self()->changeAllHostColour(host);
        host->setMainConsoleView(console);

        QVERIFY2(host->mainConsoleView(), "The console must be back before the fixture tears down.");
    }

    void test_consoleFrontendIsNullViewWhileNoConsole()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");
        TConsoleFrontend* attached = host->consoleFrontend();
        QVERIFY(host->hasConsoleView());

        // Checked only once the console is back, so a failure cannot leave the fixture without one.
        host->setMainConsoleView(nullptr);
        TConsoleFrontend* fallback = host->consoleFrontend();
        const bool hasViewWhileDetached = host->hasConsoleView();
        // Taken out again before the console is back, as the real view knows nothing of it.
        bool labelRegistered = false;
        bool labelDropped = false;
        if (fallback) {
            fallback->createLabel(qsl("main"), qsl("nullViewLabel"), 0, 0, 10, 10, true, false);
            labelRegistered = host->windowRegistry().hasLabel(qsl("nullViewLabel"));
            fallback->deleteLabel(qsl("nullViewLabel"));
            labelDropped = !host->windowRegistry().hasLabel(qsl("nullViewLabel"));
        }
        const bool closeAllowed = fallback && fallback->requestClose();
        host->setMainConsoleView(console);

        QVERIFY2(fallback, "consoleFrontend() must never be null.");
        QVERIFY(fallback != attached);
        QVERIFY(!hasViewWhileDetached);
        QVERIFY(labelRegistered);
        QVERIFY(labelDropped);
        QVERIFY(closeAllowed);
        QCOMPARE(host->consoleFrontend(), attached);
        QVERIFY(host->hasConsoleView());
    }

    // An embedder with no main window, which the null frontend stands in for here: when a profile a view took over
    // closes (the direct profileClosing() stands in for the close), a user window a script deleted before the view keeps
    // its placement through a load and the next save
    void test_viewedProfileClosingKeepsWindowsDeletedBeforeTheView()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");
        const QString layoutPath = MudletApp::getMudletPath(enums::mainDataItemPath, qsl("windowLayoutHeadless.dat"));
        QFile::remove(layoutPath);

        // Checked only once mudlet is the frontend again, so a failure cannot leave the fixture without it
        TAppFrontend::setInstance(nullptr);
        TAppFrontend* pNullFrontend = TAppFrontend::instance();
        const bool firstSaved = pNullFrontend->saveWindowLayoutForScript();
        host->setMainConsoleView(nullptr);
        const bool ran = host->getLuaInterpreter()->compileAndExecuteScript(qsl("openUserWindow('wlB', false, false, 'f'); resizeWindow('wlB', 222, 111); assert(deleteMiniConsole('wlB'))"));
        host->setMainConsoleView(console);
        pNullFrontend->profileClosing(host);
        const bool loaded = pNullFrontend->loadWindowLayout();
        const bool saved = pNullFrontend->saveWindowLayoutForScript();
        TAppFrontend::setInstance(mudlet::self());

        QVERIFY(firstSaved);
        QVERIFY2(ran, "The Lua chunk did not run.");
        QVERIFY(loaded);
        QVERIFY(saved);
        QMap<QString, std::pair<QRect, bool>> placements;
        QFile layoutFile(layoutPath);
        QVERIFY(layoutFile.open(QIODevice::ReadOnly));
        QDataStream ifs(&layoutFile);
        ifs.setVersion(QDataStream::Qt_5_12);
        quint32 magic = 0;
        quint32 version = 0;
        ifs >> magic >> version >> placements;
        layoutFile.close();
        QCOMPARE(placements.value(mHostname + qsl("/wlB")).first, QRect(0, 0, 222, 111));
        QVERIFY(QFile::remove(layoutPath));
    }

    // With the console detached, each call answers as for a missing window, even for a label and a user
    // window the registry still holds.
    void test_callsWithoutConsoleAnswerAsMissing()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");
        const QString label = qsl("nullViewProbe");
        QVERIFY(host->createLabel(qsl("main"), label, 0, 0, 10, 10, true, false).first);
        const QString userWindow = qsl("nullViewDock");
        QVERIFY(host->openWindow(userWindow, false, false, qsl("right")).first);
        host->setDockLayoutUpdated(userWindow);

        host->setMainConsoleView(nullptr);
        const bool labelStillRegistered = host->windowRegistry().hasLabel(label);
        const bool dockStillRegistered = host->windowRegistry().hasDockWidget(userWindow);
        const bool dockHidden = host->hideWindow(userWindow);
        const bool shown = host->showWindow(label);
        const bool hidden = host->hideWindow(label);
        const bool styled = host->setLabelStyleSheet(label, qsl("color: red;"));
        const bool tinted = host->setSvgTint(label, QColor(Qt::red));
        const bool echoed = host->echoWindow(label, qsl("text"));
        const QSize fontSize = host->calcFontSize(qsl("main"));
        const QFontMetrics displayMetrics(host->getDisplayFont());
        const auto mapperTitleSet = host->setMapperTitle(qsl("title"));
        const auto mapperTitle = host->getMapperTitle();
        const bool layoutCommitted = host->commitLayoutUpdates();
        host->printToMainConsole(qsl("null view probe line\n"));
        const bool printed = host->mainConsoleModel().buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("null view probe line"));
        const bool luaAnswered = host->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(raiseWindow('nullViewProbe') == false)"));
        host->setMainConsoleView(console);

        QVERIFY(labelStillRegistered);
        QVERIFY(dockStillRegistered);
        QVERIFY(!dockHidden);
        QVERIFY(!shown);
        QVERIFY(!hidden);
        QVERIFY(!styled);
        QVERIFY(!tinted);
        QVERIFY(!echoed);
        QCOMPARE(fontSize, QSize(displayMetrics.horizontalAdvance(QChar('W')), displayMetrics.height()));
        QCOMPARE(mapperTitleSet.first, false);
        QCOMPARE(mapperTitleSet.second, qsl("no floating/dockable type map window found"));
        QVERIFY(!mapperTitle.has_value());
        QVERIFY(!layoutCommitted);
        QVERIFY(printed);
        QVERIFY(luaAnswered);
    }

    // A window the registry still holds is no reason to blame its type, or "not found", once the console is gone.
    void test_backgroundAndActionRefusalsWithoutConsole()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
            assert(createLabel("nullViewBgLabel", 0, 0, 10, 10, 1))
            assert(createTextEdit("nullViewBgText", 0, 20, 10, 10))
            assert(createCommandLine("nullViewBgCmd", 0, 40, 10, 10))
            assert(createScrollBox("nullViewBgBox", 0, 60, 10, 10))
        )lua")));

        host->setMainConsoleView(nullptr);
        const bool ran = host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
            nullViewRefusals = table.concat({
              select(2, setBackgroundColor("nullViewBgLabel", 1, 2, 3)),
              select(2, setBackgroundColor("nullViewBgText", 1, 2, 3)),
              select(2, setCmdLineAction("nullViewBgCmd", function() end)),
              select(2, setCmdLineAction("main", function() end)),
              select(2, resetCmdLineAction("main")),
              select(2, getBackgroundColor("nullViewBgLabel")),
              select(2, getBackgroundColor("nullViewBgText")),
              select(2, getBackgroundColor("nullViewBgBox")),
              select(2, setBackgroundColor("nullViewBgBox", 1, 2, 3)),
            }, "\n")
        )lua"));
        host->setMainConsoleView(console);

        QVERIFY(ran);
        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "nullViewRefusals");
        const QString refusals = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        const QString noWindow = qsl("the profile has no main window");
        QCOMPARE(refusals, QStringList(9, noWindow).join(QChar::LineFeed));
    }

    // The null view drives the windows it makes after the close, so their refusals are the ones a headless profile gives
    void test_refusalsForWindowsMadeAfterTheClose()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");
        host->setMainConsoleView(nullptr);
        const bool ran = host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
            assert(createTextEdit("lateText", 0, 0, 10, 10))
            assert(createScrollBox("lateBox", 0, 20, 10, 10))
            assert(createCommandLine("lateCmd", 0, 40, 10, 10))
            assert(setCmdLineAction("lateCmd", function() end))
            lateRefusals = table.concat({
              select(2, setBackgroundColor("lateText", 1, 2, 3)),
              select(2, getBackgroundColor("lateBox")),
              select(2, setBackgroundColor("noSuchWindow", 1, 2, 3)),
              select(2, setCmdLineAction("noSuchCmd", function() end)),
              select(2, resetCmdLineAction("noSuchCmd")),
            }, "\n")
        )lua"));
        host->setMainConsoleView(console);

        QVERIFY(ran);
        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "lateRefusals");
        const QString refusals = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        const QStringList expected{qsl("'lateText' is a text edit, use setTextEditStyleSheet() to set its background"),
                                   qsl("'lateBox' is a scroll box, whose background color cannot be read back"),
                                   qsl("window/label 'noSuchWindow' not found"),
                                   qsl("command line name 'noSuchCmd' not found"),
                                   qsl("command line name 'noSuchCmd' not found")};
        QCOMPARE(refusals, expected.join(QChar::LineFeed));
    }

    // Each view keeps only the windows it made: the null view leaves a detached view's windows alone, and
    // the ones it made go when a real view attaches, which knows nothing of them.
    void test_windowsStayWithTheViewThatMadeThem()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");
        const QString realWindow = qsl("realViewDock");
        QVERIFY(host->openWindow(realWindow, false, false, qsl("right")).first);
        const TConsoleModel* realModel = host->windowRegistry().subConsoleModel(realWindow);
        QVERIFY(realModel);
        const QString realBox = qsl("realViewBox");
        QVERIFY(host->createScrollBox(QString(), realBox, 0, 0, 10, 10).first);
        const QString realLine = qsl("realViewLine");
        QVERIFY(console->createCommandLine(QString(), realLine, 0, 0, 10, 10).first);
        const QString realText = qsl("realViewText");
        QVERIFY(console->createTextBox(QString(), realText, 0, 0, 10, 10).first);

        host->setMainConsoleView(nullptr);
        const bool ran = host->getLuaInterpreter()->compileAndExecuteScript(
                qsl("openUserWindow('realViewDock') nullViewMade = tostring(createLabel('nullViewMade', 0, 0, 10, 10, 1)) createMiniConsole('nullViewMoved', 0, 0, 10, 10) "
                    "realTextFonts = table.concat({tostring(setTextEditFont('realViewText', 'Courier')), tostring(select(2, setTextEditFontSize('realViewText', 10)))}, ',')"));
        // The detached view's windows are in the registry, so only the null view can say it cannot reach them
        QStringList movesIntoRealWindows;
        for (const QString& target : {realBox, realWindow}) {
            for (const QString& moved : {qsl("nullViewMade"), qsl("nullViewMoved")}) {
                movesIntoRealWindows << host->setWindow(target, moved, 1, 1, true).second;
            }
        }
        const auto [lineInRealBox, lineInRealBoxMessage] = host->consoleFrontend()->createCommandLine(realBox, qsl("nullViewLineInRealBox"), 0, 0, 10, 10);
        const auto [textInRealBox, textInRealBoxMessage] = host->consoleFrontend()->createTextBox(realBox, qsl("nullViewTextInRealBox"), 0, 0, 10, 10);
        QStringList createsInRealWindows;
        QStringList madeInRealWindows;
        for (const QString& target : {realBox, realWindow}) {
            const QString label = qsl("nullViewLabelIn%1").arg(target);
            const QString mini = qsl("nullViewMiniIn%1").arg(target);
            const QString box = qsl("nullViewBoxIn%1").arg(target);
            createsInRealWindows << host->createLabel(target, label, 0, 0, 10, 10, true, false).second << host->createMiniConsole(target, mini, 0, 0, 10, 10).second
                                 << host->createScrollBox(target, box, 0, 0, 10, 10).second;
            if (host->windowRegistry().hasLabel(label)) {
                madeInRealWindows << label;
            }
            if (host->windowRegistry().hasSubConsole(mini)) {
                madeInRealWindows << mini;
            }
            if (host->windowRegistry().hasScrollBox(box)) {
                madeInRealWindows << box;
            }
        }
        const TConsoleModel* realModelWhileDetached = host->windowRegistry().subConsoleModel(realWindow);
        const auto [realDeletedWhileDetached, realDeleteMessage] = host->deleteMiniConsole(realWindow);
        const auto [realBoxDeletedWhileDetached, realBoxDeleteMessage] = host->consoleFrontend()->deleteScrollBox(realBox);
        const bool realBoxRegisteredWhileDetached = host->windowRegistry().hasScrollBox(realBox);
        const auto [realLineDeletedWhileDetached, realLineDeleteMessage] = host->consoleFrontend()->deleteCommandLine(realLine);
        const bool realLineRegisteredWhileDetached = host->windowRegistry().hasCommandLine(realLine);
        const auto [realTextDeletedWhileDetached, realTextDeleteMessage] = host->consoleFrontend()->deleteTextBox(realText);
        const bool realTextRegisteredWhileDetached = host->windowRegistry().hasTextBox(realText);
        host->setMainConsoleView(console);
        console->deleteScrollBox(realBox);
        console->deleteCommandLine(realLine);
        console->deleteTextBox(realText);
        const bool nullLabelRegistered = host->windowRegistry().hasLabel(qsl("nullViewMade"));
        const bool realStillRegistered = host->windowRegistry().hasSubConsole(realWindow);
        host->deleteMiniConsole(realWindow);

        // The other kinds go too, so the real view can make each name afresh as a widget of its own
        host->setMainConsoleView(nullptr);
        const bool ranKinds = host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
nullViewKinds = table.concat({
  tostring(createMiniConsole("nullViewMini", 0, 0, 10, 10)),
  tostring(openUserWindow("nullViewWindow")),
  tostring(createMiniConsole("nullViewWindow", "nullViewNested", 0, 0, 10, 10)),
  tostring(createScrollBox("nullViewBox", 0, 0, 10, 10)),
  tostring(createCommandLine("nullViewLine", 0, 0, 10, 10)),
  tostring(createTextEdit("nullViewText", 0, 0, 10, 10))
}, ",")
createBuffer("nullViewBuffer")
nullViewActions = setmetatable({}, {__mode = "k"})
local action = function() end
nullViewActions[action] = true
setCmdLineAction("nullViewLine", action)
)lua"));
        const QStringList nullViewNames{qsl("nullViewMini"), qsl("nullViewWindow"), qsl("nullViewNested"), qsl("nullViewBuffer"), qsl("nullViewBox"), qsl("nullViewLine"), qsl("nullViewText")};
        const auto registered = [host](const QString& name) {
            return host->windowRegistry().hasSubConsole(name) || host->windowRegistry().hasDockWidget(name) || host->windowRegistry().hasScrollBox(name) || host->windowRegistry().hasCommandLine(name)
                   || host->windowRegistry().hasTextBox(name);
        };
        QStringList neverRegistered;
        for (const QString& name : nullViewNames) {
            if (!registered(name)) {
                neverRegistered << name;
            }
        }
        host->setMainConsoleView(console);
        const bool ranCollect = host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
collectgarbage("collect")
nullViewActionKept = next(nullViewActions) ~= nil
)lua"));
        QStringList stillRegistered;
        for (const QString& name : nullViewNames) {
            if (registered(name)) {
                stillRegistered << name;
            }
        }
        const auto [remade, remadeMessage] = host->createMiniConsole(QString(), qsl("nullViewMini"), 0, 0, 10, 10);
        const TConsole* remadeWidget = console->subConsoleWidget(qsl("nullViewMini"));
        const bool remadeRegistered = remadeWidget && host->windowRegistry().subConsoleModel(qsl("nullViewMini")) == &remadeWidget->model();
        host->deleteMiniConsole(qsl("nullViewMini"));

        QVERIFY(ran);
        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "nullViewMade");
        const QString nullViewMade = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        QCOMPARE(nullViewMade, qsl("true"));
        QCOMPARE(realModelWhileDetached, realModel);
        QVERIFY2(!nullLabelRegistered, "A label the null view made is still registered once a real view has attached.");
        QVERIFY2(!realDeletedWhileDetached, "The null view reported deleting a window it has no record of.");
        QVERIFY(!realDeleteMessage.isEmpty());
        QVERIFY(realStillRegistered);
        QVERIFY2(!realBoxDeletedWhileDetached, "The null view reported deleting a scroll box it has no record of.");
        QCOMPARE(realBoxDeleteMessage, qsl("scrollbox name 'realViewBox' could not be deleted"));
        QVERIFY(realBoxRegisteredWhileDetached);
        QCOMPARE(movesIntoRealWindows, QStringList(4, qsl("the profile has no main window")));
        QVERIFY2(!lineInRealBox, "The null view made a command line in a scroll box it has no record of.");
        QCOMPARE(lineInRealBoxMessage, qsl("the profile has no main window"));
        QVERIFY2(!realLineDeletedWhileDetached, "The null view reported deleting a command line it has no record of.");
        QCOMPARE(realLineDeleteMessage, qsl("command line name 'realViewLine' could not be deleted"));
        QVERIFY(realLineRegisteredWhileDetached);
        QVERIFY2(!textInRealBox, "The null view made a text edit in a scroll box it has no record of.");
        QCOMPARE(textInRealBoxMessage, qsl("the profile has no main window"));
        QCOMPARE(createsInRealWindows, QStringList(6, qsl("the profile has no main window")));
        QVERIFY2(madeInRealWindows.isEmpty(), qPrintable(qsl("The null view made windows in a detached view's windows: %1").arg(madeInRealWindows.join(qsl(", ")))));
        QVERIFY2(!realTextDeletedWhileDetached, "The null view reported deleting a text edit it has no record of.");
        QCOMPARE(realTextDeleteMessage, qsl("text edit name 'realViewText' could not be deleted"));
        QVERIFY(realTextRegisteredWhileDetached);
        lua_getglobal(L, "realTextFonts");
        const QString realTextFonts = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        QCOMPARE(realTextFonts, qsl("nil,text edit name 'realViewText' not found"));

        QVERIFY(ranKinds);
        lua_getglobal(L, "nullViewKinds");
        const QString nullViewKinds = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        QCOMPARE(nullViewKinds, qsl("true,true,true,true,true,true"));
        QVERIFY2(neverRegistered.isEmpty(), qPrintable(qsl("The null view did not register windows it made: %1").arg(neverRegistered.join(qsl(", ")))));
        QVERIFY2(stillRegistered.isEmpty(), qPrintable(qsl("Windows the null view made are still registered once a real view has attached: %1").arg(stillRegistered.join(qsl(", ")))));
        QVERIFY(ranCollect);
        lua_getglobal(L, "nullViewActionKept");
        const bool nullViewActionKept = lua_toboolean(L, -1);
        lua_pop(L, 1);
        QVERIFY2(!nullViewActionKept, "A command line's Lua action outlived the null view that held it.");
        QVERIFY2(remade, qPrintable(remadeMessage));
        QVERIFY2(remadeRegistered, "The real view did not register a widget of its own for a name the null view had used.");
    }

    // A profile that carries on while its view changes keeps its buffers and plain mini consoles, both ways
    void test_carriedWindowsCrossBetweenTheViews()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");
        TLuaInterpreter* lua = host->getLuaInterpreter();
        lua_State* L = lua->getLuaGlobalState();
        const TWindowRegistry& registry = host->windowRegistry();
        const auto text = [&](const QString& name) {
            const bool ran = lua->compileAndExecuteScript(qsl("carriedText = table.concat(getLines('%1', 0, getLineCount('%1')), '|')").arg(name));
            lua_getglobal(L, "carriedText");
            const QString lines = ran ? QString::fromUtf8(lua_tostring(L, -1)) : qsl("<the script failed>");
            lua_pop(L, 1);
            return lines;
        };
        const auto events = [&]() {
            lua_getglobal(L, "carriedEvents");
            const QString raised = QString::fromUtf8(lua_tostring(L, -1));
            lua_pop(L, 1);
            return raised;
        };

        QVERIFY(lua->compileAndExecuteScript(qsl(R"lua(
createMiniConsole("carriedMini", 30, 40, 200, 100)
echo("carriedMini", "from the window\n")
createMiniConsole("carriedHidden", 5, 6, 70, 80)
hideWindow("carriedHidden")
createBuffer("carriedBuffer")
echo("carriedBuffer", "buffered in the window\n")
carriedEvents = ""
for _, event in ipairs({"sysConsoleSizeChanged", "sysWindowResizeEvent"}) do
  registerAnonymousEventHandler(event, function(_, name)
    if tostring(name):find("^carried") then carriedEvents = carriedEvents .. event .. ":" .. name .. " " end
  end)
end
)lua")));
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(lua->compileAndExecuteScript(qsl("carriedEvents = ''")));
        const QPointer<TConsole> miniWidget = console->subConsoleWidget(qsl("carriedMini"));
        QVERIFY(miniWidget);
        const TConsoleModel* miniModel = registry.subConsoleModel(qsl("carriedMini"));
        const TConsoleModel* bufferModel = registry.subConsoleModel(qsl("carriedBuffer"));
        QVERIFY(miniModel && bufferModel);
        const QRect miniGeometry = registry.subConsoleGeometry(qsl("carriedMini")).value_or(QRect());
        const QRect hiddenGeometry = registry.subConsoleGeometry(qsl("carriedHidden")).value_or(QRect());
        QCOMPARE(miniGeometry.size(), QSize(200, 100));

        // A failed check must not leave the profile without the window the rest of the tests close it from
        const auto reattach = qScopeGuard([&]() {
            if (console && !host->mainConsoleView()) {
                host->setMainConsoleView(console, true);
            }
        });
        host->setMainConsoleView(nullptr, true);
        QVERIFY2(!miniWidget, "The window kept its widget for a console it handed to the background.");
        QCOMPARE(registry.subConsoleModel(qsl("carriedMini")), miniModel);
        QCOMPARE(registry.subConsoleModel(qsl("carriedBuffer")), bufferModel);
        QCOMPARE(text(qsl("carriedMini")), qsl("from the window"));
        QCOMPARE(registry.subConsoleGeometry(qsl("carriedMini")).value_or(QRect()), miniGeometry);
        QCOMPARE(registry.subConsoleVisible(qsl("carriedMini")).value_or(false), true);
        QCOMPARE(registry.subConsoleVisible(qsl("carriedHidden")).value_or(true), false);
        QVERIFY2(events().isEmpty(), qPrintable(qsl("Handing the consoles to the background told scripts: %1").arg(events())));
        QVERIFY(lua->compileAndExecuteScript(qsl(R"lua(
echo("carriedMini", "from the background\n")
echo("carriedBuffer", "buffered in the background\n")
moveWindow("carriedMini", 31, 41)
showWindow("carriedHidden")
createMiniConsole("carriedFromBackground", 7, 8, 90, 60)
echo("carriedFromBackground", "made in the background\n")
carriedEvents = ""
)lua")));
        const TConsoleModel* backgroundModel = registry.subConsoleModel(qsl("carriedFromBackground"));
        QVERIFY(backgroundModel);

        host->setMainConsoleView(console, true);
        QCoreApplication::processEvents();
        QCOMPARE(registry.subConsoleModel(qsl("carriedMini")), miniModel);
        QCOMPARE(registry.subConsoleModel(qsl("carriedBuffer")), bufferModel);
        QCOMPARE(registry.subConsoleModel(qsl("carriedFromBackground")), backgroundModel);
        TConsole* miniBack = console->subConsoleWidget(qsl("carriedMini"));
        TConsole* hiddenBack = console->subConsoleWidget(qsl("carriedHidden"));
        TConsole* bufferBack = console->subConsoleWidget(qsl("carriedBuffer"));
        TConsole* backgroundMade = console->subConsoleWidget(qsl("carriedFromBackground"));
        QVERIFY2(miniBack && hiddenBack && bufferBack && backgroundMade, "The window has no widget for a console the background handed it.");
        QCOMPARE(&miniBack->model(), miniModel);
        QCOMPARE(miniBack->geometry(), QRect(miniGeometry.topLeft() + QPoint(1, 1), miniGeometry.size()));
        QVERIFY(!miniBack->isHidden());
        QCOMPARE(hiddenBack->geometry(), hiddenGeometry);
        QVERIFY2(!hiddenBack->isHidden(), "A console shown in the background came back hidden.");
        QCOMPARE(bufferBack->getType(), TConsole::Buffer);
        QCOMPARE(backgroundMade->size(), QSize(90, 60));
        QCOMPARE(text(qsl("carriedMini")), qsl("from the window|from the background"));
        QCOMPARE(text(qsl("carriedBuffer")), qsl("buffered in the window|buffered in the background"));
        QCOMPARE(text(qsl("carriedFromBackground")), qsl("made in the background"));
        QVERIFY(lua->compileAndExecuteScript(qsl("echo('carriedMini', 'back in the window\\n')")));
        QCOMPARE(text(qsl("carriedMini")), qsl("from the window|from the background|back in the window"));
        QVERIFY2(events().isEmpty(), qPrintable(qsl("Handing the consoles back to the window told scripts: %1").arg(events())));

        for (const QString& name : {qsl("carriedMini"), qsl("carriedHidden"), qsl("carriedFromBackground")}) {
            QVERIFY2(host->deleteMiniConsole(name).first, qPrintable(name));
        }
    }

    // The null view's command lines go as a view takes the profile back, so write no history setting again
    void test_nullViewCommandLineSettingsGoWithItsWindows()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");

        host->setMainConsoleView(nullptr);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("createCommandLine('nullViewHistoryLine', 0, 0, 50, 20) setSaveCommandHistory('nullViewHistoryLine', false)")));
        host->setMainConsoleView(console);
        QTRY_VERIFY(!host->currentlySavingProfile());
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(
                qsl("createCommandLine('realViewHistoryLine', 0, 0, 50, 20) setSaveCommandHistory('realViewHistoryLine', false) assert(saveProfile())")));
        QTRY_VERIFY(!host->currentlySavingProfile());
        QCOMPARE(host->readProfileIniData(qsl("CommandLines/SaveHistory/nullViewHistoryLine")), qsl("true"));
        QCOMPARE(host->readProfileIniData(qsl("CommandLines/SaveHistory/realViewHistoryLine")), qsl("false"));
        console->deleteCommandLine(qsl("realViewHistoryLine"));
    }

    // What scripts set on the main command line while the profile had no view never reached the view's. While
    // detached the null view's setting is the one a save writes, after the view's own TCommandLine has written.
    void test_viewTakingTheProfileBackAnswersForItsMainCommandLine()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");
        const QString key = qsl("CommandLines/SaveHistory/main");

        host->setMainConsoleView(nullptr);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
printCmdLine("null view text")
setCmdLineStyleSheet("color: red;")
setSaveCommandHistory(false)
addCommandLineMenuEvent("main", "nullViewItem", "nullViewEvent")
nullViewMainLine = getCmdLine() .. "|" .. getCmdLineStyleSheet() .. "|" .. tostring(getSaveCommandHistory())
)lua")));
        host->writeProfileIniData(key, qsl("true"));
        QTRY_VERIFY(!host->currentlySavingProfile());
        QVERIFY(std::get<0>(host->saveProfile()));
        const QString detachedSaved = host->readProfileIniData(key);
        QTRY_VERIFY(!host->currentlySavingProfile());

        host->setMainConsoleView(console);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
viewMainLine = getCmdLine() .. "|" .. getCmdLineStyleSheet() .. "|" .. tostring(getSaveCommandHistory())
)lua")));
        // The null view's menu item was never the view's, and does not come back once the view has gone
        host->setMainConsoleView(nullptr);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
nullViewItemAfter = tostring(removeCommandLineMenuEvent("main", "nullViewItem"))
)lua")));
        host->setMainConsoleView(console);

        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "nullViewMainLine");
        const QString nullViewMainLine = QString::fromUtf8(lua_tostring(L, -1));
        lua_getglobal(L, "viewMainLine");
        const QString viewMainLine = QString::fromUtf8(lua_tostring(L, -1));
        lua_getglobal(L, "nullViewItemAfter");
        const QString nullViewItemAfter = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 3);
        QCOMPARE(nullViewMainLine, qsl("null view text|color: red;|false"));
        QCOMPARE(detachedSaved, qsl("false"));
        const TCommandLine* pCommandLine = console->mpCommandLine;
        QCOMPARE(viewMainLine, qsl("%1|%2|%3").arg(pCommandLine->toPlainText(), pCommandLine->styleSheet(), pCommandLine->mSaveCommands ? qsl("true") : qsl("false")));
        QCOMPARE(viewMainLine, qsl("||true"));
        QCOMPARE(nullViewItemAfter, qsl("nil"));
    }

    // While a view has the profile its sheet goes to the view, and the console the view replaced takes the font a
    // sheet gave it with it
    void test_nullViewMainTextFollowsTheSheetAViewWasGiven()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");

        host->setMainConsoleView(nullptr);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
mainTextBase = getFontSize("main")
assert(setProfileStyleSheet("TTextEdit { font-size: 20pt; }"))
mainTextStyled = getFontSize("main")
)lua")));
        host->setMainConsoleView(console);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(assert(setProfileStyleSheet("")))lua")));
        host->setMainConsoleView(nullptr);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
mainTextAfterView = getFontSize("main")
assert(setProfileStyleSheet("TConsole { font-size: 23pt; }"))
setFontSize("main", mainTextBase + 1)
setFontSize("main", mainTextBase)
mainConsoleStyled = getFontSize("main")
)lua")));
        host->setMainConsoleView(console);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(assert(setProfileStyleSheet("")))lua")));
        host->setMainConsoleView(nullptr);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
mainTextSizes = table.concat({mainTextBase, mainTextStyled, mainTextAfterView, mainConsoleStyled, getFontSize("main")}, ",")
)lua")));
        host->setMainConsoleView(console);

        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "mainTextSizes");
        const QString sizes = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        QCOMPARE(sizes, qsl("%1,20,%1,23,%1").arg(sizes.section(u',', 0, 0)));
    }

    // What scripts are told while the profile has no view. The label is made first, so that its answers
    // come from the missing view rather than a missing label.
    void test_luaCallsWithNoConsoleSayWhy()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(createLabel('nullViewLabel', 0, 0, 10, 10, 1)); openUserWindow('nullViewViewWindow'); assert(openMapWidget())")));

        host->setMainConsoleView(nullptr);
        const bool ran = host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
            local results = {}
            for _, call in ipairs({
                function() return createMapper("nullViewViewWindow", 0, 0, 100, 100) end,
                function() return createMapper(0, 0, 100, 100) end,
                function() return createMapper("nullViewViewWindow", 0, 0, 100, 100) end,
                function() return getLabelSizeHint("nullViewLabel") end,
                function() return startMovie("nullViewLabel") end,
                function() return clearCmdLine("main") end,
                function() return removeCommandLineMenuEvent("main", "nullViewItem") end,
                function() return disableCommandLine("nullViewCommandLine") end,
                function() return setTextEditText("nullViewTextEdit", "text") end,
                function() return openUserWindow("nullViewWindow") end,
                function() return createMiniConsole("nullViewMini", 0, 0, 10, 10) end,
                function() return createScrollBox("nullViewScrollBox", 0, 0, 10, 10) end,
                function() return createLabel("nullViewLabel2", 0, 0, 10, 10, 1) end,
                function() return setWindow("main", "nullViewLabel", 0, 0, true) end,
                function() return setMovie("nullViewLabel", "nullViewMovie.gif") end,
            }) do
                local ran, value, message = pcall(call)
                results[#results + 1] = ran and (tostring(value) .. ":" .. tostring(message)) or ("raised:" .. tostring(value))
            end
            nullViewResults = table.concat(results, "|")
        )lua"));
        host->setMainConsoleView(console);

        QVERIFY(ran);
        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "nullViewResults");
        const QString results = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        QCOMPARE(results,
                 qsl("false:the profile has no main window"
                     "|true:nil"
                     "|true:nil"
                     "|nil:label 'nullViewLabel' does not exist"
                     "|nil:label \"nullViewLabel\" not found"
                     "|nil:nil"
                     "|nil:cannot remove 'nullViewItem', menu item does not exist"
                     "|nil:command line \"nullViewCommandLine\" not found"
                     "|nil:text edit name 'nullViewTextEdit' not found"
                     "|true:nil"
                     "|true:nil"
                     "|true:nil"
                     "|true:nil"
                     "|nil:the profile has no main window"
                     "|nil:the profile has no main window"));

        // The null view's mapper and map widget go as the view takes the profile back, and the view's own map
        // widget, still drawing the map, counts for nothing while the view is detached
        host->setMainConsoleView(nullptr);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
            local path = getMudletHomeDir() .. "/null view map.dat"
            nullViewMapStates = tostring(raiseWindow("mapper")) .. "|" .. tostring(saveMap(path)) .. "|" .. tostring(loadMap(path))
                .. "|" .. tostring(openMapWidget())
        )lua")));
        host->setMainConsoleView(console);
        host->setMainConsoleView(nullptr);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("nullViewMapStates = nullViewMapStates .. '|' .. select(2, closeMapWidget())")));
        host->setMainConsoleView(console);
        lua_getglobal(L, "nullViewMapStates");
        QCOMPARE(QString::fromUtf8(lua_tostring(L, -1)), qsl("false|true|true|true|no map widget found to close"));
        lua_pop(L, 1);
    }

    // The mapping-script reminder used to be a QDialog built inside Host; it is
    // now shown by the frontend in response to signal_showMapperScriptReminder().
    // Verify the frontend handler actually raises a dialog parented on the main
    // window. This one drives the handler directly; the emit that reaches it in
    // production is what test_mappingScriptReminderRaisedByHost() covers.
    void test_mappingScriptReminderShownByConsole()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const int dialogsBefore = mudlet::self()->findChildren<QDialog*>().count();
        host->mainConsoleView()->showMapperScriptReminder();
        const int dialogsAfter = mudlet::self()->findChildren<QDialog*>().count();
        QVERIFY2(dialogsAfter > dialogsBefore, "showMapperScriptReminder must raise a reminder dialog owned by the main window.");
    }

    // ...and the wire that carries it. check_for_mappingscript() is the
    // production emitter and a profile with no mapping script of its own is what
    // makes it fire, so the reminder arrives here the way a user gets it: over
    // the connect made in mudlet::addConsoleForNewHost().
    // test_mappingScriptReminderShownByConsole() calls the console's handler by
    // hand and would stay green without that connect.
    void test_mappingScriptReminderRaisedByHost()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        QVERIFY2(!mudlet::self()->findChild<QDialog*>(qsl("lacking_mapper_script")), "A reminder dialog was up before the profile had been asked for one.");

        // A profile made the ordinary way comes with a mapping script already
        // installed - the generic mapper, or the one the games listed in
        // HostManager::defaultPackages() use - so the state the reminder
        // exists for has to be arranged. What the engine reads is a boolean flag
        // those scripts set in the profile's own Lua state, and only a boolean
        // counts: check_for_mappingscript() ignores any other type.
        auto* lua = host->getLuaInterpreter();
        QVERIFY2(lua->compileAndExecuteScript(qsl("assert(mudlet.mapper_script == true)")), "A new profile no longer comes with a mapping script, so this test is no longer taking one away.");
        QVERIFY2(lua->compileAndExecuteScript(qsl("mudlet.mapper_script = nil")), "Could not put the profile into the no-mapping-script state.");

        // tells "the engine never said it" apart from "the frontend never heard it"
        QSignalSpy reminderSpy(host, &Host::signal_showMapperScriptReminder);
        host->check_for_mappingscript();
        QCOMPARE(reminderSpy.count(), 1);

        auto* reminder = mudlet::self()->findChild<QDialog*>(qsl("lacking_mapper_script"));
        QVERIFY2(reminder, "A profile with no mapping script must get the reminder dialog through signal_showMapperScriptReminder.");

        // Host::mHaveMapperScript latches: the reminder is a once-per-profile thing
        delete reminder;
        host->check_for_mappingscript();
        QCOMPARE(reminderSpy.count(), 1);
        QVERIFY2(!mudlet::self()->findChild<QDialog*>(qsl("lacking_mapper_script")), "The reminder came back after the profile had already been given it.");
    }

    // The package-unpacking progress dialog is now owned by the console and
    // shown from Host's signal payload. A second show must replace (not stack
    // on top of) the first, and closing must dispose of it.
    void test_unpackingProgressDialogReplacedAndClosed()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        QPointer<TMainConsole> console = host->mainConsoleView();
        QVERIFY2(!console->mpUnpackingDialog, "There must be no unpacking dialog before one is requested.");

        console->showUnpackingProgress(qsl("Unpacking package:\n\"first\"\nplease wait..."), qsl("Unpacking"));
        QVERIFY2(console->mpUnpackingDialog, "showUnpackingProgress must create a dialog.");
        QCOMPARE(console->mpUnpackingDialog->windowTitle(), qsl("Unpacking"));
        if (auto* pLabel = console->mpUnpackingDialog->findChild<QLabel*>(qsl("label"))) {
            QVERIFY2(pLabel->text().contains(qsl("first")), "The dialog label did not carry the message payload.");
        }

        // Track the first dialog: a replacement must dispose of it, not leak it
        // (the dialog is parentless, so nothing else would ever delete it).
        QPointer<QDialog> firstDialog = console->mpUnpackingDialog;
        console->showUnpackingProgress(qsl("Unpacking package:\n\"second\"\nplease wait..."), qsl("Unpacking"));
        QVERIFY2(console->mpUnpackingDialog, "A replacement unpacking dialog must exist.");
        QVERIFY2(console->mpUnpackingDialog != firstDialog, "The replacement must be a distinct dialog.");
        if (auto* pLabel = console->mpUnpackingDialog->findChild<QLabel*>(qsl("label"))) {
            QVERIFY2(pLabel->text().contains(qsl("second")), "The replacement dialog did not carry the new message payload.");
        }
        QTest::qWait(50ms); // let the replaced dialog's queued deleteLater() run
        QVERIFY2(!firstDialog, "Replacing the unpacking dialog must dispose of the previous one, not leak it.");

        console->closeUnpackingProgress();
        QTest::qWait(50ms);
        QVERIFY2(!console->mpUnpackingDialog, "closeUnpackingProgress must dispose of the dialog.");
    }

    // Regression guard: showUnpackingProgress() spins the event loop via
    // processEvents(). A deferred install completion can deliver a re-entrant
    // close (or a second show) during that spin, disposing of the dialog and
    // clearing mpUnpackingDialog. The frame must not then dereference the member.
    // Before the fix it did (mpUnpackingDialog->raise() on a nulled member) and
    // crashed; now it drives a local pointer, so reaching this test's end without
    // a crash is the assertion.
    void test_reentrantUnpackingProgressDoesNotCrash()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        QPointer<TMainConsole> console = host->mainConsoleView();

        // Queue a re-entrant close to fire while showUnpackingProgress() is inside
        // its first processEvents(), mimicking a deferred install completion.
        QMetaObject::invokeMethod(
                qApp,
                [console]() {
                    console->closeUnpackingProgress();
                },
                Qt::QueuedConnection);

        console->showUnpackingProgress(qsl("Unpacking package:\n\"reentrant\"\nplease wait..."), qsl("Unpacking"));

        QTest::qWait(50ms);
        QVERIFY2(!console->mpUnpackingDialog, "The re-entrant close should have left no unpacking dialog behind.");
    }

    // The tests above drive the console's handlers directly, so they would all
    // still pass if the Host -> console connections made in
    // mudlet::addConsoleForNewHost() were lost (that function is a merge-conflict
    // hot spot). This one installs a real package instead, so the show and hide
    // signals have to travel the production wiring to reach the dialog.
    void test_unpackingDialogDrivenByInstall()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        QPointer<TMainConsole> console = host->mainConsoleView();

        QTemporaryDir packageDir;
        QVERIFY2(packageDir.isValid(), "Could not create a temporary directory for the test package.");
        const QString packageName = qsl("HostWidgetDecouplingPackage");
        const QString packagePath = packageDir.filePath(qsl("%1.zip").arg(packageName));
        QVERIFY2(writePackageArchive(packagePath, packageName, Host::scmArchiveSizeWorthAnUnpackingDialog), "Could not write the test package archive.");

        // installPackage() postpones the whole install (and so emits nothing) if a
        // profile save is still in flight from loading the profile.
        QTRY_VERIFY(!host->currentlySavingProfile());

        QSignalSpy showSpy(host, &Host::signal_showUnpackingProgress);
        QSignalSpy hideSpy(host, &Host::signal_hideUnpackingProgress);

        // Connected after the console's own handler, so it observes the dialog
        // that handler has just put up - if the wiring is intact.
        QObject captureContext;
        bool dialogUpWhileUnpacking = false;
        QPointer<QDialog> dialogWhileUnpacking;
        connect(host, &Host::signal_showUnpackingProgress, &captureContext, [&](const QString&, const QString&) {
            dialogWhileUnpacking = console->mpUnpackingDialog;
            dialogUpWhileUnpacking = !dialogWhileUnpacking.isNull();
        });

        auto [ok, message] = host->installPackage(packagePath, enums::PackageModuleType::Package, false);
        QVERIFY2(ok, qPrintable(message));

        QCOMPARE(showSpy.count(), 1);
        QCOMPARE(hideSpy.count(), 1);
        QVERIFY2(dialogUpWhileUnpacking, "Installing a package must put the unpacking dialog up via the Host signal.");
        QVERIFY2(!console->mpUnpackingDialog, "Finishing the install must take the unpacking dialog down again.");
        QTest::qWait(50ms); // let the dialog's queued deleteLater() run
        QVERIFY2(dialogWhileUnpacking.isNull(), "The unpacking dialog was taken down but never disposed of.");
    }

    // A new profile installs its default packages through this path, so a dialog
    // per archive that unzips in milliseconds is pure cost.
    void test_smallPackageInstallsWithoutUnpackingDialog()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mpConsole, "The active host has no main console.");

        QTemporaryDir packageDir;
        QVERIFY2(packageDir.isValid(), "Could not create a temporary directory for the test package.");
        const QString packageName = qsl("HostWidgetDecouplingSmallPackage");
        const QString packagePath = packageDir.filePath(qsl("%1.zip").arg(packageName));
        QVERIFY2(writePackageArchive(packagePath, packageName), "Could not write the test package archive.");
        QTRY_VERIFY(!host->currentlySavingProfile());

        QSignalSpy showSpy(host, &Host::signal_showUnpackingProgress);
        QSignalSpy hideSpy(host, &Host::signal_hideUnpackingProgress);

        auto [ok, message] = host->installPackage(packagePath, enums::PackageModuleType::Package, false);
        QVERIFY2(ok, qPrintable(message));

        QCOMPARE(showSpy.count(), 0);
        QCOMPARE(hideSpy.count(), 0);
        QVERIFY2(!host->mpConsole->mpUnpackingDialog, "A small package must install without the unpacking dialog.");
    }

    // A new profile installs the bundled default packages as it loads, and a
    // dialog per package cost more than the unzips it covered.
    void test_noUnpackingDialogForABundledPackage()
    {
        UnpackingDialogShowCounter dialogShows;
        qApp->installEventFilter(&dialogShows);
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        const QString packageName = qsl("echo");
        QTRY_VERIFY(!host->currentlySavingProfile());
        QVERIFY2(host->mInstalledPackages.contains(packageName), "The new profile did not install the bundled package as it loaded.");
        QCOMPARE(dialogShows.mShown, 0);

        QVERIFY2(host->uninstallPackage(packageName, enums::PackageModuleType::Package), "Could not uninstall the bundled package to reinstall it.");
        QTRY_VERIFY(!host->currentlySavingProfile());
        auto [ok, message] = host->installPackage(qsl(":/packages/echo/echo.mpackage"), enums::PackageModuleType::Package, false);
        QVERIFY2(ok, qPrintable(message));
        QVERIFY2(host->mInstalledPackages.contains(packageName), "The bundled package was not reinstalled.");
        QCOMPARE(dialogShows.mShown, 0);
    }

    // The map dock moved from Host to TMainConsole, so disposing of it is now the
    // console destructor's job. addDockWidget() reparents the dock onto the main
    // window, which outlives the profile, so nothing else would clean it up.
    void test_mapDockDestroyedOnProfileClose()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        host->showHideOrCreateMapper(true);
        QPointer<QDockWidget> dock = host->mainConsoleView()->mpDockableMapWidget;
        QVERIFY2(dock, "The mapper dock was not created.");

        // Forcing the close stops TMainConsole::closeEvent() asking whether the
        // profile should be saved, which would block on a modal dialog here.
        // requestClose() is the half of the profile-close path that disposes of
        // the console; the mudlet::closeHost() that normally follows it only
        // removes the tab and the Host, and would reopen the connection dialog
        // as the last profile went away.
        host->forceClose();
        QVERIFY2(host->requestClose(), "Closing the profile was refused.");

        // Two chained deferred deletes to get through: the console (it carries
        // WA_DeleteOnClose) and then, from its destructor, the dock.
        QTest::qWait(500ms);
        QVERIFY2(dock.isNull(), "Closing the profile must destroy the map dock the console owns.");
    }

    // Once a closing profile's console has gone, its map calls answer from the null view, as its other window calls
    // do, without reading the saved map back in. They leave the map files alone, and the stopped profile hears no event.
    void test_mapCallsWhileTheProfileCloses()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
            assert(openMapWidget())
            closingRoom = createRoomID()
            addRoom(closingRoom)
            closingMapFile = getMudletHomeDir() .. "/closing map.dat"
            assert(saveMap(closingMapFile))
        )lua")));
        const auto mapFiles = [host]() {
            QStringList files;
            const QDir mapsDir(MudletApp::getMudletPath(enums::profileMapsPath, host->getName()));
            for (const QFileInfo& info : mapsDir.entryInfoList(QDir::Files, QDir::Name)) {
                files << qsl("%1 %2 %3").arg(info.fileName(), QString::number(info.size()), info.lastModified().toString(Qt::ISODateWithMs));
            }
            return files;
        };

        // As test_mapDockDestroyedOnProfileClose() closes it. A forced close saves the map, room and all.
        host->forceClose();
        QVERIFY2(host->requestClose(), "Closing the profile was refused.");
        QTRY_VERIFY_WITH_TIMEOUT(!host->mainConsoleView(), 5000);
        QVERIFY(host->isClosingDown());
        const QStringList filesBefore = mapFiles();
        QVERIFY2(!filesBefore.isEmpty(), "SETUP: the close saved no map, so a restore could not be seen.");

        host->registerAnonymousEventHandler(qsl("mapOpenEvent"), qsl("onClosingMapOpened"));
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"lua(
            closingMapOpens = 0
            function onClosingMapOpened() closingMapOpens = closingMapOpens + 1 end
            local answers = {}
            local function add(first, second) answers[#answers + 1] = tostring(first) .. ":" .. tostring(second) end
            deleteRoom(closingRoom)
            assert(next(getRooms()) == nil, "SETUP: the map still has rooms, so no restore would be tried")
            add(openMapWidget())
            add(roomExists(closingRoom))
            add(getMapWindowTitle() == "Map - " .. getProfileName())
            add(closeMapWidget())
            add(createMapper(0, 0, 10, 10))
            add(roomExists(closingRoom))
            add(raiseWindow("mapper"))
            add(openUserWindow("closingWindow"))
            add(loadMap(closingMapFile))
            add(roomExists(closingRoom))
            add(closingMapOpens)
            closingMapAnswers = table.concat(answers, "|")
        )lua")));
        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "closingMapAnswers");
        const QString answers = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        QCOMPARE(answers, qsl("true:nil|false:nil|true:nil|true:nil|true:nil|false:nil|true:nil|true:nil|true:nil|true:nil|0:nil"));
        QCOMPARE(mapFiles(), filesBefore);
    }

    // Host::setProfileStyleSheet() no longer restyles the editor, the
    // preferences and the notepad by name: each dialog hears about the change
    // over signal_profileStyleSheetChanged, connected in its own constructor.
    void test_profileStyleSheetReachesTheOpenDialogs()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        auto* editor = HostDialogs::editor(host);
        QVERIFY2(editor, "No editor was built for the profile.");
        mudlet::self()->slot_notes();
        auto* notepad = HostDialogs::of(host).mpNotePad.data();
        QVERIFY2(notepad, "The notepad was not opened.");
        auto* note = notepad->tabWidget->widget(0);
        QVERIFY2(note, "The notepad opened without a tab.");
        mudlet::self()->showOptionsDialog(qsl("tab_general"), host);
        auto* preferences = HostDialogs::of(host).mpDlgProfilePreferences.data();
        QVERIFY2(preferences, "The preferences dialog was not opened.");

        const QString styleSheet = qsl("QWidget { color: #123456; }");
        QVERIFY2(editor->styleSheet() != styleSheet && preferences->styleSheet() != styleSheet && notepad->styleSheet() != styleSheet && note->styleSheet() != styleSheet,
                 "SETUP: a dialog already carries the style sheet, so the assertions below cannot fail.");

        QVERIFY(host->setProfileStyleSheet(styleSheet));

        QCOMPARE(editor->styleSheet(), styleSheet);
        QCOMPARE(preferences->styleSheet(), styleSheet);
        QCOMPARE(notepad->styleSheet(), styleSheet);
        QCOMPARE(note->styleSheet(), styleSheet);
        auto* laterNote = notepad->tabWidget->widget(notepad->addTab());
        QVERIFY2(laterNote && laterNote != note, "Adding a note did not make a tab of its own.");
        QCOMPARE(laterNote->styleSheet(), styleSheet);
    }

    // The main window's own bars take the style sheet of the profile on show,
    // which mudlet hears over the same signal.
    void test_profileStyleSheetReachesTheMainWindow()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        QMenuBar* menuBar = mudlet::self()->menuBar();
        QToolBar* toolBar = mudlet::self()->mpMainToolBar;
        TTabBar* tabBar = mudlet::self()->mpTabBar;
        QVERIFY2(toolBar && tabBar, "The main window has no toolbar or tab bar.");

        const QString styleSheet = qsl("QWidget { color: #123456; }");
        QVERIFY2(menuBar->styleSheet() != styleSheet && !toolBar->styleSheet().endsWith(styleSheet) && tabBar->styleSheet() != styleSheet,
                 "SETUP: a bar already carries the style sheet, so the assertions below cannot fail.");

        QVERIFY(host->setProfileStyleSheet(styleSheet));

        QCOMPARE(menuBar->styleSheet(), styleSheet);
        // The toolbar carries the design's own sheet with the profile's appended, so the profile's rules come last and win
        QVERIFY2(toolBar->styleSheet().endsWith(styleSheet), qPrintable(qsl("The toolbar's sheet does not end with the profile's: %1").arg(toolBar->styleSheet().right(200))));
        QCOMPARE(tabBar->styleSheet(), styleSheet);
    }

    // The main window's bars are shared by every profile, so only the active
    // one may restyle them.
    void test_onlyTheActiveProfileStyleSheetReachesTheMainWindow()
    {
        startProfile(mHostname, mLocalhost, mPort);
        Host* first = mudlet::self()->getActiveHost();
        QVERIFY2(first, "No active host after starting the first profile.");
        startProfile(mSecondHostname, mLocalhost, mPort);
        Host* second = mudlet::self()->getActiveHost();
        QVERIFY2(second && second != first, "Starting the second profile did not make it the active one.");
        QMenuBar* menuBar = mudlet::self()->menuBar();
        QToolBar* toolBar = mudlet::self()->mpMainToolBar;
        TTabBar* tabBar = mudlet::self()->mpTabBar;
        QVERIFY2(toolBar && tabBar, "The main window has no toolbar or tab bar.");
        // Neither profile has a sheet yet, so the bar carries the design's rules alone; a profile's comes after them
        const QString designSheet = toolBar->styleSheet();

        const QString firstStyleSheet = qsl("QWidget { color: #111111; }");
        QVERIFY(first->setProfileStyleSheet(firstStyleSheet));
        QVERIFY2(menuBar->styleSheet() != firstStyleSheet && toolBar->styleSheet() == designSheet && tabBar->styleSheet() != firstStyleSheet,
                 "A profile that is not the active one restyled the main window.");

        const QString secondStyleSheet = qsl("QWidget { color: #222222; }");
        QVERIFY(second->setProfileStyleSheet(secondStyleSheet));
        QCOMPARE(menuBar->styleSheet(), secondStyleSheet);
        QCOMPARE(toolBar->styleSheet(), designSheet + secondStyleSheet);
        QCOMPARE(tabBar->styleSheet(), secondStyleSheet);

        tabBar->setCurrentIndex(tabBar->tabIndex(first->getName()));
        QCOMPARE(mudlet::self()->getActiveHost(), first);

        QVERIFY(second->setProfileStyleSheet(qsl("QWidget { color: #333333; }")));
        QCOMPARE(menuBar->styleSheet(), firstStyleSheet);
        QCOMPARE(toolBar->styleSheet(), designSheet + firstStyleSheet);
        QCOMPARE(tabBar->styleSheet(), firstStyleSheet);
    }

    // The central debug console follows the display font of a profile that
    // changes it, over signal_consoleFontChanged which mudlet connects.
    void test_consoleFontReachesTheCentralDebugConsole()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        mudlet::self()->attachDebugArea(host->getName());
        // Only closing the profile or the application takes the parentless debug area
        // down, and cleanup() does neither, so it would outlive this Host into the next method.
        const auto tidyUp = qScopeGuard([]() {
            delete mudlet::smpDebugArea.data();
        });
        const QPointer<TConsole> debugConsole = mudlet::smpDebugConsole;
        QVERIFY2(debugConsole, "The central debug console was not created.");

        QFont font = host->getDisplayFont();
        QVERIFY2(font.pointSize() > 0, "The display font is not sized in points, so a point size cannot be compared.");
        font.setPointSize(font.pointSize() + 3);
        QVERIFY2(debugConsole->font().pointSize() != font.pointSize(), "SETUP: the debug console already uses the new size, so the assertion below cannot fail.");

        const auto [applied, error] = host->setDisplayFont(font);
        QVERIFY2(applied, qPrintable(error));

        QCOMPARE(debugConsole->font().pointSize(), font.pointSize());
    }

    // The same seam for the display font: Host::updateConsolesFont() raises
    // signal_consoleFontChanged and the editor's source pane and the notepad's
    // tabs follow the main console.
    void test_consoleFontReachesTheEditorAndNotepad()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        auto* editor = HostDialogs::editor(host);
        QVERIFY2(editor, "No editor was built for the profile.");
        auto* sourceEditor = editor->findChild<edbee::TextEditorWidget*>(qsl("edbeeEditorWidget"));
        QVERIFY2(sourceEditor, "The editor has no source editor pane.");
        mudlet::self()->slot_notes();
        auto* notepad = HostDialogs::of(host).mpNotePad.data();
        QVERIFY2(notepad, "The notepad was not opened.");
        auto* note = notepad->tabWidget->widget(0);
        QVERIFY2(note, "The notepad opened without a tab.");

        QFont font = host->getDisplayFont();
        QVERIFY2(font.pointSize() > 0, "The display font is not sized in points, so a point size cannot be compared.");
        font.setPointSize(font.pointSize() + 3);
        QVERIFY2(sourceEditor->config()->font().pointSize() != font.pointSize() && note->font().pointSize() != font.pointSize(),
                 "SETUP: the editor or the notepad already uses the new size, so the assertions below cannot fail.");

        const auto [applied, error] = host->setDisplayFont(font);
        QVERIFY2(applied, qPrintable(error));
        QCOMPARE(host->mainConsoleView()->font().pointSize(), font.pointSize());

        QCOMPARE(sourceEditor->config()->font().pointSize(), font.pointSize());
        QCOMPARE(note->font().pointSize(), font.pointSize());
    }

    // XMLimport hands the saved search options to Host::setSearchOptions(),
    // which carries them to an editor that is already up over
    // signal_editorSearchOptionsChanged.
    void test_searchOptionsReachTheEditor()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        auto* editor = HostDialogs::editor(host);
        QVERIFY2(editor, "No editor was built for the profile.");

        const enums::EditorSearchOptions options = enums::EditorSearchOptionCaseSensitive | enums::EditorSearchOptionWholeWord;
        QVERIFY2(editor->mSearchOptions != options, "SETUP: the editor already has these search options, so the assertions below cannot fail.");

        host->setSearchOptions(options);

        QCOMPARE(editor->mSearchOptions, options);
        QVERIFY(editor->mpAction_searchCaseSensitive->isChecked());
        QVERIFY(!editor->mpAction_searchIncludeVariables->isChecked());
        QVERIFY(editor->mpAction_searchWholeWord->isChecked());
    }

    // The preferences' "show bidi control characters" box goes through
    // Host::setEditorShowBidi(), and the editor's source pane hears about it
    // over signal_editorShowBidiChanged.
    void test_editorShowBidiReachesTheEditor()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        auto* editor = HostDialogs::editor(host);
        QVERIFY2(editor, "No editor was built for the profile.");
        auto* sourceEditor = editor->findChild<edbee::TextEditorWidget*>(qsl("edbeeEditorWidget"));
        QVERIFY2(sourceEditor, "The editor has no source editor pane.");

        // Host::setEditorShowBidi() only speaks up for a change, so the profile
        // is first put where the editor already is - a no-op when they agree.
        const bool before = sourceEditor->config()->renderBidiContolCharacters();
        host->setEditorShowBidi(before);
        QCOMPARE(sourceEditor->config()->renderBidiContolCharacters(), before);

        host->setEditorShowBidi(!before);

        QCOMPARE(host->getEditorShowBidi(), !before);
        QCOMPARE(sourceEditor->config()->renderBidiContolCharacters(), !before);
    }

    // installPackage() and uninstallPackage() used to reach into the editor to
    // rebuild its trees; the editor now hears signal_editorCleanResetRequested.
    // A trigger registered behind the editor's back tells a rebuild from none:
    // only a clean reset reads the units again.
    void test_packageChangesRepopulateTheEditor()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        auto* editor = HostDialogs::editor(host);
        QVERIFY2(editor, "No editor was built for the profile.");
        // One nobody has opened puts the rebuild off until it is
        editor->show();
        QVERIFY2(editor->mpTriggerBaseItem, "The editor has no trigger tree root.");
        const int shown = editor->mpTriggerBaseItem->childCount();

        auto* trigger = new TTrigger(nullptr, host);
        trigger->setName(qsl("registered behind the editor"));
        QVERIFY(host->getTriggerUnit()->registerTrigger(trigger));
        QCOMPARE(editor->mpTriggerBaseItem->childCount(), shown);

        host->mInstalledPackages << qsl("reset-probe");
        QVERIFY2(host->uninstallPackage(qsl("reset-probe"), enums::PackageModuleType::Package), "The seeded package could not be uninstalled");
        // doCleanReset() defers the rebuild to the next event loop turn
        QTest::qWait(50ms);

        QVERIFY2(editor->mpTriggerBaseItem, "The rebuilt editor has no trigger tree root.");
        QCOMPARE(editor->mpTriggerBaseItem->childCount(), shown + 1);
        host->waitForProfileSave();
    }

    // closeChildren() releases the editor and the notepad by nulling their
    // QPointers, but close() only posts the deletion, so both are still alive
    // for the rest of the turn. The connections have to go with the pointer:
    // an emit in that window would otherwise run doCleanReset() on an editor
    // the Host has let go of, rebuilding its trees from units that ~Host() is
    // about to dismantle. Before the signals, the `if (mpEditorDialog)` guards
    // did this job.
    void test_releasedDialogsStopHearingTheHost()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        const QPointer<dlgTriggerEditor> editor(HostDialogs::editor(host));
        QVERIFY2(editor, "No editor was built for the profile.");
        mudlet::self()->slot_notes();
        const QPointer<dlgNotepad> notepad(HostDialogs::of(host).mpNotePad.data());
        QVERIFY2(notepad, "The notepad was not opened.");

        const QString heldStyleSheet = qsl("QWidget { color: #123456; }");
        QVERIFY(host->setProfileStyleSheet(heldStyleSheet));
        QCOMPARE(editor->styleSheet(), heldStyleSheet);
        QCOMPARE(notepad->styleSheet(), heldStyleSheet);
        QVERIFY2(!editor->mCleanResetQueued, "SETUP: the editor already has a clean reset queued, so the assertion below cannot fail.");
        editor->mNeedUpdateData = false;

        host->closeChildren();
        QVERIFY2(!HostDialogs::of(host).mpEditorDialog, "closeChildren() did not release the editor.");
        QVERIFY2(!HostDialogs::of(host).mpNotePad, "closeChildren() did not release the notepad.");
        // Deliberately no event loop turn from here on: the deletions
        // closeChildren() posted are what would end the window being tested,
        // and both dialogs have to still be there for the emits to have
        // something to reach.
        QVERIFY2(editor, "SETUP: the editor was destroyed outright, so nothing could reach it anyway.");
        QVERIFY2(notepad, "SETUP: the notepad was destroyed outright, so nothing could reach it anyway.");

        const QString releasedStyleSheet = qsl("QWidget { color: #654321; }");
        QVERIFY(host->setProfileStyleSheet(releasedStyleSheet));
        QVERIFY(QMetaObject::invokeMethod(host, "signal_editorCleanResetRequested"));
        emit host->signal_itemsChangedByScript();
        emit host->signal_errorConsolePrint(qsl("released editor probe"), QColor(Qt::red), QColor(Qt::black));

        QCOMPARE(editor->styleSheet(), heldStyleSheet);
        QCOMPARE(notepad->styleSheet(), heldStyleSheet);
        QVERIFY2(!editor->mCleanResetQueued, "A released editor was still asked to rebuild its trees.");
        QVERIFY2(!editor->mNeedUpdateData, "A released editor was still told scripts changed its items.");
        QVERIFY2(!editor->mpErrorConsole->model().buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("released editor probe")), "A released editor still printed to its error console.");
    }

    // The toolbar's first map button press makes the profile's map dock,
    // restores the last saved map into it while the map is empty, shows that
    // map at the player's area and docks it on the right.
    void test_toolbarMapperLoadsTheSavedMapAndDocksItOnTheRight()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        mudlet::self()->show();
        buildMapWithPlayerArea(host);
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(host->saveMapFile(QString()), "The map could not be saved for the mapper to restore.");
        host->mpMap->mapClear();
        QVERIFY2(host->mpMap->mpRoomDB->isEmpty(), "SETUP: the map was not cleared, so nothing would be restored.");
        watchMapOpenEvent(host);

        host->showHideOrCreateMapper(true);

        QDockWidget* dock = host->mainConsoleView()->mpDockableMapWidget;
        QVERIFY2(dock, "The mapper dock was not created.");
        dlgMapper* mapper = host->mpMap->mapper();
        QVERIFY2(mapper, "The map was left with no mapper.");
        QCOMPARE(dock->widget(), mapper);
        QVERIFY2(!host->mpMap->mpRoomDB->isEmpty(), "Making the mapper did not restore the saved map.");
        QCOMPARE(mapper->comboBox_showArea->currentText(), mPlayerAreaName);
        QVERIFY2(!dock->isHidden(), "The new map dock was left hidden.");
        QVERIFY2(!mapper->isHidden(), "The new mapper was left hidden inside its dock.");
        QCOMPARE(mudlet::self()->dockWidgetArea(dock), Qt::RightDockWidgetArea);
        QVERIFY(host->mapperShown());
        QVERIFY2(mapOpenEventCountIs(host, 1), "Making the mapper did not raise mapOpenEvent exactly once.");
    }

    // A map that is already loaded is not restored over, but the new mapper
    // still opens on the player's area rather than on the first area it lists.
    void test_toolbarMapperShowsAnAlreadyLoadedMapAtThePlayersArea()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        buildMapWithPlayerArea(host);
        if (QTest::currentTestFailed()) {
            return;
        }

        host->showHideOrCreateMapper(true);

        dlgMapper* mapper = host->mpMap->mapper();
        QVERIFY2(mapper, "The mapper was not created.");
        QCOMPARE(mapper->comboBox_showArea->currentText(), mPlayerAreaName);
    }

    // Once made, the map dock is shown and hidden as a whole: hiding the
    // mapper inside it instead shrinks it to nothing, and a dock closed by its
    // own button counts as not shown even though the mapper in it never was
    // hidden.
    void test_toolbarMapperTogglesItsDock()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        mudlet::self()->show();
        QVERIFY2(!host->mapperShown(), "A profile with no mapper counted its mapper as shown.");

        host->showHideOrCreateMapper(true);
        QPointer<QDockWidget> dock = host->mainConsoleView()->mpDockableMapWidget;
        QVERIFY2(dock, "The mapper dock was not created.");
        dlgMapper* mapper = host->mpMap->mapper();
        QVERIFY(host->mapperShown());

        host->showHideOrCreateMapper(true);
        QVERIFY2(dock->isHidden(), "Toggling a shown mapper did not hide its dock.");
        QVERIFY2(!mapper->isHidden(), "Toggling hid the mapper inside the dock rather than the dock.");
        QVERIFY(!host->mapperShown());

        // A mapper hidden on its own comes back with its dock
        mapper->hide();
        host->showHideOrCreateMapper(true);
        QVERIFY2(!dock->isHidden(), "Toggling a hidden mapper did not show its dock.");
        QVERIFY2(!mapper->isHidden(), "Toggling the dock back left the mapper inside it hidden.");
        QVERIFY(host->mapperShown());

        // The dock is what counts, not the mapper in it
        mapper->hide();
        QVERIFY2(host->mapperShown(), "A mapper hidden inside a dock that is showing counted as not shown.");
        mapper->show();

        dock->close();
        QVERIFY2(!host->mapperShown(), "A map dock closed by its own button counted as shown.");
        host->showHideOrCreateMapper(true);
        QCOMPARE(host->mainConsoleView()->mpDockableMapWidget.data(), dock.data());
        QVERIFY2(!dock->isHidden(), "Toggling did not bring back a map dock closed by its own button.");
        QVERIFY(host->mapperShown());
    }

    // A mapper embedded by a script has no dock of its own, so the toolbar
    // shows and hides the mapper itself instead of making a dock.
    void test_toolbarMapperTogglesAnEmbeddedMapperItself()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        mudlet::self()->show();
        auto [created, message] = host->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        dlgMapper* mapper = host->mpMap->mapper();
        QVERIFY2(mapper, "The embedded mapper was not made the map's mapper.");
        QVERIFY(host->mapperShown());

        host->showHideOrCreateMapper(true);
        QVERIFY2(mapper->isHidden(), "Toggling a shown embedded mapper did not hide it.");
        QVERIFY(!host->mapperShown());
        QVERIFY2(!host->mainConsoleView()->mpDockableMapWidget, "Toggling an embedded mapper made a map dock.");

        host->showHideOrCreateMapper(true);
        QVERIFY2(!mapper->isHidden(), "Toggling a hidden embedded mapper did not show it.");
        QVERIFY(host->mapperShown());
    }

    // Loading a map redraws the mapper from the profile's settings, shows it
    // and moves it to the player's area; a load that fails leaves the mapper
    // showing the map that was already loaded. loadMapFile() makes the mapper
    // itself when there is none.
    void test_loadingAMapRedrawsAndShowsTheMapper()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        const QString mapFileName = qsl("hostWidgetDecoupling.dat");
        buildMapWithPlayerArea(host);
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(host->saveMapFile(mapFileName), "The map could not be saved under a name.");
        QVERIFY2(host->saveMapFile(QString()), "The map could not be saved as the profile's latest.");
        host->mpMap->mapClear();
        QVERIFY2(!host->mpMap->mapper(), "SETUP: the profile already has a mapper.");
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("mapLoadEvents = {}\n"
                                                                       "for _, name in ipairs({'mapOpenEvent', 'sysMapWindowOpened', 'sysMapLoaded'}) do\n"
                                                                       "  registerAnonymousEventHandler(name, function(event) mapLoadEvents[#mapLoadEvents + 1] = event end)\n"
                                                                       "end")));
        const auto mapLoadEventsAre = [host](const QString& expected) {
            return host->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(table.concat(mapLoadEvents, ',') == '%1')").arg(expected));
        };

        QVERIFY2(host->loadMapFile(mapFileName), "Loading the saved map failed.");
        QVERIFY2(mapLoadEventsAre(qsl("mapOpenEvent,sysMapWindowOpened,sysMapLoaded")), "The first load did not open the map window and then raise sysMapLoaded once.");
        QVERIFY2(host->mainConsoleView()->mpDockableMapWidget, "Loading a map with no mapper did not make one.");
        dlgMapper* mapper = host->mpMap->mapper();
        QVERIFY2(mapper, "Loading a map left the map with no mapper.");
        QCOMPARE(mapper->comboBox_showArea->currentText(), mPlayerAreaName);

        // T2DMap::init() is what copies the room size across from the profile
        mapper->comboBox_showArea->setCurrentIndex(mapper->comboBox_showArea->findText(mFirstAreaName));
        host->mRoomSize = 4.5;
        mapper->hide();
        QVERIFY2(host->loadMapFile(mapFileName), "Loading the saved map again failed.");
        QVERIFY2(mapLoadEventsAre(qsl("mapOpenEvent,sysMapWindowOpened,sysMapLoaded,sysMapLoaded")), "Loading into the existing mapper did not raise sysMapLoaded alone.");
        QCOMPARE(mapper->comboBox_showArea->currentText(), mPlayerAreaName);
        QCOMPARE(mapper->mp2dMap->rSize, 4.5);
        QVERIFY2(!mapper->isHidden(), "Loading a map left the mapper hidden.");

        host->mRoomSize = 5.5;
        mapper->hide();
        QVERIFY2(!host->loadMapFile(qsl("noSuchMap.dat")), "Loading a map that does not exist succeeded.");
        QVERIFY2(mapLoadEventsAre(qsl("mapOpenEvent,sysMapWindowOpened,sysMapLoaded,sysMapLoaded")), "A failed load raised an event.");
        QVERIFY2(!host->mpMap->mpRoomDB->isEmpty(), "A failed load lost the map that was loaded.");
        QCOMPARE(mapper->mp2dMap->rSize, 5.5);
        QVERIFY2(!mapper->isHidden(), "A failed load left the mapper hidden.");
        QVERIFY(mapper->comboBox_showArea->findText(mPlayerAreaName) != -1);

        // Host::loadMap() is what a profile runs as it starts
        host->mRoomSize = 6.5;
        mapper->hide();
        host->mpMap->mapClear();
        host->loadMap();
        QVERIFY2(!host->mpMap->mpRoomDB->isEmpty(), "loadMap() did not restore the profile's latest map.");
        QVERIFY2(mapLoadEventsAre(qsl("mapOpenEvent,sysMapWindowOpened,sysMapLoaded,sysMapLoaded,sysMapLoaded")), "The load a profile runs as it starts did not raise sysMapLoaded once.");
        QCOMPARE(mapper->comboBox_showArea->currentText(), mPlayerAreaName);
        QCOMPARE(mapper->mp2dMap->rSize, 6.5);
        QVERIFY2(!mapper->isHidden(), "loadMap() left the mapper hidden.");
    }

    // The map settings reach whichever mapper is drawing the map, which is not
    // always one in the profile's map dock: here a script embedded it.
    void test_mapSettingsReachTheMapperDrawingTheMap()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        host->setLargeAreaExitArrows(true);
        host->setMapperPanelVisible(false);
        QVERIFY(host->getLargeAreaExitArrows());

        auto [created, message] = host->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        QVERIFY2(!host->mainConsoleView()->mpDockableMapWidget, "SETUP: the profile has a map dock, so its mapper could be reached without going through the map.");
        dlgMapper* mapper = host->mpMap->mapper();
        QVERIFY2(mapper, "The embedded mapper was not made the map's mapper.");
        QVERIFY(mapper->mp2dMap->mLargeAreaExitArrows);

        host->setLargeAreaExitArrows(false);
        QVERIFY2(!mapper->mp2dMap->mLargeAreaExitArrows, "Turning the large area exit arrows off did not reach the mapper drawing the map.");
        host->setLargeAreaExitArrows(true);
        QVERIFY2(mapper->mp2dMap->mLargeAreaExitArrows, "Turning the large area exit arrows on did not reach the mapper drawing the map.");
        host->setMapperPanelVisible(true);
        QVERIFY2(!mapper->widget_panel->isHidden(), "Showing the mapper panel did not reach the mapper drawing the map.");
        host->setMapperPanelVisible(false);
        QVERIFY2(mapper->widget_panel->isHidden(), "Hiding the mapper panel did not reach the mapper drawing the map.");
    }

    // What the game sent that the closing profile never read would make its close a reset, which on Windows
    // loses the line sent just before it. Linux still delivers that line, so what is checked is how the
    // connection ends, and that the line is on the wire (written by the drain or the flush) before the event
    // loop could write it. A raw listener, as Qt reports a reset as the same RemoteHostClosedError as a clean
    // close.
    void test_closingAPlainConnectionWithUnreadDataEndsItCleanly()
    {
#if !defined(Q_OS_LINUX)
        QSKIP("needs Linux: SIOCOUTQ, and telling a reset from a clean close on a raw socket");
#else
        const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
        QVERIFY(listener != -1);
        int game = -1;
        const auto closeSockets = qScopeGuard([&listener, &game]() {
            ::close(listener);
            if (game != -1) {
                ::close(game);
            }
        });
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t addressLength = sizeof(address);
        QVERIFY(::bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
        QVERIFY(::listen(listener, 1) == 0);
        QVERIFY(::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &addressLength) == 0);

        startProfile(mHostname, qsl("127.0.0.1"), QString::number(ntohs(address.sin_port)));
        if (QTest::currentTestFailed()) {
            return;
        }
        Host* host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        pollfd pending{listener, POLLIN, 0};
        QVERIFY2(::poll(&pending, 1, 5000) == 1, "The profile's connection never reached the listener.");
        game = ::accept(listener, nullptr, nullptr);
        QVERIFY(game != -1);
        QVERIFY(::fcntl(game, F_SETFL, ::fcntl(game, F_GETFL) | O_NONBLOCK) == 0);

        // From here until the close, no event loop turn, so that the profile has not read this
        const QByteArray welcome("Welcome, unread.\n");
        QCOMPARE(::send(game, welcome.constData(), welcome.size(), 0), static_cast<ssize_t>(welcome.size()));
        // Acknowledged, so in the profile's receive buffer
        int unacknowledged = -1;
        int queryError = 0;
        for (const QDeadlineTimer deadline(5000); !deadline.hasExpired();) {
            if (::ioctl(game, SIOCOUTQ, &unacknowledged) != 0) {
                queryError = errno;
                break;
            }
            if (unacknowledged == 0) {
                break;
            }
            std::this_thread::sleep_for(1ms);
        }
        QVERIFY2(queryError == 0, qPrintable(qsl("SIOCOUTQ failed: %1").arg(QString::fromLatin1(::strerror(queryError)))));
        QVERIFY2(unacknowledged == 0, qPrintable(qsl("The welcome never reached the profile: %1 bytes still unacknowledged.").arg(unacknowledged)));
        QVERIFY2(!host->mainConsoleModel().buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("Welcome, unread")),
                 "The profile read the welcome before the close, so nothing was left unread for it to drain.");
        host->send(qsl("last"), false, true);
        host->closeChildren();

        // Still no event loop turn: it would write anything the close left buffered and finish a pending close,
        // hiding a missing write
        QByteArray received;
        int endedWith = -1;
        char chunk[4096];
        pollfd readable{game, POLLIN, 0};
        for (const QDeadlineTimer deadline(5000); endedWith == -1 && !deadline.hasExpired();) {
            const int ready = ::poll(&readable, 1, static_cast<int>(deadline.remainingTime()));
            if (ready < 0 && errno != EINTR) {
                endedWith = errno;
            } else if (ready > 0) {
                const ssize_t got = ::recv(game, chunk, sizeof(chunk), 0);
                if (got > 0) {
                    received.append(chunk, got);
                } else if (got == 0 || (errno != EAGAIN && errno != EINTR)) {
                    endedWith = got == 0 ? 0 : errno;
                }
            }
        }
        const QString outcome = qsl("the connection %1; the game got: %2")
                                        .arg(endedWith == -1  ? qsl("was still open")
                                             : endedWith == 0 ? qsl("ended cleanly")
                                                              : qsl("ended with %1").arg(QString::fromLatin1(::strerror(endedWith))),
                                             QString::fromLatin1(received.toHex(' ')));
        QVERIFY2(endedWith == 0, qPrintable(qsl("Not a clean close: %1").arg(outcome)));
        QVERIFY2(received.contains("last"), qPrintable(qsl("The line sent before the close never arrived: %1").arg(outcome)));
#endif
    }

    void cleanup()
    {
        delete mpServer;
        mpServer = nullptr;
        delete mudlet::self();
        deleteProfileDirectory(mHostname);
        deleteProfileDirectory(mSecondHostname);
    }

    // Utility function to manually start a profile like a user would do via the
    // GUI
    void startProfile(const QString& hostname, const QString& address, const QString& port)
    {
        auto host = TestProfile::create(hostname, address, port);
        if (!host) {
            QFAIL("No active host available for the test.");
        }

        QSignalSpy spy2(&(host->mTelnet), &cTelnet::signal_connected);
        if (!spy2.wait(2s)) {
            QFAIL("Could not connect with the host.");
        }
    }

    // Utility function producing the smallest package archive that installs: a
    // zip holding one Mudlet package XML with nothing in it. An archive with no
    // package XML at all is refused (it would install nowhere and could never be
    // uninstalled), so the dialog wiring this test is about needs a real one.
    // paddingBytes adds an uncompressed filler entry, to make the archive file at least that large.
    bool writePackageArchive(const QString& path, const QString& packageName, const qint64 paddingBytes = 0)
    {
        static const char packageXml[] = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                         "<!DOCTYPE MudletPackage>\n"
                                         "<MudletPackage version=\"1.001\">\n"
                                         "<TriggerPackage /><TimerPackage /><AliasPackage /><ActionPackage />\n"
                                         "<ScriptPackage /><KeyPackage /><VariablePackage><HiddenVariables /></VariablePackage>\n"
                                         "</MudletPackage>\n";

        int errorCode = 0;
        zip* archive = zip_open(path.toUtf8().constData(), ZIP_CREATE | ZIP_TRUNCATE, &errorCode);
        if (!archive) {
            return false;
        }
        // sizeof - 1 to leave the terminating null out of the archived file
        zip_source* source = zip_source_buffer(archive, packageXml, sizeof(packageXml) - 1, 0);
        if (!source || zip_file_add(archive, qsl("%1.xml").arg(packageName).toUtf8().constData(), source, ZIP_FL_ENC_UTF_8) < 0) {
            zip_source_free(source);
            zip_discard(archive);
            return false;
        }
        // zip_source_buffer() does not copy, so this must outlive zip_close()
        const QByteArray padding(paddingBytes, '\0');
        if (paddingBytes > 0) {
            zip_source* paddingSource = zip_source_buffer(archive, padding.constData(), static_cast<zip_uint64_t>(padding.size()), 0);
            const zip_int64_t index = paddingSource ? zip_file_add(archive, "padding.bin", paddingSource, ZIP_FL_ENC_UTF_8) : -1;
            if (index < 0 || zip_set_file_compression(archive, static_cast<zip_uint64_t>(index), ZIP_CM_STORE, 0) < 0) {
                if (index < 0) {
                    zip_source_free(paddingSource);
                }
                zip_discard(archive);
                return false;
            }
        }
        return zip_close(archive) == 0;
    }

    // Utility function
    void deleteProfileDirectory(const QString& profileName) { TestProfile::removeProfileDirectory(profileName); }

private:
    // The player's area sorts after the other one, which is what the mapper
    // lists first, so showing it is a choice the mapper had to make.
    // A failed check here returns only from this helper, so callers must stop
    // on QTest::currentTestFailed() before using the map.
    void buildMapWithPlayerArea(Host* host) const
    {
        TMap* map = host->mpMap.data();
        TRoomDB* roomDB = map->mpRoomDB.get();
        QVERIFY(roomDB->addArea(mFirstAreaName) > 0);
        const int playerAreaId = roomDB->addArea(mPlayerAreaName);
        QVERIFY(playerAreaId > 0);
        QVERIFY(map->addRoom(1));
        QVERIFY(map->setRoomArea(1, playerAreaId));
        map->mRoomIdHash[map->mProfileName] = 1;
        map->setDefaultAreaShown(false);
    }

    void watchMapOpenEvent(Host* host) const
    {
        host->getLuaInterpreter()->compileAndExecuteScript(qsl("mapOpenSeen = 0\n"
                                                               "registerAnonymousEventHandler('mapOpenEvent', function() mapOpenSeen = mapOpenSeen + 1 end)"));
    }

    bool mapOpenEventCountIs(Host* host, const int expected) const { return host->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(mapOpenSeen == %1)").arg(expected)); }
};

#include "HostWidgetDecouplingTest.moc"
MUDLET_GROUPED_TEST_MAIN(HostWidgetDecouplingTest)

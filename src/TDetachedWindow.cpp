/***************************************************************************
 *   Copyright (C) 2025 by Mike Conley - mike.conley@stickmud.com          *
 *   Copyright (C) 2026 by Stephen Lyons - slysven1@pm.me                  *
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

#include "TDetachedWindow.h"
#include "TMainConsole.h"
#include "TTabBar.h"
#include "TDebug.h"
#include "Host.h"
#include "HostDialogs.h"
#include "HostManager.h"
#include "mudlet.h"
#include "MudletApp.h"
#include "MudletMedia.h"
#include "widgetutils.h"
#include "utils.h"
#include "dlgMapper.h"
#include "TRoomDB.h"
#include "TMap.h"
#include "ToolBarOverflow.h"
#include "dlgProfilePreferences.h"
#include "dlgNotepad.h"
#include "dlgPackageManager.h"
#include "dlgModuleManager.h"
#include "dlgTriggerEditor.h"
#include <QResizeEvent>
#include <QVBoxLayout>
#include <QMenuBar>
#include <QAction>
#include <QMenu>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QHideEvent>
#include <QMimeData>
#include <QSettings>
#include <QScreen>
#include <QApplication>
#include <QToolBar>
#include <QToolButton>
#include <QTimer>
#include <QIcon>
#include <QAbstractSocket>
#include <QLabel>
#include <QSet>
#include <QStackedWidget>
#include <QSizePolicy>
#include <QWidget>
#include <QWindowStateChangeEvent>
#include <QDockWidget>
#include <QDesktopServices>
#include <QUrl>
#include <chrono>

using namespace std::chrono_literals;

namespace {
// Qt reads a "&" in a menu item's text as a mnemonic, and a profile name or window title may hold one
QString menuItemSafe(const QString& text)
{
    return QString(text).replace(QLatin1Char('&'), QLatin1String("&&"));
}
} // namespace

// Deliberately parentless: a QWidget parent on a top-level window gives it a
// QWindow transient parent, and Windows implements that as native window
// ownership - an owned window is pinned above its owner forever, so clicking the
// main window focuses it without ever bringing it to the front. Qt's xcb plugin
// sets no WM_TRANSIENT_FOR for it, so it does not reproduce on Linux.
// Since nothing owns the window now, mudlet::closeEvent() closing it is what
// keeps it from outliving the application.
TDetachedWindow::TDetachedWindow(const QString& profileName, TMainConsole* console, bool toolbarVisible)
: QMainWindow(nullptr)
, mCurrentProfileName(profileName)
{
    // Add the initial profile
    mProfileConsoleMap[profileName] = console;

    setupUI();
    createToolBar();
    createMenus();
    restoreWindowGeometry();

    if (auto* media = MudletMedia::self()) {
        showMuteState();
        connect(media, &MudletMedia::signal_muteSet, this, &TDetachedWindow::showMuteState);
    }

    // Set initial toolbar visibility based on main window state
    setToolBarVisibility(toolbarVisible);

    // Set window properties
    //: This is the title of a Mudlet window which was detached from the main Mudlet window, and %1 is the name of the profile.
    setWindowTitle(tr("Mudlet - %1 (Detached)").arg(profileName));
    setWindowIcon(mudlet::self()->windowIcon());
    setAttribute(Qt::WA_DeleteOnClose);
    setAcceptDrops(true);

    // Update toolbar state and window title for this profile
    updateToolBarActions();
    updateWindowTitle();

    // Initialize the window menu
    updateWindowMenu();
}

TDetachedWindow::~TDetachedWindow()
{
    // Set flag to prevent event handlers from accessing potentially invalid data
    mIsBeingDestroyed = true;

    // Immediately remove all references to this window from the main mudlet window
    if (auto mudletInstance = mudlet::self()) {
        auto& detachedWindowsMap = const_cast<QMap<QString, QPointer<TDetachedWindow>>&>(mudletInstance->getDetachedWindows());
        auto it = detachedWindowsMap.begin();
        while (it != detachedWindowsMap.end()) {
            if (it.value().data() == this) {
                it = detachedWindowsMap.erase(it);
            } else {
                ++it;
            }
        }

        // Update multi-view controls since detached windows changed
        mudletInstance->updateMultiViewControls();
    }

    // Clean up any docked widgets and restore main mappers
    for (auto&& [key, dockWidget] : mDockWidgetMap.asKeyValueRange()) {
        if (dockWidget) {
            // If this is a map dock widget, restore the main mapper
            if (key.startsWith("map_")) {
                QString profileName = key.mid(4); // Remove "map_" prefix
                if (auto pHostManager = HostManager::self()) {
                    if (auto pHost = pHostManager->getHost(profileName)) {
                        pHost->restoreOwnMapper();
                    }
                }
            }

            dockWidget->deleteLater();
        }
    }

    mDockWidgetMap.clear();

    if (mpMapDockWidget) {
        // Restore main mapper if this detached window had an active map
        if (!mCurrentProfileName.isEmpty()) {
            if (auto pHostManager = HostManager::self()) {
                if (auto pHost = pHostManager->getHost(mCurrentProfileName)) {
                    pHost->restoreOwnMapper();
                }
            }
        }

        mpMapDockWidget->deleteLater();
        mpMapDockWidget = nullptr;
    }
}

void TDetachedWindow::setupUI()
{
    auto centralWidget = new QWidget(this);
    setCentralWidget(centralWidget);

    mpMainLayout = new QVBoxLayout(centralWidget);
    mpMainLayout->setContentsMargins(0, 0, 0, 0);
    mpMainLayout->setSpacing(0);

    // Create a tab bar to show the profile names and allow reattachment
    mpTabBar = new TTabBar(centralWidget);
    mpTabBar->setTabsClosable(true);
    mpTabBar->setMovable(true);

    // Inherit font from main window's tab bar to ensure consistency
    if (auto mudletInstance = mudlet::self()) {
        if (mudletInstance->mpTabBar) {
            mpTabBar->setFont(mudletInstance->mpTabBar->font());
        }
    }

    // Add initial tab for the first profile
    if (!mCurrentProfileName.isEmpty()) {
        QString displayText = mCurrentProfileName;

        // Apply CDC identifier prefix if debug mode is active
        if (TDebug::smDebugMode) {
            auto pHostManager = HostManager::self();
            if (pHostManager) {
                Host* pHost = pHostManager->getHost(mCurrentProfileName);

                if (pHost) {
                    QString debugTag = TDebug::getTag(pHost);

                    if (!debugTag.isEmpty()) {
                        displayText = debugTag + mCurrentProfileName;
                    }
                }
            }
        }

        mpTabBar->addTab(displayText);
        mpTabBar->setTabData(0, mCurrentProfileName);
    }

    // Across the whole window, so the hairline the tabs stand on does; the first name's inset is the tab's own
    mpMainLayout->addWidget(mpTabBar);

    // Create a stacked widget to hold multiple consoles
    mpConsoleContainer = new QStackedWidget(centralWidget);
    mpMainLayout->addWidget(mpConsoleContainer);

    // Add the initial console
    if (!mCurrentProfileName.isEmpty() && mProfileConsoleMap.contains(mCurrentProfileName)) {
        auto console = mProfileConsoleMap[mCurrentProfileName];

        if (console) {
            mpConsoleContainer->addWidget(console);
            mpConsoleContainer->setCurrentWidget(console);
            console->show();
        }
    }

    updateTabIndicator(0); // Set initial connection status

    // Connect signals
    connect(mpTabBar, &TTabBar::tabDetachRequested, this, &TDetachedWindow::onReattachAction);
    connect(mpTabBar, &QTabBar::tabCloseRequested, this, &TDetachedWindow::closeProfileByIndex);
    connect(mpTabBar, &QTabBar::currentChanged, this, &TDetachedWindow::slot_tabChanged);
    connect(mpTabBar, &QTabBar::tabMoved, this, &TDetachedWindow::slot_tabMoved);

    // Connect double-click to reattach
    connect(mpTabBar, &QTabBar::tabBarDoubleClicked, this, &TDetachedWindow::onReattachAction);

    // Connect context menu for right-click reattach
    mpTabBar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mpTabBar, &QWidget::customContextMenuRequested, this, &TDetachedWindow::showTabContextMenu);
}

void TDetachedWindow::createMenus()
{
    auto pMudlet = mudlet::self();
    if (!pMudlet) {
        return;
    }

    // No mnemonic ("&") on any of the menu titles below: QMenuBar grabs one as a
    // window shortcut, where it lands on the Alt+<letter> shortcut of a menu
    // action - "&Window" on Close profile's Alt+W, say, which is its Windows and
    // Linux binding. Qt then alternates between the two, one press only warning
    // ("QAction::event: Ambiguous shortcut overload") while the next opens the
    // menu, so the shortcut looks dead. Picking other letters is no defence, since
    // the shortcuts are user-assignable. The item mnemonics below are safe: they
    // only apply while their menu is open, so they never reach QShortcutMap.

    // Games menu with connection actions - matches main window order
    //: This is the name of a menu in the menubar of a detached Mudlet window. Please do not add an "&" to the translation: it would become a keyboard shortcut for the whole window and stop one of the window's other shortcuts from working.
    auto gamesMenu = menuBar()->addMenu(tr("Games"));

    //: This is an item in the "Games" menu in the menubar of a detached Mudlet window.
    mpMenuConnectAction = new QAction(tr("&Play"), this);
    //: This explains the "Play" item in the "Games" menu in the menubar of a detached Mudlet window.
    mpMenuConnectAction->setStatusTip(tr("Configure connection details of, and make a connection to, game servers."));
    connect(mpMenuConnectAction, &QAction::triggered, this, &TDetachedWindow::slot_showConnectionDialog);
    gamesMenu->addAction(mpMenuConnectAction);

    gamesMenu->addSeparator();

    //: This is an item in the "Games" menu in the menubar of a detached Mudlet window.
    mpMenuDisconnectAction = new QAction(tr("&Disconnect"), this);
    //: This explains the "Disconnect" item in the "Games" menu in the menubar of a detached Mudlet window.
    mpMenuDisconnectAction->setStatusTip(tr("Disconnect from the current game server."));
    connect(mpMenuDisconnectAction, &QAction::triggered, this, &TDetachedWindow::slot_disconnectProfile);
    gamesMenu->addAction(mpMenuDisconnectAction);

    //: This is an item in the "Games" menu in the menubar of a detached Mudlet window.
    mpMenuReconnectAction = new QAction(tr("&Reconnect"), this);
    //: This explains the "Reconnect" item in the "Games" menu in the menubar of a detached Mudlet window.
    mpMenuReconnectAction->setStatusTip(tr("Disconnect and then reconnect to the current game server."));
    connect(mpMenuReconnectAction, &QAction::triggered, this, &TDetachedWindow::slot_reconnectProfile);
    gamesMenu->addAction(mpMenuReconnectAction);

    gamesMenu->addSeparator();

    //: This is an item in the "Games" menu in the menubar of a detached Mudlet window. Its "&" letter must differ from the other items in that menu.
    auto exportToMudletWebAction = new QAction(tr("&Export profile…"), this);
    //: This explains the "Export profile" item in the "Games" menu in the menubar of a detached Mudlet window. Mudlet Web is the browser version of Mudlet.
    exportToMudletWebAction->setStatusTip(tr(
            "Save this profile - settings, triggers, aliases, scripts, packages, modules and map - into one .zip file that Mudlet on another computer, Mudlet Web or Mudlet for Android can import."));
    connect(exportToMudletWebAction, &QAction::triggered, this, &TDetachedWindow::slot_exportToMudletWeb);
    gamesMenu->addAction(exportToMudletWebAction);

    //: This is an item in the "Games" menu in the menubar of a detached Mudlet window.
    mpMenuCloseProfileAction = new QAction(tr("&Close Profile"), this);
    //: This explains the "Close Profile" item in the "Games" menu in the menubar of a detached Mudlet window.
    mpMenuCloseProfileAction->setStatusTip(tr("Close the current profile"));
    connect(mpMenuCloseProfileAction, &QAction::triggered, this, &TDetachedWindow::slot_closeCurrentProfile);
    gamesMenu->addAction(mpMenuCloseProfileAction);

    //: This is an item in the "Games" menu in the menubar of a detached Mudlet window.
    auto closeApplicationAction = new QAction(tr("Close &Mudlet"), this);
    //: This explains the "Close Mudlet" item in the "Games" menu in the menubar of a detached Mudlet window.
    closeApplicationAction->setStatusTip(tr("Close the entire Mudlet application"));
    connect(closeApplicationAction, &QAction::triggered, pMudlet, &QWidget::close);
    gamesMenu->addAction(closeApplicationAction);

    // Toolbox menu with all scripting tools - matches main window order
    //: This is the name of a menu in the menubar of a detached Mudlet window. Please do not add an "&" to the translation: it would become a keyboard shortcut for the whole window and stop one of the window's other shortcuts from working.
    auto toolboxMenu = menuBar()->addMenu(tr("Toolbox"));

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuScriptEditorAction = new QAction(tr("&Script editor"), this);
    //: This explains the "Script editor" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuScriptEditorAction->setStatusTip(tr("Opens the Editor for the different types of things that can be scripted by the user."));
    connect(mpMenuScriptEditorAction, &QAction::triggered, this, &TDetachedWindow::slot_showTriggerDialog);
    toolboxMenu->addAction(mpMenuScriptEditorAction);

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window. Its "&" letter must differ from the other items in that menu, "Package exporter" among them.
    mpMenuShowErrorsAction = new QAction(tr("Show &errors"), this);
    //: This explains the "Show errors" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuShowErrorsAction->setStatusTip(tr("Show errors from scripts that you have running"));
    connect(mpMenuShowErrorsAction, &QAction::triggered, this, [this]() {
        showScriptEditorDialog([](dlgTriggerEditor* pEditor) {
            pEditor->mpErrorConsole->setVisible(true);
        });
    });
    toolboxMenu->addAction(mpMenuShowErrorsAction);

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window. Its "&" letter must differ from the other items in that menu, "Module manager" among them.
    mpMenuShowMapAction = new QAction(tr("Show &map"), this);
    //: This explains the "Show map" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuShowMapAction->setStatusTip(tr("Show or hide the game map."));
    connect(mpMenuShowMapAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleMap);
    connect(toolboxMenu, &QMenu::aboutToShow, this, &TDetachedWindow::slot_updateShowMapActionText);
    // The profile's setting can change from the main window or a script, so the checkmark is read when the menu opens
    connect(toolboxMenu, &QMenu::aboutToShow, this, [this]() {
        if (Host* pHost = HostManager::self() ? HostManager::self()->getHost(mCurrentProfileName) : nullptr) {
            mpMenuCompactInputLineAction->setChecked(pHost->getCompactInputLine());
        }
    });
    toolboxMenu->addAction(mpMenuShowMapAction);

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuCompactInputLineAction = new QAction(tr("Compact &input line"), this);
    //: This explains the "Compact input line" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuCompactInputLineAction->setStatusTip(tr("Hide / show the search area and buttons at the bottom of the screen."));
    mpMenuCompactInputLineAction->setCheckable(true);
    mpMenuCompactInputLineAction->setObjectName(qsl("menuCompactInputLine"));
    connect(mpMenuCompactInputLineAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleCompactInputLine);
    toolboxMenu->addAction(mpMenuCompactInputLineAction);

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuNotepadAction = new QAction(tr("&Notepad"), this);
    //: This explains the "Notepad" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuNotepadAction->setStatusTip(tr("Opens a free form text editor window for this profile that is saved between sessions."));
    connect(mpMenuNotepadAction, &QAction::triggered, this, &TDetachedWindow::slot_showNotesDialog);
    toolboxMenu->addAction(mpMenuNotepadAction);

    toolboxMenu->addSeparator();

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuPackageManagerAction = new QAction(tr("&Package manager"), this);
    //: This explains the "Package manager" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuPackageManagerAction->setStatusTip(tr("Install and remove collections of Mudlet lua items (packages)."));
    connect(mpMenuPackageManagerAction, &QAction::triggered, this, &TDetachedWindow::slot_showPackageManagerDialog);
    toolboxMenu->addAction(mpMenuPackageManagerAction);

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window. Its "&" letter must differ from the other items in that menu, "Show map" among them.
    mpMenuModuleManagerAction = new QAction(tr("M&odule manager"), this);
    //: This explains the "Module manager" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuModuleManagerAction->setStatusTip(tr("Install and remove (share- & sync-able) collections of Mudlet lua items (modules)."));
    connect(mpMenuModuleManagerAction, &QAction::triggered, this, &TDetachedWindow::slot_showModuleManagerDialog);
    toolboxMenu->addAction(mpMenuModuleManagerAction);

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window. Its "&" letter must differ from the other items in that menu, "Show errors" among them.
    auto packageExporterAction = new QAction(tr("Package e&xporter"), this);
    //: This explains the "Package exporter" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    packageExporterAction->setStatusTip(tr("Gather and bundle up collections of Mudlet Lua items and other resources into a module."));
    connect(packageExporterAction, &QAction::triggered, this, &TDetachedWindow::slot_showPackageExporterDialog);
    toolboxMenu->addAction(packageExporterAction);

    toolboxMenu->addSeparator();

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    auto replayAction = new QAction(tr("Load &replay"), this);
    //: This explains the "Load replay" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    replayAction->setStatusTip(tr("Load a previously saved game session that can be used to test Mudlet lua systems (off-line!)."));
    connect(replayAction, &QAction::triggered, this, &TDetachedWindow::slot_showReplayDialog);
    toolboxMenu->addAction(replayAction);

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuToggleReplayAction = new QAction(tr("Record replay"), this);
    //: This explains the "Record replay" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuToggleReplayAction->setStatusTip(tr("Toggle recording of replays."));
    connect(mpMenuToggleReplayAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleReplay);
    toolboxMenu->addAction(mpMenuToggleReplayAction);

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuToggleLoggingAction = new QAction(tr("Record log"), this);
    //: This explains the "Record log" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuToggleLoggingAction->setStatusTip(tr("Toggle logging facilities."));
    connect(mpMenuToggleLoggingAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleLogging);
    toolboxMenu->addAction(mpMenuToggleLoggingAction);

    //: This is an item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuToggleEmergencyStopAction = new QAction(tr("Emergency stop"), this);
    //: This explains the "Emergency stop" item in the "Toolbox" menu in the menubar of a detached Mudlet window.
    mpMenuToggleEmergencyStopAction->setStatusTip(tr("Toggle all triggers, aliases, timers, etc. on or off"));
    connect(mpMenuToggleEmergencyStopAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleEmergencyStop);
    toolboxMenu->addAction(mpMenuToggleEmergencyStopAction);

    // Options menu - matches main window order
    //: This is the name of a menu in the menubar of a detached Mudlet window. Please do not add an "&" to the translation: it would become a keyboard shortcut for the whole window and stop one of the window's other shortcuts from working.
    auto optionsMenu = menuBar()->addMenu(tr("Options"));
    mpOptionsMenu = optionsMenu;

    //: This is an item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuPreferencesAction = new QAction(tr("&Preferences"), this);
    //: This explains the "Preferences" item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuPreferencesAction->setStatusTip(tr("Configure settings for the Mudlet application globally and for the current profile."));
    connect(mpMenuPreferencesAction, &QAction::triggered, this, &TDetachedWindow::slot_showPreferencesDialog);
    optionsMenu->addAction(mpMenuPreferencesAction);

    //: This is an item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuToggleTimeStampAction = new QAction(tr("&Timestamps"), this);
    //: This explains the "Timestamps" item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuToggleTimeStampAction->setStatusTip(tr("Toggle time stamps on the main console."));
    mpMenuToggleTimeStampAction->setCheckable(true);
    mpMenuToggleTimeStampAction->setObjectName(qsl("menuToggleTimeStamps"));
    // A script, the console button or the shortcut can change it, so the checkmark is read when the menu opens
    connect(optionsMenu, &QMenu::aboutToShow, this, &TDetachedWindow::syncTimeStampAction);
    connect(mpMenuToggleTimeStampAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleTimeStamp);
    optionsMenu->addAction(mpMenuToggleTimeStampAction);

    optionsMenu->addSeparator();

    //: This is an item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuMuteMediaAction = new QAction(tr("Mute all media"), this);
    //: This explains the "Mute all media" item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuMuteMediaAction->setStatusTip(tr("Mutes all media played."));
    mpMenuMuteMediaAction->setCheckable(true);
    mpMenuMuteMediaAction->setObjectName(qsl("menuMuteMedia"));
    connect(mpMenuMuteMediaAction, &QAction::triggered, this, &TDetachedWindow::slot_muteMedia);
    optionsMenu->addAction(mpMenuMuteMediaAction);

    //: This is an item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuMuteAPIAction = new QAction(tr("Mute sounds from Mudlet (triggers, scripts, etc.)"), this);
    //: This explains the "Mute sounds from Mudlet (triggers, scripts, etc.)" item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuMuteAPIAction->setStatusTip(tr("Mutes media played by the Lua API and scripts."));
    mpMenuMuteAPIAction->setCheckable(true);
    mpMenuMuteAPIAction->setObjectName(qsl("menuMuteAPI"));
    connect(mpMenuMuteAPIAction, &QAction::triggered, this, &TDetachedWindow::slot_muteAPI);
    optionsMenu->addAction(mpMenuMuteAPIAction);

    //: This is an item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuMuteGameAction = new QAction(tr("Mute sounds from the game (MCMP, MSP)"), this);
    //: This explains the "Mute sounds from the game (MCMP, MSP)" item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuMuteGameAction->setStatusTip(tr("Mutes media played by the game (MCMP, MSP)."));
    mpMenuMuteGameAction->setCheckable(true);
    mpMenuMuteGameAction->setObjectName(qsl("menuMuteGame"));
    connect(mpMenuMuteGameAction, &QAction::triggered, this, &TDetachedWindow::slot_muteGame);
    optionsMenu->addAction(mpMenuMuteGameAction);

    //: This is an item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuSilenceSpeechAction = new QAction(tr("Silence speech"), this);
    //: This explains the "Silence speech" item in the "Options" menu in the menubar of a detached Mudlet window.
    mpMenuSilenceSpeechAction->setStatusTip(tr("Stops text-to-speech, script announcements and the reading of incoming text until this is turned off again."));
    mpMenuSilenceSpeechAction->setCheckable(true);
    mpMenuSilenceSpeechAction->setChecked(TLuaInterpreter::speechSilenced());
    mpMenuSilenceSpeechAction->setObjectName(qsl("menuSilenceSpeech"));
    connect(mpMenuSilenceSpeechAction, &QAction::triggered, mudlet::self(), &mudlet::slot_toggleSpeechSilenced);
    connect(mudlet::self(), &mudlet::signal_speechSilencedChanged, mpMenuSilenceSpeechAction, &QAction::setChecked);
    optionsMenu->addAction(mpMenuSilenceSpeechAction);

    // Window menu - matches main window order (except reattach vs detach)
    //: This is the name of a menu in the menubar of a detached Mudlet window. Please do not add an "&" to the translation: it would become a keyboard shortcut for the whole window and stop one of the window's other shortcuts from working.
    mpWindowMenu = menuBar()->addMenu(tr("Window"));

    //: This is an item in the "Window" menu in the menubar of a detached Mudlet window.
    mpMenuFullScreenAction = new QAction(tr("&Fullscreen"), this);
    mpMenuFullScreenAction->setCheckable(true);
    mpMenuFullScreenAction->setObjectName(qsl("menuFullScreen"));
    //: This explains the "Fullscreen" item in the "Window" menu in the menubar of a detached Mudlet window.
    mpMenuFullScreenAction->setStatusTip(tr("Toggle Full Screen View"));
    connect(mpMenuFullScreenAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleFullScreenView);
    mpWindowMenu->addAction(mpMenuFullScreenAction);

    //: This is an item in the "Window" menu in the menubar of a detached Mudlet window. Its "&" letter must differ from the other items in that menu, "Minimize" among them.
    mpMenuMultiViewAction = new QAction(tr("&Multiview"), this);
    //: This explains the "Multiview" item in the "Window" menu in the menubar of a detached Mudlet window.
    mpMenuMultiViewAction->setStatusTip(tr("Splits the Mudlet screen to show multiple profiles at once; disabled when less than two are loaded."));
    mpMenuMultiViewAction->setCheckable(true);
    mpMenuMultiViewAction->setObjectName(qsl("menuMultiView"));
    connect(mpMenuMultiViewAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleMultiView);
    mpWindowMenu->addAction(mpMenuMultiViewAction);

    //: This is an item in the "Window" menu in the menubar of a detached Mudlet window.
    auto reattachAction = new QAction(tr("&Reattach to Main Window"), this);
    //: This explains the "Reattach to Main Window" item in the "Window" menu in the menubar of a detached Mudlet window.
    reattachAction->setStatusTip(tr("Reattach this profile window to the main Mudlet window"));
    connect(reattachAction, &QAction::triggered, this, &TDetachedWindow::onReattachAction);
    mpWindowMenu->addAction(reattachAction);

    updateMenuShortcuts();

    mpWindowMenu->addSeparator();

    //: This is an item in the "Window" menu in the menubar of a detached Mudlet window.
    auto alwaysOnTopAction = new QAction(tr("Always on &Top"), this);
    alwaysOnTopAction->setCheckable(true);
    //: This explains the "Always on Top" item in the "Window" menu in the menubar of a detached Mudlet window.
    alwaysOnTopAction->setStatusTip(tr("Keep this window always on top of other windows"));
    connect(alwaysOnTopAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleAlwaysOnTop);
    mpWindowMenu->addAction(alwaysOnTopAction);

    //: This is an item in the "Window" menu in the menubar of a detached Mudlet window. Its "&" letter must differ from the other items in that menu, "Multiview" among them.
    auto minimizeAction = new QAction(tr("Mi&nimize"), this);
    //: This explains the "Minimize" item in the "Window" menu in the menubar of a detached Mudlet window.
    minimizeAction->setStatusTip(tr("Minimize this window"));
    connect(minimizeAction, &QAction::triggered, this, &QWidget::showMinimized);
    mpWindowMenu->addAction(minimizeAction);

    // Help menu - matches main window order
    //: This is the name of a menu in the menubar of a detached Mudlet window. Please do not add an "&" to the translation: it would become a keyboard shortcut for the whole window and stop one of the window's other shortcuts from working.
    auto helpMenu = menuBar()->addMenu(tr("Help"));

    //: This is an item in the "Help" menu in the menubar of a detached Mudlet window.
    auto helpAction = new QAction(tr("&Manual"), this);
    //: This explains the "Manual" item in the "Help" menu in the menubar of a detached Mudlet window.
    helpAction->setStatusTip(tr("Opens the Mudlet manual in your web browser."));
    connect(helpAction, &QAction::triggered, pMudlet, &mudlet::slot_showHelpDialog);
    helpMenu->addAction(helpAction);

    //: This is an item in the "Help" menu in the menubar of a detached Mudlet window.
    auto videoAction = new QAction(tr("&Video tutorials"), this);
    //: This explains the "Video tutorials" item in the "Help" menu in the menubar of a detached Mudlet window.
    videoAction->setStatusTip(tr("Opens an (on-line) collection of \"Educational Mudlet screencasts\" in your system web-browser."));
    connect(videoAction, &QAction::triggered, pMudlet, &mudlet::slot_showHelpDialogVideo);
    helpMenu->addAction(videoAction);

    // Its text follows the profile's game, so updateDiscordNamedIcon() sets it
    mpHelpMenuDiscordAction = new QAction(this);
    mpHelpMenuDiscordAction->setObjectName(qsl("helpMenuDiscord"));
    // Its text carries the game's name, which macOS could otherwise take for About, Preferences or Quit
    mpHelpMenuDiscordAction->setMenuRole(QAction::NoRole);
    connect(mpHelpMenuDiscordAction, &QAction::triggered, this, &TDetachedWindow::slot_profileDiscord);
    helpMenu->addAction(mpHelpMenuDiscordAction);

    //: This is an item in the "Help" menu in the menubar of a detached Mudlet window.
    auto mudletDiscordAction = new QAction(tr("Discord &help channel"), this);
    //: This explains the "Discord help channel" item in the "Help" menu in the menubar of a detached Mudlet window.
    mudletDiscordAction->setStatusTip(tr("Open a link to the Mudlet server on Discord."));
    connect(mudletDiscordAction, &QAction::triggered, pMudlet, &mudlet::slot_mudletDiscord);
    helpMenu->addAction(mudletDiscordAction);

    //: This is an item in the "Help" menu in the menubar of a detached Mudlet window.
    auto liveHelpChatAction = new QAction(tr("&Live help chat"), this);
    //: This explains the "Live help chat" item in the "Help" menu in the menubar of a detached Mudlet window.
    liveHelpChatAction->setStatusTip(tr("Opens a connection to an IRC server (LiberaChat) in your system web-browser."));
    connect(liveHelpChatAction, &QAction::triggered, pMudlet, &mudlet::slot_showHelpDialogIrc);
    helpMenu->addAction(liveHelpChatAction);

    //: This is an item in the "Help" menu in the menubar of a detached Mudlet window.
    auto forumAction = new QAction(tr("Online &forum"), this);
    //: This explains the "Online forum" item in the "Help" menu in the menubar of a detached Mudlet window.
    forumAction->setStatusTip(tr("Opens the (on-line) Mudlet Forum in your system web-browser."));
    connect(forumAction, &QAction::triggered, pMudlet, &mudlet::slot_showHelpDialogForum);
    helpMenu->addAction(forumAction);

    // About menu - matches main window order
    //: This is the name of a menu in the menubar of a detached Mudlet window. Please do not add an "&" to the translation: it would become a keyboard shortcut for the whole window and stop one of the window's other shortcuts from working.
    auto aboutMenu = menuBar()->addMenu(tr("About"));

    //: This is an item in the "About" menu in the menubar of a detached Mudlet window.
    auto aboutAction = new QAction(tr("About &Mudlet"), this);
    //: Tooltip for About Mudlet sub-menu item (Used in multiple places - please ensure all have the same translation).
    aboutAction->setStatusTip(tr("About Mudlet version, creators, and license."));
    connect(aboutAction, &QAction::triggered, pMudlet, &mudlet::slot_showAboutDialog);
    aboutMenu->addAction(aboutAction);

#if defined(INCLUDE_UPDATER)
    //: This is an item in the "About" menu in the menubar of a detached Mudlet window. Its "&" letter must differ from the other items in that menu, "Show changelog" among them.
    auto updateAction = new QAction(tr("Check for &updates..."), this);
    //: This explains the "Check for updates..." item in the "About" menu in the menubar of a detached Mudlet window.
    updateAction->setStatusTip(tr("Check for newer versions of Mudlet"));
    connect(updateAction, &QAction::triggered, pMudlet, &mudlet::slot_manualUpdateCheck);
    aboutMenu->addAction(updateAction);

    //: This is an item in the "About" menu in the menubar of a detached Mudlet window. Its "&" letter must differ from the other items in that menu, "Check for updates..." among them.
    auto changelogAction = new QAction(tr("Show &changelog"), this);
    //: This explains the "Show changelog" item in the "About" menu in the menubar of a detached Mudlet window.
    changelogAction->setStatusTip(tr("Show the changelog for this version"));
    connect(changelogAction, &QAction::triggered, pMudlet, &mudlet::slot_showFullChangelog);
    aboutMenu->addAction(changelogAction);
#endif

    //: This is an item in the "About" menu in the menubar of a detached Mudlet window.
    auto reportIssueAction = new QAction(tr("&Report an issue"), this);
    //: This explains the "Report an issue" item in the "About" menu in the menubar of a detached Mudlet window.
    reportIssueAction->setStatusTip(tr("The public test build gets newer features to you quicker, and you help us find issues in them quicker. Spotted something odd? Let us know asap!"));
    connect(reportIssueAction, &QAction::triggered, this, &TDetachedWindow::slot_reportIssue);
    aboutMenu->addAction(reportIssueAction);

    // Toolbar visibility toggle; the constructor checks it, once the toolbar has its state
    //: This is an item in the "Window" menu in the menubar of a detached Mudlet window. Its "&" letter must differ from the other items in that menu, "Always on Top" among them.
    mpActionToggleToolBar = new QAction(tr("Show Tool&bar"), this);
    mpActionToggleToolBar->setObjectName(qsl("toggle_toolbar_action"));
    mpActionToggleToolBar->setCheckable(true);
    //: This explains the "Show Toolbar" item in the "Window" menu in the menubar of a detached Mudlet window.
    mpActionToggleToolBar->setStatusTip(tr("Show or hide the toolbar"));
    connect(mpActionToggleToolBar, &QAction::triggered, this, &TDetachedWindow::slot_toggleToolBarVisibility);
    mpWindowMenu->insertAction(minimizeAction, mpActionToggleToolBar);

    // Connect the Window menu's aboutToShow signal to update the window list
    connect(mpWindowMenu, &QMenu::aboutToShow, this, &TDetachedWindow::updateWindowMenu);
}

// Qt names each dock and toolbar in this menu by its title, which stays unescaped
// because it is also the caption of the floating window. Escaped from the title
// rather than the action's text, which keeps what the last popup set
QMenu* TDetachedWindow::createPopupMenu()
{
    QMenu* pMenu = QMainWindow::createPopupMenu();
    if (!pMenu) {
        return nullptr;
    }
    const auto listed = pMenu->actions();
    const auto escape = [&listed](QAction* pToggle, const QString& title) {
        if (listed.contains(pToggle)) {
            pToggle->setText(menuItemSafe(title));
        }
    };
    const auto docks = findChildren<QDockWidget*>();
    for (QDockWidget* pDock : docks) {
        escape(pDock->toggleViewAction(), pDock->windowTitle());
    }
    const auto toolBars = findChildren<QToolBar*>();
    for (QToolBar* pToolBar : toolBars) {
        escape(pToolBar->toggleViewAction(), pToolBar->windowTitle());
    }
    return pMenu;
}

void TDetachedWindow::closeEvent(QCloseEvent* event)
{
    // Ensure profiles are properly closed when window is closed
    // This prevents orphaned profiles that remain loaded but invisible
    if (!mIsReattaching) {
        // Get a copy of profile names before we start closing them
        const QStringList profilesToClose = mProfileConsoleMap.keys();
        for (const QString& profileName : profilesToClose) {
            // An earlier profile's save question runs the event loop, and this one may have been moved out meanwhile
            if (!mProfileConsoleMap.contains(profileName)) {
                continue;
            }
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "TDetachedWindow::closeEvent() - Properly closing profile:" << profileName;
#endif
            if (closeProfileHere(profileName)) {
                emit windowClosed(profileName);
            }
        }

        if (!mProfileConsoleMap.isEmpty()) {
            event->ignore();
            return;
        }
    }
    event->accept();
}

void TDetachedWindow::dragEnterEvent(QDragEnterEvent* event)
{
    const QMimeData* mimeData = event->mimeData();

    if (mimeData->hasFormat("application/x-mudlet-tab")) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void TDetachedWindow::dragMoveEvent(QDragMoveEvent* event)
{
    const QMimeData* mimeData = event->mimeData();

    if (mimeData->hasFormat("application/x-mudlet-tab")) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void TDetachedWindow::dropEvent(QDropEvent* event)
{
    const QMimeData* mimeData = event->mimeData();

    if (mimeData->hasFormat("application/x-mudlet-tab")) {
        const QString profileName = QString::fromUtf8(mimeData->data("application/x-mudlet-tab"));

        // Don't allow dropping a tab that's already in this window
        if (!mProfileConsoleMap.contains(profileName)) {
            // Request main window to detach this tab to this detached window
            emit profileDetachToWindowRequested(profileName, this);
        }

        event->acceptProposedAction();
    }
}

void TDetachedWindow::moveEvent(QMoveEvent* event)
{
    mLastPosition = event->pos();
    QMainWindow::moveEvent(event);

    // Check if we should offer to merge with another detached window
    QTimer::singleShot(100ms, this, &TDetachedWindow::checkForWindowMergeOpportunity);
}

void TDetachedWindow::resizeEvent(QResizeEvent* event)
{
    mLastSize = event->size();
    QMainWindow::resizeEvent(event);
}

void TDetachedWindow::hideEvent(QHideEvent* event)
{
    // Allow hiding if the window is currently minimized (check current state directly)
    // This handles the case where minimize happens before changeEvent sets mIsBeingMinimized
    if (isMinimized() || mIsBeingMinimized) {
        QMainWindow::hideEvent(event);
        return;
    }

    // Prevent the window from being hidden if it should stay visible (has profiles)
    // IMPORTANT: Only allow hiding if there are NO profiles remaining, regardless of mIsReattaching
    if (mShouldStayVisible && mpTabBar && mpTabBar->count() > 0) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "TDetachedWindow::hideEvent: Preventing window hide - has" << mpTabBar->count() << "profiles";
#endif
        // Force the window to stay visible - but only if not minimized
        QTimer::singleShot(0ms, this, [this]() {
            if (mpTabBar && mpTabBar->count() > 0 && !mIsBeingMinimized) {
                setVisible(true);
                show();
                raise();
                activateWindow();
            }
        });
        event->ignore();
        return;
    }

    QMainWindow::hideEvent(event);
}

void TDetachedWindow::onReattachAction()
{
    // Prevent duplicate calls - if we're already processing a reattach on this window, ignore
    if (mReattachInProgress) {
        return;
    }

    // Only set mIsReattaching if this is the last profile (which will close the window)
    if (getProfileCount() <= 1) {
        mIsReattaching = true;
    }

    // Reattach the currently active profile
    if (!mCurrentProfileName.isEmpty()) {
        mReattachInProgress = true;

        emit reattachRequested(mCurrentProfileName);

        // Reset the flag after a short delay to allow for the operation to complete
        QTimer::singleShot(500ms, this, [this]() {
            mReattachInProgress = false;
        });
    }
}

void TDetachedWindow::showTabContextMenu(const QPoint& position)
{
    // Only show context menu if click was on a tab
    int tabIndex = mpTabBar->tabAt(position);

    if (tabIndex == -1) {
        return;
    }

    QString profileName = mpTabBar->tabData(tabIndex).toString();

    // On the heap: a script can destroy this window while the menu is open
    auto* contextMenu = new QMenu(this);
    contextMenu->setAttribute(Qt::WA_DeleteOnClose);

    auto reattachAction = contextMenu->addAction(QIcon(qsl(":/icons/view-restore.png")),
                                                 //: This is an item in the context menu when clicked on a detached tab, and %1 is the name of the profile.
                                                 tr("Reattach '%1' to Main Window").arg(menuItemSafe(profileName)));
    connect(reattachAction, &QAction::triggered, [this, profileName] {
        // Switch to this profile first, then reattach
        switchToProfile(profileName);
        onReattachAction();
    });

    contextMenu->addSeparator();

    auto closeTabAction = contextMenu->addAction(QIcon(qsl(":/icons/profile-close.png")),
                                                 //: This is an item in the context menu when clicked on a detached tab, and %1 is the name of the profile.
                                                 tr("Close Profile '%1'").arg(menuItemSafe(profileName)));
    connect(closeTabAction, &QAction::triggered, [this, tabIndex] {
        closeProfileByIndex(tabIndex);
    });

    if (mProfileConsoleMap.size() > 1) {
        contextMenu->addSeparator();

        auto closeWindowAction = contextMenu->addAction(QIcon(qsl(":/icons/dialog-close.png")),
                                                        //: This is an item in the context menu when clicked on a detached tab.
                                                        tr("Close Window (All Profiles)"));
        connect(closeWindowAction, &QAction::triggered, this, &QWidget::close);
    }

    contextMenu->addSeparator();

    //: This is a checkable toggle item in the context menu shown when right-clicking a tab in a detached window, to show or hide the toolbar. It appears with a checkmark when the toolbar is visible.
    auto toolbarToggleAction = contextMenu->addAction(tr("Main Toolbar"));
    toolbarToggleAction->setCheckable(true);
    toolbarToggleAction->setChecked(mpToolBar && mpToolBar->isVisible());
    // Disabled when hiding would cause lockout (menu bar also never shown)
    if (mpToolBar && mpToolBar->isVisible() && !canHideToolBar()) {
        toolbarToggleAction->setEnabled(false);
    }
    connect(toolbarToggleAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleToolBarVisibility);

    // Add connection indicator toggle
    //: This is an item in the context menu when clicked on a detached tab.
    auto connectionIndicatorToggleAction = contextMenu->addAction(tr("Show Connection Indicators on Tabs"));
    connectionIndicatorToggleAction->setCheckable(true);
    if (auto pMudlet = mudlet::self()) {
        connectionIndicatorToggleAction->setChecked(pMudlet->showTabConnectionIndicators());
        connect(connectionIndicatorToggleAction, &QAction::triggered, pMudlet, [pMudlet](bool checked) {
            pMudlet->setShowTabConnectionIndicators(checked);
        });
    } else {
        connectionIndicatorToggleAction->setVisible(false);
    }

    contextMenu->popup(mpTabBar->mapToGlobal(position));
}

void TDetachedWindow::saveWindowGeometry()
{
    QSettings& settings = *MudletApp::getQSettings();
    // Use current profile name for settings key
    const QString key = QString("DetachedWindow/%1").arg(mCurrentProfileName.isEmpty() ? "Unknown" : mCurrentProfileName);
    settings.setValue(key + "/geometry", saveGeometry());
    settings.setValue(key + "/windowState", saveState());
}

void TDetachedWindow::restoreWindowGeometry()
{
    QSettings& settings = *MudletApp::getQSettings();
    // Use current profile name for settings key
    const QString key = QString("DetachedWindow/%1").arg(mCurrentProfileName.isEmpty() ? "Unknown" : mCurrentProfileName);

    const QByteArray geometry = settings.value(key + "/geometry").toByteArray();
    const QByteArray windowState = settings.value(key + "/windowState").toByteArray();

    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    } else {
        // Default size and position
        resize(800, 600);

        // Center on screen containing the main window
        if (const QScreen* screen = QApplication::screenAt(mudlet::self()->pos())) {
            const QRect screenGeometry = screen->availableGeometry();
            move(screenGeometry.center() - rect().center());
        }
    }

    if (!windowState.isEmpty()) {
        restoreState(windowState);
    }
}

void TDetachedWindow::createToolBar()
{
    mpToolBar = new QToolBar(this);
    mpToolBar->setObjectName(qsl("detachedMainToolBar"));
    //: Name of the main toolbar shown in Qt's built-in toolbar toggle menus and right-click context menus
    mpToolBar->setWindowTitle(tr("Main Toolbar"));
    addToolBar(mpToolBar);
    mpToolBar->setMovable(false);

    // Intercept the toggle action that Qt's default menu bar context menu uses,
    // so we can persist visibility and prevent lockout
    connect(mpToolBar->toggleViewAction(), &QAction::triggered, this, [this](bool checked) {
        if (!checked && !canHideToolBar()) {
            mpToolBar->toggleViewAction()->setChecked(true);
            mpToolBar->setVisible(true);
            return;
        }
        auto pMudlet = mudlet::self();
        if (!pMudlet) {
            qWarning() << "TDetachedWindow::createToolBar() lambda - mudlet singleton is null;" << "cannot synchronize toolbar visibility.";
            return;
        }
        pMudlet->synchronizeToolBarVisibility(checked);
    });

    // Reattach action - placed first in the toolbar for prominence
    //: This is an item in the toolbar of a detached Mudlet window. It will reattach the profile to the main Mudlet window.
    mpActionReattach = new QAction(QIcon(qsl(":/icons/mudlet_main_48px.png")), tr("Reattach"), this);
    //: This explains the "Reattach" item in the toolbar of a detached Mudlet window.
    mpActionReattach->setToolTip(utils::richText(tr("Reattach this profile window to the main Mudlet window")));
    mpActionReattach->setObjectName(qsl("reattach_action"));
    mpToolBar->addAction(mpActionReattach);

    // Add separator after reattach button to make it distinct
    mpToolBar->addSeparator();

    // Connect button with dropdown actions
    mpButtonConnect = new QToolButton(this);
    //: This is an item in the toolbar of a detached Mudlet window.
    mpButtonConnect->setText(tr("Connect"));
    mpButtonConnect->setObjectName(qsl("connect"));
    mpButtonConnect->setContextMenuPolicy(Qt::ActionsContextMenu);
    mpButtonConnect->setPopupMode(QToolButton::MenuButtonPopup);
    mpButtonConnect->setAutoRaise(true);
    mpToolBar->addWidget(mpButtonConnect);

    //: This is a sub-item of the "Connect" item in the toolbar of a detached Mudlet window.
    mpActionConnect = new QAction(tr("Connect"), this);
    mpActionConnect->setIconText(tr("Connect"));
    mpActionConnect->setObjectName(qsl("connect"));

    //: This is a sub-item of the "Connect" item in the toolbar of a detached Mudlet window.
    mpActionDisconnect = new QAction(tr("Disconnect"), this);
    mpActionDisconnect->setObjectName(qsl("disconnect"));

    //: This is a sub-item of the "Connect" item in the toolbar of a detached Mudlet window.
    mpActionCloseProfile = new QAction(tr("Close profile"), this);
    mpActionCloseProfile->setIconText(tr("Close profile"));
    mpActionCloseProfile->setObjectName(qsl("close_profile"));

    //: This is a sub-item of the "Connect" item in the toolbar of a detached Mudlet window.
    mpActionCloseApplication = new QAction(tr("Close Mudlet"), this);
    mpActionCloseApplication->setIconText(tr("Close Mudlet"));
    mpActionCloseApplication->setObjectName(qsl("close_application"));

    mpButtonConnect->addAction(mpActionConnect);
    mpButtonConnect->addAction(mpActionDisconnect);
    mpButtonConnect->addAction(mpActionCloseProfile);
    mpButtonConnect->addAction(mpActionCloseApplication);
    mpButtonConnect->setDefaultAction(mpActionConnect);

    // Script Editor Actions
    mpActionTriggers = new QAction(tr("Triggers"), this);
    mpActionTriggers->setToolTip(utils::richText(tr("Show and edit triggers")));
    mpToolBar->addAction(mpActionTriggers);
    mpActionTriggers->setObjectName(qsl("triggers_action"));

    mpActionAliases = new QAction(tr("Aliases"), this);
    mpActionAliases->setToolTip(utils::richText(tr("Show and edit aliases")));
    mpToolBar->addAction(mpActionAliases);
    mpActionAliases->setObjectName(qsl("aliases_action"));

    mpActionTimers = new QAction(tr("Timers"), this);
    mpActionTimers->setToolTip(utils::richText(tr("Show and edit timers")));
    mpToolBar->addAction(mpActionTimers);
    mpActionTimers->setObjectName(qsl("timers_action"));

    mpActionButtons = new QAction(tr("Buttons"), this);
    mpActionButtons->setToolTip(utils::richText(tr("Show and edit easy buttons")));
    mpToolBar->addAction(mpActionButtons);
    mpActionButtons->setObjectName(qsl("buttons_action"));

    mpActionScripts = new QAction(tr("Scripts"), this);
    mpActionScripts->setToolTip(utils::richText(tr("Show and edit scripts")));
    mpToolBar->addAction(mpActionScripts);
    mpActionScripts->setObjectName(qsl("scripts_action"));

    mpActionKeys = new QAction(tr("Keys"), this);
    mpActionKeys->setToolTip(utils::richText(tr("Show and edit keys")));
    mpToolBar->addAction(mpActionKeys);
    mpActionKeys->setObjectName(qsl("keys_action"));

    mpActionVariables = new QAction(tr("Variables"), this);
    mpActionVariables->setToolTip(utils::richText(tr("Show and edit Lua variables")));
    mpToolBar->addAction(mpActionVariables);
    mpActionVariables->setObjectName(qsl("variables_action"));

    // Mute button with dropdown
    mpButtonMute = new QToolButton(this);
    //: Label under the toolbar button of a detached Mudlet window that mutes and unmutes all media; the button's icon shows the current state
    mpButtonMute->setText(tr("Sound"));
    mpButtonMute->setObjectName(qsl("mute"));
    mpButtonMute->setContextMenuPolicy(Qt::ActionsContextMenu);
    mpButtonMute->setPopupMode(QToolButton::MenuButtonPopup);
    mpButtonMute->setAutoRaise(true);
    mpToolBar->addWidget(mpButtonMute);

    mpActionMuteMedia = new QAction(tr("Mute all media"), this);
    //: Label under the toolbar button of a detached Mudlet window that mutes and unmutes all media; the button's icon shows the current state
    mpActionMuteMedia->setIconText(tr("Sound"));
    mpActionMuteMedia->setObjectName(qsl("muteMedia"));
    mpActionMuteMedia->setCheckable(true);

    mpActionMuteAPI = new QAction(tr("Mute sounds from Mudlet (triggers, scripts, etc.)"), this);
    mpActionMuteAPI->setIconText(tr("Mute sounds from Mudlet (triggers, scripts, etc.)"));
    mpActionMuteAPI->setObjectName(qsl("muteAPI"));
    mpActionMuteAPI->setCheckable(true);

    mpActionMuteGame = new QAction(tr("Mute sounds from the game (MCMP, MSP)"), this);
    mpActionMuteGame->setIconText(tr("Mute sounds from the game (MCMP, MSP)"));
    mpActionMuteGame->setObjectName(qsl("muteGame"));
    mpActionMuteGame->setCheckable(true);

    mpButtonMute->addAction(mpActionMuteMedia);
    mpButtonMute->addAction(mpActionMuteAPI);
    mpButtonMute->addAction(mpActionMuteGame);
    mpButtonMute->setDefaultAction(mpActionMuteMedia);

    // Discord button with dropdown actions
    mpButtonDiscord = new QToolButton(this);
    mpButtonDiscord->setText(qsl("Discord"));
    mpButtonDiscord->setObjectName(qsl("discord"));
    mpButtonDiscord->setContextMenuPolicy(Qt::DefaultContextMenu);
    mpButtonDiscord->setAutoRaise(true);
    mpToolBar->addWidget(mpButtonDiscord);

    mpActionDiscord = new QAction(tr("Open Discord"), this);
    mpActionDiscord->setIconText(qsl("Discord"));
    mpActionDiscord->setObjectName(qsl("openDiscord"));

    mpActionMudletDiscord = new QAction(tr("Mudlet chat"), this);
    mpActionMudletDiscord->setToolTip(utils::richText(tr("Open a link to the Mudlet server on Discord")));
    mpToolBar->addAction(mpActionMudletDiscord);
    mpActionMudletDiscord->setObjectName(qsl("mudlet_discord"));
    mpToolBar->widgetForAction(mpActionMudletDiscord)->setObjectName(mpActionMudletDiscord->objectName());
    mpActionMudletDiscord->setVisible(false); // Mudlet Discord becomes visible if game has custom invite


    mpButtonDiscord->addAction(mpActionDiscord);
    mpButtonDiscord->setDefaultAction(mpActionDiscord);

    // Map and other tools
    mpActionMapper = new QAction(tr("Map"), this);
    mpActionMapper->setToolTip(utils::richText(tr("Show/hide the map")));
    mpToolBar->addAction(mpActionMapper);
    mpActionMapper->setObjectName(qsl("map_action"));

    mpActionHelp = new QAction(tr("Manual"), this);
    mpActionHelp->setToolTip(utils::richText(tr("Browse reference material and documentation")));
    mpToolBar->addAction(mpActionHelp);
    mpActionHelp->setObjectName(qsl("manual_action"));

    mpActionOptions = new QAction(tr("Settings"), this);
    mpActionOptions->setToolTip(utils::richText(tr("See and edit profile preferences")));
    mpToolBar->addAction(mpActionOptions);
    mpActionOptions->setObjectName(qsl("settings_action"));

    mpActionNotes = new QAction(tr("Notepad"), this);
    mpActionNotes->setToolTip(utils::richText(tr("Open a notepad that you can store your notes in")));
    mpToolBar->addAction(mpActionNotes);
    mpActionNotes->setObjectName(qsl("notepad_action"));

    // Package managers button
    mpButtonPackageManagers = new QToolButton(this);
    mpButtonPackageManagers->setText(tr("Packages"));
    mpButtonPackageManagers->setObjectName(qsl("package_manager"));
    mpButtonPackageManagers->setContextMenuPolicy(Qt::ActionsContextMenu);
    mpButtonPackageManagers->setPopupMode(QToolButton::MenuButtonPopup);
    mpButtonPackageManagers->setAutoRaise(true);
    mpToolBar->addWidget(mpButtonPackageManagers);

    mpActionPackageManager = new QAction(tr("Package Manager"), this);
    mpActionPackageManager->setIconText(tr("Packages"));
    mpActionPackageManager->setObjectName(qsl("package_manager"));

    mpActionModuleManager = new QAction(tr("Module Manager"), this);
    mpActionModuleManager->setObjectName(qsl("module_manager"));

    mpActionPackageExporter = new QAction(tr("Package Exporter"), this);
    mpActionPackageExporter->setObjectName(qsl("package_exporter"));

    mpButtonPackageManagers->addAction(mpActionPackageManager);
    mpButtonPackageManagers->addAction(mpActionModuleManager);
    mpButtonPackageManagers->addAction(mpActionPackageExporter);
    mpButtonPackageManagers->setDefaultAction(mpActionPackageManager);

    mpActionReplay = new QAction(tr("Replay"), this);
    mpActionReplay->setObjectName(qsl("replay_action"));
    mpToolBar->addAction(mpActionReplay);

    // Standalone Reconnect action (like main window)
    mpActionReconnectStandalone = new QAction(tr("Reconnect"), this);
    mpActionReconnectStandalone->setToolTip(utils::richText(tr("Disconnects you from the game and connects once again")));
    mpActionReconnectStandalone->setObjectName(qsl("reconnect_standalone"));
    mpToolBar->addAction(mpActionReconnectStandalone);

    // About action (like main window)
    mpActionAbout = new QAction(tr("About"), this);
    //: Tooltip for About Mudlet toolbar button (Used in multiple places - please ensure all have the same translation).
    mpActionAbout->setToolTip(utils::richText(tr("About Mudlet version, creators, and license.")));
    mpActionAbout->setObjectName(qsl("about_action"));
    mpToolBar->addAction(mpActionAbout);

    // Full screen toggle
    mpActionFullScreenView = new QAction(tr("Full Screen"), this);
    mpActionFullScreenView->setToolTip(utils::richText(tr("Toggle Full Screen View")));
    mpActionFullScreenView->setCheckable(true);
    mpActionFullScreenView->setObjectName(qsl("fullscreen_action"));
    mpToolBar->addAction(mpActionFullScreenView);

    mToolBarGlyphs = {{mpActionConnect, qsl(":/icons/toolbar-connect.svg"), QString(), uiDesign::scmIdentity_connect},
                      {mpActionDisconnect, qsl(":/icons/toolbar-disconnect.svg"), QString()},
                      {mpActionCloseProfile, qsl(":/icons/toolbar-close-profile.svg"), QString(), uiDesign::scmIdentity_connect},
                      {mpActionCloseApplication, qsl(":/icons/toolbar-quit.svg"), QString(), uiDesign::scmIdentity_delete},
                      {mpActionTriggers, qsl(":/icons/editor-triggers.svg"), QString(), uiDesign::scmIdentity_triggers},
                      {mpActionAliases, qsl(":/icons/editor-aliases.svg"), QString(), uiDesign::scmIdentity_input},
                      {mpActionTimers, qsl(":/icons/editor-timers.svg"), QString()},
                      {mpActionButtons, qsl(":/icons/editor-buttons.svg"), QString(), uiDesign::scmIdentity_buttons},
                      {mpActionScripts, qsl(":/icons/editor-scripts.svg"), QString()},
                      {mpActionKeys, qsl(":/icons/editor-keys.svg"), QString()},
                      {mpActionVariables, qsl(":/icons/editor-variables.svg"), QString(), uiDesign::scmIdentity_variables},
                      {mpActionMuteMedia, qsl(":/icons/toolbar-sound-on.svg"), qsl(":/icons/toolbar-sound-off.svg"), uiDesign::scmIdentity_sound},
                      {mpActionMuteAPI, qsl(":/icons/toolbar-sound-on.svg"), qsl(":/icons/toolbar-sound-off.svg"), uiDesign::scmIdentity_sound},
                      {mpActionMuteGame, qsl(":/icons/toolbar-sound-on.svg"), qsl(":/icons/toolbar-sound-off.svg"), uiDesign::scmIdentity_sound},
                      {mpActionDiscord, qsl(":/icons/toolbar-discord.png"), QString(), uiDesign::scmIdentity_discord},
                      {mpActionMudletDiscord, qsl(":/icons/toolbar-discord.png"), QString(), uiDesign::scmIdentity_discord},
                      {mpActionMapper, qsl(":/icons/toolbar-map.svg"), QString(), uiDesign::scmIdentity_map},
                      {mpActionHelp, qsl(":/icons/toolbar-manual.svg"), QString(), uiDesign::scmIdentity_manual},
                      {mpActionOptions, qsl(":/icons/toolbar-settings.svg"), QString()},
                      {mpActionNotes, qsl(":/icons/toolbar-notepad.svg"), QString()},
                      {mpActionPackageManager, qsl(":/icons/toolbar-packages.svg"), QString(), uiDesign::scmIdentity_packages},
                      {mpActionModuleManager, qsl(":/icons/editor-module.svg"), QString(), uiDesign::scmIdentity_packages},
                      {mpActionPackageExporter, qsl(":/icons/toolbar-export.svg"), QString(), uiDesign::scmIdentity_packages},
                      {mpActionReplay, qsl(":/icons/toolbar-replay.svg"), QString()},
                      {mpActionReconnectStandalone, qsl(":/icons/toolbar-reconnect.svg"), QString(), uiDesign::scmIdentity_reconnect},
                      {mpActionAbout, qsl(":/icons/toolbar-about.svg"), QString()},
                      {mpActionFullScreenView, qsl(":/icons/toolbar-fullscreen.svg"), qsl(":/icons/toolbar-fullscreen-exit.svg")}};
    restyleToolBarIcons();
    connect(mudlet::self(), &mudlet::signal_colouredIconsChanged, this, &TDetachedWindow::restyleToolBarIcons);

    // Setup context menu for the toolbar
    mpToolBar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mpToolBar, &QToolBar::customContextMenuRequested, this, &TDetachedWindow::slot_showDetachedToolBarContextMenu);

    // Connect all actions to their respective slots in the main mudlet instance
    connectToolBarActions();
}

void TDetachedWindow::connectToolBarActions()
{
    auto mudletInstance = mudlet::self();

    if (!mudletInstance) {
        return;
    }

    // Connection actions - use our custom slots to ensure correct profile context
    connect(mpActionConnect, &QAction::triggered, this, &TDetachedWindow::slot_connectProfile);
    connect(mpActionDisconnect, &QAction::triggered, this, &TDetachedWindow::slot_disconnectProfile);
    connect(mpActionCloseProfile, &QAction::triggered, this, &TDetachedWindow::slot_closeCurrentProfile);
    connect(mpActionCloseApplication, &QAction::triggered, this, &TDetachedWindow::slot_closeApplication);

    // Reattach action
    connect(mpActionReattach, &QAction::triggered, this, &TDetachedWindow::onReattachAction);

    // Script editor actions - use our custom slots to ensure correct profile context
    connect(mpActionTriggers, &QAction::triggered, this, &TDetachedWindow::slot_showTriggerDialog);
    connect(mpActionAliases, &QAction::triggered, this, &TDetachedWindow::slot_showAliasDialog);
    connect(mpActionTimers, &QAction::triggered, this, &TDetachedWindow::slot_showTimerDialog);
    connect(mpActionButtons, &QAction::triggered, this, &TDetachedWindow::slot_showActionDialog);
    connect(mpActionScripts, &QAction::triggered, this, &TDetachedWindow::slot_showScriptDialog);
    connect(mpActionKeys, &QAction::triggered, this, &TDetachedWindow::slot_showKeyDialog);
    connect(mpActionVariables, &QAction::triggered, this, &TDetachedWindow::slot_showVariableDialog);

    // Mute actions - use our custom slots to ensure correct profile context
    connect(mpActionMuteMedia, &QAction::triggered, this, &TDetachedWindow::slot_muteMedia);
    connect(mpActionMuteAPI, &QAction::triggered, this, &TDetachedWindow::slot_muteAPI);
    connect(mpActionMuteGame, &QAction::triggered, this, &TDetachedWindow::slot_muteGame);

    // Other tools - use our custom slots to ensure correct profile context
    connect(mpActionMapper, &QAction::triggered, this, &TDetachedWindow::slot_showMapperDialog);
    connect(mpActionHelp, &QAction::triggered, this, &TDetachedWindow::slot_showHelpDialog);
    connect(mpActionOptions, &QAction::triggered, this, &TDetachedWindow::slot_showPreferencesDialog);
    connect(mpActionNotes, &QAction::triggered, this, &TDetachedWindow::slot_showNotesDialog);

    // Package management - use our custom slots to ensure correct profile context
    connect(mpActionPackageManager, &QAction::triggered, this, &TDetachedWindow::slot_showPackageManagerDialog);
    connect(mpActionModuleManager, &QAction::triggered, this, &TDetachedWindow::slot_showModuleManagerDialog);
    connect(mpActionPackageExporter, &QAction::triggered, this, &TDetachedWindow::slot_showPackageExporterDialog);

    connect(mpActionReplay, &QAction::triggered, this, &TDetachedWindow::slot_showReplayDialog);
    connect(mpActionReconnectStandalone, &QAction::triggered, this, &TDetachedWindow::slot_reconnectProfile);
    connect(mpActionAbout, &QAction::triggered, this, &TDetachedWindow::slot_showAboutDialog);
    connect(mpActionFullScreenView, &QAction::triggered, this, &TDetachedWindow::slot_toggleFullScreenView);

    // Discord/IRC actions - use our custom slots to ensure correct profile context
    connect(mpActionDiscord, &QAction::triggered, this, &TDetachedWindow::slot_profileDiscord);
    connect(mpActionMudletDiscord, &QAction::triggered, this, &TDetachedWindow::slot_mudletDiscord);

    // The signal only fires on a change, so a window detached afterwards has to
    // read the size that is already in force for itself
    connect(mudletInstance, &mudlet::signal_setToolBarIconSize, this, &TDetachedWindow::slot_setToolBarIconSize);
    slot_setToolBarIconSize(mudletInstance->mToolbarIconSize);
}

void TDetachedWindow::slot_setToolBarIconSize(const int size)
{
    if (size <= 0 || !mpToolBar) {
        return;
    }

    const Qt::ToolButtonStyle style = (size > 2) ? Qt::ToolButtonTextUnderIcon : Qt::ToolButtonIconOnly;
    mpToolBar->setIconSize(QSize(size * 8, size * 8));
    mpToolBar->setToolButtonStyle(style);

    // A button put in with addWidget() does not follow the toolbar's own style
    // the way one the toolbar built for an action does
    for (QToolButton* pButton : {mpButtonConnect, mpButtonMute, mpButtonDiscord, mpButtonPackageManagers}) {
        if (pButton) {
            pButton->setToolButtonStyle(style);
        }
    }
}

QKeySequence TDetachedWindow::resolveShortcut(const QString& key, const QKeySequence& fallback) const
{
    auto mudletInstance = mudlet::self();

    if (!mudletInstance) {
        return fallback;
    }

    if (!mCurrentProfileName.isEmpty()) {
        if (auto host = HostManager::self()->getHost(mCurrentProfileName)) {
            if (auto it = host->profileShortcuts.find(key); it != host->profileShortcuts.end()) {
                const QKeySequence* sequence = it->second.get();
                if (sequence && !sequence->isEmpty()) {
                    return *sequence;
                }
            }
        }
    }

    if (auto manager = mudletInstance->shortcutsManager()) {
        if (auto sequence = manager->getSequence(key)) {
            if (sequence && !sequence->isEmpty()) {
                return *sequence;
            }
        }
    }

    return fallback;
}

void TDetachedWindow::updateMenuShortcuts()
{
    const auto assignShortcut = [this](QAction* action, const QString& key, const QKeySequence& fallback) {
        if (!action) {
            return;
        }

        action->setShortcut(resolveShortcut(key, fallback));
        // Held by the window too: Qt fires no shortcut of an action whose only
        // containers are menus of a hidden menu bar. Adding one the window
        // already holds would remove it and add it again.
        if (!actions().contains(action)) {
            addAction(action);
        }
    };

#if defined(Q_OS_MACOS)
    assignShortcut(mpMenuConnectAction, qsl("Play"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_C));
    assignShortcut(mpMenuDisconnectAction, qsl("Disconnect"), QKeySequence(Qt::CTRL | Qt::Key_D));
    assignShortcut(mpMenuReconnectAction, qsl("Reconnect"), QKeySequence(Qt::CTRL | Qt::Key_R));
    assignShortcut(mpMenuCloseProfileAction, qsl("Close profile"), QKeySequence(Qt::CTRL | Qt::Key_W));
    assignShortcut(mpMenuScriptEditorAction, qsl("Script editor"), QKeySequence(Qt::CTRL | Qt::Key_E));
    assignShortcut(mpMenuShowMapAction, qsl("Show Map"), QKeySequence(Qt::CTRL | Qt::Key_M));
    assignShortcut(mpMenuCompactInputLineAction, qsl("Compact input line"), QKeySequence(Qt::CTRL | Qt::Key_L));
    assignShortcut(mpMenuNotepadAction, qsl("Notepad"), QKeySequence(Qt::CTRL | Qt::Key_N));
    assignShortcut(mpMenuPackageManagerAction, qsl("Package manager"), QKeySequence(Qt::CTRL | Qt::Key_O));
    assignShortcut(mpMenuModuleManagerAction, qsl("Module manager"), QKeySequence(Qt::CTRL | Qt::Key_I));
    assignShortcut(mpMenuToggleReplayAction, qsl("Toggle Replay"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R));
    assignShortcut(mpMenuToggleLoggingAction, qsl("Toggle Logging"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_L));
    assignShortcut(mpMenuToggleEmergencyStopAction, qsl("Toggle Emergency Stop"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S));
    assignShortcut(mpMenuPreferencesAction, qsl("Preferences"), QKeySequence(Qt::CTRL | Qt::Key_P));
    assignShortcut(mpMenuToggleTimeStampAction, qsl("Toggle Time Stamps"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_T));
    assignShortcut(mpMenuMuteMediaAction, qsl("Mute all media"), QKeySequence(Qt::CTRL | Qt::Key_K));
    assignShortcut(mpMenuSilenceSpeechAction, qsl("Silence speech"), QKeySequence());
    assignShortcut(mpMenuMultiViewAction, qsl("MultiView"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_V));
#else
    assignShortcut(mpMenuConnectAction, qsl("Play"), QKeySequence(Qt::ALT | Qt::Key_C));
    assignShortcut(mpMenuDisconnectAction, qsl("Disconnect"), QKeySequence(Qt::ALT | Qt::Key_D));
    assignShortcut(mpMenuReconnectAction, qsl("Reconnect"), QKeySequence(Qt::ALT | Qt::Key_R));
    assignShortcut(mpMenuCloseProfileAction, qsl("Close profile"), QKeySequence(Qt::ALT | Qt::Key_W));
    assignShortcut(mpMenuScriptEditorAction, qsl("Script editor"), QKeySequence(Qt::ALT | Qt::Key_E));
    assignShortcut(mpMenuShowMapAction, qsl("Show Map"), QKeySequence(Qt::ALT | Qt::Key_M));
    assignShortcut(mpMenuCompactInputLineAction, qsl("Compact input line"), QKeySequence(Qt::ALT | Qt::Key_L));
    assignShortcut(mpMenuNotepadAction, qsl("Notepad"), QKeySequence(Qt::ALT | Qt::Key_N));
    assignShortcut(mpMenuPackageManagerAction, qsl("Package manager"), QKeySequence(Qt::ALT | Qt::Key_O));
    assignShortcut(mpMenuModuleManagerAction, qsl("Module manager"), QKeySequence(Qt::ALT | Qt::Key_I));
    assignShortcut(mpMenuToggleReplayAction, qsl("Toggle Replay"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R));
    assignShortcut(mpMenuToggleLoggingAction, qsl("Toggle Logging"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_L));
    assignShortcut(mpMenuToggleEmergencyStopAction, qsl("Toggle Emergency Stop"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S));
    assignShortcut(mpMenuPreferencesAction, qsl("Preferences"), QKeySequence(Qt::ALT | Qt::Key_P));
    assignShortcut(mpMenuToggleTimeStampAction, qsl("Toggle Time Stamps"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_T));
    assignShortcut(mpMenuMuteMediaAction, qsl("Mute all media"), QKeySequence(Qt::ALT | Qt::Key_K));
    assignShortcut(mpMenuSilenceSpeechAction, qsl("Silence speech"), QKeySequence());
    assignShortcut(mpMenuMultiViewAction, qsl("MultiView"), QKeySequence(Qt::ALT | Qt::Key_V));
#endif
}

void TDetachedWindow::updateShowErrorsAction()
{
    if (!mpMenuShowErrorsAction) {
        return;
    }
    auto* pHostManager = HostManager::self();
    const Host* pHost = pHostManager && !mCurrentProfileName.isEmpty() ? pHostManager->getHost(mCurrentProfileName) : nullptr;
    const int count = pHost ? pHost->unreadErrorCount() : 0;
    const QString showErrors = tr("Show &errors");
    //: The "Show errors" item in the "Toolbox" menu of a detached Mudlet window while the profile's scripts have had errors the player has not seen yet; %1 is "Show &errors"
    mpMenuShowErrorsAction->setText(count > 0 ? tr("%1 (%n new)", nullptr, count).arg(showErrors) : showErrors);
}

void TDetachedWindow::updateToolBarActions()
{
    Host* pHost = nullptr;

    auto pHostManager = HostManager::self();
    if (!mCurrentProfileName.isEmpty() && pHostManager) {
        pHost = pHostManager->getHost(mCurrentProfileName);
    }

    bool hasActiveProfile = (pHost != nullptr);
    updateShowErrorsAction();

    // Enable/disable actions based on profile state
    mpActionTriggers->setEnabled(hasActiveProfile);
    mpActionAliases->setEnabled(hasActiveProfile);
    mpActionTimers->setEnabled(hasActiveProfile);
    mpActionButtons->setEnabled(hasActiveProfile);
    mpActionScripts->setEnabled(hasActiveProfile);
    mpActionKeys->setEnabled(hasActiveProfile);
    mpActionVariables->setEnabled(hasActiveProfile);
    mpActionMapper->setEnabled(hasActiveProfile && pHost->mMapperButtonMode != Host::MapperButtonMode::Disabled);
    mpActionNotes->setEnabled(hasActiveProfile);
    mpActionOptions->setEnabled(hasActiveProfile);
    mpActionReplay->setEnabled(hasActiveProfile);
    mpActionPackageManager->setEnabled(hasActiveProfile);
    mpActionModuleManager->setEnabled(hasActiveProfile);
    mpActionPackageExporter->setEnabled(hasActiveProfile);

    // Connection-related actions
    if (hasActiveProfile) {
        // Enable/disable individual actions based on connection state
        // All actions should always be enabled to match main window behavior
        mpActionConnect->setEnabled(true);
        mpActionDisconnect->setEnabled(true);
        mpActionReconnectStandalone->setEnabled(true);
        mpActionCloseProfile->setEnabled(true);
        mpActionCloseApplication->setEnabled(true);
    } else {
        // Even when no profile is active, keep all actions enabled to match main window
        mpActionConnect->setEnabled(true);
        mpActionDisconnect->setEnabled(true);
        mpActionReconnectStandalone->setEnabled(true);
        mpActionCloseProfile->setEnabled(true);
        mpActionCloseApplication->setEnabled(true);
    }

    // Mute actions are always enabled
    mpActionMuteMedia->setEnabled(true);
    mpActionMuteAPI->setEnabled(true);
    mpActionMuteGame->setEnabled(true);

    // Help and About are always enabled
    mpActionHelp->setEnabled(true);
    mpActionAbout->setEnabled(true);

    // Reattach is always enabled when the window exists
    mpActionReattach->setEnabled(true);

    // Full screen toggle is always enabled
    mpActionFullScreenView->setEnabled(true);

    // Update Discord icon based on current profile
    updateDiscordNamedIcon();

    // Keep menu shortcuts in sync with the active profile
    updateMenuShortcuts();
}

void TDetachedWindow::updateDiscordNamedIcon()
{
    Host* pHost = nullptr;
    auto pHostManager = HostManager::self();

    if (!mCurrentProfileName.isEmpty() && pHostManager) {
        pHost = pHostManager->getHost(mCurrentProfileName);
    }

    const QString gameName = pHost ? pHost->getDiscordGameName() : QString();
    const bool hasCustom = pHost && !pHost->getDiscordInviteURL().isEmpty();

    if (hasCustom) {
        mpActionDiscord->setIconText(mudlet::gameDiscordLabel(QFontMetrics(mpActionDiscord->font()).elidedText(gameName, Qt::ElideRight, 90)));
        mpActionDiscord->setToolTip(utils::richText(mudlet::gameDiscordToolTip(gameName).toHtmlEscaped()));
    } else {
        // Without an invite of the game's own these open Mudlet's server
        mpActionDiscord->setIconText(qsl("Discord"));
        // An empty tooltip falls back to the action's own text
        mpActionDiscord->setToolTip(QString());
    }
    // Null when createMenus() found no mudlet to build the menus against
    if (mpHelpMenuDiscordAction) {
        if (hasCustom) {
            mpHelpMenuDiscordAction->setText(mudlet::gameDiscordLabel(gameName));
            mpHelpMenuDiscordAction->setStatusTip(mudlet::gameDiscordToolTip(gameName));
        } else {
            //: This is an item in the "Help" menu in the menubar of a detached Mudlet window.
            mpHelpMenuDiscordAction->setText(tr("&Discord"));
            //: This explains the "Discord" item in the "Help" menu in the menubar of a detached Mudlet window.
            mpHelpMenuDiscordAction->setStatusTip(tr("Open a link to Discord."));
        }
    }

    // Show/hide Mudlet Discord action based on whether game has custom invite
    if (mpActionMudletDiscord->isVisible() != hasCustom) {
        mpActionMudletDiscord->setVisible(hasCustom);
    }
}

void TDetachedWindow::updateToolbarForProfile(Host* pHost)
{
    Q_UNUSED(pHost)
    // Update toolbar actions based on the provided host/profile
    // This method is called from mudlet's updateDetachedWindowToolbars()
    updateToolBarActions();
    updateWindowTitle();
    updateTabIndicator();
}

void TDetachedWindow::updateWindowTitle()
{
    QString title;

    if (mProfileConsoleMap.size() == 1) {
        // Single profile - use the simple format
        Host* pHost = nullptr;

        if (!mCurrentProfileName.isEmpty()) {
            if (auto pHostManager = HostManager::self()) {
                pHost = pHostManager->getHost(mCurrentProfileName);
            }
            //: This is the title of a Mudlet window which was detached from the main Mudlet window, and %1 is the name of the profile.
            title = tr("Mudlet - %1 (Detached)").arg(mCurrentProfileName);
        } else {
            //: This is the title of a Mudlet window which was detached from the main Mudlet window, but has no profile loaded.
            title = tr("Mudlet (Detached)");
        }

        if (pHost) {
            title += qsl(" - ");
            const QAbstractSocket::SocketState state = pHost->mTelnet.getConnectionState();
            bool isConnected = (state == QAbstractSocket::ConnectedState);
            bool isConnecting = (state == QAbstractSocket::ConnectingState || state == QAbstractSocket::HostLookupState);

            if (isConnected) {
                if (!pHost->getUrl().isEmpty()) {
                    //: This text will be added to the title of a detached Mudlet window, if it is currently connected. The whole title will be like "Mudlet PROFILENAME (Detached) - Connected to GAMENAME"
                    title += tr("Connected to %1").arg(pHost->getUrl());
                } else {
                    //: This text will be part of to the title of a detached Mudlet window, if it is currently connected but we don't know to where. The whole title will be like "Mudlet PROFILENAME (Detached) - Connected"
                    title += tr("Connected");
                }
            } else if (isConnecting) {
                //: This text will be part of the title of a detached Mudlet window, if it is about to be connected. The whole title will be like "Mudlet PROFILENAME (Detached) - Connecting..."
                title += tr("Connecting...");
            } else {
                //: This text will be part of the title of a detached Mudlet window, if it is not connected. The whole title will be like "Mudlet PROFILENAME (Detached) - Disconnected"
                title += tr("Disconnected");
            }
        }
    } else {
        // Multiple profiles - show count and current
        //: This is the title of a Mudlet window which was detached from the main Mudlet window, and has several profiles opened in this window (or none, briefly, while it closes). %n is the number of profiles, never 1, and %1 is the name of the profile currently shown.
        title = tr("Mudlet (%n profiles) - %1 (Detached)", nullptr, mProfileConsoleMap.size()).arg(mCurrentProfileName);
    }

    // Any profile this window holds, not only the one it is showing: a window
    // whose second tab has the microphone open is still a window with an open
    // microphone, and its title is the only place that says so once it is behind
    // something else.
    if (auto pMudlet = mudlet::self()) {
        for (const QString& profileName : mProfileConsoleMap.keys()) {
            const QString marker = pMudlet->microphoneMarkerFor(profileName);
            if (!marker.isEmpty()) {
                title += marker;
                break;
            }
        }
    }

    setWindowTitle(title);
}

void TDetachedWindow::updateTabIndicator(int tabIndex)
{
    if (!mpTabBar || mpTabBar->count() == 0) {
        return;
    }

    // If no tab index specified, update current tab
    if (tabIndex == -1) {
        tabIndex = mpTabBar->currentIndex();
    }

    if (tabIndex < 0 || tabIndex >= mpTabBar->count()) {
        // Stale index can occur during tab-removal races; not an error.
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "TDetachedWindow::updateTabIndicator: invalid tab index" << tabIndex << "(tab count" << mpTabBar->count() << ")";
#endif
        return;
    }

    QString profileName = mpTabBar->tabData(tabIndex).toString();

    if (profileName.isEmpty()) {
        return;
    }

    auto pMudlet = mudlet::self();
    if (!pMudlet) {
        return;
    }

    // Get the host and determine connection status
    Host* pHost = HostManager::self()->getHost(profileName);
    TabConnectionIndicator state = TabConnectionIndicator::None;

    // Only show connection indicators if the global setting is enabled
    if (pMudlet->showTabConnectionIndicators()) {
        if (pHost) {
            switch (pHost->mTelnet.getConnectionState()) {
            case QAbstractSocket::ConnectedState:
                state = TabConnectionIndicator::Connected;
                break;
            case QAbstractSocket::ConnectingState:
            case QAbstractSocket::HostLookupState:
                state = TabConnectionIndicator::Connecting;
                break;
            default:
                state = TabConnectionIndicator::Disconnected;
                break;
            }
        } else {
            state = TabConnectionIndicator::Error;
        }
    }

    QString displayText = profileName;

    // Apply CDC identifier prefix if debug mode is active (like main window does)
    if (TDebug::smDebugMode && pHost) {
        QString debugTag = TDebug::getTag(pHost);

        if (!debugTag.isEmpty()) {
            displayText = debugTag + profileName;
        }
    }

    mpTabBar->setTabText(tabIndex, displayText);
    mpTabBar->setTabConnectionIndicator(tabIndex, state);
}

void TDetachedWindow::updateAllTabIndicators()
{
    if (!mpTabBar) {
        return;
    }

    // Update all tabs in this detached window
    for (int i = 0; i < mpTabBar->count(); ++i) {
        updateTabIndicator(i);
    }
}

void TDetachedWindow::updateDockWidgetVisibilityForProfile(const QString& profileName)
{
    // Clear the global map dock widget reference first
    mpMapDockWidget = nullptr;

#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "TDetachedWindow::updateDockWidgetVisibilityForProfile: Starting for profile" << profileName << "- mDockWidgetMap.size():" << mDockWidgetMap.size();

    // Track if we found and showed a dock widget for the current profile
    bool currentProfileHasVisibleDockWidget = false;
#endif

    // Collect dock widgets to process to avoid iterator invalidation
    QList<QPair<QString, QPointer<QDockWidget>>> dockWidgetsToProcess;

    for (auto&& [key, dockWidget] : mDockWidgetMap.asKeyValueRange()) {
        if (dockWidget) {
            dockWidgetsToProcess.append(qMakePair(key, dockWidget));
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "TDetachedWindow: Found dock widget in map:" << key << "isVisible:" << dockWidget->isVisible();
#endif
        } else {
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "TDetachedWindow: Found null dock widget in map for key:" << key;
#endif
        }
    }

    // Process dock widgets without iterating over the map directly
    for (const auto& dockPair : dockWidgetsToProcess) {
        const QString& dockKey = dockPair.first;
        QPointer<QDockWidget> dockWidget = dockPair.second;

        // Check if the dock widget still exists and is in our map
        if (!dockWidget || !mDockWidgetMap.contains(dockKey)) {
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "TDetachedWindow: Skipping dock widget" << dockKey << "- widget exists:" << (dockWidget != nullptr) << "in map:" << mDockWidgetMap.contains(dockKey);
#endif
            continue;
        }

        // Check if this docked widget belongs to the current profile
        if (dockKey.startsWith("map_")) {
            QString dockProfileName = dockKey.mid(4); // Remove "map_" prefix
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "TDetachedWindow: Processing map dock" << dockKey << "profile:" << dockProfileName << "current:" << profileName;
#endif

            if (dockProfileName == profileName) {
                // This dock widget belongs to the current profile
                // Check the user's preference for dock widget visibility
                bool shouldBeVisible = mDockWidgetUserPreference.value(dockKey, false);
#if defined(DEBUG_WINDOW_HANDLING)
                qDebug() << "TDetachedWindow: Found dock widget for current profile" << profileName << "currently visible:" << dockWidget->isVisible() << "should be visible:" << shouldBeVisible;
#endif

                // Show or hide based on intended visibility
                if (shouldBeVisible) {
                    dockWidget->show();
                    dockWidget->raise();

                    // Set this as the global map dock widget reference
                    mpMapDockWidget = dockWidget;
#if defined(DEBUG_WINDOW_HANDLING)
                    currentProfileHasVisibleDockWidget = true;
                    qDebug() << "TDetachedWindow: Dock widget should be visible - showing and setting as active";
#endif
                } else {
                    // Block signals to prevent user preference from being updated by system-initiated change
                    dockWidget->blockSignals(true);
                    dockWidget->setVisible(false);
                    dockWidget->blockSignals(false);
#if defined(DEBUG_WINDOW_HANDLING)
                    qDebug() << "TDetachedWindow: Dock widget should be hidden - respecting user preference";
#endif
                }

                // Ensure the map's active mapper points to our detached instance (if visible)
                if (auto pHostManager = HostManager::self()) {
                    if (auto pHost = pHostManager->getHost(profileName)) {
                        if (auto pMap = pHost->mpMap.data()) {
                            auto mapWidget = dockWidget->widget();

                            if (auto detachedMapper = qobject_cast<dlgMapper*>(mapWidget)) {
                                // Only set as active mapper if the dock widget should be visible
                                if (shouldBeVisible) {
                                    pMap->setMapper(detachedMapper);
#if defined(DEBUG_WINDOW_HANDLING)
                                    qDebug() << "TDetachedWindow: Set active mapper for profile" << profileName;
#endif
                                }
                            }
                        }
                    }
                }
            } else {
                // This dock widget belongs to a different profile - hide it
#if defined(DEBUG_WINDOW_HANDLING)
                qDebug() << "TDetachedWindow: Hiding dock widget for different profile" << dockProfileName;
#endif
                // Block signals to prevent user preference from being updated by system-initiated change
                dockWidget->blockSignals(true);
                dockWidget->setVisible(false);
                dockWidget->blockSignals(false);

                // Restore main mapper for the other profile
                if (auto pHostManager = HostManager::self()) {
                    if (auto pHost = pHostManager->getHost(dockProfileName)) {
                        pHost->restoreOwnMapper();
                    }
                }
            }
        }
        // Add other dock widget types here as they are implemented
    }

    // Debug output to help track dock widget visibility changes
#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "TDetachedWindow::updateDockWidgetVisibilityForProfile:" << profileName << "- Found visible dock widget:" << currentProfileHasVisibleDockWidget
             << "- Total dock widgets:" << dockWidgetsToProcess.size() << "- mpMapDockWidget set:" << (mpMapDockWidget != nullptr);
#endif
}

// changeEvent() syncs the checkmarks
void TDetachedWindow::slot_toggleFullScreenView()
{
    mudlet::toggleFullScreen(this);
}

void TDetachedWindow::slot_toggleAlwaysOnTop()
{
    mudlet::setWindowStaysOnTop(this, !(windowFlags() & Qt::WindowStaysOnTopHint));
}

void TDetachedWindow::slot_toggleToolBarVisibility()
{
    if (!mpToolBar) {
        return;
    }

    bool newVisibility = !isToolBarVisible();

    // Prevent lockout: cannot hide toolbar when menu bar is configured to never show
    if (!newVisibility && !canHideToolBar()) {
        mpToolBar->toggleViewAction()->setChecked(true);
        mpToolBar->setVisible(true);
        if (mpActionToggleToolBar) {
            mpActionToggleToolBar->setChecked(true);
        }
        return;
    }

    auto mudletInstance = mudlet::self();
    if (!mudletInstance) {
        qWarning() << "TDetachedWindow::slot_toggleToolBarVisibility() - mudlet singleton is null;" << "cannot synchronize toolbar visibility.";
        return;
    }

    mudletInstance->synchronizeToolBarVisibility(newVisibility);
}

void TDetachedWindow::slot_showDetachedToolBarContextMenu(const QPoint& position)
{
    if (!mpToolBar) {
        return;
    }

    // On the heap: a script can destroy this window while the menu is open
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    //: This is a checkable toggle item in the context menu shown when right-clicking the toolbar in a detached window, to show or hide the toolbar. It appears with a checkmark when the toolbar is visible.
    QAction* toolbarToggleAction = menu->addAction(tr("Main Toolbar"));
    toolbarToggleAction->setCheckable(true);
    toolbarToggleAction->setChecked(mpToolBar->isVisible());
    // Disabled when hiding would cause lockout (menu bar also never shown)
    if (mpToolBar->isVisible() && !canHideToolBar()) {
        toolbarToggleAction->setEnabled(false);
    }
    connect(toolbarToggleAction, &QAction::triggered, this, &TDetachedWindow::slot_toggleToolBarVisibility);

    // Show the context menu at the clicked position
    menu->popup(mpToolBar->mapToGlobal(position));
}

void TDetachedWindow::setToolBarVisibility(bool visible)
{
    if (mpToolBar) {
        mpToolBar->setVisible(visible);
    }

    if (mpActionToggleToolBar) {
        mpActionToggleToolBar->setChecked(visible);
    }
}

void TDetachedWindow::setMenuBarVisibility(bool visible)
{
    menuBar()->setVisible(visible);
}

bool TDetachedWindow::isToolBarVisible() const
{
    // Returns false when mpToolBar is null — callers that distinguish
    // "hidden" from "no toolbar" should check mpToolBar directly.
    return mpToolBar ? mpToolBar->isVisible() : false;
}

bool TDetachedWindow::canHideToolBar() const
{
    auto mudletInstance = mudlet::self();
    if (!mudletInstance) {
        qWarning() << "TDetachedWindow::canHideToolBar() - mudlet singleton is null;" << "cannot determine menu bar visibility. Treating toolbar as non-hideable.";
        return false;
    }
    return mudletInstance->canHideToolBar();
}

void TDetachedWindow::slot_saveProfile()
{
    if (mCurrentProfileName.isEmpty()) {
        return;
    }

    auto pHostManager = HostManager::self();
    if (!pHostManager) {
        return;
    }

    Host* pHost = pHostManager->getHost(mCurrentProfileName);

    if (pHost) {
        pHost->saveProfileReportingFailure();
    }
}

void TDetachedWindow::slot_exportProfile()
{
    if (auto pMudlet = mudlet::self()) {
        pMudlet->slot_packageExporter();
    }
}

void TDetachedWindow::updateWindowMenu()
{
    // Don't update menu if the window is being destroyed
    if (mIsBeingDestroyed) {
        return;
    }

    auto pMudlet = mudlet::self();
    if (!pMudlet) {
        return;
    }

    // Disabled when hiding would cause lockout (menu bar also never shown)
    mpActionToggleToolBar->setEnabled(!(isToolBarVisible() && !canHideToolBar()));
    if (mpMenuMultiViewAction) {
        mpMenuMultiViewAction->setChecked(pMudlet->multiView());
    }

    // Clean up existing window list actions
    for (QAction* action : std::as_const(mWindowListActions)) {
        mpWindowMenu->removeAction(action);
        action->deleteLater();
    }

    mWindowListActions.clear();

    // Remove separator if it exists
    if (mWindowListSeparator) {
        mpWindowMenu->removeAction(mWindowListSeparator);
        mWindowListSeparator->deleteLater();
        mWindowListSeparator = nullptr;
    }

    // Get the detached windows from mudlet
    const auto& detachedWindows = pMudlet->getDetachedWindows();

    // Count total windows (main + detached)
    int totalWindows = 1; // Main window
    totalWindows += detachedWindows.size();

    // Only show window list if there are multiple windows OR if there are multiple profiles
    bool hasMultipleProfiles = HostManager::self()->getHostCount() > 1;

    if (totalWindows > 1 || hasMultipleProfiles) {
        // Add separator before window list
        mWindowListSeparator = mpWindowMenu->addSeparator();

        // Add main window profiles
        QStringList mainWindowProfiles;

        for (const auto& host : *HostManager::self()) {
            if (host && host->mainConsoleView()) {
                const QString profileName = host->getName();
                // Only include profiles that are in the main window (not detached)
                if (!detachedWindows.contains(profileName)) {
                    mainWindowProfiles.append(profileName);
                }
            }
        }

        // Add main window profiles
        if (!mainWindowProfiles.isEmpty()) {
            for (const QString& profileName : mainWindowProfiles) {
                //: This is an item in list of profiles in the "Window" menu of a detached Mudlet window. %1 is the name of the profile, and it is located not in the detached window, but in Mudlet's main window.
                QString actionText = tr("%1 (Main Window)").arg(menuItemSafe(profileName));
                QAction* profileAction = new QAction(actionText, this);
                profileAction->setCheckable(true);
                profileAction->setChecked(pMudlet->isActiveWindow() && pMudlet->getActiveHost() && pMudlet->getActiveHost()->getName() == profileName);
                profileAction->setData(profileName); // Store profile name for identification
                connect(profileAction, &QAction::triggered, this, &TDetachedWindow::slot_activateMainWindowProfile);
                mpWindowMenu->addAction(profileAction);
                mWindowListActions.append(profileAction);
            }
        }

        // Add detached window profiles
        // Collect unique detached windows to avoid duplicates
        QSet<TDetachedWindow*> uniqueDetachedWindows;

        for (const auto& detachedWindow : detachedWindows) {
            if (detachedWindow) {
                uniqueDetachedWindows.insert(detachedWindow);
            }
        }

        // Process each unique detached window
        for (TDetachedWindow* detachedWindow : uniqueDetachedWindows) {
            // Get all profiles in this detached window
            QStringList profilesInWindow = detachedWindow->getProfileNames();

            for (const QString& windowProfileName : std::as_const(profilesInWindow)) {
                //: This is an item in list of profiles in the "Window" menu of a detached Mudlet window. %1 is the name of the profile, and it is located not in Mudlet's main window, but in the detached window.
                QString actionText = tr("%1 (Detached)").arg(menuItemSafe(windowProfileName));
                QAction* profileAction = new QAction(actionText, this);
                profileAction->setCheckable(true);
                profileAction->setChecked(detachedWindow == this && detachedWindow->getCurrentProfileName() == windowProfileName);
                profileAction->setData(windowProfileName); // Store profile name for identification
                connect(profileAction, &QAction::triggered, this, &TDetachedWindow::slot_activateDetachedWindowProfile);
                mpWindowMenu->addAction(profileAction);
                mWindowListActions.append(profileAction);
            }
        }
    }
}

void TDetachedWindow::slot_activateMainWindowProfile()
{
    QAction* action = qobject_cast<QAction*>(sender());

    if (!action) {
        return;
    }

    QString profileName = action->data().toString();

    // Delegate to mudlet's main window profile activation
    mudlet* mainWindow = mudlet::self();

    if (mainWindow) {
        // Find the tab index for this profile in the main window
        int tabIndex = -1;

        for (int i = 0; i < mainWindow->mpTabBar->count(); ++i) {
            if (mainWindow->mpTabBar->tabData(i).toString() == profileName) {
                tabIndex = i;
                break;
            }
        }

        if (tabIndex >= 0) {
            mudlet::bringWindowToFront(mainWindow);

            // Switch to the specific tab
            mainWindow->mpTabBar->setCurrentIndex(tabIndex);

            // Trigger the tab change logic to ensure the profile is properly activated
            mainWindow->slot_tabChanged(tabIndex);

            updateWindowMenu(); // Refresh checkmarks
        }
    }
}

void TDetachedWindow::slot_activateDetachedWindowProfile()
{
    QAction* action = qobject_cast<QAction*>(sender());

    if (!action) {
        return;
    }

    QString profileName = action->data().toString();

    // Find which detached window contains this profile
    auto pMudlet = mudlet::self();
    if (!pMudlet) {
        return;
    }

    const auto& detachedWindows = pMudlet->getDetachedWindows();

    for (const auto& detachedWindow : detachedWindows) {
        if (detachedWindow && detachedWindow->getProfileNames().contains(profileName)) {
            mudlet::bringWindowToFront(detachedWindow);

            // Switch to the specific profile tab in the detached window
            detachedWindow->switchToProfile(profileName);

            updateWindowMenu(); // Refresh checkmarks
            break;
        }
    }
}

void TDetachedWindow::closeProfile()
{
    if (mCurrentProfileName.isEmpty()) {
        return;
    }

    // Close the current profile
    closeProfileByIndex(mpTabBar->currentIndex());
}

bool TDetachedWindow::addProfile(const QString& profileName, TMainConsole* console)
{
    if (mProfileConsoleMap.contains(profileName) || !console) {
        return false;
    }

    // Add to our map
    mProfileConsoleMap[profileName] = console;

    // Ensure window should stay visible when it has profiles
    mShouldStayVisible = true;

    // Add tab
    int tabIndex = mpTabBar->addTab(profileName);
    mpTabBar->setTabData(tabIndex, profileName);

    // Add console to stacked widget
    mpConsoleContainer->addWidget(console);

    // Force console to properly resize and fill the available space
    console->setParent(mpConsoleContainer);
    console->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    // Clear any size constraints that might have been set in the previous window
    console->setMinimumSize(0, 0);
    console->setMaximumSize(16777215, 16777215); // Qt's maximum size

    // Force immediate visibility and geometry updates
    console->setVisible(true);
    console->show();
    console->raise();

    // Multiple rounds of geometry updates to ensure proper sizing
    console->updateGeometry();
    console->adjustSize();

    // Force immediate redraw
    console->update();
    console->repaint();

    // Update the container to ensure proper layout
    mpConsoleContainer->updateGeometry();
    mpConsoleContainer->update();
    mpConsoleContainer->repaint();

    // Update tab indicator for the new tab
    updateTabIndicator(tabIndex);

    // Switch to the new profile
    mpTabBar->setCurrentIndex(tabIndex);

    // Explicitly switch to the new profile to ensure toolbar actions are updated
    switchToProfile(profileName);

    // Additional forced updates after switching to the profile
    console->updateGeometry();
    console->update();
    console->repaint();

    // Update the entire window layout
    updateGeometry();
    update();
    repaint();

    // Schedule a delayed update to handle any Qt layout timing issues
    QTimer::singleShot(10ms, this, [this, profileName]() {
        auto console = mProfileConsoleMap.value(profileName);

        if (console) {
            console->updateGeometry();
            console->adjustSize();
            console->update();
            console->repaint();
        }
    });
    // Which window holds a profile decides where its add-on commands go. This
    // covers the paths that add a profile to a window that already exists - a
    // drag into another detached window, a move between two of them - rather
    // than each of those callers separately. It is not every path: detachTab()
    // builds the window with the profile already in its map, never calling
    // this, which is why it asks for a placement of its own.
    if (auto pMudlet = mudlet::self()) {
        pMudlet->refreshAddonPlacement();
    }

    return true;
}

bool TDetachedWindow::removeProfile(const QString& profileName)
{
    if (!mProfileConsoleMap.contains(profileName)) {
        return false;
    }

    // Clean up any dock widgets for this profile before removing it
    QString mapKey = qsl("map_%1").arg(profileName);

    if (mDockWidgetMap.contains(mapKey)) {
        QPointer<QDockWidget> mapDockWidget = mDockWidgetMap.value(mapKey);

        if (mapDockWidget) {
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "TDetachedWindow::removeProfile: Cleaning up dock widget for profile" << profileName;
#endif

            // If this is the currently active map dock, clear the global reference
            if (mpMapDockWidget == mapDockWidget) {
                mpMapDockWidget = nullptr;
            }

            // Remove the dock widget from Qt's dock widget management
            QMainWindow::removeDockWidget(mapDockWidget);

            // Restore the main window's mapper before deleting our dock widget
            if (auto pHostManager = HostManager::self()) {
                if (auto pHost = pHostManager->getHost(profileName)) {
                    pHost->restoreOwnMapper();
                }
            }

            // Clean up the dock widget
            mapDockWidget->deleteLater();
        }

        // Remove from our tracking maps
        mDockWidgetMap.remove(mapKey);
        mDockWidgetUserPreference.remove(mapKey);
    }

    // Find the tab index
    int tabIndex = -1;

    for (int i = 0; i < mpTabBar->count(); ++i) {
        if (mpTabBar->tabData(i).toString() == profileName) {
            tabIndex = i;
            break;
        }
    }

    if (tabIndex == -1) {
        return false;
    }

    // Remove console from stacked widget
    auto console = mProfileConsoleMap[profileName];

    if (console) {
        mpConsoleContainer->removeWidget(console);
        // DON'T set parent to nullptr here - let the receiving window handle reparenting
        // console->setParent(nullptr);
    }

    // Remove from map
    mProfileConsoleMap.remove(profileName);

    // Remember which tab was currently selected and adjust selection intelligently
    const int currentTabIndex = mpTabBar->currentIndex();
    const int tabCount = mpTabBar->count();
    int newSelectedIndex = -1;

    // Determine what tab should be selected after removal
    if (tabCount > 1) { // There will be tabs remaining after removal
        if (tabIndex == currentTabIndex) {
            // The current tab is being removed - select an adjacent tab
            if (tabIndex < tabCount - 1) {
                // Select the next tab (same index position)
                newSelectedIndex = tabIndex;
            } else {
                // We're removing the last tab, select the previous one
                newSelectedIndex = tabIndex - 1;
            }
        } else if (tabIndex < currentTabIndex) {
            // A tab before the current one is being removed - adjust current index
            newSelectedIndex = currentTabIndex - 1;
        } else {
            // A tab after the current one is being removed - keep current index
            newSelectedIndex = currentTabIndex;
        }
    }

    mpTabBar->removeTab(tabIndex);

    // Set the new selected tab if there are remaining tabs
    if (newSelectedIndex >= 0 && newSelectedIndex < mpTabBar->count()) {
        mpTabBar->setCurrentIndex(newSelectedIndex);
    }

    // Force tab bar to update and repaint
    mpTabBar->update();
    mpTabBar->repaint();

    // Update current profile if necessary
    if (mCurrentProfileName == profileName) {
        if (mpTabBar->count() > 0) {
            // Switch to the first remaining tab
            const QString newProfileName = mpTabBar->tabData(mpTabBar->currentIndex()).toString();

            if (!newProfileName.isEmpty()) {
                switchToProfile(newProfileName);
            }
        } else {
            mCurrentProfileName.clear();
            // Update window title when no profiles remain
            updateWindowTitle();
            // Allow window to be hidden since no profiles remain
            mShouldStayVisible = false;
        }
    }

    // Ensure the window remains visible if it still has profiles
    if (mpTabBar->count() > 0) {
        // Force layout update
        mpConsoleContainer->update();

        if (layout()) {
            layout()->update();
        }

        // Ensure window is not minimized
        if (isMinimized()) {
            showNormal();
        }

        // Make sure the window is visible and on top
        setVisible(true);
        show();
        raise();
        activateWindow();

        // Force window to front on macOS
#ifdef Q_OS_MACOS
        setAttribute(Qt::WA_ShowWithoutActivating, false);
#endif

        // Force repaint to ensure visibility
        repaint();

        // Additional forced update after event processing
        update();

        // Also schedule a delayed visibility restoration in case the drag operation
        // affects window state after this method returns
        QTimer::singleShot(100ms, this, [this, profileName]() {
            if (mpTabBar->count() > 0) {
                setVisible(true);
                show();
                raise();
                activateWindow();
                repaint();
            }
        });
    }
    // The other half of the rule in addProfile() above: a profile leaving takes
    // its commands out of this window's chrome.
    if (auto pMudlet = mudlet::self()) {
        pMudlet->refreshAddonPlacement();
    }

    return true;
}

QStringList TDetachedWindow::getProfileNames() const
{
    return mProfileConsoleMap.keys();
}

QString TDetachedWindow::getCurrentProfileName() const
{
    return mCurrentProfileName;
}

TMainConsole* TDetachedWindow::getCurrentConsole() const
{
    if (mCurrentProfileName.isEmpty()) {
        return nullptr;
    }

    return mProfileConsoleMap.value(mCurrentProfileName);
}

TMainConsole* TDetachedWindow::getConsole(const QString& profileName) const
{
    return mProfileConsoleMap.value(profileName);
}

void TDetachedWindow::switchToProfile(const QString& profileName)
{
    if (!mProfileConsoleMap.contains(profileName)) {
        return;
    }

    mCurrentProfileName = profileName;

    auto console = mProfileConsoleMap[profileName];

    if (console && mpConsoleContainer) {
        // Set the current widget in the stacked container
        mpConsoleContainer->setCurrentWidget(console);

        // Ensure console has proper size policy and constraints for the container
        console->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        console->setMinimumSize(0, 0);
        console->setMaximumSize(16777215, 16777215); // Qt's maximum size

        // Force console visibility and proper sizing
        console->setVisible(true);
        console->show();
        console->raise();

        // Multiple rounds of geometry updates
        console->updateGeometry();
        console->adjustSize();

        // Force immediate redraw
        console->update();
        console->repaint();

        // Update container to ensure proper layout
        mpConsoleContainer->updateGeometry();
        mpConsoleContainer->update();
        mpConsoleContainer->repaint();

        // Force parent widget updates
        if (console->parentWidget()) {
            console->parentWidget()->updateGeometry();
            console->parentWidget()->update();
            console->parentWidget()->repaint();
        }
    }

    // Update tab selection to match the profile switch
    for (int i = 0; i < mpTabBar->count(); ++i) {
        if (mpTabBar->tabData(i).toString() == profileName) {
            if (mpTabBar->currentIndex() != i) {
                mpTabBar->setCurrentIndex(i);
            }
            mpTabBar->clearActivity(i);
            break;
        }
    }

    // Force tab bar repainting
    mpTabBar->update();
    mpTabBar->repaint();

    // Update UI for the new active profile
    updateToolBarActions();
    updateWindowTitle();
    updateTabIndicator();

    // Update docked window visibility based on the new active profile
    updateDockWidgetVisibilityForProfile(profileName);

    // Force window repainting and layout update
    updateGeometry();
    update();
    repaint();

    // Schedule a delayed update to handle any Qt layout timing issues
    QTimer::singleShot(10ms, this, [this, profileName]() {
        auto console = mProfileConsoleMap.value(profileName);

        if (console) {
            console->updateGeometry();
            console->adjustSize();
            console->update();
            console->repaint();
        }
    });

    if (auto pMudlet = mudlet::self()) {
        pMudlet->refreshAddonPlacement();
    }

    // Ensure the detached window itself gets focus and is brought to the front
    raise();
    activateWindow();
    show();
}

void TDetachedWindow::markTabActivity(const QString& profileName, const bool isLowerPriorityChange)
{
    if (profileName == mCurrentProfileName) {
        return;
    }
    mpTabBar->markActivity(profileName, isLowerPriorityChange);
}

void TDetachedWindow::slot_tabChanged(int index)
{
    if (index < 0 || index >= mpTabBar->count()) {
        return;
    }

    QString profileName = mpTabBar->tabData(index).toString();

    if (!profileName.isEmpty() && profileName != mCurrentProfileName) {
        switchToProfile(profileName);
    }
}

void TDetachedWindow::slot_tabMoved(int oldPos, int newPos)
{
    // Get the current order of profile names from the tab bar
    const QStringList& profileNamesInOrder = mpTabBar->tabNames();
    const int itemsCount = mpConsoleContainer->count();

    // Validate that tab count matches console count
    if (itemsCount != profileNamesInOrder.count()) {
        qWarning().nospace().noquote() << "TDetachedWindow::slot_tabMoved(" << oldPos << ", " << newPos << ") WARNING - mismatch in count of tabs (" << profileNamesInOrder.count()
                                       << ") and TMainConsoles (" << itemsCount << ")";
        return;
    }

    // Create a map of profile names to console widgets
    QMap<QString, TMainConsole*> consoleWidgetMap;

    for (auto&& [profileName, console] : mProfileConsoleMap.asKeyValueRange()) {
        if (console) {
            consoleWidgetMap.insert(profileName, console);
        } else {
            qWarning().nospace().noquote() << "TDetachedWindow::slot_tabMoved(" << oldPos << ", " << newPos << ") WARNING - nullptr for TMainConsole for profile: " << profileName;
        }
    }

    // Remember the currently active widget before reordering
    TMainConsole* currentActiveConsole = qobject_cast<TMainConsole*>(mpConsoleContainer->currentWidget());

    // Reorder the console widgets in the stacked widget to match the new tab order
    // Remove all widgets from the stacked widget and re-add them in the new order
    QList<TMainConsole*> widgetsToReAdd;

    for (const QString& profileName : profileNamesInOrder) {
        TMainConsole* console = consoleWidgetMap.value(profileName);

        if (console) {
            mpConsoleContainer->removeWidget(console);
            widgetsToReAdd.append(console);
        }
    }

    // Re-add the widgets in the new order
    for (TMainConsole* console : widgetsToReAdd) {
        mpConsoleContainer->addWidget(console);
    }

    // Restore the currently active widget
    if (currentActiveConsole && mpConsoleContainer->indexOf(currentActiveConsole) >= 0) {
        mpConsoleContainer->setCurrentWidget(currentActiveConsole);
    } else if (!mCurrentProfileName.isEmpty()) {
        // Fallback: use the current profile name to find the correct console
        TMainConsole* currentConsole = mProfileConsoleMap.value(mCurrentProfileName);

        if (currentConsole) {
            mpConsoleContainer->setCurrentWidget(currentConsole);
        }
    }
}

void TDetachedWindow::closeProfileByIndex(int index)
{
    if (index < 0 || index >= mpTabBar->count()) {
        return;
    }

    QString profileName = mpTabBar->tabData(index).toString();

    if (profileName.isEmpty()) {
        return;
    }

    closeProfileByName(profileName);
}

void TDetachedWindow::closeProfileByName(const QString& profileName)
{
    if (!closeProfileHere(profileName)) {
        return;
    }

    // If this was the last profile, close the detached window
    if (mProfileConsoleMap.isEmpty()) {
        // Signal that this window is closing to update multi-view controls
        // Since the profile map is now empty, closeEvent() won't emit windowClosed signals
        // so we need to notify the main window about the window closure here
        emit windowClosed(profileName);

        QTimer::singleShot(0ms, this, [this] {
            close();
        });
    }
}

// Whether the profile left this window. One held off by a nested event loop, or whose save question was cancelled, stays.
bool TDetachedWindow::closeProfileHere(const QString& profileName)
{
    const QPointer<TMainConsole> console = mProfileConsoleMap.value(profileName);
    Host* pNamedHost = HostManager::self() ? HostManager::self()->getHost(profileName) : nullptr;
    // Matched by console as well as name: a tab left by a profile closed some other way must not close one loaded
    // under its name since. A QPointer, as the save question runs the event loop and the Host may be gone after it.
    const QPointer<Host> pHost = (pNamedHost && pNamedHost->mainConsoleView() == console.data()) ? pNamedHost : nullptr;
    // Waited out here, not in mudlet::slot_closeProfileByName(): its retry closes the profile without this window
    // being told, which would leave a tab with no console behind
    if (pHost && pHost->waitingForProfileSave()) {
        QTimer::singleShot(50ms, this, [this, profileName]() {
            if (mProfileConsoleMap.contains(profileName)) {
                closeProfileByName(profileName);
            }
        });
        return false;
    }

    if (pHost) {
        if (auto pMudlet = mudlet::self()) {
            pMudlet->slot_closeProfileByName(profileName);
        }
        if (pHost && !pHost->isClosingDown()) {
            return false;
        }
    }

    removeProfile(profileName);
    // Or deleting this window could delete the console ahead of the closeHost() that owns it
    if (console) {
        console->setParent(nullptr);
    }
    return true;
}

void TDetachedWindow::checkForWindowMergeOpportunity()
{
    // Don't check for merges if we're in the process of closing or reattaching
    if (mIsReattaching || !isVisible() || !isActiveWindow()) {
        return;
    }

    // Don't check if we have no profiles
    if (mProfileConsoleMap.isEmpty()) {
        return;
    }

    // Get our window geometry
    const QRect ourRect = geometry();

    // Get list of all detached windows from mudlet
    auto mudletInstance = mudlet::self();

    if (!mudletInstance) {
        return;
    }

    // Look for overlapping detached windows
    const auto& detachedWindows = mudletInstance->getDetachedWindows();

    for (const auto& otherWindow : detachedWindows) {
        // Skip ourselves
        if (otherWindow == this || !otherWindow || !otherWindow->isVisible()) {
            continue;
        }

        const QRect otherRect = otherWindow->geometry();

        // Check if windows significantly overlap (more than 50% of smaller window)
        const QRect intersection = ourRect.intersected(otherRect);

        if (intersection.isEmpty()) {
            continue;
        }

        const int ourArea = ourRect.width() * ourRect.height();
        const int otherArea = otherRect.width() * otherRect.height();
        const int intersectionArea = intersection.width() * intersection.height();
        const int smallerArea = qMin(ourArea, otherArea);

        // If overlap is significant (more than 60% of the smaller window)
        if (intersectionArea > (smallerArea * 0.6)) {
            // Automatically merge windows
            performWindowMerge(otherWindow);
            break; // Only merge with one window at a time
        }
    }
}

void TDetachedWindow::performWindowMerge(TDetachedWindow* otherWindow)
{
    if (!otherWindow || otherWindow == this || mIsReattaching) {
        return;
    }

    // Additional safety checks
    if (!isVisible() || !otherWindow->isVisible()) {
        return;
    }

    // Prevent multiple merge operations for the same windows
    static QSet<QPair<TDetachedWindow*, TDetachedWindow*>> activeMergeOperations;
    const auto mergePair = qMakePair(this, otherWindow);
    const auto reverseMergePair = qMakePair(otherWindow, this);

    if (activeMergeOperations.contains(mergePair) || activeMergeOperations.contains(reverseMergePair)) {
        return;
    }

    activeMergeOperations.insert(mergePair);

    // Get profile names for the merge
    const QStringList ourProfiles = getProfileNames();

    if (ourProfiles.isEmpty()) {
        activeMergeOperations.remove(mergePair);
        return;
    }

    // Automatically merge without prompting - defer the operation to avoid timing issues
    QTimer::singleShot(0ms, this, [this, otherWindow, ourProfiles, mergePair]() {
        // Check if the other window is still valid
        if (!otherWindow) {
            return;
        }

        // Set flag to prevent cleanup during merge
        mIsReattaching = true;

        // Merge all our profiles into the other window
        for (const QString& profileName : ourProfiles) {
            // Double-check the profile still exists in this window
            if (mProfileConsoleMap.contains(profileName)) {
                emit profileDetachToWindowRequested(profileName, otherWindow);
            }
        }
    });

    // Clean up the active merge tracking after a delay
    QTimer::singleShot(100ms, [mergePair]() {
        activeMergeOperations.remove(mergePair);
    });
}

void TDetachedWindow::logWindowState(const QString& context)
{
    Q_UNUSED(context)
    // Simplified debug output for critical state information only
    if (mShouldStayVisible && mpTabBar && mpTabBar->count() > 0 && !isVisible()) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "TDetachedWindow [" << context << "] WARNING: Window should stay visible but is hidden - profiles:" << getProfileCount();
#endif
    }
}

// Helper method to temporarily set the active host for actions
void TDetachedWindow::withCurrentProfileActive(const std::function<void()>& action)
{
    auto mudletInstance = mudlet::self();

    if (!mudletInstance || mCurrentProfileName.isEmpty()) {
        return;
    }

    Host* pHost = HostManager::self()->getHost(mCurrentProfileName);

    if (!pHost) {
        return;
    }

    // Store the current active host
    Host* previousActiveHost = mudletInstance->mpCurrentActiveHost;

    // Temporarily set our profile's host as active
    mudletInstance->mpCurrentActiveHost = pHost;

    // Execute the action
    action();

    // Restore the previous active host
    mudletInstance->mpCurrentActiveHost = previousActiveHost;
}

// Helper method for script editor dialogs to reduce code duplication
void TDetachedWindow::showScriptEditorDialog(std::function<void(dlgTriggerEditor*)> showMethod)
{
    // Store the originating profile for focus restoration
    QString originatingProfile = mCurrentProfileName;

    withCurrentProfileActive([this, originatingProfile, showMethod]() {
        auto mudletInstance = mudlet::self();
        if (!mudletInstance) {
            return;
        }

        Host* pHost = mudletInstance->getActiveHost();
        if (!pHost) {
            return;
        }

        dlgTriggerEditor* pEditor = HostDialogs::editor(pHost);

        // Use centralized focus restoration with this detached window as target
        mudlet::setupEditorFocusRestoration(pEditor, originatingProfile, this);

        // Call the specific show method (slot_showAliases, slot_showTimers, etc.)
        if (showMethod) {
            showMethod(pEditor);
        }

        // Show and activate the editor
        pEditor->raise();
        pEditor->showNormal();
        pEditor->activateWindow();
    });
}

// Detached window specific toolbar action slots
void TDetachedWindow::slot_connectProfile()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_showConnectionDialog();
    });
}

void TDetachedWindow::slot_disconnectProfile()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_disconnect();
    });
}

void TDetachedWindow::slot_reconnectProfile()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_reconnect();
    });
}

void TDetachedWindow::slot_closeCurrentProfile()
{
    // Use the detached window's own close profile logic instead of
    // delegating to the main window, which would use the wrong tab bar
    closeProfile();
}

void TDetachedWindow::slot_closeApplication()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->close();
    });
}

void TDetachedWindow::slot_showTriggerDialog()
{
    showScriptEditorDialog([](dlgTriggerEditor* pEditor) {
        pEditor->slot_showTriggers();
    });
}

void TDetachedWindow::slot_showAliasDialog()
{
    showScriptEditorDialog([](dlgTriggerEditor* pEditor) {
        pEditor->slot_showAliases();
    });
}

void TDetachedWindow::slot_showTimerDialog()
{
    showScriptEditorDialog([](dlgTriggerEditor* pEditor) {
        pEditor->slot_showTimers();
    });
}

void TDetachedWindow::slot_showActionDialog()
{
    showScriptEditorDialog([](dlgTriggerEditor* pEditor) {
        pEditor->slot_showActions();
    });
}

void TDetachedWindow::slot_showScriptDialog()
{
    showScriptEditorDialog([](dlgTriggerEditor* pEditor) {
        pEditor->slot_showScripts();
    });
}

void TDetachedWindow::slot_showKeyDialog()
{
    showScriptEditorDialog([](dlgTriggerEditor* pEditor) {
        pEditor->slot_showKeys();
    });
}

void TDetachedWindow::slot_showVariableDialog()
{
    showScriptEditorDialog([](dlgTriggerEditor* pEditor) {
        pEditor->slot_showVariables();
    });
}

void TDetachedWindow::slot_showMapperDialog()
{
    if (mCurrentProfileName.isEmpty()) {
        return;
    }

    auto mudletInstance = mudlet::self();
    if (!mudletInstance) {
        return;
    }

    Host* pHost = HostManager::self()->getHost(mCurrentProfileName);
    if (!pHost) {
        return;
    }

    auto pMap = pHost->mpMap.data();
    if (!pMap) {
        return;
    }

    if (pHost->interceptMapperButton()) {
        return;
    }

    // Close any existing map for this profile in other windows first
    QString mapKey = qsl("map_%1").arg(mCurrentProfileName);

    // Check if main window has a map for this profile and close it
    auto mainMapDock = mudletInstance->getMainWindowDockWidget(mapKey);

    if (mainMapDock && mainMapDock->isVisible()) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "TDetachedWindow: Closing main window map for profile" << mCurrentProfileName << "to prevent conflicts";
#endif
        // Block signals to prevent user preference from being updated by system-initiated change
        mainMapDock->blockSignals(true);
        mainMapDock->setVisible(false);
        mainMapDock->blockSignals(false);
    }

    // Check other detached windows for conflicting maps
    const auto& detachedWindows = mudletInstance->getDetachedWindows();

    for (const auto& otherWindow : detachedWindows) {
        if (otherWindow && otherWindow != this) {
            auto otherMapDock = otherWindow->getDockWidget(mapKey);

            if (otherMapDock && otherMapDock->isVisible()) {
#if defined(DEBUG_WINDOW_HANDLING)
                qDebug() << "TDetachedWindow: Closing map in other detached window for profile" << mCurrentProfileName;
#endif
                // Block signals to prevent user preference from being updated by system-initiated change
                otherMapDock->blockSignals(true);
                otherMapDock->setVisible(false);
                otherMapDock->blockSignals(false);
            }
        }
    }

    // Check if we already have a mapper dock widget for this profile
    QPointer<QDockWidget> existingMapDock = mDockWidgetMap.value(mapKey);

    if (existingMapDock) {
        // Toggle visibility of existing mapper and update global reference
        bool newVisibility = !existingMapDock->isVisible();
        existingMapDock->setVisible(newVisibility);

        // Update mpMapDockWidget to point to the current profile's map if it's being shown
        if (newVisibility) {
            mpMapDockWidget = existingMapDock;

            // Ensure the map's active mapper points to our detached instance
            auto mapWidget = existingMapDock->widget();
            if (auto detachedMapper = qobject_cast<dlgMapper*>(mapWidget)) {
                pMap->setMapper(detachedMapper);
            }
        } else if (mpMapDockWidget == existingMapDock) {
            // If we're hiding the current map, clear the global reference and restore main mapper
            mpMapDockWidget = nullptr;

            // Restore the main window's mapper as the active one
            pHost->restoreOwnMapper();
        }
        return;
    }

    // Create a new docked mapper widget for this profile
    //: This is to create a new docked mapper widget for a profile in a detached Mudlet window. %1 is the name of the profile.
    auto newMapDockWidget = new QDockWidget(tr("Map - %1").arg(mCurrentProfileName), this);
    newMapDockWidget->setObjectName(qsl("dockMap_%1_detached").arg(mCurrentProfileName));
    newMapDockWidget->setAttribute(Qt::WA_ShowWithoutActivating);

    // Store the main window's mapper temporarily so we can restore it later
    QPointer<dlgMapper> mainMapper = pMap->mapper();
    QPointer<QDockWidget> mainDockWidget = (pHost->mainConsoleView() ? pHost->mainConsoleView()->mpDockableMapWidget : nullptr);

    // Create a new mapper instance for the detached window
    // We need to copy player room style details first
    pHost->getPlayerRoomStyleDetails(
            pMap->mPlayerRoomStyle, pMap->mPlayerRoomOuterDiameterPercentage, pMap->mPlayerRoomInnerDiameterPercentage, pMap->mPlayerRoomOuterColor, pMap->mPlayerRoomInnerColor);

    // Create the mapper dialog
    auto detachedMapper = new dlgMapper(newMapDockWidget, pHost, pMap);
    detachedMapper->setStyleSheet(pHost->mProfileStyleSheet);
    newMapDockWidget->setWidget(detachedMapper);

    // CRITICAL: Set the map's active mapper to our detached instance
    // This ensures map updates go to our detached window instead of the main window
    pMap->setMapper(detachedMapper);

    // Initialize the mapper
    if (pMap->mpRoomDB && !pMap->mpRoomDB->isEmpty()) {
        detachedMapper->mp2dMap->init();
        detachedMapper->updateAreaComboBox();
        detachedMapper->resetAreaComboBoxToPlayerRoomArea();
        detachedMapper->show();
    }

    // Add the dock widget to this detached window
    QMainWindow::addDockWidget(Qt::RightDockWidgetArea, newMapDockWidget);

    // Store reference in our map for cleanup and profile-specific access
    mDockWidgetMap[mapKey] = newMapDockWidget;

    // Set user preference to true since we're initially showing this dock widget
    mDockWidgetUserPreference[mapKey] = true;

    // Set global reference to the currently active map
    mpMapDockWidget = newMapDockWidget;

    // Connect to handle dock widget visibility changes
    connect(newMapDockWidget, &QDockWidget::visibilityChanged, this, [this, mapKey](bool visible) {
        auto mapDockWidget = mDockWidgetMap.value(mapKey);
        if (!mapDockWidget) {
            return;
        }

        // Track user-initiated visibility changes - always update user preference
        // to ensure dock widget state is properly tracked regardless of which profile is active
        mDockWidgetUserPreference[mapKey] = visible;
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "TDetachedWindow: User changed dock widget visibility for" << mapKey << "to" << visible;
#endif

        // Extract profile name from mapKey to safely look up objects
        QString profileName = mapKey;
        if (profileName.startsWith("map_")) {
            profileName = profileName.mid(4); // Remove "map_" prefix
        }

        // Safely get the host and map - they might be null during shutdown
        auto pHostManager = HostManager::self();
        if (!pHostManager) {
            return;
        }

        Host* pHost = pHostManager->getHost(profileName);
        if (!pHost) {
            return;
        }

        auto pMap = pHost->mpMap.data();
        if (!pMap) {
            return;
        }

        if (!visible) {
            // If this is the currently active map dock, clear the global reference
            if (mpMapDockWidget == mapDockWidget) {
                mpMapDockWidget = nullptr;
            }

            // Restore the main window's mapper as the active one when hiding
            pHost->restoreOwnMapper();
        } else {
            // When showing, set this as the active mapper
            mpMapDockWidget = mapDockWidget;

            // Ensure the map's active mapper points to our detached instance
            auto mapWidget = mapDockWidget->widget();
            if (auto detachedMapper = qobject_cast<dlgMapper*>(mapWidget)) {
                pMap->setMapper(detachedMapper);
            }
        }

#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "TDetachedWindow: Map dock visibility changed for" << mapKey << "visible:" << visible;
#endif
    });

    // Show the dock widget
    newMapDockWidget->show();
}

void TDetachedWindow::slot_showHelpDialog()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_showHelpDialog();
    });
}

void TDetachedWindow::slot_showPreferencesDialog()
{
    withCurrentProfileActive([this]() {
        // Store originating profile for focus restoration
        QString originatingProfile = mCurrentProfileName;

        auto mudletInstance = mudlet::self();
        if (!mudletInstance) {
            return;
        }

        Host* pHost = mudletInstance->getActiveHost();

        // Open preferences dialog
        mudletInstance->slot_showPreferencesDialog();

        // Position the preferences dialog on the same screen as this detached window
        auto pPrefs = pHost ? HostDialogs::of(pHost).mpDlgProfilePreferences : mudletInstance->mpDlgProfilePreferences;
        if (pPrefs) {
            widgetutils::positionDialogOnParentScreen(pPrefs, this);

            // Set up focus restoration for the preferences dialog to return to this detached window
            mudletInstance->setupPreferencesFocusRestoration(pPrefs);
        }
    });
}

void TDetachedWindow::slot_showNotesDialog()
{
    withCurrentProfileActive([this]() {
        // Store originating profile for focus restoration
        QString originatingProfile = mCurrentProfileName;

        auto mudletInstance = mudlet::self();
        if (!mudletInstance) {
            return;
        }

        Host* pHost = mudletInstance->getActiveHost();
        if (!pHost) {
            return;
        }

        // Open notes dialog
        mudletInstance->slot_notes();

        // Position the notes dialog on the same screen as this detached window
        if (auto* pDialog = HostDialogs::of(pHost).mpNotePad.data()) {
            widgetutils::positionDialogOnParentScreen(pDialog, this);

            // Set up focus restoration for the notepad to return to this detached window
            mudletInstance->setupNotepadFocusRestoration(pDialog);
        }
    });
}

void TDetachedWindow::slot_showReplayDialog()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_replay();
    });
}

void TDetachedWindow::slot_showPackageManagerDialog()
{
    withCurrentProfileActive([this]() {
        // Store originating profile for focus restoration
        QString originatingProfile = mCurrentProfileName;

        auto mudletInstance = mudlet::self();
        if (!mudletInstance) {
            return;
        }

        Host* pHost = mudletInstance->getActiveHost();
        if (!pHost) {
            return;
        }

        // Open package manager dialog
        mudletInstance->slot_packageManager();

        // Position the package manager dialog on the same screen as this detached window
        if (auto* pDialog = HostDialogs::of(pHost).mpPackageManager.data()) {
            widgetutils::positionDialogOnParentScreen(pDialog, this);

            // Set up focus restoration for the package manager to return to this detached window
            mudletInstance->setupPackageManagerFocusRestoration(pDialog);
        }
    });
}

void TDetachedWindow::slot_showModuleManagerDialog()
{
    withCurrentProfileActive([this]() {
        // Store originating profile for focus restoration
        QString originatingProfile = mCurrentProfileName;

        auto mudletInstance = mudlet::self();
        if (!mudletInstance) {
            return;
        }

        Host* pHost = mudletInstance->getActiveHost();
        if (!pHost) {
            return;
        }

        // Open module manager dialog
        mudletInstance->slot_moduleManager();

        // Position the module manager dialog on the same screen as this detached window
        if (auto* pDialog = HostDialogs::of(pHost).mpModuleManager.data()) {
            widgetutils::positionDialogOnParentScreen(pDialog, this);

            // Set up focus restoration for the module manager to return to this detached window
            mudletInstance->setupModuleManagerFocusRestoration(pDialog);
        }
    });
}

void TDetachedWindow::slot_showPackageExporterDialog()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_packageExporter();
    });
}

void TDetachedWindow::slot_exportToMudletWeb()
{
    // Not through withCurrentProfileActive(): the file dialog spins an event
    // loop, which would run the main window with this profile swapped in
    if (Host* pHost = HostManager::self()->getHost(mCurrentProfileName); pHost && mudlet::self()) {
        mudlet::self()->exportToMudletWeb(pHost, this);
    }
}

void TDetachedWindow::slot_showConnectionDialog()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_showConnectionDialog();
    });
}

void TDetachedWindow::slot_showEditorDialog()
{
    showScriptEditorDialog(nullptr); // No specific method to call, just show the general editor
}

void TDetachedWindow::slot_showAboutDialog()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_showAboutDialog();
    });
}

void TDetachedWindow::slot_reportIssue()
{
    withCurrentProfileActive([this]() {
        // Access the private method via QDesktopServices to open a URL
        QDesktopServices::openUrl(QUrl("https://github.com/Mudlet/Mudlet/issues"));
    });
}

void TDetachedWindow::slot_profileDiscord()
{
    auto mudletInstance = mudlet::self();
    if (!mudletInstance || mCurrentProfileName.isEmpty()) {
        return;
    }

    Host* pHost = HostManager::self()->getHost(mCurrentProfileName);
    QString invite;
    if (pHost) {
        invite = pHost->getDiscordInviteURL();
    }

    if (invite.isEmpty()) {
        // Fall back to Mudlet Discord - call the slot directly without profile switching
        mudletInstance->slot_mudletDiscord();
    } else {
        mudletInstance->openWebPage(invite);
    }
}

void TDetachedWindow::slot_mudletDiscord()
{
    auto mudletInstance = mudlet::self();
    if (mudletInstance) {
        mudletInstance->slot_mudletDiscord();
    }
}


void TDetachedWindow::showMuteState()
{
    auto* media = MudletMedia::self();
    if (!media) {
        return;
    }
    const bool allMuted = media->allMuted();
    for (QAction* pAction : {mpMenuMuteMediaAction, mpActionMuteMedia}) {
        pAction->setChecked(allMuted);
    }
    //: Accessible name for the main toolbar button that mutes and unmutes all media
    mpButtonMute->setAccessibleName(allMuted ? mudlet::tr("Unmute all media") : mudlet::tr("Mute all media"));
    for (QAction* pAction : {mpMenuMuteAPIAction, mpActionMuteAPI}) {
        pAction->setChecked(media->apiMuted());
    }
    for (QAction* pAction : {mpMenuMuteGameAction, mpActionMuteGame}) {
        pAction->setChecked(media->gameMuted());
    }
}

void TDetachedWindow::slot_muteMedia()
{
    withCurrentProfileActive([this]() {
        MudletMedia::self()->toggleAllMuted();
    });
}

void TDetachedWindow::slot_muteAPI()
{
    withCurrentProfileActive([this]() {
        MudletMedia::self()->setApiMuted(!MudletMedia::self()->apiMuted());
    });
}

void TDetachedWindow::slot_muteGame()
{
    withCurrentProfileActive([this]() {
        MudletMedia::self()->setGameMuted(!MudletMedia::self()->gameMuted());
    });
}

void TDetachedWindow::restyleToolBarIcons()
{
    uiDesign::restyleToolBarGlyphs(mToolBarGlyphs, uiDesign::themeTokens(), mudlet::self()->colouredIcons());
    uiDesign::ToolBarOverflow::restyle(mpToolBar, uiDesign::themeTokens());

    if (mpToolBar) {
        // Unlike the main bar, no profile stylesheet is assigned here to compose after
        const QString sheet = mudlet::sheetStylesToolBars(qApp->styleSheet()) ? QString() : mudlet::toolBarShellStyleSheet(qsl("QToolBar#detachedMainToolBar"));
        if (mpToolBar->styleSheet() != sheet) {
            mpToolBar->setStyleSheet(sheet);
        }
    }
}

void TDetachedWindow::changeEvent(QEvent* event)
{
    // Don't process events if the window is being destroyed
    if (mIsBeingDestroyed) {
        QMainWindow::changeEvent(event);
        return;
    }

    if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange) {
        restyleToolBarIcons();
    }

    if (event->type() == QEvent::WindowStateChange) {
        if (mpActionFullScreenView) {
            mpActionFullScreenView->setChecked(isFullScreen());
        }
        if (mpMenuFullScreenAction) {
            mpMenuFullScreenAction->setChecked(isFullScreen());
        }

        // Check if window is being minimized
        if (windowState() & Qt::WindowMinimized) {
            mIsBeingMinimized = true;
            qDebug() << "TDetachedWindow::changeEvent: Window is being minimized";
        } else {
            // Reset the flag when window is no longer minimized
            if (mIsBeingMinimized && !(windowState() & Qt::WindowMinimized)) {
                mIsBeingMinimized = false;
                qDebug() << "TDetachedWindow::changeEvent: Window is no longer minimized";
            }
        }
    } else if (event->type() == QEvent::ActivationChange) {
        // Update window menu when window activation changes
        updateWindowMenu();
    }

    QMainWindow::changeEvent(event);
}

void TDetachedWindow::refreshTabBar()
{
    // Update all tab texts to account for CDC identifiers (like main window does)
    for (int i = 0; i < mpTabBar->count(); ++i) {
        QString profileName = mpTabBar->tabData(i).toString();
        if (!profileName.isEmpty()) {
            QString displayText = profileName;

            // Apply CDC identifier prefix if debug mode is active
            if (TDebug::smDebugMode) {
                auto pHostManager = HostManager::self();
                Host* pHost = pHostManager ? pHostManager->getHost(profileName) : nullptr;
                if (pHost) {
                    QString debugTag = TDebug::getTag(pHost);
                    if (!debugTag.isEmpty()) {
                        displayText = debugTag + profileName;
                    }
                }
            }

            mpTabBar->setTabText(i, displayText);
        }
    }
}

void TDetachedWindow::refreshAfterApplicationStyleChange()
{
    if (mpTabBar) {
        mpTabBar->refreshAfterApplicationStyleChange();
    }
    restyleToolBarIcons();
}

void TDetachedWindow::slot_closeAllProfiles()
{
    // closeEvent() closes each profile, with its save question
    close();
}

void TDetachedWindow::addTransferredDockWidget(const QString& mapKey, QDockWidget* dockWidget)
{
    // Add to the map
    mDockWidgetMap[mapKey] = dockWidget;

    // Set up signal connection for visibility changes - similar to what's done for new dock widgets
    connect(dockWidget, &QDockWidget::visibilityChanged, this, [this, mapKey](bool visible) {
        auto mapDockWidget = mDockWidgetMap.value(mapKey);
        if (!mapDockWidget) {
            return;
        }

        // Track user-initiated visibility changes - always update user preference
        // to ensure dock widget state is properly tracked regardless of which profile is active
        mDockWidgetUserPreference[mapKey] = visible;
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "TDetachedWindow: User changed dock widget visibility for" << mapKey << "to" << visible;
#endif

        // Extract profile name from mapKey to safely look up objects
        QString profileName = mapKey;

        if (profileName.startsWith("map_")) {
            profileName = profileName.mid(4); // Remove "map_" prefix
        }

        // Safely get the host and map - they might be null during shutdown
        auto pHostManager = HostManager::self();

        if (!pHostManager) {
            return;
        }

        Host* pHost = pHostManager->getHost(profileName);

        if (!pHost) {
            return;
        }

        auto pMap = pHost->mpMap.data();

        if (!pMap) {
            return;
        }

        if (!visible) {
            // If this is the currently active map dock, clear the global reference
            if (mpMapDockWidget == mapDockWidget) {
                mpMapDockWidget = nullptr;
            }

            // Restore the main window's mapper as the active one when hiding
            pHost->restoreOwnMapper();
        } else {
            // When showing, set this as the active mapper
            mpMapDockWidget = mapDockWidget;

            // Ensure the map's active mapper points to our detached instance
            auto mapWidget = mapDockWidget->widget();

            if (auto detachedMapper = qobject_cast<dlgMapper*>(mapWidget)) {
                pMap->setMapper(detachedMapper);
            }
        }

        // Update visibility for the current profile
        updateDockWidgetVisibilityForProfile(profileName);
    });
}

// Additional slot implementations for new menu actions
void TDetachedWindow::slot_toggleMap()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_showMapperDialog();
    });
}

// The Toolbox map entry toggles the mapper, so its label has to say which way
// the next activation will take it. Computed as the menu opens rather than
// tracked on every path that can show or hide a mapper.
void TDetachedWindow::slot_updateShowMapActionText()
{
    // Unlike the main window's Toolbox entry, this one runs
    // mudlet::slot_showMapperDialog(), which is not a plain toggle: a map dock
    // living in a detached window is closed there and shown in the main window
    // instead. So the label cannot come from where the mapper happens to be
    // shown - it has to predict that slot's outcome: an embedded mapper its
    // script has not hidden is toggled in place, and otherwise only a visible
    // main window map dock gets hidden; anything else ends with a map on screen.
    Host* pHost = nullptr;
    auto pMudlet = mudlet::self();
    if (!mCurrentProfileName.isEmpty() && pMudlet) {
        pHost = HostManager::self()->getHost(mCurrentProfileName);
    }
    bool willHide = false;
    if (pHost) {
        if (pHost->mainConsoleView() && pHost->mainConsoleView()->mapButtonTogglesEmbeddedMapper()) {
            willHide = pHost->mapperShown();
        } else {
            auto mainMapDock = pMudlet->getMainWindowDockWidget(qsl("map_%1").arg(mCurrentProfileName));
            willHide = mainMapDock && mainMapDock->isVisible();
        }
    }
    if (willHide) {
        //: Toolbox menu entry of a detached window while the map is on screen - activating it hides the map. Its "&" letter must differ from the other items in that menu, "Module manager" among them.
        mpMenuShowMapAction->setText(tr("Hide &map"));
    } else {
        //: Toolbox menu entry of a detached window while no map is on screen - activating it shows the map, creating it if need be. Its "&" letter must differ from the other items in that menu, "Module manager" among them.
        mpMenuShowMapAction->setText(tr("Show &map"));
    }
}

void TDetachedWindow::slot_toggleCompactInputLine()
{
    if (mCurrentProfileName.isEmpty()) {
        return;
    }

    auto pHostManager = HostManager::self();
    if (!pHostManager) {
        return;
    }

    QPointer<Host> host = pHostManager->getHost(mCurrentProfileName);
    if (!host) {
        return;
    }

    // A main command line a script placed elsewhere comes back to the footer first, leaving the setting as it was
    if (host->consoleFrontend()->resetMainCommandLineGeometry()) {
        if (host && mpMenuCompactInputLineAction) {
            mpMenuCompactInputLineAction->setChecked(host->getCompactInputLine());
        }
        return;
    }

    // Toggle the compact input line state for the current profile
    bool currentState = host->getCompactInputLine();
    host->setCompactInputLine(!currentState);
}

void TDetachedWindow::slot_toggleReplay()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_toggleReplay();
    });
}

void TDetachedWindow::slot_toggleLogging()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_toggleLogging();
    });
}

void TDetachedWindow::slot_toggleEmergencyStop()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_toggleEmergencyStop();
    });
}

void TDetachedWindow::slot_toggleTimeStamp()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_toggleTimeStamp();
    });
    syncTimeStampAction();
    // The main window's item was set while this profile stood in for its active one
    mudlet::self()->syncTimeStampAction();
}

void TDetachedWindow::syncTimeStampAction()
{
    Host* pHost = HostManager::self() ? HostManager::self()->getHost(mCurrentProfileName) : nullptr;
    mpMenuToggleTimeStampAction->setChecked(pHost && pHost->mainConsoleView() && pHost->mainConsoleView()->showTimeStamps());
}

void TDetachedWindow::slot_toggleMultiView()
{
    withCurrentProfileActive([this]() {
        mudlet::self()->slot_toggleMultiView();
    });
}

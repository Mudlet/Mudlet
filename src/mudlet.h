#ifndef MUDLET_MUDLET_H
#define MUDLET_MUDLET_H

/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2016 by Chris Leacy - cleacy1972@gmail.com              *
 *   Copyright (C) 2015-2016, 2018-2019, 2021-2024 by Stephen Lyons        *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2016-2018 by Ian Adkins - ieadkins@gmail.com            *
 *   Copyright (C) 2022 by Thiago Jung Bauermann - bauermann@kolabnow.com  *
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

#include "discord.h"
#include "HostManager.h"
#include "ShortcutsManager.h"
#include "TAppFrontend.h"
#include "uiDesign.h"
#include "utils.h"
#include <functional>
#include <memory>

#if defined(INCLUDE_UPDATER)
#include "updater.h"
#endif

#include "ui_main_window.h"
#include <QElapsedTimer>
#include <QHash>
#include <QKeySequence>
#include <QMainWindow>
#include <QMap>
#include <QPointer>
#include <QScopedPointer>
#include <QSystemTrayIcon>
#include <QTextOption>

#if defined(INCLUDE_OWN_QT6_KEYCHAIN)
#include <qtkeychain/keychain.h>
#else
#include <qt6keychain/keychain.h>
#endif
#include <array>
#include <optional>

class QAction;
class QCloseEvent;
class QDateTime;
class QDockWidget;
class QKeyEvent;
class QMediaPlayer;
class QMenu;
class QMessageBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSettings;
class QShortcut;
class QSplitter;
class QTableWidget;
class QTableWidgetItem;
class QTextEdit;
class QToolButton;
class QTimer;
class QWindow;

class dlgAboutDialog;
class dlgConnectionProfiles;
class FileOpenHandler;
class dlgIRC;
class dlgNotepad;
class dlgPackageManager;
class dlgModuleManager;
class dlgPackageExporter;
class dlgProfilePreferences;
class dlgTriggerEditor;
class Host;
class MudletWebExport;
#ifdef INCLUDE_MCPSERVER
class TMCPServer;
#endif
class MudletInstanceCoordinator;
class ShortcutManager;
struct TelnetUriData;
class TCommandPalette;
class TConsole;
class TDebugFilterBar;
class TDetachedWindow;
class TDockWidget;
class TEvent;
class TLabel;
class translation;
class TScrollBox;
class TTabBar;
class TToolBar;
class TUiTour;

class mudlet : public QMainWindow, public Ui::main_window, public TAppFrontend
{
    Q_OBJECT
    friend class ConnectionDialogOfflineProfileTest;
    friend class ConsoleSearchBarTest;
    friend class DetachedWindowPlacementTest;
    friend class TCommandPalette;

public:
    Q_DISABLE_COPY(mudlet)
    mudlet();
    ~mudlet() override;

    static bool loadEdbeeTheme(const QString& themeName, const QString& themeFile);
    static bool ensureEdbeeTheme(const QString& themeName, const QString& themeFile);
    static bool loadLuaFunctionList(const QString& fileName = qsl(":/lua-function-list.json"));
    static mudlet* self();
    // This method allows better debugging when mudlet::self() is called inappropriately.
    static void start();
    static QImage getSplashScreen(bool releaseVersion, bool testVersion);

    // These have to be "inline" to satisfy the ODR (One Definition Rule):
    inline static QVariantHash smLuaFunctionNames;
    inline static QPointer<TConsole> smpDebugConsole;
    inline static QPointer<QMainWindow> smpDebugArea;
    inline static QPointer<TDebugFilterBar> smpDebugFilterBar;
    // adjust Mudlet settings to match Steam's requirements
    inline static bool smSteamMode = false;
    // Set when a style was given with -style or QT_STYLE_OVERRIDE; the light appearance keeps it on macOS and Windows
    inline static bool smStyleChosenByPlayer = false;


    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
    void resizeEvent(QResizeEvent*) override;


    void init();
    void setupConfig();
    void warnAboutRejectedPortableRoot();
    void activateProfile(Host*);
    void switchToProfileTab(int index);
    bool profileSwitchShortcutMatches(const QKeyEvent*) const;
    static QString keySequenceForProse(const QKeySequence&);
    // What the balloon says when a second game opens: the keys that switch games for this profile
    QString profileSwitchingTip(const Host*) const;
    bool profileSwitchShortcutMatches(const Qt::Key, const Qt::KeyboardModifiers) const;
    void takeOwnershipOfInstanceCoordinator(std::unique_ptr<MudletInstanceCoordinator>);
    MudletInstanceCoordinator* getInstanceCoordinator();
    void addConsoleForNewHost(Host*);
    void adjustMenuBarVisibility();
    void adjustToolBarVisibility();
    void alertUser(Host& host, int milliseconds) override;
    // The top-level window showing the profile: a detached window once its tab has been torn off
    QWidget* profileWindow(Host* pHost);
    void announce(const QString& text, const QString& processing = QString(), bool isPlain = false) override;
    void attachDebugArea(const QString&);
    void checkUpdatesOnStart();
    void commitLayoutUpdates(bool flush = false);
    bool saveFloatingDockGeometries();
    void restoreFloatingDockGeometries();
    void growDockToSizeHint(QDockWidget*, bool onlyFromMinimum);
    void growDockToSizeHintWhenShown(QDockWidget*);
    void deleteProfileData(const QString& profile, const QString& item);
    void disableToolbarButtons();
    void doAutoLogin(const QString&, bool offline, bool useTlsThisSession = false);
    void enableToolbarButtons();
    void updateMainWindowToolbarState();
    void updateShowErrorsAction();
    void updateMapActionAvailability() override;
    void updateMainWindowTitle();
    void forceClose();
    void armForceClose() override;
    Host* getActiveHost() override;
    QList<QString> getAvailableTranslationCodes() const { return mTranslationsMap.keys(); }
    const QMap<QByteArray, QString>& getEncodingNamesMap() const { return mEncodingNameMap; }
    ShortcutsManager* shortcutsManager() const { return mpShortcutsManager.data(); }
    // Re-place and re-show add-on commands: called whenever the profile a window
    // is showing changes, or a profile moves between windows. Nothing to do with
    // the microphone; it sits here only because a detached window calls it.
    void refreshAddonPlacement();
    // The " (listening)" a window's title carries while this profile holds the
    // microphone, or nothing. Public because a detached window builds its own title.
    QString microphoneMarkerFor(const QString& profileName) const;
    // How many windows currently have add-on chrome recorded. Public only so a
    // test can see that a closed window's entry is dropped; nothing reads it.
    int addonChromeWindowCount() const { return mAddonChrome.size(); }
    // The marker the main window carries, for any profile it holds
    QString mainWindowMicrophoneMarker() const;
    const QMap<QString, QPointer<TDetachedWindow>>& getDetachedWindows() const { return mDetachedWindows; }
    bool multiView() const { return mMultiView; }
    // Out of line so mudlet.h needs no more than a forward declaration -
    // converting the QPointer this returns wants the complete type
    QDockWidget* getMainWindowDockWidget(const QString& mapKey) const;
    void removeMainWindowMapDock(const QString& profileName);
    // The profile container's size once profileName is in front, from its size now
    QSize profileContainerSizeFor(const QString& profileName, QSize containerSize, QSize consoleLeastSize) const;
    // Profiles hidden by a tab switch get no resize events of their own
    void syncHiddenProfilesSoon();
    // After a resizeDocks() on the main window, from which Qt keeps each dock side's depth
    void noteDockSidesKeepTheirDepth() { mDockSidesKeepTheirDepth = true; }
    std::optional<QSize> getImageSize(const QString&) override;
    const QLocale& getUserLocale() const { return mUserLocale; }
    // Used to enable "emergency" control recovery action - if Mudlet is
    // operating without either menubar or main toolbar showing.
    bool isControlsVisible() const;
    bool isGoingDown() { return mIsGoingDown; }
    bool quitting() const override { return mIsGoingDown; }
    QString reconnectHint() const override;
    bool closeHeldOffByEventPump(Host*) const;
    Host* loadProfile(const QString&, const bool, const QString& saveFileName = QString());
    bool loadWindowLayout() override;
    bool layoutLoading() const override { return mIsLoadingLayout; }
    bool restoringLayout() const { return mRestoringLayout; }
    // Holds callback until Qt has finished laying out the docks, and drops it if context is gone by then
    void callAfterDockLayout(QObject* context, std::function<void()> callback);
    bool callsWaitForDockLayout() const { return !mCallsAfterDockLayout.isEmpty(); }
    // For a script call that had Qt lay out the docks, so that the handlers have run by the time it returns
    void runCallsAfterDockLayout();
    enums::controlsVisibility menuBarVisibility() const { return mMenuBarVisibility; }
    bool canHideToolBar() const { return mMenuBarVisibility != enums::visibleNever; }
    bool migratePasswordsToProfileStorage();
    // Profiles whose password the last migration to profile storage could not save there, so it stays where it was
    const QStringList& passwordsNotMigratedToProfiles() const { return mPasswordsNotMigratedToProfiles; }
    bool migratePasswordsToSecureStorage();
    // Helper function to check if current version is >= specified version for backward compatibility
    bool isVersionAtLeast(const QString& minVersion);
    void onlyShowProfiles(const QStringList&);
    bool openWebPage(const QString&) override;

    // Profile validation and orphan detection
    QStringList getOrphanedProfiles();
    void reattachOrphanedProfiles();
    void processEventLoopHack() override;
    QObject* openComposer(Host*, const QString& title, const QString& text) override;
    void closeComposer(QObject* composer) override;
    QString getOpenFileName(const QString& title, const QString& location) override;
    QString getExistingDirectory(const QString& title, const QString& location) override;
    void getOpenFileNameAsync(const QString& title, const QString& location, QObject* context, std::function<void(const std::optional<QString>&)> done) override;
    void getExistingDirectoryAsync(const QString& title, const QString& location, QObject* context, std::function<void(const std::optional<QString>&)> done) override;
    void clipboardTextAsync(QObject* context, std::function<void(const std::optional<QString>&)> done) override;
    QString clipboardText() override;
    void setClipboardText(const QString& text) override;
    void readEarlySettings(const QSettings&);
    void readLateSettings(const QSettings&);
    void refreshTabBar();
    void refreshTabBarsAfterStyleChange();
    // mapFileName is a bare file name; each listed profile loads it from its own map folder
    void requestProfilesToReloadMaps(QList<QString>, const QString& mapFileName);
    bool saveWindowLayout();
    bool saveWindowLayoutForScript() override;
    bool openProfile(const QString& profileName, bool connect) override;
    bool requestProfileClose(const QString& profileName) override;
    // Destroys the profile's windows, so that none of them outlives its Host
    void profileClosing(Host* pHost) override;
    void scanForMudletTranslations(const QString&);
    void scanForQtTranslations(const QString&);
    void setAppearance(enums::Appearance, const bool& loading = false);
    void setAppStyleSheet(const QString& styleSheet) override;
    bool setClickthrough(Host*, const QString&, bool);
    void setEditorTextoptions(bool isTabsAndSpacesToBeShown, bool isLinesAndParagraphsToBeShown);
    void setEditorTreeWidgetIconSize(int);
    void setInterfaceLanguage(const QString&);
    void setMenuBarVisibility(enums::controlsVisibility);
    void setShowIconsOnMenu(const Qt::CheckState);
    void setShowMapAuditErrors(const bool);
    void setInvertMapZoom(const bool);
    void setColouredIcons(const bool);
    void setShowTabConnectionIndicators(const bool) override;
    int profileTabIndex(const QString& profileName) const override;
    bool setActiveProfileTab(const QString& profileName) override;
    std::pair<bool, QString> resizeMainWindow(Host*, int width, int height) override
    {
        resize(width, height);
        return {true, QString()};
    }
    void setupPreInstallPackages(const QString&, const QString&, const bool);
    enum class MainToolBarDensity : int {
        Compact = 0,
        Standard = 1,
        IconOnly = 2,
    };

    void setToolBarIconSize(int);
    void restyleToolBarIcons();
    QMenu* replaceAboutWithUpdateButton(const QString& toolTip);
    void restyleMainToolBar();
    void fitMainToolBar(int overrideWidth = -1);
    void queueFitMainToolBar();
    void setMainToolBarDensity(MainToolBarDensity density);
    MainToolBarDensity mainToolBarDensity() const { return mMainToolBarDensity; }
    void setMainToolBarButtonHidden(const QString& objectName, bool hidden);
    QStringList mainToolBarHiddenButtons() const;
    void resetMainToolBarButtons();
    void showCommandPalette();
    TCommandPalette* commandPalette() const;
    void restyleEmptyMainWindow();
    void updateEmptyMainWindowVisibility();
    void refreshEmptyMainWindowRecents();
    void restyleMenuBar();
    static QString toolBarShellStyleSheet(const QString& barSelector);
    static bool sheetStylesToolBars(const QString& sheet);
    static bool sheetStylesMenus(const QString& sheet);
    void setToolBarVisibility(enums::controlsVisibility);
    void showChangelogIfUpdated();
    void slot_showConnectionDialog();
    void showConnectionDialog() override { slot_showConnectionDialog(); }
    void setCompactInputLineChecked(Host* pHost, bool checked) override;
    void syncTimeStampAction();
    bool invertMapZoom() const { return mInvertMapZoom; }
    bool colouredIcons() const { return mColouredIcons; }
    bool showTabConnectionIndicators() const override { return mShowTabConnectionIndicators; }
    bool showNotification(const QString& title, const QString& text, std::optional<int> msecs) override;
    bool drawUpperLowerLevels() const override { return mDrawUpperLowerLevels; }
    // For pHost rather than the active profile, as the script editor of a profile in the background needs; closing
    // one hands focus back to pOpener while it is there, rather than bringing pHost's profile to the front
    void showModuleManager(Host* pHost, QWidget* pOpener = nullptr);
    void showPackageManager(Host* pHost, QWidget* pOpener = nullptr);
    dlgPackageExporter* showPackageExporter(Host* pHost, QWidget* pOpener = nullptr);
    void setDrawUpperLowerLevels(bool draw) override;
    // Addon toolbar button management
    int addAddonCommand(const CommandRequest& request, Host* pHost, const QString& package, QString& error) override;
    bool removeAddonCommand(int commandId, Host* pHost) override;
    bool setAddonCommandEnabled(int commandId, bool enabled, Host* pHost) override;
    bool setAddonCommandChecked(int commandId, bool checked, Host* pHost) override;
    bool setAddonCommandIcon(int commandId, const QString& icon, Host* pHost) override;
    bool setAddonCommandTooltip(int commandId, const QString& tooltip, Host* pHost) override;
    bool setAddonCommandPinned(int commandId, bool pinned, Host* pHost) override;
    bool setAddonCommandPulse(int commandId, bool enabled, const QString& color1, const QString& color2, int interval, Host* pHost, QString& error) override;
    // Every command a profile placed, dropped when it closes or resets - or only
    // those a package or module made, when one is named, on its uninstall
    void removeAddonCommandsForHost(Host* pHost, const QString& package = QString());
    // Which add-on commands hold this key, named as the player reads them.
    // The clash check only runs when a package asks for a key, and Mudlet's
    // own bindings can appear afterwards - the buffer search is switched on
    // long after a package has taken F3 - at which point Qt disables both.
    // A command belonging to another profile is reported without its name:
    // that is the other package's business and nothing this profile can act
    // on, the same rule addonShortcutUsable() follows. onlyLiveWhileShown is
    // for a key that is only live while pHost is shown: it leaves out what Qt
    // would not offer the key to then - a disabled command, and another
    // profile's command unless it is pinned, since otherwise it is hidden.
    QStringList addonCommandsUsingShortcut(const QKeySequence& sequence, const Host* pHost, const bool onlyLiveWhileShown = false) const;
    // What Mudlet's own shortcut on this key is called, empty when Mudlet has
    // nothing on it or a key binding there would still win
    QString ownShortcutUsingKey(const Qt::Key, const Qt::KeyboardModifiers) const;
    // Every other profile whose key binding a newly pinned command took, told about it.
    // The clash is only refused within the profile that is asking; see the
    // definition for why the others are told rather than turned down.
    void warnProfilesLosingBindingTo(const QKeySequence& sequence, Host* pHost, const QString& commandName);
    void applyToolBarStyleToAddonCommands();

    // Brings up the preferences dialog and selects the tab whos objectName is
    // supplied, for the given Host - or the active one if none is given:
    void showOptionsDialog(const QString&, Host* = nullptr) override;
    void startAutoLogin(const QStringList&, bool offline = false);
    void setStorePasswordsSecurely(bool storeSecurely);
    enums::controlsVisibility toolBarVisibility() const { return mToolbarVisibility; }
    void updateDiscordNamedIcon();
    // Shared with TDetachedWindow so both windows' Discord buttons read, and are translated, the same
    static QString gameDiscordLabel(const QString& gameName);
    // Plain text, for a status tip as it is; escape it before putting it in a rich text tooltip
    static QString gameDiscordToolTip(const QString& gameName);
    static void toggleFullScreen(QWidget* pWindow);
    void updateMultiViewControls();
    void writeSettings() override;
#ifdef INCLUDE_MCPSERVER
    bool mcpEnabled() const { return mEnableMCP; }
    quint16 mcpServerPort() const { return mMCPServerPort; }
    // The URL to paste into an MCP client, or an empty string while the server is down.
    QString mcpEndpoint() const;
    // The last thing that went wrong, ready to show, or an empty string when the server
    // is doing what was asked. Outlives the call that failed, so a start refused at
    // launch - when no dialog is open to be told - is still explainable afterwards.
    QString mcpLastError() const { return mMCPLastError; }
    // Starts or stops the one application-wide MCP server. Returns false and fills error
    // with a message ready to show when the assistant will not be able to reach Mudlet;
    // the caller has to show it, because every reason is one the user can act on.
    bool setMCPEnabled(bool enabled, quint16 port, QString& error);
#endif
    bool profileExists(const QString& profileName);
    bool showSplitscreenTutorial();
    void showedSplitscreenTutorial();
    bool showCompactInputLineTutorial();
    void showedCompactInputLineTutorial();
    bool showMuteAllMediaTutorial();
    void showedMuteAllMediaTutorial();
    bool showCharacterModeWarning();
    void showedCharacterModeWarning();
    // True if the player has used Mudlet long enough not to need the tutorial
    // tips or the interface tour. Memoised.
    bool experiencedMudletPlayer();
    // The two below are public only so they can be tested
    static void rememberFirstLaunch(QSettings& settings, const QString& profilesPath, const QDateTime& now);
    static bool evaluateExperiencedPlayer(const QSettings& settings, const QString& profilesPath, const QDateTime& now);

    // Telnet URI handling
    void handleTelnetUri(const QString& uri) override;
    void connectFromGameLink(const QString& uri) override;
    // Answers the question connectFromGameLink() asks, in place of the dialog; set by tests
    std::function<bool(const QString& question)> mConfirmGameLink;

    enums::Appearance mAppearance = enums::Appearance::systemSetting;
    QString backgroundOnlyStyleSheet(const QColor& fill) const;
    bool mStyleDropsButtonFrame = false;
    // approximate max duration that 'Copy as image' is allowed to take
    // (seconds):
    int mCopyAsImageTimeout = 3;

    // A list of potential dictionary languages - probably will cover a much
    // wider range of languages compared to the translations - and is intended
    // for Dictionary identification - there is a request for users to submit
    // entries in their system if they do not appear in this and thus get
    // reported in the dictionary selection as the hunspell dictionary/affix
    // filename (e.g. a "xx" or "xx_YY" form rather than "words"):
    QHash<QString, QString> mDictionaryLanguageCodeMap;
    // Used for editor area, but
    // only ::ShowTabsAndSpaces
    // and ::ShowLineAndParagraphSeparators
    // are considered/used/stored
    QTextOption::Flags mEditorTextOptions = QTextOption::Flags();
    int mEditorTreeWidgetIconSize = 0;
    bool mHasSavedLayout = false;
    bool mIsLoadingLayout = false;
    bool mRestoringLayout = false;
    QStringList mOnlyShownPredefinedProfiles;
    QPointer<dlgAboutDialog> mpAboutDlg;
    QStringList mPackagesToInstallList;
    // Test-only: PipelineBenchmark sets this so its profile measures the
    // pipeline rather than the shipped default packages.
    bool mSkipDefaultPackageInstall = false;
    QPointer<dlgConnectionProfiles> mpConnectionDialog;
    QPointer<Host> mpCurrentActiveHost;
    // Options dialog when there's no active host
    QPointer<dlgProfilePreferences> mpDlgProfilePreferences;
    // Flag to prevent connection dialog from opening during telnet:// URI processing
    bool mProcessingTelnetUri = false;
    bool mGameLinkQuestionOpen = false;
    QToolBar* mpMainToolBar = nullptr;
    // Never set on the toolbar or the menu bar directly: restyleMainToolBar() and restyleMenuBar() put it after the
    // design's rules on the same widget
    QString mMainToolBarProfileStyleSheet;
    bool mFittingMainToolBar = false;
    bool mFitMainToolBarQueued = false;
    qreal mMainToolBarFittedPointSize = 0.0;
    MainToolBarDensity mMainToolBarDensity = MainToolBarDensity::Compact;
    QSet<QString> mHiddenMainToolBarButtons;
    QPointer<TCommandPalette> mpCommandPalette;
    void applyMainToolBarCustomization();
    void slot_showMainToolBarContextMenu(const QPoint& pos);
    QList<uiDesign::ActionGlyph> mToolBarGlyphs;
    QList<uiDesign::ActionGlyph> mMenuGlyphs;
    // As a script's sheet last filled the menus' rows, at rest and under the pointer: restyleMenuBar() walks the outline
    // round a switched-on entry's icon to read on them
    QColor mMenuRowFill;
    QColor mMenuChosenRowFill;
    QPointer<ShortcutsManager> mpShortcutsManager;
    TTabBar* mpTabBar = nullptr;
    // More modern Desktop styles no longer include icons on the buttons in
    // QDialogButtonBox buttons - but some users are using Desktops (KDE4?) that
    // does use them - use this flag to determine whether we should apply our
    // icons to override some of them:
    bool mShowIconsOnDialogs = true;
    // The "Show icons on menus" setting, kept in Mudlet.ini as its number. Qt::AA_DontShowIconsInMenus is the negative:
    // PartiallyChecked (1) "Follow the system" sets it to !mShowIconsOnMenuOriginally, Unchecked (0) "Never" to true,
    // Checked (2) "Always" to false
    Qt::CheckState mShowIconsOnMenuCheckedState = Qt::PartiallyChecked;
    // Whether menus showed icons at startup, before the setting was applied: !AA_DontShowIconsInMenus as Qt set it
    bool mShowIconsOnMenuOriginally = true;
    // Whether Mudlet was the active application at the last state change, so
    // sysApplicationFocusChangeEvent is raised on a change of that and not on
    // every transition Qt reports between its inactive states
    bool mApplicationActive = true;
    // The caller's arg() fills in the ink, the fill and the hairline, in that order
    QString mTEXT_ON_BG_STYLESHEET;
    int mToolbarIconSize = 0;
    QMap<QString, translation> mTranslationsMap;
    QSystemTrayIcon mTrayIcon;
    bool mWindowMinimized = false;
    std::unique_ptr<MudletInstanceCoordinator> mInstanceCoordinator;
    // How many graphemes do we need before we run the spell checker on a "word" in the command line:
    int mMinLengthForSpellCheck = 3;
    bool mDrawUpperLowerLevels = true;
    bool mShowTabConnectionIndicators = true; // Global preference for showing connection status indicators on tabs

    qreal blinkPulseOpacity(bool isFastBlink) const;
    static qreal computeBlinkPulseOpacity(qreal blinkTimeMs, bool isFastBlink);
    void registerBlinkClient();
    void unregisterBlinkClient();


#if defined(INCLUDE_UPDATER)
    Updater* pUpdater = nullptr;
#endif


    // Asks where to save, then packs the profile for Mudlet Web's "Import .zip"
    void exportToMudletWeb(Host*, QWidget* dialogParent);

public slots:
    void slot_closeCurrentProfile();
    void slot_closeProfileRequested(int);
    void slot_closeProfileByName(const QString& profileName);
    void slot_connectionDialogueFinished(const QString&, bool);
    void slot_disconnect();
    void slot_exportToMudletWeb();
    void slot_handleToolbarVisibilityChanged(bool);
    void slot_toolbarToggleActionTriggered(bool);
#if defined(INCLUDE_UPDATER)
    void slot_manualUpdateCheck();
    void slot_updateCheckFailed(const QString& error);
    void slot_showFullChangelog();
#endif
    void slot_mapper();
    void slot_updateShowMapActionText();
    void slot_showMapperDialog(); // Enhanced mapper dialog with per-profile dock widgets
    void slot_moduleManager();
    void slot_mudletDiscord();
    void slot_multiView(const bool);
    void slot_newDataOnHost(const QString&, bool isLowerPriorityChange = false);
    void slot_notes();
    void slot_openMappingScriptsPage();
    void slot_packageExporter();
    void slot_packageManager();
    void slot_processEventLoopHackTimerRun();
    void slot_profileDiscord();
    void slot_reconnect();
    void slot_reattachAllDetachedWindows();
    void slot_toggleAlwaysOnTop();
    void slot_minimize();
    void slot_newMapWindow();
    void updateWindowMenu();
    void slot_activateMainWindowProfile();
    void slot_activateDetachedWindowProfile();
    void slot_replay();
    void slot_replayPauseToggled(const bool);
    void slot_replayStop();
    void slot_restoreMainMenu() { setMenuBarVisibility(enums::visibleAlways); }
    void slot_restoreMainToolBar() { synchronizeToolBarVisibility(true); }
    void slot_showAboutDialog();
    void slot_showHelpDialogForum();
    void slot_showHelpDialogIrc();
    void slot_showHelpDialogVideo();
    void slot_nextProfile();
    void slot_previousProfile();
    void slot_tabChanged(int);
    void slot_toggleFullScreenView();
    void slot_toggleMultiView();
    void slot_toggleTimeStamp();
    void slot_toggleReplay();
    void slot_toggleLogging();
    void slot_toggleEmergencyStop();
    void slot_toggleSpeechSilenced();
    void slot_focusWindowChanged(QWindow*);
    void slot_tabDetachRequested(int index, const QPoint& globalPos);
    void slot_tabReattachRequested(const QString& tabName, int insertIndex = -1);
    void slot_detachedWindowClosed(const QString& profileName);
    void slot_profileDetachToWindow(const QString& profileName, TDetachedWindow* targetWindow);
    void updateDetachedWindowToolbars();
    void updateMainWindowTabIndicators();
    void updateMainWindowTabBarAutoHide();
    void updateTabIndicators();               // Update all tab indicators (main window)
    void updateDetachedWindowTabIndicators(); // Update all detached window tab indicators
    void slot_showActionDialog();
    void slot_showAliasDialog();
    void slot_showEditorDialog();
    void slot_showHelpDialog();
    void slot_showKeyDialog();
    void slot_showPreferencesDialog();
    void slot_showScriptDialog();
    void slot_showUiTour();
    void slot_uiTourClosed(bool completed);
    static void restoreProfileFocus(const QString& profileName);
    // Back to pOpener if it is still there, else to the profile
    static void restoreFocusAfterTool(const QString& profileName, const QPointer<QWidget>& pOpener);
    static void bringWindowToFront(QWidget* window);
    static void setWindowStaysOnTop(QWidget* window, const bool onTop);
    static void setupEditorFocusRestoration(dlgTriggerEditor* pEditor, const QString& profileName, QWidget* targetWindow = nullptr);
    void setupNotepadFocusRestoration(dlgNotepad* pNotepad);
    void setupPackageManagerFocusRestoration(dlgPackageManager* pPackageManager, QWidget* pOpener = nullptr);
    void setupModuleManagerFocusRestoration(dlgModuleManager* pModuleManager, QWidget* pOpener = nullptr);
    void setupPackageExporterFocusRestoration(dlgPackageExporter* pPackageExporter, QWidget* pOpener = nullptr);
    void setupPreferencesFocusRestoration(dlgProfilePreferences* pPreferences);
    void slot_showTimerDialog();
    void slot_showTabContextMenu(const QPoint& position);
    void synchronizeToolBarVisibility(bool visible);
    void slot_showTriggerDialog();
    void slot_showVariableDialog();

protected:
    void childEvent(QChildEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;
    void closeEvent(QCloseEvent*) override;
    void changeEvent(QEvent*) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;


signals:
    void signal_adjustAccessibleNames();
    void signal_appearanceChanged(enums::Appearance);
    // After setAppStyleSheet(). Design rules in a sheet set on a widget outrank the application's sheet whatever their
    // selectors, so a sheet that leaves them out while a script's sheet names those controls is built again on this
    void signal_appStyleSheetChanged();
    void signal_editorTextOptionsChanged(QTextOption::Flags);
    void signal_enableFulScreenModeChanged(bool);
    void signal_guiLanguageChanged(const QString&);
    void signal_hostCreated(Host*, quint8);
    void signal_hostDestroyed(Host*, quint8);
    void signal_menuBarVisibilityChanged(const enums::controlsVisibility);
    void signal_passwordMigratedToSecure(const QString&);
    void signal_passwordsMigratedToProfiles();
    void signal_passwordsMigratedToSecure();
    void signal_characterPasswordsMigrated();
    void signal_profileActivated(Host*, quint8);
    void signal_profileMapReloadRequested(QList<QString>, const QString& mapFileName);
    void signal_setToolBarIconSize(int);
    void signal_setTreeIconSize(int);
    void signal_shortcutsChanged();
    void signal_speechSilencedChanged(bool silenced);
    void signal_showIconsOnMenusChanged(const Qt::CheckState);
    void signal_showMapAuditErrorsChanged(bool);
    void signal_colouredIconsChanged(bool);
    void signal_tabChanged(const QString&);
    void signal_toolBarVisibilityChanged(const enums::controlsVisibility);
    void signal_windowStateChanged(const Qt::WindowStates);
    void signal_showTabConnectionIndicatorsChanged(bool);
    void signal_blinkStateChanged();
    void signal_profileLoaded();

private slots:
    void slot_assignShortcutsFromProfile(Host* pHost = nullptr);
    void slot_compactInputLine(const bool);
    void slot_muteSet(bool apiNotGame, bool muted);
    void slot_replayOver();
    void slot_replaySpeedChanged(int speed);
    void slot_replayStarted();
    void slot_passwordMigratedToSecureStorage(QKeychain::Job*);
#if defined(INCLUDE_UPDATER)
    void slot_reportIssue();
#endif
    void slot_tabMoved(const int oldPos, const int newPos);
    void slot_toggleCompactInputLine();
#if defined(INCLUDE_UPDATER)
    void slot_updateAvailable();
    void slot_updateInstalled();
#endif
#if defined(Q_OS_LINUX) && !defined(INCLUDE_UPDATER)
    void slot_newVersionInstalled(const QString& version);
    void slot_restartIntoInstalledVersion();
#endif
    void slot_updateShortcuts();
    void slot_windowStateChanged(const Qt::WindowStates);
    void slot_applicationStateChanged(const Qt::ApplicationState);
    void slot_refreshTabIndicatorsDelayed();
    void slot_telnetConnectionStateChanged();


private:
    // One export at a time, whichever profile: each starts a save and holds the busy cursor
    QPointer<MudletWebExport> mpMudletWebExport;
    void assignKeySequences();
    void noticeDockSidesKeepingTheirDepth();
    void updateProfileTabColumns();
    void keepFloatingDocksOnScreen();
#ifdef INCLUDE_MCPSERVER
    // Everything setMCPEnabled() does bar the discovery file, which has to be squared
    // with whatever this leaves behind whichever way it goes
    bool startMCPServer(bool enabled, quint16 port, QString& error);
#endif
    void showUiTour(const bool skipIntroStep);
    void showUiTourOnceLoggedIn(Host* pHost);
    static bool needsCustomDarkTheme();
    void queueSystemAppearanceUpdate(Qt::ColorScheme);
    void applyAppearance(enums::Appearance, bool dark);
    void closeHost(const QString&);
    void goingDown() { mIsGoingDown = true; }
    void endProfileLoad();
    void initEdbee();
    void loadMaps();
    void loadTranslators(const QString&);
    void migrateDebugConsole(Host*);
    void setupTrayIcon();
    void setGlobalStyleSheet(const QString&);
    // For the menu bar or toolbar setting. Not const: HostManager::getHostCount() is not
    bool controlShouldBeVisible(enums::controlsVisibility);
    void reshowRequiredMainConsoles();
    void migrateNextPasswordToProfile();
    void migratePasswordToProfile(const QString& profile);
    void finishProfilePasswordMigration(const QString& profile);
    void updateReplayTimeLabel();
    QString replayTimeLabelText(const QString& time, const bool paused) const;
    void fitReplayPauseButton();
    dlgTriggerEditor* createMudletEditor();
    static void showEditorRestoringWindowState(QWidget* editor);

    // Profile detachment helper methods
    void moveProfileFromMainToDetachedWindow(const QString& profileName, int tabIndex, TDetachedWindow* targetWindow);
    void moveProfileBetweenDetachedWindows(const QString& profileName, TDetachedWindow* sourceWindow, TDetachedWindow* targetWindow);
    void moveProfileFromDetachedToMainWindow(const QString& profileName, TDetachedWindow* sourceWindow);
    int findTabIndex(const QString& profileName) const;
    void cleanupDetachedWindowsMap(); // Remove null pointers from the map
    void syncMainTabOrder();
    int mainTabSlotFor(const QString& profileName);


    inline static QPointer<mudlet> smpSelf = nullptr;

    QList<std::pair<QPointer<QObject>, std::function<void()>>> mCallsAfterDockLayout;

    QString mDefaultStyle;
    // The portable.txt that named a data directory Mudlet could not use, and the
    // directory it named, kept from setupConfig() until main() can say so on screen
    QString mRejectedPortableMarker;
    QString mRejectedPortableRoot;
    // Stores the translated names for the Encodings for the static and thus
    // const TBuffer::csmEncodingTable:
    QMap<QByteArray, QString> mEncodingNameMap;
    HostManager mHostManager;
    QKeySequence mKeySequenceCloseProfile;
    QKeySequence mKeySequenceConnect;
    QKeySequence mKeySequenceDisconnect;
    QKeySequence mKeySequenceInputLine;
    QKeySequence mKeySequenceModules;
    QKeySequence mKeySequenceMultiView;
    QKeySequence mKeySequenceMute;
    QKeySequence mKeySequenceNotepad;
    QKeySequence mKeySequenceOptions;
    QKeySequence mKeySequencePackages;
    QKeySequence mKeySequenceReconnect;
    QKeySequence mKeySequenceShowMap;
    QKeySequence mKeySequenceTriggers;
    QKeySequence mKeySequenceToggleTimeStamp;
    QKeySequence mKeySequenceToggleReplay;
    QKeySequence mKeySequenceToggleLogging;
    QKeySequence mKeySequenceToggleEmergencyStop;
    QKeySequence mKeySequenceSilenceSpeech;
    QKeySequence mKeySequenceNextProfile;
    QKeySequence mKeySequencePreviousProfile;
    std::array<QKeySequence, 9> mKeySequencesSwitchToProfile;
    bool mIsGoingDown = false;
    Qt::ColorScheme mPendingSystemColorScheme = Qt::ColorScheme::Unknown;
    bool mSystemAppearanceUpdateQueued = false;
    // A depth, not a flag: the guarded load entry points call one another
    int mProfileLoadsInProgress = 0;
    bool mCloseRequestedDuringProfileLoad = false;
    // From armForceClose() until the close it queued has run
    bool mForceClosePending = false;
    bool mForceCloseWaitReported = false;
    // Whether multi-view is in effect:
    enums::controlsVisibility mMenuBarVisibility = enums::visibleAlways;
    // Used to ensure that mudlet::slot_updateShortcuts() only runs once each
    // time the main if () logic changes state - will be true if the menu is
    // supposed to be visible, false if not and not have a value initially:
    std::optional<bool> mMenuVisibleState;
    QString mMudletDiscordInvite = qsl("https://www.mudlet.org/chat");
    bool mMultiView = false;
#ifdef INCLUDE_MCPSERVER
    bool mEnableMCP = false;
    quint16 mMCPServerPort = 11235;
    QString mMCPLastError;
    QScopedPointer<TMCPServer> mpMCPServer;
#endif
    QPointer<QAction> mpActionAbout;
    QPointer<QAction> mpActionAboutWithUpdates;
#if defined(INCLUDE_UPDATER)
    bool mUpdateInstalled = false;
    QPointer<QMessageBox> mpUpdateFailedBox;
#endif
    QPointer<QAction> mpActionAliases;
    QPointer<QAction> mpActionButtons;
    QPointer<QAction> mpActionCloseProfile;
    QPointer<QAction> mpActionCloseApplication;
    QPointer<QAction> mpActionConnect;
    QPointer<QAction> mpActionDisconnect;
    QPointer<QAction> mpActionDiscord;
    QPointer<QAction> mpActionFullScreenView;
    QPointer<QAction> mpActionHelp;
    QPointer<QAction> mpActionKeys;
    QPointer<QAction> mpActionMapper;
    QPointer<QAction> mpActionModuleManager;
    QPointer<QAction> mpActionMudletDiscord;
    QPointer<QAction> mpActionMultiView;
    QPointer<QAction> mpActionMuteMedia;
    QPointer<QAction> mpActionMuteAPI;
    QPointer<QAction> mpActionMuteGame;
    QPointer<QAction> mpActionNotes;
    QPointer<QAction> mpActionOptions;
    QPointer<QAction> mpActionPackageExporter;
    QPointer<QAction> mpActionPackageManager;
    QPointer<QAction> mpActionReconnect;
    QPointer<QAction> mpActionReplay;
    QPointer<QAction> mpActionReplayPause;
    QPointer<QAction> mpActionReplaySpeedDown;
    QPointer<QAction> mpActionReplaySpeedUp;
    QPointer<QAction> mpActionReplayStop;
    QPointer<QAction> mpActionReplayTime;
    QPointer<QAction> mpActionReportIssue;
    QPointer<QAction> mpActionScripts;
    QPointer<QAction> mpActionSpeedDisplay;
    QPointer<QAction> mpActionTimers;
    QPointer<QAction> mpActionToggleMainToolBar;
    QPointer<QAction> mpActionTriggers;
    QPointer<QAction> mpActionVariables;
    // This pair retains the path argument supplied to the corresponding
    // scanForXxxTranslations(...) method so it is available to the subsequent
    // loadTranslators(...) call
    QString mPathNameMudletTranslations;
    QString mPathNameQtTranslations;
    QPointer<QToolButton> mpButtonAbout;
    QPointer<QToolButton> mpButtonConnect;
    QPointer<QToolButton> mpButtonDiscord;
    QPointer<QToolButton> mpButtonMute;
    void buildEmptyMainWindowState();
    void openQuickConnectFromEmptyState();
    void refreshMicrophoneMarkers();
    QPointer<QToolButton> mpButtonPackageManagers;
    QHBoxLayout* mpHBoxLayout_profileContainer = nullptr;
    QPointer<QLabel> mpLabelReplaySpeedDisplay;
    QPointer<QLabel> mpLabelReplayTime;
    QPointer<QWidget> mpFocusWidgetBeforeDeactivate;
    // a list of profiles currently being migrated to secure or profile storage
    QStringList mProfilePasswordsToMigrate;
    QStringList mPasswordsNotMigratedToProfiles;
    bool mMigratingPasswordToProfile = false;
    // a list of character passwords currently being migrated to secure storage
    QList<QPair<QString, QString>> mCharacterPasswordsToMigrate;
    QPointer<QShortcut> mpShortcutCloseProfile;
    QPointer<QShortcut> mpShortcutConnect;
    QPointer<QShortcut> mpShortcutDisconnect;
    QPointer<QShortcut> mpShortcutInputLine;
    QPointer<QShortcut> mpShortcutModules;
    QPointer<QShortcut> mpShortcutMultiView;
    QPointer<QShortcut> mpShortcutMute;
    QPointer<QShortcut> mpShortcutNotepad;
    QPointer<QShortcut> mpShortcutOptions;
    QPointer<QShortcut> mpShortcutPackages;
    QPointer<QShortcut> mpShortcutReconnect;
    QPointer<QShortcut> mpShortcutShowMap;
    QPointer<QShortcut> mpShortcutTriggers;
    QPointer<QShortcut> mpShortcutToggleTimeStamp;
    QPointer<QShortcut> mpShortcutToggleReplay;
    QPointer<QShortcut> mpShortcutToggleLogging;
    QPointer<QShortcut> mpShortcutToggleEmergencyStop;
    QPointer<QShortcut> mpShortcutSilenceSpeech;
    QPointer<QShortcut> mpShortcutNextProfile;
    QPointer<QShortcut> mpShortcutPreviousProfile;
    std::array<QPointer<QShortcut>, 9> mpShortcutsSwitchToProfile;
    QPointer<QTimer> mpTimerReplay;
    QPointer<QTimer> mpBlinkTimer;
    QElapsedTimer mBlinkElapsedTimer;
    qreal mBlinkTimeMs = 0.0;
    int mBlinkClientCount = 0;
    QPointer<QToolBar> mpToolBarReplay;
    QPointer<TUiTour> mpUiTour;
    QWidget* mpWidget_profileContainer = nullptr;
    QWidget* mpEmptyMainWindowState = nullptr;
    QLabel* mpEmptyStateEmblem = nullptr;
    QLabel* mpEmptyStateHints = nullptr;
    QWidget* mpEmptyRecentsSection = nullptr;
    QHBoxLayout* mpEmptyRecentsRow = nullptr;
    QPushButton* mpEmptyOpenProfilesBtn = nullptr;
    QPushButton* mpEmptyQuickConnectBtn = nullptr;
    // read-only value to see if the interface is light or dark. To set the value,
    // use setAppearance instead
    bool mInvertMapZoom = false; // true = old behavior (inverted), false = modern behavior (non-inverted)
    bool mColouredIcons = true;
    QSplitter* mpSplitter_profileContainer = nullptr;
    // Argument to QDateTime::toString(...) to format the elapsed time display
    // on the mpToolBarReplay:
    QString mTimeFormat;
    enums::controlsVisibility mToolbarVisibility = enums::visibleNever;
    QList<QPointer<QTranslator>> mTranslatorsLoadedList;
    // An encapsulation of MudletApp::getInterfaceLanguage() in a form
    // that Qt uses to hold all the details:
    QLocale mUserLocale;
    QMap<Host*, QToolBar*> mUserToolbarMap;

    // Window menu management for multiple windows
    QList<QAction*> mWindowListActions;
    QAction* mWindowListSeparator = nullptr;

    // Addon command management. One command may stand on both surfaces at once -
    // a toolbar button and a menu item that are the same thing to the package
    // that placed it, addressed by one id and raising one event, which is how
    // Mudlet's own commands already behave.
    //
    // closeHost() and a profile reset both drop every command belonging to that
    // profile before its Host goes, so no entry should outlive its owner - the
    // QPointers are what keeps a missed path from turning into a dangling read
    // in the click handlers, which resolve pHost lazily.
    struct AddonCommand
    {
        // What the package asked for, kept because the widgets are rebuilt
        // whenever the command changes window: addAddonCommand() validates a
        // request once, and re-placing an accepted command must not be able to
        // refuse it a second time.
        CommandRequest request;
        QPointer<Host> pHost;
        // Empty for a command no package's code created
        QString package;
        // The window the widgets below currently live in; null while unplaced
        QPointer<QMainWindow> container;
        QPointer<QToolButton> button;
        QPointer<QAction> toolbarAction;
        QPointer<QAction> menuAction;
        QPointer<QTimer> pulseTimer;
        // Everything a package has set since the command was created. The
        // widgets are the surface, not the record: they are destroyed and
        // rebuilt on a move, and a state kept only in them would be lost every
        // time a profile was dragged out of the main window.
        bool enabled = true;
        bool checkable = false;
        bool checked = false;
        QString icon;
        QString tooltip;
        // Shown in whichever window the player is in, whatever profile that
        // window is showing - for a control they must be able to reach while it
        // is doing something, a microphone that is open being the case in hand.
        bool pinned = false;
        bool pulseEnabled = false;
        bool pulseState = false;
        QString pulseColor1;
        QString pulseColor2;
    };
    // The chrome one window lends to add-on commands. There is a set of these
    // per window rather than one for the application, because a detached window
    // has a toolbar and an Options menu of its own and a command belongs beside
    // the profile it was created by, wherever that profile has been dragged to.
    struct AddonChrome
    {
        QPointer<QAction> toolbarSeparator;
        QPointer<QMenu> addonsMenu;
        QHash<QMenu*, const Host*> submenuOwners;
    };
    QHash<QMainWindow*, AddonChrome> mAddonChrome;
    // The toolbar and the Options menu of a window, whichever kind it is
    QToolBar* addonToolBarFor(QMainWindow* pContainer) const;
    QMenu* addonOptionsMenuFor(QMainWindow* pContainer) const;
    QMainWindow* addonHomeContainerFor(Host* pHost) const;
    Host* addonShownProfileIn(QMainWindow* pContainer);
    QMainWindow* addonFocusedContainer();
    void refreshAddonPlacementIfAnyPinned();
    void forgetChromeOfClosedWindows();
    void hideEmptyAddonSubmenus(QMenu* pMenu);
    // The last window of ours the player was in. A pinned command follows this
    // rather than whatever holds focus now, which may be the script editor or
    // another application entirely.
    QPointer<QMainWindow> mpLastFocusedContainer;
    // Build this command's widgets in a window and apply everything the package
    // has set, or take them down again and tidy what they leave behind
    void placeAddonCommand(int commandId, AddonCommand& command, QMainWindow* pContainer);
    void unplaceAddonCommand(AddonCommand& command);
    void applyAddonCommandState(AddonCommand& command);
    // Whether the command is being created, which a menu path can still be
    // refused for, or moved into another window, which must always succeed
    enum class AddonPlacement { Creating, Moving };
    QMenu* addonMenuForPath(QMainWindow* pContainer, const QString& menuPath, const Host* pHost, QString& error, AddonPlacement placement);
    bool addonShortcutUsable(const QKeySequence& sequence, const Host* pHost, QString& error) const;
    static QString addonTooltip(const QString& tooltip);
    static QString addonPulseStyleSheet(const QString& colour);
    // Qt reads '&' in a QAction's or QToolButton's text as a mnemonic, so a
    // package's "Fish & Chips" draws without the ampersand and steals Alt+Space.
    // The clash checks compare labels after doubling, so a path part is put
    // through this before being matched against what a menu already holds.
    static QString addonLabel(const QString& name);
    // The inverse, for a message rather than a surface: a refusal quoting Qt's
    // mnemonic syntax names a label that appears nowhere on screen.
    static QString addonPlainLabel(const QString& label);
    const Host* addonCommandOwning(const QAction* action) const;
    static void applyAddonIcon(QToolButton* button, QAction* action, const QString& icon);
    void raiseAddonCommandEvent(int commandId);
    // Copy the checked state of the surface the user just activated onto the
    // other one. Qt toggles only the control that was pressed, so without this
    // a command shows a tick in the menu and none on the toolbar.
    void mirrorAddonCommandChecked(int commandId, bool checked);

    QMap<int, AddonCommand> mAddonCommands;
    // One sequence for every command, so an id names one thing or nothing
    int mNextAddonCommandId = 1;

    // amount of times the shortcut has been shown help educate new users
    int mScrollbackTutorialsShown = 0;       // Cancel split screen
    int mMuteAllMediaTutorialsShown = 0;     // Mute all media
    int mCharacterModeWarningsShown = 0;     // Character-at-a-time mode detection
    int mCompactInputLineTutorialsShown = 0; // Compact input line

    // show the tutorial maximum 3 times on a new Mudlet
    static constexpr int mScrollbackTutorialsMax = 3;       // Split screen
    static constexpr int mMuteAllMediaTutorialsMax = 3;     // Mute all media
    static constexpr int mCharacterModeWarningsMax = 3;     // Character mode
    static constexpr int mCompactInputLineTutorialsMax = 3; // Compact input line

    // Telnet URI handling methods
    QString findMatchingProfile(const QString& host, int port);
    QString createProfileForUri(const TelnetUriData& uriData);

    // Helper method for detached windows cleanup
    void saveDetachedWindowsGeometry();

    // Detached windows for profiles
    QMap<QString, QPointer<TDetachedWindow>> mDetachedWindows;
    QPointer<Host> mpProfileBeingActivated;
    // Every profile in main tab bar order, with each detached one kept behind
    // the tab it followed, so that a reattach can put it back there
    QStringList mMainTabOrder;

    // The map actions' enabled state before the active profile's
    // "mapperButton" setConfig mode is applied on top - the last baseline the
    // toolbar management functions computed
    bool mMapActionBaselineEnabled = false;

    // Dock widget management for main window per-profile widgets
    QMap<QString, QPointer<QDockWidget>> mMainWindowDockWidgetMap;
    QMap<QString, bool> mMainWindowDockWidgetUserPreference; // User's show/hide preference for dock widgets
    // Whether Qt has stopped sizing dock sides from their hints, as it does for good once a side's edge or a dock is
    // dragged, or resizeDocks() or restoreState() runs
    bool mDockSidesKeepTheirDepth = false;
    QPointer<QDockWidget> mpCurrentMapDockWidget;

    // Helper methods for detached windows
    void closeHostOfClosedDetachedWindow(const QString& profileName);
    void detachTab(int tabIndex, std::optional<QPoint> position);
    void reattachTab(const QString& profileName, int insertIndex = -1);
    TMainConsole* removeConsoleFromSplitter(const QString& profileName);
    void addConsoleToSplitter(TMainConsole* console, int index = -1);

    // Helper methods for main window dock widget management
    void updateMainWindowDockWidgetVisibilityForProfile(const QString& profileName);
    void transferDockWidgetToDetachedWindow(const QString& profileName, TDetachedWindow* detachedWindow);
    void transferDockWidgetFromDetachedWindow(const QString& profileName, TDetachedWindow* detachedWindow);
    void transferDockWidgetBetweenDetachedWindows(const QString& profileName, TDetachedWindow* sourceWindow, TDetachedWindow* targetWindow);
};


class TConsoleMonitor : public QObject
{
    Q_OBJECT

public:
    Q_DISABLE_COPY(TConsoleMonitor)
    explicit TConsoleMonitor(QObject* parent)
    : QObject(parent)
    {
    }

protected:
    bool eventFilter(QObject*, QEvent*) override;
};


// A convenience class to keep all the details for the translators for a
// specific locale code (language only "xx" or language/country "xx_YY")
// in one unified structure.
class translation
{
    // The following must have friendship so they can set private members:
    friend void mudlet::scanForMudletTranslations(const QString&);
    friend void mudlet::scanForQtTranslations(const QString&);

public:
    explicit translation(const int translationPercent = -1)
    : mTranslatedPercentage(translationPercent)
    {
    }

    const QString& getNativeName() const { return mNativeName; }
    const QString& getMudletTranslationFileName() const { return mMudletTranslationFileName; }
    const QString& getQtTranslationFileName() const { return mQtTranslationFileName; }
    const int& getTranslatedPercentage() const { return mTranslatedPercentage; }
    bool fromResourceFile() const { return mTranslatedPercentage >= 0; }

private:
    // ONLY if the translation is loaded from an embedded resource file,
    // this is the percentage complete of the translation
    int mTranslatedPercentage = -1;
    // Used for display in the profile preferences and is never translated:
    QString mNativeName;
    // filename translation is loaded from
    QString mMudletTranslationFileName;
    // Qt translation file was found to be, note that in most cases the loaded
    // file will be a "xx" language only file even though it is an "xx_YY" one
    // here:
    QString mQtTranslationFileName;
    // Similar filename locations will require adding for any 3rd party translations
    // we load!
};

#endif // MUDLET_MUDLET_H

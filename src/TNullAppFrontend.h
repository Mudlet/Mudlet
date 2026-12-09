#ifndef MUDLET_TNULLAPPFRONTEND_H
#define MUDLET_TNULLAPPFRONTEND_H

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

#include "TAppFrontend.h"
#include "TNullAppFrontendNotifier.h"
#include "TNullConsoleFrontend.h"
#include "utils.h"

#include <QKeySequence>
#include <QList>
#include <QMap>
#include <QPointer>
#include <QSet>
#include <QSize>

class QUrl;

// The application shell core code sees while there is no main window: before it is made, after it
// has gone, and in a run with no GUI. Most queries have no value and most actions fail or do nothing,
// and a file or folder dialog answers as if the player cancelled it, unless an app gave a picker.
// Profiles open and close through HostManager::self(), quitting ends the application's exec(), and the
// window layout of profiles with no main window is saved to and loaded from a file of its own.
class TNullAppFrontend : public TAppFrontend
{
public:
    using Placement = TNullConsoleFrontend::Placement;
    // User windows keyed by "profile/window", with the profile's '\' and '/' escaped by a '\', so no profile's key starts
    // another's; map widgets by profile
    struct Layout
    {
        QMap<QString, Placement> userWindows;
        QMap<QString, Placement> mapWidgets;
    };

    Host* getActiveHost() override;
    void announce(const QString&, const QString&, bool) override {}
    void showOptionsDialog(const QString&, Host*) override {}
    void showConnectionDialog() override {}
    void handleTelnetUri(const QString&) override {}
    void connectFromGameLink(const QString&) override {}
    void setCompactInputLineChecked(Host*, bool) override {}
    void armForceClose() override;
    void writeSettings() override;
    // To setWebPageOpener()'s opener, else as the main window: to the platform, which an app can take with
    // QDesktopServices::setUrlHandler()
    bool openWebPage(const QString& path) override;
    bool showNotification(const QString&, const QString&, std::optional<int>) override { return false; }
    bool drawUpperLowerLevels() const override { return mDrawUpperLowerLevels; }
    void setDrawUpperLowerLevels(bool draw) override { mDrawUpperLowerLevels = draw; }
    void updateMapActionAvailability() override {}
    bool showTabConnectionIndicators() const override { return mShowTabConnectionIndicators; }
    void setShowTabConnectionIndicators(bool show) override { mShowTabConnectionIndicators = show; }
    bool speakInBackground() const override { return mSpeakInBackground; }
    void setSpeakInBackground(bool speak) override { mSpeakInBackground = speak; }
    void alertUser(Host&, int) override {}
    std::optional<QSize> getImageSize(const QString& imageLocation) override;
    int profileTabIndex(const QString&) const override { return -1; }
    bool setActiveProfileTab(const QString& profileName) override;
    void setAppStyleSheet(const QString&) override {}
    std::pair<bool, QString> resizeMainWindow(Host*, int width, int height) override;
    bool loadWindowLayout() override;
    bool layoutLoading() const override { return mpLayoutLoad != nullptr; }
    bool saveWindowLayoutForScript() override;
    void userWindowRemoved(Host*, const QString& name) override;
    void mapWidgetRemoved(Host*) override;
    void profileClosing(Host*) override;
    void configWritten() override { emit mNotifier.configWritten(); }
    void profilesClosed() override;
    bool quitting() const override { return false; }
    bool openProfile(const QString& profileName, bool connect) override;
    bool requestProfileClose(const QString& profileName) override;
    void processEventLoopHack() override {}
    QObject* openComposer(Host*, const QString&, const QString&) override { return nullptr; }
    void closeComposer(QObject*) override {}
    // What setFilePicker() gave answers, else nothing, as a cancel, there being nobody to choose
    QString getOpenFileName(const QString& title, const QString& location) override;
    QString getExistingDirectory(const QString& title, const QString& location) override;
    // None, there being nobody to choose
    void getOpenFileNameAsync(const QString&, const QString&, QObject* context, std::function<void(const std::optional<QString>&)> done) override;
    void getExistingDirectoryAsync(const QString&, const QString&, QObject* context, std::function<void(const std::optional<QString>&)> done) override;
    // The system's clipboard while there is a QGuiApplication, else text kept here, unless setClipboard() gave one
    void clipboardTextAsync(QObject* context, std::function<void(const std::optional<QString>&)> done) override;
    QString clipboardText() override;
    void setClipboardText(const QString& text) override;
    // The clipboard of an app that embeds the session, where this process may not use the system's: read answers
    // clipboardText() and write takes setClipboardText()'s text from here on. Without both, back to its own.
    void setClipboard(std::function<QString()> read, std::function<void(const QString&)> write);
    // The file picker of an app that embeds the session: getOpenFileName() (folder false) and getExistingDirectory()
    // (folder true) answer what pick returns, an empty string for a cancel, from here on. Empty, back to nothing.
    void setFilePicker(std::function<QString(bool folder, const QString& title, const QString& location)> pick);
    // How an app that embeds the session opens a web page: openWebPage() answers what open returns for a valid URL from
    // here on, in place of QDesktopServices. Empty, back to QDesktopServices.
    void setWebPageOpener(std::function<bool(const QUrl& url)> open);
    // Refuses what the main window refuses whatever its bars show, bar clashes with the main window's own shortcuts, and
    // keeps each command for a frontend to show and activate
    int addAddonCommand(const CommandRequest& request, Host* pHost, const QString& package, QString& error) override;
    bool removeAddonCommand(int commandId, Host* pHost) override;
    bool setAddonCommandEnabled(int commandId, bool enabled, Host* pHost) override;
    bool setAddonCommandChecked(int commandId, bool checked, Host* pHost) override;
    bool setAddonCommandIcon(int commandId, const QString& icon, Host* pHost) override;
    bool setAddonCommandTooltip(int commandId, const QString& tooltip, Host* pHost) override;
    bool setAddonCommandPinned(int commandId, bool pinned, Host* pHost) override;
    bool setAddonCommandPulse(int commandId, bool enabled, const QString& color1, const QString& color2, int interval, Host* pHost, QString& error) override;

    struct AddonCommand
    {
        QPointer<Host> pHost;
        // Empty for a command no package's code created
        QString package;
        CommandRequest request;
        QString icon;
        QString tooltip;
        bool enabled = true;
        bool checkable = false;
        bool checked = false;
        bool pinned = false;
        bool pulseEnabled = false;
        QString pulseColor1;
        QString pulseColor2;
        int pulseInterval = 0;
    };
    const QMap<int, AddonCommand>& addonCommands() const { return mAddonCommands; }
    // The embedding app's own shortcuts with what holds each, refused as the main window refuses its menu keys
    struct ReservedShortcut
    {
        QKeySequence sequence;
        QString holder;
    };
    void setReservedShortcuts(const QList<ReservedShortcut>& shortcuts) { mReservedShortcuts = shortcuts; }
    const QList<ReservedShortcut>& reservedShortcuts() const { return mReservedShortcuts; }
    // As a click on the main window's button or menu item: false for a disabled or unknown command
    bool activateAddonCommand(int commandId);
    TNullAppFrontendNotifier mNotifier;

    // Why the main window refuses a request whatever it shows, or an empty string: a menu path or shortcut on a
    // command kept off the menu, a shortcut Qt cannot hold, or a pulse it cannot paint
    static QString addonRequestRefusal(const CommandRequest& request);
    static QString addonShortcutRefusal(const QString& shortcut);
    static QString addonPulseRefusal(bool onToolbar, bool enabled, const QString& color1, const QString& color2);
    // A key one of the profile's own key bindings holds, which the binding would stop answering to
    static QString addonKeyBindingRefusal(const QKeySequence& sequence, const Host* pHost);
    static QString addonShortcutTakenRefusal(const QKeySequence& sequence, const QString& holder);
    static QString addonShortcutTakenElsewhereRefusal(const QKeySequence& sequence);
    static QString addonSubmenuRefusal(const QString& pathPart);
    static QString addonLabelRefusal(const QString& name);

private:
    AddonCommand* ownedAddonCommand(int commandId, const Host* pHost);
    QString addonPlacementRefusal(const CommandRequest& request, const Host* pHost) const;
    // As the main window's, a command goes with its package, a profile reset and its profile
    void watchAddonCommandsOf(Host* pHost);
    // False if it had none to remove
    bool removeAddonCommandsOf(const Host* pHost, const QString& package = QString());

    // Held, unlike the rest, as getConfig() reads these back. Each starts at the main window's default
    // with no saved settings, until a pool with no main window reads Mudlet.ini's.
    bool mDrawUpperLowerLevels = true;
    QString mClipboardText;
    std::function<QString()> mClipboardRead;
    std::function<void(const QString&)> mClipboardWrite;
    std::function<QString(bool, const QString&, const QString&)> mFilePicker;
    std::function<bool(const QUrl&)> mWebPageOpener;
    bool mShowTabConnectionIndicators = false;
    bool mSpeakInBackground = true;
    // A pointer, as the main window keeps it, so a profile opened again under the name is not in front
    QPointer<Host> mpActiveHost;
    // Named before anyone hears of the switch, as the tab bar's current index is
    QPointer<Host> mpActivatingHost;
    struct LayoutLoad
    {
        const QMap<QString, Placement>& placements;
        // The windows open as it began, which restoreState() shows or hides, and those it has placed
        const QList<QPointer<const QObject>>& present;
        const QList<QPointer<const QObject>>& placed;
    };
    // Set while a load runs, as mudlet::mIsLoadingLayout
    const LayoutLoad* mpLayoutLoad = nullptr;
    // Since the last successful save, or a load that read the file: where each user window and map widget deleted with
    // no console view was, of a profile still open, as QMainWindow keeps a deleted dock's placeholder until
    // restoreState() replaces it
    Layout mDeleted;
    // Since the last successful save: closed profiles' windows and map widgets, newer than the file, which a load places
    // over it once the profile is open again
    Layout mClosedProfiles;
    QMap<int, AddonCommand> mAddonCommands;
    QList<ReservedShortcut> mReservedShortcuts;
    // One sequence for every profile's commands, as the main window's, so an id names one command or nothing
    int mNextAddonCommandId = 1;
    QSet<const Host*> mAddonCommandHosts;
};

#endif // MUDLET_TNULLAPPFRONTEND_H

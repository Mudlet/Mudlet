/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2013-2026 by Stephen Lyons - slysven1@pm.me             *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2016 by Chris Leacy - cleacy1972@gmail.com              *
 *   Copyright (C) 2016-2018 by Ian Adkins - ieadkins@gmail.com            *
 *   Copyright (C) 2017 by Tom Scheper - scheper@gmail.com                 *
 *   Copyright (C) 2011-2021 by Vadim Peretokin - vperetokin@gmail.com     *
 *   Copyright (C) 2022 by Thiago Jung Bauermann - bauermann@kolabnow.com  *
 *   Copyright (C) 2023-2025 by Lecker Kebap - Leris@mudlet.org            *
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


#include "mudlet.h"
#include "MudletApp.h"
#include "MudletMedia.h"
#include "MudletReplay.h"

#include "CredentialManager.h"
#include "DarkTheme.h"
#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
#include "DevFeedbackTools.h"
#endif
#include "FontManager.h"
#include "HostDialogs.h"
#if defined(Q_OS_LINUX) && !defined(INCLUDE_UPDATER)
#include "ReplacedBinaryWatcher.h"
#endif
#include "SecureStringUtils.h"
#include "TBuffer.h"
#include "TCommandLine.h"
#include "TCommandPalette.h"
#include "TConsole.h"
#include "TDebug.h"
#include "TDebugFilterBar.h"
#include "MudletInstanceCoordinator.h"
#include "MudletProxyStyle.h"
#include "MudletWebExport.h"
#include "TDetachedWindow.h"
#include "TDockWidget.h"
#include "TEvent.h"
#include "TFeatureCallout.h"
#include "TLabelModel.h"
#include "TMainConsole.h"
#include "TMap.h"
#include "TNullAppFrontend.h"
#ifdef INCLUDE_MCPSERVER
#include "TMCPBridge.h"
#include "TMCPServer.h"
#endif
#include "TMapViewManager.h"
#include "TMedia.h"
#include "TGameDetails.h"
#include "TRoomDB.h"
#include "TSpeechBridge.h"
#include "TSpellChecker.h"
#include "TTabBar.h"
#include "TToolBar.h"
#include "ToolBarOverflow.h"
#include "TUiTour.h"
#include "TelnetUri.h"
#include "UntrustedText.h"

#include "dlgAboutDialog.h"
#include "dlgComposer.h"
#include "dlgConnectionProfiles.h"
#include "dlgIRC.h"
#include "dlgMapper.h"
#include "dlgModuleManager.h"
#include "dlgNotepad.h"
#include "dlgPackageExporter.h"
#include "dlgPackageManager.h"
#include "dlgProfilePreferences.h"
#include "dlgTriggerEditor.h"
#include "discord.h"
#include "edbee/edbee.h"
#include "uiDesign.h"
#include "widgetutils.h"
#if defined(Q_OS_MACOS)
#include "MacMenuImageVisibility.h"
#endif

#include <QDataStream>
#include <QSaveFile>
#include <QAccessible>
#include <QAccessibleAnnouncementEvent>
#include <QActionGroup>
#include <QApplication>
#include <QtUiTools/quiloader.h>
#include <QDesktopServices>
#include <QFile>
#include <QClipboard>
#include <QFileDialog>
#include <QHostAddress>
#include <QJsonDocument>
#include <QImage>
#include <QKeyEvent>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkDiskCache>
#include <QMediaPlayer>
#include <QMessageBox>
#include <QPoint>
#include <QProcess>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QStyleHints>
#include <QTableWidget>
#include <QTextStream>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QTranslator>
#include <QVariantHash>
#include <QWindow>

#include <QRandomGenerator>

#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>
#include <QStyle>

#if defined(Q_OS_WINDOWS)
// For toggleFullScreen()
#include <QAbstractNativeEventFilter>
#include <Windows.h>
#include <dwmapi.h>
#endif

#if defined(Q_OS_MACOS)
// wrap in namespace since `Collection` defined in these headers will clash with Boost
namespace coreMacOS {
#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>
}
#endif

// PLACEMARKER: sample benchmarking code
// #include <nanobench.h>

using namespace std::chrono_literals;


bool TConsoleMonitor::eventFilter(QObject* obj, QEvent* event)
{
    if (event->type() == QEvent::Close) {
        TDebug::smDebugMode = false;
        mudlet::self()->refreshTabBar();
        return QObject::eventFilter(obj, event);
    }
    return QObject::eventFilter(obj, event);
}

namespace {
class DebugProfileObserver : public TDebug::ProfileObserver
{
public:
    void profilesChanged() override
    {
        if (mudlet::smpDebugFilterBar) {
            mudlet::smpDebugFilterBar->refreshProfiles();
        }
    }

    // Installed before init() makes the tab bar, and it outlives mudlet:
    void profileRenamed(const QString& newName, const QString& tag) override
    {
        if (auto* self = mudlet::self(); self && self->mpTabBar) {
            self->mpTabBar->applyPrefixToDisplayedText(newName, tag);
        }
    }

    void profileAddedInDebugMode() override
    {
        auto* self = mudlet::self();
        if (!self) {
            return;
        }
        // The profile's tab does not exist yet, so refresh them all once idle:
        QTimer::singleShot(0ms, self, [self]() {
            self->refreshTabBar();
        });
    }
};

// A child window whose transient parent's QWindow was destroyed counts as a window of its own and
// keeps Mudlet running once the main window closes, so it goes back to the window it now sits in
bool relinkIfOrphaned(QWidget* pChildWindow)
{
    QWindow* pHandle = pChildWindow->windowHandle();
    if (!pChildWindow->isWindow() || !pChildWindow->parentWidget() || !pHandle || pHandle->transientParent()) {
        return false;
    }
    QWindow* pOwnWindow = pChildWindow->parentWidget()->window()->windowHandle();
    if (!pOwnWindow || pOwnWindow == pHandle) {
        return false;
    }
    pHandle->setTransientParent(pOwnWindow);
    return true;
}

// Qt 6.12 skips Tool windows when it picks a transient parent, so a dialog opened from a
// floating dock would otherwise be stacked and minimized with the main window
void relinkPastFloatingDock(QWidget* pChildWindow)
{
    if (!pChildWindow->isWindow() || !pChildWindow->parentWidget()) {
        return;
    }
    QWindow* pHandle = pChildWindow->windowHandle();
    auto* pDock = qobject_cast<QDockWidget*>(pChildWindow->parentWidget()->window());
    if (!pHandle || !pHandle->transientParent() || !pDock || !pDock->isFloating()) {
        return;
    }
    QWindow* pDockWindow = pDock->windowHandle();
    if (pDockWindow && pHandle->transientParent() != pDockWindow) {
        pHandle->setTransientParent(pDockWindow);
    }
}

void relinkOrphansUnder(const QWidget* pWindow)
{
    const auto children = pWindow->findChildren<QWidget*>();
    for (QWidget* pChild : children) {
        relinkIfOrphaned(pChild);
    }
}

// Qt relinks only native children when it recreates a window for its first GL view, and nothing
// at all when redocking a floating dock destroys the dock's window without recreating another
class TransientParentRelinker : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Show && watched->isWidgetType()) {
            // Sent before the window is mapped, so the window manager only ever sees the dock
            relinkPastFloatingDock(static_cast<QWidget*>(watched));
            return false;
        }
        if (event->type() != QEvent::WinIdChange || !watched->isWidgetType()) {
            return false;
        }
        auto* pWindow = static_cast<QWidget*>(watched);
        if (!pWindow->isWindow()) {
            return false;
        }
        if (pWindow->internalWinId() && pWindow->windowHandle()) {
            relinkOrphansUnder(pWindow);
        } else {
            // Sent as the window is about to go, while dialogs still hold it as their transient parent
            QTimer::singleShot(0, pWindow, [pWindow]() {
                relinkOrphansUnder(pWindow);
            });
        }
        return false;
    }
};

// Closing takes a dialog with a parent down with its window, which crashes on macOS if it is a
// native file panel in exec(). A parentless one (the update dialog's Restart) outlives the close,
// and exec() clears WA_DeleteOnClose while it runs, so a self-deleting one is not in exec().
// Not just the active modal widget: a parentless one can be open over one in exec().
bool modalDialogBlocksClose()
{
    const auto windows = QApplication::topLevelWidgets();
    for (const QWidget* pWindow : windows) {
        if (pWindow->isModal() && pWindow->isVisible() && pWindow->parentWidget() && !pWindow->testAttribute(Qt::WA_DeleteOnClose)) {
            return true;
        }
    }
    return false;
}

// Qt answers an application quit (macOS Dock, logout) by closing the modal dialog before the
// main window, so closeEvent() would no longer see it although its exec() has not returned
class QuitDuringModalDialogBlocker : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() != QEvent::Quit || watched != qApp || !modalDialogBlocksClose()) {
            return false;
        }
        qWarning() << "mudlet: not quitting while a modal dialog is open.";
        event->ignore();
        return true;
    }
};
} // namespace

/*static*/ void mudlet::start()
{
    // Before any widget exists, so every rich tooltip is seen as it is set
    widgetutils::syncAccessibleDescriptionsWithToolTips();
    smpSelf = new mudlet;
    TAppFrontend::setInstance(smpSelf.data());
}

/*static*/ mudlet* mudlet::self()
{
    return smpSelf;
}

QToolBar* mudlet::addonToolBarFor(QMainWindow* pContainer) const
{
    if (pContainer == this) {
        return mpMainToolBar;
    }
    auto* pDetached = qobject_cast<TDetachedWindow*>(pContainer);
    return pDetached ? pDetached->toolBar() : nullptr;
}

QMenu* mudlet::addonOptionsMenuFor(QMainWindow* pContainer) const
{
    if (pContainer == this) {
        return menuOptions;
    }
    auto* pDetached = qobject_cast<TDetachedWindow*>(pContainer);
    return pDetached ? pDetached->optionsMenu() : nullptr;
}

// Where a command's menu item hangs, building the path's submenus as needed.
// A path part that names an existing leaf item is refused rather than
// duplicated: two entries with one label, one a command and one a submenu, is
// not something a package can have meant.
//
// That refusal is for a command being created, which is the one moment a
// package can hear it and choose another path. A command already placed has to
// arrive wherever it is moved to: a pinned one follows the player into a window
// its package never asked about, and the same profile can have put a command
// there whose name is one of this path's parts - by making it while the pinned
// one was in another window, which is where the submenu went with it. Refusing
// then takes the menu item off a command that is doing nothing wrong and does
// not give it back. The two labels sit side by side instead, for as long as the
// visit lasts.
QMenu* mudlet::addonMenuForPath(QMainWindow* pContainer, const QString& menuPath, const Host* pHost, QString& error, const AddonPlacement placement)
{
    AddonChrome& chrome = mAddonChrome[pContainer];
    if (!chrome.addonsMenu) {
        QMenu* pOptionsMenu = addonOptionsMenuFor(pContainer);
        if (!pOptionsMenu) {
            //: Refusal shown to a package whose profile is in a window with no menu of its own to place commands in
            error = tr("this window has no menu for commands to be placed in");
            return nullptr;
        }
        //: Name of the menu that packages add their own commands to, shown inside the Options menu
        chrome.addonsMenu = pOptionsMenu->addMenu(tr("Extensions"));
        // QMenu::toolTipsVisible is false by default and is not inherited from
        // the menu above, which is why Mudlet sets it on its own menus too.
        // Without it the menu half of every command's tooltip never appears,
        // leaving a documented property that only works on the toolbar.
        chrome.addonsMenu->setToolTipsVisible(true);
    }
    chrome.addonsMenu->menuAction()->setVisible(true);

    QMenu* targetMenu = chrome.addonsMenu;
    for (const QString& part : menuPath.split(qsl("/"), Qt::SkipEmptyParts)) {
        QMenu* submenu = nullptr;
        for (QAction* action : targetMenu->actions()) {
            if (action->text() != addonLabel(part)) {
                continue;
            }
            // Only this profile's own placements are in the way. Another
            // profile's command or submenu carrying the same label is not
            // something this package can see or clear, so it must not decide
            // whether this placement succeeds.
            if (QMenu* existingSubmenu = action->menu()) {
                if (chrome.submenuOwners.value(existingSubmenu) != pHost) {
                    continue;
                }
                submenu = existingSubmenu;
                break;
            }
            if (addonCommandOwning(action) != pHost) {
                continue;
            }
            if (placement == AddonPlacement::Moving) {
                continue;
            }
            error = TNullAppFrontend::addonSubmenuRefusal(part);
            return nullptr;
        }
        if (!submenu) {
            submenu = targetMenu->addMenu(addonLabel(part));
            submenu->setToolTipsVisible(true);
            chrome.submenuOwners.insert(submenu, pHost);
        }
        targetMenu = submenu;
    }
    return targetMenu;
}

// The command a menu action belongs to, or nothing when the action is not one
// of ours - which is how a label clash is judged against the same profile only.
const Host* mudlet::addonCommandOwning(const QAction* action) const
{
    for (auto it = mAddonCommands.constBegin(); it != mAddonCommands.constEnd(); ++it) {
        if (it.value().menuAction == action) {
            return it.value().pHost;
        }
    }
    return nullptr;
}

QString mudlet::addonLabel(const QString& name)
{
    return QString(name).replace(QLatin1Char('&'), QLatin1String("&&"));
}

QString mudlet::addonPlainLabel(const QString& label)
{
    QString plain;
    plain.reserve(label.size());
    for (int index = 0; index < label.size(); ++index) {
        if (label.at(index) != QLatin1Char('&')) {
            plain.append(label.at(index));
            continue;
        }
        // A doubled marker is one literal ampersand; a single one marks the
        // key that follows and is not part of the text at all
        if (index + 1 < label.size() && label.at(index + 1) == QLatin1Char('&')) {
            plain.append(QLatin1Char('&'));
            ++index;
        }
    }
    return plain;
}

// A sequence already spoken for is worse than useless: Qt disables both, and
// the "Ambiguous shortcut overload" warning goes to a console that release
// builds do not have.
bool mudlet::addonShortcutUsable(const QKeySequence& sequence, const Host* pHost, QString& error) const
{
    // Mudlet's own sequences are the authority here rather than whatever is
    // currently wired up, because where they live moves: the profile tab keys
    // have no menu counterpart and are always plain QShortcuts, and hiding the
    // menu bar moves every other one onto a QShortcut as well, clearing the
    // action it came from. A scan of QActions alone therefore answers
    // differently for the same key depending on a setting the package cannot
    // see, and says yes to Ctrl+1 in every layout.
    if (mpShortcutsManager) {
        QStringListIterator keys = mpShortcutsManager->iterator();
        while (keys.hasNext()) {
            const QString key = keys.next();
            const QKeySequence* pMudletSequence = mpShortcutsManager->getSequence(key);
            if (pMudletSequence && !pMudletSequence->isEmpty() && *pMudletSequence == sequence) {
                error = TNullAppFrontend::addonShortcutTakenRefusal(sequence, mpShortcutsManager->getLabel(key));
                return false;
            }
        }
    }

    // Every window's actions, not only this one's. A command now lives in the
    // window holding its profile, and a detached window is parentless by
    // design - so scanning this window's children alone stopped seeing a
    // detached profile's commands, and two profiles in different windows could
    // both be granted the same key. They collide the moment one is pinned into
    // the other's window, and Qt answers an ambiguous shortcut by disabling
    // both, which no release build ever prints a word about.
    QList<QAction*> candidates = findChildren<QAction*>();
    for (auto it = mDetachedWindows.constBegin(); it != mDetachedWindows.constEnd(); ++it) {
        if (it.value()) {
            candidates.append(it.value()->findChildren<QAction*>());
        }
    }

    for (const QAction* action : candidates) {
        if (action->shortcut() != sequence) {
            continue;
        }
        // The holder can be a command another profile placed, in this window or
        // another. Its name is that package's business and nothing this one can
        // act on, so the key is reported as taken without saying by whom - the
        // alternative leaks a label out of a profile the caller cannot see.
        const Host* pOwner = addonCommandOwning(action);
        if (pOwner && pOwner != pHost) {
            error = TNullAppFrontend::addonShortcutTakenElsewhereRefusal(sequence);
            return false;
        }
        // The label as the player reads it: an addon command's text carries
        // the doubled ampersand that makes Qt draw one, and Mudlet's own
        // actions carry the single marker that names their access key.
        // Quoting either hands a package a label it cannot find on screen.
        error = TNullAppFrontend::addonShortcutTakenRefusal(sequence, addonPlainLabel(action->text()));
        return false;
    }

    // Anything else holding the sequence on this window - the main console's
    // F3 buffer search, for one - has no label to quote but still ends in the
    // same ambiguous binding. Only shortcuts Qt would actually offer as a
    // candidate count: a disabled one never fires, and a Qt::WidgetShortcut
    // one fires only while its own widget is the focus widget, which a widget
    // that hands its focus to a proxy never becomes. Every TConsole builds a
    // Ctrl+W shortcut of that second kind that is not connected to anything,
    // and counting it refused Ctrl+W to every package on the platforms where
    // nothing uses it.
    //
    // The proxy is the test rather than the focus policy: setFocus() ignores
    // the policy, so a Qt::NoFocus widget holds the focus perfectly well and
    // its shortcut would then be a live candidate after all.
    for (const QShortcut* shortcut : findChildren<QShortcut*>()) {
        if (!shortcut->isEnabled() || shortcut->key() != sequence) {
            continue;
        }
        if (shortcut->context() == Qt::WidgetShortcut) {
            const QWidget* pOwner = qobject_cast<QWidget*>(shortcut->parent());
            if (!pOwner || pOwner->focusProxy()) {
                continue;
            }
        }
        //: Refusal shown to a package, %1 is a keyboard shortcut such as "Ctrl+K" that Mudlet itself already uses
        error = tr("%1 is already taken by Mudlet").arg(sequence.toString(QKeySequence::NativeText));
        return false;
    }

    // The profile's own key bindings are the one holder none of the scans above can see
    error = TNullAppFrontend::addonKeyBindingRefusal(sequence, pHost);
    if (!error.isEmpty()) {
        return false;
    }
    return true;
}

// Package text goes into a rich-text tooltip, so it has to be escaped: an
// unescaped '<' silently eats the rest of the tooltip as markup. Wrapping
// empty text would defeat the "no tooltip" case, because "<p></p>" is not an
// empty string and Qt shows an empty tooltip box for it.
// One spelling of what a pulsing button looks like. It was written out at each
// of the three places that paint one, so a change to the appearance would have
// shown up on a button only until its profile was dragged to another window.
QString mudlet::addonPulseStyleSheet(const QString& colour)
{
    return qsl("QToolButton { background-color: %1; border-radius: 4px; }").arg(colour);
}

QString mudlet::addonTooltip(const QString& tooltip)
{
    if (tooltip.isEmpty()) {
        return QString();
    }
    return utils::richText(tooltip.toHtmlEscaped());
}

void mudlet::applyAddonIcon(QToolButton* button, QAction* action, const QString& icon)
{
    QIcon resolved;
    if (icon.startsWith(qsl(":/")) || QFile::exists(icon)) {
        resolved = QIcon(icon);
    } else if (!icon.isEmpty()) {
        resolved = QIcon::fromTheme(icon);
    }
    if (button) {
        button->setIcon(resolved);
    }
    if (action) {
        action->setIcon(resolved);
    }
}

int mudlet::addAddonCommand(const CommandRequest& request, Host* pHost, const QString& package, QString& error)
{
    const bool wantsToolbar = request.surfaces != CommandSurface::Menu;
    const bool wantsMenu = request.surfaces != CommandSurface::Toolbar;

    error = TNullAppFrontend::addonRequestRefusal(request);
    if (!error.isEmpty()) {
        return -1;
    }

    // A command is only placeable if at least one surface it asks for is
    // actually on screen. addCommand() is reachable only with a profile loaded,
    // so the bit that decides each bar's visibility here is visibleMaskNormally
    // - the same test slot_handleToolbarVisibilityChanged() applies. Comparing
    // against visibleNever alone missed visibleOnlyWithoutLoadedProfile, which
    // hides the toolbar in exactly the state a package can call from, and
    // nothing looked at the menu bar at all: readLateSettings() migrates anyone
    // who asked for both bars to never show into that pair, so a default
    // command could land on two invisible surfaces.
    const bool toolbarOnScreen = (mToolbarVisibility & enums::visibleMaskNormally);
    const bool menuBarOnScreen = (mMenuBarVisibility & enums::visibleMaskNormally);
    if (!(wantsToolbar && toolbarOnScreen) && !(wantsMenu && menuBarOnScreen)) {
        if (!wantsMenu) {
            //: Refusal shown to a package that asked for a toolbar command while the toolbar is switched off. "Preferences -> General" is a menu path and should be translated the same way as those menu entries are
            error = tr("the main toolbar is hidden, so a toolbar-only command would be invisible - turn it on in Preferences -> General, or place this command on the menu too");
        } else if (!wantsToolbar) {
            //: Refusal shown to a package that asked for a menu command while the menu bar is switched off. "Preferences -> General" is a menu path and should be translated the same way as those menu entries are
            error = tr("the menu bar is hidden, so a menu-only command would be invisible - turn it on in Preferences -> General, or place this command on the toolbar too");
        } else {
            //: Refusal shown to a package that asked for a command while both the menu bar and the toolbar are switched off. "Preferences -> General" is a menu path and should be translated the same way as those menu entries are
            error = tr("both the menu bar and the main toolbar are hidden, so this command would be invisible - turn one of them on in Preferences -> General");
        }
        return -1;
    }

    QKeySequence shortcut;
    if (!request.shortcut.isEmpty()) {
        // The shortcut lives on the menu action, so a hidden menu bar takes it
        // down with the item: Mudlet's own sequences get moved onto standalone
        // QShortcuts when that happens (see assignKeySequences()), but a
        // package's cannot be, since the item is the only thing it has.
        if (!menuBarOnScreen) {
            //: Refusal shown to a package that asked for a keyboard shortcut while the menu bar is switched off. "Preferences -> General" is a menu path and should be translated the same way as those menu entries are
            error = tr("the menu bar is hidden, so a shortcut would never fire - turn it on in Preferences -> General");
            return -1;
        }
        error = TNullAppFrontend::addonShortcutRefusal(request.shortcut);
        if (!error.isEmpty()) {
            return -1;
        }
        shortcut = QKeySequence(request.shortcut);
        if (!addonShortcutUsable(shortcut, pHost, error)) {
            return -1;
        }
    }

    // Resolved here rather than in placeAddonCommand() below because the two
    // menu refusals are the package's to hear, and only a first placement can
    // refuse: once a command exists, moving it between windows must always
    // succeed. Calling it twice for the same window is harmless - the second
    // call finds the submenus the first built and returns the same menu.
    QMainWindow* pContainer = addonHomeContainerFor(pHost);
    if (wantsMenu) {
        QMenu* targetMenu = addonMenuForPath(pContainer, request.menuPath, pHost, error, AddonPlacement::Creating);
        if (!targetMenu) {
            return -1;
        }
        // The inverse of the menuPath check: a label may not be both a command
        // and a submenu in one menu, or a later menuPath naming it cannot say
        // which was meant - and the player sees the label twice. Two commands
        // sharing a label is fine, and stays fine; ids are the identity.
        for (const QAction* existing : targetMenu->actions()) {
            if (existing->menu() && existing->text() == addonLabel(request.name) && mAddonChrome[pContainer].submenuOwners.value(existing->menu()) == pHost) {
                error = TNullAppFrontend::addonLabelRefusal(request.name);
                return -1;
            }
        }
    }

    const int commandId = mNextAddonCommandId++;
    AddonCommand command;
    command.pHost = pHost;
    command.package = package;
    command.request = request;
    command.icon = request.icon;
    command.tooltip = request.tooltip;

    placeAddonCommand(commandId, command, pContainer);
    mAddonCommands[commandId] = command;
    // A package places its commands when it loads, which is not necessarily a
    // moment its profile is the one on screen - so a new command is shown or
    // hidden by the same rule as every other rather than arriving visible.
    refreshAddonPlacement();
    return commandId;
}

// Which window a command belongs in: the one holding the profile that created
// it. A profile dragged out of the main window takes its commands with it.
QMainWindow* mudlet::addonHomeContainerFor(Host* pHost) const
{
    if (pHost) {
        for (auto it = mDetachedWindows.constBegin(); it != mDetachedWindows.constEnd(); ++it) {
            if (it.value() && it.value()->getProfileNames().contains(pHost->getName())) {
                return it.value();
            }
        }
    }
    return const_cast<mudlet*>(this);
}

// Which profile a window is currently showing. A window holds several profiles
// as tabs and shows one of them, and that one decides whose commands its chrome
// carries. The main window's answer is its current tab rather than the active
// host: with a detached window in front, the active host is the profile in that
// window, while the main window is still showing whatever tab it was left on.
Host* mudlet::addonShownProfileIn(QMainWindow* pContainer)
{
    if (auto* pDetached = qobject_cast<TDetachedWindow*>(pContainer)) {
        return mHostManager.getHost(pDetached->getCurrentProfileName());
    }
    if (!mpTabBar || mpTabBar->currentIndex() < 0) {
        return nullptr;
    }
    return mHostManager.getHost(mpTabBar->tabName(mpTabBar->currentIndex()));
}

// Depth first, so an inner submenu is decided before the one holding it is
// asked whether anything visible is left.
void mudlet::hideEmptyAddonSubmenus(QMenu* pMenu)
{
    if (!pMenu) {
        return;
    }
    for (QAction* pAction : pMenu->actions()) {
        if (QMenu* pSubmenu = pAction->menu()) {
            hideEmptyAddonSubmenus(pSubmenu);
            pAction->setVisible(!pSubmenu->isEmpty());
        }
    }
}

// A detached window deletes itself when it closes, and its entry here would
// otherwise sit on a freed address for the rest of the run - taking with it a
// submenuOwners map whose QMenu keys and Host values died with the window. A
// later window or menu allocated onto one of those addresses would then match a
// dead entry and be judged against a profile that no longer exists.
//
// Keys are compared, never dereferenced, so testing them against the windows
// that are still open is safe. Pruning here rather than on a destroyed() signal
// keeps it to one rule in one place: every path that could have closed a window
// reaches this before it next places anything.
void mudlet::forgetChromeOfClosedWindows()
{
    if (mAddonChrome.size() <= 1) {
        return;
    }
    QList<QMainWindow*> doomed;
    for (auto it = mAddonChrome.constBegin(); it != mAddonChrome.constEnd(); ++it) {
        if (it.key() == this) {
            continue;
        }
        bool stillOpen = false;
        for (auto windowIt = mDetachedWindows.constBegin(); windowIt != mDetachedWindows.constEnd(); ++windowIt) {
            if (windowIt.value() == it.key()) {
                stillOpen = true;
                break;
            }
        }
        if (!stillOpen) {
            doomed.append(it.key());
        }
    }
    for (QMainWindow* pClosed : doomed) {
        mAddonChrome.remove(pClosed);
    }
}

// Focus changes are frequent and placement depends on them only while something
// is pinned, so the scan is what keeps an unpinned session from re-placing every
// command each time a window comes forward.
void mudlet::refreshAddonPlacementIfAnyPinned()
{
    for (auto it = mAddonCommands.constBegin(); it != mAddonCommands.constEnd(); ++it) {
        if (it.value().pinned) {
            refreshAddonPlacement();
            return;
        }
    }
}

// The window the player is working in, when that is one of ours. Null for the
// script editor, for Preferences, and for another application entirely.
QMainWindow* mudlet::addonFocusedContainer()
{
    QWidget* pActive = QApplication::activeWindow();
    if (!pActive) {
        return nullptr;
    }
    if (pActive == this) {
        return this;
    }
    return qobject_cast<TDetachedWindow*>(pActive);
}

// Puts every command where it belongs and shows only the ones whose profile its
// window is showing. Cheap enough to call on any change that could move one: a
// command already in the right window is only shown or hidden, and rebuilding
// is reserved for a profile that has actually changed windows.
void mudlet::refreshAddonPlacement()
{
    forgetChromeOfClosedWindows();

    for (auto it = mAddonCommands.begin(); it != mAddonCommands.end(); ++it) {
        AddonCommand& command = it.value();
        if (!command.pHost) {
            continue;
        }
        // A pinned command is one the package says the player must be able to
        // reach while it is doing something - a microphone that is open. It
        // goes to the window they are actually in, and is shown there whatever
        // profile that window is showing. Everything else stays home.
        QMainWindow* pTarget = addonHomeContainerFor(command.pHost);
        if (command.pinned) {
            // The last Mudlet window the player was in, not necessarily the one
            // with focus now: focus goes to the script editor, to Preferences,
            // and out of Mudlet altogether, and none of those mean "put this
            // back with its own profile". Dropping it home on those would take
            // a live microphone's control off the window the player is working
            // in at the moment they most need it - alt-tabbed to a browser is
            // the case a keep-listening setting exists for.
            if (mpLastFocusedContainer) {
                pTarget = mpLastFocusedContainer;
            }
        }
        if (command.container != pTarget) {
            unplaceAddonCommand(command);
            placeAddonCommand(it.key(), command, pTarget);
        }

        // Hidden rather than destroyed: switching tabs is something a player
        // does constantly, and tearing menus down and rebuilding them each time
        // would churn the submenu bookkeeping for no visible gain. A hidden
        // QAction's shortcut stops firing, which is the point - a key that
        // raises another game's event while you are looking at this one is the
        // same mistake as a button that does.
        const bool visible = command.pinned || (addonShownProfileIn(pTarget) == command.pHost);
        if (command.toolbarAction) {
            command.toolbarAction->setVisible(visible);
        }
        if (command.menuAction) {
            command.menuAction->setVisible(visible);
        }
    }

    // A submenu whose contents are all hidden is an empty popup the player can
    // still open: QMenu::isEmpty() counts visible actions, so hiding a
    // command's own item is not enough to take the "Speech" it sits under off
    // the menu with it. Walked outermost-in so that a submenu of submenus
    // settles in one pass.
    for (auto it = mAddonChrome.constBegin(); it != mAddonChrome.constEnd(); ++it) {
        if (it.value().addonsMenu) {
            hideEmptyAddonSubmenus(it.value().addonsMenu);
        }
    }

    // A separator with nothing after it is a line hanging off the end of the
    // toolbar, so it follows the commands it divides.
    for (auto it = mAddonChrome.begin(); it != mAddonChrome.end(); ++it) {
        bool anyVisible = false;
        for (auto commandIt = mAddonCommands.constBegin(); commandIt != mAddonCommands.constEnd(); ++commandIt) {
            const AddonCommand& command = commandIt.value();
            if (command.container == it.key() && command.toolbarAction && command.toolbarAction->isVisible()) {
                anyVisible = true;
                break;
            }
        }
        if (it.value().toolbarSeparator) {
            it.value().toolbarSeparator->setVisible(anyVisible);
        }
        if (it.value().addonsMenu) {
            it.value().addonsMenu->menuAction()->setVisible(!it.value().addonsMenu->isEmpty());
        }
    }
}

// Builds the widgets for one command in one window and puts everything the
// package has set onto them. Nothing here can refuse: the request was accepted
// when the command was created, and a command that has been moved must arrive.
void mudlet::placeAddonCommand(const int commandId, AddonCommand& command, QMainWindow* pContainer)
{
    // A command is in one window or none. Placing one that is still placed
    // would strand its old widgets: the pointers here are overwritten, the
    // ghost button stays in the old window answering to nothing, and the
    // separator that window keeps is decided by scanning for commands whose
    // container matches - which the ghost's no longer does.
    if (command.container) {
        unplaceAddonCommand(command);
    }

    const CommandRequest& request = command.request;
    const bool wantsToolbar = request.surfaces != CommandSurface::Menu;
    const bool wantsMenu = request.surfaces != CommandSurface::Toolbar;
    command.container = pContainer;

    if (wantsMenu) {
        QString error;
        if (QMenu* targetMenu = addonMenuForPath(pContainer, request.menuPath, command.pHost, error, AddonPlacement::Moving)) {
            QAction* action = targetMenu->addAction(addonLabel(request.name));
            if (!request.shortcut.isEmpty()) {
                action->setShortcut(QKeySequence(request.shortcut));
            }
            command.menuAction = action;
            connect(action, &QAction::triggered, this, [this, commandId](const bool checked) {
                mirrorAddonCommandChecked(commandId, checked);
                raiseAddonCommandEvent(commandId);
            });
        } else {
            // A window with no menu of its own is what reaches this - every
            // other refusal belongs to a command being created, and this is
            // never that. The command still has its toolbar half. Said out loud
            // rather than dropped: a command that quietly lost a surface it was
            // placed on looks to the package like one that was never there.
            qWarning().noquote() << "mudlet::placeAddonCommand() INFO - no menu in this window for" << request.name << "-" << error;
        }
    }

    if (wantsToolbar) {
        if (QToolBar* pToolBar = addonToolBarFor(pContainer)) {
            AddonChrome& chrome = mAddonChrome[pContainer];
            if (!chrome.toolbarSeparator) {
                chrome.toolbarSeparator = pToolBar->addSeparator();
            }
            auto* button = new QToolButton(pContainer);
            button->setText(addonLabel(request.name));
            button->setObjectName(qsl("addon_%1").arg(request.name));
            button->setAutoRaise(true);
            // Both, and not the style alone: a widget added through addWidget()
            // inherits neither, so a button took Qt's 16px default beside Mudlet's
            // own at whatever size the toolbar was on - until the user next changed
            // the icon size, which is the only thing that called the helper below.
            button->setToolButtonStyle(pToolBar->toolButtonStyle());
            button->setIconSize(pToolBar->iconSize());
            command.button = button;
            command.toolbarAction = pToolBar->addWidget(button);
            connect(button, &QToolButton::clicked, this, [this, commandId](const bool checked) {
                mirrorAddonCommandChecked(commandId, checked);
                raiseAddonCommandEvent(commandId);
            });
        }
    }

    applyAddonCommandState(command);
}

// Everything a package has set since the command was created, put onto whatever
// widgets it has now. The widgets are rebuilt on a move, so this is what keeps a
// checked, disabled, pulsing command the same command afterwards.
void mudlet::applyAddonCommandState(AddonCommand& command)
{
    applyAddonIcon(command.button, command.menuAction, command.icon);
    if (command.button) {
        command.button->setToolTip(addonTooltip(command.tooltip));
        command.button->setEnabled(command.enabled);
        command.button->setCheckable(command.checkable);
        command.button->setChecked(command.checkable && command.checked);
        // Cleared as well as set: this has to be able to put a widget into the
        // state the record describes, not only add to whatever it already had,
        // or it cannot be the one place that agreement is made.
        command.button->setStyleSheet(command.pulseEnabled ? addonPulseStyleSheet(command.pulseState ? command.pulseColor1 : command.pulseColor2) : QString());
    }
    if (command.menuAction) {
        command.menuAction->setToolTip(addonTooltip(command.tooltip));
        command.menuAction->setEnabled(command.enabled);
        command.menuAction->setCheckable(command.checkable);
        command.menuAction->setChecked(command.checkable && command.checked);
    }
}

// A pinned command stays on the menu of whichever window the player is in, so
// its key fires whichever profile is in front: a binding another profile has on
// that key stops working too. An unpinned one is hidden while any other profile
// is in front, and a hidden action's shortcut does not fire, so pinning is the
// moment the key is taken from anyone else. Refusing the command over it is not the answer - a package's success
// would then depend on which other profiles the player happens to have open,
// which its author can neither see nor diagnose - so the command is placed and
// the profile losing its binding is told, the same call the buffer search makes
// when it takes a key a package has.
//
// Both the command and the profile it came from are named, unlike the refusal
// addonCommandsUsingShortcut() builds. That one withholds them to stop a
// package learning what a profile it cannot see has installed; this is read by
// the player, who owns every profile here, and without the two names there is
// nothing for them to go and change.
void mudlet::warnProfilesLosingBindingTo(const QKeySequence& sequence, Host* pHost, const QString& commandName)
{
    if (sequence.count() != 1) {
        return;
    }
    const QKeyCombination combination = sequence[0];
    // A copy, because postMessage() runs Lua that may open or close a profile
    for (auto& pOtherHost : mHostManager.hostList()) {
        if (pOtherHost.isNull() || pOtherHost.data() == pHost || pOtherHost->isClosingDown()) {
            continue;
        }
        if (!pOtherHost->getKeyUnit()->firstBinding(combination.key(), combination.keyboardModifiers())) {
            continue;
        }
        // The editor rather than the console. A package re-places its commands
        // on every profile load, so this clash is found again at every startup
        // for as long as it lasts - on the main screen that is a line the
        // player is told to ignore, which is worse than not saying it. The
        // editor is where a key binding is looked at and where it is changed.
        //: Warning shown in the editor when an add-on command in another of the player's profiles takes a key one of this profile's key bindings uses. %1 is a key such as "Alt+F9", %2 the name of the command and %3 the name of the profile it was added in.
        HostDialogs::showEditorWarning(
                pOtherHost.data(),
                tr("%1 is now used by the \"%2\" command in your \"%3\" profile, so this profile's key binding on it will not fire. Put one of the two on a different key to use both.")
                        .arg(sequence.toString(QKeySequence::NativeText), commandName, pHost ? pHost->getName() : QString()));
    }
}

// Qt toggles only the control the user activated, so a checkable command shown
// on both surfaces came apart the moment anyone pressed either one: a tick in
// the menu and none on the toolbar, for one command. Pushing the activated
// surface's state onto the other before the event is raised keeps the API's
// central promise - one command, one state, wherever it appears.
void mudlet::mirrorAddonCommandChecked(const int commandId, const bool checked)
{
    if (!mAddonCommands.contains(commandId)) {
        return;
    }

    AddonCommand& command = mAddonCommands[commandId];
    // The record moves with the surfaces: a command the user ticked and whose
    // profile is then dragged to another window must arrive there ticked.
    if (command.checkable) {
        command.checked = checked;
    }
    if (command.button && command.button->isCheckable() && command.button->isChecked() != checked) {
        // Nothing to raise from the surface that did not move: the event for
        // this activation is about to go out once, from the caller
        const QSignalBlocker blocker(command.button);
        command.button->setChecked(checked);
    }
    if (command.menuAction && command.menuAction->isCheckable() && command.menuAction->isChecked() != checked) {
        const QSignalBlocker blocker(command.menuAction);
        command.menuAction->setChecked(checked);
    }
}

// One event for one command, whichever surface it was pressed on, carrying the
// id as a number - which is what addCommand() returned and what every other
// Mudlet event carrying a number does
void mudlet::raiseAddonCommandEvent(int commandId)
{
    if (!mAddonCommands.contains(commandId)) {
        return;
    }
    Host* pH = mAddonCommands[commandId].pHost;
    if (!pH) {
        return;
    }
    TEvent event{};
    event.mArgumentList.append(qsl("sysCommandClicked"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(QString::number(commandId));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    pH->raiseEvent(event);
}

bool mudlet::removeAddonCommand(int commandId, Host* pHost)
{
    // The ids come from one sequence covering every command, so an id names one
    // command or nothing; only its owner may address it
    if (!mAddonCommands.contains(commandId) || mAddonCommands[commandId].pHost != pHost) {
        return false;
    }

    AddonCommand& command = mAddonCommands[commandId];

    if (command.pulseTimer) {
        command.pulseTimer->stop();
        delete command.pulseTimer;
    }

    unplaceAddonCommand(command);
    mAddonCommands.remove(commandId);
    return true;
}

// Takes a command's widgets down and tidies what they leave behind in the
// window they were in. Used both by removeCommand() and by a move between
// windows, which is why it neither touches mAddonCommands nor the pulse timer:
// a moved command keeps both.
void mudlet::unplaceAddonCommand(AddonCommand& command)
{
    QMainWindow* pContainer = command.container;
    if (!pContainer) {
        return;
    }
    AddonChrome& chrome = mAddonChrome[pContainer];
    QToolBar* pToolBar = addonToolBarFor(pContainer);

    if (command.toolbarAction) {
        // removeAction() only detaches the QWidgetAction that addWidget() created,
        // leaving it parented to the toolbar; deleting it here stops one accruing
        // per add/remove cycle, and takes the button with it since a QWidgetAction
        // owns its default widget.
        // deleteLater(), because the usual caller is a Lua handler running from
        // this very command's click, with Qt still inside the event handling.
        if (pToolBar) {
            pToolBar->removeAction(command.toolbarAction);
        }
        command.toolbarAction->deleteLater();
        command.toolbarAction = nullptr;
        command.button = nullptr;
    }

    QMenu* parentMenu = command.menuAction ? qobject_cast<QMenu*>(command.menuAction->parent()) : nullptr;
    if (command.menuAction) {
        if (parentMenu) {
            parentMenu->removeAction(command.menuAction);
        }
        // deleteLater() leaves the action a child of this window until the
        // event loop turns, and addonShortcutUsable() finds it there - so
        // remove-then-re-add in one script pass, which is the shape of a
        // package reload or a shortcut change, was refused in the name of a
        // command that no longer exists. The sequence is given up here rather
        // than whenever Qt gets round to the deletion.
        command.menuAction->setShortcut(QKeySequence());
        command.menuAction->deleteLater();
        command.menuAction = nullptr;
    }

    // Discard the menuPath submenus once they hold nothing at all, otherwise
    // repeated add/remove cycles leave a trail of empty menus behind.
    // Everything here is deleteLater(), not delete: the usual caller is a Lua
    // handler running from the command's own click, and Qt is still inside
    // QMenu's activation machinery, which touches the menu after the handler
    // returns.
    //
    // actions() rather than QMenu::isEmpty(), which answers for the visible
    // ones alone: a profile whose tab is not in front has every one of its
    // items hidden, so a menu still holding that profile's other commands
    // reads as empty - and destroying it destroys them, item and shortcut, for
    // the rest of the session. Hiding a menu nobody can use is
    // hideEmptyAddonSubmenus()' job, and it goes by the visible ones.
    while (parentMenu && parentMenu != chrome.addonsMenu && parentMenu->actions().isEmpty()) {
        QMenu* grandParentMenu = qobject_cast<QMenu*>(parentMenu->parent());
        // Detached from the menu above rather than merely hidden: a handler
        // that empties a menuPath and adds another command at that same path
        // runs before the deleteLater() below, and addonMenuForPath() looks its
        // submenus up through actions(), where a hidden one is still there to
        // be found - and reused, then destroyed, taking the new command with it.
        if (grandParentMenu) {
            grandParentMenu->removeAction(parentMenu->menuAction());
        } else {
            parentMenu->menuAction()->setVisible(false);
        }
        chrome.submenuOwners.remove(parentMenu);
        parentMenu->deleteLater();
        parentMenu = grandParentMenu;
    }

    if (chrome.addonsMenu && chrome.addonsMenu->isEmpty()) {
        chrome.addonsMenu->menuAction()->setVisible(false);
    }

    // Remove the separator once no command is left on the toolbar. addSeparator()
    // parents its QAction to the toolbar and removeAction() only detaches it, so
    // it needs deleting too or one accumulates per empty-to-occupied cycle.
    bool anyOnToolbar = false;
    for (auto it = mAddonCommands.constBegin(); it != mAddonCommands.constEnd(); ++it) {
        if (it.value().toolbarAction && it.value().container == pContainer) {
            anyOnToolbar = true;
            break;
        }
    }
    if (!anyOnToolbar && chrome.toolbarSeparator) {
        if (pToolBar) {
            pToolBar->removeAction(chrome.toolbarSeparator);
        }
        chrome.toolbarSeparator->deleteLater();
        chrome.toolbarSeparator = nullptr;
    }

    command.container = nullptr;
}

QStringList mudlet::addonCommandsUsingShortcut(const QKeySequence& sequence, const Host* pHost, const bool onlyLiveWhileShown) const
{
    QStringList holders;
    bool anotherProfile = false;
    for (const AddonCommand& command : mAddonCommands) {
        // The menu item is the only thing a sequence is ever hung on, which is
        // why asking for one alongside surfaces = "toolbar" is turned down.
        const QAction* pAction = command.menuAction;
        if (!pAction || pAction->shortcut() != sequence) {
            continue;
        }
        // Qt's shortcut map skips a disabled action, so it leaves the key to the other holder
        if (onlyLiveWhileShown && !command.enabled) {
            continue;
        }
        if (command.pHost == pHost) {
            holders.append(qsl("\"%1\"").arg(addonPlainLabel(pAction->text())));
        } else if (!onlyLiveWhileShown || command.pinned) {
            anotherProfile = true;
        }
    }
    if (anotherProfile) {
        //: Stands in for an add-on command's name where naming it would say what a different profile has installed. Appears in a list of what holds a keyboard shortcut.
        holders.append(tr("a command from another profile"));
    }
    return holders;
}

// No QAction scan as in addonShortcutUsable(): it would only add add-on
// commands, which are addonCommandsUsingShortcut()'s to report. Covers the
// shortcuts the preferences list, not the buffer search's opt-in F3 keys.
QString mudlet::ownShortcutUsingKey(const Qt::Key key, const Qt::KeyboardModifiers modifiers) const
{
    if (!mpShortcutsManager || key == Qt::Key_unknown) {
        return {};
    }
    // The profile switching keys are the exception: TCommandLine claims the
    // ShortcutOverride for a key press a binding would match, so the press
    // arrives after all and the binding is the one that fires.
    if (profileSwitchShortcutMatches(key, modifiers)) {
        return {};
    }

    // The registry rather than the widgets: hiding the menu bar moves every menu
    // key onto a QShortcut and clears the action it came from
    const QKeySequence sequence(QKeyCombination(modifiers, key));
    QStringListIterator keys = mpShortcutsManager->iterator();
    while (keys.hasNext()) {
        const QString name = keys.next();
        const QKeySequence* pMudletSequence = mpShortcutsManager->getSequence(name);
        // A shortcut cleared in the preferences holds an empty sequence, which
        // is nobody's key - the same reading profileSwitchShortcutMatches() takes
        if (pMudletSequence && !pMudletSequence->isEmpty() && *pMudletSequence == sequence) {
            return mpShortcutsManager->getLabel(name);
        }
    }
    return {};
}

void mudlet::removeAddonCommandsForHost(Host* pHost, const QString& package)
{
    QList<int> doomed;
    for (const auto [commandId, command] : std::as_const(mAddonCommands).asKeyValueRange()) {
        if (command.pHost == pHost && (package.isEmpty() || command.package == package)) {
            doomed.append(commandId);
        }
    }
    for (int commandId : doomed) {
        removeAddonCommand(commandId, pHost);
    }
}

bool mudlet::setAddonCommandEnabled(int commandId, bool enabled, Host* pHost)
{
    if (!mAddonCommands.contains(commandId) || mAddonCommands[commandId].pHost != pHost) {
        return false;
    }

    AddonCommand& command = mAddonCommands[commandId];
    command.enabled = enabled;
    if (command.button) {
        command.button->setEnabled(enabled);
    }
    if (command.menuAction) {
        command.menuAction->setEnabled(enabled);
    }
    return true;
}

bool mudlet::setAddonCommandChecked(int commandId, bool checked, Host* pHost)
{
    if (!mAddonCommands.contains(commandId) || mAddonCommands[commandId].pHost != pHost) {
        return false;
    }

    AddonCommand& command = mAddonCommands[commandId];
    command.checkable = true;
    command.checked = checked;
    if (command.button) {
        command.button->setCheckable(true);
        command.button->setChecked(checked);
    }
    if (command.menuAction) {
        command.menuAction->setCheckable(true);
        command.menuAction->setChecked(checked);
    }
    return true;
}

bool mudlet::setAddonCommandIcon(int commandId, const QString& icon, Host* pHost)
{
    if (!mAddonCommands.contains(commandId) || mAddonCommands[commandId].pHost != pHost) {
        return false;
    }

    AddonCommand& command = mAddonCommands[commandId];
    command.icon = icon;
    applyAddonIcon(command.button, command.menuAction, icon);
    return true;
}

bool mudlet::setAddonCommandTooltip(int commandId, const QString& tooltip, Host* pHost)
{
    if (!mAddonCommands.contains(commandId) || mAddonCommands[commandId].pHost != pHost) {
        return false;
    }

    AddonCommand& command = mAddonCommands[commandId];
    command.tooltip = tooltip;
    if (command.button) {
        command.button->setToolTip(addonTooltip(tooltip));
    }
    if (command.menuAction) {
        command.menuAction->setToolTip(addonTooltip(tooltip));
    }
    return true;
}

bool mudlet::setAddonCommandPinned(int commandId, bool pinned, Host* pHost)
{
    if (!mAddonCommands.contains(commandId) || mAddonCommands[commandId].pHost != pHost) {
        return false;
    }

    const bool newlyPinned = pinned && !mAddonCommands[commandId].pinned;
    const CommandRequest request = mAddonCommands[commandId].request;
    mAddonCommands[commandId].pinned = pinned;
    refreshAddonPlacement();
    if (newlyPinned && !request.shortcut.isEmpty()) {
        warnProfilesLosingBindingTo(QKeySequence(request.shortcut), pHost, request.name);
    }
    return true;
}

bool mudlet::setAddonCommandPulse(int commandId, bool enabled, const QString& color1, const QString& color2, int interval, Host* pHost, QString& error)
{
    if (!mAddonCommands.contains(commandId) || mAddonCommands[commandId].pHost != pHost) {
        return false;
    }

    AddonCommand& command = mAddonCommands[commandId];
    error = TNullAppFrontend::addonPulseRefusal(!command.button.isNull(), enabled, color1, color2);
    if (!error.isEmpty()) {
        return false;
    }

    if (enabled) {
        command.pulseColor1 = color1;
        command.pulseColor2 = color2;
        command.pulseState = true;
        command.pulseEnabled = true;

        if (!command.pulseTimer) {
            command.pulseTimer = new QTimer(this);
            connect(command.pulseTimer, &QTimer::timeout, this, [this, commandId]() {
                if (!mAddonCommands.contains(commandId)) {
                    return;
                }
                AddonCommand& pulsing = mAddonCommands[commandId];
                if (!pulsing.button) {
                    return;
                }
                pulsing.pulseState = !pulsing.pulseState;
                const QString& colour = pulsing.pulseState ? pulsing.pulseColor1 : pulsing.pulseColor2;
                pulsing.button->setStyleSheet(addonPulseStyleSheet(colour));
            });
        }

        command.pulseTimer->setInterval(interval);
        command.pulseTimer->start();
        command.button->setStyleSheet(addonPulseStyleSheet(color1));
    } else {
        command.pulseEnabled = false;
        if (command.pulseTimer) {
            command.pulseTimer->stop();
        }
        command.button->setStyleSheet(QString());
    }

    return true;
}

// Focus moving anywhere, including out of Mudlet altogether. A named slot
// rather than a lambda so a test can put the application through the case that
// matters - focus leaving every window of ours - which nothing else can reach:
// the alternative is calling refreshAddonPlacement() directly, and that skips
// the line below that decides where a pinned command goes.
void mudlet::slot_focusWindowChanged(QWindow* pWindow)
{
    // Named and discarded rather than left unnamed: cppcheck reads the bare
    // (QWindow*) of an unnamed parameter as a C-style cast and reports it
    Q_UNUSED(pWindow)
    // Only a window of ours is remembered. Focus goes to the script editor, to
    // Preferences, and out of the application entirely, and none of those mean
    // "put this back with its own profile" - doing that would take a live
    // microphone's control off the window the player is working in at the
    // moment they most need it.
    if (QMainWindow* pFocused = addonFocusedContainer()) {
        mpLastFocusedContainer = pFocused;
    }
    refreshAddonPlacementIfAnyPinned();
}

// QToolBar does not propagate its button style to widgets added with
// addWidget(), which is why setToolBarIconSize() re-applies it to Mudlet's own
// buttons by name. Addon buttons need the same or they keep the style they were
// born with and end up towering over everything around them.
void mudlet::applyToolBarStyleToAddonCommands()
{
    for (auto it = mAddonCommands.begin(); it != mAddonCommands.end(); ++it) {
        // The toolbar of the window this command is actually in - a detached
        // window carries its own icon size, and reading the main window's here
        // would resize a button sitting in somebody else's toolbar.
        QToolBar* pToolBar = addonToolBarFor(it.value().container);
        if (it.value().button && pToolBar) {
            it.value().button->setToolButtonStyle(pToolBar->toolButtonStyle());
            it.value().button->setIconSize(pToolBar->iconSize());
        }
    }
}

mudlet::mudlet()
: QMainWindow()
, mHostManager(HostManager::ConfigRoot::leftToMainWindow)
{
    // Stateless, reaching the GUI through mudlet::self() and the debug area
    // statics, so one serves every mudlet instance and is never uninstalled:
    static DebugProfileObserver debugProfileObserver;
    TDebug::setProfileObserver(&debugProfileObserver);
    qApp->installEventFilter(new TransientParentRelinker(this));
    qApp->installEventFilter(new QuitDuringModalDialogBlocker(this));
    connect(TSpeechBridge::instance(), &TSpeechBridge::microphoneOwnerChanged, this, &mudlet::refreshMicrophoneMarkers);
    // Queued, so a tab change before the event loop first runs - while a test or startup is still
    // building profiles - does not reach Discord, which also only starts polling then.
    QTimer::singleShot(0ms, this, [this]() {
        auto* discord = Discord::self();
        if (discord && discord->libraryLoaded()) {
            connect(this, &mudlet::signal_tabChanged, discord, &Discord::UpdatePresence);
        }
    });
    // Initialisation happens later in setupConfig() and init()
}

static bool anyProfilesExist(const QString& profilesPath);

#if defined(Q_OS_MACOS)
static void syncMacMenuImageVisibility(mudlet* pMudlet)
{
    setMacMenuImagesAlwaysVisible(pMudlet->menuBar(), pMudlet->mShowIconsOnMenuCheckedState == Qt::Checked);
}
#endif

void mudlet::init()
{
    MudletApp::setFirstLaunch(!anyProfilesExist(MudletApp::getMudletPath(enums::profilesPath)));
    // Must be after setupConfig() has settled the config root and before anything of this run is written
    rememberFirstLaunch(*MudletApp::getQSettings(), MudletApp::getMudletPath(enums::profilesPath), QDateTime::currentDateTime());

    mShowIconsOnMenuOriginally = !qApp->testAttribute(Qt::AA_DontShowIconsInMenus);

    // Scripts that care whether the player is looking at Mudlet at all - a
    // speech package holding a microphone open, an away marker, a timer that
    // should not run while nobody is watching - have had no way to know.
    // sysProfileFocusChangeEvent answers which profile is in front, which is a
    // different question and says nothing when the whole application is behind
    // another window.
    mApplicationActive = qGuiApp->applicationState() == Qt::ApplicationActive;
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, &mudlet::slot_applicationStateChanged);
    // A pinned command sits in whichever window the player is in, so moving
    // between Mudlet's own windows moves it. applicationStateChanged is not
    // that signal: Mudlet stays ApplicationActive while the player moves from
    // the main window to a detached one, so a pinned command hung where it was
    // - in the one case pinning exists for. Only asked when something is
    // actually pinned, since unpinned placement does not depend on focus.
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &mudlet::slot_focusWindowChanged);
    readEarlySettings(*MudletApp::getQSettings());

    if (mShowIconsOnMenuCheckedState != Qt::PartiallyChecked) {
        // If the setting is not the "tri-state" one then force the setting,
        // have to invert the sense because the attribute is a negative one:
        qApp->setAttribute(Qt::AA_DontShowIconsInMenus, (mShowIconsOnMenuCheckedState == Qt::Unchecked));
    }

    // We need to record this before we clobber it with our own substitute...
    mDefaultStyle = qApp->style()->objectName();
    // ... which is applied here:
    setAppearance(mAppearance, true);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &mudlet::queueSystemAppearanceUpdate);

    scanForMudletTranslations(qsl(":/lang"));
    scanForQtTranslations(MudletApp::getMudletPath(enums::qtTranslationsPath));
    loadTranslators(MudletApp::getInterfaceLanguage());

    // Cannot assign a value in the constructor list as it requires the
    // translations to be loaded first:
    //: Formatting string for elapsed time display in replay playback - see QDateTime::toString(const QString&) for the gory details...!
    mTimeFormat = tr("hh:mm:ss");

    if (QStringList{qsl("windowsvista"), qsl("macintosh"), qsl("macos")}.contains(mDefaultStyle, Qt::CaseInsensitive)) {
        qDebug().nospace().noquote() << "mudlet::mudlet() INFO - '" << mDefaultStyle << "' has been detected as the style factory in use - QPushButton styling fix applied!";
        mStyleDropsButtonFrame = true;
    } else {
        qDebug().nospace().noquote() << "mudlet::mudlet() INFO - '" << mDefaultStyle << "' has been detected as the style factory in use - no styling fixes applied.";
    }

    // QString::arg() fills the lowest-numbered marker, so the corner is %1 here and the
    // caller's colours are %2 to %4. min-height: 0px stops a window's shared button rule
    // growing the well to a field's height.
    mTEXT_ON_BG_STYLESHEET = qsl("QPushButton {color: %2; background-color: %3; border: 1px solid %4; border-radius: %1px; padding: 3px 8px; min-height: 0px;}").arg(uiDesign::scmRadiusInput);

    setupUi(this);
    setUnifiedTitleAndToolBarOnMac(true);
    setContentsMargins(0, 0, 0, 0);
    setAcceptDrops(true); // Enable drag and drop for profile tabs
    menuGames->setToolTipsVisible(true);
    menuEditor->setToolTipsVisible(true);
    menuOptions->setToolTipsVisible(true);
    menuWindow->setToolTipsVisible(true);
    menuHelp->setToolTipsVisible(true);
    menuAbout->setToolTipsVisible(true);

    setAttribute(Qt::WA_DeleteOnClose);
    const QSizePolicy sizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setWindowTitle(MudletApp::scmVersion());
    if (MudletApp::release()) {
        setWindowIcon(QIcon(qsl(":/icons/mudlet.png")));
    } else if (MudletApp::publicTest()) {
        setWindowIcon(QIcon(qsl(":/icons/mudlet_ptb_256px.png")));
    } else {
        setWindowIcon(QIcon(qsl(":/icons/mudlet_dev_256px.png")));
    }
    mpMainToolBar = new QToolBar(this);
    mpMainToolBar->setObjectName(qsl("mpMainToolBar"));
    //: Name of the main toolbar shown in Qt's built-in toolbar toggle menus and right-click context menus
    mpMainToolBar->setWindowTitle(tr("Main Toolbar"));
    addToolBar(mpMainToolBar);
    mpMainToolBar->setMovable(false);
    mpMainToolBar->installEventFilter(this);
    mpMainToolBar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mpMainToolBar, &QWidget::customContextMenuRequested, this, &mudlet::slot_showMainToolBarContextMenu);

    addToolBarBreak();
    auto frame = new QWidget(this);
    setCentralWidget(frame);
    mpTabBar = new TTabBar(frame);
    mpTabBar->setFocusPolicy(Qt::NoFocus);
    mpTabBar->setTabsClosable(true);
    mpTabBar->setAutoHide(true);
    connect(mpTabBar, &QTabBar::tabCloseRequested, this, &mudlet::slot_closeProfileRequested);
    mpTabBar->setMovable(true);
    // This only reports changing the tab by the user clicking on the tab
    connect(mpTabBar, &QTabBar::currentChanged, this, &mudlet::slot_tabChanged);
    connect(mpTabBar, &QTabBar::tabMoved, this, &mudlet::slot_tabMoved);
    // Connect the tab bar's detach signal
    connect(mpTabBar, &TTabBar::tabDetachRequested, this, &mudlet::slot_tabDetachRequested);
    // Connect the tab bar's reattach signal (for drag and drop reattachment)
    connect(mpTabBar, &TTabBar::tabReattachRequested, this, &mudlet::slot_tabReattachRequested);

    // Add context menu to tab bar for toolbar visibility options
    mpTabBar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mpTabBar, &QWidget::customContextMenuRequested, this, &mudlet::slot_showTabContextMenu);
    auto layoutTopLevel = new QVBoxLayout(frame);
    layoutTopLevel->setContentsMargins(0, 0, 0, 0);
    layoutTopLevel->setSpacing(0);
    // Across the whole window, so the hairline the tabs stand on does; the first name's inset is the tab's own
    layoutTopLevel->addWidget(mpTabBar);
    mpWidget_profileContainer = new QWidget(frame);
    const QPalette mainPalette;
    mpWidget_profileContainer->setPalette(mainPalette);
    mpWidget_profileContainer->setContentsMargins(0, 0, 0, 0);
    mpWidget_profileContainer->setSizePolicy(sizePolicy);
    mpWidget_profileContainer->setAutoFillBackground(true);

    layoutTopLevel->addWidget(mpWidget_profileContainer);
    mpHBoxLayout_profileContainer = new QHBoxLayout(mpWidget_profileContainer);
    mpHBoxLayout_profileContainer->setContentsMargins(0, 0, 0, 0);

    mpSplitter_profileContainer = new QSplitter(Qt::Horizontal, mpWidget_profileContainer);
    mpSplitter_profileContainer->setContentsMargins(0, 0, 0, 0);
    mpSplitter_profileContainer->setChildrenCollapsible(false);
    // For the consoles it takes in, which multi-view's tabs follow: see updateProfileTabColumns()
    mpSplitter_profileContainer->installEventFilter(this);

    mpHBoxLayout_profileContainer->addWidget(mpSplitter_profileContainer);
    buildEmptyMainWindowState();

    mpButtonConnect = new QToolButton(this);
    mpButtonConnect->setText(tr("Connect"));
    mpButtonConnect->setObjectName(qsl("connect"));
    mpButtonConnect->setContextMenuPolicy(Qt::ActionsContextMenu);
    mpButtonConnect->setPopupMode(QToolButton::MenuButtonPopup);
    mpButtonConnect->setAutoRaise(true);
    mpMainToolBar->addWidget(mpButtonConnect);

    mpActionConnect = new QAction(tr("Connect"), this);
    mpActionConnect->setIconText(tr("Connect"));
    mpActionConnect->setObjectName(qsl("connect"));

    mpActionDisconnect = new QAction(tr("Disconnect"), this);
    mpActionDisconnect->setObjectName(qsl("disconnect"));

    mpActionCloseProfile = new QAction(tr("Close profile"), this);
    mpActionCloseProfile->setIconText(tr("Close profile"));
    mpActionCloseProfile->setObjectName(qsl("close_profile"));

    mpActionCloseApplication = new QAction(tr("Close Mudlet"), this);
    mpActionCloseApplication->setIconText(tr("Close Mudlet"));
    mpActionCloseApplication->setObjectName(qsl("close_application"));

    mpButtonConnect->addAction(mpActionConnect);
    mpButtonConnect->addAction(mpActionDisconnect);
    mpButtonConnect->addAction(mpActionCloseProfile);
    mpButtonConnect->addAction(mpActionCloseApplication);
    mpButtonConnect->setDefaultAction(mpActionConnect);

    mpActionTriggers = new QAction(tr("Triggers"), this);
    mpActionTriggers->setToolTip(utils::richText(tr("Show and edit triggers")));
    mpMainToolBar->addAction(mpActionTriggers);
    mpActionTriggers->setObjectName(qsl("triggers_action"));
    // add name to the action's widget in the toolbar, which doesn't have one by default
    // see https://stackoverflow.com/a/32460562/72944
    mpMainToolBar->widgetForAction(mpActionTriggers)->setObjectName(mpActionTriggers->objectName());

    mpActionAliases = new QAction(tr("Aliases"), this);
    mpActionAliases->setToolTip(utils::richText(tr("Show and edit aliases")));
    mpMainToolBar->addAction(mpActionAliases);
    mpActionAliases->setObjectName(qsl("aliases_action"));
    mpMainToolBar->widgetForAction(mpActionAliases)->setObjectName(mpActionAliases->objectName());

    mpActionTimers = new QAction(tr("Timers"), this);
    mpActionTimers->setToolTip(utils::richText(tr("Show and edit timers")));
    mpMainToolBar->addAction(mpActionTimers);
    mpActionTimers->setObjectName(qsl("timers_action"));
    mpMainToolBar->widgetForAction(mpActionTimers)->setObjectName(mpActionTimers->objectName());

    mpActionButtons = new QAction(tr("Buttons"), this);
    mpActionButtons->setToolTip(utils::richText(tr("Show and edit easy buttons")));
    mpMainToolBar->addAction(mpActionButtons);
    mpActionButtons->setObjectName(qsl("buttons_action"));
    mpMainToolBar->widgetForAction(mpActionButtons)->setObjectName(mpActionButtons->objectName());

    mpActionScripts = new QAction(tr("Scripts"), this);
    mpActionScripts->setToolTip(utils::richText(tr("Show and edit scripts")));
    mpMainToolBar->addAction(mpActionScripts);
    mpActionScripts->setObjectName(qsl("scripts_action"));
    mpMainToolBar->widgetForAction(mpActionScripts)->setObjectName(mpActionScripts->objectName());

    mpActionKeys = new QAction(tr("Keys"), this);
    mpActionKeys->setToolTip(utils::richText(tr("Show and edit keys")));
    mpMainToolBar->addAction(mpActionKeys);
    mpActionKeys->setObjectName(qsl("keys_action"));
    mpMainToolBar->widgetForAction(mpActionKeys)->setObjectName(mpActionKeys->objectName());

    mpActionVariables = new QAction(tr("Variables"), this);
    mpActionVariables->setToolTip(utils::richText(tr("Show and edit Lua variables")));
    mpMainToolBar->addAction(mpActionVariables);
    mpActionVariables->setObjectName(qsl("variables_action"));
    mpMainToolBar->widgetForAction(mpActionVariables)->setObjectName(mpActionVariables->objectName());

    mpButtonMute = new QToolButton(this);
    //: Label under the main toolbar button that mutes and unmutes all media; the button's icon shows the current state
    mpButtonMute->setText(tr("Sound"));
    //: Accessible name for the main toolbar button while all media is audible
    mpButtonMute->setAccessibleName(tr("Mute all media"));
    mpButtonMute->setObjectName(qsl("mute"));
    mpButtonMute->setContextMenuPolicy(Qt::ActionsContextMenu);
    mpButtonMute->setPopupMode(QToolButton::MenuButtonPopup);
    mpButtonMute->setAutoRaise(true);
    mpMainToolBar->addWidget(mpButtonMute);

    mpActionMuteMedia = new QAction(tr("Mute all media"), this);
    //: Label under the main toolbar button that mutes and unmutes all media; the button's icon shows the current state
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

    mpButtonDiscord = new QToolButton(this);
    mpButtonDiscord->setText(qsl("Discord"));
    mpButtonDiscord->setObjectName(qsl("discord"));
    mpButtonDiscord->setContextMenuPolicy(Qt::DefaultContextMenu);
    mpButtonDiscord->setAutoRaise(true);
    mpMainToolBar->addWidget(mpButtonDiscord);

    mpActionDiscord = new QAction(tr("Open Discord"), this);
    mpActionDiscord->setIconText(qsl("Discord"));
    mpActionDiscord->setObjectName(qsl("openDiscord"));

    mpActionMudletDiscord = new QAction(tr("Mudlet chat"), this);
    mpActionMudletDiscord->setToolTip(utils::richText(tr("Open a link to the Mudlet server on Discord")));
    mpMainToolBar->addAction(mpActionMudletDiscord);
    mpActionMudletDiscord->setObjectName(qsl("mudlet_discord"));
    mpMainToolBar->widgetForAction(mpActionMudletDiscord)->setObjectName(mpActionMudletDiscord->objectName());
    mpActionMudletDiscord->setVisible(false); // Mudlet Discord becomes visible if game has custom invite
    // Its text carries the game's name, which macOS could otherwise take for About, Preferences or Quit
    dactionDiscord->setMenuRole(QAction::NoRole);


    mpButtonDiscord->addAction(mpActionDiscord);
    mpButtonDiscord->setDefaultAction(mpActionDiscord);

    mpActionMapper = new QAction(tr("Map"), this);
    mpActionMapper->setToolTip(utils::richText(tr("Show/hide the map")));
    mpMainToolBar->addAction(mpActionMapper);
    mpActionMapper->setObjectName(qsl("map_action"));
    mpMainToolBar->widgetForAction(mpActionMapper)->setObjectName(mpActionMapper->objectName());

    mpActionHelp = new QAction(tr("Manual"), this);
    mpActionHelp->setToolTip(utils::richText(tr("Browse reference material and documentation")));
    mpMainToolBar->addAction(mpActionHelp);
    mpActionHelp->setObjectName(qsl("manual_action"));
    mpMainToolBar->widgetForAction(mpActionHelp)->setObjectName(mpActionHelp->objectName());

    mpActionOptions = new QAction(tr("Settings"), this);
    mpActionOptions->setToolTip(utils::richText(tr("See and edit profile preferences")));
    mpMainToolBar->addAction(mpActionOptions);
    mpActionOptions->setObjectName(qsl("settings_action"));
    mpMainToolBar->widgetForAction(mpActionOptions)->setObjectName(mpActionOptions->objectName());

    // TODO: Consider changing to ":/icons/mudlet_notepad.png" as per the icon
    // now used for the window when the visual change to the toolbar caused can
    // be managed
    mpActionNotes = new QAction(tr("Notepad"), this);
    mpActionNotes->setToolTip(utils::richText(tr("Open a notepad that you can store your notes in")));
    mpMainToolBar->addAction(mpActionNotes);
    mpActionNotes->setObjectName(qsl("notepad_action"));
    mpMainToolBar->widgetForAction(mpActionNotes)->setObjectName(mpActionNotes->objectName());

    // Create toolbar toggle action
    mpActionToggleMainToolBar = new QAction(tr("Show Main Toolbar"), this);
    mpActionToggleMainToolBar->setCheckable(true);
    mpActionToggleMainToolBar->setChecked(true); // Initially checked
    mpActionToggleMainToolBar->setObjectName(qsl("toggle_main_toolbar_action"));

    mpButtonPackageManagers = new QToolButton(this);
    mpButtonPackageManagers->setText(tr("Packages"));
    mpButtonPackageManagers->setObjectName(qsl("package_manager"));
    mpButtonPackageManagers->setContextMenuPolicy(Qt::ActionsContextMenu);
    mpButtonPackageManagers->setPopupMode(QToolButton::MenuButtonPopup);
    mpButtonPackageManagers->setAutoRaise(true);
    mpMainToolBar->addWidget(mpButtonPackageManagers);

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
    mpMainToolBar->addAction(mpActionReplay);
    mpMainToolBar->widgetForAction(mpActionReplay)->setObjectName(mpActionReplay->objectName());

    mpActionReconnect = new QAction(tr("Reconnect"), this);
    mpActionReconnect->setToolTip(utils::richText(tr("Disconnects you from the game and connects once again")));
    mpMainToolBar->addAction(mpActionReconnect);
    mpActionReconnect->setObjectName(qsl("reconnect_action"));
    mpMainToolBar->widgetForAction(mpActionReconnect)->setObjectName(mpActionReconnect->objectName());

    mpActionMultiView = new QAction(tr("MultiView"), this);
    //: Same text is used in 2 places.
    mpActionMultiView->setToolTip(utils::richText(tr("Splits the Mudlet screen to show multiple profiles at once; disabled when less than two are loaded.")));
    mpMainToolBar->addAction(mpActionMultiView);
    mpActionMultiView->setCheckable(true);
    mpActionMultiView->setChecked(false);
    mpActionMultiView->setEnabled(false);
    dactionMultiView->setEnabled(false);
    mpActionMultiView->setObjectName(qsl("multiview_action"));
    mpMainToolBar->widgetForAction(mpActionMultiView)->setObjectName(mpActionMultiView->objectName());

#if defined(INCLUDE_UPDATER)
    if (MudletApp::publicTest()) {
        mpActionReportIssue = new QAction(tr("Report issue"), this);
        const QStringList issueReportIcons{"face-uncertain.png", "face-surprise.png", "face-smile.png", "face-sad.png", "face-plain.png"};
        auto randomIcon = QRandomGenerator::global()->bounded(issueReportIcons.size());
        mpActionReportIssue->setIcon(QIcon(qsl(":/icons/%1").arg(issueReportIcons.at(randomIcon))));
        //: Tooltip for Report Issue button in public test builds
        mpActionReportIssue->setToolTip(utils::richText(tr("Report bugs in the public test build to help us improve Mudlet.")));
        mpMainToolBar->addAction(mpActionReportIssue);
        mpActionReportIssue->setObjectName(qsl("reportissue_action"));
        mpMainToolBar->widgetForAction(mpActionReportIssue)->setObjectName(mpActionReportIssue->objectName());
    }
#endif

    mpActionAbout = new QAction(tr("About"), this);
    //: Tooltip for About Mudlet sub-menu item and main toolbar button (or menu item if an update has changed that control to have a popup menu instead) (Used in multiple places - please ensure all have the same translation).
    mpActionAbout->setToolTip(utils::richText(tr("About Mudlet version, creators, and license.")));
    mpMainToolBar->addAction(mpActionAbout);
    mpActionAbout->setObjectName(qsl("about_action"));
    mpMainToolBar->widgetForAction(mpActionAbout)->setObjectName(mpActionAbout->objectName());

    disableToolbarButtons();

    mpActionFullScreenView = new QAction(tr("Full Screen"), this);
    mpActionFullScreenView->setToolTip(utils::richText(tr("Toggle Full Screen View")));
    mpActionFullScreenView->setCheckable(true);
    mpActionFullScreenView->setObjectName(qsl("fullscreen_action"));
    mpMainToolBar->addAction(mpActionFullScreenView);
    mpMainToolBar->widgetForAction(mpActionFullScreenView)->setObjectName(mpActionFullScreenView->objectName());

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
                      {mpActionReconnect, qsl(":/icons/toolbar-reconnect.svg"), QString(), uiDesign::scmIdentity_reconnect},
                      {mpActionMultiView, qsl(":/icons/toolbar-multiview.svg"), QString()},
                      {mpActionAbout, qsl(":/icons/toolbar-about.svg"), QString()},
                      {mpActionFullScreenView, qsl(":/icons/toolbar-fullscreen.svg"), qsl(":/icons/toolbar-fullscreen-exit.svg")}};
    // An entry that does what a toolbar button does carries that button's picture. The profiles updateWindowMenu() lists
    // are left out: a glyph would take the place of the tick that says which one is in front.
    mMenuGlyphs = {{dactionConnect, qsl(":/icons/toolbar-connect.svg"), QString(), uiDesign::scmIdentity_connect},
                   {dactionDisconnect, qsl(":/icons/toolbar-disconnect.svg"), QString()},
                   {dactionReconnect, qsl(":/icons/toolbar-reconnect.svg"), QString(), uiDesign::scmIdentity_reconnect},
                   {dactionExportToMudletWeb, qsl(":/icons/editor-export.svg"), QString(), uiDesign::scmIdentity_transfer},
                   {dactionCloseProfile, qsl(":/icons/toolbar-close-profile.svg"), QString(), uiDesign::scmIdentity_connect},
                   {dactionCloseApplication, qsl(":/icons/toolbar-quit.svg"), QString(), uiDesign::scmIdentity_delete},
                   {dactionScriptEditor, qsl(":/icons/settings-editor.svg"), QString()},
                   {dactionShowErrors, qsl(":/icons/editor-errors.svg"), QString(), uiDesign::scmIdentity_errors},
                   {dactionShowMap, qsl(":/icons/toolbar-map.svg"), QString(), uiDesign::scmIdentity_map},
                   {dactionInputLine, qsl(":/icons/settings-input.svg"), QString(), uiDesign::scmIdentity_input},
                   {dactionNotepad, qsl(":/icons/toolbar-notepad.svg"), QString()},
                   {dactionPackageManager, qsl(":/icons/toolbar-packages.svg"), QString(), uiDesign::scmIdentity_packages},
                   {dactionReplay, qsl(":/icons/toolbar-replay.svg"), QString()},
                   {dactionModuleManager, qsl(":/icons/editor-module.svg"), QString(), uiDesign::scmIdentity_packages},
                   {dactionPackageExporter, qsl(":/icons/toolbar-export.svg"), QString(), uiDesign::scmIdentity_packages},
                   {dactionToggleReplay, qsl(":/icons/menu-record-replay.svg"), QString()},
                   {dactionToggleLogging, qsl(":/icons/menu-record-log.svg"), QString()},
                   {dactionToggleEmergencyStop, qsl(":/icons/menu-emergency-stop.svg"), QString(), uiDesign::scmIdentity_delete},
                   {dactionOptions, qsl(":/icons/toolbar-settings.svg"), QString()},
                   {dactionToggleTimeStamp, qsl(":/icons/menu-timestamps.svg"), QString()},
                   {dactionMuteMedia, qsl(":/icons/toolbar-sound-on.svg"), qsl(":/icons/toolbar-sound-off.svg"), uiDesign::scmIdentity_sound},
                   {dactionMuteAPI, qsl(":/icons/toolbar-sound-on.svg"), qsl(":/icons/toolbar-sound-off.svg"), uiDesign::scmIdentity_sound},
                   {dactionMuteGame, qsl(":/icons/toolbar-sound-on.svg"), qsl(":/icons/toolbar-sound-off.svg"), uiDesign::scmIdentity_sound},
                   {dactionSilenceSpeech, qsl(":/icons/menu-speech.svg"), qsl(":/icons/menu-speech-off.svg"), uiDesign::scmIdentity_sound},
                   {dactionToggleFullScreen, qsl(":/icons/toolbar-fullscreen.svg"), qsl(":/icons/toolbar-fullscreen-exit.svg")},
                   {dactionMultiView, qsl(":/icons/toolbar-multiview.svg"), QString()},
                   {dactionReattachDetachedWindows, qsl(":/icons/menu-reattach-windows.svg"), QString()},
                   {dactionToggleAlwaysOnTop, qsl(":/icons/menu-always-on-top.svg"), QString()},
                   {dactionMinimize, qsl(":/icons/control-minus.svg"), QString()},
                   {dactionHelp, qsl(":/icons/toolbar-manual.svg"), QString(), uiDesign::scmIdentity_manual},
                   {dactionUiTour, qsl(":/icons/menu-ui-tour.svg"), QString()},
                   {dactionVideo, qsl(":/icons/menu-video-tutorials.svg"), QString()},
                   {dactionDiscord, qsl(":/icons/toolbar-discord.png"), QString(), uiDesign::scmIdentity_discord},
                   {dactionMudletDiscord, qsl(":/icons/menu-discord-help.svg"), QString(), uiDesign::scmIdentity_discord},
                   {dactionLiveHelpChat, qsl(":/icons/settings-chat.svg"), QString(), uiDesign::scmIdentity_discord},
                   {dactionForum, qsl(":/icons/about-forums.svg"), QString()},
                   {dactionAbout, qsl(":/icons/toolbar-about.svg"), QString()},
                   {dactionUpdate, qsl(":/icons/packages-update.svg"), QString()},
                   {dactionChangelog, qsl(":/icons/menu-changelog.svg"), QString()},
                   {dactionReportIssue, qsl(":/icons/about-bug.svg"), QString()}};
    restyleToolBarIcons();

    const QFont mainFont = QFont(qsl("Bitstream Vera Sans Mono"), 8, QFont::Normal);
    mpWidget_profileContainer->setFont(mainFont);
    mpWidget_profileContainer->show();

    connect(mpActionConnect.data(), &QAction::triggered, this, &mudlet::slot_showConnectionDialog);
    connect(mpActionHelp.data(), &QAction::triggered, this, &mudlet::slot_showHelpDialog);
    connect(mpActionTimers.data(), &QAction::triggered, this, &mudlet::slot_showTimerDialog);
    connect(mpActionAliases.data(), &QAction::triggered, this, &mudlet::slot_showAliasDialog);
    connect(mpActionScripts.data(), &QAction::triggered, this, &mudlet::slot_showScriptDialog);
    connect(mpActionKeys.data(), &QAction::triggered, this, &mudlet::slot_showKeyDialog);
    connect(mpActionVariables.data(), &QAction::triggered, this, &mudlet::slot_showVariableDialog);
    connect(mpActionButtons.data(), &QAction::triggered, this, &mudlet::slot_showActionDialog);
    connect(mpActionOptions.data(), &QAction::triggered, this, &mudlet::slot_showPreferencesDialog);
    connect(mpActionToggleMainToolBar.data(), &QAction::triggered, this, &mudlet::slot_toolbarToggleActionTriggered);
    connect(mpActionAbout.data(), &QAction::triggered, this, &mudlet::slot_showAboutDialog);
    connect(mpActionMultiView.data(), &QAction::triggered, this, &mudlet::slot_multiView);
    connect(mpActionReconnect.data(), &QAction::triggered, this, &mudlet::slot_reconnect);
    connect(mpActionDisconnect.data(), &QAction::triggered, this, &mudlet::slot_disconnect);
    connect(mpActionCloseProfile.data(), &QAction::triggered, this, &mudlet::slot_closeCurrentProfile);
    connect(mpActionReplay.data(), &QAction::triggered, this, &mudlet::slot_replay);
    connect(mpActionNotes.data(), &QAction::triggered, this, &mudlet::slot_notes);
    connect(mpActionMapper.data(), &QAction::triggered, this, &mudlet::slot_showMapperDialog);
    connect(mpActionDiscord.data(), &QAction::triggered, this, &mudlet::slot_profileDiscord);
    connect(mpActionMudletDiscord.data(), &QAction::triggered, this, &mudlet::slot_mudletDiscord);
    connect(mpActionPackageManager.data(), &QAction::triggered, this, &mudlet::slot_packageManager);
    connect(mpActionModuleManager.data(), &QAction::triggered, this, &mudlet::slot_moduleManager);
    connect(mpActionPackageExporter.data(), &QAction::triggered, this, &mudlet::slot_packageExporter);
    connect(&mHostManager.media(), &MudletMedia::signal_muteSet, this, &mudlet::slot_muteSet);
    connect(&mHostManager.replay(), &MudletReplay::signal_replayStarted, this, &mudlet::slot_replayStarted);
    connect(&mHostManager.replay(), &MudletReplay::signal_replayOver, this, &mudlet::slot_replayOver);
    connect(&mHostManager.replay(), &MudletReplay::signal_replaySpeedChanged, this, &mudlet::slot_replaySpeedChanged);
    connect(mpActionMuteMedia.data(), &QAction::triggered, &mHostManager.media(), &MudletMedia::toggleAllMuted);
    connect(mpActionMuteAPI.data(), &QAction::triggered, &mHostManager.media(), &MudletMedia::setApiMuted);
    connect(mpActionMuteGame.data(), &QAction::triggered, &mHostManager.media(), &MudletMedia::setGameMuted);

    connect(dactionConnect, &QAction::triggered, this, &mudlet::slot_showConnectionDialog);
    connect(dactionReconnect, &QAction::triggered, this, &mudlet::slot_reconnect);
    connect(dactionDisconnect, &QAction::triggered, this, &mudlet::slot_disconnect);
    connect(dactionCloseProfile, &QAction::triggered, this, &mudlet::slot_closeCurrentProfile);
    connect(dactionCloseApplication, &QAction::triggered, this, &mudlet::close);
    connect(mpActionCloseApplication, &QAction::triggered, this, &mudlet::close);
    connect(dactionNotepad, &QAction::triggered, this, &mudlet::slot_notes);
    connect(dactionReplay, &QAction::triggered, this, &mudlet::slot_replay);

    // Window menu connections
    connect(dactionReattachDetachedWindows, &QAction::triggered, this, &mudlet::slot_reattachAllDetachedWindows);
    connect(dactionToggleAlwaysOnTop, &QAction::triggered, this, &mudlet::slot_toggleAlwaysOnTop);
    connect(dactionMinimize, &QAction::triggered, this, &mudlet::slot_minimize);
    connect(dactionNewMapWindow, &QAction::triggered, this, &mudlet::slot_newMapWindow);

    connect(dactionHelp, &QAction::triggered, this, &mudlet::slot_showHelpDialog);
    connect(dactionUiTour, &QAction::triggered, this, &mudlet::slot_showUiTour);
    connect(dactionVideo, &QAction::triggered, this, &mudlet::slot_showHelpDialogVideo);
    connect(dactionForum, &QAction::triggered, this, &mudlet::slot_showHelpDialogForum);
    connect(dactionDiscord, &QAction::triggered, this, &mudlet::slot_profileDiscord);
    connect(dactionMudletDiscord, &QAction::triggered, this, &mudlet::slot_mudletDiscord);
    connect(dactionLiveHelpChat, &QAction::triggered, this, &mudlet::slot_showHelpDialogIrc);
    connect(dactionShowErrors, &QAction::triggered, this, [=, this]() {
        auto host = getActiveHost();
        if (!host) {
            return;
        }

        dlgTriggerEditor* pEditor = HostDialogs::editor(host);
        pEditor->showCurrentTriggerItem();
        pEditor->raise();
        showEditorRestoringWindowState(pEditor);
        pEditor->activateWindow();
        pEditor->mpErrorConsole->setVisible(true);
    });

#if defined(INCLUDE_UPDATER)
    // Show the update option if the code is present AND if this is a
    // release OR a public test version, or if you're specifically trying to test Sparkle.
    dactionUpdate->setVisible(MudletApp::release() || MudletApp::publicTest() || qEnvironmentVariableIsSet("DEV_UPDATER"));
    dactionChangelog->setVisible(MudletApp::release() || MudletApp::publicTest() || qEnvironmentVariableIsSet("DEV_UPDATER"));

    // Show the report issue option if the updater code is present (as it is
    // less likely to be for: {Linux} distribution packaged versions of Mudlet
    // - or people hacking their own versions and neither of those types are
    // going to want the updater to change things for them) AND only for a
    // public test version:
    if (MudletApp::publicTest()) {
        dactionReportIssue->setVisible(true);
        connect(mpActionReportIssue.data(), &QAction::triggered, this, &mudlet::slot_reportIssue);
        connect(dactionReportIssue, &QAction::triggered, this, &mudlet::slot_reportIssue);
    } else {
        dactionReportIssue->setVisible(false);
    }
#else
    // Unconditionally hide the update and report bug menu items if the updater
    // code is not included:
    dactionUpdate->setVisible(false);
    dactionChangelog->setVisible(false);
    dactionReportIssue->setVisible(false);
#endif
    connect(dactionPackageManager, &QAction::triggered, this, &mudlet::slot_packageManager);
    connect(dactionPackageExporter, &QAction::triggered, this, &mudlet::slot_packageExporter);
    connect(dactionExportToMudletWeb, &QAction::triggered, this, &mudlet::slot_exportToMudletWeb);
    connect(dactionModuleManager, &QAction::triggered, this, &mudlet::slot_moduleManager);
    connect(dactionMultiView, &QAction::triggered, this, &mudlet::slot_multiView);
    connect(dactionMuteMedia, &QAction::triggered, &mHostManager.media(), &MudletMedia::toggleAllMuted);
    connect(dactionMuteAPI, &QAction::triggered, &mHostManager.media(), &MudletMedia::setApiMuted);
    connect(dactionMuteGame, &QAction::triggered, &mHostManager.media(), &MudletMedia::setGameMuted);
    connect(dactionInputLine, &QAction::triggered, this, &mudlet::slot_compactInputLine);
    connect(mpActionTriggers.data(), &QAction::triggered, this, &mudlet::slot_showTriggerDialog);
    connect(dactionScriptEditor, &QAction::triggered, this, &mudlet::slot_showEditorDialog);
    connect(dactionShowMap, &QAction::triggered, this, &mudlet::slot_mapper);
    connect(menuEditor, &QMenu::aboutToShow, this, &mudlet::slot_updateShowMapActionText);
    connect(dactionOptions, &QAction::triggered, this, &mudlet::slot_showPreferencesDialog);
    connect(dactionAbout, &QAction::triggered, this, &mudlet::slot_showAboutDialog);
    connect(dactionToggleTimeStamp, &QAction::triggered, this, &mudlet::slot_toggleTimeStamp);
    connect(dactionToggleReplay, &QAction::triggered, this, &mudlet::slot_toggleReplay);
    connect(dactionToggleLogging, &QAction::triggered, this, &mudlet::slot_toggleLogging);
    connect(dactionToggleEmergencyStop, &QAction::triggered, this, &mudlet::slot_toggleEmergencyStop);
    connect(dactionSilenceSpeech, &QAction::triggered, this, &mudlet::slot_toggleSpeechSilenced);

    // we historically use Alt on Windows and Linux, but that is uncomfortable on macOS
#if defined(Q_OS_MACOS)
    mKeySequenceTriggers = QKeySequence(Qt::CTRL | Qt::Key_E);
    mKeySequenceShowMap = QKeySequence(Qt::CTRL | Qt::Key_M);
    mKeySequenceInputLine = QKeySequence(Qt::CTRL | Qt::Key_L);
    mKeySequenceOptions = QKeySequence(Qt::CTRL | Qt::Key_P);
    mKeySequenceNotepad = QKeySequence(Qt::CTRL | Qt::Key_N);
    mKeySequencePackages = QKeySequence(Qt::CTRL | Qt::Key_O);
    mKeySequenceModules = QKeySequence(Qt::CTRL | Qt::Key_I);
    mKeySequenceMultiView = QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_V);
    mKeySequenceMute = QKeySequence(Qt::CTRL | Qt::Key_K);
    mKeySequenceConnect = QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_C);
    mKeySequenceDisconnect = QKeySequence(Qt::CTRL | Qt::Key_D);
    mKeySequenceReconnect = QKeySequence(Qt::CTRL | Qt::Key_R);
    mKeySequenceCloseProfile = QKeySequence(Qt::CTRL | Qt::Key_W);
    mKeySequenceToggleTimeStamp = QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_T);
    mKeySequenceToggleReplay = QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R);
    mKeySequenceToggleLogging = QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_L);
    mKeySequenceToggleEmergencyStop = QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S);
    // Physical Ctrl+Tab (Qt::META is the Ctrl key on macOS), matching the
    // system-wide window-tab cycling convention there. Spelt with Key_Tab and
    // not Key_Backtab because QShortcutMap never generates a Shift+Backtab
    // candidate for a Shift+Tab press - the Shift is consumed producing the
    // Backtab keysym, so only "...+Shift+Tab" matches:
    mKeySequenceNextProfile = QKeySequence(Qt::META | Qt::Key_Tab);
    mKeySequencePreviousProfile = QKeySequence(Qt::META | Qt::SHIFT | Qt::Key_Tab);
#else
    mKeySequenceTriggers = QKeySequence(Qt::ALT | Qt::Key_E);
    mKeySequenceShowMap = QKeySequence(Qt::ALT | Qt::Key_M);
    mKeySequenceInputLine = QKeySequence(Qt::ALT | Qt::Key_L);
    mKeySequenceOptions = QKeySequence(Qt::ALT | Qt::Key_P);
    mKeySequenceNotepad = QKeySequence(Qt::ALT | Qt::Key_N);
    mKeySequencePackages = QKeySequence(Qt::ALT | Qt::Key_O);
    mKeySequenceModules = QKeySequence(Qt::ALT | Qt::Key_I);
    mKeySequenceMultiView = QKeySequence(Qt::ALT | Qt::Key_V);
    mKeySequenceMute = QKeySequence(Qt::ALT | Qt::Key_K);
    mKeySequenceConnect = QKeySequence(Qt::ALT | Qt::Key_C);
    mKeySequenceDisconnect = QKeySequence(Qt::ALT | Qt::Key_D);
    mKeySequenceReconnect = QKeySequence(Qt::ALT | Qt::Key_R);
    mKeySequenceCloseProfile = QKeySequence(Qt::ALT | Qt::Key_W);
    mKeySequenceToggleTimeStamp = QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_T);
    mKeySequenceToggleReplay = QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R);
    mKeySequenceToggleLogging = QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_L);
    mKeySequenceToggleEmergencyStop = QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S);
    // Spelt with Key_Tab and not Key_Backtab because QShortcutMap never
    // generates a Shift+Backtab candidate for a Shift+Tab press - the Shift
    // is consumed producing the Backtab keysym, so only "Ctrl+Shift+Tab"
    // matches:
    mKeySequenceNextProfile = QKeySequence(Qt::CTRL | Qt::Key_Tab);
    mKeySequencePreviousProfile = QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab);
#endif
    // Qt::CTRL is the Cmd key on macOS, so this gives the Cmd+1..9
    // (Safari/Chrome/iTerm2) convention there and Ctrl+1..9 elsewhere:
    for (int i = 0; i < 9; ++i) {
        mKeySequencesSwitchToProfile[i] = QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i));
    }
    connect(this, &mudlet::signal_menuBarVisibilityChanged, this, &mudlet::slot_updateShortcuts);
    connect(this, &mudlet::signal_hostCreated, this, &mudlet::slot_assignShortcutsFromProfile);
    connect(this, &mudlet::signal_profileActivated, this, &mudlet::slot_assignShortcutsFromProfile);

    mpShortcutsManager = new ShortcutsManager(this);
    mpShortcutsManager->registerShortcut(qsl("Script editor"), tr("Script editor"), &mKeySequenceTriggers);
    mpShortcutsManager->registerShortcut(qsl("Show Map"), tr("Show Map"), &mKeySequenceShowMap);
    mpShortcutsManager->registerShortcut(qsl("Compact input line"), tr("Compact input line"), &mKeySequenceInputLine);
    mpShortcutsManager->registerShortcut(qsl("Preferences"), tr("Preferences"), &mKeySequenceOptions);
    mpShortcutsManager->registerShortcut(qsl("Notepad"), tr("Notepad"), &mKeySequenceNotepad);
    mpShortcutsManager->registerShortcut(qsl("Package manager"), tr("Package manager"), &mKeySequencePackages);
    mpShortcutsManager->registerShortcut(qsl("Module manager"), tr("Module manager"), &mKeySequenceModules);
    mpShortcutsManager->registerShortcut(qsl("MultiView"), tr("MultiView"), &mKeySequenceMultiView);
    mpShortcutsManager->registerShortcut(qsl("Mute all media"), tr("Mute all media"), &mKeySequenceMute);
    mpShortcutsManager->registerShortcut(qsl("Play"), tr("Play"), &mKeySequenceConnect);
    mpShortcutsManager->registerShortcut(qsl("Disconnect"), tr("Disconnect"), &mKeySequenceDisconnect);
    mpShortcutsManager->registerShortcut(qsl("Reconnect"), tr("Reconnect"), &mKeySequenceReconnect);
    mpShortcutsManager->registerShortcut(qsl("Close profile"), tr("Close profile"), &mKeySequenceCloseProfile);
    mpShortcutsManager->registerShortcut(qsl("Toggle Time Stamps"), tr("Toggle Timestamps"), &mKeySequenceToggleTimeStamp);
    mpShortcutsManager->registerShortcut(qsl("Toggle Replay"), tr("Toggle Replay"), &mKeySequenceToggleReplay);
    mpShortcutsManager->registerShortcut(qsl("Toggle Logging"), tr("Toggle Logging"), &mKeySequenceToggleLogging);
    mpShortcutsManager->registerShortcut(qsl("Toggle Emergency Stop"), tr("Toggle Emergency Stop"), &mKeySequenceToggleEmergencyStop);
    // No default: every free combination types a character on some keyboard layout
    //: Name of the shortcut in Preferences that turns all speech (text-to-speech, announcements, reading of incoming text) off and on again
    mpShortcutsManager->registerShortcut(qsl("Silence speech"), tr("Silence speech"), &mKeySequenceSilenceSpeech);
    mpShortcutsManager->registerShortcut(qsl("Next profile"), tr("Next profile"), &mKeySequenceNextProfile);
    mpShortcutsManager->registerShortcut(qsl("Previous profile"), tr("Previous profile"), &mKeySequencePreviousProfile);
    for (int i = 0; i < 9; ++i) {
        //: Name of the keyboard shortcut that switches to the numbered profile tab, %1 is that number (1 to 9)
        mpShortcutsManager->registerShortcut(qsl("Switch to profile %1").arg(i + 1), tr("Switch to profile %1").arg(i + 1), &mKeySequencesSwitchToProfile[i]);
    }
    readLateSettings(*MudletApp::getQSettings());
#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
    // Initialize the in-app Dev Chat & drawable annotation tools and attach to MCP if already running.
    if (auto* pDevFeedback = DevFeedbackController::initialize(this)) {
#ifdef INCLUDE_MCPSERVER
        if (mpMCPServer) {
            pDevFeedback->attachToMCPServer(mpMCPServer.data());
        }
#endif
    }
#endif
    // The previous line will set an option used in the slot method:
    connect(mpMainToolBar, &QToolBar::visibilityChanged, this, &mudlet::slot_handleToolbarVisibilityChanged);
    connect(mpMainToolBar->toggleViewAction(), &QAction::triggered, this, &mudlet::slot_toolbarToggleActionTriggered);

    // Global Command Palette shortcuts (Ctrl+K and Ctrl+Shift+P)
    auto* pPaletteShortcutK = new QShortcut(QKeySequence(qsl("Ctrl+K")), this);
    pPaletteShortcutK->setContext(Qt::ApplicationShortcut);
    connect(pPaletteShortcutK, &QShortcut::activated, this, &mudlet::showCommandPalette);
    auto* pPaletteShortcutP = new QShortcut(QKeySequence(qsl("Ctrl+Shift+P")), this);
    pPaletteShortcutP->setContext(Qt::ApplicationShortcut);
    connect(pPaletteShortcutP, &QShortcut::activated, this, &mudlet::showCommandPalette);

    // Restore persisted Main Toolbar density preset and hidden button set
    if (auto* pSettings = MudletApp::getQSettings()) {
        const QStringList hiddenList = pSettings->value(qsl("mainToolBarHiddenButtons")).toStringList();
        mHiddenMainToolBarButtons = QSet<QString>(hiddenList.cbegin(), hiddenList.cend());
        const int savedDensity = qBound(0, pSettings->value(qsl("mainToolBarDensity"), static_cast<int>(MainToolBarDensity::Compact)).toInt(), 2);
        mMainToolBarDensity = static_cast<MainToolBarDensity>(savedDensity);
        if (!mHiddenMainToolBarButtons.isEmpty()) {
            applyMainToolBarCustomization();
        }
    }

    dactionToggleFullScreen->setToolTip(utils::richText(tr("Toggle Full Screen View")));

    // The readLateSetting(...) call will set the initial
    // Full-Screen/Maximised/Normal state - we just need to set the knobs to
    // match
    mpActionFullScreenView->setChecked(windowState() & Qt::WindowFullScreen);
    dactionToggleFullScreen->setChecked(windowState() & Qt::WindowFullScreen);

    // Now we wire up the knobs, after they've been set to the right state:
    connect(mpActionFullScreenView, &QAction::triggered, this, &mudlet::slot_toggleFullScreenView);
    connect(dactionToggleFullScreen, &QAction::triggered, this, &mudlet::slot_toggleFullScreenView);
    // And we also need to track outside causes that can change it:
    connect(this, &mudlet::signal_windowStateChanged, this, &mudlet::slot_windowStateChanged);

#if defined(INCLUDE_UPDATER)
    // The main window deletes itself on close (WA_DeleteOnClose). The updater
    // shows its "an update is ready" dialog only after the last window closes,
    // so it must outlive the main window - parent it to the application, not to
    // the window that is about to be destroyed:
    pUpdater = new Updater(qApp, MudletApp::getQSettings(), !MudletApp::release());
    connect(pUpdater, &Updater::signal_updateAvailable, this, &mudlet::slot_updateAvailable);
    connect(pUpdater, &Updater::signal_updateCheckFailed, this, &mudlet::slot_updateCheckFailed);
    connect(dactionUpdate, &QAction::triggered, this, &mudlet::slot_manualUpdateCheck);
    connect(dactionChangelog, &QAction::triggered, this, &mudlet::slot_showFullChangelog);
#if defined(Q_OS_MACOS)
    // ensure that 'Check for updates' and 'Changelog' are under the Applications menu per convention
    dactionUpdate->setMenuRole(QAction::ApplicationSpecificRole);
    dactionChangelog->setMenuRole(QAction::ApplicationSpecificRole);
#else
    connect(pUpdater, &Updater::signal_updateInstalled, this, &mudlet::slot_updateInstalled);
#endif // !Q_OS_MACOS
#endif // INCLUDE_UPDATER
#if defined(Q_OS_LINUX) && !defined(INCLUDE_UPDATER)
    auto pReplacedBinaryWatcher = new ReplacedBinaryWatcher(QCoreApplication::applicationFilePath(), qsl("/proc/self/exe"), QString(APP_VERSION) + MudletApp::buildSuffix(), this);
    connect(pReplacedBinaryWatcher, &ReplacedBinaryWatcher::signal_newVersionInstalled, this, &mudlet::slot_newVersionInstalled);
#endif

    if (!mToolbarIconSize) {
        // If the button size has not been previously set - on the first run
        // set it according to whether we are full-screen - originally this
        // would have been because it was likely running on a small screen
        // device; this may no longer be useful:
        setToolBarIconSize((windowState() & Qt::WindowFullScreen) ? 2 : 3);
    }

    // Allow mute functionality always
    mpButtonMute->setEnabled(true);
    mpActionMuteMedia->setEnabled(true);
    mpActionMuteAPI->setEnabled(true);
    mpActionMuteGame->setEnabled(true);
    dactionMuteMedia->setEnabled(true);
    dactionMuteAPI->setEnabled(true);
    dactionMuteGame->setEnabled(true);

    // Edbee has a singleton that needs some initialisation
    initEdbee();

    // load bundled fonts
    mHostManager.fonts().addFonts();
    // Configure emoji font support
    mHostManager.fonts().addEmojiFont();

    // Initialise a couple of QMaps and some other elements that must be
    // translated into the current GUI Language
    loadMaps();

    setupTrayIcon();

    // emit the signal for adjusting accessible names
    QTimer::singleShot(0ms, this, [this]() {
        emit signal_adjustAccessibleNames();
    });

    // 200ms interval for WCAG 2.3.1 compliance (max 3 Hz)
    // 4-state counter per ISO/IEC 8613-6: slow blink < 150 cycles/min, fast > 150
    mpBlinkTimer = new QTimer(this);
    mpBlinkTimer->setInterval(33ms);
    connect(mpBlinkTimer, &QTimer::timeout, this, [this]() {
        // Use actual elapsed time so the animation phase stays accurate even
        // when the main thread is busy (map loads, incoming MUD data floods, etc.)
        mBlinkTimeMs += static_cast<qreal>(mBlinkElapsedTimer.restart());
        // Prevent floating-point drift; both periods (1000ms, 2000ms) divide evenly into 2000ms
        if (mBlinkTimeMs >= 2000.0) {
            mBlinkTimeMs = std::fmod(mBlinkTimeMs, 2000.0);
        }
        emit signal_blinkStateChanged();
    });

    // Initialize the window menu on startup
    updateWindowMenu();

    // Connect the Window menu's aboutToShow signal to update the window list
    connect(menuWindow, &QMenu::aboutToShow, this, &mudlet::updateWindowMenu);

#if defined(Q_OS_MACOS)
    // An entry added from here on starts out with macOS's own choice, so the menus are set again whenever one opens,
    // after updateWindowMenu() has added its profiles
    for (QAction* pMenuAction : menuBar()->actions()) {
        if (QMenu* pMenu = pMenuAction->menu()) {
            connect(pMenu, &QMenu::aboutToShow, this, [this]() {
                syncMacMenuImageVisibility(this);
            });
        }
    }
    syncMacMenuImageVisibility(this);
#endif

    // PLACEMARKER: sample benchmarking code
    // looking to benchmark old/new code? Use this example
    // full docs at https://nanobench.ankerl.com
    //    ankerl::nanobench::Bench benchmark;
    //    benchmark.title("Example benchmark")
    //            .minEpochIterations(2000)
    //            .warmup(100)
    //            .relative(true);

    //    benchmark.run("old code", [this] {
    //        loadMaps();
    //    });

    //    benchmark.run("new code", [this] {
    //        for (int i = 0; i < 2; i++) {
    //            loadMaps();
    //        }
    //    });
}

// The windowsvista and macOS style factories drop a QPushButton's frame once a sheet fills it,
// so a hairline draws it back; mixed per call because that hairline follows the theme
QString mudlet::backgroundOnlyStyleSheet(const QColor& fill) const
{
    if (!mStyleDropsButtonFrame) {
        return qsl("QPushButton {background-color: %1;}").arg(fill.name());
    }
    return qsl("QPushButton {background-color: %1; border: 1px solid %2;}").arg(fill.name(), uiDesign::themeTokens().border.name());
}

void mudlet::setupConfig()
{
    const auto resolution = MudletApp::settleConfigRoot();
    // Carried until main() can put it on screen once the connection dialog is up.
    // A resolution that goes through retires an earlier complaint, or the notice
    // would name a portable.txt that no longer governs anything.
    mRejectedPortableMarker = resolution.portableRootRejected ? resolution.portableMarker : QString();
    mRejectedPortableRoot = resolution.portableRootRejected ? resolution.rejectedRoot : QString();
}

// The only thing on screen telling the user that the profiles they are about to
// see are not the portable ones they asked for
void mudlet::warnAboutRejectedPortableRoot()
{
    if (mRejectedPortableMarker.isEmpty()) {
        return;
    }
    const QString marker = mRejectedPortableMarker;
    const QString rejectedRoot = mRejectedPortableRoot;
    // The connection dialog covers the main window, and on macOS open() makes
    // the notice a sheet of its parent, so it has to sit on the dialog
    QWidget* over = this;
    if (mpConnectionDialog) {
        over = mpConnectionDialog;
    }
    auto* notice = new QMessageBox(over);
    notice->setAttribute(Qt::WA_DeleteOnClose);
    // The paths below are filesystem paths, and a QMessageBox label defaults to
    // Qt::AutoText - a path holding a '<' would be taken for markup and mangled,
    // and this is the one message that has to name the file exactly right
    notice->setTextFormat(Qt::PlainText);
    //: Title of the warning shown at startup when portable.txt names a data directory Mudlet cannot use, or names none at all
    notice->setWindowTitle(tr("Portable data directory unusable"));
    if (rejectedRoot.isEmpty()) {
        //: %1 is the full path of a portable.txt file whose first line is empty or that could not be read, so it names no data directory
        notice->setText(tr("%1 names no data directory.").arg(marker));
        //: %1 is the full path of the directory Mudlet uses for profiles and settings
        notice->setInformativeText(
                tr("Mudlet is using %1. To keep profiles in a portable data directory, write its path into the file and restart Mudlet.").arg(MudletApp::getMudletPath(enums::mainPath)));
    } else {
        //: %1 is the full path of the portable.txt file, %2 the data directory it names that Mudlet cannot use
        notice->setText(tr("%1 names the data directory %2, which Mudlet cannot use.").arg(marker, rejectedRoot));
        //: %1 is the full path of the directory Mudlet has fallen back to for profiles and settings
        notice->setInformativeText(tr("Mudlet is using %1 instead, so profiles kept in the portable directory will not be listed. "
                                      "Correct the file and restart Mudlet to use that directory again.")
                                           .arg(MudletApp::getMudletPath(enums::mainPath)));
    }
    notice->setIcon(QMessageBox::Warning);
    // Never exec(): that spins a nested event loop inside startup, which an
    // unattended run - mudlet --profile under CI - has nobody to end. open() is
    // still window-modal, so an interactive user cannot walk past it.
    notice->open();
    // Cleared once the notice is actually up, so an early return added above
    // cannot lose the only record that a rejection happened
    mRejectedPortableMarker.clear();
    mRejectedPortableRoot.clear();
}

void mudlet::initEdbee()
{
    // edbee's init() has no re-entry guard - a second call reassigns all of its
    // manager members and orphans the previous graph. Everything set up here is
    // process-global, so one pass is enough however many mudlet instances a
    // test constructs.
    static bool initialised = false;
    if (initialised) {
        return;
    }
    initialised = true;

    auto edbee = edbee::Edbee::instance();
    edbee->init();
    edbee->autoShutDownOnAppExit();

    auto grammarManager = edbee->grammarManager();
    // We only need the single Lua lexer, probably ever
    grammarManager->readGrammarFile(QLatin1String(":/edbee_defaults/Lua.tmLanguage"));

    loadLuaFunctionList();

    loadEdbeeTheme(MudletApp::scmEditorThemeNameLight, MudletApp::scmEditorThemeFileLight);
    loadEdbeeTheme(MudletApp::scmEditorThemeNameDark, MudletApp::scmEditorThemeFileDark);
}

void mudlet::loadMaps()
{
    // Used to identify Hunspell dictionaries (some of which are not useful -
    // the "_med" ones are suppliments and no good for Mudlet) - all keys are to
    // be lower cased so that the values can be looked up with a
    // QMap<T1, T2>::value(const T1&) where the parameter has been previously
    // converted to all-lower case:
    // From https://en.wikipedia.org/wiki/List_of_ISO_639-1_codes:
    // More useful is the cross-referenced (Country <-> Languages):
    // https://www.unicode.org/cldr/charts/latest/supplemental/language_territory_information.html
    // Initially populated from the dictionaries provided within the Debian
    // GNU/Linux distribution:
    //: In the translation source texts the language is the leading term, with, generally, the (primary) country(ies) in the brackets, with a trailing language disabiguation after a '-' Chinese is an exception!
    mDictionaryLanguageCodeMap = {
            {qsl("af"), tr("Afrikaans")},
            {qsl("af_za"), tr("Afrikaans (South Africa)")},
            {qsl("an"), tr("Aragonese")},
            {qsl("an_es"), tr("Aragonese (Spain)")},
            {qsl("ar"), tr("Arabic")},
            {qsl("ar_ae"), tr("Arabic (United Arab Emirates)")},
            {qsl("ar_bh"), tr("Arabic (Bahrain)")},
            {qsl("ar_dz"), tr("Arabic (Algeria)")},
            {qsl("ar_eg"), tr("Arabic (Egypt)")},
            {qsl("ar_in"), tr("Arabic (India)")},
            {qsl("ar_iq"), tr("Arabic (Iraq)")},
            {qsl("ar_jo"), tr("Arabic (Jordan)")},
            {qsl("ar_kw"), tr("Arabic (Kuwait)")},
            {qsl("ar_lb"), tr("Arabic (Lebanon)")},
            {qsl("ar_ly"), tr("Arabic (Libya)")},
            {qsl("ar_ma"), tr("Arabic (Morocco)")},
            {qsl("ar_om"), tr("Arabic (Oman)")},
            {qsl("ar_qa"), tr("Arabic (Qatar)")},
            {qsl("ar_sa"), tr("Arabic (Saudi Arabia)")},
            {qsl("ar_sd"), tr("Arabic (Sudan)")},
            {qsl("ar_sy"), tr("Arabic (Syria)")},
            {qsl("ar_tn"), tr("Arabic (Tunisia)")},
            {qsl("ar_ye"), tr("Arabic (Yemen)")},
            {qsl("be"), tr("Belarusian")},
            {qsl("be_by"), tr("Belarusian (Belarus)")},
            {qsl("be_ru"), tr("Belarusian (Russia)")},
            {qsl("bg"), tr("Bulgarian")},
            {qsl("bg_bg"), tr("Bulgarian (Bulgaria)")},
            {qsl("bn"), tr("Bangla")},
            {qsl("bn_bd"), tr("Bangla (Bangladesh)")},
            {qsl("bn_in"), tr("Bangla (India)")},
            {qsl("bo"), tr("Tibetan")},
            {qsl("bo_bt"), tr("Tibetan (Bhutan)")},
            {qsl("bo_cn"), tr("Tibetan (China)")},
            {qsl("bo_in"), tr("Tibetan (India)")},
            {qsl("br"), tr("Breton")},
            {qsl("br_fr"), tr("Breton (France)")},
            {qsl("bs"), tr("Bosnian")},
            {qsl("bs_ba"), tr("Bosnian (Bosnia/Herzegovina)")},
            {qsl("bs_ba_cyrl"), tr("Bosnian (Bosnia/Herzegovina - Cyrillic alphabet)")},
            {qsl("ca"), tr("Catalan")},
            {qsl("ca_es"), tr("Catalan (Spain)")},
            {qsl("ca_es_valencia"), tr("Catalan (Spain - Valencian)")},
            {qsl("ckb"), tr("Central Kurdish")},
            {qsl("ckb_iq"), tr("Central Kurdish (Iraq)")},
            {qsl("cs"), tr("Czech")},
            {qsl("cs_cz"), tr("Czech (Czechia)")},
            {qsl("cy"), tr("Welsh")},
            {qsl("cy_gb"), tr("Welsh (United Kingdom {Wales})")},
            {qsl("da"), tr("Danish")},
            {qsl("da_dk"), tr("Danish (Denmark)")},
            {qsl("de"), tr("German")},
            {qsl("de_at"), tr("German (Austria)")},
            {qsl("de_at_frami"), tr("German (Austria, revised by F M Baumann)")},
            {qsl("de_be"), tr("German (Belgium)")},
            {qsl("de_ch"), tr("German (Switzerland)")},
            {qsl("de_ch_frami"), tr("German (Switzerland, revised by F M Baumann)")},
            {qsl("de_de"), tr("German (Germany/Belgium/Luxemburg)")},
            {qsl("de_de_frami"), tr("German (Germany/Belgium/Luxemburg, revised by F M Baumann)")},
            {qsl("de_li"), tr("German (Liechtenstein)")},
            {qsl("de_lu"), tr("German (Luxembourg)")},
            {qsl("dz"), tr("Dzongkha")},
            {qsl("dz_bt"), tr("Dzongkha (Bhutan)")},
            {qsl("el"), tr("Greek")},
            {qsl("el_gr"), tr("Greek (Greece)")},
            {qsl("en"), tr("English")},
            {qsl("en_ag"), tr("English (Antigua/Barbuda)")},
            {qsl("en_au"), tr("English (Australia)")},
            {qsl("en_au_large"), tr("English (Australia, Large)", "This dictionary contains larger vocabulary.")},
            {qsl("en_bs"), tr("English (Bahamas)")},
            {qsl("en_bw"), tr("English (Botswana)")},
            {qsl("en_bz"), tr("English (Belize)")},
            {qsl("en_ca"), tr("English (Canada)")},
            {qsl("en_ca_large"), tr("English (Canada, Large)", "This dictionary contains larger vocabulary.")},
            {qsl("en_dk"), tr("English (Denmark)")},
            {qsl("en_gb"), tr("English (United Kingdom)")},
            {qsl("en_gb_large"), tr("English (United Kingdom, Large)", "This dictionary contains larger vocabulary.")},
            {qsl("en_gb_ise"), tr("English (United Kingdom - 'ise' not 'ize')", "This dictionary prefers the British 'ise' form over the American 'ize' one.")},
            {qsl("en_gh"), tr("English (Ghana)")},
            {qsl("en_hk"), tr("English (Hong Kong SAR China)")},
            {qsl("en_ie"), tr("English (Ireland)")},
            {qsl("en_in"), tr("English (India)")},
            {qsl("en_jm"), tr("English (Jamaica)")},
            {qsl("en_na"), tr("English (Namibia)")},
            {qsl("en_ng"), tr("English (Nigeria)")},
            {qsl("en_nz"), tr("English (New Zealand)")},
            {qsl("en_ph"), tr("English (Philippines)")},
            {qsl("en_sg"), tr("English (Singapore)")},
            {qsl("en_tt"), tr("English (Trinidad/Tobago)")},
            {qsl("en_us"), tr("English (United States)")},
            {qsl("en_us_large"), tr("English (United States, Large)", "This dictionary contains larger vocabulary.")},
            {qsl("en_za"), tr("English (South Africa)")},
            {qsl("en_zw"), tr("English (Zimbabwe)")},
            {qsl("eo"), tr("Esperanto")},
            {qsl("es"), tr("Spanish")},
            {qsl("es_ar"), tr("Spanish (Argentina)")},
            {qsl("es_bo"), tr("Spanish (Bolivia)")},
            {qsl("es_cl"), tr("Spanish (Chile)")},
            {qsl("es_co"), tr("Spanish (Colombia)")},
            {qsl("es_cr"), tr("Spanish (Costa Rica)")},
            {qsl("es_cu"), tr("Spanish (Cuba)")},
            {qsl("es_do"), tr("Spanish (Dominican Republic)")},
            {qsl("es_ec"), tr("Spanish (Ecuador)")},
            {qsl("es_es"), tr("Spanish (Spain)")},
            {qsl("es_gt"), tr("Spanish (Guatemala)")},
            {qsl("es_hn"), tr("Spanish (Honduras)")},
            {qsl("es_mx"), tr("Spanish (Mexico)")},
            {qsl("es_ni"), tr("Spanish (Nicaragua)")},
            {qsl("es_pa"), tr("Spanish (Panama)")},
            {qsl("es_pe"), tr("Spanish (Peru)")},
            {qsl("es_pr"), tr("Spanish (Puerto Rico)")},
            {qsl("es_py"), tr("Spanish (Paraguay)")},
            {qsl("es_sv"), tr("Spanish (El Savador)")},
            {qsl("es_us"), tr("Spanish (United States)")},
            {qsl("es_uy"), tr("Spanish (Uruguay)")},
            {qsl("es_ve"), tr("Spanish (Venezuela)")},
            {qsl("et"), tr("Estonian")},
            {qsl("et_ee"), tr("Estonian (Estonia)")},
            {qsl("eu"), tr("Basque")},
            {qsl("eu_es"), tr("Basque (Spain)")},
            {qsl("eu_fr"), tr("Basque (France)")},
            {qsl("fi"), tr("Finnish")},
            {qsl("fi_fi"), tr("Finnish")},
            {qsl("fo"), tr("Faroese")},
            {qsl("fo_fo"), tr("Faroese (Faroe Islands)")},
            {qsl("fr"), tr("French")},
            // On OpenBSD this seems to be the "usual spellings of French,
            // with, in addition, some new spellings rectifying past
            // inconsistencies":
            {qsl("fr_xx_classique"), tr("French")},
            {qsl("fr_be"), tr("French (Belgium)")},
            {qsl("fr_ca"), tr("French (Catalan)")},
            {qsl("fr_ch"), tr("French (Switzerland)")},
            {qsl("fr_fr"), tr("French (France)")},
            {qsl("fr_lu"), tr("French (Luxemburg)")},
            {qsl("fr_mc"), tr("French (Monaco)")},
            {qsl("ga"), tr("Irish")},
            {qsl("gd"), tr("Gaelic")},
            {qsl("gd_gb"), tr("Gaelic (United Kingdom {Scots})")},
            {qsl("gl"), tr("Galician")},
            {qsl("gl_es"), tr("Galician (Spain)")},
            {qsl("gn"), tr("Guarani")},
            {qsl("gn_py"), tr("Guarani (Paraguay)")},
            {qsl("gu"), tr("Gujarati")},
            {qsl("gu_in"), tr("Gujarati (India)")},
            // Debian uses gug instead of gn for some reason:
            {qsl("gug"), tr("Guarani")},
            {qsl("gug_py"), tr("Guarani (Paraguay)")},
            {qsl("he"), tr("Hebrew")},
            {qsl("he_il"), tr("Hebrew (Israel)")},
            {qsl("hi"), tr("Hindi")},
            {qsl("hi_in"), tr("Hindi (India)")},
            {qsl("hr"), tr("Croatian")},
            {qsl("hr_hr"), tr("Croatian (Croatia)")},
            {qsl("hu"), tr("Hungarian")},
            {qsl("hu_hu"), tr("Hungarian (Hungary)")},
            {qsl("hy"), tr("Armenian")},
            {qsl("hy_am"), tr("Armenian (Armenia)")},
            {qsl("id"), tr("Indonesian")},
            {qsl("id_id"), tr("Indonesian (Indonesia)")},
            //: , formerly known as Occidental, and not to be mistaken for Interlingua
            {qsl("ie"), tr("Interlingue")},
            {qsl("is"), tr("Icelandic")},
            {qsl("is_is"), tr("Icelandic (Iceland)")},
            {qsl("it"), tr("Italian")},
            {qsl("it_ch"), tr("Italian (Switzerland)")},
            {qsl("it_it"), tr("Italian (Italy)")},
            {qsl("kk"), tr("Kazakh")},
            {qsl("kk_kz"), tr("Kazakh (Kazakhstan)")},
            {qsl("kmr"), tr("Kurmanji")},
            {qsl("kmr_latn"), tr("Kurmanji {Latin-alphabet Kurdish}")},
            {qsl("ko"), tr("Korean")},
            {qsl("ko_kr"), tr("Korean (South Korea)")},
            {qsl("ku"), tr("Kurdish")},
            {qsl("ku_sy"), tr("Kurdish (Syria)")},
            {qsl("ku_tr"), tr("Kurdish (Turkey)")},
            {qsl("la"), tr("Latin")},
            {qsl("lb"), tr("Luxembourgish")},
            {qsl("lb_lu"), tr("Luxembourgish (Luxembourg)")},
            {qsl("lo"), tr("Lao")},
            {qsl("lo_la"), tr("Lao (Laos)")},
            {qsl("lt"), tr("Lithuanian")},
            {qsl("lt_lt"), tr("Lithuanian (Lithuania)")},
            {qsl("lv"), tr("Latvian")},
            {qsl("lv_lv"), tr("Latvian (Latvia)")},
            {qsl("ml"), tr("Malayalam")},
            {qsl("ml_in"), tr("Malayalam (India)")},
            {qsl("mn"), tr("Mongolian")},
            {qsl("mn_mn"), tr("Mongolian (Mongolia)")},
            {qsl("nb"), tr("Norwegian Bokmål")},
            {qsl("nb_no"), tr("Norwegian Bokmål (Norway)")},
            {qsl("ne"), tr("Nepali")},
            {qsl("ne_np"), tr("Nepali (Nepal)")},
            {qsl("nl"), tr("Dutch")},
            {qsl("nl_an"), tr("Dutch (Netherlands Antilles)")},
            {qsl("nl_aw"), tr("Dutch (Aruba)")},
            {qsl("nl_be"), tr("Dutch (Belgium)")},
            {qsl("nl_nl"), tr("Dutch (Netherlands)")},
            {qsl("nl_sr"), tr("Dutch (Suriname)")},
            {qsl("nn"), tr("Norwegian Nynorsk")},
            {qsl("nn_no"), tr("Norwegian Nynorsk (Norway)")},
            {qsl("oc"), tr("Occitan")},
            {qsl("oc_fr"), tr("Occitan (France)")},
            {qsl("pl"), tr("Polish")},
            {qsl("pl_pl"), tr("Polish (Poland)")},
            {qsl("pt"), tr("Portuguese")},
            {qsl("pt_br"), tr("Portuguese (Brazil)")},
            {qsl("pt_pt"), tr("Portuguese (Portugal)")},
            {qsl("ro"), tr("Romanian")},
            {qsl("ro_ro"), tr("Romanian (Romania)")},
            {qsl("ru"), tr("Russian")},
            {qsl("ru_ru"), tr("Russian (Russia)")},
            {qsl("se"), tr("Northern Sami")},
            {qsl("se_fi"), tr("Northern Sami (Finland)")},
            {qsl("se_no"), tr("Northern Sami (Norway)")},
            {qsl("se_se"), tr("Northern Sami (Sweden)")},
            //: This code seems to be the identifier for the prestige dialect for several languages used in the region of the former Yugoslavia state without a state indication
            {qsl("sh"), tr("Shtokavian")},
            //: This code seems to be the identifier for the prestige dialect for several languages used in the region of the former Yugoslavia state with a (withdrawn from ISO 3166) state indication
            {qsl("sh_yu"), tr("Shtokavian (former state of Yugoslavia)")},
            {qsl("si"), tr("Sinhala")},
            {qsl("si_lk"), tr("Sinhala (Sri Lanka)")},
            {qsl("sk"), tr("Slovak")},
            {qsl("sk_sk"), tr("Slovak (Slovakia)")},
            {qsl("sl"), tr("Slovenian")},
            {qsl("sl_si"), tr("Slovenian (Slovenia)")},
            {qsl("so"), tr("Somali")},
            {qsl("so_so"), tr("Somali (Somalia)")},
            {qsl("sq"), tr("Albanian")},
            {qsl("sq_al"), tr("Albanian (Albania)")},
            {qsl("sr"), tr("Serbian")},
            {qsl("sr_me"), tr("Serbian (Montenegro)")},
            {qsl("sr_rs"), tr("Serbian (Serbia)")},
            {qsl("sr_latn_rs"), tr("Serbian (Serbia - Latin-alphabet)")},
            {qsl("sr_yu"), tr("Serbian (former state of Yugoslavia)")},
            {qsl("ss"), tr("Swati")},
            {qsl("ss_sz"), tr("Swati (Swaziland)")},
            {qsl("ss_za"), tr("Swati (South Africa)")},
            {qsl("sv"), tr("Swedish")},
            {qsl("sv_se"), tr("Swedish (Sweden)")},
            {qsl("sv_fi"), tr("Swedish (Finland)")},
            {qsl("sw"), tr("Swahili")},
            {qsl("sw_ke"), tr("Swahili (Kenya)")},
            {qsl("sw_tz"), tr("Swahili (Tanzania)")},
            {qsl("te"), tr("Telugu")},
            {qsl("te_in"), tr("Telugu (India)")},
            {qsl("th"), tr("Thai")},
            {qsl("th_th"), tr("Thai (Thailand)")},
            {qsl("ti"), tr("Tigrinya")},
            {qsl("ti_er"), tr("Tigrinya (Eritrea)")},
            {qsl("ti_et"), tr("Tigrinya (Ethiopia)")},
            {qsl("tk"), tr("Turkmen")},
            {qsl("tk_tm"), tr("Turkmen (Turkmenistan)")},
            {qsl("tl"), tr("Tagalog")},
            {qsl("tn"), tr("Tswana")},
            {qsl("tn_bw"), tr("Tswana (Botswana)")},
            {qsl("tn_za"), tr("Tswana (South Africa)")},
            {qsl("tr"), tr("Turkish")},
            {qsl("tr_tr"), tr("Turkish (Turkey)")},
            {qsl("ts"), tr("Tsonga")},
            {qsl("ts_za"), tr("Tsonga (South Africa)")},
            {qsl("uk"), tr("Ukrainian")},
            {qsl("uk_ua"), tr("Ukrainian (Ukraine)")},
            {qsl("uz"), tr("Uzbek")},
            {qsl("uz_uz"), tr("Uzbek (Uzbekistan)")},
            {qsl("ve"), tr("Venda")},
            {qsl("vi"), tr("Vietnamese")},
            {qsl("vi_vn"), tr("Vietnamese (Vietnam)")},
            {qsl("vi_daucu"), tr("Vietnamese (DauCu variant - old-style diacritics)")},
            {qsl("vi_daumoi"), tr("Vietnamese (DauMoi variant - new-style diacritics)")},
            // OpenBSD has the old names, see:
            // https://github.com/1ec5/hunspell-vi/commit/fecdb355e7c114e1d5ca22fe5b301b2d54af84c9
            {qsl("vi_x_old"), tr("Vietnamese (DauCu variant - old-style diacritics)")},
            {qsl("vi_x_new"), tr("Vietnamese (DauMoi variant - new-style diacritics)")},
            {qsl("wa"), tr("Walloon")},
            {qsl("xh"), tr("Xhosa")},
            {qsl("yi"), tr("Yiddish")},
            {qsl("zh"), tr("Chinese")},
            {qsl("zh_cn"), tr("Chinese (China - simplified)")},
            {qsl("zh_tw"), tr("Chinese (Taiwan - traditional)")},
            {qsl("zu"), tr("Zulu")}};

    mEncodingNameMap = {
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ASCII", tr("ASCII (Basic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"UTF-8", tr("UTF-8 (Recommended)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"EUC-KR", tr("EUC-KR (Korean)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"SHIFT_JIS", tr("Shift JIS (Japanese)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"EUC-JP", tr("EUC-JP (Japanese)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"GBK", tr("GBK (Chinese)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"GB18030", tr("GB18030 (Chinese)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"BIG5", tr("Big5-ETen (Taiwan)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"BIG5-HKSCS", tr("Big5-HKSCS (Hong Kong)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-1", tr("ISO 8859-1 (Western European)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-2", tr("ISO 8859-2 (Central European)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-3", tr("ISO 8859-3 (South European)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-4", tr("ISO 8859-4 (Baltic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-5", tr("ISO 8859-5 (Cyrillic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-6", tr("ISO 8859-6 (Arabic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-7", tr("ISO 8859-7 (Greek)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-8", tr("ISO 8859-8 (Hebrew Visual)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-9", tr("ISO 8859-9 (Turkish)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-10", tr("ISO 8859-10 (Nordic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-11", tr("ISO 8859-11 (Latin/Thai)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-13", tr("ISO 8859-13 (Baltic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-14", tr("ISO 8859-14 (Celtic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-15", tr("ISO 8859-15 (Western)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"ISO 8859-16", tr("ISO 8859-16 (Romanian)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"CP437", tr("CP437 (OEM Font)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"M_CP437", qsl("m ") % tr("CP437 (OEM Font)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"CP667", tr("CP667 (Mazovia)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"M_CP667", qsl("m ") % tr("CP667 (Mazovia)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"CP737", tr("CP737 (DOS Greek)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"M_CP737", qsl("m ") % tr("CP737 (DOS Greek)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"CP850", tr("CP850 (Western Europe)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"CP866", tr("CP866 (Cyrillic/Russian)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"CP869", tr("CP869 (DOS Greek 2)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"M_CP869", qsl("m ") % tr("CP869 (DOS Greek 2)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"CP1162", tr("CP1162 (Latin/Thai)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"KOI8-R", tr("KOI8-R (Cyrillic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"KOI8-U", tr("KOI8-U (Cyrillic/Ukrainian)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"MACINTOSH", tr("MACINTOSH")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"MEDIEVIA", tr("Medievia {Custom codec for that MUD}")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"M_MEDIEVIA", qsl("m ") % tr("Medievia {Custom codec for that MUD}")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"WINDOWS-1250", tr("WINDOWS-1250 (Central European)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"WINDOWS-1251", tr("WINDOWS-1251 (Cyrillic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"WINDOWS-1252", tr("WINDOWS-1252 (Western)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"WINDOWS-1253", tr("WINDOWS-1253 (Greek)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"WINDOWS-1254", tr("WINDOWS-1254 (Turkish)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"WINDOWS-1255", tr("WINDOWS-1255 (Hebrew)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"WINDOWS-1256", tr("WINDOWS-1256 (Arabic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"WINDOWS-1257", tr("WINDOWS-1257 (Baltic)")},
            //: Keep the English translation intact, so if a user accidentally changes to a language they don't understand, they can change back e.g. ISO 8859-2 (Центральная Европа/Central European)
            {"WINDOWS-1258", tr("WINDOWS-1258 (Vietnamese)")}};

    /*: This represents the format of the timestamps shown alongside the texts
 in a console and might require translation for a few locales; the content
 is as per QDateTime::toString(...) and needs to follow the rules for that
 function as well as being suitable for the translation locale.*/
    TBuffer::smTimeStampFormat = tr("hh:mm:ss.zzz ");
    /*: This represents the format of the timestamps shown for lines that do not
 have a timestamp in a console that is showing them. If localised this
 should be set to the same format and length as TBuffer::smTimeStampFormat:*/
    TBuffer::smBlankTimeStamp = tr("------------ ");
}

// migrates the Central Debug Console to the next available host, if any
void mudlet::migrateDebugConsole(Host* currentHost)
{
    if (!smpDebugArea || !smpDebugConsole) {
        return;
    }

    const auto debugConsoleHost = smpDebugConsole->getHost();
    if (debugConsoleHost != currentHost) {
        return;
    }

    smpDebugArea->setAttribute(Qt::WA_DeleteOnClose);
    smpDebugArea->close();
}

// As we are currently only using files from a resource file we only need to
// analyse them once per application run - if we were loading from a user
// selectable location, or even from a read-only part of their computer's
// file-system we would have to do this each time they looked to change
// language/locale:
// If we ever change the usage of this to take a path other than the
// resource file's one then the code in the main.cpp file's
// (void) loadTranslationsForCommandLine() will have to be revised as well:
void mudlet::scanForMudletTranslations(const QString& path)
{
    mPathNameMudletTranslations = path;
    // qDebug().nospace().noquote() << "mudlet::scanForMudletTranslations(\"" << path << "\") INFO - Seeking Mudlet translation files:";
    mTranslationsMap.clear();

    QDir translationDir(path);
    translationDir.setNameFilters(QStringList() << qsl("mudlet_*.qm"));
    QStringList translationFilesList(translationDir.entryList(QDir::Files | QDir::Readable, QDir::Name));

    QJsonObject translationStats;
    if (path == qsl(":/lang")) {
        QFile file(qsl(":/translation-stats.json"));
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QByteArray saveData = file.readAll();
            const QJsonDocument loadDoc(QJsonDocument::fromJson(saveData));
            translationStats = loadDoc.object();
            file.close();
        } else {
            qWarning() << "translation statistics file isn't available, won't show stats in preferences";
        }
    }

    for (auto& translationFileName : std::as_const(translationFilesList)) {
        QString languageCode(translationFileName);
        languageCode.remove(qsl("mudlet_"), Qt::CaseInsensitive);
        languageCode.remove(qsl(".qm"), Qt::CaseInsensitive);
        int percentageTranslated = -1;

        std::unique_ptr<QTranslator> pMudletTranslator = std::make_unique<QTranslator>();
        if (Q_LIKELY(pMudletTranslator->load(translationFileName, path))) {
            // qDebug().noquote().nospace() << "    found a Mudlet translation for locale code: \"" << languageCode << "\".";
            if (!translationStats.isEmpty()) {
                // For this to not be empty then we are reading the translations
                // from the expected resource file and the translation
                // statistics file was also found from there

                auto value = translationStats.value(languageCode).toObject().value(qsl("translated_percent"));
                if (value != QJsonValue::Undefined) {
                    percentageTranslated = value.toInt();
                } else {
                    percentageTranslated = 0;
                }
            }
            // PLACEMARKER: Start of locale codes to native language decoding - insert an entry here for any further Mudlet supported languages
            translation currentTranslation(percentageTranslated);
            if (!languageCode.compare(QLatin1String("en_US"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("English (American)");
            } else if (!languageCode.compare(QLatin1String("en_GB"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("English (British)");
            } else if (!languageCode.compare(QLatin1String("zh_CN"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("简化字");
            } else if (!languageCode.compare(QLatin1String("zh_TW"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("繁體字");
            } else if (!languageCode.compare(QLatin1String("nl_NL"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Nederlands");
            } else if (!languageCode.compare(QLatin1String("fr_FR"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Français");
            } else if (!languageCode.compare(QLatin1String("de_DE"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Deutsch");
            } else if (!languageCode.compare(QLatin1String("el_GR"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("ελληνικά");
            } else if (!languageCode.compare(QLatin1String("it_IT"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Italiano");
            } else if (!languageCode.compare(QLatin1String("pl_PL"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Polski");
            } else if (!languageCode.compare(QLatin1String("ru_RU"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Pусский");
            } else if (!languageCode.compare(QLatin1String("es_ES"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Español");
            } else if (!languageCode.compare(QLatin1String("pt_PT"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Portugês");
            } else if (!languageCode.compare(QLatin1String("pt_BR"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Português (Brasil)");
            } else if (!languageCode.compare(QLatin1String("tr_TR"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Türkçe");
            } else if (!languageCode.compare(QLatin1String("fi_FI"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Suomeksi");
            } else if (!languageCode.compare(QLatin1String("ar_SA"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("العربية");
            } else if (!languageCode.compare(QLatin1String("ko_KR"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("한국어");
            } else if (!languageCode.compare(QLatin1String("he_IL"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("עִברִית");
            } else if (!languageCode.compare(QLatin1String("cs_CZ"), Qt::CaseInsensitive)) {
                currentTranslation.mNativeName = qsl("Čeština");
            } else {
                currentTranslation.mNativeName = languageCode;
            }
            currentTranslation.mMudletTranslationFileName = translationFileName;
            mTranslationsMap.insert(languageCode, currentTranslation);
        } else {
            // This is very unlikely to be reached as it means that a file that
            // matched the naming to be a Mudlet translation file was not in fact
            // one...
            qDebug().noquote().nospace() << "    no Mudlet translation found for locale code: \"" << languageCode << "\".";
        }
    }
}

// To be used AFTER scanForMudletTranslations(...) has been called, this will
// insert the corresponding Qt system translation pathFileNames (path to
// filenames: qt_xx.qm or qt_xx_YY.qm) into the entries in the mTranslationsMap
// QMap.
void mudlet::scanForQtTranslations(const QString& path)
{
    mPathNameQtTranslations = path;
    // qDebug().nospace().noquote() << "mudlet::scanForQtTranslations(\"" << path << "\") INFO - Seeking Qt translation files:";
    QMutableMapIterator<QString, translation> itTranslation(mTranslationsMap);
    while (itTranslation.hasNext()) {
        itTranslation.next();
        const QString languageCode = itTranslation.key();
        std::unique_ptr<QTranslator> pQtTranslator = std::make_unique<QTranslator>();
        const QString translationFileName(qsl("qt_%1.qm").arg(languageCode));
        if (pQtTranslator->load(translationFileName, path)) {
            // qDebug().noquote().nospace() << "    found a Qt translation for locale code: \"" << languageCode << "\"";
            /*
             * Unfortunately, success in this operation does not mean that
             * a qt_xx_YY.qm translation file has been located, as the
             * (bool) QTranslator::load(...)
             * call can forget about both the _YY and even the _xx if filenames
             * with those elements are not found but a less detailed filename
             * IS detected.
             *
             * So although we can note the load of a given pathFileName is
             * successful it might not be exactly what it seems to be!
             */
            translation current = itTranslation.value();
            current.mQtTranslationFileName = translationFileName;
            itTranslation.setValue(current);
        } else {
            // qDebug().noquote().nospace() << "    no Qt translation found for locale code: \"" << languageCode << "\"";
        }
    }
}

void mudlet::loadTranslators(const QString& languageCode)
{
    if (!mTranslatorsLoadedList.isEmpty()) {
        // qDebug().nospace().noquote() << "mudlet::loadTranslators(\"" << languageCode << "\") INFO - uninstalling existing translation previously loaded...";
        QMutableListIterator<QPointer<QTranslator>> itTranslator(mTranslatorsLoadedList);
        itTranslator.toBack();
        while (itTranslator.hasPrevious()) {
            QPointer<QTranslator> const pTranslator = itTranslator.previous();
            if (pTranslator) {
                qApp->removeTranslator(pTranslator);
                itTranslator.remove();
                delete pTranslator;
            }
        }
    }

    translation const currentTranslation = mTranslationsMap.value(languageCode);
    QPointer<QTranslator> const pQtTranslator = new QTranslator(this);
    const QString qtTranslatorFileName = currentTranslation.getQtTranslationFileName();
    if (!qtTranslatorFileName.isEmpty()) {
        // Need to use load(fileName (e.g. {qt_xx_YY.qm"}, pathName) form - Qt
        // mangles the former to find the actual best one to use, but we
        // shouldn't include the path in the first element as it seems to mess
        // up the process of locating the file:
        const bool isOk = pQtTranslator->load(qtTranslatorFileName, mPathNameQtTranslations);
        if (isOk && !pQtTranslator->isEmpty()) {
            // qDebug().nospace().noquote() << "mudlet::loadTranslators(\"" << languageCode << "\") INFO - installing Qt libraries' translation from a path and file name specified as: \"" << mPathNameQtTranslations << "/"<< qtTranslatorFileName << "\"...";
            qApp->installTranslator(pQtTranslator);
            mTranslatorsLoadedList.append(pQtTranslator);
        }
    }

    QPointer<QTranslator> const pMudletTranslator = new QTranslator(this);
    const QString mudletTranslatorFileName = currentTranslation.getMudletTranslationFileName();
    if (!mudletTranslatorFileName.isEmpty()) {
        const bool isOk = pMudletTranslator->load(mudletTranslatorFileName, mPathNameMudletTranslations);
        if (isOk && !pMudletTranslator->isEmpty()) {
            //            qDebug().nospace().noquote() << "mudlet::loadTranslators(\"" << languageCode << "\") INFO - installing Mudlet translation from: \"" << mPathNameMudletTranslations << "/"
            //                                         << mudletTranslatorFileName << "\"...";
            qApp->installTranslator(pMudletTranslator);
            mTranslatorsLoadedList.append(pMudletTranslator);
        }
    }
}

void mudlet::slot_moduleManager()
{
    showModuleManager(getActiveHost());
}

void mudlet::showModuleManager(Host* pH, QWidget* pOpener)
{
    if (!pH) {
        return;
    }
    auto moduleManager = HostDialogs::of(pH).mpModuleManager;
    if (!moduleManager) {
        moduleManager = new dlgModuleManager(this, pH);
        HostDialogs::of(pH).mpModuleManager = moduleManager;
    }
    // Where focus goes when it is closed, from wherever it was opened last
    setupModuleManagerFocusRestoration(moduleManager, pOpener);

    moduleManager->raise();
    moduleManager->show();

    // Force reposition after showing, since module manager is a singleton per profile
    // that may restore its position after being shown
    QWidget* console = pH->mainConsoleView();
    widgetutils::forceRepositionDialogOnParentScreen(moduleManager, console ? console : this);
}

bool mudlet::openWebPage(const QString& path)
{
    if (path.isEmpty() || path.isNull()) {
        return false;
    }
    const QUrl url(path, QUrl::TolerantMode);
    if (!url.isValid()) {
        return false;
    }
    return QDesktopServices::openUrl(url);
}

void mudlet::slot_packageManager()
{
    showPackageManager(getActiveHost());
}

void mudlet::showPackageManager(Host* pH, QWidget* pOpener)
{
    if (!pH) {
        return;
    }

    auto packageManager = HostDialogs::of(pH).mpPackageManager;
    if (!packageManager) {
        packageManager = new dlgPackageManager(this, pH);
        HostDialogs::of(pH).mpPackageManager = packageManager;
    }
    // Where focus goes when it is closed, from wherever it was opened last
    setupPackageManagerFocusRestoration(packageManager, pOpener);

    packageManager->raise();
    packageManager->showNormal();
    packageManager->activateWindow();

    // Force reposition after showing, since package manager is a singleton per profile
    // that may restore its position after being shown
    QWidget* console = pH->mainConsoleView();
    widgetutils::forceRepositionDialogOnParentScreen(packageManager, console ? console : this);
}

void mudlet::slot_exportToMudletWeb()
{
    if (Host* pHost = getActiveHost()) {
        exportToMudletWeb(pHost, this);
    }
}

void mudlet::exportToMudletWeb(Host* pHost, QWidget* dialogParent)
{
    auto alreadyRunning = [this, dialogParent]() {
        if (!mpMudletWebExport) {
            return false;
        }
        //: Title of the message shown when "Export profile" is chosen while an earlier export is still being written.
        const QString title = tr("Export profile");
        //: Shown when "Export profile" is chosen while an earlier export is still being written.
        QMessageBox::information(dialogParent, title, tr("A profile export is already being written. Please wait for it to finish."));
        return true;
    };
    if (alreadyRunning()) {
        return;
    }
    const QPointer<Host> host = pHost;
    const QString profileName = pHost->getName();
    QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (downloads.isEmpty()) {
        downloads = QDir::homePath();
    }
    //: Title of the file dialog that picks where to save an exported profile.
    const QString title = tr("Export profile");
    //: File type filter in the dialog that picks where to save an exported profile.
    const QString filter = tr("Zip archives (*.zip)");
    QFileDialog dialog(dialogParent, title, QDir(downloads).filePath(MudletWebExport::suggestedFileName(profileName)), filter);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    // Added by the dialog rather than afterwards, so its "replace it?" check
    // asks about the file that will really be written
    dialog.setDefaultSuffix(qsl("zip"));
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
        return;
    }
    // The dialog runs an event loop: the profile may have closed, or another export begun
    if (!host) {
        //: Shown when the profile being exported was closed while its file dialog was open. %1 is the profile's name.
        QMessageBox::warning(dialogParent, title, tr("Profile %1 was closed, so it was not exported.").arg(profileName));
        return;
    }
    if (alreadyRunning()) {
        return;
    }
    const QString fileName = dialog.selectedFiles().constFirst();

    auto exporter = new MudletWebExport(host, fileName, this);
    mpMudletWebExport = exporter;
    QPointer<QWidget> parent = dialogParent;
    connect(exporter, &MudletWebExport::finished, this, [this, exporter, fileName, profileName, parent](bool ok, const QString& error, const QStringList& warnings) {
        exporter->deleteLater();
        // Cleared now: deleteLater() waits for an event loop the dialogs below hold up
        mpMudletWebExport.clear();
        QApplication::restoreOverrideCursor();
        if (!ok) {
            //: Title of the message shown when exporting a profile fails.
            QMessageBox::warning(parent ? parent.data() : this, tr("Profile export failed"), error);
            return;
        }

        QMessageBox box(parent ? parent.data() : this);
        box.setIcon(warnings.isEmpty() ? QMessageBox::Information : QMessageBox::Warning);
        //: Title of the message shown once a profile has been exported.
        box.setWindowTitle(tr("Profile exported"));
        //: Shown once a profile has been exported. %1 is the profile's name, %2 the file it was saved to. "Import" is the button in desktop Mudlet's Connect window, "Import .zip…" the one on Mudlet Web's start screen (the browser version of Mudlet), and "Import a profile" the one on Mudlet for Android's profile list.
        box.setText(tr("<p>Profile <b>%1</b> is saved to:</p><p>%2</p><p>To open it in Mudlet on another computer, choose <b>Import</b> in the Connect window; in Mudlet Web, <b>Import .zip…</b> "
                       "under the profile list; in Mudlet for Android, <b>Import a profile</b>. Then pick this file.</p>")
                            .arg(profileName.toHtmlEscaped(), QDir::toNativeSeparators(fileName).toHtmlEscaped()));
        if (!warnings.isEmpty()) {
            box.setInformativeText(warnings.join(QLatin1Char('\n')));
        }
        //: Button shown once a profile has been exported: opens Mudlet Web, the browser version of Mudlet, in the web browser.
        auto openButton = box.addButton(tr("Open Mudlet Web"), QMessageBox::AcceptRole);
        //: Button shown once a profile has been exported: opens the folder the file was saved in.
        auto showButton = box.addButton(tr("Open folder"), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Close);
        box.setDefaultButton(openButton);
        box.exec();
        if (box.clickedButton() == openButton) {
            openWebPage(MudletWebExport::scmMudletWebUrl);
        } else if (box.clickedButton() == showButton) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(fileName).absolutePath()));
        }
    });
    // Saving and compressing a large profile takes a while with nothing else to show for it
    QApplication::setOverrideCursor(Qt::BusyCursor);
    exporter->start();
}

void mudlet::slot_packageExporter()
{
    showPackageExporter(getActiveHost());
}

dlgPackageExporter* mudlet::showPackageExporter(Host* pH, QWidget* pOpener)
{
    if (!pH) {
        return nullptr;
    }
    auto d = new dlgPackageExporter(this, pH);
    d->setAttribute(Qt::WA_DeleteOnClose);

    // Set up focus restoration for when this package exporter is closed
    setupPackageExporterFocusRestoration(d, pOpener);

    d->show();

    // Force reposition after showing to ensure correct screen placement
    QWidget* console = pH->mainConsoleView();
    widgetutils::forceRepositionDialogOnParentScreen(d, console ? console : this);
    return d;
}

// Qt reports several inactive states - suspended, hidden, and plain inactive -
// and moves between them without the player having done anything. Only the
// active/not-active distinction is meaningful to a script, so that is what is
// announced, and only when it changes.
void mudlet::slot_applicationStateChanged(const Qt::ApplicationState state)
{
    const bool nowActive = (state == Qt::ApplicationActive);
    if (nowActive == mApplicationActive) {
        return;
    }
    mApplicationActive = nowActive;

    // Every profile hears it: this is a fact about the application, not about
    // which profile is in front, and a profile in a background tab has as much
    // reason to act on it as the one on screen.
    TEvent event{};
    event.mArgumentList << QLatin1String("sysApplicationFocusChangeEvent");
    // Boolean arguments are carried as "0" for false or "1" for true
    event.mArgumentList << (nowActive ? QLatin1String("1") : QLatin1String("0"));
    event.mArgumentTypeList << ARGUMENT_TYPE_STRING << ARGUMENT_TYPE_BOOLEAN;
    for (auto pHost : mHostManager) {
        if (pHost) {
            pHost->raiseEvent(event);
        }
    }
}

void mudlet::slot_closeCurrentProfile()
{
    Host* pH = getActiveHost();

    if (!pH || pH->mIsProfileLoadingSequence) {
        return;
    }
    slot_closeProfileRequested(mpTabBar->currentIndex());
}

void mudlet::slot_closeProfileRequested(int tab)
{
    const QString name = mpTabBar->tabData(tab).toString();
    Host* pH = mHostManager.getHost(name);
    if (!pH) {
        return;
    }

    if (pH->waitingForProfileSave()) {
        QTimer::singleShot(50ms, this, [this, name, pClosingHost = QPointer<Host>(pH)]() {
            const int retryTab = mpTabBar->tabIndex(name);
            if (retryTab >= 0 && mHostManager.getHost(name) == pClosingHost) {
                slot_closeProfileRequested(retryTab);
            }
        });
        return;
    }

    if (closeHeldOffByEventPump(pH)) {
        return;
    }

    if (!pH->requestClose()) {
        return;
    }

    QTimer::singleShot(0ms, this, [this, name] {
        closeHost(name);
        // Update main window title based on remaining profiles
        updateMainWindowTitle();
        // Check to see if there are any profiles left...
        if (!mHostManager.getHostCount() && !mIsGoingDown) {
            disableToolbarButtons();
            slot_showConnectionDialog();
        }
    });
}

// Closing a profile destroys the lua_State the pump is still executing on.
// closeMudlet() waits for the pump instead, as refusing would cancel a shutdown
// nobody would retry. A Host::waitForProfileSave() is not one of these: it ends
// on its own, so the callers retry a close asked for during it.
bool mudlet::closeHeldOffByEventPump(Host* pHost) const
{
    if (!pHost->getLuaInterpreter()->pumpingEvents()) {
        return false;
    }
    qWarning() << "mudlet: asked to close profile" << pHost->getName() << "while it is running a nested event loop, ignoring";
    return true;
}

void mudlet::slot_closeProfileByName(const QString& profileName)
{
    Host* pH = mHostManager.getHost(profileName);
    if (!pH) {
        return;
    }

    if (pH->waitingForProfileSave()) {
        QTimer::singleShot(50ms, this, [this, profileName, pClosingHost = QPointer<Host>(pH)]() {
            if (mHostManager.getHost(profileName) == pClosingHost) {
                slot_closeProfileByName(profileName);
            }
        });
        return;
    }

    if (closeHeldOffByEventPump(pH)) {
        return;
    }

    if (!pH->requestClose()) {
        return;
    }

    QTimer::singleShot(0ms, this, [this, profileName] {
        closeHost(profileName);
        // Update main window toolbar state in case this was the active profile
        updateMainWindowToolbarState();
        // Update main window title based on remaining profiles
        updateMainWindowTitle();
        // Check to see if there are any profiles left...
        if (!mHostManager.getHostCount() && !mIsGoingDown) {
            disableToolbarButtons();
            slot_showConnectionDialog();
        }
    });
}

// Window menu slot implementations
void mudlet::slot_reattachAllDetachedWindows()
{
    // First, check for and reattach any orphaned profiles
    QStringList orphanedProfiles = getOrphanedProfiles();

    if (!orphanedProfiles.isEmpty()) {
        qWarning() << "slot_reattachAllDetachedWindows: Found orphaned profiles:" << orphanedProfiles;
        reattachOrphanedProfiles();
    }

    // Get a copy of the detached windows map since reattaching will modify it
    auto detachedWindowsCopy = mDetachedWindows;

    if (detachedWindowsCopy.isEmpty()) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "slot_reattachAllDetachedWindows: No detached windows to reattach";
#endif
        return;
    }

#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "slot_reattachAllDetachedWindows: Reattaching" << detachedWindowsCopy.size() << "detached windows";
#endif

    for (auto&& [profileName, detachedWindow] : detachedWindowsCopy.asKeyValueRange()) {
        if (detachedWindow) {
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "slot_reattachAllDetachedWindows: Reattaching profile" << profileName;
#endif
            // Use the existing reattach mechanism
            reattachTab(profileName, mainTabSlotFor(profileName));
        }
    }

    // Final validation to ensure no profiles are left orphaned
    QStringList remainingOrphans = getOrphanedProfiles();

    if (!remainingOrphans.isEmpty()) {
        qWarning() << "slot_reattachAllDetachedWindows: Still have orphaned profiles after reattachment:" << remainingOrphans;
        reattachOrphanedProfiles();
    }

    // Update the window menu to reflect all windows being reattached
    updateWindowMenu();
}

void mudlet::slot_toggleAlwaysOnTop()
{
    const bool onTop = !(windowFlags() & Qt::WindowStaysOnTopHint);
    setWindowStaysOnTop(this, onTop);
    dactionToggleAlwaysOnTop->setChecked(onTop);
}

// setWindowFlags() would destroy and recreate the native window, leaving floating docks no longer tied to it, so they
// drop behind it; the platform window can change this flag in place
void mudlet::setWindowStaysOnTop(QWidget* window, const bool onTop)
{
    window->overrideWindowFlags(window->windowFlags().setFlag(Qt::WindowStaysOnTopHint, onTop));
    if (QWindow* pWindow = window->windowHandle()) {
        pWindow->setFlags(window->windowFlags());
    }
}

void mudlet::slot_minimize()
{
    showMinimized();
}

void mudlet::slot_newMapWindow()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }

    auto [viewId, errorMsg] = pHost->createMapView(0);
    if (viewId == 0) {
        qWarning() << "mudlet::slot_newMapWindow() - failed to create map view:" << errorMsg;
    }
}

void mudlet::updateWindowMenu()
{
    // Clean up existing window list actions
    for (QAction* action : std::as_const(mWindowListActions)) {
        menuWindow->removeAction(action);
        action->deleteLater();
    }

    mWindowListActions.clear();

    // Remove separator if it exists
    if (mWindowListSeparator) {
        menuWindow->removeAction(mWindowListSeparator);
        mWindowListSeparator->deleteLater();
        mWindowListSeparator = nullptr;
    }

    // Count total windows (main + detached)
    int totalWindows = 1; // Main window
    totalWindows += mDetachedWindows.size();

    // Only show window list if there are multiple windows OR if there are multiple profiles
    bool hasMultipleProfiles = mHostManager.getHostCount() > 1;

    if (totalWindows > 1 || hasMultipleProfiles) {
        // Add separator before window list
        mWindowListSeparator = menuWindow->addSeparator();

        // Add main window profiles
        QStringList mainWindowProfiles;

        for (const auto& host : mHostManager) {
            if (host && host->mainConsoleView()) {
                const QString profileName = host->getName();
                // Only include profiles that are in the main window (not detached)
                if (!mDetachedWindows.contains(profileName)) {
                    mainWindowProfiles.append(profileName);
                }
            }
        }

        // Add main window header if it has profiles
        if (!mainWindowProfiles.isEmpty()) {
            // Add main window section
            for (const QString& profileName : mainWindowProfiles) {
                //: This is an item in list of profiles in the "Window" menu of Mudlet's main window. %1 is the name of the profile, and it is located in the main window.
                QString actionText = tr("%1 (Main Window)").arg(addonLabel(profileName));
                QAction* profileAction = new QAction(actionText, this);
                profileAction->setCheckable(true);
                profileAction->setChecked(isActiveWindow() && mpCurrentActiveHost && mpCurrentActiveHost->getName() == profileName);
                profileAction->setData(profileName); // Store profile name for identification
                connect(profileAction, &QAction::triggered, this, &mudlet::slot_activateMainWindowProfile);
                menuWindow->addAction(profileAction);
                mWindowListActions.append(profileAction);
            }
        }

        // Add detached window profiles
        // Collect unique detached windows to avoid duplicates
        QSet<TDetachedWindow*> uniqueDetachedWindows;

        for (const auto& detachedWindow : std::as_const(mDetachedWindows)) {
            if (detachedWindow) {
                uniqueDetachedWindows.insert(detachedWindow);
            }
        }

        // Process each unique detached window
        for (TDetachedWindow* detachedWindow : uniqueDetachedWindows) {
            // Get all profiles in this detached window
            QStringList profilesInWindow = detachedWindow->getProfileNames();

            for (const QString& windowProfileName : std::as_const(profilesInWindow)) {
                //: This is an item in list of profiles in the "Window" menu of Mudlet's main window. %1 is the name of the profile, and it is located not in the main window, but in a detached window.
                QString actionText = tr("%1 (Detached)").arg(addonLabel(windowProfileName));
                QAction* profileAction = new QAction(actionText, this);
                profileAction->setCheckable(true);
                profileAction->setChecked(detachedWindow->isActiveWindow() && detachedWindow->getCurrentProfileName() == windowProfileName);
                profileAction->setData(windowProfileName); // Store profile name for identification
                connect(profileAction, &QAction::triggered, this, &mudlet::slot_activateDetachedWindowProfile);
                menuWindow->addAction(profileAction);
                mWindowListActions.append(profileAction);
            }
        }
    }

    // Also update window menus on all detached windows
    for (const auto& detachedWindow : std::as_const(mDetachedWindows)) {
        if (detachedWindow) {
            detachedWindow->updateWindowMenu();
        }
    }
}

// show() leaves a minimized window minimized; clearing just that bit keeps a maximized or full-screen state
void mudlet::bringWindowToFront(QWidget* window)
{
    window->setWindowState((window->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
    window->show();
    window->raise();
    window->activateWindow();
}

void mudlet::slot_activateMainWindowProfile()
{
    QAction* action = qobject_cast<QAction*>(sender());

    if (!action) {
        return;
    }

    QString profileName = action->data().toString();

    // Find the tab index for this profile in the main window
    int tabIndex = -1;

    for (int i = 0; i < mpTabBar->count(); ++i) {
        if (mpTabBar->tabData(i).toString() == profileName) {
            tabIndex = i;
            break;
        }
    }

    if (tabIndex >= 0) {
        bringWindowToFront(this);

        // Switch to the specific tab
        mpTabBar->setCurrentIndex(tabIndex);

        // Trigger the tab change logic to ensure the profile is properly activated
        slot_tabChanged(tabIndex);

        updateWindowMenu(); // Refresh checkmarks
    }
}

void mudlet::slot_activateDetachedWindowProfile()
{
    QAction* action = qobject_cast<QAction*>(sender());

    if (!action) {
        return;
    }

    QString profileName = action->data().toString();

    // Find which detached window contains this profile
    for (const auto& detachedWindow : std::as_const(mDetachedWindows)) {
        if (detachedWindow && detachedWindow->getProfileNames().contains(profileName)) {
            bringWindowToFront(detachedWindow);

            // Switch to the specific profile tab in the detached window
            detachedWindow->switchToProfile(profileName);

            updateWindowMenu(); // Refresh checkmarks
            break;
        }
    }
}

// This removes the Host (profile) from this class's QMainWindow and related
// structures:
void mudlet::closeHost(const QString& name)
{
    Host* pH = mHostManager.getHost(name);

    if (!pH) {
        // Don't try and close a non-existant profile:
        return;
    }

    // A map import, export or download is on the stack, and it is that
    // operation's own qApp->processEvents() that has delivered whatever asked
    // for this close. Destroying the Host here would free the TMap under its
    // running loop (#9520), so tell the operation to stop and try again once
    // the stack has unwound. The same goes for any Lua API that spins a nested
    // event loop - loading or closing another profile, a modal dialog, a
    // reconnect - after the profile's own script asked for the close: the
    // script is still running, and destroying the Host would lua_close() the
    // state under it. Likewise a Host::waitForProfileSave(), whose pump runs
    // with the Host it waits on - and its caller - still on the stack, and a
    // reconnect in cTelnet::connectIt() whose aborted connection's report ran
    // the close. Retried on a timer rather than
    // immediately: the retry would otherwise land back in the same pump,
    // spinning until the operation ends instead of letting it get there.
    if (pH->deletionMustWait()) {
        const QPointer<Host> pClosingHost(pH);
        QTimer::singleShot(50ms, this, [this, name, pClosingHost]() {
            if (mHostManager.getHost(name) != pClosingHost) {
                // Somebody else closed it while we waited, and the name now
                // belongs to a profile that was never asked to close.
                return;
            }
            closeHost(name);
            // The callers that defer to us run their own follow-up before this
            // retry comes round, when the profile is still open and it does
            // nothing. Left out, closing the last profile mid-operation ends
            // with no profile and no connection dialog either.
            updateMainWindowToolbarState();
            updateMainWindowTitle();
            if (!mHostManager.getHostCount() && !mIsGoingDown) {
                disableToolbarButtons();
                slot_showConnectionDialog();
            }
        });
        return;
    }

    migrateDebugConsole(pH);

    // Clean up any main window dock widgets for this profile
    const QString mapKey = qsl("map_%1").arg(name);

    if (mMainWindowDockWidgetMap.contains(mapKey)) {
        QPointer<QDockWidget> mapDockWidget = mMainWindowDockWidgetMap.value(mapKey);

        if (mapDockWidget) {
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "mudlet::closeHost: Cleaning up main window dock widget for profile" << name;
#endif

            // If this is the currently active map dock, clear the global reference
            if (mpCurrentMapDockWidget == mapDockWidget) {
                mpCurrentMapDockWidget = nullptr;
            }

            // Remove the dock widget
            removeDockWidget(mapDockWidget);
            mapDockWidget->deleteLater();
        }

        // Remove from our tracking map
        mMainWindowDockWidgetMap.remove(mapKey);
        mMainWindowDockWidgetUserPreference.remove(mapKey);
    }

    // Clean up detached window mapping for this profile
    if (mDetachedWindows.contains(name)) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "mudlet::closeHost: Removing detached window mapping for profile" << name;
#endif
        mDetachedWindows.remove(name);
    }


    // Every command this profile placed, on whichever surface
    removeAddonCommandsForHost(pH);

    mpTabBar->removeTab(name);
    // PLACEMARKER: Host destruction (1) - from all sources
    int hostCount = mHostManager.getHostCount();
    emit signal_hostDestroyed(pH, --hostCount);
    // This is what kills the Host instance:
    mHostManager.deleteHost(name);
    // A detached profile has no tab here, so when it was the active one its
    // closing changes no tab to hand activation to the profile left showing
    if (!getActiveHost() && mpTabBar->count() > 0) {
        slot_tabChanged(mpTabBar->currentIndex());
    }
    emit signal_adjustAccessibleNames();
    updateMultiViewControls();
    updateEmptyMainWindowVisibility();
    // Update main window title since a profile was closed
    updateMainWindowTitle();
}

void mudlet::profileClosing(Host* pHost)
{
    // Its child windows go first: an open context menu closing gives the focus back to the view, which by then is half destroyed
    const auto destroyView = [](QWidget* pView) {
        if (!pView) {
            return;
        }
        QList<QPointer<QWidget>> childWindows;
        for (auto pChild : pView->findChildren<QWidget*>()) {
            if (pChild->isWindow()) {
                childWindows.append(pChild);
            }
        }
        for (const auto& pChildWindow : childWindows) {
            delete pChildWindow.data();
        }
        delete pView;
    };
    if (smpDebugConsole && smpDebugConsole->getHost() == pHost) {
        destroyView(smpDebugArea.data());
    }
    if (TMap* pMap = pHost->mpMap.data()) {
        if (TMapViewManager* pViews = pMap->getViewManager()) {
            pMap->setViewManager(nullptr);
            delete pViews;
        }
    }
    // Takes its sub-consoles, labels, command lines and embedded mapper with it
    destroyView(pHost->mainConsoleView());
    const auto belongsToHost = [pHost](QWidget* pWidget) {
        if (auto* pConsole = qobject_cast<TConsole*>(pWidget)) {
            return pConsole->getHost() == pHost;
        }
        if (auto* pUserWindow = qobject_cast<TDockWidget*>(pWidget)) {
            return pUserWindow->getHost() == pHost;
        }
        // One taken off its console's list is left waiting on a deleteLater()
        if (auto* pToolBar = qobject_cast<TToolBar*>(pWidget)) {
            return pToolBar->getHost() == pHost;
        }
        if (auto* pDock = qobject_cast<QDockWidget*>(pWidget)) {
            auto* pMapper = qobject_cast<dlgMapper*>(pDock->widget());
            return pMapper && pMapper->getHost() == pHost;
        }
        return false;
    };
    // Buffers have no parent, and user windows, toolbars and map docks hang off whichever main window they were docked in
    QList<QPointer<QWidget>> views;
    const auto topLevels = QApplication::topLevelWidgets();
    for (QWidget* pTopLevel : topLevels) {
        if (belongsToHost(pTopLevel)) {
            views.append(pTopLevel);
        }
        const auto docks = pTopLevel->findChildren<QDockWidget*>();
        for (QDockWidget* pDock : docks) {
            if (belongsToHost(pDock)) {
                views.append(pDock);
            }
        }
    }
    for (const auto& pView : views) {
        destroyView(pView.data());
    }
}

void mudlet::updateMultiViewControls()
{
    const bool isEnabled = (mHostManager.getHostCount() > 1);

    if (mpActionMultiView->isEnabled() != isEnabled) {
        mpActionMultiView->setEnabled(isEnabled);
    }

    if (dactionMultiView->isEnabled() != isEnabled) {
        dactionMultiView->setEnabled(isEnabled);
    }

    // Update reattach detached windows menu visibility
    const bool hasDetachedWindows = !mDetachedWindows.isEmpty();

    if (dactionReattachDetachedWindows->isVisible() != hasDetachedWindows) {
        dactionReattachDetachedWindows->setVisible(hasDetachedWindows);
    }
}

void mudlet::reshowRequiredMainConsoles()
{
    if (mpTabBar->count() > 1 && mMultiView) {
        for (const auto& host : mHostManager) {
            if (host->mainConsoleView()) {
                // Only show consoles that are in the main window, not detached ones
                const QString profileName = host->getName();

                if (!mDetachedWindows.contains(profileName)) {
                    host->mainConsoleView()->show();
                }
            }
        }
    }
}

void mudlet::slot_nextProfile()
{
    const int count = mpTabBar->count();
    if (count > 1) {
        mpTabBar->setCurrentIndex((mpTabBar->currentIndex() + 1) % count);
    }
}

void mudlet::slot_previousProfile()
{
    const int count = mpTabBar->count();
    if (count > 1) {
        mpTabBar->setCurrentIndex((mpTabBar->currentIndex() + count - 1) % count);
    }
}

void mudlet::switchToProfileTab(int index)
{
    if (index >= 0 && index < mpTabBar->count()) {
        mpTabBar->setCurrentIndex(index);
    }
}

// Whether this key press would activate one of the profile tab switching
// shortcuts. Comparing it to them literally is not enough - a shortcut can be
// spelt differently to the press that activates it:
bool mudlet::profileSwitchShortcutMatches(const QKeyEvent* ke) const
{
    if (!ke) {
        return false;
    }

    return profileSwitchShortcutMatches(static_cast<Qt::Key>(ke->key()), ke->modifiers());
}

bool mudlet::profileSwitchShortcutMatches(const Qt::Key key, const Qt::KeyboardModifiers modifiers) const
{
    // QShortcutMap retries with the modifiers the platform consumed producing
    // the character stripped off, so Ctrl and a numpad digit activates Ctrl+1,
    // and so does Ctrl+Shift+1 on layouts needing Shift for a top-row digit
    // (French AZERTY) - the same reason handleCtrlTabChange() ignores Shift.
    QList<QKeySequence> candidates;
    const Qt::KeyboardModifiers strippable[] = {Qt::NoModifier, Qt::KeypadModifier, Qt::ShiftModifier, Qt::ShiftModifier | Qt::KeypadModifier};
    for (const auto stripped : strippable) {
        const QKeySequence candidate(QKeyCombination(modifiers & ~stripped, key));
        if (!candidates.contains(candidate)) {
            candidates.append(candidate);
        }
    }

    if (key == Qt::Key_Backtab) {
        // Shift+Tab produces the Backtab keysym while the sequences are spelt
        // with Key_Tab. Shift is normally still set here, but Qt's own Backtab
        // handling does not rely on that, so put it back rather than assume:
        candidates.append(QKeySequence(QKeyCombination(modifiers | Qt::ShiftModifier, Qt::Key_Tab)));
    }

    auto shadows = [&candidates](const QKeySequence& sequence) {
        // A shortcut cleared in the preferences is empty, and would match any candidate that was too
        return !sequence.isEmpty() && candidates.contains(sequence);
    };

    if (shadows(mKeySequenceNextProfile) || shadows(mKeySequencePreviousProfile)) {
        return true;
    }

    for (const auto& sequence : mKeySequencesSwitchToProfile) {
        if (shadows(sequence)) {
            return true;
        }
    }

    return false;
}

// Moved as much as possible to activateProfile()...
void mudlet::slot_tabChanged(int tabID)
{
    const QString hostName = mpTabBar->tabData(tabID).toString();
    activateProfile(mHostManager.getHost(hostName));
    updateDetachedWindowToolbars();
    updateMainWindowTabIndicators();

    // Update main window toolbar state for the new active profile
    updateMainWindowToolbarState();

    // Update main window dock widget visibility for the new active profile
    updateMainWindowDockWidgetVisibilityForProfile(hostName);
}

void mudlet::slot_refreshTabIndicatorsDelayed()
{
    // This slot is called by a timer to refresh tab indicators a few seconds
    // after profile creation to catch connection status changes that typically
    // happen within the first few seconds of opening a profile
    updateMainWindowTabIndicators();
    updateDetachedWindowToolbars();
}

void mudlet::slot_telnetConnectionStateChanged()
{
    // Without this the tab connection indicators only refresh on tab change,
    // toolbar updates, or the 3 s post-load timer, so users typically miss
    // the brief "Connecting" (yellow) state.
    updateMainWindowTabIndicators();
    updateDetachedWindowTabIndicators();
    // A detached window with one profile names its connection state in its title
    for (const auto& detachedWindow : std::as_const(mDetachedWindows)) {
        if (detachedWindow) {
            detachedWindow->updateWindowTitle();
        }
    }
}

QString mudlet::reconnectHint() const
{
    QString place;
    if (mMenuBarVisibility & enums::visibleMaskNormally) {
        //: How to reach a menu item, used in a sentence: %1 is a menu's name, %2 an item in it, e.g. "Games ▸ Reconnect"
        place = tr("%1 ▸ %2").arg(menuGames->title(), dactionReconnect->text()).remove(QLatin1Char('&'));
    } else {
        //: Used in a sentence: %1 is the name of the toolbar button that connects to the game again
        place = tr("the %1 button").arg(mpActionReconnect->text().remove(QLatin1Char('&')));
    }
    if (mKeySequenceReconnect.isEmpty()) {
        //: Tells the player how to connect to the game again; %1 is where to click, e.g. "Games ▸ Reconnect"
        return tr("Use %1 to connect.").arg(place);
    }
    //: Tells the player how to connect to the game again; %1 is where to click, e.g. "Games ▸ Reconnect", and %2 the keyboard shortcut for it, e.g. "Alt+R"
    return tr("Use %1 (%2) to connect.").arg(place, keySequenceForProse(mKeySequenceReconnect));
}

// Renders a key sequence for use inside a sentence. NativeText produces the
// macOS shortcut glyphs (like the tab glyph in "⌃⇥") which many users cannot
// read, so on macOS spell the keys out the way Apple's docs do instead
// ("Control-Tab", "Command-1"):
QString mudlet::keySequenceForProse(const QKeySequence& sequence)
{
#if defined(Q_OS_MACOS)
    QStringList keys = sequence.toString(QKeySequence::PortableText).split(QLatin1Char('+'));
    for (auto& key : keys) {
        if (key == qsl("Meta")) {
            key = qsl("Control");
        } else if (key == qsl("Ctrl")) {
            key = qsl("Command");
        } else if (key == qsl("Alt")) {
            key = qsl("Option");
        }
    }
    return keys.join(QLatin1Char('-'));
#else
    return sequence.toString(QKeySequence::NativeText);
#endif
}

QString mudlet::profileSwitchingTip(const Host* pHost) const
{
    // The caret mode key wins over a shortcut whose press it takes while the input line or main window has the keyboard
    if (pHost && !mKeySequenceNextProfile.isEmpty() && Host::caretShortcutMatches(pHost->mCaretShortcut, mKeySequenceNextProfile[0])) {
        //: Shown in a balloon when a second game opens and the profile's caret mode key is also the key for the next game. %1 and %2 are keyboard shortcuts, e.g. Ctrl+1 and Ctrl+9 (Command-1 and Command-9 on macOS)
        return tr("Press %1 through %2 to jump straight to one of your open games. You can change these keys in the preferences.")
                .arg(keySequenceForProse(mKeySequencesSwitchToProfile.front()), keySequenceForProse(mKeySequencesSwitchToProfile.back()));
    }
    //: Shown in a balloon when a second game opens. %1, %2 and %3 are keyboard shortcuts, e.g. Ctrl+Tab, Ctrl+1 and Ctrl+9 (Control-Tab, Command-1 and Command-9 on macOS)
    return tr("Press %1 to cycle through your open games, or %2 to %3 to jump straight to one. You can change these keys in the preferences.")
            .arg(keySequenceForProse(mKeySequenceNextProfile), keySequenceForProse(mKeySequencesSwitchToProfile.front()), keySequenceForProse(mKeySequencesSwitchToProfile.back()));
}

void mudlet::addConsoleForNewHost(Host* pH)
{
    if (pH->mainConsoleView()) {
        return;
    }
    auto pConsole = new (std::nothrow) TMainConsole(pH);
    if (!pConsole) {
        return;
    }
    pH->setMainConsoleView(pConsole);
    pConsole->setWindowTitle(pH->getName());
    pConsole->setObjectName(pH->getName());

    // Refresh tab connection indicators on each socket state change.
    connect(&pH->mTelnet, &cTelnet::signal_connecting, this, &mudlet::slot_telnetConnectionStateChanged, Qt::UniqueConnection);
    connect(&pH->mTelnet, &cTelnet::signal_connected, this, &mudlet::slot_telnetConnectionStateChanged, Qt::UniqueConnection);
    connect(&pH->mTelnet, &cTelnet::signal_disconnected, this, &mudlet::slot_telnetConnectionStateChanged, Qt::UniqueConnection);
    connect(&pH->mTelnet, &cTelnet::signal_connectingCalledOff, this, &mudlet::slot_telnetConnectionStateChanged, Qt::UniqueConnection);

    // Qt::UniqueConnection cannot dedupe the functor connections below (a documented
    // no-op that also prints a warning); duplicate wiring is instead prevented by
    // the `if (pH->mainConsoleView()) return;` early-return at the top of this function.
    connect(&pH->mTelnet, &cTelnet::signal_bell, this, [this, pH]() {
        alertUser(*pH, 3000);
        if (!mHostManager.media().gameMuted()) {
            QApplication::beep();
        }
    });
    connect(&pH->mTelnet, &cTelnet::signal_characterModeDetected, this, [this, pTelnet = &pH->mTelnet]() {
        if (showCharacterModeWarning()) {
            showedCharacterModeWarning();
            pTelnet->postCharacterModeWarning();
        }
    });

    connect(&pH->mTelnet, &cTelnet::signal_packageDownloadStarted, pConsole, &TMainConsole::showPackageDownloadProgress, Qt::UniqueConnection);
    connect(&pH->mTelnet, &cTelnet::signal_packageDownloadProgress, pConsole, &TMainConsole::updatePackageDownloadProgress, Qt::UniqueConnection);
    connect(&pH->mTelnet, &cTelnet::signal_packageDownloadFinished, pConsole, &TMainConsole::closePackageDownloadProgress, Qt::UniqueConnection);

    connect(pH, &Host::signal_unreadErrorsChanged, this, &mudlet::updateShowErrorsAction, Qt::UniqueConnection);
    connect(pH, &Host::signal_showMapperScriptReminder, pConsole, &TMainConsole::showMapperScriptReminder, Qt::UniqueConnection);
    connect(pH, &Host::signal_showUnpackingProgress, pConsole, &TMainConsole::showUnpackingProgress, Qt::UniqueConnection);
    connect(pH, &Host::signal_hideUnpackingProgress, pConsole, &TMainConsole::closeUnpackingProgress, Qt::UniqueConnection);
    HostDialogs::connectTeardown(pH);
    // The editor is built when first opened, and until then this keeps what it would show
    HostDialogs::of(pH);

    // Functor connects again, so no Qt::UniqueConnection: see the note above signal_bell's
    connect(pH, &Host::signal_consoleFontChanged, this, [](const QFont& font) {
        if (smpDebugArea && smpDebugConsole) {
            smpDebugConsole->setFont(font);
        }
    });
    connect(pH, &Host::signal_profileStyleSheetChanged, this, [this, pH](const QString& styleSheet) {
        if (pH == mpCurrentActiveHost) {
            setGlobalStyleSheet(styleSheet);
        }
    });
    connect(pH, &Host::signal_discordGameChanged, this, &mudlet::updateDiscordNamedIcon);
    connect(pH, &Host::signal_profileResetting, this, [this, pH]() {
        removeAddonCommandsForHost(pH);
    });
    connect(pH, &Host::signal_packageRemoved, this, [this, pH](const QString& packageName) {
        removeAddonCommandsForHost(pH, packageName);
    });

    // Give the map the manager of its secondary views, and wire the map engine's
    // progress signals to the console that owns the dialog. Must be connected
    // before the profile's map is loaded (further down in
    // slot_connectionDialogueFinished()), or early map operations have no
    // frontend to show progress.
    if (!pH->mpMap.isNull()) {
        auto pMap = pH->mpMap.data();
        if (!pMap->getViewManager()) {
            pMap->setViewManager(new TMapViewManager(pH, pMap));
        }
        connect(pMap, &TMap::signal_mapTransferProgressStart, pConsole, &TMainConsole::showMapTransferProgress, Qt::UniqueConnection);
        connect(pMap, &TMap::signal_mapJsonProgressStart, pConsole, &TMainConsole::showMapJsonProgress, Qt::UniqueConnection);
        connect(pMap, &TMap::signal_mapProgressSetLabel, pConsole, &TMainConsole::setMapProgressDialogLabel, Qt::UniqueConnection);
        connect(pMap, &TMap::signal_mapProgressSetRange, pConsole, &TMainConsole::setMapProgressDialogRange, Qt::UniqueConnection);
        connect(pMap, &TMap::signal_mapProgressSetValue, pConsole, &TMainConsole::setMapProgressDialogValue, Qt::UniqueConnection);
        connect(pMap, &TMap::signal_mapProgressDisableCancel, pConsole, &TMainConsole::disableMapProgressDialogCancel, Qt::UniqueConnection);
        connect(pMap, &TMap::signal_mapProgressClose, pConsole, &TMainConsole::closeMapProgressDialog, Qt::UniqueConnection);
        connect(pMap, &TMap::signal_mapProgressRepaintWanted, pConsole, &TMainConsole::repaintMapProgressDialog, Qt::UniqueConnection);
    }

    if (pH->mpMedia) {
        // Pin DirectConnection so the bool& out-parameter is filled synchronously, never queued.
        connect(pH->mpMedia.data(), &TMedia::signal_setupVideoOutput, pConsole, &TMainConsole::setupVideoOutput, static_cast<Qt::ConnectionType>(Qt::DirectConnection | Qt::UniqueConnection));
        connect(pH->mpMedia.data(), &TMedia::signal_hideVideoOutput, pConsole, &TMainConsole::hideVideoOutput, static_cast<Qt::ConnectionType>(Qt::DirectConnection | Qt::UniqueConnection));
    }

    // Direct: openIRC() and sendIrc() expect the window to be up once the emit returns.
    connect(
            pH,
            &Host::signal_showIrcClient,
            this,
            [pH]() {
                if (!pH->mpDlgIRC) {
                    pH->mpDlgIRC = new dlgIRC(pH);
                }
                // show() leaves a minimized window minimized
                pH->mpDlgIRC->setWindowState(pH->mpDlgIRC->windowState() & ~Qt::WindowMinimized);
                pH->mpDlgIRC->raise();
                pH->mpDlgIRC->show();
            },
            Qt::DirectConnection);

#if !defined(QT_NO_SSL)
    // A queued connection is essential here. signal_promptTlsAvailable() is
    // emitted deep inside cTelnet's socket-parsing call stack, and the modal
    // QMessageBox::exec() below spins a nested event loop. Delivering it queued
    // lets that parse pass unwind first, so the dialog runs with no cTelnet frames
    // beneath it: a profile teardown while the dialog is open (e.g. a Lua
    // closeProfile()) then cannot free the cTelnet whose stack we would otherwise
    // return into, and the answer cannot mutate the socket mid-parse. The QPointer
    // capture then fully protects the (now top-level) lambda body.
    connect(
            &pH->mTelnet,
            &cTelnet::signal_promptTlsAvailable,
            this,
            [pH = QPointer<Host>(pH)](const QString& text, const QString& informativeText) {
                auto pMsgBox = new QMessageBox();
                pMsgBox->setIcon(QMessageBox::Question);
                pMsgBox->setText(text);
                pMsgBox->setInformativeText(informativeText);
                pMsgBox->setStandardButtons(QMessageBox::Yes | QMessageBox::No);
                pMsgBox->setDefaultButton(QMessageBox::Yes);
                // Make using Escape mean no change:
                pMsgBox->setEscapeButton(QMessageBox::No);
                const int ret = pMsgBox->exec();
                delete pMsgBox;
                if (!pH) {
                    qWarning() << "mudlet: the profile vanished while the TLS upgrade prompt was open; discarding the user's answer.";
                    return;
                }
                pH->mTelnet.slot_tlsUpgradeResponse(ret == QMessageBox::Yes);
            },
            Qt::QueuedConnection);
#endif

    // Apply Host's console buffer size settings to the newly created console
    int bufferSize = pH->getConsoleBufferSize();
    if (pH->getUseMaxConsoleBufferSize()) {
        bufferSize = pConsole->buffer.getMaxBufferSize();
    }
    // Calculate batch delete size as 5% of buffer size (minimum 100)
    const int batchDeleteSize = std::max(100, bufferSize / 5);
    pConsole->buffer.setBufferSize(bufferSize, batchDeleteSize);
    const QString profileName = pH->getName();

    // Check if this profile should be in a detached window
    if (mDetachedWindows.contains(profileName)) {
        TDetachedWindow* detachedWindow = mDetachedWindows[profileName];
        if (detachedWindow) {
            detachedWindow->addProfile(profileName, pConsole);
            return;
        }
        qWarning() << "addConsoleForNewHost: Profile" << profileName << "has null detached window, removing from map";
        mDetachedWindows.remove(profileName);
    }

    // Add to main window (original behavior)
    const QString tabName = profileName;
    const int newTabID = mpTabBar->addTab(tabName);
    /*
     * There is a sneaky feature on some OSes (I found it on FreeBSD but
     * it is notable switched OFF by default on MacOs) where Qt adds an
     * automatically generated accelarator to the text on the tab which - at
     * least on FreeBSD - causes the Text to be CHANGED from what is set (an
     * underscore is added to a suitably unique letter but that, being a text
     * accelerator is converted to an additional '&' in the text when it is
     * read) - this messes up identifying the tab by its name - so we now get
     * around it by also storing the text in the tab's data - see:
     * + void qt_set_sequence_auto_mnemonic(bool) in 'QKeySequence' documentation
     * + "Detailed Description" in 'QShortCut' documentation
     * + "QTabBar creates automatic mnemonic keys in the manner of
     *    QAbstractButton; e.g. if a tab's label is '&Graphics', Alt+G becomes
     *    a shortcut key for switching to that tab." in 'QTabBar' documentation"
     */
    mpTabBar->setTabData(newTabID, tabName);

    // Caller blocks the event loop next (loadGlobal, installModulesList,
    // loadMap, ...), so a deferred update() would leave the tab blank until
    // that finishes. Paint synchronously instead. Seeded as Connecting; the
    // offline branch of slot_connectionDialogueFinished resets it.
    if (mShowTabConnectionIndicators) {
        mpTabBar->setTabConnectionIndicator(newTabID, TabConnectionIndicator::Connecting);
    }
    mpTabBar->repaint();

    //: Title of a balloon pointing out the redesigned Settings window
    const QString settingsCalloutTitle = tr("Settings have a new look");
    //: Body of a balloon pointing out the redesigned Settings window
    const QString settingsCalloutBody = tr("Settings are now grouped by task, and you can search for any of them by name. Changes take effect as soon as you make them.");
    // Whichever is on screen gets the balloon, the toolbar if both are; by
    // default only the menu bar is shown
    TFeatureCallout::maybeShow(qsl("redesignedSettings"), mpMainToolBar->widgetForAction(mpActionOptions), settingsCalloutTitle, settingsCalloutBody);
    TFeatureCallout::maybeShow(qsl("redesignedSettings"), menuBar(), menuOptions->menuAction(), settingsCalloutTitle, settingsCalloutBody);

    // Tab switching only becomes relevant once a second profile is open; an
    // empty sequence means the player cleared the shortcut and already knows
    // about the feature:
    if (mpTabBar->count() == 2 && !mKeySequenceNextProfile.isEmpty()) {
        //: Title of a balloon pointing out the newly added profile tab switching shortcuts
        TFeatureCallout::maybeShow(qsl("profileTabShortcuts"), mpTabBar, tr("Switch games with the keyboard"), profileSwitchingTip(pH));
    }

    // update the window title for the currently selected profile
    updateMainWindowTitle();

    // Hidden before the new console joins the splitter: sharing it even briefly lays the profile in front out
    // narrower, and its scripts keep that layout while hidden
    if (mpCurrentActiveHost && !mMultiView) {
        mpCurrentActiveHost->mainConsoleView()->hide();
    }
    mpSplitter_profileContainer->addWidget(pConsole);
    updateEmptyMainWindowVisibility();

    pConsole->show();

    pH->getActionUnit()->updateAllToolbars();

    pH->mainConsoleView()->show();
    pH->mainConsoleView()->repaint();
    pH->mainConsoleView()->refresh();
    pH->mainConsoleView()->mpCommandLine->repaint();
    pH->mainConsoleView()->mpCommandLine->setFocus();
    pH->mainConsoleView()->show();
    // Setting mpCurrentActiveHost to pH is now done by the following
    slot_tabChanged(newTabID);

    const int x = pH->mainConsoleView()->width();
    const int y = pH->mainConsoleView()->height();
    const QSize s = QSize(x, y);
    QResizeEvent event(s, s);
    updateDiscordNamedIcon();
    QApplication::sendEvent(pH->mainConsoleView(), &event);
    // This is needed to completely show the first autoloaded profile so that
    // it can be properly hidden by a second one (without it the:
    // mpCurrentActiveHost->mainConsoleView()->hide() does not work correctly and two
    // profiles get shown across a split screen - even though mMultiView is NOT
    // set)!
    qApp->processEvents();

    // Set up a timer to refresh tab indicators after a few seconds
    // This catches connection status changes that typically happen shortly after profile creation
    QTimer::singleShot(3s, this, &mudlet::slot_refreshTabIndicatorsDelayed);
}

// Applies the active profile's "mapperButton" setConfig mode on top of the
// baseline the toolbar management functions computed, and lets each detached
// window re-derive the same for its own profile. Called by those functions and
// when a script changes the mode at runtime.
void mudlet::updateMapActionAvailability()
{
    Host* pHost = getActiveHost();
    const bool scriptAllows = !pHost || pHost->mMapperButtonMode != Host::MapperButtonMode::Disabled;
    mpActionMapper->setEnabled(mMapActionBaselineEnabled && scriptAllows);
    dactionShowMap->setEnabled(mMapActionBaselineEnabled && scriptAllows);

    for (const auto& detachedWindow : mDetachedWindows) {
        if (detachedWindow) {
            detachedWindow->updateToolBarActions();
        }
    }
}

void mudlet::disableToolbarButtons()
{
    mMapActionBaselineEnabled = false;
    mpActionTriggers->setEnabled(false);
    dactionScriptEditor->setEnabled(false);
    dactionShowErrors->setEnabled(false);

    mpActionAliases->setEnabled(false);

    mpActionTimers->setEnabled(false);

    mpActionButtons->setEnabled(false);

    mpActionScripts->setEnabled(false);

    mpActionKeys->setEnabled(false);

    mpActionVariables->setEnabled(false);

    mpActionMapper->setEnabled(false);
    dactionShowMap->setEnabled(false);
    dactionNewMapWindow->setEnabled(false);

    mpActionNotes->setEnabled(false);
    dactionNotepad->setEnabled(false);

    mpButtonPackageManagers->setEnabled(false);
    dactionPackageManager->setEnabled(false);
    dactionModuleManager->setEnabled(false);
    dactionPackageExporter->setEnabled(false);
    dactionExportToMudletWeb->setEnabled(false);

    dactionToggleTimeStamp->setEnabled(false);
    dactionToggleTimeStamp->setChecked(false);
    dactionToggleReplay->setEnabled(false);
    dactionToggleLogging->setEnabled(false);
    dactionToggleEmergencyStop->setEnabled(false);

    dactionInputLine->setEnabled(false);

    mpActionReplay->setEnabled(false);
    mpActionReplay->setToolTip(tr("<p>Load a Mudlet replay.</p>"
                                  "<p><i>Disabled until a profile is loaded.</i></p>"));
    // The menu items will not show tool-tips unless the parent menu is set to
    // show tool-tips which is likely to be done in near future when there are
    // more texts to show {the default is to repeat the menu text which is not
    // useful} with a call to menuEditor->setToolTipsVisible(true);
    dactionReplay->setToolTip(mpActionReplay->toolTip());
    dactionReplay->setEnabled(false);

    mpActionReconnect->setEnabled(false);
    dactionReconnect->setEnabled(false);

    mpActionDisconnect->setEnabled(false);
    dactionDisconnect->setEnabled(false);

    mpActionCloseProfile->setEnabled(false);
    dactionCloseProfile->setEnabled(false);

    updateDetachedWindowToolbars();
    updateMainWindowTabIndicators();
}

void mudlet::updateShowErrorsAction()
{
    // The menu's own words, as the .ui file gives them
    const QString showErrors = QCoreApplication::translate("main_window", "Show errors");
    // Not the active host: a detached window makes its own profile active while it opens the editor
    Host* pHost = addonShownProfileIn(this);
    const int count = pHost ? pHost->unreadErrorCount() : 0;
    //: The "Show errors" item in the "Toolbox" menu while the profile's scripts have had errors the player has not seen yet; %1 is "Show errors"
    dactionShowErrors->setText(count > 0 ? tr("%1 (%n new)", nullptr, count).arg(showErrors) : showErrors);
    for (const auto& pDetachedWindow : std::as_const(mDetachedWindows)) {
        if (pDetachedWindow) {
            pDetachedWindow->updateShowErrorsAction();
        }
    }
}

void mudlet::updateMainWindowToolbarState()
{
    // Update toolbar buttons based on whether the main window has any active profiles
    // This is called when tabs are detached/reattached to ensure proper button states

    Host* activeHost = getActiveHost();
    bool hasActiveProfileInMainWindow = false;

    // Check if we have tabs in the main window and if the active host is actually in the main window
    if (activeHost != nullptr && mpTabBar->count() > 0) {
        QString activeHostName = activeHost->getName();
        // Check if the active host is NOT in a detached window
        hasActiveProfileInMainWindow = !mDetachedWindows.contains(activeHostName);
    }

    updateShowErrorsAction();

    // Profile-specific actions should only be enabled if there's an active profile in the main window
    mpActionCloseProfile->setEnabled(hasActiveProfileInMainWindow);
    dactionCloseProfile->setEnabled(hasActiveProfileInMainWindow);

    // Connection actions should also follow the same logic
    mpActionReconnect->setEnabled(hasActiveProfileInMainWindow);
    dactionReconnect->setEnabled(hasActiveProfileInMainWindow);

    mpActionDisconnect->setEnabled(hasActiveProfileInMainWindow);
    dactionDisconnect->setEnabled(hasActiveProfileInMainWindow);

    // Profile editor actions - only enable if there's an active profile in main window
    mpActionTriggers->setEnabled(hasActiveProfileInMainWindow);
    dactionScriptEditor->setEnabled(hasActiveProfileInMainWindow);
    dactionShowErrors->setEnabled(hasActiveProfileInMainWindow);

    mpActionAliases->setEnabled(hasActiveProfileInMainWindow);
    mpActionTimers->setEnabled(hasActiveProfileInMainWindow);
    mpActionButtons->setEnabled(hasActiveProfileInMainWindow);
    mpActionScripts->setEnabled(hasActiveProfileInMainWindow);
    mpActionKeys->setEnabled(hasActiveProfileInMainWindow);
    mpActionVariables->setEnabled(hasActiveProfileInMainWindow);

    mMapActionBaselineEnabled = hasActiveProfileInMainWindow;
    updateMapActionAvailability();
    dactionNewMapWindow->setEnabled(hasActiveProfileInMainWindow);

    mpActionNotes->setEnabled(hasActiveProfileInMainWindow);
    dactionNotepad->setEnabled(hasActiveProfileInMainWindow);

    mpButtonPackageManagers->setEnabled(hasActiveProfileInMainWindow);
    dactionPackageManager->setEnabled(hasActiveProfileInMainWindow);
    dactionModuleManager->setEnabled(hasActiveProfileInMainWindow);
    dactionPackageExporter->setEnabled(hasActiveProfileInMainWindow);
    dactionExportToMudletWeb->setEnabled(hasActiveProfileInMainWindow);

    dactionToggleTimeStamp->setEnabled(hasActiveProfileInMainWindow);
    dactionToggleReplay->setEnabled(hasActiveProfileInMainWindow);
    dactionToggleLogging->setEnabled(hasActiveProfileInMainWindow);
    dactionToggleEmergencyStop->setEnabled(hasActiveProfileInMainWindow);

    dactionInputLine->setEnabled(hasActiveProfileInMainWindow);

    // Replay action has special logic
    if (!mpToolBarReplay && hasActiveProfileInMainWindow) {
        mpActionReplay->setEnabled(true);
        dactionReplay->setEnabled(true);
        mpActionReplay->setToolTip(utils::richText(tr("Load a Mudlet replay.")));
        dactionReplay->setToolTip(mpActionReplay->toolTip());
    } else if (!hasActiveProfileInMainWindow) {
        mpActionReplay->setEnabled(false);
        dactionReplay->setEnabled(false);
        mpActionReplay->setToolTip(tr("<p>Load a Mudlet replay.</p>"
                                      "<p><i>Disabled until a profile is loaded.</i></p>"));
        dactionReplay->setToolTip(mpActionReplay->toolTip());
    }

    mpActionMudletDiscord->setEnabled(true);
    dactionDiscord->setEnabled(true);

    // Hide Discord button in main window when no profiles are active (revert to default state)
    mpButtonDiscord->setVisible(hasActiveProfileInMainWindow);

    // Update Discord icon visibility based on active host state
    updateDiscordNamedIcon();

    updateDetachedWindowToolbars();
    updateMainWindowTabIndicators();
}

void mudlet::updateMainWindowTitle()
{
    QString mainWindowActiveProfileName;

    // Find the currently active profile that's displayed in the main window
    if (mpTabBar->count() > 0) {
        if (mpCurrentActiveHost) {
            QString currentActiveProfileName = mpCurrentActiveHost->getName();
            bool currentProfileInMainWindow = !mDetachedWindows.contains(currentActiveProfileName);

            if (currentProfileInMainWindow) {
                // The globally active profile is in the main window
                mainWindowActiveProfileName = currentActiveProfileName;
            } else {
                // The globally active profile is detached, find which profile is
                // currently selected in the main window tab bar
                int currentTabIndex = mpTabBar->currentIndex();

                if (currentTabIndex >= 0) {
                    QString tabProfileName = mpTabBar->tabData(currentTabIndex).toString();

                    if (!mDetachedWindows.contains(tabProfileName)) {
                        mainWindowActiveProfileName = tabProfileName;
                    }
                }
            }
        }
    }

    // Set window title based on whether we have an active profile in the main window
    if (!mainWindowActiveProfileName.isEmpty()) {
        setWindowTitle(qsl("%1%2 - %3").arg(mainWindowActiveProfileName, mainWindowMicrophoneMarker(), MudletApp::scmVersion()));
    } else {
        // No active profiles in main window, show just the version
        setWindowTitle(MudletApp::scmVersion());
    }
}

// Any profile the main window holds, not only the tab it is showing - the same
// rule a detached window follows. Asking only about the shown tab left the
// commonest arrangement of all unmarked: two games open here, the one in the
// background listening, and nothing anywhere saying the microphone was live.
QString mudlet::mainWindowMicrophoneMarker() const
{
    auto* pSpeechBridge = TSpeechBridge::instance();
    Host* pOwner = pSpeechBridge ? pSpeechBridge->microphoneOwner() : nullptr;
    if (!pOwner || mDetachedWindows.contains(pOwner->getName())) {
        return QString();
    }
    return microphoneMarkerFor(pOwner->getName());
}

// An open microphone said where the window manager will show it. Every other
// signal Mudlet has - a button, a menu item, a pulsing icon - needs the window
// to be on screen, and the one moment a player most needs to know a microphone
// is open is when it is not: minimised, or behind a browser, which is exactly
// the case "stt focus keep" is for.
//
// It marks the device rather than the purpose. Core knows a microphone is open
// for this profile; what it is open *for* is the package's business, and a
// title is no place to guess at it.
QString mudlet::microphoneMarkerFor(const QString& profileName) const
{
    auto* pSpeechBridge = TSpeechBridge::instance();
    Host* pOwner = pSpeechBridge ? pSpeechBridge->microphoneOwner() : nullptr;
    if (!pOwner || pOwner->getName() != profileName) {
        return QString();
    }
    //: Added to the title of the window whose profile has the microphone open, after the profile name
    return tr(" (listening)");
}

// Titles carry the marker, so every window has to be asked again whenever the
// microphone changes hands - including the one that just lost it.
void mudlet::refreshMicrophoneMarkers()
{
    updateMainWindowTitle();
    for (auto it = mDetachedWindows.constBegin(); it != mDetachedWindows.constEnd(); ++it) {
        if (it.value()) {
            it.value()->updateWindowTitle();
        }
    }
}

void mudlet::enableToolbarButtons()
{
    mpActionTriggers->setEnabled(true);
    dactionScriptEditor->setEnabled(true);
    dactionShowErrors->setEnabled(true);

    mpActionAliases->setEnabled(true);

    mpActionTimers->setEnabled(true);

    mpActionButtons->setEnabled(true);

    mpActionScripts->setEnabled(true);

    mpActionKeys->setEnabled(true);

    mpActionVariables->setEnabled(true);

    mpActionMudletDiscord->setEnabled(true);
    dactionDiscord->setEnabled(true);

    mMapActionBaselineEnabled = true;
    updateMapActionAvailability();
    dactionNewMapWindow->setEnabled(true);

    mpActionNotes->setEnabled(true);
    dactionNotepad->setEnabled(true);

    mpButtonPackageManagers->setEnabled(true);
    dactionPackageManager->setEnabled(true);
    dactionModuleManager->setEnabled(true);
    dactionPackageExporter->setEnabled(true);
    dactionExportToMudletWeb->setEnabled(true);

    dactionToggleTimeStamp->setEnabled(true);
    dactionToggleReplay->setEnabled(true);
    dactionToggleLogging->setEnabled(true);
    dactionToggleEmergencyStop->setEnabled(true);


    dactionInputLine->setEnabled(true);

    if (!mpToolBarReplay) {
        // Only enable the replay button if it is not disabled because there is
        // another profile loaded and already playing a replay {when the replay
        // toolbar pointer will be non-null}:
        mpActionReplay->setEnabled(true);
        dactionReplay->setEnabled(true);
        mpActionReplay->setToolTip(utils::richText(tr("Load a Mudlet replay.")));
        // The menu items will not show tool-tips unless the parent menu is set to
        // show tool-tips which is likely to be done in near future when there are
        // more texts to show {the default is to repeat the menu text which is not
        // useful} with a call to menuEditor->setToolTipsVisible(true);
        dactionReplay->setToolTip(mpActionReplay->toolTip());
    }

    mpActionReconnect->setEnabled(true);
    dactionReconnect->setEnabled(true);

    mpActionDisconnect->setEnabled(true);
    dactionDisconnect->setEnabled(true);

    mpActionCloseProfile->setEnabled(true);
    dactionCloseProfile->setEnabled(true);

    // As this is called when a profile is loaded it is time to check whether
    // we need to continue to show the main menu and/or the main toolbar
    adjustMenuBarVisibility();
    adjustToolBarVisibility();
    updateDetachedWindowToolbars();
    updateMainWindowTabIndicators();
}

bool mudlet::saveWindowLayout()
{
    qDebug() << "mudlet::saveWindowLayout() - Already-Saved:" << mHasSavedLayout;
    if (mHasSavedLayout) {
        return false;
    }

    const QString layoutFilePath = MudletApp::getMudletPath(enums::mainDataItemPath, qsl("windowLayout.dat"));

    QSaveFile layoutFile(layoutFilePath);
    if (layoutFile.open(QIODevice::WriteOnly)) {
        // revert update markers to ready objects for saving.
        commitLayoutUpdates();

        const QByteArray layoutData = saveState();
        QDataStream ofs(&layoutFile);
        ofs.setVersion(QDataStream::Qt_5_12);
        ofs << layoutData;
        if (!layoutFile.commit()) {
            qWarning() << "mudlet::saveWindowLayout: error saving window layout file:" << layoutFilePath << layoutFile.errorString();
            return false;
        }

        if (!saveFloatingDockGeometries()) {
            return false;
        }

        mHasSavedLayout = true;
        return true;
    }
    qWarning() << "mudlet::saveWindowLayout: error opening window layout file for writing:" << layoutFilePath << layoutFile.errorString();
    return false;
}

bool mudlet::loadWindowLayout()
{
    if (mIsLoadingLayout) {
        qDebug() << "mudlet::loadWindowLayout() - already loading...";
        return false;
    }
    qDebug() << "mudlet::loadWindowLayout() - loading layout.";

    const QString layoutFilePath = MudletApp::getMudletPath(enums::mainDataItemPath, qsl("windowLayout.dat"));

    QFile layoutFile(layoutFilePath);
    if (layoutFile.exists()) {
        if (layoutFile.open(QIODevice::ReadOnly)) {
            mIsLoadingLayout = true;

            QByteArray layoutData;
            QDataStream ifs(&layoutFile);
            ifs.setVersion(QDataStream::Qt_5_12);
            ifs >> layoutData;
            layoutFile.close();

            mRestoringLayout = true;
            const bool rv = restoreState(layoutData);

            if (rv) {
                mDockSidesKeepTheirDepth = true;
                restoreFloatingDockGeometries();
                keepFloatingDocksOnScreen();
                commitLayoutUpdates(true);
                for (auto pHost : mHostManager) {
                    if (pHost && pHost->mainConsoleView()) {
                        pHost->mainConsoleView()->reportDockGeometry();
                    }
                }
            }
            mRestoringLayout = false;
            // Before mIsLoadingLayout drops, so a handler run from here is still refused a nested load or a save
            runCallsAfterDockLayout();
            mIsLoadingLayout = false;

            return rv;
        }
    }
    return false;
}

void mudlet::callAfterDockLayout(QObject* context, std::function<void()> callback)
{
    if (mCallsAfterDockLayout.isEmpty()) {
        // Nothing says when Qt has finished a layout it began itself, but it does so before the event loop runs again
        QMetaObject::invokeMethod(this, &mudlet::runCallsAfterDockLayout, Qt::QueuedConnection);
    }
    mCallsAfterDockLayout.append({context, std::move(callback)});
}

void mudlet::runCallsAfterDockLayout()
{
    if (mRestoringLayout) {
        return;
    }
    for (const auto& [context, callback] : std::exchange(mCallsAfterDockLayout, {})) {
        if (context) {
            callback();
        }
    }
}

void mudlet::commitLayoutUpdates(bool flush)
{
    for (auto pHost : mHostManager) {
        if (pHost->commitLayoutUpdates(flush)) {
            mHasSavedLayout = false;
        }
    }
}

bool mudlet::saveFloatingDockGeometries()
{
    const QString geoFilePath = MudletApp::getMudletPath(enums::mainDataItemPath, qsl("windowLayoutGeometry.dat"));

    QSaveFile geoFile(geoFilePath);
    if (!geoFile.open(QIODevice::WriteOnly)) {
        qWarning() << "mudlet::saveFloatingDockGeometries: error opening geometry file for writing:" << geoFile.errorString();
        return false;
    }

    QDataStream ofs(&geoFile);
    ofs.setVersion(QDataStream::Qt_5_12);

    QMap<QString, QByteArray> geometries;
    for (auto pHost : mHostManager) {
        if (!pHost || !pHost->mainConsoleView()) {
            continue;
        }
        const auto hostName = pHost->getName();
        for (const QString& name : pHost->mainConsoleView()->dockWidgetNames()) {
            auto pDockWidget = pHost->mainConsoleView()->dockWidget(name);
            if (pDockWidget && pDockWidget->isFloating()) {
                const QString key = qsl("%1/%2").arg(hostName, name);
                geometries[key] = pDockWidget->saveGeometry();
            }
        }
    }

    ofs << geometries;

    if (!geoFile.commit()) {
        qWarning() << "mudlet::saveFloatingDockGeometries: error saving geometry file:" << geoFile.errorString();
        return false;
    }
    return true;
}

// Once Qt stops sizing sides from their hints, it gives a dock shown in an area that was used before, or that a restored
// layout left empty, the depth the area had rather than its size hint, no less than its minimum
void mudlet::growDockToSizeHint(QDockWidget* dock, bool onlyFromMinimum)
{
    using namespace std::chrono_literals;
    QTimer::singleShot(0ms, dock, [this, dock, onlyFromMinimum]() {
        if (dock->parentWidget() != this || dock->isFloating()) {
            return;
        }
        // Hidden again before this ran, a move would otherwise leave it the area's old depth when next shown; growing
        // from the minimum needs no retry, as growDockToSizeHintWhenShown() does that on every show
        if (!dock->isVisible()) {
            if (!onlyFromMinimum) {
                // The dock owns its one pending retry, so a retry still waiting when the dock is deleted goes with it
                delete dock->findChild<QObject*>(qsl("dockGrowthRetry"), Qt::FindDirectChildrenOnly);
                auto pRetry = new QObject(dock);
                pRetry->setObjectName(qsl("dockGrowthRetry"));
                const auto retry = [this, dock, pRetry]() {
                    pRetry->deleteLater();
                    growDockToSizeHint(dock, false);
                };
                connect(dock, &QDockWidget::visibilityChanged, pRetry, retry, Qt::SingleShotConnection);
            }
            return;
        }
        // Layout requests climb one posted event per level, so without this flush the side would be sized, for good,
        // against the splitter's stale minimum width
        uiDesign::invalidateLayoutsUpTo(mpSplitter_profileContainer, this);
        layout()->activate();
        const Qt::DockWidgetArea area = dockWidgetArea(dock);
        const Qt::Orientation orientation = (area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea) ? Qt::Vertical : Qt::Horizontal;
        const auto depth = [orientation](const QSize& size) {
            return orientation == Qt::Vertical ? size.height() : size.width();
        };
        const int current = depth(dock->size());
        const int wanted = depth(dock->sizeHint());
        if (current >= wanted || (onlyFromMinimum && current > depth(dock->minimumSizeHint()))) {
            return;
        }
        resizeDocks({dock}, {wanted}, orientation);
        mDockSidesKeepTheirDepth = true;
    });
}

// Only from its minimum, so a size the player chose or a saved layout restored stays
void mudlet::growDockToSizeHintWhenShown(QDockWidget* dock)
{
    connect(dock, &QDockWidget::visibilityChanged, this, [this, dock](bool visible) {
        if (visible) {
            growDockToSizeHint(dock, true);
        }
    });
}

void mudlet::restoreFloatingDockGeometries()
{
    const QString geoFilePath = MudletApp::getMudletPath(enums::mainDataItemPath, qsl("windowLayoutGeometry.dat"));

    QFile geoFile(geoFilePath);
    if (!geoFile.exists() || !geoFile.open(QIODevice::ReadOnly)) {
        return;
    }

    QDataStream ifs(&geoFile);
    ifs.setVersion(QDataStream::Qt_5_12);

    QMap<QString, QByteArray> geometries;
    ifs >> geometries;
    geoFile.close();

    for (auto pHost : mHostManager) {
        if (!pHost || !pHost->mainConsoleView()) {
            continue;
        }
        const auto hostName = pHost->getName();
        for (const QString& name : pHost->mainConsoleView()->dockWidgetNames()) {
            auto pDockWidget = pHost->mainConsoleView()->dockWidget(name);
            if (!pDockWidget || !pDockWidget->isFloating()) {
                continue;
            }
            const QString key = qsl("%1/%2").arg(hostName, name);
            if (geometries.contains(key)) {
                pDockWidget->restoreGeometry(geometries.value(key));
            }
        }
    }
}

// A floating dock saved on a bigger screen is fitted by restoreState() to the whole of this one, leaving its title
// bar above the top and its bottom under any taskbar, where the player cannot grab it
void mudlet::keepFloatingDocksOnScreen()
{
    // Guarded, as a resize can run a script that deletes a dock
    QList<QPointer<QDockWidget>> docks;
    for (QDockWidget* pDock : findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) {
        docks.append(pDock);
    }
    for (const auto& pDock : docks) {
        if (!pDock || !pDock->isFloating()) {
            continue;
        }
        const QRect geometry = pDock->geometry();
        const QScreen* pScreen = QGuiApplication::screenAt(geometry.center());
        if (!pScreen) {
            pScreen = pDock->screen();
        }
        if (!pScreen) {
            continue;
        }
        const QRect available = pScreen->availableGeometry();
        // The frame the window manager put on the dock, once it has been shown; until then the style's metric stands
        // in, as it does for QWidget::restoreGeometry(). Only the platform's own style sizes title bars like the window
        // manager does, and the appearances draw on Fusion
        const int frameAbove = geometry.top() - pDock->frameGeometry().top();
        const int titleBarHeight = qMax(frameAbove, pDock->style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, pDock));
        QRect fitted = geometry;
        fitted.setWidth(qMin(fitted.width(), available.width()));
        fitted.setHeight(qMin(fitted.height(), available.height() - titleBarHeight));
        fitted.moveRight(qMin(fitted.right(), available.right()));
        fitted.moveLeft(qMax(fitted.left(), available.left()));
        fitted.moveBottom(qMin(fitted.bottom(), available.bottom()));
        fitted.moveTop(qMax(fitted.top(), available.top() + titleBarHeight));
        if (fitted != geometry) {
            pDock->setGeometry(fitted);
        }
    }
}

void mudlet::showEvent(QShowEvent* event)
{
    mWindowMinimized = false;
    QMainWindow::showEvent(event);

    // Validate profiles on startup - check for orphaned profiles that might
    // have been left invisible due to improper detached window closure
    static bool startupValidationDone = false;

    if (!startupValidationDone) {
        startupValidationDone = true;

        // Use a timer to defer this check until after full initialization
        QTimer::singleShot(1s, this, [this]() {
            QStringList orphanedProfiles = getOrphanedProfiles();

            if (!orphanedProfiles.isEmpty()) {
                qWarning() << "Startup validation: Found orphaned profiles from previous session:" << orphanedProfiles;

                // Automatically reattach orphaned profiles without user prompt
#if defined(DEBUG_WINDOW_HANDLING)
                qDebug() << "Automatically reattaching" << orphanedProfiles.size() << "orphaned profiles:" << orphanedProfiles.join(", ");
#endif
                reattachOrphanedProfiles();
            }
        });
    }
}

void mudlet::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    // Qt lays out the docks before it delivers this
    runCallsAfterDockLayout();
}

void mudlet::hideEvent(QHideEvent* event)
{
    mWindowMinimized = true;
    QMainWindow::hideEvent(event);
}

bool mudlet::saveWindowLayoutForScript()
{
    // the flag is what makes the save on the way out a no-op, and a save asked
    // for from a script is no substitute for that one, so it goes back up only
    // if this call really saved
    const bool hadSavedLayout = mHasSavedLayout;
    mHasSavedLayout = false;
    const bool saved = saveWindowLayout();
    mHasSavedLayout = hadSavedLayout && saved;
    return saved;
}

bool mudlet::openProfile(const QString& profileName, bool connect)
{
    const bool loaded = loadProfile(profileName, connect);
    slot_connectionDialogueFinished(profileName, connect);
    enableToolbarButtons();
    return loaded;
}

bool mudlet::requestProfileClose(const QString& profileName)
{
    // A detached profile's tab is in its own window, not the main tab bar
    if (TDetachedWindow* pDetachedWindow = mDetachedWindows.value(profileName)) {
        pDetachedWindow->closeProfileByName(profileName);
        return true;
    }
    const int index = mpTabBar->tabIndex(profileName);
    if (index == -1) {
        return false;
    }
    emit mpTabBar->tabCloseRequested(index);
    return true;
}

int mudlet::profileTabIndex(const QString& profileName) const
{
    return mpTabBar->tabIndex(profileName);
}

bool mudlet::setActiveProfileTab(const QString& profileName)
{
    Host* pHost = mHostManager.getHost(profileName);
    // A focus-change handler asking for this same switch would otherwise raise its event again, without end
    if (pHost && pHost == mpProfileBeingActivated) {
        return true;
    }
    const QScopedValueRollback<QPointer<Host>> activating(mpProfileBeingActivated, pHost);

    // A detached profile's tab is in its own window, not the main tab bar
    if (TDetachedWindow* pDetachedWindow = mDetachedWindows.value(profileName)) {
        // show() leaves a minimised window minimised
        pDetachedWindow->setWindowState(pDetachedWindow->windowState() & ~Qt::WindowMinimized);
        pDetachedWindow->show();
        pDetachedWindow->raise();
        pDetachedWindow->activateWindow();
        pDetachedWindow->switchToProfile(profileName);
        // The main tab bar's change of tab is what does this for a profile in the main window
        activateProfile(pHost);
        // The profile left behind may have sent the window to another of its tabs from a focus handler before this one took over
        if (pHost && pHost == mpCurrentActiveHost) {
            pDetachedWindow->switchToProfile(profileName);
        }
        // Queued after activateProfile()'s own hand-off, which could give the keyboard to a user window left in the main window
        QTimer::singleShot(0ms, pDetachedWindow, [this, pDetachedWindow, pDetachedHost = QPointer<Host>(pHost)]() {
            // A focus-change handler may have moved on to another profile since
            if (!pDetachedHost || pDetachedHost != mpCurrentActiveHost) {
                return;
            }
            pDetachedWindow->raise();
            pDetachedWindow->activateWindow();
            if (TMainConsole* pConsole = pDetachedHost->mainConsoleView()) {
                pConsole->focusActiveCommandLine(pDetachedWindow);
            }
        });
        return true;
    }
    const int index = mpTabBar->tabIndex(profileName);
    // While a detached profile is active the main tab bar keeps its tab current, so selecting that tab again changes nothing
    if (index >= 0 && index == mpTabBar->currentIndex() && mpCurrentActiveHost && mpTabBar->tabIndex(mpCurrentActiveHost->getName()) < 0) {
        activateProfile(pHost);
        return true;
    }
    mpTabBar->setCurrentIndex(index);
    return true;
}

QObject* mudlet::openComposer(Host* pHost, const QString& title, const QString& text)
{
    auto* composer = new dlgComposer(pHost);
    composer->init(title, text);
    composer->raise();
    composer->show();
    return composer;
}

void mudlet::closeComposer(QObject* composer)
{
    if (auto* window = qobject_cast<QWidget*>(composer)) {
        window->close();
    }
}

QString mudlet::getOpenFileName(const QString& title, const QString& location)
{
    return QFileDialog::getOpenFileName(nullptr, title, location);
}

QString mudlet::getExistingDirectory(const QString& title, const QString& location)
{
    return QFileDialog::getExistingDirectory(nullptr, title, location);
}

namespace {
// open(), not exec(): the dialog answers through finished from the event loop rather than one of its own. Parented,
// so it goes with the main window rather than keep the application running on its own, and with its asker too.
void openFileDialog(QWidget* pParent, const QString& title, const QString& location, const QFileDialog::FileMode mode, QObject* context, std::function<void(const std::optional<QString>&)> done)
{
    auto* pDialog = new QFileDialog(pParent, title, location);
    pDialog->setAttribute(Qt::WA_DeleteOnClose);
    pDialog->setFileMode(mode);
    if (mode == QFileDialog::Directory) {
        pDialog->setOption(QFileDialog::ShowDirsOnly);
    }
    const auto answer = QObject::connect(pDialog, &QFileDialog::finished, context, [pDialog, done = std::move(done)](const int result) {
        done(result == QDialog::Accepted ? pDialog->selectedFiles().value(0) : QString());
    });
    // destroyed comes before the asker's connections go, so the close's finished would still reach it
    QObject::connect(context, &QObject::destroyed, pDialog, [pDialog, answer]() {
        QObject::disconnect(answer);
        pDialog->close();
    });
    pDialog->open();
}
} // namespace

void mudlet::getOpenFileNameAsync(const QString& title, const QString& location, QObject* context, std::function<void(const std::optional<QString>&)> done)
{
    openFileDialog(this, title, location, QFileDialog::ExistingFile, context, std::move(done));
}

void mudlet::getExistingDirectoryAsync(const QString& title, const QString& location, QObject* context, std::function<void(const std::optional<QString>&)> done)
{
    openFileDialog(this, title, location, QFileDialog::Directory, context, std::move(done));
}

void mudlet::clipboardTextAsync(QObject* context, std::function<void(const std::optional<QString>&)> done)
{
    QTimer::singleShot(0ms, context, [done = std::move(done)]() {
        done(QGuiApplication::clipboard()->text());
    });
}

QString mudlet::clipboardText()
{
    return QGuiApplication::clipboard()->text();
}

void mudlet::setClipboardText(const QString& text)
{
    QGuiApplication::clipboard()->setText(text);
}

std::optional<QSize> mudlet::getImageSize(const QString& imageLocation)
{
    return TLabelModel::imageSize(imageLocation);
}

Host* mudlet::getActiveHost()
{
    if (mpCurrentActiveHost && mpCurrentActiveHost->mainConsoleView()) {
        return mpCurrentActiveHost;
    }

    return nullptr;
}

void mudlet::setCompactInputLineChecked(Host* pHost, bool checked)
{
    if (mpCurrentActiveHost == pHost) {
        dactionInputLine->setChecked(checked);
    }
}

void mudlet::syncTimeStampAction()
{
    Host* pHost = getActiveHost();
    dactionToggleTimeStamp->setChecked(pHost && pHost->mainConsoleView()->showTimeStamps());
}

bool mudlet::showNotification(const QString& title, const QString& text, std::optional<int> msecs)
{
    mTrayIcon.show();
    if (msecs.has_value()) {
        mTrayIcon.showMessage(title, text, mTrayIcon.icon(), msecs.value());
    } else {
        mTrayIcon.showMessage(title, text, mTrayIcon.icon());
    }
    mTrayIcon.hide();
    return true;
}

// Received when the OS/DE/WM tells Mudlet to close (or we force the close
// ourselves or the user hits the close application menu option or action on
// the "Connect" buttion):
void mudlet::closeEvent(QCloseEvent* event)
{
    qDebug() << "mudlet::closeEvent(...) INFO - called!";

    if (mProfileLoadsInProgress > 0) {
        // A profile load pumps the event loop part-way through, and accepting
        // here would delete every Host underneath the load still using one of
        // them. Hold the close until it returns.
        mCloseRequestedDuringProfileLoad = true;
        event->ignore();
        return;
    }

    for (auto pHost : mHostManager) {
        // Its caller still uses the profile once the wait returns, and the
        // wait ends on its own, so ask again then
        if (pHost->waitingForProfileSave()) {
            event->ignore();
            QTimer::singleShot(50ms, this, [this]() {
                close();
            });
            return;
        }
    }

    for (auto pHost : mHostManager) {
        // A profile already in its save question would be asked again, and
        // closed under that question's loop; the tray's Quit stays usable then
        if (pHost->getLuaInterpreter()->pumpingEvents()) {
            qWarning().nospace().noquote() << "mudlet::closeEvent(...) WARNING - not closing, the profile \"" << pHost->getName() << "\" is still running a nested event loop.";
            event->ignore();
            return;
        }
    }

    if (modalDialogBlocksClose()) {
        qWarning() << "mudlet::closeEvent(...) WARNING - not closing while a modal dialog is open.";
        event->ignore();
        return;
    }

    bool mapOperationRunning = false;
    for (auto pHost : mHostManager) {
        if (pHost->mpMap->mapOperationInProgress()) {
            pHost->mpMap->requestMapOperationAbort();
            mapOperationRunning = true;
        }
    }
    // The operation's own event loop delivered this close, and its next turn
    // would delete the window with the profile the operation is still using
    if (mapOperationRunning) {
        event->ignore();
        QTimer::singleShot(50ms, this, [this]() {
            close();
        });
        return;
    }

    QStringList hostsToDestroy;
    bool abortClose = false;
    // Due to the way that Hosts are stored we cannot do a closeHost(hostName)
    // within the following loop as it fatally messes with what mHostManager
    // contains - this is STL iterator stuff!
    for (auto pHost : mHostManager) {
        if (pHost->requestClose()) {
            // If we get here then the user has agreed to close it and the
            // profile has been saved - if required - or both have happened
            // automatically - and the main console has been told to close:

            hostsToDestroy.append(pHost->getName());
            continue;
        }

        // This profile is not to be closed or the user has cancelled the close,
        // in either case the application close cannot proceed - so give up,
        // but we cannot just ignore() the event and return as there may be
        // previously closed profiles to clean up:
        abortClose = true;
        // Stop the iteration
        break;
    }

    // Snapshot detached windows before closeHost() mutates mDetachedWindows
    QSet<TDetachedWindow*> uniqueDetachedWindows;
    for (const auto& window : std::as_const(mDetachedWindows)) {
        if (window) {
            uniqueDetachedWindows.insert(window.data());
        }
    }

    // Clean up the profiles that are being closed
    for (auto const& hostName : hostsToDestroy) {
        closeHost(hostName);
    }

    // Now we bail out if the close is cancelled:
    if (abortClose) {
        event->ignore();
        return;
    }

    for (auto* window : uniqueDetachedWindows) {
        window->close();
    }

    mDetachedWindows.clear();

    // Since we are here the close is to be completed:
    writeSettings();

    goingDown();

    // Close connection dialog if it's open to prevent cleanup issues during shutdown
    if (mpConnectionDialog) {
        mpConnectionDialog->close();
        mpConnectionDialog = nullptr;
    }

    if (smpDebugArea) {
        smpDebugArea->setAttribute(Qt::WA_DeleteOnClose);
        smpDebugArea->close();
    }

    // hide main Mudlet window once we're sure the 'do you want to save the profile?' won't come up
    hide();

    const auto topLevels = QApplication::topLevelWidgets();
    for (QWidget* pTopLevel : topLevels) {
        if (pTopLevel->isVisible() && relinkIfOrphaned(pTopLevel)) {
            qWarning().nospace() << "mudlet::closeEvent(...) WARNING - " << pTopLevel << " had lost its transient parent, which would have kept Mudlet from quitting.";
        }
    }

    // pass the event on so dblsqd can perform an update
    // if automatic updates have been disabled
    event->accept();
}

void mudlet::endProfileLoad()
{
    if (--mProfileLoadsInProgress > 0 || !mCloseRequestedDuringProfileLoad) {
        return;
    }
    mCloseRequestedDuringProfileLoad = false;
    // Queued: the load's caller is still on the stack, holding a Host this
    // close deletes
    QTimer::singleShot(0ms, this, [this]() {
        close();
    });
}

void mudlet::forceClose()
{
    // The events delivered after each profile's notice may close a profile or load a new one
    // (a pending telnet URI), so walk snapshots until a pass meets no host unvisited
    QList<QPointer<Host>> visited;
    bool metNewHost = true;
    while (metNewHost) {
        metNewHost = false;
        QList<QPointer<Host>> hosts;
        for (const auto& pHost : mHostManager.hostList()) {
            if (!visited.contains(pHost.data())) {
                hosts.append(pHost.data());
            }
        }
        for (const auto& pHost : std::as_const(hosts)) {
            if (pHost) {
                visited.append(pHost);
                metNewHost = true;
                if (pHost->hasConsoleView()) {
                    pHost->forceClose();
                    // So that the notice forceClose() posted is shown before the profile closes
                    QCoreApplication::processEvents();
                }
            }
        }
    }

    // This will fire the closeEvent(...)
    close();
}

void mudlet::dragEnterEvent(QDragEnterEvent* event)
{
    const QMimeData* mimeData = event->mimeData();
    if (mimeData->hasFormat("application/x-mudlet-tab")) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void mudlet::dragMoveEvent(QDragMoveEvent* event)
{
    const QMimeData* mimeData = event->mimeData();
    if (mimeData->hasFormat("application/x-mudlet-tab")) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void mudlet::dropEvent(QDropEvent* event)
{
    const QMimeData* mimeData = event->mimeData();
    if (mimeData->hasFormat("application/x-mudlet-tab")) {
        const QString profileName = QString::fromUtf8(mimeData->data("application/x-mudlet-tab"));

        // Check if this profile is currently in a detached window
        if (mDetachedWindows.contains(profileName)) {
            TDetachedWindow* sourceWindow = mDetachedWindows.value(profileName);
            if (sourceWindow) {
                // Move profile from detached window back to main window
                moveProfileFromDetachedToMainWindow(profileName, sourceWindow);

                // Force tab bar repaint after drop operation
                mpTabBar->repaint();
                mpTabBar->update();
                QCoreApplication::processEvents();
            }
        }
        event->acceptProposedAction();
    }
}

// readSettings has been split into two because some settings will need to be
// known BEFORE (early) the GUI is constructed and some AFTERWARDS (late)
void mudlet::readEarlySettings(const QSettings& settings)
{
    // In the near future the user's locale preferences will need to be read
    // as soon as possible as well!

    // A number that is none of the three states would leave the settings' dropdown with no entry chosen
    const int showIconsInMenus = settings.value("showIconsInMenus", QVariant(Qt::PartiallyChecked)).toInt();
    mShowIconsOnMenuCheckedState = (showIconsInMenus == Qt::Unchecked || showIconsInMenus == Qt::Checked) ? static_cast<Qt::CheckState>(showIconsInMenus) : Qt::PartiallyChecked;

    // PTBs had a boolean setting, migrate it to one that can respect the system setting as well
    auto oldDarkTheme = settings.value(qsl("darkTheme"), QVariant(false)).toBool();

    auto appearance = settings.value(qsl("appearance"), QVariant(0)).toInt();
    if (appearance == 0) {
        mAppearance = settings.contains(qsl("darkTheme")) ? (oldDarkTheme ? enums::Appearance::dark : enums::Appearance::light) : enums::Appearance::systemSetting;
    } else {
        mAppearance = static_cast<enums::Appearance>(appearance);
    }

    MudletProxyStyle::setAltKeyNavigation(
            static_cast<enums::MenuBarAltKeyNavigation>(settings.value(qsl("menuBarAltKeyNavigation"), static_cast<int>(enums::MenuBarAltKeyNavigation::WhenScreenReaderRunning)).toInt()));

    const QString interfaceLanguage = MudletApp::interfaceLanguageSetting(settings);
    MudletApp::setInterfaceLanguage(interfaceLanguage);
    mUserLocale = QLocale(interfaceLanguage);
    if (mUserLocale == QLocale::c()) {
        qWarning().nospace().noquote() << "mudlet::readEarlySettings(...) WARNING - Unable to convert language code \"" << interfaceLanguage
                                       << "\" to a recognised locale, reverting to the POSIX 'C' one.";
        return;
    }

    // #if QT_VERSION < QT_VERSION_CHECK(6, 2, 0)
    //     qDebug().nospace().noquote() << "mudlet::readEarlySettings(...) INFO - Using language code \"" << interfaceLanguage << "\" to switch to \"" << QLocale::languageToString(mUserLocale.language()) << " (" << QLocale::countryToString(mUserLocale.country()) << ")\" locale.";
    // #else
    //     qDebug().nospace().noquote() << "mudlet::readEarlySettings(...) INFO - Using language code \"" << interfaceLanguage << "\" to switch to \"" << QLocale::languageToString(mUserLocale.language()) << " (" << QLocale::territoryToString(mUserLocale.territory()) << ")\" locale.";
    // #endif
}

void mudlet::readLateSettings(const QSettings& settings)
{
    const QPoint pos = settings.value(qsl("pos"), QPoint(0, 0)).toPoint();
    const QSize size = settings.value(qsl("size"), QSize(750, 550)).toSize();
    // A sensible default has already been set up according to whether we are on
    // a netbook or not before this gets called so only change if there is a
    // setting stored:
    if (settings.contains(qsl("mainiconsize"))) {
        setToolBarIconSize(settings.value(qsl("mainiconsize")).toInt());
    }
    setEditorTreeWidgetIconSize(settings.value("tefoldericonsize", QVariant(3)).toInt());
    mScrollbackTutorialsShown = qBound(0, settings.value("scrollbackTutorialsShown", QVariant(0)).toInt(), mScrollbackTutorialsMax);
    mCharacterModeWarningsShown = qBound(0, settings.value("characterModeWarningsShown", QVariant(0)).toInt(), mCharacterModeWarningsMax);
    mCompactInputLineTutorialsShown = qBound(0, settings.value("compactInputLineTutorialsShown", QVariant(0)).toInt(), mCompactInputLineTutorialsMax);
    // We have abandoned previous "showMenuBar" / "showToolBar" booleans
    // although we provide a backwards compatible value
    // of: (bool) showXXXXBar = (XXXXBarVisibilty != visibleNever) for, until,
    // it is suggested Mudlet 4.x:
    setMenuBarVisibility(static_cast<enums::controlsVisibilityFlag>(settings.value("menuBarVisibility", static_cast<int>(enums::visibleAlways)).toInt()));
    setToolBarVisibility(static_cast<enums::controlsVisibilityFlag>(settings.value("toolBarVisibility", static_cast<int>(enums::visibleNever)).toInt()));

    // Prevent a lockout where both menu bar and toolbar are hidden, leaving
    // the user with no way to access settings on startup
    if (mMenuBarVisibility == enums::visibleNever && mToolbarVisibility == enums::visibleNever) {
        qWarning() << "mudlet::readLateSettings() - both menu bar and toolbar were configured" << "to never show; correcting toolbar to visibleOnlyWithoutLoadedProfile"
                   << "to prevent lockout. Persisting correction now.";
        setToolBarVisibility(enums::visibleOnlyWithoutLoadedProfile);
        // Write only the corrected value — calling writeSettings() here would
        // persist all not-yet-read settings at their defaults, clobbering user data
        QSettings& correctionSettings = *MudletApp::getQSettings();
        correctionSettings.setValue("toolBarVisibility", static_cast<int>(mToolbarVisibility));
        correctionSettings.sync();
        if (correctionSettings.status() != QSettings::NoError) {
            qWarning() << "mudlet::readLateSettings() - failed to persist toolbar lockout correction to disk." << "QSettings status:" << correctionSettings.status()
                       << "File:" << correctionSettings.fileName();
        }
    }

    mEditorTextOptions = static_cast<QTextOption::Flags>(settings.value("editorTextOptions", QVariant(0)).toInt());

    mHostManager.readSettings(settings);
    mInvertMapZoom = settings.value("invertMapZoom", QVariant(false)).toBool(); // Default to false for modern (non-inverted) behavior
    // The toolbar was inked before the settings were read. A key of its own rather than "colouredIcons", which builds
    // with the experiment wrote as false for everyone who never ticked it.
    if (const bool coloured = !settings.value(qsl("greyscaleIcons"), false).toBool(); coloured != mColouredIcons) {
        mColouredIcons = coloured;
        restyleToolBarIcons();
    }
    mShowTabConnectionIndicators = settings.value("showTabConnectionIndicators", QVariant(false)).toBool();


    // While maximized pos and size are what the window covers, not where it returns to. Otherwise they are
    // preferred: an older Mudlet sharing this file updates them and leaves mainWindowGeometry stale.
    const bool savedEnlarged = settings.value(qsl("maximized"), false).toBool() || settings.value(qsl("fullScreen"), false).toBool();
    if (!savedEnlarged || !restoreGeometry(settings.value(qsl("mainWindowGeometry")).toByteArray())) {
        resize(size);
        move(pos);
    }

    // Need to remove the Qt::WindowMaximized, Qt::WindowFullScreen AND
    // Qt::WindowActive from the state and then apply the result of combining
    // the stored state - if we are full-screen then the maximised does not have
    // any effect until we leave that:
    auto state = windowState() & ~(Qt::WindowMaximized | Qt::WindowFullScreen | Qt::WindowActive);
    state |= (settings.value(qsl("fullScreen"), false).toBool() ? Qt::WindowFullScreen : Qt::WindowNoState)
             | (settings.value(qsl("maximized"), false).toBool() ? Qt::WindowMaximized : Qt::WindowNoState);
    setWindowState(state);

    mCopyAsImageTimeout = settings.value(qsl("copyAsImageTimeout"), mCopyAsImageTimeout).toInt();

    mMinLengthForSpellCheck = settings.value("minLengthForSpellCheck", 3).toInt();
    mDrawUpperLowerLevels = settings.value("drawUpperLowerLevels", QVariant(true)).toBool();
    // Make a local version of the value so that we can update the real one
    // by calling the slot method that does that and ALSO carry out the
    // other things needed for it:
    bool multiView = false;
    // The naming of this is a little mis-leading - it actually means: is the
    // multiview mode going to be used if more than one profile is loaded, i.e.
    // is this knob "checked", the "enabling" of the knob is down to the number
    // of profiles in use!
    if (settings.contains(qsl("enableMultiViewMode"))) {
        // We have a setting stored for this
        multiView = settings.value(qsl("enableMultiViewMode"), QVariant(false)).toBool();
    }
    slot_multiView(multiView);

#ifdef INCLUDE_MCPSERVER
    const int savedMcpPort = settings.value(qsl("mcpServerPort"), QVariant(mMCPServerPort)).toInt();
    if (savedMcpPort > 0 && savedMcpPort <= std::numeric_limits<quint16>::max()) {
        mMCPServerPort = static_cast<quint16>(savedMcpPort);
    } else {
        qWarning() << "mudlet::readLateSettings(...) WARNING - ignoring unusable saved MCP port" << savedMcpPort << "- keeping" << mMCPServerPort;
    }
    if (settings.value(qsl("mcpServerEnabled"), QVariant(false)).toBool()) {
        QString mcpError;
        if (!setMCPEnabled(true, mMCPServerPort, mcpError)) {
            // No console exists yet to tell the user on, and refusing to start Mudlet over
            // this would be worse than starting without the server. The preferences dialog
            // shows the state, and a retry from there does report the reason.
            qWarning() << "mudlet::readLateSettings(...) WARNING - the MCP server could not start:" << mcpError;
        }
    } else {
        // A crash can leave last session's discovery file behind, pointing the bridge
        // at a port something else may hold by now - but another running Mudlet may be
        // serving on it right now, so only a file nobody answers for goes.
        TMCPBridge::removeDiscoveryFileIfStale(MudletApp::getMudletPath(enums::mainPath));
    }
    TMCPBridge::refreshClaudeDesktopEntry();
    TMCPBridge::refreshCodexEntry();
#endif
    if (settings.contains(qsl("debugConsole/categories"))) {
        // Only categories Mudlet still knows about, so that a category retired
        // in a later version cannot leave a stale bit set:
        const auto stored = TDebug::Categories::fromInt(settings.value(qsl("debugConsole/categories")).toInt());
        TDebug::setEnabledCategories(stored & TDebug::csmAllCategories);
    }
    // The text filter is deliberately NOT restored: last month's search string would just make the
    // console look broken today.
}

void mudlet::setDrawUpperLowerLevels(const bool draw)
{
    mDrawUpperLowerLevels = draw;
    // Every profile's maps, as the setting is the application's
    for (auto pHost : mHostManager) {
        if (pHost && pHost->mpMap) {
            pHost->mpMap->requestMapRepaint();
        }
    }
}

void mudlet::setToolBarIconSize(const int s)
{
    if (mToolbarIconSize == s || s <= 0) {
        return;
    }

    mToolbarIconSize = s;
    mpMainToolBar->setIconSize(QSize(s * 8, s * 8));
    if (mpButtonAbout) {
        mpButtonAbout->setIconSize(mpMainToolBar->iconSize());
    }
    if (mToolbarIconSize > 2) {
        mpMainToolBar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        mpButtonConnect->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        mpButtonDiscord->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        mpButtonMute->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        if (!mpButtonAbout.isNull()) {
            mpButtonAbout->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        }
        mpButtonPackageManagers->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    } else {
        mpMainToolBar->setToolButtonStyle(Qt::ToolButtonIconOnly);
        mpButtonConnect->setToolButtonStyle(Qt::ToolButtonIconOnly);
        mpButtonDiscord->setToolButtonStyle(Qt::ToolButtonIconOnly);
        mpButtonMute->setToolButtonStyle(Qt::ToolButtonIconOnly);
        if (!mpButtonAbout.isNull()) {
            mpButtonAbout->setToolButtonStyle(Qt::ToolButtonIconOnly);
        }
        mpButtonPackageManagers->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }

    if (mpToolBarReplay) {
        mpToolBarReplay->setIconSize(mpMainToolBar->iconSize());
        mpToolBarReplay->setToolButtonStyle(mpMainToolBar->toolButtonStyle());
        fitReplayPauseButton();
    }
    // The signal first: a detached window sets its own toolbar's size from it,
    // and the buttons below are sized from the toolbar of whichever window each
    // command is in. Applying them first reads the size that window is about to
    // stop using, so every detached button trails one change behind.
    emit signal_setToolBarIconSize(s);
    applyToolBarStyleToAddonCommands();
    fitMainToolBar();
}

// popupMode="1" is QToolButton::MenuButtonPopup
static QString splitToolBarButtonRules(const QString& barSelector, const uiDesign::ThemeTokens& tokens)
{
    const QString splitSelector = barSelector + qsl(" QToolButton[popupMode=\"1\"]");
    return splitSelector + qsl(" { padding-right: %1px; }").arg(QString::number(uiDesign::scmToolBarButtonPaddingHorizontal + uiDesign::scmInputDropDownWidth))
           + uiDesign::splitButtonMenuHalfStyleSheet(splitSelector, uiDesign::scmToolBarButtonRadius, tokens);
}

// Held to the text floor rather than the quiet one, since the word under the glyph carries it too
static QColor aboutUpdateInk(const uiDesign::ThemeTokens& tokens)
{
    return uiDesign::readableOn(tokens.page, uiDesign::stateColor(uiDesign::scmStateHue_update, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
}

static QIcon aboutUpdateIcon(const uiDesign::ThemeTokens& tokens)
{
    return QIcon(uiDesign::tintedGlyph(uiDesign::glyphPixmap(qsl(":/icons/toolbar-about-update.svg")), aboutUpdateInk(tokens)));
}

// Colour only: QToolBar scales the 128px glyphs itself, so an icon size change need not call this
void mudlet::restyleToolBarIcons()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    uiDesign::restyleToolBarGlyphs(mToolBarGlyphs, tokens, mColouredIcons);
    // Before the menus' glyphs, which are inked for the palette and style the bar's sheet gives its menus
    restyleMenuBar();
    // A native bar ignores every sheet
    uiDesign::MenuDrawnBy menusDrawnBy = uiDesign::MenuDrawnBy::BaseStyle;
    if (menuBar()->isNativeMenuBar()) {
        menusDrawnBy = uiDesign::MenuDrawnBy::NativeMenuBar;
    } else if (sheetStylesMenus(qApp->styleSheet() + mMainToolBarProfileStyleSheet)) {
        menusDrawnBy = uiDesign::MenuDrawnBy::ScriptSheet;
    }
    uiDesign::restyleMenuGlyphs(mMenuGlyphs, tokens, mColouredIcons, menusDrawnBy);
    // Outside mToolBarGlyphs: its own green stays whether or not the bar is coloured
    if (mpButtonAbout) {
        mpButtonAbout->setIcon(aboutUpdateIcon(tokens));
    }
    uiDesign::ToolBarOverflow::restyle(mpMainToolBar, tokens);
    uiDesign::ToolBarOverflow::restyle(mpToolBarReplay, tokens);
    restyleMainToolBar();
}

// A script's sheet naming these styles the bars as before the design, whose rules set on a bar itself would outrank an
// application sheet whatever its selectors, and a profile sheet's plain type selectors
bool mudlet::sheetStylesToolBars(const QString& sheet)
{
    return sheet.contains(qsl("QToolBar")) || sheet.contains(qsl("QToolButton"));
}

// Not QMenuBar alone, which styles only the bar and leaves its menus to the base style
bool mudlet::sheetStylesMenus(const QString& sheet)
{
    static const QRegularExpression menuSelector(qsl("\\bQMenu\\b"));
    return sheet.contains(menuSelector);
}

// The profile's Lua sheet is the menu bar's own. A mark joins it only while a script's sheet styles the menus, as an icon
// rule alone moves a base-style menu's glyphs; just the outline where the script styles every icon, none for a state of one
void mudlet::restyleMenuBar()
{
    const QString scriptSheets = qApp->styleSheet() + mMainToolBarProfileStyleSheet;
    // Within one selector, so an object name or a property between the two is still the script's icon rule
    static const QRegularExpression menuIconSelector(qsl("\\bQMenu\\b[^,{}]*::icon"), QRegularExpression::CaseInsensitiveOption);
    // Qt gives a switched-on entry both :checked and :on, and a switched-off one :unchecked and :off
    static const QRegularExpression menuIconStateSelector(qsl("\\bQMenu\\b[^,{}]*::icon[^,{}]*:!?(checked|unchecked|on|off)\\b"), QRegularExpression::CaseInsensitiveOption);
    enum class SwitchedOnMark { None, WashAndOutline, Outline };
    SwitchedOnMark mark = SwitchedOnMark::None;
    if (sheetStylesMenus(scriptSheets) && !scriptSheets.contains(menuIconStateSelector)) {
        mark = scriptSheets.contains(menuIconSelector) ? SwitchedOnMark::Outline : SwitchedOnMark::WashAndOutline;
    }
    const auto useFills = [this, mark](const QColor& rowFill, const QColor& chosenRowFill) {
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        QString sheet = mMainToolBarProfileStyleSheet;
        if (mark == SwitchedOnMark::WashAndOutline) {
            sheet.prepend(uiDesign::menuIconWashStyleSheet(tokens, rowFill, chosenRowFill));
        } else if (mark == SwitchedOnMark::Outline) {
            sheet.prepend(uiDesign::menuIconOutlineStyleSheet(tokens, rowFill, chosenRowFill));
        }
        if (menuBar()->styleSheet() != sheet) {
            menuBar()->setStyleSheet(sheet);
        }
    };
    useFills(mMenuRowFill, mMenuChosenRowFill);
    if (mark == SwitchedOnMark::None) {
        return;
    }
    // Probed after the bar's sheet is set, as that is what carries a profile's sheet to the menus
    const QColor rowFill = uiDesign::menuRowFill(menuEditor, false);
    const QColor chosenRowFill = uiDesign::menuRowFill(menuEditor, true);
    if (rowFill != mMenuRowFill || chosenRowFill != mMenuChosenRowFill) {
        mMenuRowFill = rowFill;
        mMenuChosenRowFill = chosenRowFill;
        useFills(rowFill, chosenRowFill);
    }
}

QString mudlet::toolBarShellStyleSheet(const QString& barSelector)
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();

    return uiDesign::toolBarStyleSheet(barSelector, uiDesign::ToolBarSeam::Bottom, tokens)
           // By popup mode, not name: a detached window builds copies and an addon command can be one
           + splitToolBarButtonRules(barSelector, tokens);
}

// The profile's Lua sheet belongs to this same widget, so it goes after the design's rules, or alone when it names the
// bar's classes
void mudlet::restyleMainToolBar()
{
    if (!mpMainToolBar) {
        return;
    }

    // Under the pointer too, where the bar's own rule would turn the word accent beside a green glyph. The arrow Qt
    // adds for a menu is drawn over the word, so it goes
    const QString aboutUpdateButton = qsl("QToolBar#mpMainToolBar QToolButton#aboutUpdateButton");
    const QString aboutUpdateRules = qsl("%1, %1:hover { color: %2; } %1::menu-indicator { image: none; }").arg(aboutUpdateButton, aboutUpdateInk(uiDesign::themeTokens()).name());
    const QString mainSheet = sheetStylesToolBars(qApp->styleSheet() + mMainToolBarProfileStyleSheet)
                                      ? mMainToolBarProfileStyleSheet
                                      : toolBarShellStyleSheet(qsl("QToolBar#mpMainToolBar")) + aboutUpdateRules + mMainToolBarProfileStyleSheet;
    // setStyleSheet() re-polishes the whole bar, and this runs on every palette change and profile switch
    if (mpMainToolBar->styleSheet() != mainSheet) {
        mpMainToolBar->setStyleSheet(mainSheet);
    }

    if (mpToolBarReplay) {
        const QString replaySheet = sheetStylesToolBars(qApp->styleSheet()) ? QString() : toolBarShellStyleSheet(qsl("QToolBar#mpToolBarReplay"));
        if (mpToolBarReplay->styleSheet() != replaySheet) {
            mpToolBarReplay->setStyleSheet(replaySheet);
        }
    }

    fitMainToolBar();
    restyleEmptyMainWindow();
}

void mudlet::queueFitMainToolBar()
{
    if (mFitMainToolBarQueued) {
        return;
    }
    mFitMainToolBarQueued = true;
    QTimer::singleShot(0, this, [this]() {
        mFitMainToolBarQueued = false;
        fitMainToolBar();
    });
}

void mudlet::fitMainToolBar(const int overrideWidth)
{
    if (!mpMainToolBar || mFittingMainToolBar) {
        return;
    }
    const QScopedValueRollback<bool> guard(mFittingMainToolBar, true);

    QList<QToolButton*> buttons;
    int otherWidgetsWidth = 0;
    int separatorWidth = 0;
    int visibleItemCount = 0;
    for (QAction* pAction : mpMainToolBar->actions()) {
        if (!pAction || !pAction->isVisible()) {
            continue;
        }
        QWidget* pWidget = mpMainToolBar->widgetForAction(pAction);
        if (!pWidget) {
            continue;
        }
        if (pWidget->objectName() == qsl("devFeedbackToolBarSpacer")) {
            continue;
        }
        ++visibleItemCount;
        if (pAction->isSeparator()) {
            separatorWidth += qMax(5, pWidget->sizeHint().width());
            continue;
        }
        if (auto* pBtn = qobject_cast<QToolButton*>(pWidget)) {
            if (pBtn->objectName() != qsl("qt_toolbar_ext_button")) {
                buttons.append(pBtn);
            }
            continue;
        }
        otherWidgetsWidth += qMax(0, pWidget->sizeHint().width());
    }

    const bool scriptOwnsBar = sheetStylesToolBars(qApp->styleSheet() + mMainToolBarProfileStyleSheet);
    const bool compactActive = !scriptOwnsBar && mpMainToolBar->orientation() == Qt::Horizontal && mpMainToolBar->toolButtonStyle() != Qt::ToolButtonIconOnly;
    bool changed = false;

    if (!compactActive) {
        for (QToolButton* pBtn : buttons) {
            if (pBtn->maximumWidth() != QWIDGETSIZE_MAX) {
                pBtn->setMaximumWidth(QWIDGETSIZE_MAX);
                changed = true;
            }
            if (mMainToolBarFittedPointSize > 0.0 || pBtn->testAttribute(Qt::WA_SetFont)) {
                pBtn->setFont(QFont());
                changed = true;
            }
        }
        mMainToolBarFittedPointSize = 0.0;
        if (changed) {
            if (QLayout* pLayout = mpMainToolBar->layout()) {
                pLayout->invalidate();
            }
            mpMainToolBar->updateGeometry();
        }
        return;
    }

    // QToolButton::sizeHint() pads every label with two full space characters (2 * horizontalAdvance(' ')),
    // and QStyleSheetStyle computes styled button widths directly from that without calling baseStyle().
    // Measure true label/icon widths and bound each button's maximumWidth so buttons stay crisp and fit
    // without triggering the overflow menu at normal desktop widths.
    const QFont baseFont = QApplication::font("QToolButton");
    qreal basePt = baseFont.pointSizeF();
    if (basePt <= 0.0) {
        basePt = QFontInfo(baseFont).pointSizeF();
    }
    const int padH = uiDesign::scmToolBarButtonPaddingHorizontal;
    const QMargins margins = mpMainToolBar->contentsMargins();
    const int spacing = mpMainToolBar->layout() ? qMax(0, mpMainToolBar->layout()->spacing()) : 0;
    const int barChrome = margins.left() + margins.right() + 4 + (visibleItemCount > 1 ? spacing * (visibleItemCount - 1) : 0);

    const auto buttonWidthFor = [padH](const QToolButton* pBtn, const QFontMetrics& fm, const int air) -> int {
        const int iconW = pBtn->icon().isNull() ? 0 : pBtn->iconSize().width();
        const int textW = fm.size(Qt::TextShowMnemonic, pBtn->text()).width();
        const int contentW = qMax(textW, iconW);
        const int splitW = (pBtn->popupMode() == QToolButton::MenuButtonPopup) ? uiDesign::scmInputDropDownWidth : 0;
        // 2px horizontal border (1px each side) + 2*padH + air so text never clips against borders or split seam
        return contentW + 2 * padH + 2 + air + splitW;
    };

    const auto totalWidthFor = [&](const QFont& font, const int air) -> int {
        const QFontMetrics fm(font);
        int sum = barChrome + separatorWidth + otherWidgetsWidth;
        for (const QToolButton* pBtn : buttons) {
            sum += buttonWidthFor(pBtn, fm, air);
        }
        return sum;
    };

    const int availW = overrideWidth > 0 ? overrideWidth : mpMainToolBar->width();
    QFont chosenFont = baseFont;
    const int defaultAir = (mMainToolBarDensity == MainToolBarDensity::Standard) ? 10 : 4;
    int chosenAir = defaultAir;
    bool isScaled = false;
    qreal chosenPt = basePt;

    if (availW > 0 && basePt > 0.0 && totalWidthFor(baseFont, chosenAir) > availW) {
        // Step down gently in 0.5pt increments down to a readable floor so all buttons (and a docked
        // DevFeedbackPill) fit without overflow; if even the readable floor cannot fit (e.g. a very
        // narrow split window), keep the base font and let ToolBarOverflow fold cleanly.
        const qreal minPt = qMax(7.5, qMin(basePt, 8.0));
        bool fitted = false;
        for (qreal pt = basePt; pt >= minPt - 0.01; pt -= 0.5) {
            QFont candidate = baseFont;
            candidate.setPointSizeF(pt);
            const int air = (pt < basePt) ? 2 : defaultAir;
            if (totalWidthFor(candidate, air) <= availW) {
                chosenFont = candidate;
                chosenAir = air;
                chosenPt = pt;
                isScaled = (pt < basePt - 0.01);
                fitted = true;
                break;
            }
        }
        if (!fitted && totalWidthFor(baseFont, 2) <= availW) {
            chosenAir = 2;
        }
    }

    const QFontMetrics chosenFm(chosenFont);
    for (QToolButton* pBtn : buttons) {
        if (isScaled) {
            if (!pBtn->testAttribute(Qt::WA_SetFont) || std::abs(pBtn->font().pointSizeF() - chosenPt) > 0.05) {
                pBtn->setFont(chosenFont);
                changed = true;
            }
        } else if (mMainToolBarFittedPointSize > 0.0 || pBtn->testAttribute(Qt::WA_SetFont)) {
            pBtn->setFont(QFont());
            changed = true;
        }
        const int targetW = buttonWidthFor(pBtn, chosenFm, chosenAir);
        if (pBtn->maximumWidth() != targetW) {
            pBtn->setMaximumWidth(targetW);
            changed = true;
        }
    }

    mMainToolBarFittedPointSize = isScaled ? chosenPt : 0.0;
    if (changed) {
        if (QLayout* pLayout = mpMainToolBar->layout()) {
            pLayout->invalidate();
        }
        mpMainToolBar->updateGeometry();
    }
}

void mudlet::setMainToolBarDensity(const MainToolBarDensity density)
{
    mMainToolBarDensity = density;
    if (auto* pSettings = MudletApp::getQSettings()) {
        pSettings->setValue(qsl("mainToolBarDensity"), static_cast<int>(density));
    }
    if (density == MainToolBarDensity::IconOnly) {
        if (mToolbarIconSize > 2) {
            setToolBarIconSize(2);
        }
    } else if (mToolbarIconSize <= 2) {
        setToolBarIconSize(3);
    }
    fitMainToolBar();
}

void mudlet::setMainToolBarButtonHidden(const QString& objectName, const bool hidden)
{
    if (objectName.isEmpty() || objectName == qsl("connect")) {
        return;
    }
    if (hidden) {
        mHiddenMainToolBarButtons.insert(objectName);
    } else {
        mHiddenMainToolBarButtons.remove(objectName);
    }
    if (auto* pSettings = MudletApp::getQSettings()) {
        QStringList list(mHiddenMainToolBarButtons.cbegin(), mHiddenMainToolBarButtons.cend());
        list.sort();
        pSettings->setValue(qsl("mainToolBarHiddenButtons"), list);
    }
    applyMainToolBarCustomization();
}

QStringList mudlet::mainToolBarHiddenButtons() const
{
    QStringList list(mHiddenMainToolBarButtons.cbegin(), mHiddenMainToolBarButtons.cend());
    list.sort();
    return list;
}

void mudlet::resetMainToolBarButtons()
{
    mHiddenMainToolBarButtons.clear();
    if (auto* pSettings = MudletApp::getQSettings()) {
        pSettings->remove(qsl("mainToolBarHiddenButtons"));
    }
    applyMainToolBarCustomization();
}

void mudlet::applyMainToolBarCustomization()
{
    if (!mpMainToolBar) {
        return;
    }
    for (QAction* pAction : mpMainToolBar->actions()) {
        if (!pAction || pAction->isSeparator()) {
            continue;
        }
        QWidget* pWidget = mpMainToolBar->widgetForAction(pAction);
        if (!pWidget) {
            continue;
        }
        const QString name = !pWidget->objectName().isEmpty() ? pWidget->objectName() : pAction->objectName();
        if (name.isEmpty() || name == qsl("connect") || name == qsl("mudlet_discord") || name == qsl("devFeedbackToolBarSpacer") || name == qsl("devFeedbackToolBarHost")) {
            continue;
        }
        pAction->setVisible(!mHiddenMainToolBarButtons.contains(name));
    }
    fitMainToolBar();
}

void mudlet::slot_showMainToolBarContextMenu(const QPoint& pos)
{
    if (!mpMainToolBar) {
        return;
    }
    QMenu menu(this);
    menu.setObjectName(qsl("mainToolBarCustomizeMenu"));
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    menu.setStyleSheet(uiDesign::menuStyleSheet(tokens));
    uiDesign::letPopupsTakeTheFieldsCorner(&menu);

    //: Submenu in the main toolbar right-click menu choosing Compact, Standard, or Icon-only toolbar density
    QMenu* pDensityMenu = menu.addMenu(tr("Toolbar density"));
    pDensityMenu->setStyleSheet(uiDesign::menuStyleSheet(tokens));
    uiDesign::letPopupsTakeTheFieldsCorner(pDensityMenu);
    auto* pDensityGroup = new QActionGroup(pDensityMenu);
    pDensityGroup->setExclusive(true);

    const auto addDensityOpt = [&](const QString& label, const MainToolBarDensity preset) {
        QAction* pAct = pDensityMenu->addAction(label);
        pAct->setCheckable(true);
        const bool isCurrent = (preset == MainToolBarDensity::IconOnly) ? (mToolbarIconSize <= 2) : (mToolbarIconSize > 2 && mMainToolBarDensity == preset);
        pAct->setChecked(isCurrent);
        pDensityGroup->addAction(pAct);
        connect(pAct, &QAction::triggered, this, [this, preset]() {
            setMainToolBarDensity(preset);
        });
    };
    //: Main toolbar density preset option for compact text-under-icon buttons
    addDensityOpt(tr("Compact"), MainToolBarDensity::Compact);
    //: Main toolbar density preset option for standard text-under-icon buttons
    addDensityOpt(tr("Standard"), MainToolBarDensity::Standard);
    //: Main toolbar density preset option showing icons only without text labels
    addDensityOpt(tr("Icon-only"), MainToolBarDensity::IconOnly);

    //: Submenu in the main toolbar right-click menu to show or hide individual buttons
    QMenu* pButtonsMenu = menu.addMenu(tr("Show / hide buttons"));
    pButtonsMenu->setStyleSheet(uiDesign::menuStyleSheet(tokens));
    uiDesign::letPopupsTakeTheFieldsCorner(pButtonsMenu);
    for (QAction* pAction : mpMainToolBar->actions()) {
        if (!pAction || pAction->isSeparator()) {
            continue;
        }
        QWidget* pWidget = mpMainToolBar->widgetForAction(pAction);
        auto* pBtn = qobject_cast<QToolButton*>(pWidget);
        if (!pBtn) {
            continue;
        }
        const QString objName = !pBtn->objectName().isEmpty() ? pBtn->objectName() : pAction->objectName();
        if (objName.isEmpty() || objName == qsl("connect") || objName == qsl("mudlet_discord") || objName == qsl("qt_toolbar_ext_button")) {
            continue;
        }
        const QString label = !pBtn->text().isEmpty() ? pBtn->text() : pAction->text();
        if (label.isEmpty()) {
            continue;
        }
        QAction* pToggle = pButtonsMenu->addAction(label);
        pToggle->setCheckable(true);
        pToggle->setChecked(!mHiddenMainToolBarButtons.contains(objName));
        connect(pToggle, &QAction::toggled, this, [this, objName](const bool shown) {
            setMainToolBarButtonHidden(objName, !shown);
        });
    }
    if (!mHiddenMainToolBarButtons.isEmpty()) {
        pButtonsMenu->addSeparator();
        //: Menu action to restore all hidden main toolbar buttons
        pButtonsMenu->addAction(tr("Show all buttons"), this, &mudlet::resetMainToolBarButtons);
    }

    menu.addSeparator();
    //: Menu action in the main toolbar right-click menu opening the Ctrl+K fuzzy Command Palette
    menu.addAction(tr("Command Palette (Ctrl+K)"), this, &mudlet::showCommandPalette);

    if (canHideToolBar()) {
        //: Menu action in the main toolbar right-click menu to hide the main toolbar
        menu.addAction(tr("Hide Main Toolbar"), this, [this]() {
            setToolBarVisibility(enums::visibleNever);
        });
    }

    menu.exec(mpMainToolBar->mapToGlobal(pos));
}

void mudlet::showCommandPalette()
{
    if (!mpCommandPalette) {
        mpCommandPalette = new TCommandPalette(this, this);
    }
    mpCommandPalette->openPalette();
}

TCommandPalette* mudlet::commandPalette() const
{
    return mpCommandPalette.data();
}

void mudlet::buildEmptyMainWindowState()
{
    if (!mpWidget_profileContainer || !mpHBoxLayout_profileContainer || mpEmptyMainWindowState) {
        return;
    }

    auto* pScrollArea = new QScrollArea(mpWidget_profileContainer);
    pScrollArea->setObjectName(qsl("mainWindowEmptyState"));
    pScrollArea->setFrameShape(QFrame::NoFrame);
    pScrollArea->setWidgetResizable(true);
    pScrollArea->setMinimumSize(0, 0);
    pScrollArea->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    mpEmptyMainWindowState = pScrollArea;

    auto* pContent = new QWidget(pScrollArea);
    pContent->setObjectName(qsl("mainWindowEmptyStateContent"));
    pContent->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    auto* pOuterLayout = new QVBoxLayout(pContent);
    pOuterLayout->setContentsMargins(24, 24, 24, 24);
    pOuterLayout->addStretch(1);

    auto* pCenterRow = new QHBoxLayout();
    pCenterRow->setContentsMargins(0, 0, 0, 0);
    pCenterRow->addStretch(1);

    auto* pCard = new QFrame(pContent);
    pCard->setObjectName(qsl("mainWindowEmptyCard"));
    pCard->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    pCard->setMaximumWidth(580);

    auto* pCardLayout = new QVBoxLayout(pCard);
    pCardLayout->setContentsMargins(28, 26, 28, 24);
    pCardLayout->setSpacing(12);

    mpEmptyStateEmblem = new QLabel(pCard);
    mpEmptyStateEmblem->setObjectName(qsl("mainWindowEmptyEmblem"));
    mpEmptyStateEmblem->setFixedSize(64, 64);
    mpEmptyStateEmblem->setAlignment(Qt::AlignCenter);
    pCardLayout->addWidget(mpEmptyStateEmblem, 0, Qt::AlignHCenter);

    //: Heading displayed in the empty main window before any game profile is open
    auto* pTitle = new QLabel(tr("Welcome to Mudlet"), pCard);
    pTitle->setObjectName(qsl("mainWindowEmptyTitle"));
    pTitle->setAlignment(Qt::AlignCenter);
    pTitle->setWordWrap(true);
    pCardLayout->addWidget(pTitle);

    //: Subtitle displayed in the empty main window explaining how to open a saved profile or quick-connect
    auto* pSubtitle = new QLabel(tr("Choose a saved world or explore Featured Games in Profile Manager, or jump straight in with Quick Connect."), pCard);
    pSubtitle->setObjectName(qsl("mainWindowEmptySubtitle"));
    pSubtitle->setAlignment(Qt::AlignCenter);
    pSubtitle->setWordWrap(true);
    pCardLayout->addWidget(pSubtitle);

    auto* pActionRow = new QHBoxLayout();
    pActionRow->setContentsMargins(0, 6, 0, 4);
    pActionRow->setSpacing(10);
    pActionRow->addStretch(1);

    //: Primary button in the empty main window to open the Profile Manager dialog
    mpEmptyOpenProfilesBtn = new QPushButton(tr("Open Profile Manager"), pCard);
    mpEmptyOpenProfilesBtn->setObjectName(qsl("mainEmptyOpenProfilesBtn"));
    mpEmptyOpenProfilesBtn->setProperty(uiDesign::scmProp_primaryButton, true);
    mpEmptyOpenProfilesBtn->setAutoDefault(false);
    connect(mpEmptyOpenProfilesBtn, &QPushButton::clicked, this, &mudlet::slot_showConnectionDialog);
    pActionRow->addWidget(mpEmptyOpenProfilesBtn);

    //: Secondary button in the empty main window to open Profile Manager focused directly on Quick Connect
    mpEmptyQuickConnectBtn = new QPushButton(tr("Quick Connect"), pCard);
    mpEmptyQuickConnectBtn->setObjectName(qsl("mainEmptyQuickConnectBtn"));
    mpEmptyQuickConnectBtn->setAutoDefault(false);
    connect(mpEmptyQuickConnectBtn, &QPushButton::clicked, this, &mudlet::openQuickConnectFromEmptyState);
    pActionRow->addWidget(mpEmptyQuickConnectBtn);

    pActionRow->addStretch(1);
    pCardLayout->addLayout(pActionRow);

    // "Continue playing" recent profiles strip (populated dynamically from saved profiles on disk)
    mpEmptyRecentsSection = new QWidget(pCard);
    mpEmptyRecentsSection->setObjectName(qsl("mainEmptyRecentsSection"));
    auto* pRecentsLayout = new QVBoxLayout(mpEmptyRecentsSection);
    pRecentsLayout->setContentsMargins(0, 4, 0, 2);
    pRecentsLayout->setSpacing(6);
    //: Small section heading on the empty main window above one-click buttons for recently played profiles
    auto* pRecentsHeading = new QLabel(tr("Continue playing"), mpEmptyRecentsSection);
    pRecentsHeading->setObjectName(qsl("mainEmptyRecentsHeading"));
    pRecentsHeading->setAlignment(Qt::AlignCenter);
    pRecentsLayout->addWidget(pRecentsHeading);
    mpEmptyRecentsRow = new QHBoxLayout();
    mpEmptyRecentsRow->setContentsMargins(0, 0, 0, 0);
    mpEmptyRecentsRow->setSpacing(8);
    pRecentsLayout->addLayout(mpEmptyRecentsRow);
    mpEmptyRecentsSection->hide();
    pCardLayout->addWidget(mpEmptyRecentsSection);

    auto* pDivider = new QFrame(pCard);
    pDivider->setObjectName(qsl("mainWindowEmptyDivider"));
    pDivider->setFixedHeight(1);
    pCardLayout->addWidget(pDivider);

    mpEmptyStateHints = new QLabel(pCard);
    mpEmptyStateHints->setObjectName(qsl("mainWindowEmptyHints"));
    mpEmptyStateHints->setAlignment(Qt::AlignCenter);
    mpEmptyStateHints->setWordWrap(true);
    pCardLayout->addWidget(mpEmptyStateHints);

    pCenterRow->addWidget(pCard);
    pCenterRow->addStretch(1);
    pOuterLayout->addLayout(pCenterRow);
    pOuterLayout->addStretch(1);

    pScrollArea->setWidget(pContent);
    mpHBoxLayout_profileContainer->addWidget(mpEmptyMainWindowState);
    restyleEmptyMainWindow();
    updateEmptyMainWindowVisibility();
}

void mudlet::restyleEmptyMainWindow()
{
    if (!mpEmptyMainWindowState) {
        return;
    }

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor cardBodyInk = uiDesign::readableOn(tokens.card, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor cardMutedInk = uiDesign::readableOn(tokens.card, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor emblemBg = uiDesign::blend(tokens.card, tokens.accent, uiDesign::scmSoftWashStrength);
    const QColor emblemInk = uiDesign::readableOn(emblemBg, tokens.accentText, tokens.text, uiDesign::scmQuietMinimumRatio);

    if (mpEmptyStateEmblem) {
        mpEmptyStateEmblem->setPixmap(uiDesign::themedGlyphPixmap(qsl(":/icons/about-mudlet.svg"), emblemInk, 52, 42, devicePixelRatioF()));
    }

    if (mpEmptyStateHints) {
        const QString connectShortcut = mKeySequenceConnect.isEmpty() ? QString() : keySequenceForProse(mKeySequenceConnect);
        if (!connectShortcut.isEmpty()) {
            //: Shortcut and import tip shown at the bottom of the empty main window card; %1 is the keyboard shortcut to open Profile Manager (e.g. Alt+C)
            mpEmptyStateHints->setText(tr("Shortcut: %1 opens Profile Manager \u00b7 Drag a .zip archive onto Profile Manager to import a profile.").arg(connectShortcut));
        } else {
            //: Tip shown at the bottom of the empty main window card when no Connect keyboard shortcut is assigned
            mpEmptyStateHints->setText(tr("Tip: Drag a .zip archive onto Profile Manager to import an existing profile."));
        }
    }

    const QString selectorPrefix = qsl("QWidget#mainWindowEmptyState");
    const QString sheet = uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(mpEmptyMainWindowState), selectorPrefix)
                          + qsl("QWidget#mainWindowEmptyState, QWidget#mainWindowEmptyStateContent { background-color: %1; }"
                                "QFrame#mainWindowEmptyCard { background-color: %2; border: 1px solid %3; border-radius: %4px; }"
                                "QLabel#mainWindowEmptyEmblem { background-color: %5; border: 1px solid %6; border-radius: %4px; }"
                                "QLabel#mainWindowEmptyTitle { color: %7; font-size: %8pt; font-weight: 600; background: transparent; }"
                                "QLabel#mainWindowEmptySubtitle { color: %9; font-size: %10pt; background: transparent; }"
                                "QLabel#mainEmptyRecentsHeading { color: %9; font-size: %12pt; font-weight: 600; background: transparent; }"
                                "QToolButton[mainEmptyRecent=\"true\"] { background-color: %13; color: %7; border: 1px solid %3; border-radius: %14px; padding: 6px 8px; font-size: %12pt; }"
                                "QToolButton[mainEmptyRecent=\"true\"]:hover { background-color: %15; border-color: %6; }"
                                "QFrame#mainWindowEmptyDivider { background-color: %11; border: none; }"
                                "QLabel#mainWindowEmptyHints { color: %9; font-size: %12pt; background: transparent; }")
                                    .arg(tokens.page.name(),
                                         tokens.card.name(),
                                         tokens.border.name(),
                                         QString::number(uiDesign::scmRadiusPanel),
                                         emblemBg.name(),
                                         tokens.accent.name(),
                                         cardBodyInk.name(),
                                         QString::number(uiDesign::typeSize(uiDesign::TypeStep::Title)),
                                         cardMutedInk.name(),
                                         QString::number(uiDesign::typeSize(uiDesign::TypeStep::Body)),
                                         tokens.separator.name(),
                                         QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)),
                                         tokens.pane.name(),
                                         QString::number(uiDesign::scmRadiusInput),
                                         tokens.hoverSoft);
    if (mpEmptyMainWindowState->styleSheet() != sheet) {
        mpEmptyMainWindowState->setStyleSheet(sheet);
    }
    uiDesign::keepClickFocusOffControls(mpEmptyMainWindowState);
    refreshEmptyMainWindowRecents();
}

void mudlet::refreshEmptyMainWindowRecents()
{
    if (!mpEmptyRecentsSection || !mpEmptyRecentsRow) {
        return;
    }
    while (QLayoutItem* pItem = mpEmptyRecentsRow->takeAt(0)) {
        if (pItem->widget()) {
            pItem->widget()->deleteLater();
        }
        delete pItem;
    }

    const QString profilesRoot = MudletApp::getMudletPath(enums::profilesPath);
    const QDir dir(profilesRoot);
    if (!dir.exists()) {
        mpEmptyRecentsSection->hide();
        return;
    }

    QStringList archivedList;
    if (auto* pSettings = MudletApp::getQSettings()) {
        archivedList = pSettings->value(qsl("connectionDialogArchivedProfiles")).toStringList();
    }

    struct RecentEntry
    {
        QString name;
        QDateTime lastPlayed;
    };
    QList<RecentEntry> candidates;
    for (const QString& prof : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (prof == dlgConnectionProfiles::scmSelfTestProfile || archivedList.contains(prof, Qt::CaseInsensitive)) {
            continue;
        }
        const QDateTime played = dlgConnectionProfiles::lastPlayedForProfile(prof);
        candidates.append({prof, played});
    }
    std::sort(candidates.begin(), candidates.end(), [](const RecentEntry& a, const RecentEntry& b) {
        if (a.lastPlayed.isValid() != b.lastPlayed.isValid()) {
            return a.lastPlayed.isValid();
        }
        if (a.lastPlayed.isValid() && a.lastPlayed != b.lastPlayed) {
            return a.lastPlayed > b.lastPlayed;
        }
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });

    if (candidates.isEmpty()) {
        mpEmptyRecentsSection->hide();
        return;
    }

    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const qreal dpr = devicePixelRatioF();
    const int limit = qMin<int>(4, static_cast<int>(candidates.size()));
    mpEmptyRecentsRow->addStretch(1);
    for (int i = 0; i < limit; ++i) {
        const RecentEntry& entry = candidates.at(i);
        auto* pBtn = new QToolButton(mpEmptyRecentsSection);
        pBtn->setObjectName(qsl("mainEmptyRecentBtn_%1").arg(i));
        pBtn->setProperty("mainEmptyRecent", true);
        pBtn->setProperty("recentProfileName", entry.name);
        pBtn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        pBtn->setIconSize(QSize(32, 32));
        pBtn->setMinimumWidth(112);
        pBtn->setMaximumWidth(132);
        pBtn->setCursor(Qt::PointingHandCursor);

        QPixmap badge;
        const QString customIconPath = MudletApp::getMudletPath(enums::profileDataItemPath, entry.name, qsl("profileicon"));
        if (QFileInfo::exists(customIconPath)) {
            const QPixmap src(customIconPath);
            if (!src.isNull()) {
                badge = dlgConnectionProfiles::framedBannerPixmap(src, QSize(32, 32), dpr, tokens.border);
            }
        }
        if (badge.isNull()) {
            badge = dlgConnectionProfiles::monogramBadgePixmap(entry.name, std::nullopt, QSize(32, 32), dpr, tokens);
        }
        pBtn->setIcon(QIcon(badge));
        const QString rel = entry.lastPlayed.isValid() ? dlgConnectionProfiles::formatRelativeTimestamp(entry.lastPlayed) : QString();
        const QString shortName = entry.name.size() > 16 ? entry.name.left(15) + QStringLiteral("\u2026") : entry.name;
        pBtn->setText(rel.isEmpty() ? shortName : qsl("%1\n%2").arg(shortName, rel));
        //: Tooltip for a one-click recent profile button on the empty main window; %1 is profile name
        pBtn->setToolTip(utils::richText(tr("Connect to \"%1\"").arg(entry.name)));
        connect(pBtn, &QToolButton::clicked, this, [this, name = entry.name]() {
            openProfile(name, true);
        });
        mpEmptyRecentsRow->addWidget(pBtn);
    }
    mpEmptyRecentsRow->addStretch(1);
    mpEmptyRecentsSection->show();
}

void mudlet::updateEmptyMainWindowVisibility()
{
    if (!mpEmptyMainWindowState || !mpSplitter_profileContainer) {
        return;
    }
    const bool hasProfileInMainWindow = mpSplitter_profileContainer->count() > 0;
    if (!hasProfileInMainWindow) {
        refreshEmptyMainWindowRecents();
    }
    mpEmptyMainWindowState->setVisible(!hasProfileInMainWindow);
    mpSplitter_profileContainer->setVisible(hasProfileInMainWindow);
}

void mudlet::openQuickConnectFromEmptyState()
{
    slot_showConnectionDialog();
    QTimer::singleShot(0ms, this, [this]() {
        if (mpConnectionDialog) {
            mpConnectionDialog->focusQuickConnect();
        }
    });
}

void mudlet::setEditorTreeWidgetIconSize(const int s)
{
    if (mEditorTreeWidgetIconSize == s || s <= 0) {
        return;
    }

    mEditorTreeWidgetIconSize = s;
    emit signal_setTreeIconSize(s);
}

// This is used to set the menu bar visibility and adjusts that accordingly
void mudlet::setMenuBarVisibility(const enums::controlsVisibility state)
{
    mMenuBarVisibility = state;

    adjustMenuBarVisibility();
    emit signal_menuBarVisibilityChanged(state);
}

// This only adjusts the visibility as appropriate
void mudlet::adjustMenuBarVisibility()
{
    const bool menuBarVisible = controlShouldBeVisible(mMenuBarVisibility);
    menuBar()->setVisible(menuBarVisible);

    for (const auto& detachedWindow : std::as_const(mDetachedWindows)) {
        if (detachedWindow) {
            detachedWindow->setMenuBarVisibility(menuBarVisible);
        }
    }
}

void mudlet::setToolBarVisibility(const enums::controlsVisibility state)

{
    mToolbarVisibility = state;

    adjustToolBarVisibility();

    // Update the toggle action to match the current state
    if (mpActionToggleMainToolBar) {
        mpActionToggleMainToolBar->setChecked(state != enums::visibleNever);
    }

    emit signal_toolBarVisibilityChanged(state);
}

// Override the main window context menu action to prevent the main tool bar
// from being hidden if we do not want it to be (or it is not safe to do so - no
// profile loaded so no TConsoles with a "rescue" context menu):
void mudlet::slot_handleToolbarVisibilityChanged(bool isVisible)
{
    if (!isVisible && mMenuBarVisibility == enums::visibleNever) {
        // Only need to worry about it DIS-appearing if the menu bar is not showing
        if (controlShouldBeVisible(mToolbarVisibility)) {
            mpMainToolBar->show();
        }
    }
}

void mudlet::slot_toolbarToggleActionTriggered(bool checked)
{
    if (!mpMainToolBar) {
        qWarning() << "mudlet::slot_toolbarToggleActionTriggered() - mpMainToolBar is null; cannot process toggle action.";
        return;
    }

    if (!checked && !canHideToolBar()) {
        // Prevent lockout: don't hide toolbar when menu bar is configured to never show.
        // blockSignals suppresses the toggled signal that setChecked would otherwise emit,
        // preventing other connected slots from reacting to this corrective state reset.
        mpMainToolBar->toggleViewAction()->blockSignals(true);
        mpMainToolBar->toggleViewAction()->setChecked(true);
        mpMainToolBar->toggleViewAction()->blockSignals(false);
        // Qt has already hidden the toolbar by the time this slot fires — explicitly restore it
        mpMainToolBar->setVisible(true);

        if (mpActionToggleMainToolBar) {
            mpActionToggleMainToolBar->blockSignals(true);
            mpActionToggleMainToolBar->setChecked(true);
            mpActionToggleMainToolBar->blockSignals(false);
        }

        return;
    }

    synchronizeToolBarVisibility(checked);
}

bool mudlet::controlShouldBeVisible(const enums::controlsVisibility visibility)
{
    const int hostCount = mHostManager.getHostCount();
    return (hostCount < 1 && (visibility & enums::visibleAlways)) || (hostCount >= 1 && (visibility & enums::visibleMaskNormally));
}

void mudlet::adjustToolBarVisibility()
{
    const bool toolBarVisible = controlShouldBeVisible(mToolbarVisibility);
    mpMainToolBar->setVisible(toolBarVisible);

    // Detached windows only get the toolbar state in their constructor and from the toolbar's own toggle,
    // so push the setting to them too. They mirror the main window even for a hide canHideToolBar() would
    // refuse, and are left with the same console context menu to get the controls back.
    for (const auto& detachedWindow : std::as_const(mDetachedWindows)) {
        if (detachedWindow) {
            detachedWindow->setToolBarVisibility(toolBarVisible);
        }
    }
}

bool mudlet::isControlsVisible() const
{
    // Use the real state of the controlled things in case the logic to
    // control their state (mToolbarVisibility & mMenuBarVisibility) are out of
    // sync with reality:

    return mpMainToolBar->isVisible() || menuBar()->isVisible();
}

#ifdef INCLUDE_MCPSERVER
QString mudlet::mcpEndpoint() const
{
    return mpMCPServer ? mpMCPServer->getEndpoint() : QString();
}

bool mudlet::setMCPEnabled(const bool enabled, const quint16 port, QString& error)
{
    const bool started = startMCPServer(enabled, port, error);
    const QString confPath = MudletApp::getMudletPath(enums::mainPath);

    // However that turned out, the discovery file has to end up matching reality: it is
    // how `mudlet --mcp-bridge` finds (or learns not to look for) the server.
    if (mpMCPServer && mpMCPServer->running()) {
        if (!TMCPBridge::writeDiscoveryFile(confPath, mpMCPServer->getPort(), mpMCPServer->authToken())) {
            // The server answers, so nothing above went wrong - but an assistant launched
            // through the bridge still cannot find it, and only this says so.
            //: Shown beneath the AI assistant settings when the MCP server is listening but the file the bridge finds it through could not be written. %1 is a file path.
            error = tr("Mudlet is listening, but could not write %1, so an assistant started through Mudlet will not find it.\n\nCheck that folder's permissions.")
                            .arg(TMCPBridge::discoveryFilePath(confPath));
            mMCPLastError = error;
            return false;
        }
    } else {
        // Some other Mudlet instance may own the file - this one failing to bind the
        // port (or shutting down beside it) must not cut that instance off.
        TMCPBridge::removeDiscoveryFileIfStale(confPath);
    }
#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
    if (auto* pDevFeedback = DevFeedbackController::instance(); pDevFeedback && pDevFeedback->chatPanel()) {
        pDevFeedback->chatPanel()->refreshMcpStatus();
    }
#endif
    return started;
}

bool mudlet::startMCPServer(const bool enabled, const quint16 port, QString& error)
{
    mEnableMCP = enabled;
    mMCPServerPort = port;

    if (!enabled) {
        if (mpMCPServer) {
            mpMCPServer->stopServer();
        }
        mMCPLastError.clear();
        return true;
    }

    if (!mpMCPServer) {
        // Created on first use rather than in the constructor: most people never turn this
        // on, and until they do there is no reason to carry the MCP machinery around.
        mpMCPServer.reset(new TMCPServer());
    }
#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
    if (auto* pDevFeedback = DevFeedbackController::instance()) {
        pDevFeedback->attachToMCPServer(mpMCPServer.data());
    }
#endif

    if (mpMCPServer->running() && mpMCPServer->getPort() == port) {
        mMCPLastError.clear();
        return true;
    }

    // A listening socket cannot be moved to another port, so a port change means a bounce.
    const quint16 previousPort = mpMCPServer->getPort();
    const bool wasRunning = mpMCPServer->running();
    mpMCPServer->stopServer();

    const MCPStartResult start = mpMCPServer->startServer(port);
    if (!start.started) {
        // mEnableMCP deliberately stays set. The user asked for this, and clearing it would
        // be written straight back out by writeSettings(), losing the setting for good over
        // what is usually another program holding the port for the moment.
        //
        // Go back to the port that was working rather than leave the user with nothing: a
        // typo in the port box would otherwise take down a server that was serving fine,
        // and mMCPServerPort would persist the port that does not work.
        const MCPStartResult fallback = wasRunning ? mpMCPServer->startServer(previousPort) : MCPStartResult{};
        if (fallback.started) {
            mMCPServerPort = previousPort;
            //: Shown beneath the AI assistant settings when the MCP server could not move to a new port and went back to the one it was serving on. %1 is the TCP port number that could not be opened, %2 the reason, %3 the port Mudlet carried on serving on instead.
            error = tr("Mudlet could not listen on port %1: %2\n\nAnother program may already be using that port, so Mudlet is still serving on port %3.")
                            .arg(QString::number(port), start.error, QString::number(previousPort));
        } else if (wasRunning) {
            // Both ports are gone, so the user now has no server at all rather than the
            // one they started with. Saying so matters: naming only the port they typed
            // would read as though the server they already had were still serving.
            //: Shown beneath the AI assistant settings when the MCP server could not open a new port and could not take back the one it was serving on either. %1 is the TCP port number that could not be opened, %2 the reason, %3 the port it had been serving on, %4 the reason that one could not be taken back.
            error = tr("Mudlet could not listen on port %1: %2\n\nIt could not go back to port %3 either, so it is no longer serving: %4")
                            .arg(QString::number(port), start.error, QString::number(previousPort), fallback.error);
        } else {
            //: Shown beneath the AI assistant settings when the MCP server could not open its port and nothing is serving. %1 is a TCP port number, %2 the reason the socket could not be opened.
            error = tr("Mudlet could not listen on port %1: %2\n\nAnother program may already be using that port - try a different one.").arg(QString::number(port), start.error);
        }
        // A successful fallback leaves the server up, and a reason nothing is serving
        // would be untrue of it - but the caller still has a message worth showing.
        mMCPLastError = mpMCPServer->running() ? QString() : error;
        return false;
    }
    mMCPLastError.clear();
    return true;
}
#endif

void mudlet::writeSettings()
{
    QSettings& settings = *MudletApp::getQSettings();
    settings.setValue("pos", pos());
    settings.setValue("size", size());
    settings.setValue(qsl("mainWindowGeometry"), saveGeometry());
    settings.setValue("mainiconsize", mToolbarIconSize);
    settings.setValue("tefoldericonsize", mEditorTreeWidgetIconSize);
    settings.setValue("scrollbackTutorialsShown", mScrollbackTutorialsShown);
    settings.setValue("characterModeWarningsShown", mCharacterModeWarningsShown);
    settings.setValue("compactInputLineTutorialsShown", mCompactInputLineTutorialsShown);
    // This pair are only for backwards compatibility and will be ignored for
    // this and future Mudlet versions - suggest they get removed in Mudlet 4.x
    settings.setValue("showMenuBar", mMenuBarVisibility != enums::visibleNever);
    settings.setValue("showToolbar", mToolbarVisibility != enums::visibleNever);

    settings.setValue("menuBarVisibility", static_cast<int>(mMenuBarVisibility));
    settings.setValue("toolBarVisibility", static_cast<int>(mToolbarVisibility));
    settings.setValue("maximized", static_cast<bool>(windowState() & Qt::WindowMaximized));
    settings.setValue("fullScreen", static_cast<bool>(windowState() & Qt::WindowFullScreen));
    settings.setValue("editorTextOptions", static_cast<int>(mEditorTextOptions));
    settings.setValue("invertMapZoom", mInvertMapZoom);
    settings.setValue(qsl("greyscaleIcons"), !mColouredIcons);
    settings.setValue("showTabConnectionIndicators", mShowTabConnectionIndicators);
    settings.setValue("showIconsInMenus", mShowIconsOnMenuCheckedState);
    settings.setValue("copyAsImageTimeout", mCopyAsImageTimeout);
    settings.setValue("interfaceLanguage", MudletApp::getInterfaceLanguage());
    // 'darkTheme' value was only used during PTBs, remove it to reduce confusion in the future
    settings.remove("darkTheme");
    settings.setValue("appearance", mAppearance);
    settings.setValue(qsl("menuBarAltKeyNavigation"), static_cast<int>(MudletProxyStyle::altKeyNavigation()));

    settings.setValue("minLengthForSpellCheck", mMinLengthForSpellCheck);
    settings.setValue(qsl("enableMultiViewMode"), mMultiView);
    settings.setValue(qsl("drawUpperLowerLevels"), mDrawUpperLowerLevels);
    mHostManager.writeSettings(settings);
#ifdef INCLUDE_MCPSERVER
    settings.setValue(qsl("mcpServerEnabled"), mEnableMCP);
    settings.setValue(qsl("mcpServerPort"), mMCPServerPort);
#endif
    settings.setValue(qsl("debugConsole/categories"), TDebug::enabledCategories().toInt());
#if !defined(Q_OS_MACOS)
    if (!settings.contains(qsl("highDpiScaleFactorRoundingPolicy"))) {
        settings.setValue(qsl("highDpiScaleFactorRoundingPolicy"), qsl("PassThrough"));
    }
#endif
    settings.sync();
    switch (settings.status()) {
    case QSettings::NoError:
        break;
    case QSettings::FormatError:
        qWarning() << "mudlet::writeSettings() ERROR - failed to save settings, reason: \"Format error\".";
        break;
    case QSettings::AccessError:
        qWarning() << "mudlet::writeSettings() ERROR - failed to save settings, reason: \"Access error\" (file permissions or disk full).";
        break;
    }
}

void mudlet::slot_showConnectionDialog()
{
    // Don't show connection dialog if we're processing a telnet:// URI
    // as that workflow bypasses the dialog entirely
    if (mProcessingTelnetUri) {
        qDebug() << "slot_showConnectionDialog() - Skipping dialog, processing telnet:// URI";
        return;
    }

    if (mpConnectionDialog) {
        // The dialog can be alive but hidden - anything that hid it without closing it leaves it
        // that way - and raising a hidden window puts nothing on screen, which is what left the
        // Connect button doing nothing for the rest of a session
        if (!mpConnectionDialog->isVisible()) {
            mpConnectionDialog->show();
        }
        // If dialog already exists, bring it to the front of the main window
        mpConnectionDialog->raise();
        mpConnectionDialog->activateWindow();
        return;
    }

    mpConnectionDialog = new dlgConnectionProfiles(this);
    connect(mpConnectionDialog, &dlgConnectionProfiles::signal_load_profile, this, &mudlet::slot_connectionDialogueFinished);
    mpConnectionDialog->fillout_form();

    QStringList packagesToInstall = mInstanceCoordinator->readPackageQueue();
    mpConnectionDialog->indicatePackagesInstallOnConnect(packagesToInstall);

    connect(mpConnectionDialog, &QDialog::accepted, this, [=, this]() {
        enableToolbarButtons();
    });
    mpConnectionDialog->setAttribute(Qt::WA_DeleteOnClose);

    // Use a timer to ensure the main window is ready before showing the dialog
    // This is especially important at startup when the main window might not be fully initialized
    QTimer::singleShot(0ms, this, [this]() {
        // closeEvent() closes this WA_DeleteOnClose dialog and clears the
        // QPointer, so quitting before this runs leaves nothing to show - and
        // show() below would undo closeEvent()'s hide() of the main window
        if (!mpConnectionDialog) {
            return;
        }

        // Ensure the main window is visible and ready
        if (!isVisible()) {
            show();
        }

        // Bring the main window to the front first
        raise();
        activateWindow();

        // Then show and bring the dialog to the front
        mpConnectionDialog->show();
        mpConnectionDialog->raise();
        mpConnectionDialog->activateWindow();
    });
}

void mudlet::showEditorRestoringWindowState(QWidget* editor)
{
    // The editor is a singleton that is repeatedly re-shown whenever the user
    // toggles to it (e.g. with its keyboard shortcut). A plain showNormal()
    // would drop a maximized or full-screen state, so restore whichever state
    // the window was last left in instead.
    if (editor->isMaximized()) {
        editor->showMaximized();
    } else if (editor->isFullScreen()) {
        editor->showFullScreen();
    } else {
        editor->showNormal();
    }
}

void mudlet::slot_showEditorDialog()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    dlgTriggerEditor* pEditor = createMudletEditor();
    if (!pEditor) {
        return;
    }

    // Set up focus restoration to return to this main window when the editor closes
    connect(pEditor, &QObject::destroyed, this, [this]() {
        QTimer::singleShot(50ms, this, [this]() {
            // Activate the main window
            this->show();
            this->raise();
            this->activateWindow();

            // Ensure the current profile tab is properly focused
            if (mpTabBar && mpTabBar->currentIndex() >= 0) {
                // Get the current console and give it focus
                Host* currentHost = getActiveHost();
                if (currentHost && currentHost->mainConsoleView()) {
                    currentHost->mainConsoleView()->setFocus();
                }
            }
        });
    });

    pEditor->showCurrentTriggerItem();
    pEditor->raise();
    showEditorRestoringWindowState(pEditor);
    pEditor->activateWindow();
}

void mudlet::slot_showTriggerDialog()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    dlgTriggerEditor* pEditor = createMudletEditor();
    if (!pEditor) {
        return;
    }

    // Set up focus restoration to return to this main window when the editor closes
    connect(pEditor, &QObject::destroyed, this, [this]() {
        QTimer::singleShot(50ms, this, [this]() {
            // Activate the main window
            this->show();
            this->raise();
            this->activateWindow();

            // Ensure the current profile tab is properly focused
            if (mpTabBar && mpTabBar->currentIndex() >= 0) {
                // Get the current console and give it focus
                Host* currentHost = getActiveHost();
                if (currentHost && currentHost->mainConsoleView()) {
                    currentHost->mainConsoleView()->setFocus();
                }
            }
        });
    });

    pEditor->slot_showTriggers();
    pEditor->raise();
    showEditorRestoringWindowState(pEditor);
    pEditor->activateWindow();
}

void mudlet::slot_showAliasDialog()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    dlgTriggerEditor* pEditor = createMudletEditor();
    if (!pEditor) {
        return;
    }

    // Set up focus restoration to return to this main window when the editor closes
    connect(pEditor, &QObject::destroyed, this, [this]() {
        QTimer::singleShot(50ms, this, [this]() {
            // Activate the main window
            this->show();
            this->raise();
            this->activateWindow();

            // Ensure the current profile tab is properly focused
            if (mpTabBar && mpTabBar->currentIndex() >= 0) {
                // Get the current console and give it focus
                Host* currentHost = getActiveHost();
                if (currentHost && currentHost->mainConsoleView()) {
                    currentHost->mainConsoleView()->setFocus();
                }
            }
        });
    });

    pEditor->slot_showAliases();
    pEditor->raise();
    showEditorRestoringWindowState(pEditor);
    pEditor->activateWindow();
}

void mudlet::slot_showTimerDialog()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    dlgTriggerEditor* pEditor = createMudletEditor();
    if (!pEditor) {
        return;
    }

    // Set up focus restoration to return to this main window when the editor closes
    connect(pEditor, &QObject::destroyed, this, [this]() {
        QTimer::singleShot(50ms, this, [this]() {
            // Activate the main window
            this->show();
            this->raise();
            this->activateWindow();

            // Ensure the current profile tab is properly focused
            if (mpTabBar && mpTabBar->currentIndex() >= 0) {
                // Get the current console and give it focus
                Host* currentHost = getActiveHost();
                if (currentHost && currentHost->mainConsoleView()) {
                    currentHost->mainConsoleView()->setFocus();
                }
            }
        });
    });

    pEditor->slot_showTimers();
    pEditor->raise();
    showEditorRestoringWindowState(pEditor);
    pEditor->activateWindow();
}

// Centralized focus restoration for script editor dialogs
// This function handles focus restoration for both main window and detached windows
void mudlet::restoreProfileFocus(const QString& profileName)
{
    // Small delay to ensure the dialog window is fully processed
    QTimer::singleShot(50ms, [profileName]() {
        auto mudletInstance = mudlet::self();
        if (!mudletInstance) {
            return;
        }

        // Check if there are any detached windows for this profile
        auto detachedWindows = mudletInstance->mDetachedWindows;
        TDetachedWindow* detachedWindow = nullptr;

        for (const auto& window : detachedWindows) {
            if (window && window->getProfileNames().contains(profileName)) {
                detachedWindow = window;
                break;
            }
        }

        if (detachedWindow) {
            detachedWindow->show();
            detachedWindow->raise();
            detachedWindow->activateWindow();
            detachedWindow->switchToProfile(profileName);
        } else {
            mudletInstance->show();
            mudletInstance->raise();
            mudletInstance->activateWindow();

            // Focus the specific profile in main window by finding its tab
            for (int i = 0; i < mudletInstance->mpTabBar->count(); ++i) {
                if (mudletInstance->mpTabBar->tabData(i).toString() == profileName) {
                    mudletInstance->mpTabBar->setCurrentIndex(i);
                    // Trigger tab change to ensure proper focus
                    mudletInstance->slot_tabChanged(i);
                    break;
                }
            }
        }
    });
}

void mudlet::restoreFocusAfterTool(const QString& profileName, const QPointer<QWidget>& pOpener)
{
    // Closing the editor mostly hides it: a hidden one is as gone as a deleted one, and the profile takes focus back
    if (!pOpener || !pOpener->isVisible()) {
        restoreProfileFocus(profileName);
        return;
    }
    // The same small delay, for the closing window to be out of the way
    QTimer::singleShot(50ms, pOpener.data(), [pOpener, profileName]() {
        if (!pOpener->isVisible()) {
            restoreProfileFocus(profileName);
            return;
        }
        QWidget* window = pOpener->window();
        window->raise();
        window->activateWindow();
    });
}

void mudlet::setupEditorFocusRestoration(dlgTriggerEditor* pEditor, const QString& profileName, QWidget* targetWindow)
{
    if (!pEditor) {
        return;
    }

    // Disconnect any existing focus restoration connections for this editor
    disconnect(pEditor, &dlgTriggerEditor::editorClosing, nullptr, nullptr);

    // Guarded: the detached window can be reattached or closed while the editor stays open
    QPointer<QWidget> pTargetWindow = targetWindow;
    // Connect to our custom editorClosing signal which is emitted from closeEvent
    connect(pEditor, &dlgTriggerEditor::editorClosing, pEditor, [profileName, pTargetWindow]() {
        // If a specific target window is provided (detached window), focus that
        if (pTargetWindow) {
            QWidget* targetWindow = pTargetWindow.data();
            // Small delay to ensure the editor window is fully processed
            QTimer::singleShot(50ms, targetWindow, [profileName, targetWindow]() {
                targetWindow->show();
                targetWindow->raise();
                targetWindow->activateWindow();

                // For detached windows, we need to find and activate the specific profile tab
                auto detachedWindow = qobject_cast<TDetachedWindow*>(targetWindow);
                if (detachedWindow && !profileName.isEmpty()) {
                    detachedWindow->switchToProfile(profileName);
                }
            });
        } else {
            // Use the common focus restoration logic
            restoreProfileFocus(profileName);
        }
    });
}

void mudlet::setupNotepadFocusRestoration(dlgNotepad* pNotepad)
{
    if (!pNotepad) {
        return;
    }

    // Disconnect any existing focus restoration connections for this notepad
    disconnect(pNotepad, &dlgNotepad::notepadClosing, nullptr, nullptr);

    // Connect to our custom notepadClosing signal which is emitted from closeEvent
    connect(pNotepad, &dlgNotepad::notepadClosing, [](const QString& profileName) {
        // Use the common focus restoration logic
        restoreProfileFocus(profileName);
    });
}

void mudlet::setupPackageManagerFocusRestoration(dlgPackageManager* pPackageManager, QWidget* pOpener)
{
    if (!pPackageManager) {
        return;
    }

    // Disconnect any existing focus restoration connections for this package manager
    disconnect(pPackageManager, &dlgPackageManager::packageManagerClosing, nullptr, nullptr);

    // Connect to our custom packageManagerClosing signal which is emitted from closeEvent
    connect(pPackageManager, &dlgPackageManager::packageManagerClosing, pPackageManager, [opener = QPointer<QWidget>(pOpener)](const QString& profileName) {
        restoreFocusAfterTool(profileName, opener);
    });
}

void mudlet::setupModuleManagerFocusRestoration(dlgModuleManager* pModuleManager, QWidget* pOpener)
{
    if (!pModuleManager) {
        return;
    }

    // Disconnect any existing focus restoration connections for this module manager
    disconnect(pModuleManager, &dlgModuleManager::moduleManagerClosing, nullptr, nullptr);

    // Connect to our custom moduleManagerClosing signal which is emitted from closeEvent
    connect(pModuleManager, &dlgModuleManager::moduleManagerClosing, pModuleManager, [opener = QPointer<QWidget>(pOpener)](const QString& profileName) {
        restoreFocusAfterTool(profileName, opener);
    });
}

void mudlet::setupPackageExporterFocusRestoration(dlgPackageExporter* pPackageExporter, QWidget* pOpener)
{
    if (!pPackageExporter) {
        return;
    }

    // Disconnect any existing focus restoration connections for this package exporter
    disconnect(pPackageExporter, &dlgPackageExporter::packageExporterClosing, nullptr, nullptr);

    // Connect to our custom packageExporterClosing signal which is emitted from closeEvent
    connect(pPackageExporter, &dlgPackageExporter::packageExporterClosing, pPackageExporter, [opener = QPointer<QWidget>(pOpener)](const QString& profileName) {
        restoreFocusAfterTool(profileName, opener);
    });
}

void mudlet::setupPreferencesFocusRestoration(dlgProfilePreferences* pPreferences)
{
    if (!pPreferences) {
        return;
    }

    // Disconnect any existing focus restoration connections for this preferences dialog
    disconnect(pPreferences, &dlgProfilePreferences::preferencesClosing, nullptr, nullptr);

    // Connect to our custom preferencesClosing signal which is emitted from closeEvent
    connect(pPreferences, &dlgProfilePreferences::preferencesClosing, [](const QString& profileName) {
        // Use the common focus restoration logic
        restoreProfileFocus(profileName);
    });
}

void mudlet::slot_showScriptDialog()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    dlgTriggerEditor* pEditor = createMudletEditor();
    if (!pEditor) {
        return;
    }

    // Use centralized focus restoration (no target window = main window)
    setupEditorFocusRestoration(pEditor, pHost->getName(), nullptr);

    pEditor->slot_showScripts();
    pEditor->raise();
    showEditorRestoringWindowState(pEditor);
    pEditor->activateWindow();
}

void mudlet::slot_showKeyDialog()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    dlgTriggerEditor* pEditor = createMudletEditor();
    if (!pEditor) {
        return;
    }

    // Set up focus restoration to return to this main window when the editor closes
    connect(pEditor, &QObject::destroyed, this, [this]() {
        QTimer::singleShot(50ms, this, [this]() {
            // Activate the main window
            this->show();
            this->raise();
            this->activateWindow();

            // Ensure the current profile tab is properly focused
            if (mpTabBar && mpTabBar->currentIndex() >= 0) {
                // Get the current console and give it focus
                Host* currentHost = getActiveHost();
                if (currentHost && currentHost->mainConsoleView()) {
                    currentHost->mainConsoleView()->setFocus();
                }
            }
        });
    });

    pEditor->slot_showKeys();
    pEditor->raise();
    showEditorRestoringWindowState(pEditor);
    pEditor->activateWindow();
}

void mudlet::slot_showVariableDialog()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    dlgTriggerEditor* pEditor = createMudletEditor();
    if (!pEditor) {
        return;
    }

    // Set up focus restoration to return to this main window when the editor closes
    connect(pEditor, &QObject::destroyed, this, [this]() {
        QTimer::singleShot(50ms, this, [this]() {
            // Activate the main window
            this->show();
            this->raise();
            this->activateWindow();

            // Ensure the current profile tab is properly focused
            if (mpTabBar && mpTabBar->currentIndex() >= 0) {
                // Get the current console and give it focus
                Host* currentHost = getActiveHost();
                if (currentHost && currentHost->mainConsoleView()) {
                    currentHost->mainConsoleView()->setFocus();
                }
            }
        });
    });

    pEditor->slot_showVariables();
    pEditor->raise();
    showEditorRestoringWindowState(pEditor);
    pEditor->activateWindow();
}

void mudlet::slot_showActionDialog()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    dlgTriggerEditor* pEditor = createMudletEditor();
    if (!pEditor) {
        return;
    }

    // Set up focus restoration to return to this main window when the editor closes
    connect(pEditor, &QObject::destroyed, this, [this]() {
        QTimer::singleShot(50ms, this, [this]() {
            // Activate the main window
            this->show();
            this->raise();
            this->activateWindow();

            // Ensure the current profile tab is properly focused
            if (mpTabBar && mpTabBar->currentIndex() >= 0) {
                // Get the current console and give it focus
                Host* currentHost = getActiveHost();
                if (currentHost && currentHost->mainConsoleView()) {
                    currentHost->mainConsoleView()->setFocus();
                }
            }
        });
    });

    pEditor->slot_showActions();
    pEditor->raise();
    showEditorRestoringWindowState(pEditor);
    pEditor->activateWindow();
}

// tab must be the "objectName" of the tab in the preferences NOT the "titleText"
void mudlet::showOptionsDialog(const QString& tab, Host* pHost)
{
    if (!pHost) {
        pHost = getActiveHost();
    }

    TFeatureCallout::dismiss(qsl("redesignedSettings"));

    auto pPrefs = pHost ? HostDialogs::of(pHost).mpDlgProfilePreferences : mpDlgProfilePreferences;

    if (!pPrefs) {
        pPrefs = new dlgProfilePreferences(this, pHost);
        if (pHost) {
            HostDialogs::of(pHost).mpDlgProfilePreferences = pPrefs;
        } else {
            mpDlgProfilePreferences = pPrefs;
        }

        // Set up focus restoration for when this preferences dialog is closed
        setupPreferencesFocusRestoration(pPrefs);

        connect(mpActionReconnect.data(), &QAction::triggered, pPrefs->need_reconnect_for_data_protocol, &QWidget::hide);
        connect(dactionReconnect, &QAction::triggered, pPrefs->need_reconnect_for_data_protocol, &QWidget::hide);
        connect(mpActionReconnect.data(), &QAction::triggered, pPrefs->need_reconnect_for_specialoption, &QWidget::hide);
        connect(dactionReconnect, &QAction::triggered, pPrefs->need_reconnect_for_specialoption, &QWidget::hide);
        connect(pPrefs, &dlgProfilePreferences::signal_preferencesSaved, this, [=, this]() {
            slot_assignShortcutsFromProfile(getActiveHost());
        });
        if (pHost) {
            connect(pHost, &Host::mmcpChatNameChanged, pPrefs, &dlgProfilePreferences::slot_setMMCPChatName);
        }
        pPrefs->setAttribute(Qt::WA_DeleteOnClose);
    }

    if (pHost) {
        pPrefs->setStyleSheet(pHost->mProfileStyleSheet);
    }
    pPrefs->setTab(tab);

    pPrefs->raise();
    pPrefs->show();

    // Force reposition after showing, since preferences dialog may be a singleton
    // that restores its position after being shown
    QWidget* hostConsole = pHost ? pHost->mainConsoleView() : nullptr;
    QWidget* referenceWidget = hostConsole ? hostConsole : this;
    widgetutils::forceRepositionDialogOnParentScreen(pPrefs, referenceWidget);
}

void mudlet::slot_assignShortcutsFromProfile(Host* pHost)
{
    if (pHost) {
        auto iterator = mpShortcutsManager->iterator();
        while (iterator.hasNext()) {
            auto key = iterator.next();
            auto it = pHost->profileShortcuts.find(key);
            if (it != pHost->profileShortcuts.end()) {
                mpShortcutsManager->setShortcut(key, it->second.get());
            }
        }
    }
    assignKeySequences();
    emit signal_shortcutsChanged();
}

void mudlet::slot_updateShortcuts()
{
    if (Q_LIKELY(mMenuVisibleState.has_value())) {
        if ((mMenuBarVisibility == enums::visibleNever || (mMenuBarVisibility == enums::visibleOnlyWithoutLoadedProfile && mHostManager.getHostCount())) && (!mMenuVisibleState.value())) {
            /*
             * IF   EITHER the menu is NOT to be shown
             *      OR the menu is only to be show when there is no profiles AND there IS one
             *      (so the menu should be hidden)
             *    AND
             *      the setting says it is hidden
             * THEN
             *    Skip doing anything
             */
            return;
        }

        if ((mMenuBarVisibility == enums::visibleAlways || (mMenuBarVisibility == enums::visibleOnlyWithoutLoadedProfile && !mHostManager.getHostCount())) && (mMenuVisibleState.value())) {
            /*
             * IF   EITHER the menu IS to be shown
             *      OR the menu is only to be show when there is no profiles AND there is NOT one
             *      (so the menu should be shown)
             *    AND
             *      the setting says it is shown
             * THEN
             *    Skip doing anything
             */
            return;
        }
    }
    assignKeySequences();
}

void mudlet::assignKeySequences()
{
    mMenuVisibleState = !(mMenuBarVisibility == enums::visibleNever || (mMenuBarVisibility == enums::visibleOnlyWithoutLoadedProfile && mHostManager.getHostCount()));

    // The profile tab switching shortcuts have no menu-action counterparts so
    // they are always plain QShortcuts, whatever the menu visibility:
    delete mpShortcutNextProfile.data();
    mpShortcutNextProfile = new QShortcut(mKeySequenceNextProfile, this);
    connect(mpShortcutNextProfile.data(), &QShortcut::activated, this, &mudlet::slot_nextProfile);

    delete mpShortcutPreviousProfile.data();
    mpShortcutPreviousProfile = new QShortcut(mKeySequencePreviousProfile, this);
    connect(mpShortcutPreviousProfile.data(), &QShortcut::activated, this, &mudlet::slot_previousProfile);

    for (int i = 0; i < 9; ++i) {
        delete mpShortcutsSwitchToProfile[i].data();
        mpShortcutsSwitchToProfile[i] = new QShortcut(mKeySequencesSwitchToProfile[i], this);
        connect(mpShortcutsSwitchToProfile[i].data(), &QShortcut::activated, this, [this, i]() {
            switchToProfileTab(i);
        });
    }

    if (!mMenuVisibleState.value()) {
        // The menu is hidden so wire the QKeySequences directly to the slots:

        // If there was a shortcut then get rid of it - no need for a
        // call to "disconnect(...)" as that happens on deletion and since it
        // is okay to delete a nullptr there is no need to include a non-null
        // test first:
        delete mpShortcutTriggers.data();
        mpShortcutTriggers = new QShortcut(mKeySequenceTriggers, this);
        connect(mpShortcutTriggers.data(), &QShortcut::activated, this, &mudlet::slot_showEditorDialog);
        dactionScriptEditor->setShortcut(QKeySequence());

        delete mpShortcutShowMap.data();
        mpShortcutShowMap = new QShortcut(mKeySequenceShowMap, this);
        connect(mpShortcutShowMap.data(), &QShortcut::activated, this, &mudlet::slot_mapper);
        dactionShowMap->setShortcut(QKeySequence());

        delete mpShortcutInputLine.data();
        mpShortcutInputLine = new QShortcut(mKeySequenceInputLine, this);
        connect(mpShortcutInputLine.data(), &QShortcut::activated, this, &mudlet::slot_toggleCompactInputLine);
        dactionInputLine->setShortcut(QKeySequence());

        delete mpShortcutOptions.data();
        mpShortcutOptions = new QShortcut(mKeySequenceOptions, this);
        connect(mpShortcutOptions.data(), &QShortcut::activated, this, &mudlet::slot_showPreferencesDialog);
        dactionOptions->setShortcut(QKeySequence());

        delete mpShortcutNotepad.data();
        mpShortcutNotepad = new QShortcut(mKeySequenceNotepad, this);
        connect(mpShortcutNotepad.data(), &QShortcut::activated, this, &mudlet::slot_notes);
        dactionNotepad->setShortcut(QKeySequence());

        delete mpShortcutPackages.data();
        mpShortcutPackages = new QShortcut(mKeySequencePackages, this);
        connect(mpShortcutPackages.data(), &QShortcut::activated, this, &mudlet::slot_packageManager);
        dactionPackageManager->setShortcut(QKeySequence());

        delete mpShortcutModules.data();
        mpShortcutModules = new QShortcut(mKeySequenceModules, this);
        connect(mpShortcutModules.data(), &QShortcut::activated, this, &mudlet::slot_moduleManager);
        dactionModuleManager->setShortcut(QKeySequence());

        delete mpShortcutMultiView.data();
        mpShortcutMultiView = new QShortcut(mKeySequenceMultiView, this);
        connect(mpShortcutMultiView.data(), &QShortcut::activated, this, &mudlet::slot_toggleMultiView);
        dactionMultiView->setShortcut(QKeySequence());

        delete mpShortcutMute.data();
        mpShortcutMute = new QShortcut(mKeySequenceMute, this);
        connect(mpShortcutMute.data(), &QShortcut::activated, &mHostManager.media(), &MudletMedia::toggleAllMuted);
        dactionMuteMedia->setShortcut(QKeySequence());

        delete mpShortcutConnect.data();
        mpShortcutConnect = new QShortcut(mKeySequenceConnect, this);
        connect(mpShortcutConnect.data(), &QShortcut::activated, this, &mudlet::slot_showConnectionDialog);
        dactionConnect->setShortcut(QKeySequence());
        restyleEmptyMainWindow();

        delete mpShortcutDisconnect.data();
        mpShortcutDisconnect = new QShortcut(mKeySequenceDisconnect, this);
        connect(mpShortcutDisconnect.data(), &QShortcut::activated, this, &mudlet::slot_disconnect);
        dactionDisconnect->setShortcut(QKeySequence());

        delete mpShortcutReconnect.data();
        mpShortcutReconnect = new QShortcut(mKeySequenceReconnect, this);
        connect(mpShortcutReconnect.data(), &QShortcut::activated, this, &mudlet::slot_reconnect);
        dactionReconnect->setShortcut(QKeySequence());

        delete mpShortcutCloseProfile.data();
        mpShortcutCloseProfile = new QShortcut(mKeySequenceCloseProfile, this);
        connect(mpShortcutCloseProfile.data(), &QShortcut::activated, this, &mudlet::slot_closeCurrentProfile);
        dactionCloseProfile->setShortcut(QKeySequence());

        delete mpShortcutToggleTimeStamp.data();
        mpShortcutToggleTimeStamp = new QShortcut(mKeySequenceToggleTimeStamp, this);
        connect(mpShortcutToggleTimeStamp.data(), &QShortcut::activated, this, &mudlet::slot_toggleTimeStamp);
        dactionToggleTimeStamp->setShortcut(QKeySequence());

        delete mpShortcutToggleReplay.data();
        mpShortcutToggleReplay = new QShortcut(mKeySequenceToggleReplay, this);
        connect(mpShortcutToggleReplay.data(), &QShortcut::activated, this, &mudlet::slot_toggleReplay);
        dactionToggleReplay->setShortcut(QKeySequence());

        delete mpShortcutToggleLogging.data();
        mpShortcutToggleLogging = new QShortcut(mKeySequenceToggleLogging, this);
        connect(mpShortcutToggleLogging.data(), &QShortcut::activated, this, &mudlet::slot_toggleLogging);
        dactionToggleLogging->setShortcut(QKeySequence());

        delete mpShortcutToggleEmergencyStop.data();
        mpShortcutToggleEmergencyStop = new QShortcut(mKeySequenceToggleEmergencyStop, this);
        connect(mpShortcutToggleEmergencyStop.data(), &QShortcut::activated, this, &mudlet::slot_toggleEmergencyStop);
        dactionToggleEmergencyStop->setShortcut(QKeySequence());

        delete mpShortcutSilenceSpeech.data();
        mpShortcutSilenceSpeech = new QShortcut(mKeySequenceSilenceSpeech, this);
        connect(mpShortcutSilenceSpeech.data(), &QShortcut::activated, this, &mudlet::slot_toggleSpeechSilenced);
        dactionSilenceSpeech->setShortcut(QKeySequence());
    } else {
        // The menu is shown so tie the QKeySequences to the menu items and it
        // is those that will call the slots:

        // Because we are deleting the object that it points at
        // this will also clear() the shortcut pointer:
        delete mpShortcutTriggers.data();
        dactionScriptEditor->setShortcut(mKeySequenceTriggers);

        delete mpShortcutShowMap.data();
        dactionShowMap->setShortcut(mKeySequenceShowMap);

        delete mpShortcutInputLine.data();
        dactionInputLine->setShortcut(mKeySequenceInputLine);

        delete mpShortcutOptions.data();
        dactionOptions->setShortcut(mKeySequenceOptions);

        delete mpShortcutNotepad.data();
        dactionNotepad->setShortcut(mKeySequenceNotepad);

        delete mpShortcutPackages.data();
        dactionPackageManager->setShortcut(mKeySequencePackages);

        delete mpShortcutModules.data();
        dactionModuleManager->setShortcut(mKeySequenceModules);

        delete mpShortcutMultiView.data();
        dactionMultiView->setShortcut(mKeySequenceMultiView);

        delete mpShortcutMute.data();
        dactionMuteMedia->setShortcut(mKeySequenceMute);

        delete mpShortcutConnect.data();
        dactionConnect->setShortcut(mKeySequenceConnect);

        delete mpShortcutDisconnect.data();
        dactionDisconnect->setShortcut(mKeySequenceDisconnect);

        delete mpShortcutReconnect.data();
        dactionReconnect->setShortcut(mKeySequenceReconnect);

        delete mpShortcutCloseProfile.data();
        dactionCloseProfile->setShortcut(mKeySequenceCloseProfile);

        delete mpShortcutToggleTimeStamp.data();
        dactionToggleTimeStamp->setShortcut(mKeySequenceToggleTimeStamp);

        delete mpShortcutToggleReplay.data();
        dactionToggleReplay->setShortcut(mKeySequenceToggleReplay);

        delete mpShortcutToggleLogging.data();
        dactionToggleLogging->setShortcut(mKeySequenceToggleLogging);

        delete mpShortcutToggleEmergencyStop.data();
        dactionToggleEmergencyStop->setShortcut(mKeySequenceToggleEmergencyStop);

        delete mpShortcutSilenceSpeech.data();
        dactionSilenceSpeech->setShortcut(mKeySequenceSilenceSpeech);
    }
}

void mudlet::slot_showPreferencesDialog()
{
    showOptionsDialog(qsl("tab_general"));
}

void mudlet::slot_showHelpDialog()
{
    QDesktopServices::openUrl(QUrl("https://wiki.mudlet.org/w/Manual:Contents"));
}

void mudlet::slot_showUiTour()
{
    showUiTour(false);
}

void mudlet::showUiTour(const bool skipIntroStep)
{
    if (mpUiTour) {
        mpUiTour->raise();
        mpUiTour->setFocus();
        return;
    }
    mpUiTour = new TUiTour(this, skipIntroStep);
    connect(mpUiTour, &TUiTour::signal_tourFinished, this, &mudlet::slot_uiTourClosed);
    TUiTour::rememberShown();
    mpUiTour->start();
}

// Over a game's login the tour would take the keys of a name or password, and many games time a
// login out, so it waits for the player's lines and then a lull in the game's text
void mudlet::showUiTourOnceLoggedIn(Host* pHost)
{
    constexpr int linesBeforeTheTour = 3;
    auto* pLull = new QTimer(pHost);
    pLull->setSingleShot(true);
    pLull->setInterval(4s);
    auto linesSent = std::make_shared<int>(0);
    auto showTour = [this, pHost, pLull]() {
        pLull->deleteLater();
        // It may have been shown already: by this running twice, the Help menu or another profile
        if (!pHost->isClosingDown() && TUiTour::shouldShowOnFirstProfile()) {
            showUiTour(false);
        }
    };
    connect(pLull, &QTimer::timeout, this, showTour);
    auto restartLullOnceLoggedIn = [pLull, linesSent]() {
        if (*linesSent >= linesBeforeTheTour) {
            pLull->start();
        }
    };
    connect(pHost, &Host::signal_playerSentLine, pLull, [linesSent, restartLullOnceLoggedIn]() {
        ++*linesSent;
        restartLullOnceLoggedIn();
    });
    connect(pHost, &Host::signal_gameDataArrived, pLull, restartLullOnceLoggedIn);
    // Offline now, so there is no login left to get in the way of
    connect(&pHost->mTelnet, &cTelnet::signal_disconnected, pLull, showTour);
    connect(&pHost->mTelnet, &cTelnet::signal_connectingCalledOff, pLull, showTour);
    // A game that is never quiet, or a player who plays by keypad and macros, would otherwise hold the tour and
    // mudlet.uiTourPending for the whole session; typing hands over to the input line by now anyway
    QTimer::singleShot(90s, pLull, showTour);
}

// Covers every way the tour can go away: Finish, Skip and Esc all close it
void mudlet::slot_uiTourClosed(const bool completed)
{
    for (auto pHost : mHostManager) {
        pHost->getLuaInterpreter()->compileAndExecuteScript(qsl("if mudlet then mudlet.uiTourPending = false end"));
        TEvent event{};
        event.mArgumentList.append(qsl("sysUiTourFinished"));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        event.mArgumentList.append(completed ? qsl("1") : qsl("0"));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_BOOLEAN);
        pHost->raiseEvent(event);
    }
}

void mudlet::slot_showHelpDialogVideo()
{
    QDesktopServices::openUrl(QUrl("https://www.mudlet.org/media/"));
}

void mudlet::slot_showHelpDialogForum()
{
    QDesktopServices::openUrl(QUrl("https://forums.mudlet.org/"));
}

// This uses a web-based IRC server and is NOT profile specific and can always
// be enabled:
void mudlet::slot_showHelpDialogIrc()
{
    QDesktopServices::openUrl(QUrl("https://web.libera.chat/?channel=#mudlet"));
}

void mudlet::slot_mapper()
{
    Host* pHost = getActiveHost();

    if (!pHost) {
        return;
    }

    if (pHost->interceptMapperButton()) {
        return;
    }

    // An embedded mapper its script has hidden cannot be toggled into view, so the map dock stands in for it
    const auto pConsole = pHost->mainConsoleView();
    if (pConsole && pConsole->mpMapper && !pConsole->mapButtonTogglesEmbeddedMapper()) {
        slot_showMapperDialog();
        return;
    }

    pHost->showHideOrCreateMapper(true);
}

// The Toolbox map entry toggles the mapper, so its label has to say which way
// the next activation will take it. Computed as the menu opens rather than
// tracked on every path that can show or hide a mapper.
void mudlet::slot_updateShowMapActionText()
{
    Host* pHost = getActiveHost();
    if (pHost && pHost->mapperShown()) {
        //: Toolbox menu entry while the map is on screen - activating it hides the map
        dactionShowMap->setText(tr("Hide map"));
    } else {
        //: Toolbox menu entry while no map is on screen - activating it shows the map, creating it if need be
        dactionShowMap->setText(tr("Show map"));
    }
}

void mudlet::slot_showMapperDialog()
{
    Host* pHost = getActiveHost();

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

    const QString profileName = pHost->getName();
    const QString mapKey = qsl("map_%1").arg(profileName);

    // Close any existing map for this profile in detached windows first
    const auto& detachedWindows = getDetachedWindows();

    for (const auto& detachedWindow : detachedWindows) {
        if (detachedWindow) {
            auto detachedMapDock = detachedWindow->getDockWidget(mapKey);

            if (detachedMapDock && detachedMapDock->isVisible()) {
#if defined(DEBUG_WINDOW_HANDLING)
                qDebug() << "mudlet: Closing map in detached window for profile" << profileName << "to prevent conflicts";
#endif
                // Block signals to prevent user preference from being updated by system-initiated change
                detachedMapDock->blockSignals(true);
                detachedMapDock->setVisible(false);
                detachedMapDock->blockSignals(false);
            }
        }
    }

    // Check if we already have a main window dock widget for this profile
    QPointer<QDockWidget> existingMapDock = mMainWindowDockWidgetMap.value(mapKey);

    if (existingMapDock) {
        // Toggle visibility of existing mapper and update global reference
        bool newVisibility = !existingMapDock->isVisible();
        existingMapDock->setVisible(newVisibility);

        // Update mpCurrentMapDockWidget to point to the current profile's map if it's being shown
        if (newVisibility) {
            mpCurrentMapDockWidget = existingMapDock;

            // Ensure the map's active mapper points to our main window instance
            auto mapWidget = existingMapDock->widget();

            if (auto mainMapper = qobject_cast<dlgMapper*>(mapWidget)) {
                pMap->setMapper(mainMapper);
            }
        } else if (mpCurrentMapDockWidget == existingMapDock) {
            // If we're hiding the current map, clear the global reference and restore host's default mapper
            mpCurrentMapDockWidget = nullptr;

            // Restore the host's default mapper if it exists
            pHost->restoreOwnMapper();
        }

        return;
    }

    // A script-embedded mapper (Lua createMapper()/Geyser.Mapper) lives inside
    // the profile's own UI and is the only widget that map updates reach via
    // TMap::mpMapper; creating a competing dock here would steal that pointer
    // and leave the embedded mapper stale. Toggle the embedded one instead -
    // unless its script has hidden it at no size, when showing it shows nothing.
    // The dock below then draws the map until the script shows its mapper again,
    // and TMainConsole::createMapper() closes the dock.
    if (pHost->mainConsoleView() && pHost->mainConsoleView()->mapButtonTogglesEmbeddedMapper()) {
        pHost->showHideOrCreateMapper(true);
        return;
    }

    // If the host already has its default dock widget, hide it to avoid conflicts
    if (pHost->mainConsoleView() && pHost->mainConsoleView()->mpDockableMapWidget) {
        pHost->mainConsoleView()->mpDockableMapWidget->setVisible(false);
    }

    // Create a new docked mapper widget for this profile in the main window
    auto newMapDockWidget = new QDockWidget(tr("Map - %1").arg(profileName), this);
    newMapDockWidget->setObjectName(qsl("dockMap_%1_main").arg(profileName));
    newMapDockWidget->setAttribute(Qt::WA_ShowWithoutActivating);

    // Store the host's default mapper temporarily so we can restore it later
    QPointer<dlgMapper> hostMapper = pMap->mapper();

    // Create a new mapper instance for the main window's per-profile dock widget
    // We need to copy player room style details first
    pHost->getPlayerRoomStyleDetails(
            pMap->mPlayerRoomStyle, pMap->mPlayerRoomOuterDiameterPercentage, pMap->mPlayerRoomInnerDiameterPercentage, pMap->mPlayerRoomOuterColor, pMap->mPlayerRoomInnerColor);

    // Create the mapper dialog
    auto mainMapper = new dlgMapper(newMapDockWidget, pHost, pMap);
    mainMapper->setStyleSheet(pHost->mProfileStyleSheet);
    newMapDockWidget->setWidget(mainMapper);

    // CRITICAL: Set the map's active mapper to our main window instance
    // This ensures map updates go to our main window dock widget instead of the host's default
    pMap->setMapper(mainMapper);

    // Initialize the mapper
    if (pMap->mpRoomDB && !pMap->mpRoomDB->isEmpty()) {
        mainMapper->mp2dMap->init();
        mainMapper->updateAreaComboBox();
        mainMapper->resetAreaComboBoxToPlayerRoomArea();
        mainMapper->show();
    }

    growDockToSizeHintWhenShown(newMapDockWidget);
    // Add the dock widget to the main window
    addDockWidget(Qt::RightDockWidgetArea, newMapDockWidget);

    // Store reference in our map for cleanup and profile-specific access
    mMainWindowDockWidgetMap[mapKey] = newMapDockWidget;

    // Set user preference to true since we're initially showing this dock widget
    mMainWindowDockWidgetUserPreference[mapKey] = true;

    // Set global reference to the currently active map
    mpCurrentMapDockWidget = newMapDockWidget;

    // Connect to handle dock widget visibility changes
    connect(newMapDockWidget, &QDockWidget::visibilityChanged, this, [this, mapKey](bool visible) {
        auto mapDockWidget = mMainWindowDockWidgetMap.value(mapKey);

        if (!mapDockWidget) {
            return;
        }

        // Track user-initiated visibility changes - always update user preference
        // to ensure dock widget state is properly tracked regardless of which profile is active
        mMainWindowDockWidgetUserPreference[mapKey] = visible;
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "mudlet: User changed dock widget visibility for" << mapKey << "to" << visible;
#endif

        // Extract profile name from mapKey to safely look up objects
        QString profileName = mapKey;

        if (profileName.startsWith("map_")) {
            profileName = profileName.mid(4); // Remove "map_" prefix
        }

        // Safely get the host and map - they might be null during shutdown
        Host* pHost = getActiveHost();

        if (!pHost || pHost->getName() != profileName) {
            // Try to get the specific host for this profile
            pHost = mHostManager.getHost(profileName);

            if (!pHost) {
                return;
            }
        }

        auto pMap = pHost->mpMap.data();

        if (!pMap) {
            return;
        }

        if (!visible) {
            // If this is the currently active map dock, clear the global reference
            if (mpCurrentMapDockWidget == mapDockWidget) {
                mpCurrentMapDockWidget = nullptr;
            }

            // Restore the host's default mapper when hiding
            pHost->restoreOwnMapper();
        } else {
            // When showing, set this as the active mapper
            mpCurrentMapDockWidget = mapDockWidget;

            // Ensure the map's active mapper points to our main window instance
            auto mapWidget = mapDockWidget->widget();

            if (auto mainMapper = qobject_cast<dlgMapper*>(mapWidget)) {
                pMap->setMapper(mainMapper);
            }
        }

#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "mudlet: Main window map dock visibility changed for" << mapKey << "visible:" << visible;
#endif
    });

    // Show the dock widget
    newMapDockWidget->show();
}

void mudlet::slot_openMappingScriptsPage()
{
    QDesktopServices::openUrl(QUrl("https://forums.mudlet.org/search.php?keywords=mapping+script&terms=all&author=&sc=1&sf=titleonly&sr=topics&sk=t&sd=d&st=0&ch=400&t=0&submit=Search"));
}

void mudlet::slot_showAboutDialog()
{
    if (!mpAboutDlg) {
        mpAboutDlg = new dlgAboutDialog(this);
        mpAboutDlg->setAttribute(Qt::WA_DeleteOnClose);
    }

    mpAboutDlg->raise();
    mpAboutDlg->show();
}

void mudlet::slot_toggleTimeStamp()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    pHost->mainConsoleView()->timeStampButton->click();
}

void mudlet::slot_toggleReplay()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    pHost->mainConsoleView()->replayButton->click();
}

void mudlet::slot_toggleLogging()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    pHost->mainConsoleView()->logButton->click();
}

void mudlet::slot_toggleEmergencyStop()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    pHost->mainConsoleView()->emergencyStop->click();
}

void mudlet::slot_toggleSpeechSilenced()
{
    const bool silenced = !TLuaInterpreter::speechSilenced();
    TLuaInterpreter::setSpeechSilenced(silenced);
    dactionSilenceSpeech->setChecked(silenced);
    // Assertive, so the confirmation is not queued behind what the screen reader is still reading out
    if (silenced) {
        //: Spoken by the screen reader when the player turns "Silence speech" on
        announce(tr("Speech silenced"), qsl("importantall"), true);
    } else {
        //: Spoken by the screen reader when the player turns "Silence speech" off again
        announce(tr("Speech resumed"), qsl("importantall"), true);
    }
    emit signal_speechSilencedChanged(silenced);
}

void mudlet::slot_notes()
{
    Host* pHost = getActiveHost();

    if (!pHost) {
        return;
    }

    HostDialogs& dialogs = HostDialogs::of(pHost);
    dlgNotepad* pNotes = dialogs.mpNotePad;

    if (!pNotes) {
        dialogs.mpNotePad = new dlgNotepad(pHost);
        pNotes = dialogs.mpNotePad;

        pNotes->setWindowTitle(tr("%1 - notes").arg(pHost->getName()));
        pNotes->setWindowIcon(QIcon(qsl(":/icons/mudlet_notepad.png")));
        dialogs.mpNotePad->setStyleSheet(pHost->mProfileStyleSheet);

        // Set up focus restoration for the notepad
        setupNotepadFocusRestoration(pNotes);
    }

    pNotes->raise();
    pNotes->show();

    // Force reposition after showing, since notepad is a singleton per profile
    // that may restore its position after being shown
    Host* activeHost = getActiveHost();
    QWidget* activeConsole = activeHost ? activeHost->mainConsoleView() : nullptr;
    QWidget* referenceWidget = activeConsole ? activeConsole : this;
    widgetutils::forceRepositionDialogOnParentScreen(pNotes, referenceWidget);
}

void mudlet::slot_profileDiscord()
{
    Host* pHost = getActiveHost();
    QString invite;
    if (pHost) {
        invite = pHost->getDiscordInviteURL();
    }
    openWebPage(invite.isEmpty() ? mMudletDiscordInvite : invite);
}

void mudlet::slot_mudletDiscord()
{
    openWebPage(mMudletDiscordInvite);
}

void mudlet::updateDiscordNamedIcon()
{
    // Each detached window owns its own copy of these actions and shows its own
    // profile's game, so refreshing the main window's pair is not enough
    for (const auto& detachedWindow : std::as_const(mDetachedWindows)) {
        if (detachedWindow) {
            detachedWindow->updateDiscordNamedIcon();
        }
    }

    Host* pHost = getActiveHost();
    const QString gameName = pHost ? pHost->getDiscordGameName() : QString();
    const bool hasCustom = pHost && !pHost->getDiscordInviteURL().isEmpty();

    if (hasCustom) {
        const QString toolTip = utils::richText(gameDiscordToolTip(gameName).toHtmlEscaped());
        mpActionDiscord->setIconText(gameDiscordLabel(QFontMetrics(mpActionDiscord->font()).elidedText(gameName, Qt::ElideRight, 90)));
        mpActionDiscord->setToolTip(toolTip);
        dactionDiscord->setText(gameDiscordLabel(gameName));
        dactionDiscord->setToolTip(toolTip);
    } else {
        // Without an invite of the game's own the button opens Mudlet's server
        mpActionDiscord->setIconText(qsl("Discord"));
        // An empty tooltip falls back to the action's own text
        mpActionDiscord->setToolTip(QString());
    }

    if (mpActionMudletDiscord->isVisible() != hasCustom) {
        mpActionMudletDiscord->setVisible(hasCustom);
    }
    if (dactionDiscord->isVisible() != hasCustom) {
        dactionDiscord->setVisible(hasCustom);
    }
}

QString mudlet::gameDiscordLabel(const QString& gameName)
{
    if (gameName.isEmpty()) {
        //: Label of the Discord button and Help menu entry that open the Discord server of a game which has not given its name
        return tr("Game Discord");
    }
    //: Label of the Discord button and Help menu entry that open the game's own Discord server; %1 is the game's name
    return tr("%1 Discord").arg(addonLabel(gameName));
}

QString mudlet::gameDiscordToolTip(const QString& gameName)
{
    if (gameName.isEmpty()) {
        //: Tooltip of the Discord button and Help menu entry that open the Discord server of a game which has not given its name
        return tr("Open a link to the game's server on Discord");
    }
    //: Tooltip of the Discord button and Help menu entry that open the game's own Discord server; %1 is the game's name
    return tr("Open a link to the %1 server on Discord").arg(gameName);
}

void mudlet::slot_reconnect()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    pHost->mTelnet.reconnect();
    updateDetachedWindowToolbars();
    updateMainWindowTabIndicators();

    // Set up a timer to refresh tab indicators after a few seconds
    // This catches connection status changes that typically happen shortly after reconnection
    QTimer::singleShot(3s, this, &mudlet::slot_refreshTabIndicatorsDelayed);
}

void mudlet::slot_disconnect()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }
    pHost->mTelnet.disconnectIt();
    updateDetachedWindowToolbars();
    updateMainWindowTabIndicators();
}

void mudlet::slot_replay()
{
    Host* pHost = getActiveHost();
    if (!pHost) {
        return;
    }

    // Recordings always go to the profile's default log folder, never a custom log folder
    const QString startDir = MudletApp::getMudletPath(enums::profileReplayAndLogFilesPath, pHost->getName());

    //: File type filter in the dialog for choosing a replay to play back; keep "(*.dat)" untranslated
    const QString replayFilter = tr("Mudlet replays (*.dat)");
    const QString fileName = QFileDialog::getOpenFileName(this, tr("Select Replay"), startDir, replayFilter);
    if (fileName.isEmpty()) {
        // Cancel was hit in QFileDialog::getOpenFileName(...)
        return;
    }

    // No third argument causes error messages to be sent to pHost's main console:
    mHostManager.replay().load(pHost, fileName);
}

void mudlet::deleteProfileData(const QString& profile, const QString& item)
{
    if (!QFile::remove(MudletApp::getMudletPath(enums::profileDataItemPath, profile, item))) {
        qWarning() << "Couldn't delete profile data file" << item;
    }
}

void mudlet::startAutoLogin(const QStringList& cliProfiles, const bool offline)
{
    ++mProfileLoadsInProgress;
    const auto loadScope = qScopeGuard([this] {
        endProfileLoad();
    });
    QElapsedTimer timer;
    timer.start();

    QStringList hostList = QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    hostList += TGameDetails::keys();
    hostList << qsl("Mudlet self-test");
    hostList.removeDuplicates();
    int loadedProfiles = 0;

    for (const auto& requestedName : cliProfiles) {
        // Resolve the requested name to the canonically-cased profile so that
        // e.g. --profile="mY pRoFiLe" opens the "My Profile" directory. Matching
        // against hostList (rather than getCanonicalProfileName) also covers the
        // "Mudlet self-test" entry, which is not an on-disk or built-in profile.
        QString hostName;
        for (const auto& candidate : std::as_const(hostList)) {
            if (candidate.compare(requestedName, Qt::CaseInsensitive) == 0) {
                hostName = candidate;
                break;
            }
        }
        if (!hostName.isEmpty()) {
            QElapsedTimer timer;
            timer.start();
            doAutoLogin(hostName, offline);
            hostList.removeOne(hostName);
            loadedProfiles++;
            qDebug() << "Profile" << hostName << "loaded in" << timer.elapsed() / 1000.0 << "seconds";
        }
    }

    for (auto& hostName : hostList) {
        const QString val = MudletApp::readProfileData(hostName, qsl("autologin"));
        if (val.toInt() == Qt::Checked) {
            QElapsedTimer timer;
            timer.start();
            doAutoLogin(hostName, offline);
            loadedProfiles++;
            qDebug() << "Profile" << hostName << "loaded in" << timer.elapsed() / 1000.0 << "seconds";
        }
    }

    if (loadedProfiles == 0 && !mProcessingTelnetUri) {
        slot_showConnectionDialog();
    } else {
        qDebug() << "All" << loadedProfiles << "profiles loaded in" << timer.elapsed() / 1000.0 << "seconds";
    }
}

// Ensure the debug area is attached to at least one Host
void mudlet::attachDebugArea(const QString& hostname)
{
    if (smpDebugArea) {
        return;
    }

    smpDebugArea = new QMainWindow(nullptr);
    const auto pHost = mHostManager.getHost(hostname);
    smpDebugConsole = new TConsole(pHost, qsl("centralDebug"), TConsole::CentralDebugConsole);
    TDebug::setSink(smpDebugConsole.data());
    smpDebugConsole->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    smpDebugConsole->setWrapAt(100);
    smpDebugArea->setCentralWidget(smpDebugConsole);
    smpDebugArea->setWindowTitle(tr("Central Debug Console"));
    smpDebugArea->setWindowIcon(QIcon(qsl(":/icons/mudlet_debug.png")));

    // The pause state is global but the toolbar showing it is not, so a console left paused when its
    // profile closed would come back silently dead:
    TDebug::setPaused(false);
    TDebug::discardPausedMessages();

    // The filters get a row to themselves; the find bar is the console's own and floats over it.
    smpDebugFilterBar = new TDebugFilterBar(smpDebugArea);
    smpDebugArea->addToolBar(Qt::BottomToolBarArea, smpDebugFilterBar);

    auto consoleCloser = new TConsoleMonitor(smpDebugArea);
    smpDebugArea->installEventFilter(consoleCloser);

    QSize generalRule(QGuiApplication::primaryScreen()->availableSize());
    generalRule -= QSize(30, 30);
    smpDebugArea->resize(QSize(800, 600).boundedTo(generalRule));
    smpDebugArea->hide();
}

void mudlet::doAutoLogin(const QString& profile_name, const bool offline, const bool useTlsThisSession)
{
    if (profile_name.isEmpty()) {
        return;
    }

    if (mHostManager.hostLoaded(profile_name)) {
        qDebug() << "Profile" << profile_name << "already loaded, skipping duplicate autologin";
        return;
    }

    ++mProfileLoadsInProgress;
    const auto loadScope = qScopeGuard([this] {
        endProfileLoad();
    });
    Host* pHost = loadProfile(profile_name, !offline);
    // Set before slot_connectionDialogueFinished() dials
    if (pHost && useTlsThisSession) {
        pHost->mUseTlsThisSession = true;
    }

    slot_connectionDialogueFinished(profile_name, !offline);
    enableToolbarButtons();
}

// Find existing profile matching host and port
QString mudlet::findMatchingProfile(const QString& host, int port)
{
    QDir profilesDir(MudletApp::getMudletPath(enums::profilesPath));
    QStringList profileNames = profilesDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);

    profileNames += TGameDetails::keys();
    profileNames.removeDuplicates();

    QString matchedProfile;
    QDateTime latestTime;

    for (const auto& profileName : std::as_const(profileNames)) {
        QString profileHost = MudletApp::readProfileData(profileName, qsl("url"));
        QString profilePort = MudletApp::readProfileData(profileName, qsl("port"));
        // A catalog game's folder can lack either file, as showing the game in the connection dialog writes neither
        if (auto it = TGameDetails::findGame(profileName); it != TGameDetails::scmDefaultGames.end() && QFileInfo::exists(MudletApp::getMudletPath(enums::profileHomePath, profileName))) {
            if (profileHost.isEmpty()) {
                profileHost = (*it).hostUrl;
            }
            if (profilePort.isEmpty()) {
                profilePort = QString::number((*it).port);
            }
        }

        if (!profileHost.compare(host, Qt::CaseInsensitive) && profilePort.toInt() == port) {
            QString profilePath = MudletApp::getMudletPath(enums::profileHomePath, profileName);
            QFileInfo profileInfo(profilePath);

            if (matchedProfile.isEmpty() || profileInfo.lastModified() > latestTime) {
                matchedProfile = profileName;
                latestTime = profileInfo.lastModified();
            }
        }
    }

    if (!matchedProfile.isEmpty()) {
        qDebug() << "mudlet::findMatchingProfile() - Found matching profile:" << matchedProfile;
    }

    return matchedProfile;
}

// Create profile metadata for a telnet URI (does NOT call addHost —
// let doAutoLogin() → loadProfile() → slot_connectionDialogueFinished()
// handle the full initialization pipeline)
QString mudlet::createProfileForUri(const TelnetUriData& uriData)
{
    QString profileName = uriData.host;

    if (QHostAddress address; address.setAddress(profileName)) {
        // An IPv6 address's colons cannot be in a profile name, and an IPv4 address's first number alone says little.
        // A zone ID is free text that could hold "..", and names only a network interface on this computer.
        address.setScopeId(QString());
        profileName = address.toString();
        for (QChar& c : profileName) {
            if (!MudletApp::scmAllowedProfileNameChars.contains(c)) {
                c = QLatin1Char('-');
            }
        }
    } else if (const int dotIndex = profileName.indexOf('.'); dotIndex > 0) {
        profileName = profileName.left(dotIndex);
    }

    if (!profileName.isEmpty()) {
        profileName[0] = profileName[0].toUpper();
    }

    // Bounded loop to avoid hanging on unexpected collisions
    QString originalName = profileName;
    // A name whose removed profile's sign-in is still being deleted counts as taken: the new profile
    // would read that sign-in and send its token to whatever server this link names
    const auto taken = [this](const QString& name) {
        return profileExists(name) || dlgConnectionProfiles::signInRemovalPending(name);
    };
    for (int suffix = 2; suffix < 100 && taken(profileName); ++suffix) {
        profileName = qsl("%1-%2").arg(originalName).arg(suffix);
    }

    if (taken(profileName)) {
        qWarning() << "mudlet::createProfileForUri() - Could not find unique name for profile";
        return QString();
    }

    qDebug() << "mudlet::createProfileForUri() - Creating profile:" << profileName;

    MudletApp::writeProfileData(profileName, qsl("url"), uriData.host);
    MudletApp::writeProfileData(profileName, qsl("port"), QString::number(uriData.port));

    if (!uriData.username.isEmpty()) {
        MudletApp::writeProfileData(profileName, qsl("login"), uriData.username);
    }

    if (uriData.useTls) {
        MudletApp::writeProfileData(profileName, qsl("ssl_tsl"), QString::number(Qt::Checked));
    }

    return profileName;
}


// Main entry point for handling telnet:// and telnets:// URIs
void mudlet::handleTelnetUri(const QString& uri)
{
    // Set flag to prevent connection dialog from opening during this workflow
    mProcessingTelnetUri = true;

    if (uri.isEmpty()) {
        qDebug() << "mudlet::handleTelnetUri() - Called with empty URI";
        mProcessingTelnetUri = false;
        return;
    }

    qDebug() << "mudlet::handleTelnetUri() - Processing URI:" << QUrl(uri).toDisplayString(QUrl::RemoveUserInfo);

    auto uriData = parseTelnetUri(uri);
    if (!uriData) {
        qWarning() << "mudlet::handleTelnetUri() - Invalid telnet URI (credentials redacted)";
        mProcessingTelnetUri = false;
        slot_showConnectionDialog();
        return;
    }

    QString profileName = findMatchingProfile(uriData->host, uriData->port);

    if (profileName.isEmpty()) {
        profileName = createProfileForUri(*uriData);
        if (profileName.isEmpty()) {
            qWarning() << "mudlet::handleTelnetUri() - Failed to create profile";
            mProcessingTelnetUri = false;
            slot_showConnectionDialog();
            return;
        }
    } else if (uriData->useTls) {
        MudletApp::writeProfileData(profileName, qsl("ssl_tsl"), QString::number(Qt::Checked));
    }

    qDebug() << "mudlet::handleTelnetUri() - Auto-loading profile:" << profileName;
    // a telnet:// URI is an explicit request to connect, so --offline does not apply to it
    doAutoLogin(profileName, false);

    // doAutoLogin() skips a profile that is already open, which with --offline
    // leaves it loaded but never dialled, so the URI is honoured here instead.
    // A profile it just connected is past UnconnectedState by now.
    Host* pHost = mHostManager.getHost(profileName);
    if (pHost && pHost->mTelnet.getConnectionState() == QAbstractSocket::UnconnectedState) {
        pHost->mTelnet.connectIt(pHost->getUrl(), pHost->getPort());
    }

    // Reset flag after telnet:// or telnets:// URI processing is complete
    mProcessingTelnetUri = false;
}

// A game's link to a telnet:// or telnets:// address always asks first, as a saved profile for it logs in with its
// saved details. telnets:// uses TLS until the profile closes or dials elsewhere, and never changes a saved
// profile's own setting.
void mudlet::connectFromGameLink(const QString& uri)
{
    // The question's event loop runs further clicks on game links
    if (mGameLinkQuestionOpen) {
        return;
    }
    const auto uriData = parseTelnetUri(uri);
    if (!uriData) {
        return;
    }
#if defined(QT_NO_SSL)
    // Without TLS this would dial in plain text, and a saved profile would send its login over it
    if (uriData->useTls) {
        qWarning() << "mudlet::connectFromGameLink() - Mudlet is not configured for secure connections, ignoring:" << uri;
        return;
    }
#endif
    mGameLinkQuestionOpen = true;
    const auto questionDone = qScopeGuard([this] {
        mGameLinkQuestionOpen = false;
    });

    QString target = (uriData->host.contains(QLatin1Char(':')) ? qsl("[%1]:%2") : qsl("%1:%2")).arg(uriData->host, QString::number(uriData->port));
    // A Unicode host can look like another site's, so the name it really resolves as goes beside it
    const QString aceHost = QString::fromLatin1(QUrl::toAce(uriData->host));
    if (!aceHost.isEmpty() && aceHost.compare(uriData->host, Qt::CaseInsensitive) != 0) {
        target += qsl(" (%1)").arg(aceHost);
    }
    const QString address = UntrustedText::forTarget(target);
    QString profileName = findMatchingProfile(uriData->host, uriData->port);
    QString question;
    if (profileName.isEmpty()) {
        //: Asked when the player clicks a link from the game to a game's address, which may be the game being played; %1 is its host and port
        question = tr("Connect to %1?").arg(address);
    } else {
        //: Asked when the player clicks a link from the game to an address one of their profiles is for; %1 is its host and port, %2 the profile's name
        question = tr("Connect to %1 with your profile %2? It will log in with your saved details.").arg(address, profileName);
    }

    bool confirmed = false;
    if (mConfirmGameLink) {
        confirmed = mConfirmGameLink(question);
    } else {
        //: Title of the question asked when the player clicks a link from the game to a game's address
        QMessageBox box(QMessageBox::Question, tr("Connect to a game"), question, QMessageBox::Yes | QMessageBox::Cancel, this);
        box.setTextFormat(Qt::PlainText);
        box.setDefaultButton(QMessageBox::Cancel);
        confirmed = box.exec() == QMessageBox::Yes;
    }
    if (!confirmed) {
        return;
    }

    if (profileName.isEmpty()) {
        profileName = createProfileForUri(*uriData);
        if (profileName.isEmpty()) {
            return;
        }
    }

    if (Host* pHost = mHostManager.getHost(profileName)) {
        if (pHost->mTelnet.getConnectionState() == QAbstractSocket::UnconnectedState) {
            pHost->mUseTlsThisSession = uriData->useTls;
            pHost->mTelnet.connectIt(uriData->host, uriData->port);
        }
    } else {
        doAutoLogin(profileName, false, uriData->useTls);
    }
    restoreProfileFocus(profileName);
}

void mudlet::processEventLoopHack()
{
    QTimer::singleShot(1ms, this, &mudlet::slot_processEventLoopHackTimerRun);
}

void mudlet::slot_processEventLoopHackTimerRun()
{
    Host* pH = getActiveHost();
    if (!pH) {
        return;
    }
    pH->mainConsoleView()->refresh();
}

void mudlet::slot_connectionDialogueFinished(const QString& profile, bool connect)
{
    Host* pHost = mHostManager.getHost(profile);
    if (!pHost) {
        return;
    }
    ++mProfileLoadsInProgress;
    const auto loadScope = qScopeGuard([this] {
        endProfileLoad();
    });
    pHost->mIsProfileLoadingSequence = true;
    // The Host instance gets its TMainConsole here:
    addConsoleForNewHost(pHost);
    pHost->startProfileScripts();

    // Decided before packages install so their scripts can see the flag and
    // hold off on their own introductions until the tour is done - the
    // tutorial package does this
    const bool wantUiTour = TUiTour::shouldShowOnFirstProfile();
    if (wantUiTour) {
        pHost->getLuaInterpreter()->compileAndExecuteScript(qsl("mudlet = mudlet or {} mudlet.uiTourPending = true"));
    }

    // install default packages
    for (const auto& package : std::as_const(mPackagesToInstallList)) {
        pHost->installPackage(package, enums::PackageModuleType::Package);
    }

    mPackagesToInstallList.clear();

    pHost->loadMapAndConnect(connect);
    if (connect) {
        updateDetachedWindowToolbars();
    }
    // Offline, this reconciles the Connecting placeholder seeded in addConsoleForNewHost.
    updateMainWindowTabIndicators();

    // Bring main window to focus when the new profile loads
    show();
    raise();
    activateWindow();

    pHost->finishProfileLoad();
    emit signal_profileLoaded();

    if (wantUiTour) {
        // The tutorial profile greets new players itself, so skip the tour's
        // own welcome step there:
        const bool skipIntroStep = pHost->runsMudletTutorial();
        // give the freshly opened profile a moment to finish laying out before
        // the tour starts highlighting parts of it
        QTimer::singleShot(1s, this, [this, skipIntroStep, pHost = QPointer<Host>(pHost)]() {
            if (!skipIntroStep && pHost && pHost->mTelnet.getConnectionState() != QAbstractSocket::UnconnectedState) {
                showUiTourOnceLoggedIn(pHost);
                return;
            }
            showUiTour(skipIntroStep);
        });
    }
}

// Connected to and needed by the shortcut to trigger the menu or toolbar button
// action because it does not provide the checked state of the item to which the
// shortcut is associated:
void mudlet::slot_toggleMultiView()
{
    const bool newState = !mMultiView;
    slot_multiView(newState);
}

// Connected to a menu and toolbar button (but not a short-cut to one of them)
// as they provide their checked state directly:
void mudlet::slot_multiView(const bool state)
{
    // Ensure the state of both controls is updated to reflect the state of the
    // option:
    if (mpActionMultiView->isChecked() != state) {
        mpActionMultiView->setChecked(state);
    }
    if (dactionMultiView->isChecked() != state) {
        dactionMultiView->setChecked(state);
    }
    mMultiView = state;
    bool foundActiveHost = false;
    for (const auto& pHost : mHostManager) {
        auto console = pHost->mainConsoleView();
        if (!console) {
            continue;
        }

        // IMPORTANT: Only manage visibility for consoles in the main window
        // Consoles in detached windows should not be affected by main window multi-view logic
        const QString profileName = pHost->getName();
        if (mDetachedWindows.contains(profileName)) {
            // This console is in a detached window, skip it
            continue;
        }

        if (mpCurrentActiveHost && (&*mpCurrentActiveHost == &*pHost)) {
            // After switching the option off need to redraw the, now only, main
            // TConsole to be displayed for the currently active profile:
            foundActiveHost = true;
            console->show();
        } else if (mMultiView) {
            console->show();
        } else {
            console->hide();
        }
    }
    if (!foundActiveHost && mpTabBar->count()) {
        // If there IS at least one profile still active, but none of them WAS
        // the active one then make one (the first) the active one:
        slot_tabChanged(0);
    }
    // Every profile in the main window is now on show, so no tab there has text waiting unseen
    if (mMultiView) {
        for (int i = 0, total = mpTabBar->count(); i < total; ++i) {
            mpTabBar->clearActivity(i);
        }
    }
    updateProfileTabColumns();
}

// In multi-view each tab stands over its profile's console, as wide as the splitter has made it; otherwise, or with
// fewer than two consoles on show, the tabs share the bar
void mudlet::updateProfileTabColumns()
{
    if (!mpTabBar || !mpSplitter_profileContainer) {
        return;
    }
    QList<std::pair<QString, QRect>> columns;
    if (mMultiView) {
        for (int i = 0, total = mpSplitter_profileContainer->count(); i < total; ++i) {
            const QWidget* pConsole = mpSplitter_profileContainer->widget(i);
            const QString profileName = pConsole ? pConsole->property("HostName").toString() : QString();
            if (pConsole && !pConsole->isHidden() && mpTabBar->tabIndex(profileName) >= 0) {
                columns.append({profileName, pConsole->geometry()});
            }
        }
    }
    mpTabBar->setColumnWidths(TTabBar::columnWidthsFor(columns, mpSplitter_profileContainer->rect(), mpSplitter_profileContainer->layoutDirection()));
}

void mudlet::slot_muteSet(const bool apiNotGame, const bool muted)
{
    QAction* toolbarAction = apiNotGame ? mpActionMuteAPI.data() : mpActionMuteGame.data();
    QAction* menuAction = apiNotGame ? dactionMuteAPI : dactionMuteGame;
    if (toolbarAction->isChecked() != muted || menuAction->isChecked() != muted) {
        toolbarAction->setChecked(muted);
        menuAction->setChecked(muted);
    }

    if (apiNotGame) {
        toolbarAction->setText(muted ? tr("Unmute sounds from Mudlet (triggers, scripts, etc.)") : tr("Mute sounds from Mudlet (triggers, scripts, etc.)"));
    } else {
        toolbarAction->setText(muted ? tr("Unmute sounds from the game (MCMP, MSP)") : tr("Mute sounds from the game (MCMP, MSP)"));
    }

    // Action text is what menus read; the button's accessible name follows the action while its caption stays "Sound".
    const bool isMediaMuted = mHostManager.media().allMuted();
    mpActionMuteMedia->setText(isMediaMuted ? tr("Unmute all media") : tr("Mute all media"));
    mpActionMuteMedia->setChecked(isMediaMuted);
    dactionMuteMedia->setChecked(isMediaMuted);
    mpButtonMute->setChecked(isMediaMuted);
    //: Accessible name for the main toolbar button that mutes and unmutes all media
    mpButtonMute->setAccessibleName(isMediaMuted ? tr("Unmute all media") : tr("Mute all media"));
    mpButtonMute->setEnabled(true);

    // Notify when all media is muted or all media is unmuted. Helps if the shortcut is hit accidentally.
    if (isMediaMuted || mHostManager.media().noneMuted()) {
        QString message;

        for (auto pHost : mHostManager) {
            if (showMuteAllMediaTutorial()) {
                const QKeySequence* sequence = nullptr;
                if (auto it = pHost->profileShortcuts.find(qsl("Mute all media")); it != pHost->profileShortcuts.end()) {
                    sequence = it->second.get();
                }

                if (sequence && !sequence->toString().isEmpty()) {
                    const QString seq = sequence->toString(QKeySequence::NativeText);
                    message = isMediaMuted ? tr("[ INFO ]  - Mudlet and game sounds are muted. Use \"%1\" to unmute.").arg(seq)
                                           : tr("[ INFO ]  - Mudlet and game sounds are unmuted. Use \"%1\" to mute.").arg(seq);
                } else {
                    message = isMediaMuted ? tr("[ INFO ]  - Mudlet and game sounds are muted.") : tr("[ INFO ]  - Mudlet and game sounds are unmuted.");
                }

                pHost->postMessage(message);
                showedMuteAllMediaTutorial();
            }
        }
    }
}

// Called by the short-cut to the menu item that doesn't pass the checked state
// of the menu-item that it provides a short-cut to:
void mudlet::slot_toggleCompactInputLine()
{
    const bool newState = !dactionInputLine->isChecked();
    slot_compactInputLine(newState);
}

// Called by the menu-item's action itself, that DOES pass the checked state:
void mudlet::slot_compactInputLine(const bool state)
{
    // The setter runs the event handlers, which may close this profile, so the
    // host is held and re-checked rather than read off the member each time:
    QPointer<Host> pHost = mpCurrentActiveHost;
    // A main command line a script placed elsewhere comes back to the footer first, leaving the setting as it was
    if (pHost && pHost->consoleFrontend()->resetMainCommandLineGeometry()) {
        if (pHost) {
            dactionInputLine->setChecked(pHost->getCompactInputLine());
        }
        return;
    }
    if (pHost) {
        pHost->setCompactInputLine(state);
        // Make sure players don't get confused when accidentally hiding buttons.
        if (QKeySequence* shortcut = mpShortcutsManager->getSequence(qsl("Compact input line")); pHost && state && showCompactInputLineTutorial() && shortcut && !shortcut->isEmpty()) {
            //: Here %1 will be replaced with the keyboard shortcut, default is ALT+L.
            const QString infoMsg = tr("[ INFO ]  - Compact input line set. Press \"%1\" to show bottom-right buttons again.").arg(shortcut->toString(QKeySequence::NativeText));
            pHost->postMessage(infoMsg);
            showedCompactInputLineTutorial();
        }
    }
    // Ensure the menu item reflects the actual state - a handler of the event
    // the setter raised may have written the opposite value back:
    const bool held = pHost ? pHost->getCompactInputLine() : state;
    if (dactionInputLine->isChecked() != held) {
        dactionInputLine->setChecked(held);
    }
}

mudlet::~mudlet()
{
    // A profile's sysExitEvent below can pump the event loop during teardown.
    disconnect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &mudlet::queueSystemAppearanceUpdate);
    mPendingSystemColorScheme = Qt::ColorScheme::Unknown;

#ifdef INCLUDE_MCPSERVER
    // Stop taking requests before the rest of the teardown runs. ~TMCPServer does this too,
    // but only once this destructor body has finished.
    if (mpMCPServer) {
        mpMCPServer->stopServer();
        // Stale-only, as a second Mudlet instance may be the one the file describes.
        TMCPBridge::removeDiscoveryFileIfStale(MudletApp::getMudletPath(enums::mainPath));
    }
#endif
    // qGuiApp outlives this object, and the windows torn down below hand focus
    // around as they go. QObject only drops these connections once every member
    // is gone, so the focus handler would otherwise walk a destroyed command list.
    disconnect(qGuiApp, nullptr, this, nullptr);
    // Likewise the map docks: ~QWidget hides them as it closes the window, and
    // their visibilityChanged handlers read members that are gone by then.
    for (auto* pDockWidget : findChildren<QDockWidget*>()) {
        disconnect(pDockWidget, &QDockWidget::visibilityChanged, this, nullptr);
    }
    // And the speech bridge: mHostManager ends any session as it goes, and the title refresh that
    // triggers reads members destroyed before it
    if (auto* pSpeechBridge = TSpeechBridge::instance()) {
        disconnect(pSpeechBridge, nullptr, this, nullptr);
    }
    // And the replay, which a profile still replaying ends as mHostManager deletes it
    disconnect(&mHostManager.replay(), nullptr, this, nullptr);
    TSpellChecker::closeSharedDictionary();
    if (!mTranslatorsLoadedList.isEmpty()) {
        qDebug().nospace().noquote() << "mudlet::~mudlet() INFO - uninstalling translation...";
        QMutableListIterator<QPointer<QTranslator>> itTranslator(mTranslatorsLoadedList);
        itTranslator.toBack();
        while (itTranslator.hasPrevious()) {
            QPointer<QTranslator> const pTranslator = itTranslator.previous();
            if (pTranslator) {
                qApp->removeTranslator(pTranslator);
                itTranslator.remove();
                delete pTranslator;
            }
        }
    }

    saveDetachedWindowsGeometry();

    // While this window is whole and still the frontend, so that profileClosing() takes each profile's windows before
    // its Host, rather than mHostManager's destruction taking the Hosts and ~QMainWindow their windows after
    mHostManager.refuseNewProfiles();
    for (const auto& pHost : mHostManager.hostList()) {
        mHostManager.deleteHost(pHost->getName());
    }

    if (TAppFrontend::instance() == this) {
        TAppFrontend::viewDestroyed();
    }
    mudlet::smpSelf = nullptr;
}

void mudlet::slot_toggleFullScreenView()
{
    // Althoug this slot can be called from the button on the main toolbar or
    // the main menu bar there are other things that can change the full-screen
    // state outside of Mudlet!
    toggleFullScreen(this);
    // Update the controls to reflect the actual state - note that
    // QAction::setChecked(bool) won't cause excution loops as it doesn't
    // cause the QAction::triggered signal to be raised:
    dactionToggleFullScreen->setChecked(windowState() & Qt::WindowFullScreen);
    mpActionFullScreenView->setChecked(windowState() & Qt::WindowFullScreen);
}

#if defined(Q_OS_WINDOWS)
namespace {
// Leaving full screen for maximized, Qt's windows plugin moves the window to its normal frame before it maximizes it, which
// shows the small window for a moment. Moves and resizes are dropped until the maximize, and the last one is remembered.
class NormalFrameBlocker : public QAbstractNativeEventFilter
{
public:
    explicit NormalFrameBlocker(HWND hwnd)
    : mHwnd(hwnd)
    {
        qApp->installNativeEventFilter(this);
    }

    ~NormalFrameBlocker() override { qApp->removeNativeEventFilter(this); }
    Q_DISABLE_COPY_MOVE(NormalFrameBlocker)

    std::optional<RECT> blockedFrame() const { return mBlockedFrame; }

    // Application filters run before Qt and Windows handle the message, and lParam points at the WINDOWPOS that both then use
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override
    {
        Q_UNUSED(result)
        if (eventType != "windows_generic_MSG") {
            return false;
        }
        const auto* msg = static_cast<const MSG*>(message);
        // Windows sets WS_MAXIMIZE before it moves the window for the maximize, so that move goes through
        if (msg->hwnd != mHwnd || msg->message != WM_WINDOWPOSCHANGING || IsZoomed(mHwnd)) {
            return false;
        }
        auto* pWindowPos = reinterpret_cast<WINDOWPOS*>(msg->lParam);
        if (!(pWindowPos->flags & (SWP_NOMOVE | SWP_NOSIZE))) {
            // Qt's own move comes last and replaces any earlier one
            mBlockedFrame = RECT{pWindowPos->x, pWindowPos->y, pWindowPos->x + pWindowPos->cx, pWindowPos->y + pWindowPos->cy};
            pWindowPos->flags |= SWP_NOMOVE | SWP_NOSIZE;
        }
        return false;
    }

private:
    HWND mHwnd;
    std::optional<RECT> mBlockedFrame;
};

// The dropped moves leave the window at its full screen frame, and a maximize makes Windows store that frame as the one to restore to
void restoreNormalFrame(HWND hwnd, const RECT& frame)
{
    if (!IsZoomed(hwnd)) {
        SetWindowPos(hwnd, nullptr, frame.left, frame.top, frame.right - frame.left, frame.bottom - frame.top, SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(hwnd, &placement)) {
        return;
    }
    RECT normalFrame = frame;
    // rcNormalPosition counts from the work area rather than the screen, except for tool windows, as in Qt's windowPlacementOffset()
    if (!(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
        MONITORINFO monitorInfo{};
        monitorInfo.cbSize = sizeof(monitorInfo);
        if (GetMonitorInfoW(MonitorFromRect(&frame, MONITOR_DEFAULTTONEAREST), &monitorInfo)) {
            OffsetRect(&normalFrame, monitorInfo.rcMonitor.left - monitorInfo.rcWork.left, monitorInfo.rcMonitor.top - monitorInfo.rcWork.top);
        }
    }
    placement.rcNormalPosition = normalFrame;
    placement.showCmd = SW_SHOWMAXIMIZED;
    SetWindowPlacement(hwnd, &placement);
}

void leaveFullScreenForMaximized(QWidget* pWindow, const Qt::WindowStates newState)
{
    const auto hwnd = reinterpret_cast<HWND>(pWindow->winId());
    // Windows would otherwise animate each step
    BOOL transitionsDisabled = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &transitionsDisabled, sizeof(transitionsDisabled));
    std::optional<RECT> normalFrame;
    {
        NormalFrameBlocker blocker(hwnd);
        pWindow->setWindowState(newState);
        normalFrame = blocker.blockedFrame();
    }
    // Outside the blocker's scope, so the move in restoreNormalFrame() is not dropped
    if (normalFrame) {
        restoreNormalFrame(hwnd, *normalFrame);
    }
    transitionsDisabled = FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &transitionsDisabled, sizeof(transitionsDisabled));
}
} // namespace
#endif

// showNormal() would also drop a maximized state, so only the full-screen bit is flipped; Qt::WindowActive must never be
// passed to setWindowState()
void mudlet::toggleFullScreen(QWidget* pWindow)
{
    const Qt::WindowStates oldState = pWindow->windowState();
    const Qt::WindowStates newState = (oldState & ~Qt::WindowActive) ^ Qt::WindowFullScreen;
#if defined(Q_OS_WINDOWS)
    // Only the windows platform plugin gives winId() as an HWND; the tests run on the offscreen one
    if (QGuiApplication::platformName() == qsl("windows") && pWindow->isVisible() && (oldState & Qt::WindowFullScreen) && (oldState & Qt::WindowMaximized) && !(oldState & Qt::WindowMinimized)) {
        leaveFullScreenForMaximized(pWindow, newState);
        return;
    }
#endif
    pWindow->setWindowState(newState);
}

void mudlet::slot_windowStateChanged(const Qt::WindowStates newState)
{
    // Update the state of the button and the menu item to match the actual
    // state - if it doesn't match:
    if (mpActionFullScreenView->isChecked() != (newState & Qt::WindowFullScreen)) {
        mpActionFullScreenView->setChecked(newState & Qt::WindowFullScreen);
    }
    if (dactionToggleFullScreen->isChecked() != (newState & Qt::WindowFullScreen)) {
        dactionToggleFullScreen->setChecked(newState & Qt::WindowFullScreen);
    }
}

void mudlet::synchronizeToolBarVisibility(bool visible)
{
    if (!visible && !canHideToolBar()) {
        // Prevent lockout: hiding the toolbar when the menu bar never shows would leave
        // the user with no way to access settings. Callers should guard against this,
        // but this is a defensive check for any future call sites.
        qDebug() << "mudlet::synchronizeToolBarVisibility() - ignoring hide request; menu bar is set to visibleNever.";
        return;
    }

    // Update main window toolbar
    if (mpMainToolBar) {
        if (visible) {
            setToolBarVisibility(enums::visibleAlways);
        } else {
            setToolBarVisibility(enums::visibleNever);
        }

        if (mpActionToggleMainToolBar) {
            mpActionToggleMainToolBar->setChecked(visible);
        }
    }

    // The detached windows are not updated here: setToolBarVisibility() above
    // resolves to exactly this state and adjustToolBarVisibility() pushes it to
    // every one of them
}

void mudlet::slot_showTabContextMenu(const QPoint& position)
{
    // On the heap: a script can destroy this window while the menu is open
    auto* contextMenu = new QMenu(this);
    contextMenu->setAttribute(Qt::WA_DeleteOnClose);

    // Find which tab was right-clicked
    int tabIndex = -1;

    for (int i = 0; i < mpTabBar->count(); ++i) {
        if (mpTabBar->tabRect(i).contains(position)) {
            tabIndex = i;
            break;
        }
    }

    // Detaching is only offered while another tab would be left behind: detachTab() refuses to empty the
    // main window
    if (tabIndex >= 0 && mpTabBar->count() > 1) {
        const QString profileName = mpTabBar->tabData(tabIndex).toString();

        //: This is an item in the context menu shown when right-clicking a tab in Mudlet's main window. %1 is the name of the profile.
        QAction* detachTabAction = new QAction(tr("Detach Tab \"%1\"").arg(addonLabel(profileName)), contextMenu);
        detachTabAction->setIcon(QIcon(":/icons/window-new.png"));
        connect(detachTabAction, &QAction::triggered, this, [this, tabIndex]() {
            detachTab(tabIndex, std::nullopt);
        });

        contextMenu->addAction(detachTabAction);
        contextMenu->addSeparator();
    }

    //: Toggle action in the tab bar context menu to show/hide the main toolbar
    QAction* toggleToolbarAction = new QAction(tr("Main Toolbar"), contextMenu);
    toggleToolbarAction->setCheckable(true);
    toggleToolbarAction->setChecked(mpMainToolBar->isVisible());
    if (mpMainToolBar->isVisible() && !canHideToolBar()) {
        toggleToolbarAction->setEnabled(false);
    }
    connect(toggleToolbarAction, &QAction::triggered, this, &mudlet::slot_toolbarToggleActionTriggered);

    contextMenu->addAction(toggleToolbarAction);

    // Add connection indicator toggle
    QAction* connectionIndicatorToggleAction = new QAction(tr("Show Connection Indicators on Tabs"), contextMenu);
    connectionIndicatorToggleAction->setCheckable(true);
    connectionIndicatorToggleAction->setChecked(showTabConnectionIndicators());
    connect(connectionIndicatorToggleAction, &QAction::triggered, this, [this](bool checked) {
        setShowTabConnectionIndicators(checked);
    });
    contextMenu->addAction(connectionIndicatorToggleAction);

    contextMenu->addSeparator();

    // Show the context menu at the global position
    contextMenu->popup(mpTabBar->mapToGlobal(position));
}

void mudlet::slot_replayStarted()
{
    if (!mpMainToolBar || mpToolBarReplay) {
        return;
    }

    // Lock the replay button and menu item down until the replay is over
    mpActionReplay->setCheckable(true);
    mpActionReplay->setChecked(true);
    mpActionReplay->setEnabled(false);
    dactionReplay->setEnabled(false);
    mpActionReplay->setToolTip(utils::richText(tr("Cannot load a replay as one is already in progress in this or another profile.")));
    dactionReplay->setToolTip(mpActionReplay->toolTip());

    mpToolBarReplay = new QToolBar(this);
    // For the sheet's selector, and QMainWindow::saveState() needs an objectName
    mpToolBarReplay->setObjectName(qsl("mpToolBarReplay"));
    mpToolBarReplay->setIconSize(QSize(8 * mToolbarIconSize, 8 * mToolbarIconSize));
    mpToolBarReplay->setToolButtonStyle(mpMainToolBar->toolButtonStyle());

    mpLabelReplayTime = new QLabel(this);
    mpLabelReplayTime->setObjectName(qsl("replay_time_label"));
    mpActionReplayTime = mpToolBarReplay->addWidget(mpLabelReplayTime);

    //: Button on the replay toolbar that holds the replay where it is
    mpActionReplayPause = new QAction(tr("Pause"), this);
    mpActionReplayPause->setObjectName(qsl("replay_pause_action"));
    mpActionReplayPause->setCheckable(true);
    //: Tooltip on the replay toolbar's Pause button
    mpActionReplayPause->setToolTip(utils::richText(tr("Hold the replay where it is. It carries on from the same point when you resume.")));
    mpToolBarReplay->addAction(mpActionReplayPause);
    mpToolBarReplay->widgetForAction(mpActionReplayPause)->setObjectName(mpActionReplayPause->objectName());

    //: Button on the replay toolbar that ends the replay early
    mpActionReplayStop = new QAction(tr("Stop"), this);
    mpActionReplayStop->setObjectName(qsl("replay_stop_action"));
    //: Tooltip on the replay toolbar's Stop button
    mpActionReplayStop->setToolTip(utils::richText(tr("End the replay now, without playing the rest of it.")));
    mpToolBarReplay->addAction(mpActionReplayStop);
    mpToolBarReplay->widgetForAction(mpActionReplayStop)->setObjectName(mpActionReplayStop->objectName());

    mpActionReplaySpeedUp = new QAction(tr("Faster"), this);
    mpActionReplaySpeedUp->setObjectName(qsl("replay_speed_up_action"));
    mpActionReplaySpeedUp->setToolTip(utils::richText(tr("Replay each step with a shorter time interval between steps.")));
    mpToolBarReplay->addAction(mpActionReplaySpeedUp);
    mpToolBarReplay->widgetForAction(mpActionReplaySpeedUp)->setObjectName(mpActionReplaySpeedUp->objectName());

    mpActionReplaySpeedDown = new QAction(tr("Slower"), this);
    mpActionReplaySpeedDown->setObjectName(qsl("replay_speed_down_action"));
    mpActionReplaySpeedDown->setToolTip(utils::richText(tr("Replay each step with a longer time interval between steps.")));
    mpToolBarReplay->addAction(mpActionReplaySpeedDown);
    mpToolBarReplay->widgetForAction(mpActionReplaySpeedDown)->setObjectName(mpActionReplaySpeedDown->objectName());

    // Pause is checked while the replay is held, so its On glyph offers to resume
    mToolBarGlyphs.append({mpActionReplayPause, qsl(":/icons/toolbar-replay-pause.svg"), qsl(":/icons/toolbar-replay-resume.svg")});
    mToolBarGlyphs.append({mpActionReplayStop, qsl(":/icons/toolbar-replay-stop.svg"), QString()});
    mToolBarGlyphs.append({mpActionReplaySpeedUp, qsl(":/icons/toolbar-replay-faster.svg"), QString()});
    mToolBarGlyphs.append({mpActionReplaySpeedDown, qsl(":/icons/toolbar-replay-slower.svg"), QString()});
    restyleToolBarIcons();
    // Only once the bar's sheet is on, since its padding is part of the width
    fitReplayPauseButton();

    mpLabelReplaySpeedDisplay = new QLabel(this);
    mpActionSpeedDisplay = mpToolBarReplay->addWidget(mpLabelReplaySpeedDisplay);

    connect(mpActionReplayPause.data(), &QAction::toggled, this, &mudlet::slot_replayPauseToggled);
    connect(mpActionReplayStop.data(), &QAction::triggered, this, &mudlet::slot_replayStop);
    connect(mpActionReplaySpeedUp.data(), &QAction::triggered, &mHostManager.replay(), &MudletReplay::speedUp);
    connect(mpActionReplaySpeedDown.data(), &QAction::triggered, &mHostManager.replay(), &MudletReplay::speedDown);

    slot_replaySpeedChanged(mHostManager.replay().speed());

    mpTimerReplay = new QTimer(this);
    mpTimerReplay->setInterval(1s);
    mpTimerReplay->setSingleShot(false);
    connect(mpTimerReplay.data(), &QTimer::timeout, this, &mudlet::updateReplayTimeLabel);

    // As wide as the readout gets while paused: otherwise pausing pushes the
    // buttons along, and a second click meant for Resume lands on the label
    mpLabelReplayTime->setText(replayTimeLabelText(QTime(0, 0).toString(mTimeFormat), true));
    mpLabelReplayTime->setMinimumWidth(mpLabelReplayTime->sizeHint().width());
    updateReplayTimeLabel();

    mpLabelReplaySpeedDisplay->show();
    mpLabelReplayTime->show();

    insertToolBar(mpMainToolBar, mpToolBarReplay);

    mpToolBarReplay->show();
    mpTimerReplay->start();
}

void mudlet::updateReplayTimeLabel()
{
    // Callers can reach this after slot_replayOver() has taken the toolbar down -
    // the replay tick in particular keeps firing:
    if (!mpLabelReplayTime) {
        return;
    }

    // A replay can be quiet for long stretches, so read "held" from the profile, not the button, to report
    // what playback is actually doing:
    Host* pHost = mHostManager.replay().host();
    const bool paused = pHost && pHost->mTelnet.replayPaused();
    mpLabelReplayTime->setText(replayTimeLabelText(mHostManager.replay().elapsed().toString(mTimeFormat), paused));
    mpLabelReplayTime->show();
}

QString mudlet::replayTimeLabelText(const QString& time, const bool paused) const
{
    //: Elapsed time readout on the replay toolbar. %1 is the time itself
    QString text = tr("Time: %1").arg(time);
    if (paused) {
        //: Replaces the elapsed-time readout on the replay toolbar while the replay is held. %1 is the already translated and formatted "Time: ..." text, so do not add a time prefix of your own
        text = tr("%1 (paused)").arg(text);
    }
    return qsl("<font size=25><b>%1</b></font>").arg(text);
}

// As wide as it is while it reads Resume, or pausing pushes the buttons after it along
void mudlet::fitReplayPauseButton()
{
    QWidget* pauseButton = mpToolBarReplay->widgetForAction(mpActionReplayPause);
    const QString currentText = mpActionReplayPause->text();
    //: Button on the replay toolbar that lets a held replay carry on
    mpActionReplayPause->setText(tr("Resume"));
    const int resumeWidth = pauseButton->sizeHint().width();
    //: Button on the replay toolbar that holds the replay where it is
    mpActionReplayPause->setText(tr("Pause"));
    const int pauseWidth = pauseButton->sizeHint().width();
    mpActionReplayPause->setText(currentText);
    pauseButton->setMinimumWidth(std::max(resumeWidth, pauseWidth));
}

void mudlet::slot_replayPauseToggled(const bool paused)
{
    // Tell playback first, so that the readout below reports what it did:
    if (Host* pHost = mHostManager.replay().host()) {
        if (paused) {
            pHost->mTelnet.pauseReplay();
        } else {
            pHost->mTelnet.resumeReplay();
        }
    }

    if (mpActionReplayPause) {
        if (paused) {
            //: Button on the replay toolbar that lets a held replay carry on
            mpActionReplayPause->setText(tr("Resume"));
        } else {
            //: Button on the replay toolbar that holds the replay where it is
            mpActionReplayPause->setText(tr("Pause"));
        }
    }
    updateReplayTimeLabel();
}

void mudlet::slot_replayStop()
{
    if (Host* pHost = mHostManager.replay().host()) {
        // This ends up in slot_replayOver(), which is what takes this toolbar down:
        pHost->mTelnet.stopReplay();
    }
}

void mudlet::slot_replayOver()
{
    if ((!mpMainToolBar) || (!mpToolBarReplay)) {
        return;
    }

    disconnect(mpActionReplayPause.data(), &QAction::toggled, this, &mudlet::slot_replayPauseToggled);
    disconnect(mpActionReplayStop.data(), &QAction::triggered, this, &mudlet::slot_replayStop);
    disconnect(mpActionReplaySpeedUp.data(), &QAction::triggered, &mHostManager.replay(), &MudletReplay::speedUp);
    disconnect(mpActionReplaySpeedDown.data(), &QAction::triggered, &mHostManager.replay(), &MudletReplay::speedDown);
    mpToolBarReplay->removeAction(mpActionReplayPause);
    mpToolBarReplay->removeAction(mpActionReplayStop);
    mpToolBarReplay->removeAction(mpActionReplaySpeedUp);
    mpToolBarReplay->removeAction(mpActionReplaySpeedDown);
    mpToolBarReplay->removeAction(mpActionSpeedDisplay);
    // slot_replayStarted() appends these on every replay; left in they would dangle
    mToolBarGlyphs.removeIf([this](const uiDesign::ActionGlyph& glyph) {
        return glyph.pAction == mpActionReplayPause || glyph.pAction == mpActionReplayStop || glyph.pAction == mpActionReplaySpeedUp || glyph.pAction == mpActionReplaySpeedDown;
    });
    removeToolBar(mpToolBarReplay);
    mpActionReplayPause->deleteLater();
    mpActionReplayPause = nullptr;
    mpActionReplayStop->deleteLater();
    mpActionReplayStop = nullptr;
    mpActionReplaySpeedUp->deleteLater(); // Had previously omitted these, causing a resource leak!
    mpActionReplaySpeedUp = nullptr;
    mpActionReplaySpeedDown->deleteLater();
    mpActionReplaySpeedDown = nullptr;
    mpActionSpeedDisplay->deleteLater();
    mpActionSpeedDisplay = nullptr;
    mpActionReplayTime->deleteLater();
    mpActionReplayTime = nullptr;
    mpLabelReplaySpeedDisplay->deleteLater();
    mpLabelReplaySpeedDisplay = nullptr;
    mpLabelReplayTime->deleteLater();
    mpLabelReplayTime = nullptr;
    mpToolBarReplay->deleteLater();
    mpToolBarReplay = nullptr;
    // slot_replayStarted() makes a new one each time, so without this every replay
    // leaves another 1Hz timer running for the life of the application:
    mpTimerReplay->stop();
    mpTimerReplay->deleteLater();
    mpTimerReplay = nullptr;

    // Unlock/uncheck the replay button/menu item
    mpActionReplay->setChecked(false);
    mpActionReplay->setCheckable(false);
    mpActionReplay->setEnabled(true);
    dactionReplay->setEnabled(true);
    mpActionReplay->setToolTip(utils::richText(tr("Load a Mudlet replay.")));
    dactionReplay->setToolTip(mpActionReplay->toolTip());
}

void mudlet::slot_replaySpeedChanged(const int speed)
{
    if (mpLabelReplaySpeedDisplay) {
        mpLabelReplaySpeedDisplay->setText(qsl("<font size=25><b>%1</b></font>").arg(tr("Speed: X%1").arg(speed)));
        mpLabelReplaySpeedDisplay->show();
    }
    if (mpActionReplaySpeedUp) {
        mpActionReplaySpeedUp->setEnabled(speed < MudletReplay::scMaxSpeed);
    }
    if (mpActionReplaySpeedDown) {
        mpActionReplaySpeedDown->setEnabled(speed > MudletReplay::scMinSpeed);
    }
}

void mudlet::setEditorTextoptions(const bool isTabsAndSpacesToBeShown, const bool isLinesAndParagraphsToBeShown)
{
    mEditorTextOptions = QTextOption::Flags((isTabsAndSpacesToBeShown ? QTextOption::ShowTabsAndSpaces : QTextOption::Flag())
                                            | (isLinesAndParagraphsToBeShown ? QTextOption::ShowLineAndParagraphSeparators : QTextOption::Flag()));
    emit signal_editorTextOptionsChanged(mEditorTextOptions);
}

// Originally a slot_ but it does not actually need to be - Slysven
void mudlet::requestProfilesToReloadMaps(QList<QString> affectedProfiles, const QString& mapFileName)
{
    emit signal_profileMapReloadRequested(affectedProfiles, mapFileName);
}

//loads the luaFunctionList for use by the edbee Autocompleter
bool mudlet::loadLuaFunctionList(const QString& fileName)
{
    auto warn = [&fileName](const QString& reason) {
        qWarning().nospace().noquote() << "mudlet::loadLuaFunctionList() WARNING - \"" << fileName << "\" " << reason << ", so the script editors will offer no API autocompletion";
    };

    // A directory opens and reads as empty, which would otherwise be reported as an empty file
    if (QFileInfo(fileName).isDir()) {
        warn(qsl("is a directory, not a file"));
        return false;
    }

    auto jsonFile = QFile(fileName);
    if (!jsonFile.open(QFile::ReadOnly)) {
        warn(qsl("could not be opened (%1)").arg(jsonFile.errorString()));
        return false;
    }

    const QByteArray data = jsonFile.readAll();
    jsonFile.close();

    if (data.isEmpty()) {
        warn(qsl("is empty"));
        return false;
    }

    QJsonParseError parseError;
    auto json_doc = QJsonDocument::fromJson(data, &parseError);

    // Qt rejects a top-level scalar such as 42 here too, so this is not only malformed syntax
    if (json_doc.isNull()) {
        warn(qsl("could not be parsed as a JSON object: %1 at offset %2").arg(parseError.errorString(), QString::number(parseError.offset)));
        return false;
    }

    if (!json_doc.isObject()) {
        warn(qsl("holds a JSON array, not an object"));
        return false;
    }

    const QJsonObject json_obj = json_doc.object();

    if (json_obj.isEmpty()) {
        warn(qsl("lists no functions"));
        return false;
    }

    for (auto it = json_obj.constBegin(); it != json_obj.constEnd(); ++it) {
        if (!it.value().isString()) {
            warn(qsl("gives \"%1\" a description that is not a string").arg(it.key()));
            return false;
        }
    }

    mudlet::smLuaFunctionNames = json_obj.toVariantHash();

    return true;
}

// loads the needed edbee theme from disk for use
bool mudlet::loadEdbeeTheme(const QString& themeName, const QString& themeFile)
{
    auto edbee = edbee::Edbee::instance();
    auto themeManager = edbee->themeManager();

    // getMudletPath(...) needs the themeFile to determine if it is the
    // "default" which is stored in the resource file and not downloaded into
    // the cache:
    const QString themeLocation(MudletApp::getMudletPath(enums::editorWidgetThemePathFile, themeFile));
    auto result = themeManager->readThemeFile(themeLocation, themeName);
    if (result == nullptr) {
        qWarning() << themeManager->lastErrorMessage();
        return false;
    }

    return true;
}

// An editor given a theme name edbee does not hold falls back to its plain theme, and naming the same theme again
// once it is loaded does not re-apply it
bool mudlet::ensureEdbeeTheme(const QString& themeName, const QString& themeFile)
{
    return edbee::Edbee::instance()->themeManager()->theme(themeName) || loadEdbeeTheme(themeName, themeFile);
}

// Removes the normal click to activate "About Mudlet" action and moves it to a new menu, which is returned for the
// caller to add its own item to. Means to turn-off the hard coded popup delay in QActions provided by:
// https://stackoverflow.com/a/30126063/4805858
QMenu* mudlet::replaceAboutWithUpdateButton(const QString& toolTip)
{
    if (mpActionAboutWithUpdates) {
        // Back on the bar first: the new button goes before this action, and without it goes to the far end
        mpMainToolBar->insertAction(mpActionAboutWithUpdates, mpActionAbout);
        mpMainToolBar->removeAction(mpActionAboutWithUpdates);
    }

    // First change the existing button:
    if (!qApp->testAttribute(Qt::AA_DontShowIconsInMenus)) {
        restyleToolBarIcons();
    } else {
        mpActionAbout->setIcon(QIcon());
    }
    /*:
    Tooltip for About Mudlet sub-menu item and main toolbar button (or menu item if an update has changed that control to have a popup menu instead) (Used in multiple places -
    please ensure all have the same translation).
    */
    mpActionAbout->setToolTip(utils::richText(tr("About Mudlet version, creators, and license.")));

    // Create a new button (QActions actually turn into QToolButtons when they
    // are placed on a QToolBar - but we need to generate one ourselves so we
    // can modify the popupMode away from the delayed one that is hardwared into
    // the transmuted QAction-to-QToolButton ones):
    mpButtonAbout = new QToolButton();
    mpButtonAbout->setObjectName(qsl("aboutUpdateButton"));
    mpButtonAbout->setIcon(aboutUpdateIcon(uiDesign::themeTokens()));
    // Made with no parent, so it does not follow the bar's iconSizeChanged
    mpButtonAbout->setIconSize(mpMainToolBar->iconSize());
    mpButtonAbout->setToolTip(toolTip);
    //: Word on the main toolbar's About button while an update is waiting, in place of "About"; the button's menu still holds About
    mpButtonAbout->setText(tr("Update"));
    mpButtonAbout->setPopupMode(QToolButton::InstantPopup);
    // Now insert our new button after the current QAction/QToolButton
    mpActionAboutWithUpdates = mpMainToolBar->insertWidget(mpActionAbout, mpButtonAbout);
    // And quickly pull out the old QAction/QToolButton:
    mpMainToolBar->removeAction(mpActionAbout);

    // Create the new menu
    QMenu* pUpdateMenu = new QMenu();
    // Stuff the QAction/QToolButton we just pulled into the new menu
    pUpdateMenu->insertAction(nullptr, mpActionAbout);
    // Override the default hide tooltips state:
    pUpdateMenu->setToolTipsVisible(true);
    // Screw the menu onto the button
    mpButtonAbout->setMenu(pUpdateMenu);
    // And force the button to adopt the current style of the existing buttons
    // - it doesn't by default:
    mpButtonAbout->setToolButtonStyle(mpMainToolBar->toolButtonStyle());
    return pUpdateMenu;
}

#if defined(Q_OS_LINUX) && !defined(INCLUDE_UPDATER)
void mudlet::slot_newVersionInstalled(const QString& version)
{
    /*:
    Tooltip of the main toolbar's About button once the system's package manager has installed a newer Mudlet while this one runs.
    %1 is the installed version, %2 the running one, e.g. 5.1.0 and 5.0.2
    */
    QMenu* pUpdateMenu = replaceAboutWithUpdateButton(tr("<p>About Mudlet</p>"
                                                         "<p><i>Mudlet %1 has been installed; this is still %2.</i></p>")
                                                              .arg(version, QString(APP_VERSION) + MudletApp::buildSuffix()));
    //: Menu item shown once the system's package manager has installed a newer Mudlet while this one runs; choosing it closes Mudlet and starts the new one
    const QString restartText = tr("Update installed - restart to apply");
    pUpdateMenu->addAction(restartText, this, &mudlet::slot_restartIntoInstalledVersion);
    dactionUpdate->setText(restartText);
    dactionUpdate->setVisible(true);
    connect(dactionUpdate, &QAction::triggered, this, &mudlet::slot_restartIntoInstalledVersion, Qt::UniqueConnection);
}

void mudlet::slot_restartIntoInstalledVersion()
{
    forceClose();
    if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), QCoreApplication::arguments().mid(1))) {
        //: Title of the error shown when Mudlet could not start the newer version the system's package manager installed
        QMessageBox::critical(nullptr,
                              tr("Update Error"),
                              //: Error shown when Mudlet could not start the newer version the system's package manager installed
                              tr("Could not restart Mudlet after the update. Please start it manually."));
    }
}
#endif

#if defined(INCLUDE_UPDATER)
void mudlet::checkUpdatesOnStart()
{
    if (!qEnvironmentVariableIsSet("MUDLET_TEST_MODE") && (MudletApp::release() || MudletApp::publicTest() || qEnvironmentVariableIsSet("DEV_UPDATER"))) {
        // Doesn't check for updates during test runs.
        // Otherwise, try and create an updater (which checks for updates online) if
        // this is a release/public test version, or if you are testing Sparkle (env flag set).
        pUpdater->checkUpdatesOnStart();
    }
}

void mudlet::slot_manualUpdateCheck()
{
    pUpdater->manuallyCheckUpdates();
}

void mudlet::slot_updateCheckFailed(const QString& error)
{
    auto* pHost = getActiveHost();
    if (pHost && pHost->mainConsoleView()) {
        pHost->mainConsoleView()->printSystemMessage(tr("Update check failed. Error: %1\n").arg(error));
        return;
    }

    // An automatic update that keeps failing to install reports again on every twice-daily check
    if (mpUpdateFailedBox) {
        mpUpdateFailedBox->setText(error);
        return;
    }
    //: Title of the message box shown when checking for, downloading or installing a Mudlet update fails while no profile is open
    mpUpdateFailedBox = new QMessageBox(QMessageBox::Warning, tr("Update check failed"), error, QMessageBox::Ok, this);
    mpUpdateFailedBox->setAttribute(Qt::WA_DeleteOnClose);
    mpUpdateFailedBox->open();
}

void mudlet::slot_showFullChangelog()
{
    pUpdater->showFullChangelog();
}

void mudlet::slot_reportIssue()
{
    QDesktopServices::openUrl(QUrl(qsl("https://github.com/Mudlet/Mudlet/issues/new")));
}

// No count: GitHub keeps only the newest PTB and Sparkle reports none, so it would be wrong there
void mudlet::slot_updateAvailable()
{
    /*:
    This is the tooltip text for the 'About' Mudlet main toolbar button when it has been changed by adding a menu which now contains the original 'About Mudlet' action
    and a new one to access the manual update process
    */
    QMenu* pUpdateMenu = replaceAboutWithUpdateButton(tr("<p>About Mudlet</p>"
                                                         "<p><i>An update is now available!</i></p>"));
    //: Menu item that opens the update dialog, shown when a newer version of Mudlet is available
    auto pActionReview = pUpdateMenu->addAction(tr("Review update..."), this, &mudlet::slot_manualUpdateCheck);
    //: Tool-tip for the menu item that opens the update dialog, shown when a newer version of Mudlet is available
    pActionReview->setToolTip(utils::richText(tr("See what is new and install the update")));

    // The feed still lists an update that has been installed but not yet
    // restarted into, so later checks must not hide the restart prompt:
    if (mUpdateInstalled) {
        return;
    }
    //: Menu item that opens the update dialog, shown when a newer version of Mudlet is available
    dactionUpdate->setText(tr("Review update..."));
}

void mudlet::slot_updateInstalled()
{
// can't comment out method entirely as moc chokes on it, so leave a stub
#if !defined(Q_OS_MACOS)
    // disable existing functionality to show the updates window
    disconnect(dactionUpdate, &QAction::triggered, this, nullptr);

    // rejig to restart Mudlet instead. The updater owns the restart flow on
    // all platforms: on Windows the downloaded installer still has to run,
    // and everywhere the update dialog must be told not to reappear when the
    // last window closes, which would keep the old instance alive alongside
    // the restarted one:
    connect(dactionUpdate, &QAction::triggered, this, [this]() {
        pUpdater->slot_installOrRestartClicked(nullptr, QString());
    });
    dactionUpdate->setText(tr("Update installed - restart to apply"));
    mUpdateInstalled = true;
#endif // !Q_OS_MACOS
}

void mudlet::showChangelogIfUpdated()
{
    if (!pUpdater->shouldShowChangelog()) {
        return;
    }

    pUpdater->showChangelog();
}
#endif // INCLUDE_UPDATER

Host* mudlet::loadProfile(const QString& profile_name, const bool playOnline, const QString& saveFileName)
{
    ++mProfileLoadsInProgress;
    const auto loadScope = qScopeGuard([this] {
        endProfileLoad();
    });
    Host* pHost = mHostManager.getHost(profile_name);
    if (pHost) {
        if (playOnline) {
            // Session-only TLS belongs to the game a link or a secure port offer last dialled, which may not be the saved one
            if (!pHost->mTelnet.dialledProfilesGame()) {
                pHost->mUseTlsThisSession = false;
            }
            pHost->mTelnet.connectIt(pHost->getUrl(), pHost->getPort());
            updateDetachedWindowToolbars();
            updateMainWindowTabIndicators();
        }
        return pHost;
    }

    // load an old profile if there is any
    if (!mHostManager.addHost(profile_name, QString(), QString(), QString())) {
        return pHost;
    }
    pHost = mHostManager.getHost(profile_name);
    if (!pHost) {
        return pHost;
    }

    if (pHost->loadProfileSave(saveFileName)) {
        mudlet::self()->setupPreInstallPackages(pHost->getUrl().toLower(), profile_name, pHost->mAcceptServerGUI && pHost->mEnableGMCP);
    }

    emit signal_hostCreated(pHost, mHostManager.getHostCount());
    emit signal_adjustAccessibleNames();
    updateMultiViewControls();

    return pHost;
}

void mudlet::slot_newDataOnHost(const QString& hostName, const bool isLowerPriorityChange)
{
    // A detached profile's tab lives in its own window's tab bar, which shows
    // one profile at a time regardless of multiview:
    if (auto pDetachedWindow = mDetachedWindows.value(hostName)) {
        pDetachedWindow->markTabActivity(hostName, isLowerPriorityChange);
        return;
    }
    if (mMultiView) {
        // We do not need to mark tabs with activity if they are all on show anyhow:
        return;
    }
    Host* pHost = mHostManager.getHost(hostName);
    if (pHost && pHost != mpCurrentActiveHost) {
        mpTabBar->markActivity(hostName, isLowerPriorityChange);
    }
}

// Helper function to check if current version is >= specified version
// Returns true if current version is >= minVersion, false otherwise
bool mudlet::isVersionAtLeast(const QString& minVersion)
{
    const QString currentVersion = QString(APP_VERSION);

    // Parse version strings (format: major.minor.patch)
    const QStringList currentParts = currentVersion.split('.');
    const QStringList minParts = minVersion.split('.');

    // Ensure we have at least 3 parts for comparison
    auto getCurrentPart = [&currentParts](int index) -> int {
        return (index < currentParts.size()) ? currentParts[index].toInt() : 0;
    };

    auto getMinPart = [&minParts](int index) -> int {
        return (index < minParts.size()) ? minParts[index].toInt() : 0;
    };

    for (int i = 0; i < 3; ++i) {
        const int currentPart = getCurrentPart(i);
        const int minPart = getMinPart(i);

        if (currentPart > minPart) {
            return true;
        }
        if (currentPart < minPart) {
            return false;
        }
        // If equal, continue to next part
    }

    return true; // Versions are equal
}

void mudlet::setStorePasswordsSecurely(const bool storeSecurely)
{
    MudletApp::setStorePasswordsSecurely(storeSecurely);
}

bool mudlet::migratePasswordsToSecureStorage()
{
    if (!mProfilePasswordsToMigrate.isEmpty()) {
        qWarning() << "mudlet::migratePasswordsToSecureStorage() warning: password migration is already in progress, won't start another.";
        return false;
    }

    MudletApp::setStorePasswordsSecurely(true);

    const QStringList profiles = QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);

    bool anyMigrationNeeded = false;

    for (const auto& profile : profiles) {
        const auto password = MudletApp::readProfileData(profile, qsl("password"));
        if (!password.isEmpty()) {
            // Use CredentialManager to store the password securely
            if (CredentialManager::storeCredential(profile, "character", password)) {
                // Only remove from profile data if this version is >= 4.20.0
                // This prevents breaking compatibility with older Mudlet versions
                // that users may still have installed alongside development builds
                if (isVersionAtLeast(qsl("4.20.0"))) {
                    deleteProfileData(profile, qsl("password"));
                    qDebug().nospace().noquote() << "mudlet::migratePasswordsToSecureStorage() INFO - migrated password for profile \"" << profile
                                                 << "\" from old format and cleaned up legacy storage.";
                } else {
                    qDebug().nospace().noquote() << "mudlet::migratePasswordsToSecureStorage() INFO - migrated password for profile \"" << profile
                                                 << "\" from old format (legacy storage preserved for compatibility).";
                }
                anyMigrationNeeded = true;
            } else {
                qWarning().nospace().noquote() << "mudlet::migratePasswordsToSecureStorage() ERROR - could not migrate password for profile \"" << profile << "\".";
            }
        }
    }

    if (!anyMigrationNeeded) {
        qDebug() << "mudlet::migratePasswordsToSecureStorage() INFO - no passwords found in profile data files to migrate.";
    }

    // Always emit the signal (either immediately or after migrations complete)
    QTimer::singleShot(0ms, this, [this]() {
        emit signal_passwordsMigratedToSecure();
    });

    return anyMigrationNeeded;

    return true;
}

bool mudlet::migratePasswordsToProfileStorage()
{
    if (!mProfilePasswordsToMigrate.isEmpty()) {
        qWarning() << "mudlet::migratePasswordsToProfileStorage() WARNING - password migration is already in progress, so not starting a duplicate action.";
        return false;
    }
    MudletApp::setStorePasswordsSecurely(false);
    mPasswordsNotMigratedToProfiles.clear();

    mProfilePasswordsToMigrate = QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    migrateNextPasswordToProfile();

    return true;
}

// One profile at a time: QtKeychain runs one job at a time for the whole process, so lookups started together
// would each spend their deadline waiting on the reads of the profiles ahead of them
void mudlet::migrateNextPasswordToProfile()
{
    while (!mProfilePasswordsToMigrate.isEmpty()) {
        const QString profile = mProfilePasswordsToMigrate.constFirst();
        // Without a keychain to wait on a profile is done before this returns, and the loop starts the next
        // rather than every profile's finish nesting inside the one before
        mMigratingPasswordToProfile = true;
        migratePasswordToProfile(profile);
        mMigratingPasswordToProfile = false;
        if (mProfilePasswordsToMigrate.contains(profile)) {
            return;
        }
    }
    // Queued: with test or portable storage every lookup answers before the preferences have said one started
    QTimer::singleShot(0ms, this, [this]() {
        emit signal_passwordsMigratedToProfiles();
    });
}

void mudlet::migratePasswordToProfile(const QString& profile)
{
    auto* credManager = new CredentialManager(this);
    // The password is removed from every store once it is saved, the keychain entry it could not read included
    credManager->setStopAtUnreadableKeychainEntries(true);
    // EveryStore: the preference now names the profile, but the password is still wherever secure storage
    // put it, the keychain included, and this is the lookup that reads it there in the order secure storage does
    credManager->retrievePassword(
            profile,
            qsl("character"),
            [this, credManager, profile](bool success, QString password, const QString& errorMessage, CredentialManager::ReadOutcome outcome) {
                if (!success) {
                    // A missing keychain service is NothingStored here, so any other failure may leave a password behind
                    if (outcome != CredentialManager::ReadOutcome::NothingStored) {
                        qWarning().nospace().noquote() << "mudlet::migratePasswordsToProfileStorage() WARNING - could not read the saved password for profile \"" << profile
                                                       << "\", so it stays in secure storage: " << errorMessage;
                        mPasswordsNotMigratedToProfiles.append(profile);
                    }
                    // The stalled read stays first in QtKeychain's queue, so every later profile would wait out a deadline behind it
                    if (outcome == CredentialManager::ReadOutcome::TimedOut) {
                        for (const QString& waiting : std::as_const(mProfilePasswordsToMigrate)) {
                            if (waiting != profile) {
                                qWarning().nospace().noquote() << "mudlet::migratePasswordsToProfileStorage() WARNING - the keychain stopped answering, so the password for profile \"" << waiting
                                                               << "\" stays in secure storage.";
                                mPasswordsNotMigratedToProfiles.append(waiting);
                            }
                        }
                        mProfilePasswordsToMigrate = {profile};
                    }
                    credManager->deleteLater();
                    finishProfilePasswordMigration(profile);
                    return;
                }

                const bool saved = MudletApp::writeProfileData(profile, qsl("password"), password).first;
                SecureStringUtils::secureStringClear(password);
                // Only remove from secure storage once it is saved here, and only if this version is >= 4.20.0
                // This prevents breaking compatibility with older Mudlet versions
                if (!saved) {
                    qWarning().nospace().noquote() << "mudlet::migratePasswordsToProfileStorage() WARNING - could not migrate the password for profile \"" << profile
                                                   << "\", so it stays in secure storage.";
                    mPasswordsNotMigratedToProfiles.append(profile);
                } else if (!isVersionAtLeast(qsl("4.20.0"))) {
                    qDebug().nospace().noquote() << "mudlet::migratePasswordsToProfileStorage() INFO - migrated password for profile \"" << profile
                                                 << "\" to profile storage (secure storage preserved for compatibility).";
                } else {
                    credManager->removePassword(
                            profile,
                            qsl("character"),
                            [this, credManager, profile](bool removed, const QString& removalError) {
                                if (removed) {
                                    qDebug().nospace().noquote() << "mudlet::migratePasswordsToProfileStorage() INFO - migrated password for profile \"" << profile
                                                                 << "\" to profile storage and cleaned up secure storage.";
                                } else {
                                    qWarning().nospace().noquote() << "mudlet::migratePasswordsToProfileStorage() WARNING - migrated password for profile \"" << profile
                                                                   << "\" to profile storage, but could not remove it from secure storage: " << removalError;
                                    mPasswordsNotMigratedToProfiles.append(profile);
                                }
                                credManager->deleteLater();
                                finishProfilePasswordMigration(profile);
                            },
                            CredentialManager::StoreScope::EveryStore);
                    return;
                }
                credManager->deleteLater();
                finishProfilePasswordMigration(profile);
            },
            nullptr,
            nullptr,
            CredentialManager::StoreScope::EveryStore);
}

// Done with a profile only once its secure copy is gone too: a switch back meanwhile saves the password into the
// encrypted file, which that removal would then take with it
void mudlet::finishProfilePasswordMigration(const QString& profile)
{
    mProfilePasswordsToMigrate.removeAll(profile);
    if (!mMigratingPasswordToProfile) {
        migrateNextPasswordToProfile();
    }
}

void mudlet::slot_passwordMigratedToSecureStorage(QKeychain::Job* job)
{
    const auto profileName = job->property("profile").toString();
    const auto characterName = job->property("character").toString();

    if (job->error()) {
        const auto error = job->errorString();
        if (error != qsl("Entry not found") && error != qsl("No match")) {
            qWarning().nospace().noquote() << "mudlet::slot_passwordMigratedToSecureStorage(...) ERROR - could not migrate character password for \"" << characterName << "\" in profile \""
                                           << profileName << "\"; error was: " << error << ".";
        }
    } else {
        auto readJob = static_cast<QKeychain::ReadPasswordJob*>(job);
        const auto password = readJob->textData();

        // Store the password using CredentialManager
        CredentialManager::storeCredential(profileName, characterName, password);

        // Only delete from QtKeychain if this version is >= 4.20.0
        // This prevents breaking compatibility with older Mudlet versions
        if (isVersionAtLeast(qsl("4.20.0"))) {
            auto* deleteJob = new QKeychain::DeletePasswordJob(qsl("Mudlet profile"));
            deleteJob->setAutoDelete(true);
            deleteJob->setKey(characterName);
            deleteJob->setProperty("profile", profileName);
            deleteJob->setProperty("character", characterName);
            deleteJob->start();
            qDebug().nospace().noquote() << "mudlet::slot_passwordMigratedToSecureStorage() INFO - migrated character password for \"" << characterName << "\" in profile \"" << profileName
                                         << "\" and cleaned up legacy keychain storage.";
        } else {
            qDebug().nospace().noquote() << "mudlet::slot_passwordMigratedToSecureStorage() INFO - migrated character password for \"" << characterName << "\" in profile \"" << profileName
                                         << "\" (legacy keychain storage preserved for compatibility).";
        }
    }

    mCharacterPasswordsToMigrate.removeAll(qMakePair(profileName, characterName));
    job->deleteLater();

    if (mCharacterPasswordsToMigrate.isEmpty()) {
        emit signal_characterPasswordsMigrated();
    }
}

void mudlet::setColouredIcons(const bool state)
{
    if (mColouredIcons != state) {
        mColouredIcons = state;
        restyleToolBarIcons();
        emit signal_colouredIconsChanged(state);
    }
}

void mudlet::setShowMapAuditErrors(const bool state)
{
    if (TMap::smShowMapAuditErrors != state) {
        TMap::smShowMapAuditErrors = state;

        emit signal_showMapAuditErrorsChanged(state);
    }
}

void mudlet::setInvertMapZoom(const bool state)
{
    if (mInvertMapZoom != state) {
        mInvertMapZoom = state;
    }
}

void mudlet::setShowTabConnectionIndicators(const bool state)
{
    if (mShowTabConnectionIndicators == state) {
        return;
    }

    mShowTabConnectionIndicators = state;

    // Update all tab indicators immediately
    updateTabIndicators();

    // Update detached window tab indicators
    updateDetachedWindowTabIndicators();

    emit signal_showTabConnectionIndicatorsChanged(state);
}

void mudlet::setShowIconsOnMenu(const Qt::CheckState state)
{
    if (mShowIconsOnMenuCheckedState != state) {
        mShowIconsOnMenuCheckedState = state;

        switch (state) {
        case Qt::Unchecked:
            qApp->setAttribute(Qt::AA_DontShowIconsInMenus, true);
            break;
        case Qt::Checked:
            qApp->setAttribute(Qt::AA_DontShowIconsInMenus, false);
            break;
        case Qt::PartiallyChecked:
            qApp->setAttribute(Qt::AA_DontShowIconsInMenus, !mShowIconsOnMenuOriginally);
        }
        // Qt copies an action's icon into a native menu's item when the action changes, not when this attribute does
        restyleToolBarIcons();
#if defined(Q_OS_MACOS)
        syncMacMenuImageVisibility(this);
#endif

        emit signal_showIconsOnMenusChanged(state);
    }
}

bool mudlet::needsCustomDarkTheme()
{
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    return true;
#else
    return false;
#endif
}

void mudlet::setAppearance(const enums::Appearance state, const bool& loading)
{
    if (state == mAppearance && !loading) {
        return;
    }

    switch (state) {
    case enums::Appearance::dark:
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
        break;
    case enums::Appearance::light:
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
        break;
    case enums::Appearance::systemSetting:
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Unknown);
        break;
    }

    // Only read the scheme after the override above has been replaced -
    // before that, colorScheme() still reports the previous explicit
    // choice, so systemSetting would inherit it instead of the OS setting.
    const bool dark = state == enums::Appearance::dark || (state == enums::Appearance::systemSetting && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
    // The preference change already accounts for the current Qt scheme.
    mPendingSystemColorScheme = Qt::ColorScheme::Unknown;
    applyAppearance(state, dark);
}

void mudlet::queueSystemAppearanceUpdate(Qt::ColorScheme scheme)
{
    if (mAppearance != enums::Appearance::systemSetting || mIsGoingDown) {
        return;
    }

    // GNOME reports no preference, not light, when its dark style is switched off
    if (scheme == Qt::ColorScheme::Unknown) {
        scheme = Qt::ColorScheme::Light;
    }

    mPendingSystemColorScheme = scheme;
    if (mSystemAppearanceUpdateQueued || (scheme == Qt::ColorScheme::Dark) == MudletApp::darkMode()) {
        return;
    }

    // Qt still has the old palette when it emits colorSchemeChanged.
    mSystemAppearanceUpdateQueued = true;
    QMetaObject::invokeMethod(
            this,
            [this]() {
                mSystemAppearanceUpdateQueued = false;
                const auto pendingScheme = std::exchange(mPendingSystemColorScheme, Qt::ColorScheme::Unknown);
                if (mAppearance != enums::Appearance::systemSetting || mIsGoingDown || pendingScheme == Qt::ColorScheme::Unknown) {
                    return;
                }

                // Qt may have repolished widgets in an intermediate palette, even if the scheme has already flipped back.
                applyAppearance(enums::Appearance::systemSetting, pendingScheme == Qt::ColorScheme::Dark);
            },
            Qt::QueuedConnection);
}

void mudlet::applyAppearance(const enums::Appearance state, bool dark)
{
#if defined(Q_OS_MACOS)
    const bool schemeChanged = MudletApp::darkMode() != dark;
#endif
    MudletApp::setDarkMode(dark);

    if (needsCustomDarkTheme()) {
        if (dark) {
            // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks)
            qApp->setStyle(new DarkTheme);
        } else {
#if defined(Q_OS_MACOS) || defined(Q_OS_WINDOWS)
            // On the dark appearance's Fusion, as the platform style here sizes and spaces controls its own way and
            // every window would shift as the appearance changed; a style the player chose is kept instead
            const QString lightStyle = smStyleChosenByPlayer ? mDefaultStyle : qsl("Fusion");
#else
            const QString lightStyle = mDefaultStyle;
#endif
            // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks)
            qApp->setStyle(new MudletProxyStyle(lightStyle));
        }
    } else {
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks)
        qApp->setStyle(new MudletProxyStyle(mDefaultStyle));
    }

#if defined(Q_OS_MACOS)
    if (schemeChanged) {
        TConsole::refreshNativeScrollBarAppearance();
    }
#endif
    refreshTabBarsAfterStyleChange();

    mHostManager.changeAllHostColour(getActiveHost());
    restyleToolBarIcons();
    mAppearance = state;
    emit signal_appearanceChanged(state);

    // Preferences can save a pending choice and pair themes while handling the signal.
    for (const auto& pHost : mHostManager.hostList()) {
        if (const auto* pDialogs = HostDialogs::find(pHost.data()); pDialogs && pDialogs->mpEditorDialog) {
            pDialogs->mpEditorDialog->refreshEditorTheme();
        }
    }
}

void mudlet::setAppStyleSheet(const QString& styleSheet)
{
    qApp->setStyleSheet(styleSheet);
    // Not only on this window's StyleChange: for a sheet replacing another, Qt sends that before it repolishes the menus
    // whose palette the glyphs under the pointer are inked for
    restyleToolBarIcons();
    refreshTabBarsAfterStyleChange();
    emit signal_appStyleSheetChanged();
}

// Applying an appearance and Lua's setAppStyleSheet() can replace the
// application style object, and the tab bars miss the StyleChange
// broadcast both times (see TTabBar::refreshAfterApplicationStyleChange()).
void mudlet::refreshTabBarsAfterStyleChange()
{
    if (mpTabBar) {
        mpTabBar->refreshAfterApplicationStyleChange();
    }
    // mDetachedWindows is keyed by profile name, so a window hosting several
    // profiles appears once per profile - collect the unique windows first.
    QSet<TDetachedWindow*> uniqueDetachedWindows;
    for (const auto& pDetachedWindow : std::as_const(mDetachedWindows)) {
        if (pDetachedWindow) {
            uniqueDetachedWindows.insert(pDetachedWindow);
        }
    }
    for (TDetachedWindow* pDetachedWindow : uniqueDetachedWindows) {
        pDetachedWindow->refreshAfterApplicationStyleChange();
    }
}

void mudlet::setInterfaceLanguage(const QString& languageCode)
{
    if (MudletApp::getInterfaceLanguage() != languageCode) {
        MudletApp::setInterfaceLanguage(languageCode);
        mUserLocale = QLocale(languageCode);
        if (mUserLocale == QLocale::c()) {
            qWarning().nospace().noquote() << "mudlet::setInterfaceLanguage(\"" << languageCode
                                           << "\") WARNING - Unable to convert given language code to a recognised locale, reverting to the POSIX 'C' one.";
        } else {
#if QT_VERSION < QT_VERSION_CHECK(6, 2, 0)
            qDebug().nospace().noquote() << "mudlet::setInterfaceLanguage(\"" << languageCode << "\") INFO - switching to \"" << QLocale::languageToString(mUserLocale.language()) << " ("
                                         << QLocale::countryToString(mUserLocale.country()) << ")\" locale.";
#else
            qDebug().nospace().noquote() << "mudlet::setInterfaceLanguage(\"" << languageCode << "\") INFO - switching to \"" << QLocale::languageToString(mUserLocale.language()) << " ("
                                         << QLocale::territoryToString(mUserLocale.territory()) << ")\" locale.";
#endif
        }
        loadTranslators(languageCode);
        // For full dynamic language change support (no restart necessary) we
        // would also need a call here to do the same in this class that the
        // signal_guiLanguageChanged call will do in classes wired up to it
        // {run retranslateUi(), and regenerate (persistent) texts generated
        // within the Mudlet application code}...
        emit signal_guiLanguageChanged(languageCode);
    }
}

void mudlet::activateProfile(Host* pHost)
{
    QMap<QString, int> hostNameToTabMap;
    for (int i = 0, total = mpTabBar->count(); i < total; ++i) {
        hostNameToTabMap.insert(mpTabBar->tabData(i).toString(), i);
    }
    QString oldActiveHostName;
    if (mpCurrentActiveHost) {
        oldActiveHostName = mpCurrentActiveHost->getName();
    }

    if (!pHost || !pHost->mainConsoleView()) {
        // Ah, we do not seem to have a profile anymore:
        mpCurrentActiveHost = nullptr;
        // Nothing else to do if the host to activate doesn't exist
        return;
    }

    if (mpCurrentActiveHost && mpCurrentActiveHost == pHost) {
        // Nothing to do if the caller was the current foreground host, but on
        // the initial start up mpCurrentActiveHost WILL be a nullptr
        return;
    }

    const QString newActiveHostName{pHost->getName()};
    const int newActiveTabIndex = hostNameToTabMap.value(newActiveHostName, -1);

    if (mpCurrentActiveHost && mpCurrentActiveHost->mainConsoleView()) {
        // Tell the old profile that it is losing focus:
        TEvent focusLostEvent{};
        focusLostEvent.mArgumentList << QLatin1String("sysProfileFocusChangeEvent");
        // Boolean arguments are carried as "0" for false or "1" for true,
        // This is for the profile that is losing focus:
        focusLostEvent.mArgumentList << QLatin1String("0");
        focusLostEvent.mArgumentTypeList << ARGUMENT_TYPE_STRING << ARGUMENT_TYPE_BOOLEAN;
        mpCurrentActiveHost->raiseEvent(focusLostEvent);

        if (!mMultiView) {
            // Only hide the previous console if both profiles are in the same window context
            const QString oldProfileName = mpCurrentActiveHost->getName();
            const QString newProfileName = pHost->getName();

            // Check if both profiles are in main window (not detached)
            const bool oldInMainWindow = !mDetachedWindows.contains(oldProfileName);
            const bool newInMainWindow = !mDetachedWindows.contains(newProfileName);

            // Only hide the previous console if both are in the main window
            if (oldInMainWindow && newInMainWindow) {
                mpCurrentActiveHost->mainConsoleView()->hide();
            }
        }
    }

    // Need to change to the right tab without triggering slot_tabChanged(int)
    // as that might even be the caller of this method!
    if (newActiveTabIndex >= 0) {
        mpTabBar->blockSignals(true);
        mpTabBar->setCurrentIndex(newActiveTabIndex);
        mpTabBar->blockSignals(false);
    }

    // Reset the tab back to "normal" to undo the effect of it having its style
    // changed on new data:
    mpTabBar->clearActivity(newActiveTabIndex);

    mpCurrentActiveHost = pHost;

    // CRITICAL FIX: Handle console visibility properly for both multiview and single-view modes
    const QString currentProfileName = mpCurrentActiveHost->getName();
    const bool currentInMainWindow = !mDetachedWindows.contains(currentProfileName);

    if (currentInMainWindow && !mMultiView) {
        // Laid out before the console is shown, or it is shown first at the size the other profile's docks left it
        updateMainWindowDockWidgetVisibilityForProfile(currentProfileName);
        layout()->activate();
    }

    if (currentInMainWindow) {
        // Show the current console
        mpCurrentActiveHost->mainConsoleView()->show();
        mpCurrentActiveHost->mainConsoleView()->repaint();
        mpCurrentActiveHost->mainConsoleView()->refresh();
        // Defer subconsole refresh to allow Qt to fully process the show event
        // and update widget geometry before we try to recalculate screen dimensions
        QTimer::singleShot(0ms, mpCurrentActiveHost->mainConsoleView(), &TMainConsole::refreshSubconsoles);
        mpCurrentActiveHost->mainConsoleView()->mpCommandLine->repaint();

        // If NOT in multiview mode, hide all other consoles in the main window
        if (!mMultiView) {
            for (const auto& host : mHostManager) {
                if (host && host->mainConsoleView() && host.data() != mpCurrentActiveHost.data()) {
                    const QString otherProfileName = host->getName();
                    // Only hide if this console is also in the main window (not detached)
                    if (!mDetachedWindows.contains(otherProfileName)) {
                        host->mainConsoleView()->hide();
                    }
                }
            }
        }
    }

    // Regenerate the multi-view mode if it is enabled:
    reshowRequiredMainConsoles();

    refreshAddonPlacement();

    // Reset the styles to reflect those of the now active profile:
    setGlobalStyleSheet(mpCurrentActiveHost->mProfileStyleSheet);

    // Tell the new profile that it is gaining focus via a Mudlet event:
    TEvent focusGainedEvent{};
    focusGainedEvent.mArgumentList << QLatin1String("sysProfileFocusChangeEvent");
    focusGainedEvent.mArgumentList << QLatin1String("1");
    focusGainedEvent.mArgumentTypeList << ARGUMENT_TYPE_STRING << ARGUMENT_TYPE_BOOLEAN;
    mpCurrentActiveHost->raiseEvent(focusGainedEvent);

    // Tell the new profile's main window that it might be resize via a Qt event:
    const int x = mpCurrentActiveHost->mainConsoleView()->width();
    const int y = mpCurrentActiveHost->mainConsoleView()->height();
    const QSize s = QSize(x, y);
    QResizeEvent event(s, s);
    QApplication::sendEvent(mpCurrentActiveHost->mainConsoleView(), &event);

    // Defer command line height adjustment to ensure geometry is correct after profile switch.
    // When switching profiles, Qt widget geometry isn't updated until the event loop processes
    // show/hide events. Calling adjustHeight() immediately would use incorrect document width,
    // causing the input bar to have the wrong height.
    QTimer::singleShot(0ms, mpCurrentActiveHost->mainConsoleView()->mpCommandLine, &TCommandLine::adjustHeight);

    // Update the main application window title based on active profiles in main window
    updateMainWindowTitle();

    dactionInputLine->setChecked(mpCurrentActiveHost->getCompactInputLine());
    syncTimeStampAction();

    updateDiscordNamedIcon();

    updateMultiViewControls();

    // Deferred so widget geometry is finalised before NAWS is recalculated;
    // otherwise mScreenWidth hits its qMax(40, ...) floor and the server
    // pre-wraps output too narrowly. Receiver-form singleShot is safe if the
    // Host is destroyed first - do not change to a lambda.
    QTimer::singleShot(0ms, mpCurrentActiveHost.data(), &Host::updateDisplayDimensions);

    // Currently used to update the Discord Rich Presence
    emit signal_tabChanged(mpCurrentActiveHost->getName());
    // Currently used to assign the shortcuts for the activated profile:-
    emit signal_profileActivated(pHost, newActiveTabIndex);

    mpCurrentActiveHost->setFocusOnHostActiveCommandLine();

    mInstanceCoordinator->installPackagesToHost(mpCurrentActiveHost);
}

void mudlet::takeOwnershipOfInstanceCoordinator(std::unique_ptr<MudletInstanceCoordinator> instanceCoordinator)
{
    mInstanceCoordinator = std::move(instanceCoordinator);
}

MudletInstanceCoordinator* mudlet::getInstanceCoordinator()
{
    return mInstanceCoordinator.get();
}

void mudlet::setGlobalStyleSheet(const QString& styleSheet)
{
    mMainToolBarProfileStyleSheet = styleSheet;
    restyleMainToolBar();
    restyleToolBarIcons();
    mpTabBar->setStyleSheet(styleSheet);
}

void mudlet::registerBlinkClient()
{
    ++mBlinkClientCount;
    if (mBlinkClientCount == 1 && mpBlinkTimer && !mpBlinkTimer->isActive()) {
        mBlinkElapsedTimer.start();
        mpBlinkTimer->start();
    }
}

void mudlet::unregisterBlinkClient()
{
    if (mBlinkClientCount > 0) {
        --mBlinkClientCount;
    }
    if (mBlinkClientCount == 0 && mpBlinkTimer && mpBlinkTimer->isActive()) {
        mpBlinkTimer->stop();
        mBlinkTimeMs = 0.0;
        emit signal_blinkStateChanged();
    }
}

qreal mudlet::blinkPulseOpacity(bool isFastBlink) const
{
    return computeBlinkPulseOpacity(mBlinkTimeMs, isFastBlink);
}

qreal mudlet::computeBlinkPulseOpacity(qreal blinkTimeMs, bool isFastBlink)
{
    constexpr qreal minOpacity = 0.4;
    const qreal periodMs = isFastBlink ? 1000.0 : 2000.0;
    // Smooth cosine oscillation between minOpacity and 1.0,
    // approximating the ease-in-out feel of the CSS @keyframes used in HTML logs
    const qreal phase = std::fmod(blinkTimeMs, periodMs) / periodMs;
    return minOpacity + (1.0 - minOpacity) * 0.5 * (1.0 + std::cos(2.0 * M_PI * phase));
}

void mudlet::setupTrayIcon()
{
    mTrayIcon.setIcon(windowIcon());
    auto menu = new QMenu(this);
    auto hideTrayAction = new QAction(tr("Hide tray icon"), this);
    connect(hideTrayAction, &QAction::triggered, this, [=, this]() {
        mTrayIcon.hide();
    });
    menu->addAction(hideTrayAction);
    auto exitAction = new QAction(tr("Quit Mudlet"), this);
    connect(exitAction, &QAction::triggered, this, &mudlet::close);
    menu->addAction(exitAction);
    mTrayIcon.setContextMenu(menu);
}

void mudlet::slot_tabMoved(const int oldPos, const int newPos)
{
    const QStringList& tabNamesInOrder = mpTabBar->tabNames();
    const int itemsCount = mpSplitter_profileContainer->count();
    Q_ASSERT_X(itemsCount == tabNamesInOrder.count(), "mudlet::slot_tabMoved(...)", "mismatch in count of tabs and TMainConsoles");
    QMap<QString, QWidget*> widgetMap;
    // Gather the QWidget pointers for each TMainConsole and store them
    // against their profile name:
    for (int profileIndex = 0; profileIndex < itemsCount; ++profileIndex) {
        auto pWidget = mpSplitter_profileContainer->widget(profileIndex);
        if (pWidget) {
            auto name = pWidget->property("HostName").toString();
            widgetMap.insert(name, pWidget);
        } else {
            qWarning().nospace().noquote() << "mudlet::slot_tabMoved(" << oldPos << ", " << newPos << ") WARNING - nullptr for pointer to TMainConsole at 'profileIndex': " << profileIndex << ".";
        }
    }
    // Now go through all the names, pull the associated TMainConsoles from the
    // splitter and then re-add each of them at the end in turn - once we have
    // gone through them all it will mean that they are in the same order as the
    // tabs:
    for (const QString& wantedTabName : tabNamesInOrder) {
        mpSplitter_profileContainer->addWidget(widgetMap.value(wantedTabName));
    }
}

void mudlet::refreshTabBar()
{
    for (const auto& pHost : mHostManager) {
        const QString hostName = pHost->getName();

        if (TDebug::smDebugMode) {
            mpTabBar->applyPrefixToDisplayedText(hostName, TDebug::getTag(pHost.data()));
        } else {
            mpTabBar->applyPrefixToDisplayedText(hostName);
        }
    }

    // Also refresh all detached windows to ensure they show CDC identifiers
    for (const auto& detachedWindow : std::as_const(mDetachedWindows)) {
        if (detachedWindow) {
            detachedWindow->refreshTabBar();
        }
    }
}

//NOLINT(readability-convert-member-functions-to-static)
// doesn't make sense to make it static since it modifies a class variable
void mudlet::setupPreInstallPackages(const QString& gameUrl, const QString& profileName, const bool serverGuiAccepted)
{
    if (mSkipDefaultPackageInstall) {
        return;
    }
    mPackagesToInstallList = HostManager::defaultPackages(gameUrl, profileName, serverGuiAccepted);
}


void mudlet::alertUser(Host& host, int milliseconds)
{
    QApplication::alert(profileWindow(&host), milliseconds);
}

QWidget* mudlet::profileWindow(Host* pHost)
{
    TMainConsole* pConsole = pHost ? pHost->mainConsoleView() : nullptr;
    return pConsole ? pConsole->window() : this;
}

void mudlet::announce(const QString& text, const QString& processing, bool isPlain)
{
    QString textToAnnounce;
    if (isPlain) {
        textToAnnounce = text;
    } else {
        QTextDocument convertor;
        convertor.setHtml(text);
        textToAnnounce = convertor.toPlainText();
    }

    QAccessibleAnnouncementEvent event(this, textToAnnounce);

    // Set politeness based on processing parameter
    if (processing == QLatin1String("importantall") || processing == QLatin1String("importantmostrecent")) {
        event.setPoliteness(QAccessible::AnnouncementPoliteness::Assertive);
    } else {
        event.setPoliteness(QAccessible::AnnouncementPoliteness::Polite);
    }

    QAccessible::updateAccessibility(&event);
}

void mudlet::onlyShowProfiles(const QStringList& predefinedProfiles)
{
    // As we are processing argument(s) passed on the command line check in a
    // non-case sensitive manner:
    for (const QString& predefinedProfile : predefinedProfiles) {
        if (TGameDetails::keys().contains(predefinedProfile, Qt::CaseInsensitive)) {
            auto details = TGameDetails::findGame(predefinedProfile, Qt::CaseInsensitive);
            Q_ASSERT_X(details != TGameDetails::scmDefaultGames.constEnd(), "mudlet::onlyShowProfiles(const QStringList&)", "failed to find matching game after initial search said there was a match");
            mOnlyShownPredefinedProfiles.append((*details).name);
        }
        // Don't do anything if it was NOT found
    }
}

// gets the splash screen image to display
// flags releaseVersion and testVersion are passed as parameters since
// mudlet::self() might not be initialised yet at all times this function will be called
/*static*/ QImage mudlet::getSplashScreen(bool releaseVersion, bool testVersion)
{
#if defined(INCLUDE_VARIABLE_SPLASH_SCREEN)
    auto now = QDateTime::currentDateTime();
    // clang-format off
#if defined(DEBUG_EASTER_EGGS)
    if (bool layEasterEgg = (now.time().second() < 30); layEasterEgg) {
        // Only do it in the first half of any minute:
#else
    if (const bool layEasterEgg = (now.date().month() == 4
                        && now.date().day() == 1); layEasterEgg) {
#endif // ! DEBUG_EASTER_EGGS                                                                                                                                                                                \
        // clang-format on                                                                                                                                                                             \
        // Set to one more than the highest number Mudlet_splashscreen_other_NN.png:
        auto egg = QRandomGenerator::global()->bounded(24);
        if (egg) {
            auto eggFileName = qsl(":/splash/Mudlet_splashscreen_other_%1.png").arg(egg, 2, 10, QLatin1Char('0'));
            return QImage(eggFileName);
        }
        // For the zeroth case just rotate the picture 180 degrees:
        const QImage original(releaseVersion ? qsl(":/splash/Mudlet_splashscreen_main.png")
                              : testVersion  ? qsl(":/splash/Mudlet_splashscreen_ptb.png")
                                             : qsl(":/splash/Mudlet_splashscreen_development.png"));
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        return original.flipped(Qt::Horizontal | Qt::Vertical);
#else
        // Deprecated in 6.9 and due for removal in 6.13:
        return original.mirrored(true, true);
#endif
    }
    return QImage(releaseVersion ? qsl(":/splash/Mudlet_splashscreen_main.png") : testVersion ? qsl(":/splash/Mudlet_splashscreen_ptb.png") : qsl(":/splash/Mudlet_splashscreen_development.png"));
#else
    return QImage(qsl(":/splash/Mudlet_splashscreen_main.png"));
#endif // INCLUDE_VARIABLE_SPLASH_SCREEN
}

// The Lua interpreter cannot call mudlet::forceClose() directly as the latter
// will destroy the former before a direct call has completed which has bad
// effects (like the Lua API resetProfile() once did). Instead arrange for it
// to be done on the next Qt event loop iteration:
void mudlet::armForceClose()
{
    // A second close queued behind the first runs inside the first one's
    // profile save, which pumps events, while that is still tearing Hosts down
    if (mForceClosePending) {
        return;
    }
    mForceClosePending = true;
    QTimer::singleShot(0ms, this, [this]() {
        // Deferring by one event loop iteration is meant to land outside Lua,
        // but the pump runs the event loop from inside Lua, so it can land
        // right back in it. Retrying terminates: the pump is capped at 30s, a
        // profile's close ends once its save question is answered, and a dialog
        // once the player closes it.
        const auto retryLater = [this]() {
            QTimer::singleShot(50ms, this, [this]() {
                mForceClosePending = false;
                armForceClose();
            });
        };
        // Unlogged, as the player can leave a dialog open for a long time
        if (modalDialogBlocksClose()) {
            retryLater();
            return;
        }
        for (auto pHost : mHostManager) {
            // Once a wait, as a script's file dialog can stay open for a long time
            if (pHost->getLuaInterpreter()->pumpingEvents()) {
                if (!std::exchange(mForceCloseWaitReported, true)) {
                    qWarning() << "mudlet::armForceClose() - a nested event loop is running, waiting for it to finish";
                }
            } else if (pHost->waitingForProfileSave()) {
                if (!std::exchange(mForceCloseWaitReported, true)) {
                    qWarning() << "mudlet::armForceClose() - profile" << pHost->getName() << "is waiting for its save to finish, waiting for it";
                }
            } else {
                continue;
            }
            retryLater();
            return;
        }
        mForceCloseWaitReported = false;
        forceClose();
        // Not left set: closeEvent() can still refuse the close, and a later
        // closeMudlet() must then be able to ask again
        mForceClosePending = false;
    });
}

bool mudlet::showSplitscreenTutorial()
{
    return !experiencedMudletPlayer() && mScrollbackTutorialsShown < mScrollbackTutorialsMax;
}

void mudlet::showedSplitscreenTutorial()
{
    mScrollbackTutorialsShown++;
}

bool mudlet::showCompactInputLineTutorial()
{
    return !experiencedMudletPlayer() && mCompactInputLineTutorialsShown < mCompactInputLineTutorialsMax;
}

void mudlet::showedCompactInputLineTutorial()
{
    mCompactInputLineTutorialsShown++;
}

bool mudlet::showMuteAllMediaTutorial()
{
    return !experiencedMudletPlayer() && mMuteAllMediaTutorialsShown < mMuteAllMediaTutorialsMax;
}

void mudlet::showedMuteAllMediaTutorial()
{
    mMuteAllMediaTutorialsShown++;
}

bool mudlet::showCharacterModeWarning()
{
    return !experiencedMudletPlayer() && mCharacterModeWarningsShown < mCharacterModeWarningsMax;
}

void mudlet::showedCharacterModeWarning()
{
    mCharacterModeWarningsShown = std::min(mCharacterModeWarningsShown + 1, mCharacterModeWarningsMax);
}

static const QLatin1String settingsKeyFirstLaunch("firstLaunchDate");
static constexpr int experiencedPlayerMonths = 6;

static bool anyProfilesExist(const QString& profilesPath)
{
    const QDir profiles(profilesPath);
    if (!profiles.exists()) {
        return false;
    }
    if (!QFileInfo(profilesPath).isReadable()) {
        // Unlistable reads as empty, which would stamp an existing user with today as their first launch
        qWarning() << "anyProfilesExist() WARNING - the profiles directory exists but cannot be read:" << profilesPath
                   << "- assuming it holds profiles, so an existing user is not mistaken for a new one.";
        return true;
    }
    return !profiles.entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty();
}

// Settings count as well as profiles: someone who kept their Mudlet.ini but not
// their profiles is still not on their first run.
static bool mudletUsedBefore(const QSettings& settings, const QString& profilesPath)
{
    return anyProfilesExist(profilesPath) || !settings.allKeys().isEmpty();
}

// Called only from init(), before anything of this run has been written. Where
// there is a trace of earlier use the start date is unrecoverable - no timestamp
// survives Mudlet's own writes, nor a copy to another machine - so nothing is
// recorded and evaluateExperiencedPlayer() falls back.
/*static*/ void mudlet::rememberFirstLaunch(QSettings& settings, const QString& profilesPath, const QDateTime& now)
{
    // Not conditioned on the value parsing: re-recording would restart the clock today
    if (settings.contains(settingsKeyFirstLaunch) || mudletUsedBefore(settings, profilesPath)) {
        return;
    }

    settings.setValue(settingsKeyFirstLaunch, now.toUTC().toString(Qt::ISODate));
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        qWarning() << "mudlet::rememberFirstLaunch() WARNING - could not record the first launch date in" << settings.fileName() << "- QSettings status:" << settings.status()
                   << "- this installation will later be taken for an experienced user's.";
    }
}

/*static*/ bool mudlet::evaluateExperiencedPlayer(const QSettings& settings, const QString& profilesPath, const QDateTime& now)
{
    const QString recorded = settings.value(settingsKeyFirstLaunch).toString();
    const QDateTime firstLaunch = QDateTime::fromString(recorded, Qt::ISODate);
    if (firstLaunch.isValid()) {
        return firstLaunch <= now.addMonths(-experiencedPlayerMonths);
    }
    if (!recorded.isEmpty()) {
        qWarning().nospace().noquote() << "evaluateExperiencedPlayer() WARNING - \"" << settingsKeyFirstLaunch << "\" holds \"" << recorded
                                       << "\", which is not ISO 8601 - falling back to looking for signs of earlier use.";
    }

    // Erring towards 'experienced' is deliberate: interrupting a veteran with a
    // beginner tour is worse than a newcomer missing one.
    return mudletUsedBefore(settings, profilesPath);
}

bool mudlet::experiencedMudletPlayer()
{
    static std::optional<bool> cachedResult;
    if (cachedResult.has_value()) {
        return cachedResult.value();
    }

    const auto* settings = MudletApp::getQSettings();
    if (!settings) {
        // Not cached: a guess, and caching it would pin every gate for the process
        qWarning() << "mudlet::experiencedMudletPlayer() WARNING - called before setupConfig(), so assuming an experienced player and showing no first-run guidance.";
        return true;
    }

    cachedResult = evaluateExperiencedPlayer(*settings, MudletApp::getMudletPath(enums::profilesPath), QDateTime::currentDateTime());
    return cachedResult.value();
}

dlgTriggerEditor* mudlet::createMudletEditor()
{
    Host* pHost = getActiveHost();
    if (pHost == nullptr) {
        return nullptr;
    }

    return HostDialogs::editor(pHost);
}

// Getting a QWidget to emit a signal that normally comes from a QWindow;
// especially when QWidget::window() actually returns a QWidget* and not a
// QWindow* required an unexpected diversion into events, using code from:
// https://stackoverflow.com/a/62449220/4805858
void mudlet::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange) {
        restyleToolBarIcons();
    }

    if (event->type() == QEvent::WindowStateChange) {
        emit signal_windowStateChanged(windowState());
    } else if (event->type() == QEvent::ActivationChange) {
        // prevents ALT+TAB system switching auto refocusing to command line
        // remember the widget that had focus before deactivation to resume later
        if (isActiveWindow()) {
            // A closed profile's widgets are hidden, and outlive its Host until
            // their deferred deletion: focusing one then reaches the dead Host
            if (mpFocusWidgetBeforeDeactivate && mpFocusWidgetBeforeDeactivate->isVisible()) {
                mpFocusWidgetBeforeDeactivate->setFocus();
            }
            mpFocusWidgetBeforeDeactivate.clear();
        } else {
            mpFocusWidgetBeforeDeactivate = QApplication::focusWidget();
        }
        // Update window menu when window activation changes
        updateWindowMenu();
    }
    QWidget::changeEvent(event);
}

bool mudlet::profileExists(const QString& profileName)
{
    return !MudletApp::getCanonicalProfileName(profileName).isEmpty();
}

void mudlet::saveDetachedWindowsGeometry()
{
    for (const auto& detachedWindow : std::as_const(mDetachedWindows)) {
        if (detachedWindow) {
            detachedWindow->saveWindowGeometry();
        }
    }
}

void mudlet::slot_tabDetachRequested(int index, const QPoint& globalPos)
{
    detachTab(index, globalPos);
}

void mudlet::slot_tabReattachRequested(const QString& tabName, int insertIndex)
{
    reattachTab(tabName, insertIndex);
}

void mudlet::slot_detachedWindowClosed(const QString& profileName)
{
    // A window can still hold a tab for a profile closed some other way, and that name may since
    // belong to a profile reopened in another window, which this must not close
    auto pClosedWindow = qobject_cast<TDetachedWindow*>(sender());
    if (pClosedWindow && mDetachedWindows.value(profileName) == pClosedWindow) {
        mDetachedWindows.remove(profileName);

        // Update tab bar auto-hide behavior since detached windows changed
        updateMainWindowTabBarAutoHide();

        // Update multi-view controls including "Reattach detached windows" menu visibility
        updateMultiViewControls();

        // Update the window menu to reflect the removed window
        updateWindowMenu();

        // Update main window title in case the detached window was affecting it
        updateMainWindowTitle();

        // Properly close the host to avoid dangling connections
        closeHostOfClosedDetachedWindow(profileName);
    }
}

// Unlike the tab-close slots, the window and its bookkeeping are already gone by
// the time we get here, so dropping the close while the pump runs would leave
// the profile loaded with no way to reach it. Wait the pump out instead.
void mudlet::closeHostOfClosedDetachedWindow(const QString& profileName)
{
    Host* pHost = mHostManager.getHost(profileName);
    if (!pHost) {
        return;
    }

    if (pHost->waitingForProfileSave() || closeHeldOffByEventPump(pHost)) {
        QTimer::singleShot(50ms, this, [this, profileName]() {
            closeHostOfClosedDetachedWindow(profileName);
        });
        return;
    }

    if (pHost->requestClose()) {
        QTimer::singleShot(0ms, this, [this, profileName] {
            closeHost(profileName);
            // Check to see if there are any profiles left...
            if (!mHostManager.getHostCount() && !mIsGoingDown) {
                disableToolbarButtons();
                slot_showConnectionDialog();
                setWindowTitle(MudletApp::scmVersion());
            }
        });
    }
}

void mudlet::detachTab(int tabIndex, std::optional<QPoint> position)
{
    // The main window keeps at least one tab. Every detach route comes through here, so this is the one
    // place the rule has to hold
    if (tabIndex < 0 || tabIndex >= mpTabBar->count() || mpTabBar->count() < 2) {
        return;
    }

    const QString profileName = mpTabBar->tabData(tabIndex).toString();
    Host* pHost = mHostManager.getHost(profileName);

    if (!pHost || !pHost->mainConsoleView()) {
        return;
    }

    // Remove console from the main window
    TMainConsole* console = removeConsoleFromSplitter(profileName);
    if (!console) {
        return;
    }

    // Handle main window tab selection before removing the tab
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

    syncMainTabOrder();
    // Remove tab from main window tab bar since it will be in the detached window
    mpTabBar->removeTab(tabIndex);

    // Set the new selected tab if there are remaining tabs
    if (newSelectedIndex >= 0 && newSelectedIndex < mpTabBar->count()) {
        mpTabBar->setCurrentIndex(newSelectedIndex);

        // Force tab change logic to run for the newly selected tab
        slot_tabChanged(newSelectedIndex);

        // Force tab bar repaint
        mpTabBar->update();
        mpTabBar->repaint();
    }

    // Create detached window with toolbar state inherited from main window
    bool toolbarVisible = (mpMainToolBar && mpMainToolBar->isVisible());
    auto detachedWindow = new TDetachedWindow(profileName, console, toolbarVisible);
    detachedWindow->setMenuBarVisibility(controlShouldBeVisible(mMenuBarVisibility));
    mDetachedWindows.insert(profileName, detachedWindow);

    // Transfer any dock widgets from the main window to the detached window
    transferDockWidgetToDetachedWindow(profileName, detachedWindow);

    // Connect signals
    connect(detachedWindow, &TDetachedWindow::reattachRequested, this, [this](const QString& profileName) {
        slot_tabReattachRequested(profileName, mainTabSlotFor(profileName));
    });
    connect(detachedWindow, &TDetachedWindow::windowClosed, this, &mudlet::slot_detachedWindowClosed);
    connect(detachedWindow, &TDetachedWindow::profileDetachToWindowRequested, this, &mudlet::slot_profileDetachToWindow);

    // Initialize the toolbar for this profile
    if (pHost) {
        detachedWindow->updateToolbarForProfile(pHost);
    }

    detachedWindow->show();
    // No position, as from the tab's context menu, keeps the geometry TDetachedWindow restored or centred.
    // A drop is kept on its screen, so one near an edge cannot put the window or its title bar off it. After show(),
    // where most platforms know the frame's decorations; X11 may not have them yet, which can only leave a window a
    // title bar's height too low.
    if (position) {
        QPoint topLeft = *position - QPoint(50, 25);
        // A point between screens of different scales can be on none of them
        const QScreen* pScreen = QGuiApplication::screenAt(*position);
        if (!pScreen) {
            pScreen = screen();
        }
        if (pScreen) {
            const QRect available = pScreen->availableGeometry();
            const QSize frame = detachedWindow->frameGeometry().size();
            topLeft.setX(std::max(available.left(), std::min(topLeft.x(), available.x() + available.width() - frame.width())));
            topLeft.setY(std::max(available.top(), std::min(topLeft.y(), available.y() + available.height() - frame.height())));
        }
        detachedWindow->move(topLeft);
    }
    detachedWindow->raise();
    detachedWindow->activateWindow();

    // When a tab is left selected above, its slot_tabChanged() leaves
    // Host::setFocusOnHostActiveCommandLine()'s zero-timer queued, and that
    // activates the main window - undoing the activateWindow() just above the
    // moment control returns to the event loop. Ours is queued later so it runs
    // later; the 10ms and 50ms retries behind it only setFocus(), which cannot
    // activate an inactive window.
    QTimer::singleShot(0ms, detachedWindow, [detachedWindow, pDetachedHost = QPointer<Host>(pHost)]() {
        detachedWindow->raise();
        detachedWindow->activateWindow();
        if (pDetachedHost && pDetachedHost->mainConsoleView()) {
            // Without this no command line in the new window has the keyboard. User windows do not
            // move with the profile, and focusing a command line in one would take the keyboard away
            pDetachedHost->mainConsoleView()->focusActiveCommandLine(detachedWindow);
        }
    });

    // Update multi-view controls
    updateMultiViewControls();

    // When a tab is detached, the remaining tabs might temporarily be in MultiView
    // even if MultiView is disabled. Force the correct state based on mMultiView setting.
    if (!mMultiView && mpTabBar->count() > 0) {
        // Get the currently active profile after the detach operation
        const int currentTabIndex = mpTabBar->currentIndex();
        if (currentTabIndex >= 0) {
            const QString currentProfileName = mpTabBar->tabData(currentTabIndex).toString();
            Host* currentHost = mHostManager.getHost(currentProfileName);

            if (currentHost) {
                // Hide all other consoles in the main window (not detached)
                for (const auto& host : mHostManager) {
                    if (host && host->mainConsoleView() && host.data() != currentHost) {
                        const QString otherProfileName = host->getName();
                        // Only hide consoles that are in the main window (not detached)
                        if (!mDetachedWindows.contains(otherProfileName)) {
                            host->mainConsoleView()->hide();
                        }
                    }
                }
                // Ensure the current console is visible
                if (currentHost->mainConsoleView()) {
                    currentHost->mainConsoleView()->show();
                    currentHost->mainConsoleView()->update();
                    currentHost->mainConsoleView()->repaint();
                }
            }
        }
    }

    // Update tab bar auto-hide behavior since we now have detached windows
    updateMainWindowTabBarAutoHide();

    // Update the window menu to reflect the new detached window
    updateWindowMenu();

    // Update main window toolbar state since we may have no more tabs
    updateMainWindowToolbarState();

    // Update main window title to reflect changed tab state
    updateMainWindowTitle();

    // Asked for here because the window was built with the profile already in
    // its map, so TDetachedWindow::addProfile() - which would otherwise cover
    // this - is never called on the way out.
    refreshAddonPlacement();

    // Only show connection dialog if there are no profiles loaded anywhere,
    // not just when the main window is empty (profiles might be in detached windows)
    if (mpTabBar->count() == 0 && mHostManager.getHostCount() == 0 && !mIsGoingDown) {
        disableToolbarButtons();
        slot_showConnectionDialog();
    }
}

void mudlet::reattachTab(const QString& profileName, int insertIndex)
{
    // Make a copy of the profile name to avoid use-after-free if the window gets deleted
    const QString safeProfileName = profileName;

    if (!mDetachedWindows.contains(safeProfileName)) {
        return;
    }

    TDetachedWindow* detachedWindow = mDetachedWindows.value(safeProfileName);
    TMainConsole* console = detachedWindow->getConsole(safeProfileName);

    if (!console) {
        return;
    }

    // Only set the reattaching flag if this is the last profile in the window
    // (which means the window will be closed after this reattachment)
    if (detachedWindow->getProfileCount() <= 1) {
        detachedWindow->setReattaching(true);
    }

    // heck if main window splitter already contains a console for this profile
    for (int i = 0; i < mpSplitter_profileContainer->count(); ++i) {
        QWidget* widget = mpSplitter_profileContainer->widget(i);

        if (auto* existingConsole = qobject_cast<TMainConsole*>(widget)) {
            if (existingConsole->objectName() == safeProfileName) {
                qWarning() << "reattachTab: CONFLICT! Main window already has console for" << safeProfileName << "existing:" << existingConsole << "moving:" << console;
                // Remove the conflicting console
                existingConsole->setParent(nullptr);
                existingConsole->hide();
                existingConsole->deleteLater();
            }
        }
    }

    // Transfer any dock widgets from the detached window to the main window BEFORE removing the profile
    transferDockWidgetFromDetachedWindow(safeProfileName, detachedWindow);

    // Remove the profile from the detached window properly
    bool removalSuccess = detachedWindow->removeProfile(safeProfileName);

    if (!removalSuccess) {
        qWarning() << "reattachTab: Failed to remove profile" << safeProfileName << "from detached window";
        return;
    }

    // Ensure the console is properly prepared for transfer
    if (console->parentWidget()) {
        console->setParent(nullptr);
    }

    // Add console back to main window
    if (insertIndex < 0 || insertIndex >= mpTabBar->count()) {
        insertIndex = mpTabBar->count(); // Insert at end
    }

    addConsoleToSplitter(console, insertIndex);

    // Add tab back to tab bar
    const int newTabIndex = mpTabBar->insertTab(insertIndex, safeProfileName);
    mpTabBar->setTabData(newTabIndex, safeProfileName);

    // Seed the connection indicator immediately so the re-attached tab does
    // not render without one until slot_tabChanged() runs further down.
    updateMainWindowTabIndicators();

    // Check for duplicate tabs
    int tabCount = 0;

    for (int i = 0; i < mpTabBar->count(); ++i) {
        if (mpTabBar->tabData(i).toString() == safeProfileName) {
            tabCount++;
        }
    }

    if (tabCount > 1) {
        qWarning() << "reattachTab: DUPLICATE TABS! Found" << tabCount << "tabs for" << safeProfileName;
    }

    // Set as current tab
    mpTabBar->setCurrentIndex(newTabIndex);

    // Remove from detached windows map BEFORE activating profile
    // This is essential because activateProfile checks mDetachedWindows to decide
    // whether to show the console, and we need it to see this profile as being in main window
    mDetachedWindows.remove(safeProfileName);

    // Force activation of the profile to ensure it's properly shown
    Host* pHost = mHostManager.getHost(safeProfileName);

    if (pHost) {
        activateProfile(pHost);

        // Set the current tab to the newly added one and force tab selection logic
        mpTabBar->setCurrentIndex(newTabIndex);

        // Force the tab change logic to run to ensure proper activation and repainting
        slot_tabChanged(newTabIndex);

        // Force repainting of the tab bar to ensure visual updates
        mpTabBar->update();
        mpTabBar->repaint();

        // Check if console is visible after activation
        if (pHost->mainConsoleView()) {
            // Force visibility and repainting if needed
            if (!pHost->mainConsoleView()->isVisible()) {
                pHost->mainConsoleView()->setVisible(true);
                pHost->mainConsoleView()->show();
            }

            // Always force console update and repaint to ensure it's properly displayed
            pHost->mainConsoleView()->update();
            pHost->mainConsoleView()->repaint();
        }

        // Force main window updates
        update();
        repaint();
    }

    // Close the detached window if it's now empty or if it was the last profile
    if (detachedWindow->getProfileCount() == 0) {
        detachedWindow->close();
        detachedWindow->deleteLater(); // Ensure proper cleanup
    }

    // Force main window refresh
    update();
    repaint();

    // Update controls and window title
    updateMultiViewControls();

    // We need to ensure the correct view state is applied based on current MultiView setting
    if (!mMultiView && pHost) {
        // If MultiView is disabled, ensure only the active console is visible
        for (const auto& host : mHostManager) {
            if (host && host->mainConsoleView() && host.data() != pHost) {
                const QString otherProfileName = host->getName();
                // Only hide consoles that are in the main window (not detached)
                if (!mDetachedWindows.contains(otherProfileName)) {
                    host->mainConsoleView()->hide();
                }
            }
        }
        // Ensure the current console is visible
        if (pHost->mainConsoleView()) {
            pHost->mainConsoleView()->show();
            pHost->mainConsoleView()->update();
            pHost->mainConsoleView()->repaint();
        }
    }

    // Update tab bar auto-hide behavior since detached windows may have changed
    updateMainWindowTabBarAutoHide();

    // Refresh tab bar to ensure CDC identifiers are displayed after reattachment
    refreshTabBar();

    // Update main window toolbar state to reflect the reattached profile
    updateMainWindowToolbarState();

    // Update main window title to reflect the reattached profile
    updateMainWindowTitle();

    refreshAddonPlacement();

    // Grown here, not when the dock moves over: addConsoleToSplitter() runs the event loop while the other profiles'
    // consoles still share the splitter, and Qt keeps the depth it squeezes the map's side to then
    if (QDockWidget* pMapDock = mMainWindowDockWidgetMap.value(qsl("map_%1").arg(safeProfileName))) {
        growDockToSizeHint(pMapDock, true);
    }
}

TMainConsole* mudlet::removeConsoleFromSplitter(const QString& profileName)
{
    Host* pHost = mHostManager.getHost(profileName);

    if (!pHost || !pHost->mainConsoleView()) {
        return nullptr;
    }

    TMainConsole* console = pHost->mainConsoleView();

    // Find the console in the splitter and remove it
    for (int i = 0; i < mpSplitter_profileContainer->count(); ++i) {
        if (mpSplitter_profileContainer->widget(i) == console) {
            // Remove from splitter (this doesn't delete the widget)
            console->setParent(nullptr);
            break;
        }
    }

    if (mpSplitter_profileContainer->count() == 0) {
        updateEmptyMainWindowVisibility();
    }
    return console;
}

void mudlet::addConsoleToSplitter(TMainConsole* console, int index)
{
    if (!console) {
        return;
    }

    // Safety check: make sure console doesn't have a conflicting parent
    if (console->parentWidget() && console->parentWidget() != mpSplitter_profileContainer) {
        qWarning() << "addConsoleToSplitter: Console has unexpected parent" << console->parentWidget() << ", removing from current parent first";
        // Remove from current parent without setting to nullptr
        if (auto* layout = console->parentWidget()->layout()) {
            layout->removeWidget(console);
        }
        console->setParent(nullptr);
    }

    if (index < 0 || index >= mpSplitter_profileContainer->count()) {
        mpSplitter_profileContainer->addWidget(console);
    } else {
        mpSplitter_profileContainer->insertWidget(index, console);
    }
    updateEmptyMainWindowVisibility();

    // Always show the console initially when adding to main window
    // The proper hide/show logic will be handled by activateProfile() later
    console->show();

    // Force a layout update on the splitter
    mpSplitter_profileContainer->update();

    // CRITICAL FIX: Ensure the splitter allocates proper space to all widgets
    // This fixes the issue where newly added consoles get zero width
    QList<int> sizes = mpSplitter_profileContainer->sizes();
    bool needsResize = false;

    // Check if any widget has zero or very small size
    for (const int size : std::as_const(sizes)) {
        if (size < 10) { // Less than 10 pixels is effectively invisible
            needsResize = true;
            break;
        }
    }

    if (needsResize || sizes.isEmpty()) {
        // Redistribute space equally among all widgets
        int totalWidth = mpSplitter_profileContainer->width();
        int widgetCount = mpSplitter_profileContainer->count();

        if (totalWidth > 0 && widgetCount > 0) {
            int sizePerWidget = totalWidth / widgetCount;
            QList<int> newSizes;
            for (int i = 0; i < widgetCount; ++i) {
                newSizes.append(sizePerWidget);
            }
            mpSplitter_profileContainer->setSizes(newSizes);

            // Force immediate update
            mpSplitter_profileContainer->update();
            console->update();
            QCoreApplication::processEvents();
        }
    }
}

void mudlet::updateDetachedWindowToolbars()
{
    // Clean up any null pointers first
    cleanupDetachedWindowsMap();

    // Update toolbars in all detached windows
    for (auto&& [profileName, detachedWindow] : mDetachedWindows.asKeyValueRange()) {
        if (detachedWindow) {
            Host* pHost = mHostManager.getHost(profileName);
            detachedWindow->updateToolbarForProfile(pHost);
        }
    }
}

void mudlet::updateMainWindowTabIndicators()
{
    if (!mpTabBar) {
        return;
    }

    // Update connection status indicators for all tabs
    for (int i = 0; i < mpTabBar->count(); ++i) {
        const QString profileName = mpTabBar->tabData(i).toString();
        if (profileName.isEmpty()) {
            continue;
        }

        Host* pHost = mHostManager.getHost(profileName);
        TabConnectionIndicator state = TabConnectionIndicator::None;

        // Only show connection indicators if the setting is enabled
        if (mShowTabConnectionIndicators) {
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

        mpTabBar->setTabConnectionIndicator(i, state);
    }
}

void mudlet::updateTabIndicators()
{
    // For main window, just call the existing method
    updateMainWindowTabIndicators();
}

void mudlet::updateDetachedWindowTabIndicators()
{
    // Update tab indicators for all detached windows
    const auto& detachedWindows = getDetachedWindows();

    for (const auto& detachedWindow : detachedWindows) {
        if (detachedWindow) {
            // Update all tabs in this detached window
            detachedWindow->updateAllTabIndicators();
        }
    }
}

void mudlet::updateMainWindowTabBarAutoHide()
{
    if (!mpTabBar) {
        return;
    }

    // If there are detached windows in use, always show tabs for profiles
    // in the main window (disable auto-hide). Otherwise, use the normal
    // auto-hide behavior.
    const bool hasDetachedWindows = !mDetachedWindows.isEmpty();
    mpTabBar->setAutoHide(!hasDetachedWindows);
}

void mudlet::slot_profileDetachToWindow(const QString& profileName, TDetachedWindow* targetWindow)
{
    if (!targetWindow || profileName.isEmpty()) {
        return;
    }

    Host* pHost = mHostManager.getHost(profileName);
    if (!pHost || !pHost->mainConsoleView()) {
        return;
    }

    // Check if the profile is in the main window
    if (!mDetachedWindows.contains(profileName)) {
        // Profile is in main window, move to target detached window
        const int tabIndex = findTabIndex(profileName);
        if (tabIndex >= 0) {
            moveProfileFromMainToDetachedWindow(profileName, tabIndex, targetWindow);
        }
    } else {
        // Profile is in another detached window, move between detached windows
        TDetachedWindow* sourceWindow = mDetachedWindows.value(profileName);
        if (sourceWindow && sourceWindow != targetWindow) {
            moveProfileBetweenDetachedWindows(profileName, sourceWindow, targetWindow);
        }
    }
}

void mudlet::moveProfileFromMainToDetachedWindow(const QString& profileName, int tabIndex, TDetachedWindow* targetWindow)
{
    if (!targetWindow || tabIndex < 0 || tabIndex >= mpTabBar->count()) {
        return;
    }

    Host* pHost = mHostManager.getHost(profileName);
    if (!pHost || !pHost->mainConsoleView()) {
        return;
    }

    // Remove console from the main window
    TMainConsole* console = removeConsoleFromSplitter(profileName);
    if (!console) {
        return;
    }

    syncMainTabOrder();
    // Remove tab from main window tab bar
    mpTabBar->removeTab(tabIndex);

    // Add profile to target detached window
    targetWindow->addProfile(profileName, console);

    // Add profile to the detached windows map
    mDetachedWindows[profileName] = targetWindow;

    // Only now that the profile has its new home: a timer delivered by
    // processEvents() may run the orphan check, which reattaches any profile it
    // finds in neither the main window nor a detached one
    mpTabBar->repaint();
    mpTabBar->update();
    QCoreApplication::processEvents();

    // Update multi-view controls
    updateMultiViewControls();

    // Update tab bar auto-hide behavior
    updateMainWindowTabBarAutoHide();

    // The main window is now showing a different profile, or none - and the
    // profile that left may have been the one holding the microphone, whose
    // marker belongs to whichever window draws it. Detaching into a new window
    // asks for this; moving into one that already exists has to as well.
    updateMainWindowTitle();

    // Only show connection dialog if there are no profiles loaded anywhere,
    // not just when the main window is empty (profiles might be in detached windows)
    if (mpTabBar->count() == 0 && mHostManager.getHostCount() == 0 && !mIsGoingDown) {
        disableToolbarButtons();
        slot_showConnectionDialog();
        setWindowTitle(MudletApp::scmVersion());
    }

    // Update toolbar for the moved profile in the target window
    if (pHost) {
        targetWindow->updateToolbarForProfile(pHost);
    }
}

void mudlet::moveProfileBetweenDetachedWindows(const QString& profileName, TDetachedWindow* sourceWindow, TDetachedWindow* targetWindow)
{
    if (!sourceWindow || !targetWindow || sourceWindow == targetWindow) {
        return;
    }

    Host* pHost = mHostManager.getHost(profileName);
    if (!pHost || !pHost->mainConsoleView()) {
        return;
    }

    // Get console from source window
    TMainConsole* console = sourceWindow->getConsole(profileName);
    if (!console) {
        return;
    }

#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "mudlet: Moving profile" << profileName << "between detached windows";
#endif

    // Transfer any dock widgets from source to target window
    transferDockWidgetBetweenDetachedWindows(profileName, sourceWindow, targetWindow);

    // Remove profile from source window
    sourceWindow->removeProfile(profileName);

    // Important: Reset console properties before moving to ensure proper sizing
    console->setParent(nullptr); // Temporarily unparent
    console->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    console->setMinimumSize(0, 0);
    console->setMaximumSize(16777215, 16777215); // Qt's maximum size

    // Ensure console is in a clean state before adding to new window
    console->hide();

    // Add profile to target window
    targetWindow->addProfile(profileName, console);

    // Force immediate layout and visibility updates for both windows
    sourceWindow->update();
    sourceWindow->repaint();

    targetWindow->update();
    targetWindow->repaint();

    // Comprehensive console redrawing and resizing
    if (console) {
        // Force console to be visible and properly sized
        console->show();
        console->setVisible(true);
        console->raise();

        // Multiple rounds of geometry and layout updates to ensure proper sizing
        console->updateGeometry();
        console->adjustSize();

        // Force immediate repaint
        console->update();
        console->repaint();

        // Update the parent container as well
        if (console->parentWidget()) {
            console->parentWidget()->updateGeometry();
            console->parentWidget()->update();
            console->parentWidget()->repaint();
        }

        // Final geometry and visibility updates
        console->updateGeometry();
        console->update();
        console->repaint();
    }

    // Update the detached windows map to point to the new window
    mDetachedWindows[profileName] = targetWindow;

    // Update toolbar for the moved profile in the target window
    if (pHost) {
        targetWindow->updateToolbarForProfile(pHost);
    }

    // Always update multi-view controls after moving profiles between windows
    updateMultiViewControls();

    // Check if source window should be closed (no profiles left)
    if (sourceWindow->getProfileCount() == 0) {
        // Remove all entries for this window from detached windows map before closing
        auto it = mDetachedWindows.begin();
        while (it != mDetachedWindows.end()) {
            if (it.value() == sourceWindow) {
                it = mDetachedWindows.erase(it);
            } else {
                ++it;
            }
        }

        // Use deleteLater to prevent race conditions
        sourceWindow->close();
        sourceWindow->deleteLater();

        // Update tab bar auto-hide behavior since detached windows changed
        updateMainWindowTabBarAutoHide();

        // Update multi-view controls including "Reattach detached windows" menu visibility
        updateMultiViewControls();
    }
}

void mudlet::cleanupDetachedWindowsMap()
{
    // Remove null pointers from the detached windows map
    auto it = mDetachedWindows.begin();
    while (it != mDetachedWindows.end()) {
        if (!it.value()) {
            it = mDetachedWindows.erase(it);
        } else {
            ++it;
        }
    }
}

void mudlet::syncMainTabOrder()
{
    const QStringList barOrder = mpTabBar->tabNames();
    // Keyed by the attached tab each detached profile follows; an empty key is
    // the front of the bar
    QHash<QString, QStringList> detachedBehind;
    QString lastAttached;
    for (const QString& name : std::as_const(mMainTabOrder)) {
        if (barOrder.contains(name)) {
            lastAttached = name;
        } else if (mDetachedWindows.contains(name)) {
            detachedBehind[lastAttached].append(name);
        }
    }

    QStringList order = detachedBehind.value(QString());
    for (const QString& name : barOrder) {
        order.append(name);
        order.append(detachedBehind.value(name));
    }
    mMainTabOrder = order;
}

// The main tab bar index that puts a detached profile back where it was, or
// -1 when it has no recorded place
int mudlet::mainTabSlotFor(const QString& profileName)
{
    syncMainTabOrder();
    const qsizetype position = mMainTabOrder.indexOf(profileName);
    if (position < 0) {
        return -1;
    }

    int slot = 0;
    for (qsizetype i = 0; i < position; ++i) {
        if (findTabIndex(mMainTabOrder.at(i)) >= 0) {
            ++slot;
        }
    }
    return slot;
}

int mudlet::findTabIndex(const QString& profileName) const
{
    for (int i = 0; i < mpTabBar->count(); ++i) {
        if (mpTabBar->tabData(i).toString() == profileName) {
            return i;
        }
    }
    return -1;
}

void mudlet::moveProfileFromDetachedToMainWindow(const QString& profileName, TDetachedWindow* sourceWindow)
{
    if (!sourceWindow || profileName.isEmpty()) {
        qWarning() << "moveProfileFromDetachedToMainWindow: Invalid parameters - sourceWindow:" << sourceWindow << "profileName:" << profileName;
        return;
    }

    Host* pHost = mHostManager.getHost(profileName);
    if (!pHost || !pHost->mainConsoleView()) {
        qWarning() << "moveProfileFromDetachedToMainWindow: Invalid host or console for profile" << profileName;
        return;
    }

    // CRITICAL: Temporarily block socket processing during console transfer
    // This prevents race conditions where socket processing tries to access the console
    // while we're moving it between windows
    auto* telnet = &pHost->mTelnet;

    // Block the socket from processing new data temporarily
    if (telnet->getConnectionState() == QAbstractSocket::ConnectedState) {
        // We can't easily access the socket member directly, so let's use a different approach
        // Instead, we'll use a flag-based approach or process events to ensure safety
        QCoreApplication::processEvents(); // Process any pending socket events first
    }

    // Get console from source window first (before removing)
    TMainConsole* console = sourceWindow->getConsole(profileName);
    if (!console) {
        qWarning() << "moveProfileFromDetachedToMainWindow: Console not found in source window for profile" << profileName;
        return;
    }

    if (console != pHost->mainConsoleView()) {
        qWarning() << "moveProfileFromDetachedToMainWindow: Console mismatch! Host console:" << pHost->mainConsoleView() << "Window console:" << console;
    }

    // CRITICAL: Remove profile from source window FIRST to avoid widget hierarchy conflicts
    sourceWindow->removeProfile(profileName);

    // Verify console is still valid
    if (!pHost->mainConsoleView()) {
        qCritical() << "moveProfileFromDetachedToMainWindow: Host console became null after removeProfile!";
        // Try to restore the relationship
        pHost->setMainConsoleView(console);
        if (!pHost->mainConsoleView()) {
            qCritical() << "moveProfileFromDetachedToMainWindow: Unable to restore Host->Console relationship!";
            return;
        }
    }

    // Double-check that we have the right console
    if (pHost->mainConsoleView() != console) {
        qWarning() << "moveProfileFromDetachedToMainWindow: Host console changed! Fixing...";
        pHost->setMainConsoleView(console);
    }

    // Now add console to main window - it should have parent=nullptr now
    int insertIndex = mainTabSlotFor(profileName);
    if (insertIndex < 0) {
        insertIndex = mpTabBar->count();
    }

    // CRITICAL DEBUG: Check if main window splitter already contains a console for this profile
    for (int i = 0; i < mpSplitter_profileContainer->count(); ++i) {
        QWidget* widget = mpSplitter_profileContainer->widget(i);
        if (auto* existingConsole = qobject_cast<TMainConsole*>(widget)) {
            if (existingConsole->objectName() == profileName) {
                qWarning() << "moveProfileFromDetachedToMainWindow: CONFLICT! Main window already has console for" << profileName << "existing:" << existingConsole << "moving:" << console;
                // Remove the conflicting console - need to use setParent for splitter widgets
                existingConsole->setParent(nullptr);
                existingConsole->hide();
                existingConsole->deleteLater();
            }
        }
    }

    addConsoleToSplitter(console, insertIndex);

    // Add tab to tab bar
    const int newTabIndex = mpTabBar->insertTab(insertIndex, profileName);
    mpTabBar->setTabData(newTabIndex, profileName);

    // CRITICAL DEBUG: Check for duplicate tabs
    int tabCount = 0;
    for (int i = 0; i < mpTabBar->count(); ++i) {
        if (mpTabBar->tabData(i).toString() == profileName) {
            tabCount++;
        }
    }
    if (tabCount > 1) {
        qWarning() << "moveProfileFromDetachedToMainWindow: DUPLICATE TABS! Found" << tabCount << "tabs for" << profileName;
    }

    // Set as current tab
    mpTabBar->setCurrentIndex(newTabIndex);

    // CRITICAL: Remove from detached windows map BEFORE activating profile
    // This is essential because activateProfile checks mDetachedWindows to decide
    // whether to show the console, and we need it to see this profile as being in main window
    mDetachedWindows.remove(profileName);

    // Force activation of the profile to ensure it's properly shown
    // This is important because the timing of events during tab moves can be tricky
    if (pHost) {
        activateProfile(pHost);

        // Additional debugging - check if console is actually visible
        if (pHost->mainConsoleView()) {
            // AGGRESSIVE FIX: Force console visibility in the splitter
            if (!pHost->mainConsoleView()->isVisible() || pHost->mainConsoleView()->isHidden()) {
                pHost->mainConsoleView()->setVisible(true);
                pHost->mainConsoleView()->show();
                pHost->mainConsoleView()->raise();
                pHost->mainConsoleView()->activateWindow();
                pHost->mainConsoleView()->update();
                pHost->mainConsoleView()->repaint();
            }

            // Also ensure the splitter itself is visible
            if (!mpSplitter_profileContainer->isVisible()) {
                mpSplitter_profileContainer->setVisible(true);
                mpSplitter_profileContainer->show();
            }

            // Force updates on the main window components
            centralWidget()->update();
            update();
            repaint();
            QCoreApplication::processEvents();
        }
    }

    // Force main window refresh to ensure proper display
    mpTabBar->repaint();
    update();
    repaint();
    QCoreApplication::processEvents();

    // EXPERIMENTAL: Force a complete refresh of the main window state
    // This ensures that all UI elements are properly synchronized after the profile move
#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "moveProfileFromDetachedToMainWindow: Forcing complete main window refresh";
#endif

    // Make sure the moved profile becomes the current active one
    if (pHost && mpCurrentActiveHost != pHost) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "moveProfileFromDetachedToMainWindow: Current active host is" << (mpCurrentActiveHost ? mpCurrentActiveHost->getName() : "null") << ", forcing switch to" << pHost->getName();
#endif
        mpCurrentActiveHost = pHost;
    }

    // Force the tab to be current and ensure all associated UI updates
    for (int i = 0; i < mpTabBar->count(); ++i) {
        if (mpTabBar->tabData(i).toString() == profileName) {
            mpTabBar->setCurrentIndex(i);
            slot_tabChanged(i); // Force tab change logic
            break;
        }
    }

    // Force all main window components to update
    if (centralWidget()) {
        centralWidget()->update();
        centralWidget()->repaint();
    }

    // Process any remaining events
    QCoreApplication::processEvents();

#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "moveProfileFromDetachedToMainWindow: Completed main window refresh";
#endif

    // IMPORTANT: Only close window if it's now empty
    if (sourceWindow->getProfileCount() == 0) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "moveProfileFromDetachedToMainWindow: Source window is now empty, closing it";
#endif
        // Window is now empty, remove all entries for this window from detached windows map
        auto it = mDetachedWindows.begin();
        while (it != mDetachedWindows.end()) {
            if (it.value() == sourceWindow) {
#if defined(DEBUG_WINDOW_HANDLING)
                qDebug() << "moveProfileFromDetachedToMainWindow: Removing" << it.key() << "from detached windows map";
#endif
                it = mDetachedWindows.erase(it);
            } else {
                ++it;
            }
        }

        // Use deleteLater to prevent race conditions
        sourceWindow->close();
        sourceWindow->deleteLater();

#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "moveProfileFromDetachedToMainWindow: Closed empty detached window";
#endif
    } else {
        // Window still has other profiles
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "moveProfileFromDetachedToMainWindow: Window still has" << sourceWindow->getProfileCount() << "profiles";
#endif
    }

    // Verify Host->Console relationship is still intact
    if (pHost && pHost->mainConsoleView() != console) {
        qWarning() << "moveProfileFromDetachedToMainWindow: Host->Console relationship broken, fixing...";
        pHost->setMainConsoleView(console);
    }

    // Final verification
    if (!pHost || !pHost->mainConsoleView()) {
        qCritical() << "moveProfileFromDetachedToMainWindow: Final verification failed - Host or Console is invalid!";
    } else {
        qDebug() << "moveProfileFromDetachedToMainWindow: Move completed successfully for profile" << profileName;
    }

    // Restore normal socket processing
    if (telnet->getConnectionState() == QAbstractSocket::ConnectedState) {
        QCoreApplication::processEvents(); // Process any events that accumulated during transfer
        qDebug() << "moveProfileFromDetachedToMainWindow: Restored normal socket processing";
    }

    // Update controls and window title
    updateMultiViewControls();
    updateMainWindowTabBarAutoHide();
    enableToolbarButtons();

    // Update main window title to reflect moved profile
    updateMainWindowTitle();
}

QDockWidget* mudlet::getMainWindowDockWidget(const QString& mapKey) const
{
    return mMainWindowDockWidgetMap.value(mapKey);
}

// An embedded mapper replaces the map dock slot_showMapperDialog() made for the profile, when it is made and when its
// script shows it again after hiding it. The button shows and hides the embedded one from then on, so the dock would
// only be left behind as a second map.
void mudlet::removeMainWindowMapDock(const QString& profileName)
{
    const QString mapKey = qsl("map_%1").arg(profileName);
    const QPointer<QDockWidget> mapDock = mMainWindowDockWidgetMap.take(mapKey);
    mMainWindowDockWidgetUserPreference.remove(mapKey);
    if (!mapDock) {
        return;
    }
    if (mpCurrentMapDockWidget == mapDock) {
        mpCurrentMapDockWidget = nullptr;
    }
    // Not a wildcard disconnect(), which also severs Qt's style sheet destroyed() hook
    disconnect(mapDock, &QDockWidget::visibilityChanged, this, nullptr);
    removeDockWidget(mapDock);
    // Later, as this can run in a Lua handler raised while the dock's own map is painting
    mapDock->deleteLater();
}

namespace {
// Left, right, top, bottom; none for a floating dock
std::optional<size_t> dockSideOf(const QMainWindow* window, const QDockWidget* dock)
{
    if (dock->isFloating()) {
        return std::nullopt;
    }
    switch (window->dockWidgetArea(const_cast<QDockWidget*>(dock))) {
    case Qt::LeftDockWidgetArea:
        return 0;
    case Qt::RightDockWidgetArea:
        return 1;
    case Qt::TopDockWidgetArea:
        return 2;
    case Qt::BottomDockWidgetArea:
        return 3;
    default:
        return std::nullopt;
    }
}

int depthAcross(const size_t side, const QSize size)
{
    return side < 2 ? size.width() : size.height();
}

// How deep Qt makes a side for these docks while it still sizes sides from their hints, as QDockAreaLayoutInfo::sizeHint() does
int hintedDepth(const size_t side, const QList<QDockWidget*>& docks)
{
    int hinted = 0;
    int least = 0;
    int most = QWIDGETSIZE_MAX;
    for (const QDockWidget* dock : docks) {
        const QSize minimum = dock->minimumSize().expandedTo(dock->minimumSizeHint());
        hinted = std::max(hinted, depthAcross(side, dock->sizeHint().expandedTo(minimum).boundedTo(dock->maximumSize())));
        least = std::max(least, depthAcross(side, minimum));
        most = std::min(most, depthAcross(side, dock->maximumSize()));
    }
    return std::clamp(hinted, least, std::max(most, least));
}
} // namespace

// User windows and toolbars stay docked whichever profile is in front, but each profile shows only its own map dock
QSize mudlet::profileContainerSizeFor(const QString& profileName, const QSize containerSize, const QSize consoleLeastSize) const
{
    std::array<QList<QDockWidget*>, 4> shownNow;
    std::array<QList<QDockWidget*>, 4> shownThen;
    for (QDockWidget* dock : findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) {
        const std::optional<size_t> side = dockSideOf(this, dock);
        if (!side) {
            continue;
        }
        const QString key = mMainWindowDockWidgetMap.key(dock);
        if (!dock->isHidden()) {
            shownNow[*side] << dock;
        }
        if (key.isEmpty() ? !dock->isHidden() : key == qsl("map_%1").arg(profileName) && mMainWindowDockWidgetUserPreference.value(key, false)) {
            shownThen[*side] << dock;
        }
    }
    const int separator = style()->pixelMetric(QStyle::PM_DockWidgetSeparatorExtent, nullptr, this);
    QSize comingBackTo = containerSize;
    for (size_t side = 0; side < shownNow.size(); ++side) {
        int depthNow = 0;
        for (const QDockWidget* dock : std::as_const(shownNow[side])) {
            depthNow = std::max(depthNow, depthAcross(side, dock->size()));
        }
        int depthThen = 0;
        if (!mDockSidesKeepTheirDepth) {
            depthThen = hintedDepth(side, shownThen[side]);
        } else if (!shownNow[side].isEmpty()) {
            // Qt keeps the side as deep as it is, no shallower than the docks shown then need
            depthThen = depthNow;
            for (const QDockWidget* dock : std::as_const(shownThen[side])) {
                depthThen = std::max(depthThen, depthAcross(side, dock->minimumSize().expandedTo(dock->minimumSizeHint())));
            }
        } else {
            // An empty side comes back as deep as it was last, taken here as where these docks were left
            for (const QDockWidget* dock : std::as_const(shownThen[side])) {
                depthThen = std::max(depthThen, depthAcross(side, dock->size()));
            }
        }
        const int change = (shownNow[side].isEmpty() ? 0 : depthNow + separator) - (shownThen[side].isEmpty() ? 0 : depthThen + separator);
        if (side < 2) {
            comingBackTo.rwidth() += change;
        } else {
            comingBackTo.rheight() += change;
        }
    }
    // A window too narrow for its docks squeezes them, never the profile below the least room it needs
    const QSize overhead = centralWidget()->size() - containerSize;
    // The central widget's hint holds the least room of the profile in front, and the foot's follows each profile's own font.
    // Take that share from the layout's record, not the splitter's hint: the splitter drops a console the moment it is hidden.
    QLayout* const centralLayout = centralWidget()->layout();
    const QSize frontLeast = centralLayout->itemAt(centralLayout->indexOf(mpWidget_profileContainer))->minimumSize();
    const QSize least = centralWidget()->minimumSizeHint() - frontLeast + consoleLeastSize;
    return comingBackTo.expandedTo(least - overhead);
}

// Qt sizes each dock side from its docks' hints until a side's edge is dragged, a dock is dragged into place, or
// resizeDocks() or restoreState() runs, and keeps each side's depth from then on. Qt doesn't expose which
// (QDockAreaLayout::fallbackToSizeHints), so a side seen at a depth its hints don't give settles it.
void mudlet::noticeDockSidesKeepingTheirDepth()
{
    if (mDockSidesKeepTheirDepth) {
        return;
    }
    std::array<QList<QDockWidget*>, 4> shown;
    for (QDockWidget* dock : findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) {
        if (const std::optional<size_t> side = dockSideOf(this, dock); side && !dock->isHidden()) {
            shown[*side] << dock;
        }
    }
    const QSize central = centralWidget()->size();
    const QSize centralLeast = centralWidget()->minimumSizeHint();
    for (size_t side = 0; side < shown.size(); ++side) {
        // A window too small for the hints squeezes the sides instead
        if (shown[side].isEmpty() || depthAcross(side, central) <= depthAcross(side, centralLeast)) {
            continue;
        }
        if (depthAcross(side, shown[side].constFirst()->size()) != hintedDepth(side, shown[side])) {
            mDockSidesKeepTheirDepth = true;
            return;
        }
    }
}

void mudlet::syncHiddenProfilesSoon()
{
    for (const auto& pHost : mHostManager.hostList()) {
        if (TConsole* const console = pHost ? pHost->mainConsoleView() : nullptr) {
            console->syncHiddenScreenDimensionsSoon();
        }
    }
}

void mudlet::childEvent(QChildEvent* event)
{
    QMainWindow::childEvent(event);
    // Added before it is fully built, so looked at again once polished
    if (event->added() || event->polished()) {
        if (auto* const dock = qobject_cast<QDockWidget*>(event->child())) {
            dock->installEventFilter(this);
        }
    }
}

bool mudlet::eventFilter(QObject* watched, QEvent* event)
{
    if (mpMainToolBar && watched == mpMainToolBar) {
        switch (event->type()) {
        case QEvent::Resize:
            fitMainToolBar(static_cast<QResizeEvent*>(event)->size().width());
            break;
        case QEvent::Show:
        case QEvent::FontChange:
        case QEvent::StyleChange:
        case QEvent::LanguageChange:
        case QEvent::ActionAdded:
        case QEvent::ActionRemoved:
        case QEvent::ActionChanged:
            queueFitMainToolBar();
            break;
        default:
            break;
        }
        return QMainWindow::eventFilter(watched, event);
    }
    if (mpSplitter_profileContainer && watched == mpSplitter_profileContainer) {
        if (event->type() == QEvent::ChildAdded) {
            // A console's own moves and resizes are where the splitter's layout, a drag of its handle included, shows
            static_cast<QChildEvent*>(event)->child()->installEventFilter(this);
            QMetaObject::invokeMethod(this, &mudlet::updateEmptyMainWindowVisibility, Qt::QueuedConnection);
        } else if (event->type() == QEvent::ChildRemoved) {
            // Queued: the splitter still lists the child until it has seen the event, and a deleted one is half gone
            QMetaObject::invokeMethod(this, &mudlet::updateProfileTabColumns, Qt::QueuedConnection);
            QMetaObject::invokeMethod(this, &mudlet::updateEmptyMainWindowVisibility, Qt::QueuedConnection);
        }
        return QMainWindow::eventFilter(watched, event);
    }
    if (mpSplitter_profileContainer && watched->parent() == mpSplitter_profileContainer) {
        if (event->type() == QEvent::Move || event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::Hide) {
            updateProfileTabColumns();
        }
        return QMainWindow::eventFilter(watched, event);
    }

    auto* const dock = qobject_cast<QDockWidget*>(watched);
    if (!dock) {
        return QMainWindow::eventFilter(watched, event);
    }
    // Qt stops sizing sides from their hints as soon as a dock is dragged by its title, which floats it first. Moved with
    // no button held, as keepFloatingDocksOnScreen() does, it is not being dragged.
    if (event->type() == QEvent::Move && dock->isFloating() && QApplication::mouseButtons() & Qt::LeftButton) {
        mDockSidesKeepTheirDepth = true;
    }
    // A dock can join or leave a side, or change its depth, without resizing the profile in front
    if (event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::Hide) {
        if (event->type() == QEvent::Resize && !mDockSidesKeepTheirDepth) {
            // Once laid out: Qt resizes the docks before the central widget, whose size tells a squeeze from a drag
            QTimer::singleShot(0, this, &mudlet::noticeDockSidesKeepingTheirDepth);
        }
        syncHiddenProfilesSoon();
    }
    return QMainWindow::eventFilter(watched, event);
}

void mudlet::updateMainWindowDockWidgetVisibilityForProfile(const QString& profileName)
{
    // Clear the current map dock widget reference first
    mpCurrentMapDockWidget = nullptr;

#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "mudlet::updateMainWindowDockWidgetVisibilityForProfile: Starting for profile" << profileName << "- mMainWindowDockWidgetMap.size():" << mMainWindowDockWidgetMap.size();
#endif

    // Collect dock widgets to process to avoid iterator invalidation
    QList<QPair<QString, QPointer<QDockWidget>>> dockWidgetsToProcess;

    for (auto&& [key, dockWidget] : mMainWindowDockWidgetMap.asKeyValueRange()) {
        if (dockWidget) {
            dockWidgetsToProcess.append(qMakePair(key, dockWidget));
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "mudlet: Found main window dock widget in map:" << key << "isVisible:" << dockWidget->isVisible();
#endif
        } else {
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "mudlet: Found null main window dock widget in map for key:" << key;
#endif
        }
    }

#if defined(DEBUG_WINDOW_HANDLING)
    // Track if we found and showed a dock widget for the current profile
    bool currentProfileHasVisibleDockWidget = false;
#endif

    // Process dock widgets without iterating over the map directly
    for (const auto& dockPair : dockWidgetsToProcess) {
        const QString& dockKey = dockPair.first;
        QPointer<QDockWidget> dockWidget = dockPair.second;

        // Check if the dock widget still exists and is in our map
        if (!dockWidget || !mMainWindowDockWidgetMap.contains(dockKey)) {
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "mudlet: Skipping main window dock widget" << dockKey << "- widget exists:" << (dockWidget != nullptr) << "in map:" << mMainWindowDockWidgetMap.contains(dockKey);
#endif
            continue;
        }

        // Check if this docked widget belongs to the current profile
        if (dockKey.startsWith("map_")) {
            QString dockProfileName = dockKey.mid(4); // Remove "map_" prefix
#if defined(DEBUG_WINDOW_HANDLING)
            qDebug() << "mudlet: Processing main window map dock" << dockKey << "profile:" << dockProfileName << "current:" << profileName;
#endif

            if (dockProfileName == profileName) {
                // This dock widget belongs to the current profile
                // Check the user's preference for dock widget visibility
                bool shouldBeVisible = mMainWindowDockWidgetUserPreference.value(dockKey, false);
#if defined(DEBUG_WINDOW_HANDLING)
                qDebug() << "mudlet: Found main window dock widget for current profile" << profileName << "currently visible:" << dockWidget->isVisible() << "should be visible:" << shouldBeVisible;
#endif

                // Show or hide based on user preference
                if (shouldBeVisible) {
                    dockWidget->show();
                    dockWidget->raise();

                    // Set this as the current map dock widget reference
                    mpCurrentMapDockWidget = dockWidget;
#if defined(DEBUG_WINDOW_HANDLING)
                    currentProfileHasVisibleDockWidget = true;
                    qDebug() << "mudlet: Main window dock widget should be visible - showing and setting as active";
#endif
                } else {
                    // Block signals to prevent user preference from being updated by system-initiated change
                    dockWidget->blockSignals(true);
                    dockWidget->setVisible(false);
                    dockWidget->blockSignals(false);
#if defined(DEBUG_WINDOW_HANDLING)
                    qDebug() << "mudlet: Main window dock widget should be hidden - respecting user preference";
#endif
                }

                // Ensure the map's active mapper points to our main window instance (if visible)
                if (auto pHost = mHostManager.getHost(profileName)) {
                    if (auto pMap = pHost->mpMap.data()) {
                        auto mapWidget = dockWidget->widget();

                        if (auto mainMapper = qobject_cast<dlgMapper*>(mapWidget)) {
                            // Only set as active mapper if the dock widget should be visible
                            if (shouldBeVisible) {
                                pMap->setMapper(mainMapper);
#if defined(DEBUG_WINDOW_HANDLING)
                                qDebug() << "mudlet: Set active mapper for main window profile" << profileName;
#endif
                            }
                        }
                    }
                }
            } else {
                // This dock widget belongs to a different profile - hide it
#if defined(DEBUG_WINDOW_HANDLING)
                qDebug() << "mudlet: Hiding main window dock widget for different profile" << dockProfileName;
#endif
                // Block signals to prevent user preference from being updated by system-initiated change
                dockWidget->blockSignals(true);
                dockWidget->setVisible(false);
                dockWidget->blockSignals(false);

                // Restore host's default mapper for the other profile
                if (auto pHost = mHostManager.getHost(dockProfileName)) {
                    pHost->restoreOwnMapper();
                }
            }
        }
        // Add other dock widget types here as they are implemented
    }

#if defined(DEBUG_WINDOW_HANDLING)
    // Debug output to help track dock widget visibility changes
    qDebug() << "mudlet::updateMainWindowDockWidgetVisibilityForProfile:" << profileName << "- Found visible dock widget:" << currentProfileHasVisibleDockWidget
             << "- Total dock widgets:" << dockWidgetsToProcess.size() << "- mpCurrentMapDockWidget set:" << (mpCurrentMapDockWidget != nullptr);
#endif
}

void mudlet::transferDockWidgetToDetachedWindow(const QString& profileName, TDetachedWindow* detachedWindow)
{
    if (!detachedWindow) {
        return;
    }

    const QString mapKey = qsl("map_%1").arg(profileName);
    QPointer<QDockWidget> mainDockWidget = mMainWindowDockWidgetMap.value(mapKey);

    if (!mainDockWidget) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "mudlet::transferDockWidgetToDetachedWindow: No main window dock widget found for profile" << profileName;
#endif
        return;
    }

#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "mudlet::transferDockWidgetToDetachedWindow: Transferring dock widget for profile" << profileName;

    // Store the current visibility state and determine user preference
    bool wasVisible = mainDockWidget->isVisible();
#endif

    // Use the stored user preference directly - current visibility may be misleading
    // due to profile switching or other system reasons
    bool intendedVisible = mMainWindowDockWidgetUserPreference.value(mapKey, false);

    // Get the mapper widget from the main window dock widget
    auto mapperWidget = qobject_cast<dlgMapper*>(mainDockWidget->widget());

    if (!mapperWidget) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "mudlet::transferDockWidgetToDetachedWindow: No mapper widget found in dock widget";
#endif
        return;
    }

    // Remove the dock widget from the main window
    removeDockWidget(mainDockWidget);

    // Not a wildcard disconnect(): that also severs Qt's style sheet destroyed() hook
    disconnect(mainDockWidget, &QDockWidget::visibilityChanged, this, nullptr);

    // Clear from main window tracking
    mMainWindowDockWidgetMap.remove(mapKey);
    mMainWindowDockWidgetUserPreference.remove(mapKey);
    if (mpCurrentMapDockWidget == mainDockWidget) {
        mpCurrentMapDockWidget = nullptr;
    }

    // Reparent the dock widget to the detached window
    mainDockWidget->setParent(detachedWindow);
    mainDockWidget->setObjectName(qsl("dockMap_%1_detached").arg(profileName));

    // Transfer the user preference state first, before adding to tracking
    detachedWindow->setDockWidgetUserPreference(mapKey, intendedVisible);

    // Add the dock widget to the detached window
    detachedWindow->QMainWindow::addDockWidget(Qt::RightDockWidgetArea, mainDockWidget);

    // Transfer to detached window's tracking map with signal connections
    detachedWindow->addTransferredDockWidget(mapKey, mainDockWidget);

    // Set the visibility to match the intended state - block signals to prevent overwriting user preference
    mainDockWidget->blockSignals(true);
    mainDockWidget->setVisible(intendedVisible);
    mainDockWidget->blockSignals(false);

    if (intendedVisible) {
        // Update detached window's global reference if it's now visible
        detachedWindow->setMapDockWidget(mainDockWidget);
    }

    // Update the mapper's parent
    mapperWidget->setParent(mainDockWidget);

#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "mudlet::transferDockWidgetToDetachedWindow: Transfer completed for profile" << profileName << "wasVisible:" << wasVisible << "intendedVisible:" << intendedVisible;
#endif
}

void mudlet::transferDockWidgetFromDetachedWindow(const QString& profileName, TDetachedWindow* detachedWindow)
{
    if (!detachedWindow) {
        return;
    }

    const QString mapKey = qsl("map_%1").arg(profileName);
    QPointer<QDockWidget> detachedDockWidget = detachedWindow->getDockWidget(mapKey);

    if (!detachedDockWidget) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "mudlet::transferDockWidgetFromDetachedWindow: No detached window dock widget found for profile" << profileName;
#endif
        return;
    }

#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "mudlet::transferDockWidgetFromDetachedWindow: Transferring dock widget for profile" << profileName;

    // Store the current visibility state and determine user preference
    bool wasVisible = detachedDockWidget->isVisible();
#endif

    // Use the stored user preference directly - current visibility may be misleading
    // due to profile switching or other system reasons
    bool intendedVisible = detachedWindow->getDockWidgetUserPreference(mapKey);

    // Get the mapper widget from the detached window dock widget
    auto mapperWidget = qobject_cast<dlgMapper*>(detachedDockWidget->widget());

    if (!mapperWidget) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "mudlet::transferDockWidgetFromDetachedWindow: No mapper widget found in dock widget";
#endif
        return;
    }

    // Clear detached window's global reference if this was the active dock
    if (detachedWindow->getMapDockWidget() == detachedDockWidget) {
        detachedWindow->setMapDockWidget(nullptr);
    }

    // Remove the dock widget from the detached window
    detachedWindow->QMainWindow::removeDockWidget(detachedDockWidget);

    // Not a wildcard disconnect(): that also severs Qt's style sheet destroyed() hook
    disconnect(detachedDockWidget, &QDockWidget::visibilityChanged, detachedWindow, nullptr);

    // Clear from detached window tracking using the public API
    detachedWindow->removeDockWidget(mapKey);

    // Reparent the dock widget to the main window
    detachedDockWidget->setParent(this);
    detachedDockWidget->setObjectName(qsl("dockMap_%1_main").arg(profileName));

    // Add the dock widget to the main window
    addDockWidget(Qt::RightDockWidgetArea, detachedDockWidget);
    // Made in the detached window, or disconnected by transferDockWidgetToDetachedWindow(), it has no such hook
    growDockToSizeHintWhenShown(detachedDockWidget);

    // Transfer to main window's tracking map
    mMainWindowDockWidgetMap[mapKey] = detachedDockWidget;

    // Transfer the user preference state as well
    mMainWindowDockWidgetUserPreference[mapKey] = intendedVisible;

    // Reconnect signal for main window visibility tracking
    connect(detachedDockWidget, &QDockWidget::visibilityChanged, this, [this, mapKey](bool visible) {
        auto mapDockWidget = mMainWindowDockWidgetMap.value(mapKey);
        if (!mapDockWidget) {
            return;
        }

        // Track user-initiated visibility changes - always update user preference
        // to ensure dock widget state is properly tracked regardless of which profile is active
        mMainWindowDockWidgetUserPreference[mapKey] = visible;
        qDebug() << "mudlet: User changed dock widget visibility for" << mapKey << "to" << visible;

        // Extract profile name from mapKey to safely look up objects
        QString profileName = mapKey;

        if (profileName.startsWith("map_")) {
            profileName = profileName.mid(4); // Remove "map_" prefix
        }

        // Safely get the host - it might be null during shutdown
        Host* pHost = mHostManager.getHost(profileName);

        if (!pHost) {
            return;
        }

        auto pMap = pHost->mpMap.data();

        if (!pMap) {
            return;
        }

        if (!visible) {
            // If this is the currently active map dock, clear the global reference
            if (mpCurrentMapDockWidget == mapDockWidget) {
                mpCurrentMapDockWidget = nullptr;
            }
        } else {
            // When showing, set this as the active mapper for the main window
            mpCurrentMapDockWidget = mapDockWidget;

            // Ensure the map's active mapper points to our main window instance
            auto mapWidget = mapDockWidget->widget();
            if (auto mainMapper = qobject_cast<dlgMapper*>(mapWidget)) {
                pMap->setMapper(mainMapper);
            }
        }

        // Trigger dock widget visibility update for the current profile
        if (mpCurrentActiveHost && mpCurrentActiveHost->getName() == profileName) {
            updateMainWindowDockWidgetVisibilityForProfile(profileName);
        }
    });

    // Set the visibility to match the intended state - block signals to prevent overwriting user preference
    detachedDockWidget->blockSignals(true);
    detachedDockWidget->setVisible(intendedVisible);
    detachedDockWidget->blockSignals(false);

    if (intendedVisible) {
        // Update main window's global reference if it's now visible
        mpCurrentMapDockWidget = detachedDockWidget;
    }

    // Update the mapper's parent
    mapperWidget->setParent(detachedDockWidget);
#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "mudlet::transferDockWidgetFromDetachedWindow: Transfer completed for profile" << profileName << "wasVisible:" << wasVisible << "intendedVisible:" << intendedVisible;
#endif
}

void mudlet::transferDockWidgetBetweenDetachedWindows(const QString& profileName, TDetachedWindow* sourceWindow, TDetachedWindow* targetWindow)
{
    if (!sourceWindow || !targetWindow) {
        return;
    }

    const QString mapKey = qsl("map_%1").arg(profileName);
    QPointer<QDockWidget> sourceDockWidget = sourceWindow->getDockWidget(mapKey);

    if (!sourceDockWidget) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "mudlet::transferDockWidgetBetweenDetachedWindows: No dock widget found in source window for profile" << profileName;
#endif
        return;
    }

#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "mudlet::transferDockWidgetBetweenDetachedWindows: Transferring dock widget for profile" << profileName;
#endif

    // Store the current visibility state and determine user preference
    bool wasVisible = sourceDockWidget->isVisible();

    // If the dock widget is currently visible, the user clearly wants it visible
    // If it's not visible, respect the stored user preference
    bool intendedVisible = wasVisible || sourceWindow->getDockWidgetUserPreference(mapKey);

    // Get the mapper widget from the source dock widget
    auto mapperWidget = qobject_cast<dlgMapper*>(sourceDockWidget->widget());

    if (!mapperWidget) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "mudlet::transferDockWidgetBetweenDetachedWindows: No mapper widget found in dock widget";
#endif
        return;
    }

    // Clear source window's global reference if this was the active dock
    if (sourceWindow->getMapDockWidget() == sourceDockWidget) {
        sourceWindow->setMapDockWidget(nullptr);
    }

    // Remove the dock widget from the source window
    sourceWindow->QMainWindow::removeDockWidget(sourceDockWidget);

    // Clear from source window tracking using the public API
    sourceWindow->removeDockWidget(mapKey);

    // Reparent the dock widget to the target window
    sourceDockWidget->setParent(targetWindow);
    sourceDockWidget->setObjectName(qsl("dockMap_%1_detached").arg(profileName));

    // Add the dock widget to the target window
    targetWindow->QMainWindow::addDockWidget(Qt::RightDockWidgetArea, sourceDockWidget);

    // Transfer to target window's tracking map
    targetWindow->addDockWidget(mapKey, sourceDockWidget);

    // Transfer the user preference state as well
    targetWindow->setDockWidgetUserPreference(mapKey, intendedVisible);

    // Set the visibility to match the intended state
    sourceDockWidget->setVisible(intendedVisible);

    if (intendedVisible) {
        // Update target window's global reference if it's now visible
        targetWindow->setMapDockWidget(sourceDockWidget);
    }

    // Update the mapper's parent
    mapperWidget->setParent(sourceDockWidget);

#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "mudlet::transferDockWidgetBetweenDetachedWindows: Transfer completed for profile" << profileName << "wasVisible:" << wasVisible << "intendedVisible:" << intendedVisible;
#endif
}

QStringList mudlet::getOrphanedProfiles()
{
    QStringList orphanedProfiles;

    // Find all loaded profiles that don't have visible windows
    for (const auto& pHost : mHostManager) {
        // A closing profile has left its window, which is being torn down with its console still inside
        if (!pHost || !pHost->mainConsoleView() || pHost->isClosingDown()) {
            continue;
        }

        const QString profileName = pHost->getName();

        // Check if profile is in main window (has a tab)
        bool inMainWindow = false;

        for (int i = 0; i < mpTabBar->count(); ++i) {
            if (mpTabBar->tabData(i).toString() == profileName) {
                inMainWindow = true;
                break;
            }
        }

        // Check if profile is in a detached window
        bool inDetachedWindow = mDetachedWindows.contains(profileName);

        // If profile is not visible in either location, it's orphaned
        if (!inMainWindow && !inDetachedWindow) {
            qWarning() << "getOrphanedProfiles: Found orphaned profile:" << profileName;
            orphanedProfiles << profileName;
        }
    }

    return orphanedProfiles;
}

void mudlet::reattachOrphanedProfiles()
{
    QStringList orphanedProfiles = getOrphanedProfiles();

    if (orphanedProfiles.isEmpty()) {
#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "reattachOrphanedProfiles: No orphaned profiles found";
#endif
        return;
    }

    qWarning() << "reattachOrphanedProfiles: Reattaching" << orphanedProfiles.size() << "orphaned profiles:" << orphanedProfiles;

    // Reattach each orphaned profile to the main window
    for (const QString& profileName : std::as_const(orphanedProfiles)) {
        Host* pHost = mHostManager.getHost(profileName);

        if (!pHost || !pHost->mainConsoleView()) {
            qWarning() << "reattachOrphanedProfiles: Invalid host for profile:" << profileName;
            continue;
        }

#if defined(DEBUG_WINDOW_HANDLING)
        qDebug() << "reattachOrphanedProfiles: Reattaching orphaned profile:" << profileName;
#endif

        // Add console back to main window
        const int insertIndex = mpTabBar->count(); // Insert at end
        addConsoleToSplitter(pHost->mainConsoleView(), insertIndex);

        // Add tab back to tab bar
        const int newTabIndex = mpTabBar->insertTab(insertIndex, profileName);
        mpTabBar->setTabData(newTabIndex, profileName);

        // Make it the current tab
        mpTabBar->setCurrentIndex(newTabIndex);
        activateProfile(pHost);
    }

    // Update UI after reattachment
    updateMultiViewControls();
    updateMainWindowTabBarAutoHide();
    refreshTabBar();
    enableToolbarButtons();
}

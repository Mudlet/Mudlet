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

#include "TCommandPalette.h"

#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
#include "DevFeedbackTools.h"
#endif
#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"
#include "uiDesign.h"
#include "utils.h"

#include <QAction>
#include <QDir>
#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSettings>
#include <QVBoxLayout>

#include <algorithm>

TCommandPalette::TCommandPalette(mudlet* pMudlet, QWidget* parent)
: QDialog(parent ? parent : static_cast<QWidget*>(pMudlet), Qt::Dialog)
, mpMudlet(pMudlet)
{
    setObjectName(qsl("mudletCommandPalette"));
    //: Window title for Mudlet's quick fuzzy Command Palette (Ctrl+K)
    setWindowTitle(tr("Command Palette"));
    setModal(false);
    resize(560, 420);

    auto* pRoot = new QVBoxLayout(this);
    pRoot->setContentsMargins(12, 12, 12, 10);
    pRoot->setSpacing(8);

    mpSearchInput = new QLineEdit(this);
    mpSearchInput->setObjectName(qsl("commandPaletteInput"));
    //: Placeholder inside the Ctrl+K Command Palette search box
    mpSearchInput->setPlaceholderText(tr("Type a command, profile, editor, or theme\u2026"));
    mpSearchInput->setClearButtonEnabled(true);
    mpSearchInput->installEventFilter(this);
    connect(mpSearchInput, &QLineEdit::textChanged, this, &TCommandPalette::populateFilteredList);
    pRoot->addWidget(mpSearchInput);

    mpResultsList = new QListWidget(this);
    mpResultsList->setObjectName(qsl("commandPaletteResults"));
    mpResultsList->setUniformItemSizes(true);
    mpResultsList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mpResultsList->installEventFilter(this);
    connect(mpResultsList, &QListWidget::itemActivated, this, [this](QListWidgetItem*) {
        executeSelectedEntry();
    });
    connect(mpResultsList, &QListWidget::itemClicked, this, [this](QListWidgetItem*) {
        executeSelectedEntry();
    });
    pRoot->addWidget(mpResultsList, 1);

    //: Shortcut hint at the bottom of the Command Palette dialog
    mpFooterHint = new QLabel(tr("\u2191/\u2193 Navigate \u00b7 Enter Run \u00b7 Esc Close"), this);
    mpFooterHint->setObjectName(qsl("commandPaletteFooter"));
    mpFooterHint->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    pRoot->addWidget(mpFooterHint);

    restyle();
}

/*static*/ int TCommandPalette::fuzzyMatchScore(const QString& query, const QString& candidate)
{
    const QString q = query.trimmed().toLower();
    if (q.isEmpty()) {
        return 100;
    }
    const QString c = candidate.toLower();
    if (c == q) {
        return 1000;
    }
    if (c.startsWith(q)) {
        return 850 - static_cast<int>(c.size());
    }
    if (const qsizetype subIdx = c.indexOf(q); subIdx >= 0) {
        const bool wordBoundary = (subIdx == 0 || !c.at(subIdx - 1).isLetterOrNumber());
        return (wordBoundary ? 700 : 520) - static_cast<int>(subIdx);
    }

    // Subsequence matching (e.g. "trg" -> "Triggers", "prf" -> "Profile Manager")
    int score = 0;
    qsizetype qi = 0;
    qsizetype lastMatch = -2;
    for (qsizetype ci = 0; ci < c.size() && qi < q.size(); ++ci) {
        if (c.at(ci) == q.at(qi)) {
            score += 20;
            if (ci == lastMatch + 1) {
                score += 18; // consecutive characters bonus
            }
            if (ci == 0 || !c.at(ci - 1).isLetterOrNumber()) {
                score += 25; // word boundary bonus
            }
            lastMatch = ci;
            ++qi;
        }
    }
    if (qi < q.size()) {
        return -1;
    }
    return qMax(1, score - static_cast<int>(c.size() / 4));
}

void TCommandPalette::openPalette()
{
    refreshEntries();
    mpSearchInput->clear();
    populateFilteredList(QString());
    restyle();

    if (mpMudlet) {
        const QRect parentRect = mpMudlet->geometry();
        const int x = parentRect.center().x() - width() / 2;
        const int y = parentRect.top() + qMax(48, parentRect.height() / 6);
        move(x, y);
    }
    show();
    raise();
    activateWindow();
    mpSearchInput->setFocus(Qt::OtherFocusReason);
}

void TCommandPalette::refreshEntries()
{
    collectEntries();
    populateFilteredList(mpSearchInput ? mpSearchInput->text() : QString());
}

void TCommandPalette::collectEntries()
{
    mAllEntries.clear();
    if (!mpMudlet) {
        return;
    }

    const auto addEntry = [this](const QString& id, const QString& category, const QString& title, const QString& subtitle, const QString& shortcut, const bool enabled, std::function<void()> fn) {
        if (!enabled) {
            return;
        }
        mAllEntries.append({id, category, title, subtitle, shortcut, enabled, std::move(fn)});
    };

    // 1. Navigation & Profile actions
    //: Command palette category for connection & profile actions
    const QString catProfiles = tr("Profiles");
    //: Command palette entry to open the Profile Manager dialog
    addEntry(qsl("open_profiles"), catProfiles, tr("Open Profile Manager"), tr("Browse My profiles and Featured Games"), qsl("Alt+C"), true, [this]() {
        mpMudlet->slot_showConnectionDialog();
    });
    //: Command palette entry to open Profile Manager focused on Quick Connect
    addEntry(qsl("quick_connect"), catProfiles, tr("Quick Connect"), tr("Connect directly to host:port or telnet:// URI"), QString(), true, [this]() {
        mpMudlet->openQuickConnectFromEmptyState();
    });

    // Saved profiles on disk (switch to open tab or connect immediately)
    const QString profilesRoot = MudletApp::getMudletPath(enums::profilesPath);
    const QDir profDir(profilesRoot);
    if (profDir.exists()) {
        for (const QString& prof : profDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (prof == dlgConnectionProfiles::scmSelfTestProfile) {
                continue;
            }
            const bool isOpen = HostManager::self() && HostManager::self()->getHost(prof) != nullptr;
            const QDateTime played = dlgConnectionProfiles::lastPlayedForProfile(prof);
            const QString sub = isOpen ? tr("Switch to open session") : (played.isValid() ? dlgConnectionProfiles::formatRelativeTimestamp(played) : tr("Connect to saved profile"));
            addEntry(qsl("profile:%1").arg(prof), catProfiles, prof, sub, QString(), true, [this, prof, isOpen]() {
                if (isOpen) {
                    mpMudlet->setActiveProfileTab(prof);
                } else {
                    mpMudlet->openProfile(prof, true);
                }
            });
        }
    }

    // 2. Active session & Script Editor actions
    const bool hasActiveHost = (mpMudlet->getActiveHost() != nullptr);
    //: Command palette category for Mudlet editors and tools
    const QString catTools = tr("Editors & Tools");
    auto addActionEntry = [&](const QString& id, const QString& title, const QString& subtitle, QAction* pAct) {
        if (!pAct || !pAct->isEnabled()) {
            return;
        }
        addEntry(id, catTools, title, subtitle, pAct->shortcut().toString(QKeySequence::NativeText), true, [pAct]() {
            pAct->trigger();
        });
    };

    if (hasActiveHost) {
        addActionEntry(qsl("triggers"), tr("Triggers"), tr("Open script editor to Triggers"), mpMudlet->mpActionTriggers);
        addActionEntry(qsl("aliases"), tr("Aliases"), tr("Open script editor to Aliases"), mpMudlet->mpActionAliases);
        addActionEntry(qsl("timers"), tr("Timers"), tr("Open script editor to Timers"), mpMudlet->mpActionTimers);
        addActionEntry(qsl("buttons"), tr("Buttons"), tr("Open script editor to Easy Buttons"), mpMudlet->mpActionButtons);
        addActionEntry(qsl("scripts"), tr("Scripts"), tr("Open script editor to Scripts"), mpMudlet->mpActionScripts);
        addActionEntry(qsl("keys"), tr("Keys"), tr("Open script editor to Keybindings"), mpMudlet->mpActionKeys);
        addActionEntry(qsl("variables"), tr("Variables"), tr("Open script editor to Lua Variables"), mpMudlet->mpActionVariables);
        addActionEntry(qsl("mapper"), tr("Toggle Map"), tr("Show or hide the 2D/3D Mapper"), mpMudlet->mpActionMapper);
        addActionEntry(qsl("notepad"), tr("Notepad"), tr("Open profile notepad"), mpMudlet->mpActionNotes);
        addActionEntry(qsl("packages"), tr("Package Manager"), tr("Install, update, or remove packages"), mpMudlet->mpActionPackageManager);
        addActionEntry(qsl("modules"), tr("Module Manager"), tr("Manage live-synced modules"), mpMudlet->mpActionModuleManager);
        addActionEntry(qsl("exporter"), tr("Package Exporter"), tr("Export triggers, scripts, and assets as a package"), mpMudlet->mpActionPackageExporter);
        addActionEntry(qsl("reconnect"), tr("Reconnect"), tr("Disconnect and reconnect to the current game"), mpMudlet->mpActionReconnect);
    }
    addActionEntry(qsl("settings"), tr("Settings / Preferences"), tr("Open Mudlet and profile preferences"), mpMudlet->mpActionOptions);
    addActionEntry(qsl("sound_mute"), tr("Toggle Mute All Media"), tr("Mute or unmute all Mudlet and game audio"), mpMudlet->mpActionMuteMedia);
    addActionEntry(qsl("fullscreen"), tr("Toggle Full Screen"), tr("Switch full screen mode on or off"), mpMudlet->mpActionFullScreenView);
    addActionEntry(qsl("manual"), tr("Manual & Documentation"), tr("Open Mudlet documentation"), mpMudlet->mpActionHelp);
    addActionEntry(qsl("about"), tr("About Mudlet"), tr("Version, credits, and license information"), mpMudlet->mpActionAbout);

    // 3. Appearance & Toolbar density actions
    //: Command palette category for appearance and toolbar layout settings
    const QString catView = tr("View & Appearance");
    addEntry(qsl("theme_dark"), catView, tr("Appearance: Dark"), tr("Switch Mudlet interface to dark theme"), QString(), true, [this]() {
        mpMudlet->setAppearance(enums::Appearance::dark);
    });
    addEntry(qsl("theme_light"), catView, tr("Appearance: Light"), tr("Switch Mudlet interface to light theme"), QString(), true, [this]() {
        mpMudlet->setAppearance(enums::Appearance::light);
    });
    addEntry(qsl("theme_system"), catView, tr("Appearance: Follow System"), tr("Match operating system light or dark mode"), QString(), true, [this]() {
        mpMudlet->setAppearance(enums::Appearance::systemSetting);
    });
    addEntry(qsl("toolbar_compact"), catView, tr("Toolbar Density: Compact"), tr("Compact buttons shaped to fit the full bar without overflow"), QString(), true, [this]() {
        mpMudlet->setMainToolBarDensity(mudlet::MainToolBarDensity::Compact);
    });
    addEntry(qsl("toolbar_standard"), catView, tr("Toolbar Density: Standard"), tr("Standard toolbar button spacing with labels"), QString(), true, [this]() {
        mpMudlet->setMainToolBarDensity(mudlet::MainToolBarDensity::Standard);
    });
    addEntry(qsl("toolbar_icon_only"), catView, tr("Toolbar Density: Icon-only"), tr("Minimal icon-only toolbar buttons"), QString(), true, [this]() {
        mpMudlet->setMainToolBarDensity(mudlet::MainToolBarDensity::IconOnly);
    });

#ifdef INCLUDE_DEV_FEEDBACK_TOOLS
    // 4. Developer Annotation & Dev Chat actions
    //: Command palette category for in-app visual annotation and Dev Chat actions
    const QString catDev = tr("Dev Studio");
    addEntry(qsl("dev_annotate"), catDev, tr("Annotate Window"), tr("Draw boxes, arrows, pins, or inspect live Qt widgets"), qsl("Ctrl+Shift+A"), true, []() {
        if (auto* pCtrl = DevFeedbackController::instance()) {
            pCtrl->startAnnotation();
        }
    });
    addEntry(qsl("dev_chat"), catDev, tr("Open Dev Chat"), tr("Open the integrated AI Dev Chat & MCP panel"), qsl("Ctrl+Shift+D"), true, []() {
        if (auto* pCtrl = DevFeedbackController::instance()) {
            pCtrl->showChatPanel();
        }
    });
    addEntry(qsl("dev_pair"), catDev, tr("Capture Dark + Light Pair"), tr("Snap the active window in both themes with contrast audit"), QString(), true, []() {
        if (auto* pCtrl = DevFeedbackController::instance()) {
            pCtrl->captureDarkLightPair();
        }
    });
    addEntry(qsl("dev_dock_pill"), catDev, tr("Toggle Dev Pill Toolbar Dock"), tr("Dock or undock the Annotate / Dev Chat pill in the main toolbar"), QString(), true, []() {
        if (auto* pCtrl = DevFeedbackController::instance()) {
            const bool docked = pCtrl->launcherPill() && pCtrl->launcherPill()->dockedInToolBar();
            pCtrl->setLauncherPillDocked(!docked);
        }
    });
    const bool pillShownOnStartup = DevFeedbackController::showLauncherPillOnStartup();
    addEntry(qsl("dev_toggle_pill_startup"),
             catDev,
             pillShownOnStartup ? tr("Hide Annotate / Dev Chat Pill on Startup") : tr("Show Annotate / Dev Chat Pill on Startup"),
             pillShownOnStartup ? tr("Hide the pill now and keep it off on load (Ctrl+Shift+A/D still work)") : tr("Show the Annotate / Dev Chat launcher pill now and on startup"),
             QString(),
             true,
             [pillShownOnStartup]() {
                 if (auto* pCtrl = DevFeedbackController::instance()) {
                     pCtrl->setShowLauncherPillOnStartup(!pillShownOnStartup);
                 }
             });
#endif
}

void TCommandPalette::populateFilteredList(const QString& query)
{
    mpResultsList->clear();
    mFilteredIndices.clear();

    QList<QPair<int, int>> scored; // (score, entryIndex)
    scored.reserve(mAllEntries.size());
    for (int i = 0; i < mAllEntries.size(); ++i) {
        const CommandPaletteEntry& e = mAllEntries.at(i);
        const int sTitle = fuzzyMatchScore(query, e.title);
        const int sFull = fuzzyMatchScore(query, e.category + QLatin1Char(' ') + e.title + QLatin1Char(' ') + e.subtitle);
        const int best = qMax(sTitle >= 0 ? sTitle + 80 : -1, sFull);
        if (best >= 0) {
            scored.append({best, i});
        }
    }
    std::stable_sort(scored.begin(), scored.end(), [](const QPair<int, int>& a, const QPair<int, int>& b) {
        return a.first > b.first;
    });

    for (const auto& pair : scored) {
        const CommandPaletteEntry& e = mAllEntries.at(pair.second);
        mFilteredIndices.append(pair.second);
        QString label = qsl("[%1]  %2").arg(e.category, e.title);
        if (!e.subtitle.isEmpty()) {
            label += qsl("  \u2014  %1").arg(e.subtitle);
        }
        if (!e.shortcutHint.isEmpty()) {
            label += qsl("   (%1)").arg(e.shortcutHint);
        }
        auto* pItem = new QListWidgetItem(label, mpResultsList);
        pItem->setData(Qt::UserRole, e.id);
    }

    if (mpResultsList->count() > 0) {
        mpResultsList->setCurrentRow(0);
    }
}

int TCommandPalette::visibleResultCount() const
{
    return mpResultsList ? mpResultsList->count() : 0;
}

bool TCommandPalette::executeSelectedEntry()
{
    const int row = mpResultsList ? mpResultsList->currentRow() : -1;
    if (row < 0 || row >= mFilteredIndices.size()) {
        return false;
    }
    const auto fn = mAllEntries.at(mFilteredIndices.at(row)).run;
    hide();
    if (fn) {
        fn();
    }
    return true;
}

bool TCommandPalette::eventFilter(QObject* pWatched, QEvent* pEvent)
{
    if (pEvent->type() == QEvent::KeyPress && (pWatched == mpSearchInput || pWatched == mpResultsList)) {
        auto* pKey = static_cast<QKeyEvent*>(pEvent);
        if (pKey->key() == Qt::Key_Escape) {
            hide();
            return true;
        }
        if (pKey->key() == Qt::Key_Down && mpResultsList->count() > 0) {
            const int next = qMin(mpResultsList->count() - 1, mpResultsList->currentRow() + 1);
            mpResultsList->setCurrentRow(next);
            return true;
        }
        if (pKey->key() == Qt::Key_Up && mpResultsList->count() > 0) {
            const int prev = qMax(0, mpResultsList->currentRow() - 1);
            mpResultsList->setCurrentRow(prev);
            return true;
        }
        if (pKey->key() == Qt::Key_Return || pKey->key() == Qt::Key_Enter) {
            executeSelectedEntry();
            return true;
        }
    }
    return QDialog::eventFilter(pWatched, pEvent);
}

void TCommandPalette::changeEvent(QEvent* pEvent)
{
    QDialog::changeEvent(pEvent);
    if (pEvent->type() == QEvent::ApplicationPaletteChange || pEvent->type() == QEvent::PaletteChange || pEvent->type() == QEvent::StyleChange) {
        restyle();
    }
}

void TCommandPalette::restyle()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor mutedInk = uiDesign::readableOn(tokens.page, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
    const QString sheet = uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(this), qsl("QDialog#mudletCommandPalette"))
                          + uiDesign::itemRowStyleSheet(qsl("QListWidget#commandPaletteResults"), tokens, tokens.pane, 0)
                          + uiDesign::scrollBarStyleSheet(qsl("QDialog#mudletCommandPalette"), tokens, tokens.pane)
                          + qsl("QDialog#mudletCommandPalette { background-color: %1; color: %2; }"
                                "QLabel#commandPaletteFooter { color: %3; font-size: %4pt; }")
                                    .arg(tokens.page.name(), tokens.text.name(), mutedInk.name(), QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)));
    if (styleSheet() != sheet) {
        setStyleSheet(sheet);
    }
}

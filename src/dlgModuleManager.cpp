/***************************************************************************
 *   Copyright (C) 2011 by Chris Mitchell                                  *
 *   Copyright (C) 2021 by Manuel Wegmann - wegmann.manuel@yahoo.com       *
 *   Copyright (C) 2021-2022 by Stephen Lyons - slysven@virginmedia.com    *
 *   Copyright (C) 2025 by Lecker Kebap - Leris@mudlet.org                 *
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


#include "dlgModuleManager.h"

#include "mudlet.h"
#include "MudletApp.h"
#include "TMainConsole.h"
#include "dlgSystemMessageArea.h"
#include "uiDesign.h"

#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

static constexpr int scmModulesInset = uiDesign::scmTabPaneInset * 2;
// The .ui's grid gave the explanation this much; the table stretches and would take it all
static constexpr int scmExplanationMinimumHeight = 230;
static constexpr int scmModulesButtonGlyphSize = 16;


dlgModuleManager::dlgModuleManager(QWidget* parent, Host* pHost)
: QDialog(parent)
, mpHost(pHost)
{
    setupUi(this);
    buildShell();
    applyModuleManagerShellStyle();
    connect(mudlet::self(), &mudlet::signal_appearanceChanged, this, &dlgModuleManager::slot_applyAppearance);

    // nothing is selected yet, so there is no help to show
    helpButton->setDisabled(true);

    layoutModules();
    connect(uninstallButton, &QAbstractButton::clicked, this, &dlgModuleManager::slot_uninstallModule);
    connect(installButton, &QAbstractButton::clicked, this, &dlgModuleManager::slot_installModule);
    connect(helpButton, &QAbstractButton::clicked, this, &dlgModuleManager::slot_helpModule);
    connect(moduleTable, &QTableWidget::itemClicked, this, &dlgModuleManager::slot_moduleClicked);
    // Help opens the current row's page, which the arrow keys and a rebuild move without a click
    connect(moduleTable, &QTableWidget::currentItemChanged, this, [this](QTableWidgetItem* current) {
        if (current) {
            slot_moduleClicked(current);
        } else {
            helpButton->setDisabled(true);
        }
    });
    connect(moduleTable, &QTableWidget::itemChanged, this, &dlgModuleManager::slot_moduleChanged);
    connect(moduleTable, &QTableWidget::itemSelectionChanged, this, &dlgModuleManager::updateUninstallButton);
    updateUninstallButton();
    connect(mpHost->mainConsoleView(), &QWidget::destroyed, this, &dlgModuleManager::close);
    connect(mpHost, &Host::signal_packageListChanged, this, &dlgModuleManager::layoutModules);
    connect(mpHost, &Host::signal_moduleListChangedByScript, this, [this]() {
        if (moduleTable->isVisible()) {
            layoutModules();
        }
    });
    connect(mpHost, &Host::signal_moduleSyncChangedByScript, this, &dlgModuleManager::showModuleSync);
    setWindowTitle(tr("Module Manager - %1").arg(mpHost->getName()));
    setAttribute(Qt::WA_DeleteOnClose);
}

dlgModuleManager::~dlgModuleManager() {}

void dlgModuleManager::layoutModules()
{
    if (!mpHost) {
        return;
    }

    QMapIterator<QString, QStringList> it(mpHost->mInstalledModules);
    QStringList sl;
    sl << tr("Module Name") << tr("Priority") << tr("Sync") << tr("Module Location");
    moduleTable->setHorizontalHeaderLabels(sl);
    moduleTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    moduleTable->verticalHeader()->hide();
    moduleTable->setShowGrid(true);
    moduleTable->setRowCount(0);
    //order modules by priority and then alphabetically
    QMap<int, QStringList> mOrder;
    while (it.hasNext()) {
        it.next();
        const int priority = mpHost->mModulePriorities[it.key()];
        if (mOrder.contains(priority)) {
            mOrder[priority].append(it.key());
        } else {
            mOrder[priority] = QStringList(it.key());
        }
    }
    QMapIterator<int, QStringList> it2(mOrder);
    while (it2.hasNext()) {
        it2.next();
        QStringList pModules = it2.value();
        pModules.sort();
        for (const QString& pModule : pModules) {
            const int row = moduleTable->rowCount();
            moduleTable->insertRow(row);
            auto masterModule = new QTableWidgetItem();
            auto itemEntry = new QTableWidgetItem();
            auto itemLocation = new QTableWidgetItem();
            auto itemPriority = new QTableWidgetItem();
            QStringList moduleInfo = mpHost->mInstalledModules[pModule];

            if (moduleInfo.at(1).toInt()) {
                masterModule->setCheckState(Qt::Checked);
            } else {
                masterModule->setCheckState(Qt::Unchecked);
            }
            masterModule->setText(QString());
            //: Tooltip for master module checkbox
            masterModule->setToolTip(utils::richText(tr("Master module: saved and resynchronized across all sessions on Save Profile or session end.")));

            // Although there is now no text used here this may help to make the
            // checkbox more central in the column
            masterModule->setTextAlignment(Qt::AlignCenter);

            const QString moduleName = pModule;
            itemEntry->setText(moduleName);
            itemEntry->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
            itemLocation->setText(moduleInfo[0]);
            itemLocation->setToolTip(utils::richText(moduleInfo[0]));         // show the full path in a tooltip, in case it doesn't fit in the table
            itemLocation->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled); // disallow editing of module path, because that is not saved
            itemPriority->setData(Qt::EditRole, mpHost->mModulePriorities[moduleName]);
            moduleTable->setItem(row, 0, itemEntry);
            moduleTable->setItem(row, 1, itemPriority);
            moduleTable->setItem(row, 2, masterModule);
            moduleTable->setItem(row, 3, itemLocation);
        }
    }
    moduleTable->resizeColumnsToContents();
    mpEmptyState->setVisible(!moduleTable->rowCount());
    // setRowCount(0) drops the selection without itemSelectionChanged when nothing else is selected
    updateUninstallButton();
}

void dlgModuleManager::updateUninstallButton()
{
    uninstallButton->setEnabled(!moduleTable->selectedItems().isEmpty());
}

void dlgModuleManager::showModuleSync(const QString& module, const bool sync)
{
    for (int row = 0; row < moduleTable->rowCount(); ++row) {
        if (auto* nameItem = moduleTable->item(row, 0); !nameItem || nameItem->text() != module) {
            continue;
        }
        if (auto* checkItem = moduleTable->item(row, 2)) {
            // The host already has the new flag; letting itemChanged through would copy the row's stale priority back
            const QSignalBlocker blocker(moduleTable);
            checkItem->setCheckState(sync ? Qt::Checked : Qt::Unchecked);
        }
        return;
    }
}

void dlgModuleManager::slot_installModule()
{
    if (!mpHost) {
        return;
    }

    QSettings& settings = *MudletApp::getQSettings();
    QString lastDir = settings.value(qsl("lastFileDialogLocation"), QDir::homePath()).toString();

    //: Module manager - import modules from file dialog (multi-select enabled)
    //: Module manager - file filter for supported module types (mpackage, zip, xml)
    const QStringList fileNames = QFileDialog::getOpenFileNames(this, tr("Load Mudlet Module"), lastDir, tr("Mudlet Packages (*.mpackage *.zip *.xml)"));
    if (fileNames.isEmpty()) {
        return;
    }

    lastDir = QFileInfo(fileNames.first()).absolutePath();
    settings.setValue(qsl("lastFileDialogLocation"), lastDir);

    installModules(fileNames);
}

// Split from the slot so it can be tested: the file dialog there blocks
void dlgModuleManager::installModules(const QStringList& fileNames)
{
    // An earlier failure says nothing about this attempt
    mpNotice->hide();

    const QString failures = installModuleFiles(fileNames);
    layoutModules();

    if (!failures.isEmpty()) {
        showImportStatus(failures);
    }
}

// Returns the notice naming each file that failed and why, empty if none. The reason
// otherwise goes only to the main console, behind this window.
QString dlgModuleManager::installModuleFiles(const QStringList& fileNames)
{
    if (!mpHost) {
        return {};
    }

    QStringList failures;
    for (const QString& fileName : fileNames) {
        // Mid-save, installPackage() answers yes and tries later, leaving no reason to report
        mpHost->waitForProfileSave();
        const auto [installed, reason] = mpHost->installPackage(fileName, enums::PackageModuleType::ModuleFromUI);
        if (installed) {
            continue;
        }
        //: Module manager - one line of the notice listing modules that failed to import. %1 is the file name, %2 the reason it was refused
        failures << tr("Failed to import %1: %2").arg(QFileInfo(fileName).fileName(), reason);
    }
    return failures.join(QLatin1Char('\n'));
}

// Returns what to tell the user about refused removals, empty if none. Split from the slot so the
// wording can be tested: the dialog has no Lua entry point and the box in the slot blocks.
QString dlgModuleManager::removeModules(const QStringList& moduleNames)
{
    if (!mpHost) {
        return {};
    }

    QStringList refusedWhileSaving;
    QStringList noLongerInstalled;
    for (const QString& moduleName : moduleNames) {
        if (mpHost->uninstallPackage(moduleName, enums::PackageModuleType::ModuleFromUI)) {
            continue;
        }
        // Otherwise the module went after the row was drawn (a sibling in this selection can remove it
        // from its sysUninstall handler), so do not blame a save that is not running.
        if (mpHost->currentlySavingProfile()) {
            refusedWhileSaving << moduleName;
        } else {
            noLongerInstalled << moduleName;
        }
    }

    QStringList sentences;
    if (refusedWhileSaving.size() == 1) {
        //: %1 is the name of the module the user asked to remove
        sentences << tr("\"%1\" could not be removed while the profile is being saved. Please try again in a moment.").arg(refusedWhileSaving.constFirst());
    } else if (!refusedWhileSaving.isEmpty()) {
        //: %1 is a comma separated list of the modules that are still installed
        sentences << tr("These could not be removed while the profile is being saved: %1. Please try again in a moment.").arg(refusedWhileSaving.join(qsl(", ")));
    }
    if (noLongerInstalled.size() == 1) {
        //: %1 is the name of the module the user asked to remove, which turned out not to be installed any more
        sentences << tr("\"%1\" is no longer installed, so there was nothing to remove.").arg(noLongerInstalled.constFirst());
    } else if (!noLongerInstalled.isEmpty()) {
        //: %1 is a comma separated list of the modules that turned out not to be installed any more
        sentences << tr("These are no longer installed, so there was nothing to remove: %1.").arg(noLongerInstalled.join(qsl(", ")));
    }
    return sentences.join(qsl(" "));
}

void dlgModuleManager::slot_uninstallModule()
{
    if (!mpHost) {
        return;
    }

    // Read every name before uninstalling: that pumps the event loop while a save finishes, and a handler
    // that removes a module rebuilds this table, deleting its items.
    QStringList moduleNames;
    for (int row = 0; row < moduleTable->rowCount(); ++row) {
        if (auto* nameItem = moduleTable->item(row, 0); nameItem && nameItem->isSelected()) {
            moduleNames << nameItem->text();
        }
    }
    if (moduleNames.isEmpty()) {
        return;
    }

    const QString msg = removeModules(moduleNames);
    // Rebuild even if refused: only that clears a stale row
    layoutModules();
    if (!msg.isEmpty()) {
        //: Title of the dialog that says why one or more modules the user asked to remove were not removed
        QMessageBox::warning(this, tr("Removal failed"), msg);
    }
}

void dlgModuleManager::slot_moduleClicked(QTableWidgetItem* pItem)
{
    if (!mpHost) {
        return;
    }

    const int i = pItem->row();

    QTableWidgetItem* entry = moduleTable->item(i, 0);
    QTableWidgetItem* checkStatus = moduleTable->item(i, 2);
    QTableWidgetItem* itemPriority = moduleTable->item(i, 1);
    //  Not used programmatically now: QTableWidgetItem* itemPath = moduleTable->item(i, 3);
    if (!entry || !checkStatus || !itemPriority || !mpHost->mInstalledModules.contains(entry->text())) {
        helpButton->setDisabled(true);
        if (checkStatus) {
            checkStatus->setCheckState(Qt::Unchecked);
            checkStatus->setFlags(Qt::NoItemFlags);
        }
        return;
    }

    helpButton->setDisabled(moduleHelpUrl(entry->text()).isEmpty());
}

QString dlgModuleManager::moduleHelpUrl(const QString& moduleName) const
{
    const QString url = mpHost->mModuleInfo.value(moduleName).value(qsl("helpURL"));
    if (!url.isEmpty()) {
        return url;
    }
    // fall back to the legacy source populated by XML-imported <HelpPackage> data
    return mpHost->moduleHelp.value(moduleName).value(qsl("helpURL"));
}

void dlgModuleManager::slot_moduleChanged(QTableWidgetItem* pItem)
{
    if (!mpHost) {
        return;
    }

    const int i = pItem->row();

    QStringList moduleStringList;
    QTableWidgetItem* entry = moduleTable->item(i, 0);
    QTableWidgetItem* checkStatus = moduleTable->item(i, 2);
    QTableWidgetItem* itemPriority = moduleTable->item(i, 1);
    if (!entry || !checkStatus || !itemPriority || !mpHost->mInstalledModules.contains(entry->text())) {
        return;
    }
    moduleStringList = mpHost->mInstalledModules.value(entry->text());
    if (checkStatus->checkState() == Qt::Checked) {
        moduleStringList[1] = QLatin1String("1");
    } else {
        moduleStringList[1] = QLatin1String("0");
    }
    mpHost->mInstalledModules[entry->text()] = moduleStringList;
    mpHost->mModulePriorities[entry->text()] = itemPriority->text().toInt();
}

void dlgModuleManager::slot_helpModule()
{
    if (!mpHost) {
        return;
    }
    const int cRow = moduleTable->currentRow();
    QTableWidgetItem* pI = moduleTable->item(cRow, 0);
    if (!pI) {
        return;
    }
    const QString helpUrl = moduleHelpUrl(pI->text());
    if (helpUrl.isEmpty()) {
        return;
    }
    if (!mudlet::self()->openWebPage(helpUrl)) {
        //failed first open, try for a module related path
        QTableWidgetItem* item = moduleTable->item(cRow, 3);
        if (!item) {
            return;
        }
        const QString itemPath = item->text();
        QStringList path = itemPath.split(QDir::separator());
        path.pop_back();
        path.append(QDir::separator());
        path.append(helpUrl);
        const QString path2 = path.join(QString());
        if (!mudlet::self()->openWebPage(path2)) {
            helpButton->setDisabled(true);
        }
    }
}

// Sheets go on the shell, not the dialog, as in every window that has adopted the design: a sheet
// on the dialog would be lost to any profile stylesheet given to it
void dlgModuleManager::buildShell()
{
    mpShell = new QWidget(this);
    mpShell->setObjectName(qsl("modulesShell"));
    uiDesign::markAsShellSurface(mpShell);
    auto* pShellLayout = new QVBoxLayout(mpShell);
    pShellLayout->setContentsMargins(scmModulesInset, scmModulesInset, scmModulesInset, scmModulesInset);
    pShellLayout->setSpacing(scmModulesInset);

    for (QWidget* pWidget : std::initializer_list<QWidget*>{moduleTable, textEdit, label_importStatus, widget_2}) {
        uiDesign::removeFromLayoutTree(gridLayout, pWidget);
    }
    delete gridLayout;
    gridLayout = nullptr;
    auto* pDialogLayout = new QVBoxLayout(this);
    pDialogLayout->setContentsMargins(0, 0, 0, 0);
    pDialogLayout->addWidget(mpShell);

    mpIntro = new QLabel(mpShell);
    mpIntro->setObjectName(qsl("modulesIntro"));
    mpIntro->setWordWrap(true);
    //: Module manager - one line above the list of modules, steering a new player to the right window
    mpIntro->setText(tr("Most players want the Package Manager instead. A module is a package kept in a file of its own, so that several profiles can share it."));
    pShellLayout->addWidget(mpIntro);

    pShellLayout->addWidget(moduleTable, 1);

    // Over the table rather than in its place, so the headings still say what a row would hold
    mpEmptyState = new QLabel(moduleTable->viewport());
    mpEmptyState->setObjectName(qsl("modulesEmptyState"));
    mpEmptyState->setWordWrap(true);
    mpEmptyState->setAlignment(Qt::AlignCenter);
    mpEmptyState->setAttribute(Qt::WA_TransparentForMouseEvents);
    //: Module manager - shown in the empty list of modules
    mpEmptyState->setText(tr("This profile has no modules. Install adds one from a file."));
    mpEmptyState->hide();
    auto* pEmptyStateLayout = new QVBoxLayout(moduleTable->viewport());
    pEmptyStateLayout->addWidget(mpEmptyState);

    // An explanation to read, not a field to type in, so it loses the sunken box
    textEdit->setFrameShape(QFrame::NoFrame);
    textEdit->setMinimumHeight(scmExplanationMinimumHeight);
    pShellLayout->addWidget(textEdit);

    label_importStatus->hide();
    mpNotice = new dlgSystemMessageArea(mpShell);
    mpNotice->setObjectName(qsl("modulesNotice"));
    mpNotice->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Maximum);
    if (QLayout* pNoticeLayout = mpNotice->layout()) {
        pNoticeLayout->setContentsMargins(0, 0, 0, 0);
    }
    mpNotice->notificationAreaIconLabelError->hide();
    mpNotice->notificationAreaIconLabelInformation->hide();
    mpNotice->notificationAreaIconLabelWarning->show();
    // It reports file names, and a '<' in one would otherwise be taken for markup
    mpNotice->notificationAreaMessageBox->setTextFormat(Qt::PlainText);
    mpNotice->hide();
    pShellLayout->addWidget(mpNotice);
    connect(mpNotice->messageAreaCloseButton, &QAbstractButton::clicked, mpNotice, &QWidget::hide);

    // The .ui file orders the row by drawing it right to left, which also puts every button's glyph after its words
    widget_2->unsetLayoutDirection();
    for (QPushButton* pButton : {helpButton, installButton, uninstallButton}) {
        horizontalLayout->removeWidget(pButton);
        horizontalLayout->addWidget(pButton);
    }
    pShellLayout->addWidget(widget_2, 0, Qt::AlignTrailing);
}

void dlgModuleManager::slot_applyAppearance()
{
    applyModuleManagerShellStyle();
}

void dlgModuleManager::applyModuleManagerShellStyle()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QString table = qsl("QTableWidget#moduleTable");

    mpShell->setStyleSheet(qsl("#modulesShell { background-color: %1; }").arg(tokens.page.name()) + uiDesign::buttonStyleSheet(tokens, qsl("#modulesShell"))
                           + qsl("#modulesShell QTextEdit#textEdit { background: transparent; border: none; color: %1; }").arg(tokens.mutedText.name())
                           + qsl("#modulesIntro, #modulesEmptyState { color: %1; background: transparent; }").arg(tokens.mutedText.name()) + uiDesign::itemCheckMarkStyleSheet(table, tokens)
                           + uiDesign::scrollBarStyleSheet(table, tokens, tokens.field) + uiDesign::scrollBarStyleSheet(qsl("#modulesShell QTextEdit#textEdit"), tokens, tokens.page));

    // Tinted pixmaps keep the old appearance's ink until taken again here
    installButton->setIcon(uiDesign::tintedIcon(qsl(":/icons/packages-install-file.svg"), tokens));
    uninstallButton->setIcon(uiDesign::tintedIcon(qsl(":/icons/editor-delete.svg"), tokens));
    helpButton->setIcon(uiDesign::tintedIcon(qsl(":/icons/about-docs.svg"), tokens));
    for (QPushButton* pButton : {installButton, uninstallButton, helpButton}) {
        pButton->setIconSize(QSize(scmModulesButtonGlyphSize, scmModulesButtonGlyphSize));
    }
    mpNotice->messageAreaCloseButton->setIcon(uiDesign::tintedIcon(qsl(":/icons/editor-clear.svg"), tokens));
    mpNotice->messageAreaCloseButton->setIconSize(QSize(scmModulesButtonGlyphSize, scmModulesButtonGlyphSize));

    uiDesign::keepClickFocusOffControls(mpShell);
}

// No timeout: a failure that hides itself can go unread. The next install clears it too.
void dlgModuleManager::showImportStatus(const QString& message)
{
    mpNotice->notificationAreaMessageBox->setText(message);
    mpNotice->show();
}

void dlgModuleManager::closeEvent(QCloseEvent* event)
{
    if (mpHost) {
        emit moduleManagerClosing(mpHost->getName());
    }
    QDialog::closeEvent(event);
}

/***************************************************************************
 *   Copyright (C) 2011 by Chris Mitchell                                  *
 *   Copyright (C) 2021 by Manuel Wegmann - wegmann.manuel@yahoo.com       *
 *   Copyright (C) 2021-2022 by Stephen Lyons - slysven1@pm.me             *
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
#include <QHeaderView>
#include <QMessageBox>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

static constexpr int scmModulesInset = uiDesign::scmTabPaneInset * 2;
// The .ui's grid gave the explanation this much; the table stretches and would take it all
static constexpr int scmExplanationMinimumHeight = 230;
static constexpr int scmModulesButtonGlyphSize = 16;
static constexpr int scmNameColumn = 0;
static constexpr int scmPriorityColumn = 1;
static constexpr int scmSyncColumn = 2;
static constexpr int scmLocationColumn = 3;

namespace {
// Each column sorts by its own value, then in load order: Host keeps priorities in a QMap, so modules of one priority
// load by name compared with case, "Zed" before "beta". The Name column alone sorts without regard to case
class ModuleTableItem : public QTableWidgetItem
{
public:
    bool operator<(const QTableWidgetItem& other) const override
    {
        switch (column()) {
        case scmPriorityColumn:
            if (const int mine = data(Qt::EditRole).toInt(), theirs = other.data(Qt::EditRole).toInt(); mine != theirs) {
                return mine < theirs;
            }
            break;
        case scmSyncColumn:
            if (checkState() != other.checkState()) {
                return checkState() < other.checkState();
            }
            break;
        case scmLocationColumn:
            if (const int byLetters = text().compare(other.text(), Qt::CaseInsensitive)) {
                return byLetters < 0;
            }
            break;
        default:
            return nameBefore(text(), other.text());
        }
        return moduleName(*this) < moduleName(other);
    }

private:
    static QString moduleName(const QTableWidgetItem& item)
    {
        if (item.column() == scmNameColumn) {
            return item.text();
        }
        const QTableWidget* pTable = item.tableWidget();
        const QTableWidgetItem* pName = pTable ? pTable->item(item.row(), scmNameColumn) : nullptr;
        return pName ? pName->text() : QString();
    }

    static bool nameBefore(const QString& mine, const QString& theirs)
    {
        const int byLetters = mine.compare(theirs, Qt::CaseInsensitive);
        return byLetters ? byLetters < 0 : mine < theirs;
    }
};
} // namespace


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

    QStringList sl;
    sl << tr("Module Name") << tr("Priority") << tr("Sync") << tr("Module Location");
    moduleTable->setHorizontalHeaderLabels(sl);
    // With sorting on, Qt moves a row as soon as its sort column gets an item, and the cells set after that would
    // land in whichever row took its place
    moduleTable->setSortingEnabled(false);
    moduleTable->setRowCount(0);
    // The table sorts the rows itself once filled
    const QStringList modules = mpHost->mInstalledModules.keys();
    for (const QString& pModule : modules) {
        const int row = moduleTable->rowCount();
        moduleTable->insertRow(row);
        auto masterModule = new ModuleTableItem();
        auto itemEntry = new ModuleTableItem();
        auto itemLocation = new ModuleTableItem();
        auto itemPriority = new ModuleTableItem();
        QStringList moduleInfo = mpHost->mInstalledModules[pModule];

        masterModule->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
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
        itemEntry->setToolTip(utils::richText(moduleName.toHtmlEscaped()));
        itemEntry->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
        itemLocation->setText(moduleInfo[0]);
        itemLocation->setToolTip(utils::richText(moduleInfo[0]));         // show the full path in a tooltip, in case it doesn't fit in the table
        itemLocation->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled); // disallow editing of module path, because that is not saved
        itemPriority->setData(Qt::EditRole, mpHost->mModulePriorities[moduleName]);
        itemPriority->setTextAlignment(Qt::AlignTrailing | Qt::AlignVCenter);
        moduleTable->setItem(row, scmNameColumn, itemEntry);
        moduleTable->setItem(row, scmPriorityColumn, itemPriority);
        moduleTable->setItem(row, scmSyncColumn, masterModule);
        moduleTable->setItem(row, scmLocationColumn, itemLocation);
    }
    moduleTable->setSortingEnabled(true);
    fitNameColumn();
}

// As wide as the longest name, but never more than a third of the table, so a long name cannot push the other
// columns out of a table that does not scroll sideways
void dlgModuleManager::fitNameColumn()
{
    moduleTable->resizeColumnToContents(scmNameColumn);
    const int cap = moduleTable->viewport()->width() / 3;
    if (moduleTable->horizontalHeader()->sectionSize(scmNameColumn) > cap) {
        moduleTable->horizontalHeader()->resizeSection(scmNameColumn, cap);
    }
}

bool dlgModuleManager::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == moduleTable->viewport() && event->type() == QEvent::Resize) {
        fitNameColumn();
    }
    return QDialog::eventFilter(watched, event);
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

    pShellLayout->addWidget(moduleTable, 1);
    moduleTable->verticalHeader()->hide();
    moduleTable->setShowGrid(false);
    moduleTable->setAlternatingRowColors(false);
    // The location takes what the other columns leave and loses the middle of a long path, keeping the file's name;
    // its tooltip has the whole path
    moduleTable->setTextElideMode(Qt::ElideMiddle);
    // Wrapped, a path breaks at a slash and is cut at its end instead
    moduleTable->setWordWrap(false);
    moduleTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QHeaderView* pHeader = moduleTable->horizontalHeader();
    pHeader->setSectionResizeMode(QHeaderView::ResizeToContents);
    pHeader->setSectionResizeMode(scmNameColumn, QHeaderView::Fixed);
    pHeader->setSectionResizeMode(scmLocationColumn, QHeaderView::Stretch);
    moduleTable->viewport()->installEventFilter(this);
    pHeader->setDefaultAlignment(Qt::AlignLeading | Qt::AlignVCenter);
    // Or every heading turns bold while a row is chosen, and the header shifts as the choice comes and goes
    pHeader->setHighlightSections(false);
    // Load order, which the explanation below the table describes
    pHeader->setSortIndicator(scmPriorityColumn, Qt::AscendingOrder);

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

    mpShell->setStyleSheet(qsl("#modulesShell { background-color: %1; }").arg(tokens.page.name()) + uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(mpShell), qsl("#modulesShell"))
                           + qsl("#modulesShell QTextEdit#textEdit { background: transparent; border: none; color: %1; }").arg(tokens.mutedText.name()) + uiDesign::tableStyleSheet(table, tokens)
                           + uiDesign::itemCheckMarkStyleSheet(table, tokens) + uiDesign::scrollBarStyleSheet(table, tokens, tokens.field)
                           + uiDesign::scrollBarStyleSheet(qsl("#modulesShell QTextEdit#textEdit"), tokens, tokens.page));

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

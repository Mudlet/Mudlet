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

#include <QHeaderView>
#include <QMessageBox>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "HostDialogs.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "dlgModuleManager.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// The Module Manager's table is rebuilt in place, and installPackage() and
// uninstallPackage() rebuild it behind the user's back whenever a module goes
// in or out while the dialog is open. What is listed afterwards has to be what
// is installed - no leftovers of the previous listing, and nothing still shown
// for a module that has gone.
//
// A spec cannot reach this: the dialog is C++ only, with no Lua way to open it
// or to read a row back out of it.
class ModuleManagerListingTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = "Test-ModuleManagerListing";
    QString mpPort;
    const QString mpLocalhost = "localhost";

    // Four is the smallest number that shows the leftovers: a clear that
    // advances past a row each time it removes one leaves every other row.
    const QStringList mModuleNames{qsl("listing-a"), qsl("listing-b"), qsl("listing-c"), qsl("listing-d")};

    void listModules(Host* host)
    {
        for (const QString& name : mModuleNames) {
            host->mInstalledModules[name] = QStringList{qsl("%1/%2.xml").arg(MudletApp::getMudletPath(enums::profileHomePath, mpHostname), name), qsl("0")};
            host->mModulePriorities[name] = 0;
        }
    }

    void seedOrderModules(Host* host)
    {
        const QList<std::pair<QString, int>> modules{{qsl("beta"), 0}, {qsl("Alpha"), 0}, {qsl("gamma"), -1}, {qsl("delta"), 2}, {qsl("Zed"), 0}};
        for (const auto& [name, priority] : modules) {
            host->mInstalledModules[name] = QStringList{qsl("%1/%2.xml").arg(MudletApp::getMudletPath(enums::profileHomePath, mpHostname), name), qsl("0")};
            host->mModulePriorities[name] = priority;
        }
    }

    QStringList rowNames(dlgModuleManager* manager) const
    {
        QStringList names;
        for (int row = 0; row < manager->moduleTable->rowCount(); ++row) {
            auto* item = manager->moduleTable->item(row, 0);
            names << (item ? item->text() : QString());
        }
        return names;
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
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mpLocalhost, 0);
        mpPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mpHostname);
    }

    void cleanup()
    {
        if (auto* self = mudlet::self()) {
            if (auto* host = self->getActiveHost()) {
                QTest::qWait(50ms);
                host->waitForProfileSave();
            }
        }
        delete mpServer;
        mpServer = nullptr;
        delete mudlet::self();
        deleteProfileDirectory(mpHostname);
    }

    // Installing a module while the dialog is open rebuilds the table, and a
    // rebuild that does not clear what was there first shows the modules that
    // survived the clear twice over.
    void test_rebuildingTheListingDoesNotLeaveTheOldOneBehind()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        listModules(host);

        auto* manager = new dlgModuleManager(nullptr, host);
        QCOMPARE(rowNames(manager), mModuleNames);

        // what installPackage() and uninstallPackage() do to the open dialog
        manager->layoutModules();
        QCOMPARE(rowNames(manager), mModuleNames);

        delete manager;
    }

    // A module taken away by a script, or by the other dialog, has to leave the
    // listing with it - a row for a module that is not installed offers the
    // user a removal that can only be refused.
    void test_aModuleUninstalledElsewhereLeavesTheListing()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        listModules(host);

        auto* manager = new dlgModuleManager(nullptr, host);
        QCOMPARE(rowNames(manager), mModuleNames);

        QVERIFY2(host->uninstallPackage(qsl("listing-b"), enums::PackageModuleType::ModuleFromScript), "The seeded module could not be uninstalled");
        QVERIFY2(!host->mInstalledModules.contains(qsl("listing-b")), "The module was answered yes but is still listed by the profile");

        QCOMPARE(rowNames(manager), QStringList({qsl("listing-a"), qsl("listing-c"), qsl("listing-d")}));

        delete manager;
    }

    // A script turning a module's sync on or off ticks or clears its box in
    // the open dialog, which does not rebuild its listing for that.
    void test_aScriptChangingAModulesSyncShowsInTheOpenDialog()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        listModules(host);

        mudlet::self()->slot_moduleManager();
        dlgModuleManager* manager = HostDialogs::of(host).mpModuleManager;
        QVERIFY2(manager, "The module manager did not open for the profile");
        const int row = rowNames(manager).indexOf(qsl("listing-c"));
        QVERIFY2(row >= 0, "The seeded module is not listed");
        QCOMPARE(manager->moduleTable->item(row, 2)->checkState(), Qt::Unchecked);

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("enableModuleSync(\"listing-c\")")));
        QCOMPARE(manager->moduleTable->item(row, 2)->checkState(), Qt::Checked);

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("disableModuleSync(\"listing-c\")")));
        QCOMPARE(manager->moduleTable->item(row, 2)->checkState(), Qt::Unchecked);

        delete manager;
    }

    void test_aScriptChangingAModulesSyncKeepsThePriorityItSet()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        listModules(host);

        mudlet::self()->slot_moduleManager();
        dlgModuleManager* manager = HostDialogs::of(host).mpModuleManager;
        QVERIFY2(manager, "The module manager did not open for the profile");
        manager->show();
        QVERIFY(QTest::qWaitForWindowExposed(manager));

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setModulePriority(\"listing-c\", 7) enableModuleSync(\"listing-c\")")));
        QCOMPARE(host->mModulePriorities.value(qsl("listing-c")), 7);
        int row = rowNames(manager).indexOf(qsl("listing-c"));
        QVERIFY2(row >= 0, "The seeded module is not listed");
        QCOMPARE(manager->moduleTable->item(row, 1)->text(), qsl("7"));

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setModulePriority(\"listing-c\", 9) disableModuleSync(\"listing-c\")")));
        QCOMPARE(host->mModulePriorities.value(qsl("listing-c")), 9);
        row = rowNames(manager).indexOf(qsl("listing-c"));
        QCOMPARE(manager->moduleTable->item(row, 1)->text(), qsl("9"));

        // The sync call alone must leave the priority be, even when the row is behind the host
        host->mModulePriorities[qsl("listing-c")] = 11;
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("enableModuleSync(\"listing-c\") disableModuleSync(\"listing-c\")")));
        QCOMPARE(host->mModulePriorities.value(qsl("listing-c")), 11);
        host->mModulePriorities[qsl("listing-c")] = 9;

        // A box the user ticks after the script ran saves the row's priority, so the row must show the script's
        manager->moduleTable->item(row, 2)->setCheckState(Qt::Checked);
        QCOMPARE(host->mInstalledModules.value(qsl("listing-c")).at(1), qsl("1"));
        QCOMPARE(host->mModulePriorities.value(qsl("listing-c")), 9);

        delete manager;
    }

    // The box is found by the module's name alone: another row's location
    // can read the same, and a module installed since the dialog listed its
    // modules has no row to tick
    void test_aScriptChangingAnUnlistedModulesSyncTicksNoOtherRow()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        listModules(host);

        mudlet::self()->slot_moduleManager();
        dlgModuleManager* manager = HostDialogs::of(host).mpModuleManager;
        QVERIFY2(manager, "The module manager did not open for the profile");
        const int row = rowNames(manager).indexOf(qsl("listing-c"));
        QVERIFY2(row >= 0, "The seeded module is not listed");
        const QString location = manager->moduleTable->item(row, 3)->text();
        QVERIFY2(!location.isEmpty(), "SETUP: the seeded module shows no location");
        host->mInstalledModules[location] = QStringList{location, qsl("0")};
        host->mModulePriorities[location] = 0;
        QVERIFY2(!rowNames(manager).contains(location), "SETUP: the dialog listed the new module, so it has a row of its own to tick");

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("enableModuleSync([[%1]])").arg(location)));
        QCOMPARE(host->mInstalledModules[location].at(1), qsl("1"));
        QCOMPARE(manager->moduleTable->item(row, 2)->checkState(), Qt::Unchecked);

        host->mInstalledModules.remove(location);
        host->mModulePriorities.remove(location);
        delete manager;
    }

    // Help opens the page of the current row, so it has to follow that row
    // when the arrow keys or a rebuild move it, not just when it is clicked
    void test_helpFollowsTheCurrentModuleWithoutAClick()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        listModules(host);
        host->mModuleInfo[qsl("listing-a")][qsl("helpURL")] = qsl("https://example.invalid/listing-a");

        auto* manager = new dlgModuleManager(nullptr, host);
        const int withHelp = rowNames(manager).indexOf(qsl("listing-a"));
        const int withoutHelp = rowNames(manager).indexOf(qsl("listing-b"));
        QVERIFY(withHelp >= 0 && withoutHelp >= 0);

        manager->moduleTable->setCurrentCell(withHelp, 0);
        QVERIFY2(manager->helpButton->isEnabled(), "Help stayed off for a module that has a help page");
        manager->moduleTable->setCurrentCell(withoutHelp, 0);
        QVERIFY2(!manager->helpButton->isEnabled(), "Help stayed on for a module without a help page");
        manager->moduleTable->setCurrentCell(withHelp, 0);
        QVERIFY(manager->helpButton->isEnabled());

        manager->layoutModules();
        QCOMPARE(manager->moduleTable->currentRow(), -1);
        QVERIFY2(!manager->helpButton->isEnabled(), "Help stayed on after the rebuild left no module current");

        host->mModuleInfo.remove(qsl("listing-a"));
        delete manager;
    }

    // Ctrl-clicking a second module adds it to the selection, and the remove
    // button then takes away every selected module, not just the last clicked
    void test_removingSeveralSelectedModulesRemovesThemAll()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        listModules(host);

        mudlet::self()->slot_moduleManager();
        dlgModuleManager* manager = HostDialogs::of(host).mpModuleManager;
        QVERIFY2(manager, "The module manager did not open for the profile");
        manager->show();
        QVERIFY(QTest::qWaitForWindowExposed(manager));

        QVERIFY2(clickModule(manager, qsl("listing-b"), Qt::NoModifier), "SETUP: the first module to remove is not listed");
        QVERIFY2(clickModule(manager, qsl("listing-d"), Qt::ControlModifier), "SETUP: the second module to remove is not listed");
        // A refused removal opens a modal box, which would hang the test rather than fail it
        bool warned = false;
        auto* boxCloser = new QTimer(manager);
        connect(boxCloser, &QTimer::timeout, boxCloser, [&warned]() {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                warned = true;
                box->reject();
            }
        });
        boxCloser->start(50ms);
        manager->uninstallButton->click();
        boxCloser->stop();
        QVERIFY2(!warned, "A selected module's removal was refused");

        QCOMPARE(rowNames(manager), QStringList({qsl("listing-a"), qsl("listing-c")}));
        QVERIFY(!host->mInstalledModules.contains(qsl("listing-b")));
        QVERIFY(!host->mInstalledModules.contains(qsl("listing-d")));
        QVERIFY(host->mInstalledModules.contains(qsl("listing-a")));
        QVERIFY(host->mInstalledModules.contains(qsl("listing-c")));

        delete manager;
    }

    // Load order: priority, then name compared with case, as Host walks mModulePriorities. Names chosen so
    // a sort without regard to case ("beta" before "Zed") or a name-only sort gives a different order.
    void test_theTableOpensInLoadOrder()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        seedOrderModules(host);

        // The order Host loads them in
        QMap<int, QStringList> byPriority;
        for (auto it = host->mModulePriorities.cbegin(); it != host->mModulePriorities.cend(); ++it) {
            byPriority[it.value()] << it.key();
        }
        QStringList loadOrder;
        for (const QStringList& names : std::as_const(byPriority)) {
            loadOrder << names;
        }

        auto* manager = new dlgModuleManager(nullptr, host);
        QCOMPARE(rowNames(manager), loadOrder);
        QCOMPARE(rowNames(manager), QStringList({qsl("gamma"), qsl("Alpha"), qsl("Zed"), qsl("beta"), qsl("delta")}));
        QCOMPARE(manager->moduleTable->horizontalHeader()->sortIndicatorSection(), 1);
        QCOMPARE(manager->moduleTable->horizontalHeader()->sortIndicatorOrder(), Qt::AscendingOrder);
        delete manager;
    }

    void test_clickingAHeadingSortsByItWithoutRegardToCase()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        seedOrderModules(host);

        auto* manager = new dlgModuleManager(nullptr, host);
        manager->show();
        QVERIFY(QTest::qWaitForWindowExposed(manager));
        QHeaderView* header = manager->moduleTable->horizontalHeader();
        const auto clickHeading = [header](const int section) {
            QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(header->sectionViewportPosition(section) + header->sectionSize(section) / 2, header->height() / 2));
        };
        QVERIFY2(manager->moduleTable->isSortingEnabled(), "clicking a heading does not sort the table");

        clickHeading(0);
        QCOMPARE(rowNames(manager), QStringList({qsl("Alpha"), qsl("beta"), qsl("delta"), qsl("gamma"), qsl("Zed")}));
        clickHeading(0);
        QCOMPARE(rowNames(manager), QStringList({qsl("Zed"), qsl("gamma"), qsl("delta"), qsl("beta"), qsl("Alpha")}));

        // A rebuild keeps the order the player chose
        manager->layoutModules();
        QCOMPARE(rowNames(manager), QStringList({qsl("Zed"), qsl("gamma"), qsl("delta"), qsl("beta"), qsl("Alpha")}));

        clickHeading(1);
        QCOMPARE(rowNames(manager), QStringList({qsl("gamma"), qsl("Alpha"), qsl("Zed"), qsl("beta"), qsl("delta")}));
        delete manager;
    }

    // With sorting on, Qt moves a row as soon as its sort column gets an item, so the cells
    // set after that land in whichever row took its place
    void test_everyRowShowsItsOwnModulesDetails()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        seedOrderModules(host);
        host->mInstalledModules[qsl("beta")][1] = qsl("1");

        auto* manager = new dlgModuleManager(nullptr, host);
        for (const int section : {1, 0, 2, 3}) {
            manager->moduleTable->sortByColumn(section, Qt::AscendingOrder);
            manager->layoutModules();
            for (int row = 0; row < manager->moduleTable->rowCount(); ++row) {
                for (int column = 0; column < manager->moduleTable->columnCount(); ++column) {
                    QVERIFY2(manager->moduleTable->item(row, column),
                             qPrintable(qsl("sorted by column %1, row %2 has no cell in column %3").arg(QString::number(section), QString::number(row), QString::number(column))));
                }
                const QString name = manager->moduleTable->item(row, 0)->text();
                const QString why = qsl("sorted by column %1, row %2 (%3)").arg(QString::number(section), QString::number(row), name);
                QVERIFY2(manager->moduleTable->item(row, 3)->text().endsWith(qsl("/%1.xml").arg(name)), qPrintable(why + qsl(" shows the location ") + manager->moduleTable->item(row, 3)->text()));
                QVERIFY2(manager->moduleTable->item(row, 1)->text().toInt() == host->mModulePriorities.value(name),
                         qPrintable(why + qsl(" shows the priority ") + manager->moduleTable->item(row, 1)->text()));
                QVERIFY2((manager->moduleTable->item(row, 2)->checkState() == Qt::Checked) == (name == qsl("beta")), qPrintable(why + qsl(" shows the wrong Sync state")));
            }
        }
        delete manager;
    }

    // Resizing every column to its contents pushed a long location out past a scroll bar,
    // taking the Module Location heading with it
    void test_theLocationStaysInViewAfterARebuild()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        seedOrderModules(host);
        host->mInstalledModules[qsl("delta")][0] = qsl("%1/%2/delta.xml").arg(MudletApp::getMudletPath(enums::profileHomePath, mpHostname), QString(300, QLatin1Char('d')));

        auto* manager = new dlgModuleManager(nullptr, host);
        manager->resize(600, 481);
        manager->show();
        QVERIFY(QTest::qWaitForWindowExposed(manager));
        manager->layoutModules();
        QCoreApplication::processEvents();

        QTableWidget* table = manager->moduleTable;
        QHeaderView* header = table->horizontalHeader();
        int total = 0;
        for (int section = 0; section < header->count(); ++section) {
            total += header->sectionSize(section);
        }
        QVERIFY2(total <= table->viewport()->width(), qPrintable(qsl("the columns take %1px of a %2px table").arg(QString::number(total), QString::number(table->viewport()->width()))));
        QVERIFY2(!table->horizontalScrollBar()->isVisible(), "the table scrolls sideways");
        QVERIFY2(header->sectionViewportPosition(3) + header->sectionSize(3) <= table->viewport()->width(), "the Module Location heading is cut off");
        QVERIFY2(header->sectionSize(3) >= table->viewport()->width() / 3, qPrintable(qsl("the location column is only %1px wide").arg(header->sectionSize(3))));
        QCOMPARE(table->textElideMode(), Qt::ElideMiddle);
        delete manager;
    }

    // With the sideways scroll bar gone, a long name must not push the other columns out of the table
    void test_aLongNameLeavesTheOtherColumnsInView()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        seedOrderModules(host);
        const QString longName = qsl("a_module_whose_name_runs_on_") + QString(100, QLatin1Char('n'));
        host->mInstalledModules[longName] = QStringList{qsl("%1/long.xml").arg(MudletApp::getMudletPath(enums::profileHomePath, mpHostname)), qsl("0")};
        host->mModulePriorities[longName] = 0;

        auto* manager = new dlgModuleManager(nullptr, host);
        manager->resize(900, 481);
        manager->show();
        QVERIFY(QTest::qWaitForWindowExposed(manager));
        manager->layoutModules();
        QTableWidget* table = manager->moduleTable;
        QHeaderView* header = table->horizontalHeader();
        QVERIFY2(table->fontMetrics().horizontalAdvance(longName) > table->viewport()->width(), "SETUP: the long name fits in the table, so it could not push anything out");

        // Narrowed after the fill too, as a player can
        for (const int width : {900, 600}) {
            manager->resize(width, 481);
            QCoreApplication::processEvents();
            const int viewportWidth = table->viewport()->width();
            for (int section = 1; section < header->count(); ++section) {
                QVERIFY2(header->sectionViewportPosition(section) + header->sectionSize(section) <= viewportWidth,
                         qPrintable(qsl("at %1px column %2 ends at %3px of a %4px table")
                                            .arg(QString::number(width),
                                                 QString::number(section),
                                                 QString::number(header->sectionViewportPosition(section) + header->sectionSize(section)),
                                                 QString::number(viewportWidth))));
            }
            QVERIFY2(header->sectionSize(3) >= viewportWidth / 4,
                     qPrintable(qsl("at %1px the location column is only %2px wide").arg(QString::number(width), QString::number(header->sectionSize(3)))));
        }

        const auto matches = table->findItems(longName, Qt::MatchExactly);
        QVERIFY2(!matches.isEmpty() && matches.first()->column() == 0, "the long name is not in the table");
        QVERIFY2(matches.first()->toolTip().contains(longName), "a shortened name has no tooltip with the whole name");
        delete manager;
    }

    // An import asked for while the profile is saving still says why it failed,
    // not just in the console behind this window once the save is over
    void test_aFailedImportDuringASaveSaysWhy()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");

        auto* manager = new dlgModuleManager(nullptr, host);
        host->saveProfile();
        QVERIFY2(host->currentlySavingProfile(), "SETUP: the save had already finished, so the import would not have been put off");
        const QString msg = manager->installModuleFiles(QStringList({qsl("%1/no-such-module.xml").arg(mConfigDir.path())}));
        host->waitForProfileSave();
        delete manager;

        QVERIFY2(msg.contains(qsl("could not open file")), qPrintable(qsl("The notice did not say why the file was refused: %1").arg(msg)));
    }

    // The reason a file was refused otherwise goes only to the main console, behind the dialog
    void test_aFailedImportSaysWhy()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");

        auto* manager = new dlgModuleManager(nullptr, host);
        const QString msg = manager->installModuleFiles(QStringList({qsl("%1/no-such-module.xml").arg(mConfigDir.path()), qsl("%1/also-missing.xml").arg(mConfigDir.path())}));
        delete manager;

        // The reason repeats the path, so check the name where the line leads with it
        QVERIFY2(msg.contains(qsl("Failed to import also-missing.xml: ")), qPrintable(qsl("The second refused file was not named: %1").arg(msg)));
        QVERIFY2(msg.count(QLatin1Char('\n')) == 1, qPrintable(qsl("The two refusals are not on lines of their own: %1").arg(msg)));

        QVERIFY2(msg.contains(qsl("Failed to import no-such-module.xml: ")), qPrintable(qsl("The refused file was not named: %1").arg(msg)));
        QVERIFY2(msg.contains(qsl("could not open file")), qPrintable(qsl("The notice did not say why the file was refused: %1").arg(msg)));
    }

    // Refusals are gathered into one message: a single module is named on its
    // own, several are listed together
    void test_refusedRemovalsAreReportedTogether()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        listModules(host);

        auto* manager = new dlgModuleManager(nullptr, host);
        for (const QString& gone : {qsl("listing-b"), qsl("listing-c")}) {
            host->mInstalledModules.remove(gone);
            host->mModulePriorities.remove(gone);
        }

        QCOMPARE(manager->removeModules(QStringList({qsl("listing-a"), qsl("listing-b"), qsl("listing-c")})),
                 qsl("These are no longer installed, so there was nothing to remove: listing-b, listing-c."));
        QVERIFY2(!host->mInstalledModules.contains(qsl("listing-a")), "The module still installed was not removed alongside the ones already gone");

        QCOMPARE(manager->removeModules(QStringList({qsl("listing-b")})), qsl("\"listing-b\" is no longer installed, so there was nothing to remove."));
        QCOMPARE(manager->removeModules(QStringList({qsl("listing-d")})), QString());

        delete manager;
    }

    // A save really running is still the thing to say, naming every module
    // it turned away
    void test_aRemovalRefusedByASaveStillSaysSo()
    {
        auto* host = startProfile();
        QVERIFY2(host, "Could not start the profile");
        listModules(host);

        auto* manager = new dlgModuleManager(nullptr, host);
        host->saveProfile();
        QVERIFY2(host->currentlySavingProfile(), "SETUP: the save had already finished, so nothing would be refused for it");

        QCOMPARE(manager->removeModules(QStringList({qsl("listing-a")})), qsl("\"listing-a\" could not be removed while the profile is being saved. Please try again in a moment."));
        QCOMPARE(manager->removeModules(QStringList({qsl("listing-a"), qsl("listing-b")})),
                 qsl("These could not be removed while the profile is being saved: listing-a, listing-b. Please try again in a moment."));
        QVERIFY(host->mInstalledModules.contains(qsl("listing-a")));
        QVERIFY(host->mInstalledModules.contains(qsl("listing-b")));

        host->waitForProfileSave();
        delete manager;
    }

private:
    bool clickModule(dlgModuleManager* manager, const QString& name, const Qt::KeyboardModifiers modifiers)
    {
        auto* item = manager->moduleTable->item(rowNames(manager).indexOf(name), 0);
        if (!item) {
            return false;
        }
        QTest::mouseClick(manager->moduleTable->viewport(), Qt::LeftButton, modifiers, manager->moduleTable->visualItemRect(item).center());
        return true;
    }

    Host* startProfile()
    {
        auto host = TestProfile::create(mpHostname, mpLocalhost, mpPort);
        if (!host) {
            return nullptr;
        }
        if (!TestProfile::waitForConnection(host)) {
            return nullptr;
        }
        return mudlet::self()->getActiveHost();
    }

    void deleteProfileDirectory(const QString& profileName) { TestProfile::removeProfileDirectory(profileName); }
};

#include "ModuleManagerListingTest.moc"
MUDLET_GROUPED_TEST_MAIN(ModuleManagerListingTest)

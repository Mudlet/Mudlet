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

#include <QAccessible>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextEdit>
#include <QThreadPool>
#include <QTimer>
#include <QTreeWidget>
#include <QtMath>
#include <QtTest/QtTest>

#include <chrono>
#include <memory>

#include "ActionUnit.h"
#include "AliasUnit.h"
#include "Host.h"
#include "KeyUnit.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "ScriptUnit.h"
#include "TAction.h"
#include "TAlias.h"
#include "TKey.h"
#include "TScript.h"
#include "TTimer.h"
#include "TTrigger.h"
#include "TelnetServerStub.h"
#include "TimerUnit.h"
#include "TriggerUnit.h"
#include "ctelnet.h"
#include "dlgPackageExporter.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// The package exporter dialog turns a profile's triggers, aliases, timers,
// scripts, keys and buttons into a .mpackage, and nothing but the dialog can do
// that: Lua's installPackage()/installModule() only ever read a package someone
// else built, so Package_spec.lua cannot reach a line of this file. Everything
// here is driven the way the dialog drives itself - the tree's check states, the
// metadata fields, and slot_exportPackage() - with the two QFileDialogs left
// alone; the export location comes from the "lastFileDialogLocation" setting
// that getActualPath() reads, which is what the picker writes anyway.
//
// The strongest assertion available is the round trip: export a package and
// install it back with the real package machinery, so the items, the assets and
// the config.lua metadata are checked by the code that has to read them for
// real rather than against a pinned byte layout.
class PackageExporterDialogTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QTemporaryDir mExportRoot;
    QString mExportDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mProfileName = qsl("Test-PackageExporterDialog");
    QString mPort; // assigned the stub's actual ephemeral port in init()
    const QString mLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    dlgPackageExporter* mpExporter = nullptr;
    QTimer* mpModalAnswerTimer = nullptr;
    int mAnsweredMessageBoxes = 0;
    bool mAnsweredPicker = false;
    QStringList mStagedPackageNames;

    QString profileHome() const { return MudletApp::getMudletPath(enums::profileHomePath, mProfileName); }

    QString packagePath(const QString& packageName) const { return qsl("%1/%2.mpackage").arg(mExportDir, packageName); }

    static QString stagingPath(const QString& packageName) { return qsl("%1/mudlet/%2").arg(QStandardPaths::writableLocation(QStandardPaths::TempLocation), packageName); }

    // Every export leaves a staging tree under the system temporary directory
    // that nothing else ever removes, so note the names down as they are used.
    QString notePackageName(const QString& packageName)
    {
        mStagedPackageNames << packageName;
        return packageName;
    }

    // A package name nothing else on the machine is exporting under. Every
    // export stages its work in <TempLocation>/mudlet/<package name>, which is
    // shared with every other Mudlet on the machine and wiped and rebuilt at
    // the start of each export, so two runs of this test using the same names
    // would delete each other's staging trees mid-zip.
    QString packageNamed(const QString& stem) { return notePackageName(qsl("%1-%2").arg(stem).arg(QCoreApplication::applicationPid())); }

    void openExporter()
    {
        delete mpExporter;
        mpExporter = new dlgPackageExporter(nullptr, mpHost);
    }

    QTreeWidget* tree() const { return mpExporter->findChild<QTreeWidget*>(qsl("treeWidget_exportSelection")); }
    QLabel* infoLabel() const { return mpExporter->findChild<QLabel*>(qsl("infoLabel")); }
    QLineEdit* lineEditNamed(const QString& name) const { return mpExporter->findChild<QLineEdit*>(name); }
    QComboBox* comboNamed(const QString& name) const { return mpExporter->findChild<QComboBox*>(name); }
    QPushButton* buttonNamed(const QString& name) const { return mpExporter->findChild<QPushButton*>(name); }
    QListWidget* addedFiles() const { return mpExporter->findChild<QListWidget*>(qsl("listWidget_addedFiles")); }
    QLineEdit* nameField() const { return lineEditNamed(qsl("lineEdit_packageName")); }
    QString selectionTitle() const { return mpExporter->findChild<QGroupBox*>(qsl("groupBox_exportSelection"))->title(); }
    static QString countedTitle(int items) { return dlgPackageExporter::tr("Select what to export (%n item(s))", nullptr, items); }

    // The Export button carries the ApplyRole so that pressing it does not close
    // the dialog, which is also how it is told apart from Close and Cancel.
    QPushButton* exportButton() const { return mpExporter->findChild<QDialogButtonBox*>(qsl("buttonBox"))->button(QDialogButtonBox::Apply); }
    static QPushButton* exportButtonOf(dlgPackageExporter* exporter) { return exporter->findChild<QDialogButtonBox*>(qsl("buttonBox"))->button(QDialogButtonBox::Apply); }

    // Cancel has the ResetRole, and is only shown while an export can still be stopped
    bool clickCancel()
    {
        auto* box = mpExporter->findChild<QDialogButtonBox*>(qsl("buttonBox"));
        for (auto* button : box->buttons()) {
            if (box->buttonRole(button) == QDialogButtonBox::ResetRole && !button->isHidden()) {
                button->click();
                return true;
            }
        }
        return false;
    }

    // A second exporter, open alongside mpExporter, with the named trigger ticked
    std::unique_ptr<dlgPackageExporter> openAnotherExporter(const QString& packageName, const QString& triggerName)
    {
        auto other = std::make_unique<dlgPackageExporter>(nullptr, mpHost);
        if (auto* item = itemNamed(other->findChild<QTreeWidget*>(qsl("treeWidget_exportSelection"))->topLevelItem(0), triggerName)) {
            item->setCheckState(0, Qt::Checked);
        }
        other->findChild<QLineEdit*>(qsl("lineEdit_packageName"))->setText(packageName);
        return other;
    }

    QTreeWidgetItem* triggersTop() const { return tree()->topLevelItem(0); }
    QTreeWidgetItem* aliasesTop() const { return tree()->topLevelItem(1); }
    QTreeWidgetItem* timersTop() const { return tree()->topLevelItem(2); }
    QTreeWidgetItem* scriptsTop() const { return tree()->topLevelItem(3); }
    QTreeWidgetItem* keysTop() const { return tree()->topLevelItem(4); }
    QTreeWidgetItem* buttonsTop() const { return tree()->topLevelItem(5); }

    static QTreeWidgetItem* itemNamed(QTreeWidgetItem* parent, const QString& name)
    {
        for (int i = 0; i < parent->childCount(); ++i) {
            if (parent->child(i)->text(0) == name) {
                return parent->child(i);
            }
        }
        return nullptr;
    }

    bool checkItem(QTreeWidgetItem* parent, const QString& name)
    {
        auto* item = itemNamed(parent, name);
        if (!item) {
            return false;
        }
        item->setCheckState(0, Qt::Checked);
        return true;
    }

    TTrigger* makeTrigger(const QString& name, TTrigger* parent, bool folder = false)
    {
        auto* trigger = new TTrigger(parent, mpHost);
        trigger->setName(name);
        trigger->setIsFolder(folder);
        if (!folder) {
            trigger->setRegexCodeList(QStringList{name}, QList<int>{REGEX_SUBSTRING});
        }
        mpHost->getTriggerUnit()->registerTrigger(trigger);
        return trigger;
    }

    TAlias* makeAlias(const QString& name)
    {
        auto* alias = new TAlias(name, mpHost);
        alias->setRegexCode(qsl("^%1$").arg(name));
        mpHost->getAliasUnit()->registerAlias(alias);
        return alias;
    }

    TTimer* makeTimer(const QString& name)
    {
        auto* timer = new TTimer(name, QTime(0, 0, 30), mpHost, false);
        mpHost->getTimerUnit()->registerTimer(timer);
        return timer;
    }

    TScript* makeScript(const QString& name)
    {
        auto* script = new TScript(name, mpHost);
        mpHost->getScriptUnit()->registerScript(script);
        return script;
    }

    TKey* makeKey(const QString& name)
    {
        auto* key = new TKey(name, mpHost);
        key->setKeyCode(Qt::Key_F9);
        mpHost->getKeyUnit()->registerKey(key);
        return key;
    }

    TAction* makeAction(const QString& name)
    {
        auto* action = new TAction(name, mpHost);
        mpHost->getActionUnit()->registerAction(action);
        return action;
    }

    int triggerCount(const QString& name) const { return static_cast<int>(mpHost->getTriggerUnit()->findItems(name, true, true).size()); }
    int aliasCount(const QString& name) const { return static_cast<int>(mpHost->getAliasUnit()->findItems(name, true, true).size()); }
    int timerCount(const QString& name) const { return static_cast<int>(mpHost->getTimerUnit()->findItems(name, true, true).size()); }
    int scriptCount(const QString& name) const { return static_cast<int>(mpHost->getScriptUnit()->findItems(name, true, true).size()); }
    int keyCount(const QString& name) const { return static_cast<int>(mpHost->getKeyUnit()->findItems(name, true, true).size()); }
    int actionCount(const QString& name) const { return static_cast<int>(mpHost->getActionUnit()->findItems(name, true, true).size()); }

    // Every install and export arms a profile save, and installPackage() answers
    // a save in progress by postponing itself and returning true - so a step
    // taken without waiting one out is measured against a profile the previous
    // step never reached.
    void settleSaves()
    {
        for (int i = 0; i < 200 && (mpHost->hasPendingProfileSave() || mpHost->currentlySavingProfile()); ++i) {
            QTest::qWait(20ms);
            mpHost->waitForProfileSave();
        }
    }

    // The zip is written on a worker thread and reported back through a
    // QFutureWatcher, so the export is over when the "Exporting package..."
    // holding message has been replaced - by the result either way.
    bool waitForExportToSettle(const std::chrono::milliseconds timeout = 30s)
    {
        return QTest::qWaitFor(
                [this]() {
                    return !infoLabel()->text().contains(qsl("Exporting package..."));
                },
                timeout);
    }

    bool runExport(const QString& packageName)
    {
        notePackageName(packageName);
        nameField()->setText(packageName);
        mpExporter->slot_exportPackage();
        return waitForExportToSettle();
    }

    // QMessageBox::exec() spins its own event loop, so the answer has to come
    // from a timer armed before the call that puts the box up.
    void answerNextMessageBox(const QMessageBox::StandardButton answer)
    {
        stopAnsweringMessageBoxes();
        mpModalAnswerTimer = new QTimer(this);
        mpModalAnswerTimer->setInterval(20ms);
        connect(mpModalAnswerTimer, &QTimer::timeout, this, [this, answer]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) {
                return;
            }
            if (auto* button = box->button(answer)) {
                ++mAnsweredMessageBoxes;
                button->click();
            }
            stopAnsweringMessageBoxes();
        });
        mpModalAnswerTimer->start();
    }

    void stopAnsweringMessageBoxes()
    {
        if (!mpModalAnswerTimer) {
            return;
        }
        mpModalAnswerTimer->stop();
        mpModalAnswerTimer->deleteLater();
        mpModalAnswerTimer = nullptr;
    }

    // Picks the export location the way the button beside the path field does.
    // The picker execs, so the answer comes from a timer armed beforehand; an
    // empty path stands for cancelling it. False means no picker was ever
    // answered, so that a call which quietly did nothing cannot pass for a
    // folder having been chosen.
    [[nodiscard]] bool chooseSaveLocation(const QString& chosenPath)
    {
        auto* locationButton = buttonNamed(qsl("pushButton_packageLocation"));
        if (!locationButton) {
            return false;
        }
        mAnsweredPicker = false;
        QElapsedTimer sinceArmed;
        sinceArmed.start();
        auto* timer = new QTimer(this);
        timer->setInterval(20ms);
        connect(timer, &QTimer::timeout, this, [this, chosenPath, sinceArmed]() {
            auto* modal = QApplication::activeModalWidget();
            auto* picker = qobject_cast<QFileDialog*>(modal);
            if (!picker) {
                // Only the picker's own exec() can be ended from here, so a
                // modal that never turns out to be one has to be closed on a
                // deadline - otherwise the click below waits out ctest's
                if (modal && sinceArmed.durationElapsed() > 10s) {
                    modal->close();
                }
                return;
            }
            // QFileDialog makes accept() protected, so it is reached through
            // QDialog, where it is a public slot - still a virtual call, so
            // QFileDialog's own accept() is what runs
            QDialog* answerable = picker;
            if (!chosenPath.isEmpty()) {
                // selectFile() would move the picker to the parent folder, and
                // a directory picker with nothing selected answers with the
                // folder it is showing
                picker->setDirectory(chosenPath);
                answerable->accept();
            }
            if (picker->isVisible()) {
                // accept() refuses a path it cannot resolve, and nothing else
                // would end the exec() the click below is waiting on
                answerable->reject();
                mAnsweredPicker = chosenPath.isEmpty();
                return;
            }
            mAnsweredPicker = true;
        });
        timer->start();
        locationButton->click();
        timer->stop();
        timer->deleteLater();
        return mAnsweredPicker;
    }

    // Picks a new icon the way the "add icon" button does, answering the file
    // picker from a timer armed beforehand as chooseSaveLocation() does. The
    // name is typed rather than selected, as the picker's model fills in too
    // late for selectFile() to find it.
    [[nodiscard]] bool chooseIcon(const QString& iconPath)
    {
        auto* iconButton = buttonNamed(qsl("pushButton_addIcon"));
        if (!iconButton) {
            return false;
        }
        mAnsweredPicker = false;
        QElapsedTimer sinceArmed;
        sinceArmed.start();
        auto* timer = new QTimer(this);
        timer->setInterval(20ms);
        connect(timer, &QTimer::timeout, this, [this, iconPath, sinceArmed]() {
            auto* modal = QApplication::activeModalWidget();
            auto* picker = qobject_cast<QFileDialog*>(modal);
            if (!picker) {
                if (modal && sinceArmed.durationElapsed() > 10s) {
                    modal->close();
                }
                return;
            }
            QDialog* answerable = picker;
            picker->setDirectory(QFileInfo(iconPath).absolutePath());
            if (auto* nameEdit = picker->findChild<QLineEdit*>(qsl("fileNameEdit"))) {
                nameEdit->setText(QFileInfo(iconPath).fileName());
            }
            answerable->accept();
            if (picker->isVisible()) {
                answerable->reject();
                return;
            }
            mAnsweredPicker = true;
        });
        timer->start();
        iconButton->click();
        timer->stop();
        timer->deleteLater();
        return mAnsweredPicker;
    }

    static bool writeImage(const QString& path)
    {
        QImage image(4, 4, QImage::Format_ARGB32);
        image.fill(Qt::magenta);
        return image.save(path);
    }

    // What pasting an image into the description editor leaves behind: the file
    // it came from, and a $<file name> marker where the image goes, which the
    // export rewrites into a $packagePath link once the file has been copied.
    void useDescriptionImage(const QString& imagePath)
    {
        mpExporter->mDescriptionImages << imagePath;
        mpExporter->mPlainDescription = qsl("![the badge]($%1)").arg(QFileInfo(imagePath).fileName());
    }

    static QString stagedDescriptionImage(const QString& packageName, const QString& imageName) { return qsl("%1/.mudlet/description_images/%2").arg(stagingPath(packageName), imageName); }

    static bool writeTextFile(const QString& path, const QString& contents)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            return false;
        }
        QTextStream out(&file);
        out << contents;
        out.flush();
        file.close();
        return true;
    }

    static QByteArray readAll(const QString& path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return QByteArray();
        }
        return file.readAll();
    }

    void deleteProfileDirectory() { TestProfile::removeProfileDirectory(mProfileName); }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }
        QVERIFY(mConfigDir.isValid());
        QVERIFY(mExportRoot.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory();

        mpHost = TestProfile::create(mProfileName, mLocalhost, mPort);
        QVERIFY2(mpHost, "the test profile never finished loading");
        QSignalSpy connected(&(mpHost->mTelnet), &cTelnet::signal_connected);
        QVERIFY2(!connected.isEmpty() || connected.wait(2s), "the test profile never connected to the stub server");
        // a new profile is given packages of its own on connect, and each of
        // those arms a save that would otherwise land mid-export
        settleSaves();

        // A directory per test method, so one method's packages cannot be what
        // another one finds. getActualPath() falls back to this setting, which
        // is the same one the "where do you want to save it" picker writes, so
        // pointing it here is how the export is aimed without a file dialog.
        mAnsweredMessageBoxes = 0;
        mExportDir = qsl("%1/%2").arg(mExportRoot.path(), QString::fromUtf8(QTest::currentTestFunction()));
        QVERIFY(QDir().mkpath(mExportDir));
        MudletApp::getQSettings()->setValue(qsl("lastFileDialogLocation"), mExportDir);
    }

    void cleanup()
    {
        stopAnsweringMessageBoxes();
        delete mpExporter;
        mpExporter = nullptr;
        if (auto* self = mudlet::self()) {
            if (auto* host = self->getActiveHost()) {
                QTest::qWait(50ms);
                host->waitForProfileSave();
            }
        }
        delete mpServer;
        mpServer = nullptr;
        delete mudlet::self();
        deleteProfileDirectory();
        mpHost = nullptr;

        for (const auto& packageName : std::as_const(mStagedPackageNames)) {
            QDir(stagingPath(packageName)).removeRecursively();
        }
        mStagedPackageNames.clear();
    }

    // The six unit lists and their recursive walks, which are what fills the
    // tree the rest of the dialog works from. Temporary items are deliberately
    // left out of it - they cease to exist when the profile closes, so a
    // package built from one would arrive at its next owner empty.
    void test_theTreeListsEveryUnitAndLeavesTemporaryItemsOut()
    {
        auto* folder = makeTrigger(qsl("exporter trigger folder"), nullptr, true);
        makeTrigger(qsl("exporter nested trigger"), folder);
        makeTrigger(qsl("exporter root trigger"), nullptr);
        makeTrigger(qsl("exporter temporary trigger"), nullptr)->setTemporary(true);
        makeAlias(qsl("exporter alias"));
        makeTimer(qsl("exporter timer"));
        makeScript(qsl("exporter script"));
        makeKey(qsl("exporter key"));
        makeAction(qsl("exporter action"));

        openExporter();

        QCOMPARE(tree()->topLevelItemCount(), 6);
        QVERIFY2(itemNamed(triggersTop(), qsl("exporter root trigger")), "a root trigger never reached the tree");
        QVERIFY2(itemNamed(aliasesTop(), qsl("exporter alias")), "an alias never reached the tree");
        QVERIFY2(itemNamed(timersTop(), qsl("exporter timer")), "a timer never reached the tree");
        QVERIFY2(itemNamed(scriptsTop(), qsl("exporter script")), "a script never reached the tree");
        QVERIFY2(itemNamed(keysTop(), qsl("exporter key")), "a key never reached the tree");
        QVERIFY2(itemNamed(buttonsTop(), qsl("exporter action")), "a button never reached the tree");
        QVERIFY2(!itemNamed(triggersTop(), qsl("exporter temporary trigger")), "a temporary trigger was offered for export");

        auto* folderItem = itemNamed(triggersTop(), qsl("exporter trigger folder"));
        QVERIFY2(folderItem, "a trigger folder never reached the tree");
        QCOMPARE(folderItem->childCount(), 1);
        QCOMPARE(folderItem->child(0)->text(0), qsl("exporter nested trigger"));
        QVERIFY2(!itemNamed(triggersTop(), qsl("exporter nested trigger")), "a nested trigger was listed at the top level as well as under its folder");

        QCOMPARE(folderItem->checkState(0), Qt::Unchecked);
        QCOMPARE(folderItem->child(0)->checkState(0), Qt::Unchecked);
    }

    // The dialog is not owned by the profile it exports from, so it says which
    // profile is going away for whoever is keeping track of it.
    void test_closingTheDialogAnnouncesTheProfileItBelongedTo()
    {
        openExporter();
        mpExporter->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpExporter));

        QSignalSpy closing(mpExporter, &dlgPackageExporter::packageExporterClosing);
        QVERIFY(mpExporter->close());
        QCOMPARE(closing.count(), 1);
        QCOMPARE(closing.at(0).at(0).toString(), mProfileName);
    }

    // Each menu pick makes a new exporter, so a closed one has to go rather than
    // linger hidden, where Windows still offers it in the task switcher
    void test_anExporterOpenedFromTheMenuIsFreedWhenClosed_6545()
    {
        mudlet::self()->slot_packageExporter();
        const QPointer<dlgPackageExporter> exporter = mudlet::self()->findChild<dlgPackageExporter*>();
        QVERIFY2(exporter, "the menu never opened an exporter");
        QVERIFY(QTest::qWaitForWindowExposed(exporter));

        exporter->findChild<QDialogButtonBox*>(qsl("buttonBox"))->button(QDialogButtonBox::Close)->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(!exporter, "the closed exporter was kept alive");
    }

    void test_anExporterClosedMidExportFinishesItBeforeItIsFreed_6545_data()
    {
        QTest::addColumn<int>("closeHow");
        QTest::newRow("window closed") << 0;
        QTest::newRow("Escape pressed") << 1;
        QTest::newRow("closed while the export gets ready") << 2;
    }

    // A module is installed by the dialog once its zip ends, so one closed
    // mid-export stays, hidden, until it has done that
    void test_anExporterClosedMidExportFinishesItBeforeItIsFreed_6545()
    {
        QFETCH(int, closeHow);
        const QString moduleName = packageNamed(qsl("exporter-module-closed-mid-export"));
        makeTrigger(qsl("exporter closed mid-export module trigger"), nullptr);
        mudlet::self()->slot_packageExporter();
        const QPointer<dlgPackageExporter> exporter = mudlet::self()->findChild<dlgPackageExporter*>();
        QVERIFY2(exporter, "the menu never opened an exporter");
        mpExporter = exporter;
        mpExporter->setModuleCreationMode(true);
        QVERIFY(checkItem(triggersTop(), qsl("exporter closed mid-export module trigger")));
        settleSaves();
        nameField()->setText(moduleName);

        if (closeHow == 2) {
            // the export runs the event loop once before it starts the zip
            QMetaObject::invokeMethod(exporter, &QWidget::close, Qt::QueuedConnection);
        }
        mpExporter->slot_exportPackage();
        // cleanup() deletes mpExporter, so it must not be left dangling if the export freed it
        mpExporter = exporter;
        QVERIFY2(exporter, "closing the exporter as the export got ready freed it before its zip started");
        QVERIFY2(infoLabel()->text().contains(qsl("Exporting package...")), qPrintable(qsl("The zip was never started; the dialog said: \"%1\"").arg(infoLabel()->text())));
        mpExporter = nullptr;
        if (closeHow == 0) {
            QVERIFY(exporter->close());
        } else if (closeHow == 1) {
            QTest::keyClick(exporter, Qt::Key_Escape);
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(exporter, "the exporter was freed before its zip ended, so the module it was making is never installed");
        QVERIFY2(exporter->isHidden(), "closing the exporter mid-export left it on screen");

        QTRY_VERIFY2_WITH_TIMEOUT(!exporter, "the exporter was kept alive after its export ended", 30000);
        QVERIFY2(mpHost->mInstalledModules.contains(moduleName), "the module made by an exporter closed mid-export was not installed");
    }

    // Its hidden label is gone with it, so the failure has to be logged
    void test_anExportThatFailsAfterItsExporterClosedIsLogged_6545()
    {
        const QString packageName = packageNamed(qsl("exporter-fails-after-closing"));
        makeTrigger(qsl("exporter fails after closing trigger"), nullptr);
        mudlet::self()->slot_packageExporter();
        const QPointer<dlgPackageExporter> exporter = mudlet::self()->findChild<dlgPackageExporter*>();
        QVERIFY2(exporter, "the menu never opened an exporter");
        mpExporter = exporter;
        QVERIFY(checkItem(triggersTop(), qsl("exporter fails after closing trigger")));
        nameField()->setText(packageName);
        // a folder where the package file goes makes the zip fail; permissions would not stop root
        QVERIFY(QDir().mkpath(packagePath(packageName)));
        answerNextMessageBox(QMessageBox::Yes);

        mpExporter->slot_exportPackage();
        QVERIFY2(infoLabel()->text().contains(qsl("Exporting package...")), qPrintable(qsl("The zip was never started; the dialog said: \"%1\"").arg(infoLabel()->text())));
        mpExporter = nullptr;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("exporting \"%1\" failed after its dialog was closed").arg(packageName)));
        QVERIFY(exporter->close());

        QTRY_VERIFY2_WITH_TIMEOUT(!exporter, "the exporter was kept alive after its export ended", 30000);
    }

    // Checking a folder takes everything under it, and the count in the group
    // box title is of every checked item at any depth - the folder included.
    void test_checkingAFolderChecksItsChildrenAndCountsThem()
    {
        auto* folder = makeTrigger(qsl("exporter group"), nullptr, true);
        makeTrigger(qsl("exporter group child one"), folder);
        makeTrigger(qsl("exporter group child two"), folder);
        makeTrigger(qsl("exporter loner"), nullptr);

        openExporter();
        auto* groupItem = itemNamed(triggersTop(), qsl("exporter group"));
        QVERIFY(groupItem);
        QCOMPARE(groupItem->childCount(), 2);

        const QString emptyTitle = selectionTitle();
        QVERIFY2(emptyTitle != countedTitle(3), "the title already showed the count this test is about to produce");
        QCOMPARE(groupItem->child(0)->checkState(0), Qt::Unchecked);
        QCOMPARE(groupItem->child(1)->checkState(0), Qt::Unchecked);

        groupItem->setCheckState(0, Qt::Checked);
        QVERIFY2(QTest::qWaitFor(
                         [this, emptyTitle]() {
                             return selectionTitle() != emptyTitle;
                         },
                         2s),
                 "the group box title never took the count");

        QCOMPARE(groupItem->child(0)->checkState(0), Qt::Checked);
        QCOMPARE(groupItem->child(1)->checkState(0), Qt::Checked);
        QCOMPARE(itemNamed(triggersTop(), qsl("exporter loner"))->checkState(0), Qt::Unchecked);
        // three: the folder and both of its children, so counting only the
        // leaves or only the folder would each give a different answer
        QCOMPARE(selectionTitle(), countedTitle(3));
    }

    // Right-clicking an item is the way to take a folder without its contents,
    // which is what keeps a package from gaining a level of nesting nobody
    // asked for.
    void test_rightClickChecksOneItemWithoutItsChildren()
    {
        auto* folder = makeTrigger(qsl("exporter rightclick group"), nullptr, true);
        makeTrigger(qsl("exporter rightclick child"), folder);

        openExporter();
        mpExporter->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpExporter));

        auto* groupItem = itemNamed(triggersTop(), qsl("exporter rightclick group"));
        QVERIFY(groupItem);
        triggersTop()->setExpanded(true);
        groupItem->setExpanded(true);
        QApplication::processEvents();

        const QRect itemRect = tree()->visualItemRect(groupItem);
        QVERIFY2(!itemRect.isEmpty(), "the tree never laid the item out, so there is nowhere to right-click");
        emit tree() -> customContextMenuRequested(itemRect.center());

        QCOMPARE(groupItem->checkState(0), Qt::Checked);
        QCOMPARE(groupItem->child(0)->checkState(0), Qt::Unchecked);

        emit tree() -> customContextMenuRequested(itemRect.center());
        QCOMPARE(groupItem->checkState(0), Qt::Unchecked);

        // the six category rows have no parent and are not items in their own
        // right, so a right-click on one has to do nothing at all
        const QRect topRect = tree()->visualItemRect(triggersTop());
        QVERIFY(!topRect.isEmpty());
        emit tree() -> customContextMenuRequested(topRect.center());
        QCOMPARE(triggersTop()->checkState(0), Qt::Unchecked);
    }

    // Opening the exporter from the editor preselects whatever was being edited,
    // matched by the id the editor's own tree item carries.
    void test_preselectingAnItemChecksThatItemAlone()
    {
        makeTrigger(qsl("exporter preselect first"), nullptr);
        auto* second = makeTrigger(qsl("exporter preselect second"), nullptr);
        auto* alias = makeAlias(qsl("exporter preselect alias"));
        auto* timer = makeTimer(qsl("exporter preselect timer"));
        auto* script = makeScript(qsl("exporter preselect script"));
        auto* key = makeKey(qsl("exporter preselect key"));
        auto* action = makeAction(qsl("exporter preselect action"));
        QVERIFY2(second->getID() > 0, "the trigger never got an id to be preselected by");

        openExporter();

        QTreeWidgetItem editorItem;
        editorItem.setData(0, Qt::UserRole, second->getID());
        mpExporter->preselectTrigger(&editorItem);
        QCOMPARE(itemNamed(triggersTop(), qsl("exporter preselect second"))->checkState(0), Qt::Checked);
        QCOMPARE(itemNamed(triggersTop(), qsl("exporter preselect first"))->checkState(0), Qt::Unchecked);

        // an editor item with no id in it must not check whatever comes first
        QTreeWidgetItem itemWithoutAnId;
        mpExporter->preselectTrigger(&itemWithoutAnId);
        QCOMPARE(itemNamed(triggersTop(), qsl("exporter preselect first"))->checkState(0), Qt::Unchecked);
        mpExporter->preselectTrigger(nullptr);

        QTreeWidgetItem aliasItem;
        aliasItem.setData(0, Qt::UserRole, alias->getID());
        mpExporter->preselectAlias(&aliasItem);
        QCOMPARE(itemNamed(aliasesTop(), qsl("exporter preselect alias"))->checkState(0), Qt::Checked);

        QTreeWidgetItem timerItem;
        timerItem.setData(0, Qt::UserRole, timer->getID());
        mpExporter->preselectTimer(&timerItem);
        QCOMPARE(itemNamed(timersTop(), qsl("exporter preselect timer"))->checkState(0), Qt::Checked);

        QTreeWidgetItem scriptItem;
        scriptItem.setData(0, Qt::UserRole, script->getID());
        mpExporter->preselectScript(&scriptItem);
        QCOMPARE(itemNamed(scriptsTop(), qsl("exporter preselect script"))->checkState(0), Qt::Checked);

        QTreeWidgetItem keyItem;
        keyItem.setData(0, Qt::UserRole, key->getID());
        mpExporter->preselectKey(&keyItem);
        QCOMPARE(itemNamed(keysTop(), qsl("exporter preselect key"))->checkState(0), Qt::Checked);

        QTreeWidgetItem actionItem;
        actionItem.setData(0, Qt::UserRole, action->getID());
        mpExporter->preselectAction(&actionItem);
        QCOMPARE(itemNamed(buttonsTop(), qsl("exporter preselect action"))->checkState(0), Qt::Checked);
    }

    // A package has to be named to be exported, and that is the one field the
    // Export button is held back for.
    void test_exportRefusesAnEmptyPackageName()
    {
        makeTrigger(qsl("exporter unnamed trigger"), nullptr);
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter unnamed trigger")));

        QVERIFY(nameField()->text().isEmpty());
        QVERIFY2(!exportButton()->isEnabled(), "the Export button was offered with no package name to export under");
        QVERIFY2(exportButton()->toolTip().contains(qsl("package name")), qPrintable(qsl("The tooltip has to say which field is missing, but said: \"%1\"").arg(exportButton()->toolTip())));

        mpExporter->slot_exportPackage();
        QVERIFY2(infoLabel()->text().contains(qsl("Please enter the package name")), qPrintable(qsl("The refusal has to be shown, but the label held: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(QDir(mExportDir).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty(), "a package file was written for an export that has no name to be written under");

        nameField()->setText(qsl("exporter-now-named"));
        QVERIFY2(exportButton()->isEnabled(), "the Export button stayed disabled after the package was named");
    }

    // The name is the staging folder the export wipes first, so "../<folder>" would wipe a folder beside it
    void test_exportRefusesANameThatStepsOutOfItsStagingFolder()
    {
        // A private temporary directory, so a regression that lets ".." through wipes only that
        QTemporaryDir privateTemp;
        QVERIFY(privateTemp.isValid());
        const QList<const char*> tempVariables{"TMPDIR", "TMP", "TEMP"};
        QList<std::pair<bool, QByteArray>> savedTemp;
        for (const char* variable : tempVariables) {
            savedTemp.append({qEnvironmentVariableIsSet(variable), qgetenv(variable)});
            qputenv(variable, QFile::encodeName(privateTemp.path()));
        }
        const auto restoreTemp = qScopeGuard([&tempVariables, &savedTemp]() {
            for (qsizetype i = 0; i < tempVariables.size(); ++i) {
                savedTemp.at(i).first ? qputenv(tempVariables.at(i), savedTemp.at(i).second) : qunsetenv(tempVariables.at(i));
            }
        });
        QCOMPARE(QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation)).canonicalPath(), QDir(privateTemp.path()).canonicalPath());

        const QString outsideName = packageNamed(qsl("exporter-outside-staging"));
        const QString outsideDir = qsl("%1/%2").arg(QStandardPaths::writableLocation(QStandardPaths::TempLocation), outsideName);
        QVERIFY(QDir().mkpath(outsideDir));
        const QString keptFile = qsl("%1/keep.txt").arg(outsideDir);
        QFile keep(keptFile);
        QVERIFY(keep.open(QIODevice::WriteOnly));
        keep.close();

        makeTrigger(qsl("exporter traversal trigger"), nullptr);
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter traversal trigger")));

        for (const QString& badName : {qsl("../%1").arg(outsideName), qsl(".."), qsl("."), qsl(". .."), qsl("sub\\name")}) {
            nameField()->setText(badName);
            mpExporter->slot_exportPackage();
            QVERIFY(waitForExportToSettle());
            QVERIFY2(infoLabel()->text().contains(qsl("The name cannot be")), qPrintable(qsl("\"%1\" was not refused, the label held: \"%2\"").arg(badName, infoLabel()->text())));
        }
        QVERIFY2(QFileInfo::exists(keptFile), "exporting under a name that steps out of the staging folder wiped a folder outside it");
    }

    // Names come off the property, as an unnamed combo box is announced by its current
    // item; descriptions off the accessible interface, where a placeholder stands in
    void test_theUnlabelledFieldsAreNamedForAScreenReader_8227()
    {
        const auto description = [](QWidget* pField) {
            return QAccessible::queryAccessibleInterface(pField)->text(QAccessible::Description);
        };
        openExporter();
        QWidget* pPackageList = comboNamed(qsl("packageList"));
        QWidget* pLocation = lineEditNamed(qsl("lineEdit_filePath"));
        for (QWidget* pField : {static_cast<QWidget*>(nameField()), pPackageList, pLocation}) {
            QVERIFY2(!pField->accessibleName().isEmpty(), qPrintable(qsl("%1 has nothing for a screen reader to announce it as").arg(pField->objectName())));
            QVERIFY2(!description(pField).isEmpty(), qPrintable(qsl("%1 has no accessible description").arg(pField->objectName())));
        }
        QVERIFY(nameField()->accessibleName() != pPackageList->accessibleName());
        const QString packageName = nameField()->accessibleName();
        const QString packageNameDescription = nameField()->accessibleDescription();
        const QString packageLocation = pLocation->accessibleName();

        mpExporter->setModuleCreationMode(true);
        QVERIFY2(nameField()->accessibleName() != packageName, "the module name field is still announced as the package name");
        QVERIFY2(pLocation->accessibleName() != packageLocation, "the module location field is still announced as the package's");
        QVERIFY2(nameField()->accessibleDescription() != packageNameDescription, "the module name field is still described as the package name");
    }

    // Neither view is a label's buddy, so its accessibleName is all a screen reader has to announce
    void test_theExportTreeAndFileListAreNamedForAScreenReader()
    {
        openExporter();
        for (QWidget* pWidget : std::initializer_list<QWidget*>{tree(), addedFiles()}) {
            QVERIFY(pWidget);
            QVERIFY2(!pWidget->accessibleName().trimmed().isEmpty(), qPrintable(qsl("%1 has nothing for a screen reader to announce it as").arg(pWidget->objectName())));
        }
    }

    // An empty package would install as nothing at all, so the export stops
    // before it writes anything rather than shipping one.
    void test_exportRefusesWhenNothingIsSelected()
    {
        const QString packageName = packageNamed(qsl("exporter-empty-selection"));
        makeTrigger(qsl("exporter unselected trigger"), nullptr);
        openExporter();

        nameField()->setText(packageName);
        QVERIFY(exportButton()->isEnabled());
        mpExporter->slot_exportPackage();

        QVERIFY2(infoLabel()->text().contains(qsl("Cannot create empty package")), qPrintable(qsl("The refusal has to be shown, but the label held: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(!QFileInfo::exists(packagePath(packageName)), "a package file was written for a selection with nothing in it");
    }

    // The round trip: what the dialog writes out is read back by the real
    // install machinery, and the items it was told to include come back while
    // the ones it was not do not.
    void test_anExportedPackageBringsItsCheckedItemsBackWhenInstalled()
    {
        const QString packageName = packageNamed(qsl("exporter-round-trip"));
        auto* folder = makeTrigger(qsl("exporter kept folder"), nullptr, true);
        makeTrigger(qsl("exporter kept trigger"), folder);
        auto* dropped = makeTrigger(qsl("exporter dropped trigger"), nullptr);
        makeAlias(qsl("exporter kept alias"));
        makeTimer(qsl("exporter kept timer"));
        makeScript(qsl("exporter kept script"));
        makeKey(qsl("exporter kept key"));
        makeAction(qsl("exporter kept action"));

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter kept folder")));
        QVERIFY(checkItem(aliasesTop(), qsl("exporter kept alias")));
        QVERIFY(checkItem(timersTop(), qsl("exporter kept timer")));
        QVERIFY(checkItem(scriptsTop(), qsl("exporter kept script")));
        QVERIFY(checkItem(keysTop(), qsl("exporter kept key")));
        QVERIFY(checkItem(buttonsTop(), qsl("exporter kept action")));
        QCOMPARE(itemNamed(triggersTop(), qsl("exporter dropped trigger"))->checkState(0), Qt::Unchecked);

        QVERIFY2(runExport(packageName), "the export never finished");
        QVERIFY2(QFileInfo::exists(packagePath(packageName)), qPrintable(qsl("No package file was written. The dialog said: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(readAll(packagePath(packageName)).startsWith("PK"), "what was written is not a zip archive");

        // the export marks what it is leaving out, and has to put that back
        // afterwards or the profile's own next save drops those items
        QVERIFY2(dropped->exportItem, "an item left out of the package was still flagged as not-for-export afterwards");

        settleSaves();
        QCOMPARE(triggerCount(qsl("exporter kept trigger")), 1);
        auto [installed, reason] = mpHost->installPackage(packagePath(packageName), enums::PackageModuleType::Package);
        QVERIFY2(installed, qPrintable(qsl("The package the dialog produced could not be installed: \"%1\"").arg(reason)));
        QVERIFY2(mpHost->mInstalledPackages.contains(packageName), "the installed package was not listed");

        QCOMPARE(triggerCount(qsl("exporter kept trigger")), 2);
        QCOMPARE(triggerCount(qsl("exporter kept folder")), 2);
        QCOMPARE(aliasCount(qsl("exporter kept alias")), 2);
        QCOMPARE(timerCount(qsl("exporter kept timer")), 2);
        QCOMPARE(scriptCount(qsl("exporter kept script")), 2);
        QCOMPARE(keyCount(qsl("exporter kept key")), 2);
        QCOMPARE(actionCount(qsl("exporter kept action")), 2);
        QCOMPARE(triggerCount(qsl("exporter dropped trigger")), 1);
    }

    // A child taken without its folder is exported in its own right rather than
    // dragged along with a folder the user did not ask for.
    void test_aCheckedChildIsExportedWithoutItsUncheckedFolder()
    {
        const QString packageName = packageNamed(qsl("exporter-child-only"));
        auto* folder = makeTrigger(qsl("exporter unchecked folder"), nullptr, true);
        makeTrigger(qsl("exporter checked child"), folder);

        openExporter();
        auto* folderItem = itemNamed(triggersTop(), qsl("exporter unchecked folder"));
        QVERIFY(folderItem);
        QCOMPARE(folderItem->childCount(), 1);
        folderItem->child(0)->setCheckState(0, Qt::Checked);
        QCOMPARE(folderItem->checkState(0), Qt::Unchecked);

        QVERIFY2(runExport(packageName), "the export never finished");
        settleSaves();

        auto [installed, reason] = mpHost->installPackage(packagePath(packageName), enums::PackageModuleType::Package);
        QVERIFY2(installed, qPrintable(reason));
        QCOMPARE(triggerCount(qsl("exporter checked child")), 2);
        QCOMPARE(triggerCount(qsl("exporter unchecked folder")), 1);
    }

    // Everything the metadata fields hold is written to the package's config.lua
    // and read back by the install, help URL normalisation included: a URL with
    // no scheme never opens in a browser, so one is put in front of it.
    void test_thePackageMetadataRoundTripsThroughItsConfigFile()
    {
        const QString packageName = packageNamed(qsl("exporter-metadata"));
        mpHost->mInstalledPackages << qsl("exporter-dependency");
        makeTrigger(qsl("exporter metadata trigger"), nullptr);

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter metadata trigger")));
        lineEditNamed(qsl("lineEdit_author"))->setText(qsl("A Test Author"));
        lineEditNamed(qsl("lineEdit_title"))->setText(qsl("A one line summary"));
        lineEditNamed(qsl("lineEdit_version"))->setText(qsl("2.3.4"));
        lineEditNamed(qsl("lineEdit_helpUrl"))->setText(qsl("wiki.mudlet.org/w/Manual:Packages"));
        mpExporter->mPlainDescription = qsl("What this package is for.");

        auto* available = comboNamed(qsl("DependencyList"));
        available->setCurrentIndex(available->findText(qsl("exporter-dependency")));
        buttonNamed(qsl("pushButton_addDependency"))->click();
        QCOMPARE(comboNamed(qsl("comboBox_dependencies"))->count(), 1);

        QVERIFY2(runExport(packageName), "the export never finished");
        settleSaves();
        auto [installed, reason] = mpHost->installPackage(packagePath(packageName), enums::PackageModuleType::Package);
        QVERIFY2(installed, qPrintable(reason));

        const QMap<QString, QString> info = mpHost->mPackageInfo.value(packageName);
        QCOMPARE(info.value(qsl("mpackage")), packageName);
        QCOMPARE(info.value(qsl("author")), qsl("A Test Author"));
        QCOMPARE(info.value(qsl("title")), qsl("A one line summary"));
        QCOMPARE(info.value(qsl("version")), qsl("2.3.4"));
        QCOMPARE(info.value(qsl("description")), qsl("What this package is for."));
        QCOMPARE(info.value(qsl("dependencies")), qsl("exporter-dependency"));
        QCOMPARE(info.value(qsl("helpURL")), qsl("https://wiki.mudlet.org/w/Manual:Packages"));
        QVERIFY2(!info.value(qsl("created")).isEmpty(), "the package was not stamped with when it was made");

        // the author is the one field offered back the next time round
        QCOMPARE(MudletApp::getQSettings()->value(qsl("packageAuthor")).toString(), qsl("A Test Author"));
    }

    // A help URL that already names a scheme is left exactly as it is, so the
    // normalisation above cannot be a blanket prefix.
    void test_aHelpUrlThatAlreadyHasASchemeIsLeftAlone()
    {
        const QString packageName = packageNamed(qsl("exporter-help-url"));
        makeTrigger(qsl("exporter help url trigger"), nullptr);

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter help url trigger")));
        lineEditNamed(qsl("lineEdit_helpUrl"))->setText(qsl("http://example.org/help?a=b://c"));

        QVERIFY2(runExport(packageName), "the export never finished");
        settleSaves();
        auto [installed, reason] = mpHost->installPackage(packagePath(packageName), enums::PackageModuleType::Package);
        QVERIFY2(installed, qPrintable(reason));
        QCOMPARE(mpHost->mPackageInfo.value(packageName).value(qsl("helpURL")), qsl("http://example.org/help?a=b://c"));
    }

    // The description is only read out of the editor when focus leaves it, so a
    // package made without clicking elsewhere first would carry the template
    // rather than what was written.
    void test_theDescriptionIsTakenFromTheEditorWhenFocusLeavesIt()
    {
        const QString packageName = packageNamed(qsl("exporter-description"));
        const QString typed = qsl("Typed straight into the description box.");
        makeTrigger(qsl("exporter description trigger"), nullptr);

        openExporter();
        mpExporter->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpExporter));
        QVERIFY(checkItem(triggersTop(), qsl("exporter description trigger")));

        auto* description = mpExporter->findChild<QTextEdit*>(qsl("textEdit_description"));
        QVERIFY(description);
        description->setFocus();
        QVERIFY2(QTest::qWaitFor(
                         [description]() {
                             return description->hasFocus();
                         },
                         2s),
                 "the description editor never took focus");
        description->setPlainText(typed);
        nameField()->setFocus();
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return nameField()->hasFocus();
                         },
                         2s),
                 "focus never left the description editor");

        QVERIFY2(runExport(packageName), "the export never finished");
        settleSaves();
        auto [installed, reason] = mpHost->installPackage(packagePath(packageName), enums::PackageModuleType::Package);
        QVERIFY2(installed, qPrintable(reason));
        QCOMPARE(mpHost->mPackageInfo.value(packageName).value(qsl("description")), typed);
    }

    // An image dropped onto the unfocused description, which shows rendered
    // markdown, has to land where it was dropped rather than at the end.
    void test_anImageDroppedOnTheDescriptionLandsWhereItWasDropped_5196()
    {
        const QString imagePath = qsl("%1/dropped.png").arg(mExportDir);
        QVERIFY(writeImage(imagePath));

        openExporter();
        mpExporter->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpExporter));
        buttonNamed(qsl("pushButton_openInfos"))->click();
        auto* description = mpExporter->findChild<QTextEdit*>(qsl("textEdit_description"));
        QVERIFY(description);
        QVERIFY(description->isVisible());
        nameField()->setFocus();
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return nameField()->hasFocus();
                         },
                         2s),
                 "the package name field never took focus");
        QVERIFY(!description->hasFocus());
        mpExporter->mPlainDescription = qsl("First **paragraph**.\n\nSecond paragraph.");
        mpExporter->showRenderedDescription();

        QMimeData mimeData;
        mimeData.setUrls({QUrl::fromLocalFile(imagePath)});
        QWidget* viewport = description->viewport();
        const QPoint start = viewport->rect().center();
        QDragEnterEvent enter(start, Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewport, &enter);
        QVERIFY(enter.isAccepted());

        QTextCursor target(description->document());
        target.setPosition(description->toPlainText().indexOf(qsl("Second")));
        const QRect targetRect = description->cursorRect(target);
        const QPoint dropPoint(targetRect.left() + 1, targetRect.center().y());
        QDragMoveEvent move(dropPoint, Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewport, &move);
        QDropEvent drop(dropPoint, Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewport, &drop);

        const QString expected = qsl("First **paragraph**.\n\n![Image]($dropped.png)Second paragraph.");
        QCOMPARE(mpExporter->mPlainDescription, expected);
        QVERIFY2(!description->toPlainText().contains(qsl("**")), "the editor was left showing the markdown source after the drop");

        QDragEnterEvent reenter(start, Qt::CopyAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewport, &reenter);
        QDragLeaveEvent leave;
        QApplication::sendEvent(viewport, &leave);
        QVERIFY2(!description->toPlainText().contains(qsl("**")), "the editor was left showing the markdown source after the drag left it");
        QCOMPARE(mpExporter->mPlainDescription, expected);
    }

    // Assets ride along in the archive and are unpacked into the profile with
    // the package - a folder of them keeps its shape.
    void test_assetFilesAndFoldersAreCarriedIntoThePackage()
    {
        const QString packageName = packageNamed(qsl("exporter-assets"));
        makeTrigger(qsl("exporter asset trigger"), nullptr);

        const QString assetSource = qsl("%1/asset-source").arg(mExportDir);
        QVERIFY(QDir().mkpath(qsl("%1/soundpack/nested").arg(assetSource)));
        QVERIFY(writeTextFile(qsl("%1/readme.txt").arg(assetSource), qsl("a loose asset file")));
        QVERIFY(writeTextFile(qsl("%1/soundpack/nested/deep.txt").arg(assetSource), qsl("an asset in a subfolder")));

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter asset trigger")));
        addedFiles()->addItem(qsl("%1/readme.txt").arg(assetSource));
        addedFiles()->addItem(qsl("%1/soundpack").arg(assetSource));

        QVERIFY2(runExport(packageName), "the export never finished");
        settleSaves();
        auto [installed, reason] = mpHost->installPackage(packagePath(packageName), enums::PackageModuleType::Package);
        QVERIFY2(installed, qPrintable(reason));

        QVERIFY2(QFileInfo::exists(qsl("%1/%2/readme.txt").arg(profileHome(), packageName)), "the loose asset file did not survive the round trip");
        QVERIFY2(QFileInfo::exists(qsl("%1/%2/soundpack/nested/deep.txt").arg(profileHome(), packageName)), "the asset folder's nested file did not survive the round trip");
        QCOMPARE(readAll(qsl("%1/%2/soundpack/nested/deep.txt").arg(profileHome(), packageName)), QByteArray("an asset in a subfolder"));
    }

    // An asset that has been moved or deleted since it was added stops the
    // export and says which one, rather than shipping a package without it.
    void test_anAssetThatIsNoLongerThereStopsTheExport()
    {
        const QString packageName = packageNamed(qsl("exporter-missing-asset"));
        makeTrigger(qsl("exporter missing asset trigger"), nullptr);

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter missing asset trigger")));
        addedFiles()->addItem(qsl("%1/never-was-here.txt").arg(mExportDir));

        nameField()->setText(packageName);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());

        QVERIFY2(infoLabel()->text().contains(qsl("doesn't seem to exist anymore")), qPrintable(qsl("The missing asset has to be reported, but the label held: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(infoLabel()->text().contains(qsl("never-was-here.txt")), "the message has to name the asset that is missing");
        QVERIFY2(!QFileInfo::exists(packagePath(packageName)), "a package file was written even though one of its assets was missing");
        QVERIFY2(exportButton()->isEnabled(), "the Export button was left disabled after a failed export");
    }

    // Declining the overwrite prompt has to leave the existing package file
    // exactly as it was: the zip step truncates its destination the moment it
    // opens it, so answering no after that point is no answer at all.
    void test_decliningTheOverwritePromptLeavesTheExistingFileAlone()
    {
        const QString packageName = packageNamed(qsl("exporter-overwrite"));
        makeTrigger(qsl("exporter overwrite trigger"), nullptr);
        const QByteArray sentinel("not a package at all");
        QVERIFY(writeTextFile(packagePath(packageName), QString::fromUtf8(sentinel)));

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter overwrite trigger")));
        nameField()->setText(packageName);

        answerNextMessageBox(QMessageBox::No);
        mpExporter->slot_exportPackage();
        // the zip is written on a worker thread, so the file still holding the
        // sentinel the instant slot_exportPackage() returns proves nothing on
        // its own - what proves it is that the export never started at all
        QVERIFY2(!infoLabel()->text().contains(qsl("Exporting package...")), qPrintable(qsl("Declining the overwrite has to abort the export, but the label held: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(!QFileInfo::exists(stagingPath(packageName)), "declining the overwrite still built the package in the staging directory");
        QCOMPARE(readAll(packagePath(packageName)), sentinel);

        answerNextMessageBox(QMessageBox::Yes);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());
        QVERIFY2(readAll(packagePath(packageName)).startsWith("PK"), qPrintable(qsl("Accepting the overwrite has to replace the file, but the dialog said: \"%1\"").arg(infoLabel()->text())));
    }

    // Choosing an installed package fills the form from what that package
    // declared and checks the items belonging to it. Its master folder reads as its
    // contents yet is left out of the file, where it would only add a level of nesting.
    void test_choosingAnInstalledPackageFillsTheFormAndChecksItsItems()
    {
        const QString existingPackage = qsl("exporter-existing");
        const QString iconDirectory = qsl("%1/%2/.mudlet/Icon").arg(profileHome(), existingPackage);
        QVERIFY(QDir().mkpath(iconDirectory));
        QImage icon(2, 2, QImage::Format_ARGB32);
        icon.fill(Qt::blue);
        QVERIFY(icon.save(qsl("%1/badge.png").arg(iconDirectory)));

        auto* master = makeTrigger(existingPackage, nullptr, true);
        master->mPackageName = existingPackage;
        auto* member = makeTrigger(qsl("exporter package member"), master);
        member->mPackageName = existingPackage;
        makeTrigger(qsl("exporter outsider"), nullptr);

        mpHost->mInstalledPackages << existingPackage;
        mpHost->mPackageInfo[existingPackage] = QMap<QString, QString>{{qsl("mpackage"), existingPackage},
                                                                       {qsl("author"), qsl("The Previous Author")},
                                                                       {qsl("title"), qsl("The previous summary")},
                                                                       {qsl("version"), qsl("9.9")},
                                                                       {qsl("icon"), qsl("badge.png")},
                                                                       {qsl("helpURL"), qsl("https://example.org/previous")},
                                                                       {qsl("dependencies"), qsl("")}};

        openExporter();
        auto* packageList = comboNamed(qsl("packageList"));
        const int index = packageList->findText(existingPackage);
        QVERIFY2(index > 0, "the installed package was not offered in the dropdown");
        packageList->setCurrentIndex(index);

        QCOMPARE(nameField()->text(), existingPackage);
        QCOMPARE(lineEditNamed(qsl("lineEdit_author"))->text(), qsl("The Previous Author"));
        QCOMPARE(lineEditNamed(qsl("lineEdit_title"))->text(), qsl("The previous summary"));
        QCOMPARE(lineEditNamed(qsl("lineEdit_version"))->text(), qsl("9.9"));
        QCOMPARE(lineEditNamed(qsl("lineEdit_helpUrl"))->text(), qsl("https://example.org/previous"));

        auto* masterItem = itemNamed(triggersTop(), existingPackage);
        QVERIFY(masterItem);
        QCOMPARE(masterItem->childCount(), 1);
        QCOMPARE(masterItem->child(0)->checkState(0), Qt::Checked);
        QCOMPARE(masterItem->checkState(0), Qt::Checked);
        QCOMPARE(itemNamed(triggersTop(), qsl("exporter outsider"))->checkState(0), Qt::Unchecked);

        // the package's own .mudlet folder is metadata the export writes afresh, not a file to ship
        for (int row = 0; row < addedFiles()->count(); ++row) {
            const QString shipped = addedFiles()->item(row)->text();
            QVERIFY2(!shipped.endsWith(qsl("/.mudlet")), qPrintable(qsl("the installed package's own metadata folder was listed as a file to ship: %1").arg(shipped)));
        }

        // the icon the package declared is carried into whatever is exported next
        const QString rebuiltName = packageNamed(qsl("exporter-rebuilt"));
        QVERIFY2(runExport(rebuiltName), "the export never finished");
        settleSaves();
        auto [installed, reason] = mpHost->installPackage(packagePath(rebuiltName), enums::PackageModuleType::Package);
        QVERIFY2(installed, qPrintable(reason));
        QCOMPARE(mpHost->mPackageInfo.value(rebuiltName).value(qsl("icon")), qsl("badge.png"));
        QVERIFY2(QFileInfo::exists(qsl("%1/%2/.mudlet/Icon/badge.png").arg(profileHome(), rebuiltName)), "the icon file did not survive the round trip");
    }

    // The dropdown offers installed modules as well, whose details are kept apart from packages'
    void test_choosingAnInstalledModuleFillsTheFormFromItsDetails()
    {
        const QString existingModule = qsl("exporter-existing-module");
        auto* member = makeTrigger(qsl("exporter module member"), nullptr);
        member->mPackageName = existingModule;

        mpHost->mInstalledModules[existingModule] = QStringList{qsl("%1/%2.mpackage").arg(mExportDir, existingModule), qsl("0")};
        mpHost->mModuleInfo[existingModule] = QMap<QString, QString>{{qsl("mpackage"), existingModule},
                                                                     {qsl("author"), qsl("The Module Author")},
                                                                     {qsl("title"), qsl("The module summary")},
                                                                     {qsl("version"), qsl("2.1")},
                                                                     {qsl("helpURL"), qsl("https://example.org/module")},
                                                                     {qsl("dependencies"), qsl("some-dependency")}};

        openExporter();
        auto* packageList = comboNamed(qsl("packageList"));
        const int index = packageList->findText(existingModule);
        QVERIFY2(index > 0, "the installed module was not offered in the dropdown");
        packageList->setCurrentIndex(index);

        QCOMPARE(nameField()->text(), existingModule);
        QCOMPARE(lineEditNamed(qsl("lineEdit_author"))->text(), qsl("The Module Author"));
        QCOMPARE(lineEditNamed(qsl("lineEdit_title"))->text(), qsl("The module summary"));
        QCOMPARE(lineEditNamed(qsl("lineEdit_version"))->text(), qsl("2.1"));
        QCOMPARE(lineEditNamed(qsl("lineEdit_helpUrl"))->text(), qsl("https://example.org/module"));
        auto* dependencies = comboNamed(qsl("comboBox_dependencies"));
        QCOMPARE(dependencies->count(), 1);
        QCOMPARE(dependencies->itemText(0), qsl("some-dependency"));
        QCOMPARE(itemNamed(triggersTop(), qsl("exporter module member"))->checkState(0), Qt::Checked);

        mpHost->mInstalledModules.remove(existingModule);
        mpHost->mModuleInfo.remove(existingModule);
    }

    // The dialog is not modal, so the editor or a script can delete an item it
    // lists while it is open; that item is then simply not there to export.
    void test_itemsDeletedWhileTheDialogIsOpenAreLeftOutOfTheExport()
    {
        const QString packageName = packageNamed(qsl("exporter-deleted-items"));
        makeTrigger(qsl("exporter surviving trigger"), nullptr);
        auto* checkedTrigger = makeTrigger(qsl("exporter checked then deleted"), nullptr);
        auto* uncheckedTrigger = makeTrigger(qsl("exporter unchecked then deleted"), nullptr);
        auto* checkedAlias = makeAlias(qsl("exporter alias checked then deleted"));

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter surviving trigger")));
        QVERIFY(checkItem(triggersTop(), qsl("exporter checked then deleted")));
        QVERIFY(checkItem(aliasesTop(), qsl("exporter alias checked then deleted")));
        delete checkedTrigger;
        delete uncheckedTrigger;
        delete checkedAlias;

        QVERIFY2(runExport(packageName), "the export never finished");
        QVERIFY2(QFileInfo::exists(packagePath(packageName)), qPrintable(qsl("No package file was written. The dialog said: \"%1\"").arg(infoLabel()->text())));
        settleSaves();
        auto [installed, reason] = mpHost->installPackage(packagePath(packageName), enums::PackageModuleType::Package);
        QVERIFY2(installed, qPrintable(reason));
        QCOMPARE(triggerCount(qsl("exporter surviving trigger")), 2);
        QCOMPARE(triggerCount(qsl("exporter checked then deleted")), 0);
        QCOMPARE(aliasCount(qsl("exporter alias checked then deleted")), 0);
    }

    void test_choosingAnInstalledPackageAfterOneOfItsItemsWasDeletedChecksTheRest()
    {
        const QString existingPackage = qsl("exporter-shrunk");
        auto* master = makeTrigger(existingPackage, nullptr, true);
        master->mPackageName = existingPackage;
        auto* remaining = makeTrigger(qsl("exporter remaining member"), master);
        remaining->mPackageName = existingPackage;
        // Outside the master folder, so checking the folder does not check it too
        auto* deleted = makeTrigger(qsl("exporter deleted member"), nullptr);
        deleted->mPackageName = existingPackage;
        mpHost->mInstalledPackages << existingPackage;
        mpHost->mPackageInfo[existingPackage] = QMap<QString, QString>{{qsl("mpackage"), existingPackage}};

        openExporter();
        delete deleted;
        auto* packageList = comboNamed(qsl("packageList"));
        const int index = packageList->findText(existingPackage);
        QVERIFY2(index > 0, "the installed package was not offered in the dropdown");
        packageList->setCurrentIndex(index);

        auto* masterItem = itemNamed(triggersTop(), existingPackage);
        QVERIFY(masterItem);
        QCOMPARE(itemNamed(masterItem, qsl("exporter remaining member"))->checkState(0), Qt::Checked);
        QCOMPARE(itemNamed(triggersTop(), qsl("exporter deleted member"))->checkState(0), Qt::Unchecked);
    }

    // Dependencies are moved between the list of what is available and the list
    // of what this package needs, and the Delete key is the way back.
    void test_dependenciesMoveBetweenTheAvailableAndRequiredLists()
    {
        mpHost->mInstalledPackages << qsl("exporter-dep-one") << qsl("exporter-dep-two");
        openExporter();

        auto* available = comboNamed(qsl("DependencyList"));
        auto* required = comboNamed(qsl("comboBox_dependencies"));
        QCOMPARE(required->count(), 0);
        // a new profile arrives with packages of its own, so count from what is
        // there rather than from two
        const int offered = available->count();
        QVERIFY2(available->findText(qsl("exporter-dep-one")) > 0 && available->findText(qsl("exporter-dep-two")) > 0, "the installed packages were not offered as dependencies");

        // row zero is the "add dependencies" prompt, not a package
        available->setCurrentIndex(0);
        buttonNamed(qsl("pushButton_addDependency"))->click();
        QVERIFY2(required->count() == 0, "the 'add dependencies' prompt row was added as though it were a package");
        QCOMPARE(available->count(), offered);

        available->setCurrentIndex(available->findText(qsl("exporter-dep-two")));
        buttonNamed(qsl("pushButton_addDependency"))->click();
        QCOMPARE(required->count(), 1);
        QCOMPARE(required->currentText(), qsl("exporter-dep-two"));
        QCOMPARE(available->count(), offered - 1);
        QCOMPARE(available->findText(qsl("exporter-dep-two")), -1);
        QVERIFY2(available->findText(qsl("exporter-dep-one")) >= 0, "the dependency that was not chosen was taken out of the list as well");

        QTest::keyClick(required, Qt::Key_Delete);
        QCOMPARE(required->count(), 0);
        QVERIFY2(available->findText(qsl("exporter-dep-two")) >= 0, "a removed dependency was not offered again");
    }

    // Module creation is the same dialog relabelled, and it saves to the profile
    // folder and installs what it made rather than leaving a file behind.
    void test_moduleCreationModeSavesToTheProfileAndInstallsWhatItMade()
    {
        const QString moduleName = packageNamed(qsl("exporter-module"));
        makeTrigger(qsl("exporter module trigger"), nullptr);

        openExporter();
        mpExporter->setModuleCreationMode(true);
        QVERIFY2(mpExporter->windowTitle().contains(qsl("Create Module")), qPrintable(qsl("The title has to say what is being made, but said: \"%1\"").arg(mpExporter->windowTitle())));
        QCOMPARE(exportButton()->text(), qsl("Create Module"));
        QVERIFY2(comboNamed(qsl("packageList"))->isHidden(), "the 'update an installed package' dropdown has no meaning when creating a module");

        QVERIFY(checkItem(triggersTop(), qsl("exporter module trigger")));
        settleSaves();
        nameField()->setText(moduleName);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());

        QVERIFY2(QFileInfo::exists(qsl("%1/%2.mpackage").arg(profileHome(), moduleName)),
                 qPrintable(qsl("A module has to be saved in the profile folder rather than the last file dialog location. The dialog said: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(!QFileInfo::exists(packagePath(moduleName)), "the module was written to the package export location as well");
        QVERIFY2(mpHost->mInstalledModules.contains(moduleName), qPrintable(qsl("The module it made was not installed. The dialog said: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(infoLabel()->text().contains(qsl("created and installed successfully")), qPrintable(qsl("The label held: \"%1\"").arg(infoLabel()->text())));
        // the name is cleared so that another module can be made straight away
        QVERIFY2(nameField()->text().isEmpty(), "the module name was left in the field afterwards");
    }

    // The module template is what the box goes back to when clicked and what an untouched module ships,
    // not the package template the dialog was built with.
    void test_aNewModuleKeepsTheModuleDescriptionTemplate()
    {
        const QString moduleName = packageNamed(qsl("exporter-module-template"));
        makeTrigger(qsl("exporter module template trigger"), nullptr);

        openExporter();
        mpExporter->setModuleCreationMode(true);
        auto* description = mpExporter->findChild<QTextEdit*>(qsl("textEdit_description"));
        QVERIFY(description);
        const QString shown = description->toPlainText();
        QVERIFY2(shown.contains(qsl("Module Manager")), qPrintable(qsl("The module template was not shown: \"%1\"").arg(shown)));

        QFocusEvent focusIn(QEvent::FocusIn);
        QApplication::sendEvent(description, &focusIn);
        QVERIFY2(description->toPlainText() == shown, qPrintable(qsl("Clicking into the box swapped the module template for: \"%1\"").arg(description->toPlainText())));
        QFocusEvent focusOut(QEvent::FocusOut);
        QApplication::sendEvent(description, &focusOut);

        QVERIFY(checkItem(triggersTop(), qsl("exporter module template trigger")));
        settleSaves();
        nameField()->setText(moduleName);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());

        QVERIFY2(mpHost->mInstalledModules.contains(moduleName), qPrintable(qsl("The module was not installed: \"%1\"").arg(infoLabel()->text())));
        const QString shipped = mpHost->mModuleInfo.value(moduleName).value(qsl("description"));
        QVERIFY2(shipped.contains(qsl("Module Manager")) && !shipped.contains(qsl("package manager")),
                 qPrintable(qsl("The module shipped a description other than the one shown: \"%1\"").arg(shipped)));
    }

    // An item whose Lua does not work is the one thing the person at this dialog
    // already knows about: it is the item they picked to export, the editor
    // behind the dialog is showing it with an error against it, and nothing here
    // went wrong - the module file is written and holds exactly the Lua the
    // profile has. So the export is reported as what it is, and the broken item
    // is left to the editor rather than restated in red over a good export.
    void test_moduleCreationModeLeavesABrokenItemToTheEditor()
    {
        const QString moduleName = packageNamed(qsl("exporter-broken-module"));
        makeScript(qsl("exporter module broken script"))->setScript(qsl("exporterModuleMissingFunction()"));

        openExporter();
        mpExporter->setModuleCreationMode(true);
        QVERIFY(checkItem(scriptsTop(), qsl("exporter module broken script")));
        settleSaves();
        nameField()->setText(moduleName);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());

        const QString said = infoLabel()->text();
        QVERIFY2(mpHost->mInstalledModules.contains(moduleName), qPrintable(qsl("The module it made was not installed. The dialog said: \"%1\"").arg(said)));
        QVERIFY2(said.contains(qsl("created and installed successfully")), qPrintable(qsl("An export that worked was not reported as one: \"%1\"").arg(said)));
        QVERIFY2(!said.contains(qsl("exporterModuleMissingFunction")), qPrintable(qsl("The dialog repeated the Lua error the editor already shows: \"%1\"").arg(said)));
    }

    // The overwrite is agreed to before anything is written, and the copy
    // already installed is taken away first - an install onto a name a module
    // still holds is refused, so the freshly written file would never load.
    void test_remakingAnInstalledModuleReplacesIt_9495()
    {
        const QString moduleName = packageNamed(qsl("exporter-module-again"));
        makeTrigger(qsl("exporter module again trigger"), nullptr);

        openExporter();
        mpExporter->setModuleCreationMode(true);
        QVERIFY(checkItem(triggersTop(), qsl("exporter module again trigger")));
        settleSaves();
        nameField()->setText(moduleName);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());
        QVERIFY2(mpHost->mInstalledModules.contains(moduleName), qPrintable(qsl("The module was not installed the first time round: \"%1\"").arg(infoLabel()->text())));

        settleSaves();
        nameField()->setText(moduleName);
        answerNextMessageBox(QMessageBox::Yes);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());

        const QString said = infoLabel()->text();
        QCOMPARE(mAnsweredMessageBoxes, 1);
        QVERIFY2(said.contains(qsl("created and installed successfully")), qPrintable(qsl("Remaking the module has to install it again, but the dialog said: \"%1\"").arg(said)));
        QVERIFY2(mpHost->mInstalledModules.contains(moduleName), "the module was not installed the second time round");
        QCOMPARE(triggerCount(moduleName), 1);
    }

    // The "Create Module" dialog invites a save location to be picked, and
    // used to write the module to the profile folder whatever was chosen.
    void test_aModuleIsSavedInTheFolderChosenForIt_9424()
    {
        const QString moduleName = packageNamed(qsl("exporter-module-elsewhere"));
        const QString chosenDir = qsl("%1/module-home").arg(mExportDir);
        QVERIFY(QDir().mkpath(chosenDir));
        makeTrigger(qsl("exporter module location trigger"), nullptr);

        openExporter();
        mpExporter->setModuleCreationMode(true);
        QVERIFY(checkItem(triggersTop(), qsl("exporter module location trigger")));
        QVERIFY2(chooseSaveLocation(chosenDir), "the save location picker was never answered");
        settleSaves();
        nameField()->setText(moduleName);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());

        QVERIFY2(QFileInfo::exists(qsl("%1/%2.mpackage").arg(chosenDir, moduleName)),
                 qPrintable(qsl("The module was not saved where it was told to. The dialog said: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(!QFileInfo::exists(qsl("%1/%2.mpackage").arg(profileHome(), moduleName)), "the module was written into the profile folder as well");
    }

    // Cancelling the picker used to hand the empty string it answers with
    // straight to the export location, quietly undoing the folder already
    // chosen and sending the module back to the profile folder.
    void test_cancellingTheSaveLocationPickerKeepsTheFolderAlreadyChosen_9495()
    {
        const QString moduleName = packageNamed(qsl("exporter-module-picker-cancel"));
        const QString chosenDir = qsl("%1/module-home").arg(mExportDir);
        QVERIFY(QDir().mkpath(chosenDir));
        makeTrigger(qsl("exporter picker cancel trigger"), nullptr);

        openExporter();
        mpExporter->setModuleCreationMode(true);
        QVERIFY(checkItem(triggersTop(), qsl("exporter picker cancel trigger")));
        QVERIFY2(chooseSaveLocation(chosenDir), "the save location picker was never answered");
        QVERIFY2(chooseSaveLocation(QString()), "the picker that was to be cancelled never came up");
        settleSaves();
        nameField()->setText(moduleName);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());

        QVERIFY2(QFileInfo::exists(qsl("%1/%2.mpackage").arg(chosenDir, moduleName)),
                 qPrintable(qsl("Cancelling the picker has to leave the module going where it already was. The dialog said: \"%1\"").arg(infoLabel()->text())));
    }

    // The folder chosen is what every later file dialog opens at. That was
    // remembered as the folder's parent, so the next dialog opened a level up.
    void test_choosingASaveLocationRemembersThatFolderNotItsParent_8309()
    {
        const QString chosenDir = qsl("%1/remembered").arg(mExportDir);
        QVERIFY(QDir().mkpath(chosenDir));

        openExporter();
        QVERIFY2(chooseSaveLocation(chosenDir), "the save location picker was never answered");

        QCOMPARE(MudletApp::getQSettings()->value(qsl("lastFileDialogLocation")).toString(), chosenDir);
    }

    // An asset that is there but cannot be read used to be skipped without a
    // word, shipping a package missing a file it was told to carry.
    void test_anAssetThatCannotBeCopiedStopsTheExport_6828()
    {
        const QString unreadable = qsl("%1/unreadable.txt").arg(mExportDir);
        QVERIFY(writeTextFile(unreadable, qsl("an asset nobody may read")));
        // Windows has no permission bits to clear, so setPermissions() refuses
        // an empty set outright rather than leaving the file unreadable
        if (!QFile::setPermissions(unreadable, QFileDevice::Permissions()) || QFileInfo(unreadable).isReadable()) {
            QSKIP("a file with no permissions set is still readable here, so a copy of one cannot be made to fail");
        }

        const QString packageName = packageNamed(qsl("exporter-unreadable-asset"));
        makeTrigger(qsl("exporter unreadable asset trigger"), nullptr);
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter unreadable asset trigger")));
        addedFiles()->addItem(unreadable);

        nameField()->setText(packageName);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());

        QVERIFY2(infoLabel()->text().contains(qsl("cannot copy")), qPrintable(qsl("The asset that could not be copied has to be reported, but the label held: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(!QFileInfo::exists(packagePath(packageName)), "a package file was written even though one of its assets could not be copied");
    }

    // The description's images are copied into the staging tree and then the
    // ones the description no longer mentions are purged. The description is
    // Markdown, and the pattern that read the images out of it was still
    // looking for the closing quote of an HTML attribute, so it found none of
    // them and the purge took every image with it.
    void test_anImageTheDescriptionUsesIsNotPurgedBeforeZipping_5377()
    {
        const QString packageName = packageNamed(qsl("exporter-description-image"));
        const QString imagePath = qsl("%1/badge.png").arg(mExportDir);
        QVERIFY(writeImage(imagePath));
        makeTrigger(qsl("exporter description image trigger"), nullptr);

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter description image trigger")));
        useDescriptionImage(imagePath);

        QVERIFY2(runExport(packageName), "the export never finished");
        QVERIFY2(QFileInfo::exists(packagePath(packageName)), qPrintable(qsl("No package was written. The dialog said: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(QFileInfo::exists(stagedDescriptionImage(packageName, qsl("badge.png"))), "the image the description uses was purged before zipping");
    }

    // A name with a space in it looked to the purge like an image the
    // description had stopped using - see cleanupUnusedImages().
    void test_anImageWhoseNameHasASpaceIsNotPurgedBeforeZipping_9495()
    {
        const QString packageName = packageNamed(qsl("exporter-spaced-image"));
        const QString imagePath = qsl("%1/my badge.png").arg(mExportDir);
        QVERIFY(writeImage(imagePath));
        makeTrigger(qsl("exporter spaced image trigger"), nullptr);

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter spaced image trigger")));
        useDescriptionImage(imagePath);

        QVERIFY2(runExport(packageName), "the export never finished");
        QVERIFY2(QFileInfo::exists(packagePath(packageName)), qPrintable(qsl("No package was written. The dialog said: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(QFileInfo::exists(stagedDescriptionImage(packageName, qsl("my badge.png"))), "the image with a space in its name was purged before zipping");
    }

    // The description's image has to travel inside the package, and the link to
    // it is written in angle brackets so that it survives $packagePath expanding
    // to a path with spaces in it.
    void test_theDescriptionImageShipsInsideThePackage_9431()
    {
        const QString packageName = packageNamed(qsl("exporter-shipped-image"));
        const QString imagePath = qsl("%1/badge.png").arg(mExportDir);
        QVERIFY(writeImage(imagePath));
        makeTrigger(qsl("exporter shipped image trigger"), nullptr);

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter shipped image trigger")));
        useDescriptionImage(imagePath);

        QVERIFY2(runExport(packageName), "the export never finished");
        settleSaves();
        auto [installed, reason] = mpHost->installPackage(packagePath(packageName), enums::PackageModuleType::Package);
        QVERIFY2(installed, qPrintable(reason));

        QVERIFY2(QFileInfo::exists(qsl("%1/%2/.mudlet/description_images/badge.png").arg(profileHome(), packageName)), "the description image was not inside the package");
        const QString description = mpHost->mPackageInfo.value(packageName).value(qsl("description"));
        QVERIFY2(description.contains(qsl("<$packagePath/.mudlet/description_images/badge.png>")), qPrintable(qsl("The description held: \"%1\"").arg(description)));
    }

    // Opening the package details has to leave the description, the one field
    // here meant for more than a line, room to show a decent part of itself.
    void test_theDescriptionShowsAtLeastTenLinesWhenTheDetailsAreOpened_7051()
    {
        openExporter();
        mpExporter->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpExporter));
        auto* description = mpExporter->findChild<QTextEdit*>(qsl("textEdit_description"));
        QVERIFY(description);
        auto linesShown = [description]() {
            const int textHeight = description->viewport()->height() - qCeil(2 * description->document()->documentMargin());
            return textHeight / description->fontMetrics().lineSpacing();
        };

        buttonNamed(qsl("pushButton_openInfos"))->click();
        QVERIFY2(QTest::qWaitFor(
                         [&linesShown]() {
                             return linesShown() >= 10;
                         },
                         2s),
                 qPrintable(qsl("the description shows only %1 lines of text").arg(linesShown())));
    }

    // The icon of the package being updated is drawn as a pixmap in a label
    // rather than as a stylesheet border image. The label is always on show, so a
    // package without an icon must not leave the last package's picture in it.
    void test_theIconPreviewIsShownOnlyForAPackageThatHasOne_5028()
    {
        const QString withIcon = qsl("exporter-with-icon");
        const QString withoutIcon = qsl("exporter-without-icon");
        const QString iconDirectory = qsl("%1/%2/.mudlet/Icon").arg(profileHome(), withIcon);
        QVERIFY(QDir().mkpath(iconDirectory));
        QVERIFY(writeImage(qsl("%1/badge.png").arg(iconDirectory)));

        mpHost->mInstalledPackages << withIcon << withoutIcon;
        mpHost->mPackageInfo[withIcon] = QMap<QString, QString>{{qsl("mpackage"), withIcon}, {qsl("icon"), qsl("badge.png")}};
        mpHost->mPackageInfo[withoutIcon] = QMap<QString, QString>{{qsl("mpackage"), withoutIcon}};

        openExporter();
        auto* iconLabel = mpExporter->findChild<QLabel*>(qsl("Icon"));
        QVERIFY(iconLabel);
        auto* packageList = comboNamed(qsl("packageList"));
        const int withIconIndex = packageList->findText(withIcon);
        const int withoutIconIndex = packageList->findText(withoutIcon);
        QVERIFY2(withIconIndex > 0 && withoutIconIndex > 0, "the installed packages were not offered in the dropdown");

        packageList->setCurrentIndex(withIconIndex);
        QVERIFY2(!iconLabel->isHidden(), "the icon of the package being updated was not shown");
        QVERIFY2(!iconLabel->pixmap().isNull(), "the icon label was left with nothing to draw");
        const QImage shown = iconLabel->pixmap().toImage();
        QVERIFY2(shown.pixel(shown.width() / 2, shown.height() / 2) == qRgb(255, 0, 255), "the icon label does not show the package's own icon");
        QVERIFY2(!buttonNamed(qsl("pushButton_removeIcon"))->isHidden(), "the icon of the package being updated cannot be removed");

        packageList->setCurrentIndex(withoutIconIndex);
        const QImage left = iconLabel->pixmap().toImage();
        QVERIFY2(left.isNull() || left.pixel(left.width() / 2, left.height() / 2) != qRgb(255, 0, 255), "the icon label was left showing the previous package's icon");
        QVERIFY2(buttonNamed(qsl("pushButton_removeIcon"))->isHidden(), "the remove button was left showing for a package that has no icon");
    }

    // Dropping an image onto the icon area sets the icon the file picker would,
    // and shows it is a drop target while the image hovers over it.
    void test_anImageDroppedOnTheIconAreaBecomesTheIcon_4994()
    {
        const QString packageName = packageNamed(qsl("exporter-dropped-icon"));
        const QString iconPath = qsl("%1/Dropped Icon.PNG").arg(mExportDir);
        QVERIFY(writeImage(iconPath));
        const QString notAnImage = qsl("%1/readme.txt").arg(mExportDir);
        QFile text(notAnImage);
        QVERIFY(text.open(QIODevice::WriteOnly));
        text.write("not an image");
        text.close();
        makeTrigger(qsl("exporter dropped icon trigger"), nullptr);

        openExporter();
        auto* iconArea = mpExporter->findChild<QWidget*>(qsl("widget_icon"));
        auto* iconLabel = mpExporter->findChild<QLabel*>(qsl("Icon"));
        QVERIFY(iconArea);
        QVERIFY(iconLabel);
        QVERIFY2(iconArea->acceptDrops(), "the icon area does not take drops");
        // Qt hands a drop to the nearest widget that accepts drops, so a child that did would swallow it
        for (auto* child : iconArea->findChildren<QWidget*>()) {
            QVERIFY2(!child->acceptDrops(), qPrintable(qsl("%1 would keep drops from the icon area").arg(child->objectName())));
        }
        // The icon box shows a placeholder until an icon is chosen, and only a chosen icon can be removed
        QVERIFY2(buttonNamed(qsl("pushButton_removeIcon"))->isHidden(), "the package already had an icon before anything was dropped");
        const QPoint centre = iconArea->rect().center();
        // The icon box, where the picture lands, takes the accent while an image it would take is over the area
        const QColor highlight = uiDesign::themeTokens().accent;
        auto highlighted = [&]() {
            const QImage image = iconLabel->grab().toImage();
            // The dashed edge is drawn antialiased, so its pixels are the accent at part strength
            for (int x = 0; x < image.width(); ++x) {
                const QColor pixel = image.pixelColor(x, 0);
                if (pixel.alpha() > 128 && qAbs(pixel.red() - highlight.red()) <= 3 && qAbs(pixel.green() - highlight.green()) <= 3 && qAbs(pixel.blue() - highlight.blue()) <= 3) {
                    return true;
                }
            }
            return false;
        };
        QVERIFY(!highlighted());

        // Sent already accepted, as Qt carries an earlier answer over, so refusing has to be explicit
        auto refused = [&](const QList<QUrl>& urls, Qt::DropActions actions = Qt::CopyAction) {
            QMimeData mimeData;
            mimeData.setUrls(urls);
            QDragEnterEvent enter(centre, actions, &mimeData, Qt::LeftButton, Qt::NoModifier);
            enter.setAccepted(true);
            QApplication::sendEvent(iconArea, &enter);
            return !enter.isAccepted() && !highlighted();
        };
        QVERIFY2(refused({QUrl::fromLocalFile(notAnImage)}), "a file that is not an image was taken for the icon");
        QVERIFY2(refused({QUrl::fromLocalFile(iconPath), QUrl::fromLocalFile(iconPath)}), "two files were taken for the one icon");
        QVERIFY2(refused({QUrl(qsl("https://www.mudlet.org/icon.png"))}), "a remote image was taken for the icon");
        QVERIFY2(refused({QUrl::fromLocalFile(iconPath)}, Qt::MoveAction), "an image that could only be moved was taken for the icon");

        const QString vanishingPath = qsl("%1/vanishing.png").arg(mExportDir);
        QVERIFY(writeImage(vanishingPath));
        QMimeData vanishing;
        vanishing.setUrls({QUrl::fromLocalFile(vanishingPath)});
        QDragEnterEvent vanishingEnter(centre, Qt::CopyAction, &vanishing, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(iconArea, &vanishingEnter);
        QVERIFY(vanishingEnter.isAccepted());
        QVERIFY(QFile::remove(vanishingPath));
        QVERIFY2(highlighted(), "the icon area was not marked for an image it took");
        QDragMoveEvent vanishingMove(centre, Qt::CopyAction, &vanishing, Qt::LeftButton, Qt::NoModifier);
        vanishingMove.setAccepted(true);
        QApplication::sendEvent(iconArea, &vanishingMove);
        QVERIFY2(!vanishingMove.isAccepted(), "a move over the icon area with an image that had gone was taken");
        QVERIFY2(!highlighted(), "the icon area stayed marked after it refused a move");
        QDropEvent vanishingDrop(centre, Qt::CopyAction, &vanishing, Qt::LeftButton, Qt::NoModifier);
        vanishingDrop.setAccepted(true);
        QApplication::sendEvent(iconArea, &vanishingDrop);
        QVERIFY2(!vanishingDrop.isAccepted(), "a drop of an image that had gone was reported as taken");
        QVERIFY2(!highlighted(), "the icon area stayed marked after a refused drop");
        QVERIFY2(buttonNamed(qsl("pushButton_removeIcon"))->isHidden(), "a refused drop set the icon");

        QMimeData mimeData;
        mimeData.setUrls({QUrl::fromLocalFile(iconPath)});
        QDragEnterEvent enter(centre, Qt::CopyAction | Qt::MoveAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        enter.setAccepted(false);
        QApplication::sendEvent(iconArea, &enter);
        QVERIFY2(enter.isAccepted(), "the icon area refused an image");
        QCOMPARE(enter.dropAction(), Qt::CopyAction);
        QVERIFY2(highlighted(), "the icon area was not marked as a drop target");
        QDragLeaveEvent leave;
        QApplication::sendEvent(iconArea, &leave);
        QVERIFY2(!highlighted(), "the icon area stayed marked after the drag left it");

        QDragEnterEvent reenter(centre, Qt::CopyAction | Qt::MoveAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        reenter.setAccepted(false);
        QApplication::sendEvent(iconArea, &reenter);
        QVERIFY2(reenter.isAccepted(), "the icon area refused the image coming back");
        QVERIFY2(highlighted(), "the icon area was not marked when the image came back");
        QDropEvent drop(centre, Qt::CopyAction | Qt::MoveAction, &mimeData, Qt::LeftButton, Qt::NoModifier);
        drop.setAccepted(false);
        QApplication::sendEvent(iconArea, &drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(drop.dropAction(), Qt::CopyAction);
        QVERIFY2(!highlighted(), "the icon area stayed marked after the drop");
        QVERIFY2(!iconLabel->isHidden(), "the dropped icon was not shown");
        QVERIFY2(!iconLabel->pixmap().isNull(), "the icon label was left with nothing to draw");
        QVERIFY2(!buttonNamed(qsl("pushButton_removeIcon"))->isHidden(), "the dropped icon cannot be removed");

        QVERIFY(checkItem(triggersTop(), qsl("exporter dropped icon trigger")));
        QVERIFY2(runExport(packageName), "the export never finished");
        QVERIFY2(QFileInfo::exists(packagePath(packageName)), qPrintable(qsl("No package was written. The dialog said: \"%1\"").arg(infoLabel()->text())));
        QCOMPARE(QDir(qsl("%1/.mudlet/Icon").arg(stagingPath(packageName))).entryList(QDir::Files), QStringList{qsl("Dropped Icon.PNG")});
    }

    // Re-exporting an installed package with a new icon has to ship that icon
    // alone, without listing the package's own .mudlet folder as an asset, while
    // the images its description already uses still come along.
    void test_aNewIconReplacesTheOldOneWhenReExporting_5254()
    {
        const QString existingPackage = packageNamed(qsl("exporter-reiconed"));
        const QString dataDirectory = qsl("%1/%2/.mudlet").arg(profileHome(), existingPackage);
        QVERIFY(QDir().mkpath(qsl("%1/Icon").arg(dataDirectory)));
        QVERIFY(QDir().mkpath(qsl("%1/description_images").arg(dataDirectory)));
        QVERIFY(writeImage(qsl("%1/Icon/old-icon.png").arg(dataDirectory)));
        QVERIFY(writeImage(qsl("%1/description_images/shot.png").arg(dataDirectory)));
        const QString newIcon = qsl("%1/new-icon.png").arg(mExportDir);
        QVERIFY(writeImage(newIcon));

        auto* member = makeTrigger(qsl("exporter reiconed member"), nullptr);
        member->mPackageName = existingPackage;
        mpHost->mInstalledPackages << existingPackage;
        mpHost->mPackageInfo[existingPackage] = QMap<QString, QString>{
                {qsl("mpackage"), existingPackage}, {qsl("icon"), qsl("old-icon.png")}, {qsl("description"), qsl("![shot](<$packagePath/.mudlet/description_images/shot.png>)")}};

        openExporter();
        auto* packageList = comboNamed(qsl("packageList"));
        const int index = packageList->findText(existingPackage);
        QVERIFY2(index > 0, "the installed package was not offered in the dropdown");
        packageList->setCurrentIndex(index);
        QCOMPARE(addedFiles()->count(), 0);

        QVERIFY2(chooseIcon(newIcon), "the icon picker was never answered");
        QVERIFY2(runExport(existingPackage), "the export never finished");
        QVERIFY2(QFileInfo::exists(packagePath(existingPackage)), qPrintable(qsl("No package was written. The dialog said: \"%1\"").arg(infoLabel()->text())));

        const QString staging = stagingPath(existingPackage);
        QCOMPARE(QDir(qsl("%1/.mudlet/Icon").arg(staging)).entryList(QDir::Files), QStringList{qsl("new-icon.png")});
        QVERIFY2(QFileInfo::exists(stagedDescriptionImage(existingPackage, qsl("shot.png"))), "the image the description already used was left out");
    }

    // The first dropdown entry starts over, description included, so nothing of the
    // package before may reach the next export. The stray file is what shows it: the
    // export prunes unused description images whichever package they came from
    void test_theFirstEntryLeavesThePackageBeforeOutOfTheExport_5254()
    {
        const QString existingPackage = packageNamed(qsl("exporter-backtofirst"));
        const QString dataDirectory = qsl("%1/%2/.mudlet").arg(profileHome(), existingPackage);
        QVERIFY(QDir().mkpath(qsl("%1/description_images").arg(dataDirectory)));
        QVERIFY(writeImage(qsl("%1/description_images/shot.png").arg(dataDirectory)));
        QFile stray(qsl("%1/stray.txt").arg(dataDirectory));
        QVERIFY(stray.open(QIODevice::WriteOnly));
        stray.close();

        auto* member = makeTrigger(qsl("exporter backtofirst member"), nullptr);
        member->mPackageName = existingPackage;
        mpHost->mInstalledPackages << existingPackage;
        mpHost->mPackageInfo[existingPackage] = QMap<QString, QString>{{qsl("mpackage"), existingPackage}, {qsl("description"), qsl("![shot](<$packagePath/.mudlet/description_images/shot.png>)")}};

        openExporter();
        auto* packageList = comboNamed(qsl("packageList"));
        const int index = packageList->findText(existingPackage);
        QVERIFY2(index > 0, "the installed package was not offered in the dropdown");
        packageList->setCurrentIndex(index);
        packageList->setCurrentIndex(0);
        QVERIFY(checkItem(triggersTop(), qsl("exporter backtofirst member")));

        const QString newPackage = packageNamed(qsl("exporter-backtofirst-copy"));
        QVERIFY2(runExport(newPackage), "the export never finished");
        QVERIFY2(QFileInfo::exists(packagePath(newPackage)), qPrintable(qsl("No package was written. The dialog said: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(!QFileInfo::exists(stagedDescriptionImage(newPackage, qsl("shot.png"))), "an image of the package before came along after starting over");
        QVERIFY2(!QFileInfo::exists(qsl("%1/.mudlet/stray.txt").arg(stagingPath(newPackage))), "the package before's data came along after starting over");
    }

    // The zip's finished handler dies with the dialog, so the dialog's destructor
    // has to wind the export up: cursor, lock and watcher
    void test_closingTheDialogMidExportLeavesExportingPossible_10441()
    {
        const QString packageName = packageNamed(qsl("exporter-closed-mid-export"));
        makeTrigger(qsl("exporter mid-export trigger"), nullptr);
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter mid-export trigger")));
        nameField()->setText(packageName);
        QVERIFY2(!QApplication::overrideCursor(), "a cursor was already overridden before the export began");

        mpExporter->slot_exportPackage();
        QVERIFY2(infoLabel()->text().contains(qsl("Exporting package...")), qPrintable(qsl("The zip was never started; the dialog said: \"%1\"").arg(infoLabel()->text())));
        // no event loop has run since, so the export's finished handler cannot have
        delete mpExporter;
        mpExporter = nullptr;
        QVERIFY2(!QApplication::overrideCursor(), "the busy cursor was left up after the exporting dialog went away");

        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter mid-export trigger")));
        nameField()->setText(packageNamed(qsl("exporter-after-closed-export")));
        QVERIFY2(!exportButton()->isEnabled(), "another export was offered while the closed dialog's zip could still be reading its staging folder");
        QVERIFY2(QThreadPool::globalInstance()->waitForDone(30000), "the zip was still running after 30 seconds");
        QVERIFY2(QFileInfo::exists(packagePath(packageName)), "closing the dialog stopped its package from being written");
        // the zip's end is reported through the event loop, and no field is touched to re-check the button
        QTRY_VERIFY2(exportButton()->isEnabled(), qPrintable(qsl("Exporting stayed blocked after the dialog that was exporting went away; the button said: \"%1\"").arg(exportButton()->toolTip())));
        QTRY_VERIFY2(qApp->findChildren<QFutureWatcherBase*>(Qt::FindDirectChildrenOnly).isEmpty(), "the closed dialog's zip watcher was never deleted");
    }

    void test_aZipThatFailsAfterItsDialogClosedIsLogged()
    {
        const QString packageName = packageNamed(qsl("exporter-fails-after-close"));
        makeTrigger(qsl("exporter fails after close trigger"), nullptr);
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter fails after close trigger")));
        nameField()->setText(packageName);
        // a folder where the package file goes makes the zip fail; permissions would not stop root
        QVERIFY(QDir().mkpath(packagePath(packageName)));
        answerNextMessageBox(QMessageBox::Yes);

        mpExporter->slot_exportPackage();
        QVERIFY2(infoLabel()->text().contains(qsl("Exporting package...")), qPrintable(qsl("The zip was never started; the dialog said: \"%1\"").arg(infoLabel()->text())));
        delete mpExporter;
        mpExporter = nullptr;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("exporting \"%1\" failed after its dialog was closed").arg(packageName)));
        QVERIFY2(QThreadPool::globalInstance()->waitForDone(30000), "the zip was still running after 30 seconds");
        QTRY_VERIFY2(qApp->findChildren<QFutureWatcherBase*>(Qt::FindDirectChildrenOnly).isEmpty(), "the closed dialog's zip watcher was never deleted");
    }

    // Cancel only asks the zip to stop; until it has, its staging folder may still be read
    void test_cancellingHoldsEveryExportOffUntilTheZipHasStopped()
    {
#if !defined(LIBZIP_SUPPORTS_CANCELLING)
        QSKIP("this libzip cannot cancel an export");
#endif
        const QString packageName = packageNamed(qsl("exporter-cancelled-mid-zip"));
        makeTrigger(qsl("exporter mid-zip cancel trigger"), nullptr);
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter mid-zip cancel trigger")));
        nameField()->setText(packageName);

        mpExporter->slot_exportPackage();
        QVERIFY2(clickCancel(), "the Cancel button was not showing during the export");
        QVERIFY2(!exportButton()->isEnabled(), "Export was offered again before the cancelled zip had stopped");
        auto other = openAnotherExporter(packageNamed(qsl("exporter-while-cancelling")), qsl("exporter mid-zip cancel trigger"));
        QVERIFY2(!exportButtonOf(other.get())->isEnabled(), "another exporter offered Export while the cancelled zip was still running");
        other->slot_exportPackage();
        const QString otherSaid = other->findChild<QLabel*>(qsl("infoLabel"))->text();
        QVERIFY2(otherSaid.contains(qsl("still being exported")), qPrintable(qsl("A second export was started alongside the cancelled one; it said: \"%1\"").arg(otherSaid)));

        QVERIFY(waitForExportToSettle());
        QTRY_VERIFY2(exportButton()->isEnabled(), "Export stayed off after the cancelled zip had stopped");
        QVERIFY2(exportButtonOf(other.get())->isEnabled(), "the other exporter was not told the cancelled zip had stopped");
        QVERIFY2(!QApplication::overrideCursor(), "the busy cursor was left up");
    }

    // The lock is shared, so an exporter that was open before the export began is held off too
    void test_anExporterAlreadyOpenIsHeldOffWhileAnotherExports()
    {
        makeTrigger(qsl("exporter already open trigger"), nullptr);
        const QString otherName = packageNamed(qsl("exporter-already-open"));
        {
            QFile existing(packagePath(otherName));
            QVERIFY(existing.open(QIODevice::WriteOnly));
        }
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter already open trigger")));
        nameField()->setText(packageNamed(qsl("exporter-opened-first")));
        auto other = openAnotherExporter(otherName, qsl("exporter already open trigger"));
        QVERIFY2(exportButtonOf(other.get())->isEnabled(), "the other exporter did not offer Export before any export began");

        mpExporter->slot_exportPackage();
        QVERIFY2(infoLabel()->text().contains(qsl("Exporting package...")), qPrintable(qsl("The zip was never started; the dialog said: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(!exportButtonOf(other.get())->isEnabled(), "an exporter that was already open still offered Export while another export ran");
        // answered so that a prompt shown in error cannot hang the test
        answerNextMessageBox(QMessageBox::Yes);
        other->slot_exportPackage();
        QVERIFY2(mAnsweredMessageBoxes == 0, "the user was asked to overwrite a package that could not be exported yet");
        const QString otherSaid = other->findChild<QLabel*>(qsl("infoLabel"))->text();
        QVERIFY2(otherSaid.contains(qsl("still being exported")), qPrintable(qsl("A second export was started alongside the first; it said: \"%1\"").arg(otherSaid)));

        QVERIFY(waitForExportToSettle());
        QTRY_VERIFY2(exportButtonOf(other.get())->isEnabled(), "the other exporter was not told the export had ended");
    }

    // An uninstall refused while a profile save runs is one of the export's exits
    void test_aModuleWhoseOldCopyCannotBeRemovedLetsGoOfItsExport()
    {
        const QString moduleName = packageNamed(qsl("exporter-module-not-removed"));
        makeTrigger(qsl("exporter module not removed trigger"), nullptr);
        openExporter();
        mpExporter->setModuleCreationMode(true);
        QVERIFY(checkItem(triggersTop(), qsl("exporter module not removed trigger")));
        settleSaves();
        nameField()->setText(moduleName);
        mpExporter->slot_exportPackage();
        QVERIFY(waitForExportToSettle());
        QVERIFY2(mpHost->mInstalledModules.contains(moduleName), qPrintable(qsl("The module was not installed the first time round: \"%1\"").arg(infoLabel()->text())));
        QTRY_VERIFY(mpExporter->findChildren<QFutureWatcherBase*>().isEmpty());

        settleSaves();
        nameField()->setText(moduleName);
        answerNextMessageBox(QMessageBox::Yes);
        mpExporter->slot_exportPackage();
        mpHost->mWritingHostAndModules = true;
        const bool settled = waitForExportToSettle();
        mpHost->mWritingHostAndModules = false;
        QVERIFY(settled);

        QVERIFY2(infoLabel()->text().contains(qsl("failed to uninstall existing version")), qPrintable(qsl("The uninstall was not refused; the dialog said: \"%1\"").arg(infoLabel()->text())));
        QTRY_VERIFY2(mpExporter->findChildren<QFutureWatcherBase*>().isEmpty(), "the export's zip watcher was left behind");
        QVERIFY2(!QApplication::overrideCursor(), "the busy cursor was left up");
    }

    // processEvents() inside the export can run whatever deletes the dialog
    void test_deletingTheDialogWhileTheExportGetsReadyEndsIt()
    {
        makeTrigger(qsl("exporter deleted early trigger"), nullptr);
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter deleted early trigger")));
        nameField()->setText(packageNamed(qsl("exporter-deleted-early")));
        dlgPackageExporter* exporter = mpExporter;
        QMetaObject::invokeMethod(
                this,
                [this]() {
                    delete mpExporter;
                    mpExporter = nullptr;
                },
                Qt::QueuedConnection);

        exporter->slot_exportPackage();
        QVERIFY2(!mpExporter, "the dialog was not deleted while the export got ready");
        QVERIFY2(!QApplication::overrideCursor(), "the busy cursor was left up");
        auto other = openAnotherExporter(packageNamed(qsl("exporter-after-deleted-early")), qsl("exporter deleted early trigger"));
        QVERIFY2(exportButtonOf(other.get())->isEnabled(), "exporting stayed blocked after the dialog was deleted");
    }

    // Cancel is shown, and the event loop runs, before the zip is started
    void test_cancellingBeforeTheZipStartsStopsThePackageBeingWritten()
    {
#if !defined(LIBZIP_SUPPORTS_CANCELLING)
        QSKIP("this libzip cannot cancel an export");
#endif
        const QString packageName = packageNamed(qsl("exporter-cancelled-early"));
        makeTrigger(qsl("exporter early cancel trigger"), nullptr);
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter early cancel trigger")));
        nameField()->setText(packageName);

        bool cancelClicked = false;
        QMetaObject::invokeMethod(
                this,
                [this, &cancelClicked]() {
                    auto* box = mpExporter->findChild<QDialogButtonBox*>(qsl("buttonBox"));
                    for (auto* button : box->buttons()) {
                        if (box->buttonRole(button) == QDialogButtonBox::ResetRole && !button->isHidden()) {
                            button->click();
                            cancelClicked = true;
                        }
                    }
                },
                Qt::QueuedConnection);
        mpExporter->slot_exportPackage();
        QVERIFY2(cancelClicked, "the Cancel button was not showing while the export was getting ready");
        QVERIFY(waitForExportToSettle());
        QVERIFY2(infoLabel()->text().contains(qsl("Export cancelled.")), qPrintable(qsl("Cancelling did not stop the export; the dialog said: \"%1\"").arg(infoLabel()->text())));
        QVERIFY2(!QFileInfo::exists(packagePath(packageName)), "the package was written although the export was cancelled");
    }

    // The recount waits for a zero timer and only one is armed at a time, so a
    // dialog gone before its timer ran must not stop the next one from counting.
    void test_theCountKeepsUpAfterADialogClosedBeforeItCounted_10442()
    {
        makeTrigger(qsl("exporter early-closed count"), nullptr);
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter early-closed count")));
        // replaced with no event loop run in between, so its recount is still pending
        openExporter();
        QVERIFY(checkItem(triggersTop(), qsl("exporter early-closed count")));

        const QString expected = countedTitle(1);
        QVERIFY2(QTest::qWaitFor(
                         [this, expected]() {
                             return selectionTitle() == expected;
                         },
                         2s),
                 qPrintable(qsl("The title never took the count, and said: \"%1\"").arg(selectionTitle())));
    }

    // Each dialog has its own pending recount, so one exporter's pending
    // recount must not hold back another dialog's checked in the same pass.
    void test_twoOpenExportersEachKeepTheirOwnCount_10442()
    {
        makeTrigger(qsl("exporter twin count"), nullptr);
        openExporter();
        auto other = std::make_unique<dlgPackageExporter>(nullptr, mpHost);
        auto* otherTree = other->findChild<QTreeWidget*>(qsl("treeWidget_exportSelection"));
        auto* otherBox = other->findChild<QGroupBox*>(qsl("groupBox_exportSelection"));
        QVERIFY(otherTree && otherBox);

        QVERIFY(checkItem(triggersTop(), qsl("exporter twin count")));
        QVERIFY(checkItem(otherTree->topLevelItem(0), qsl("exporter twin count")));

        const QString expected = countedTitle(1);
        QVERIFY2(QTest::qWaitFor(
                         [this, expected, otherBox]() {
                             return selectionTitle() == expected && otherBox->title() == expected;
                         },
                         2s),
                 qPrintable(qsl("The titles said \"%1\" and \"%2\"").arg(selectionTitle(), otherBox->title())));
    }

    // Checking a folder changes every item under it, and those changes are
    // folded into one recount rather than a tree walk for each of them.
    void test_checkingAFolderRecountsOnce()
    {
        auto* folder = makeTrigger(qsl("exporter recount group"), nullptr, true);
        makeTrigger(qsl("exporter recount one"), folder);
        makeTrigger(qsl("exporter recount two"), folder);
        makeTrigger(qsl("exporter recount three"), folder);
        openExporter();

        // The recount is a zero timer, which Qt posts to the dialog as a queued
        // call; a recount delivered any other way would count 0 here, so expect 1
        class QueuedCallCounter : public QObject
        {
        public:
            int mCount = 0;
            bool eventFilter(QObject*, QEvent* event) override
            {
                if (event->type() == QEvent::MetaCall) {
                    ++mCount;
                }
                return false;
            }
        } counter;
        mpExporter->installEventFilter(&counter);
        itemNamed(triggersTop(), qsl("exporter recount group"))->setCheckState(0, Qt::Checked);
        const QString expected = countedTitle(4);
        QVERIFY2(QTest::qWaitFor(
                         [this, expected]() {
                             return selectionTitle() == expected;
                         },
                         2s),
                 qPrintable(qsl("The title never took the count, and said: \"%1\"").arg(selectionTitle())));
        mpExporter->removeEventFilter(&counter);
        QVERIFY2(counter.mCount == 1, qPrintable(qsl("checking one folder queued %1 recounts to the dialog").arg(counter.mCount)));
    }
};

#include "PackageExporterDialogTest.moc"
MUDLET_GROUPED_TEST_MAIN(PackageExporterDialogTest)

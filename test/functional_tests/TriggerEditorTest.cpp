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

/*
 * Functional tests for the trigger editor and its widgets.
 *
 * Run with: ctest -R TriggerEditorTest -V
 */

#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <chrono>

#include <QAbstractItemView>
#include <QAccessible>
#include <QAction>
#include <QComboBox>
#include <QHeaderView>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDialog>
#include <QMenu>
#include <QScopeGuard>
#include <QShortcut>

#include "ChipRow.h"
#include "HostDialogs.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "MudletInstanceCoordinator.h"
#include "TLuaInterpreter.h"
#include "TAlias.h"
#include "TTrigger.h"
#include "TriggerUnit.h"
#include "TConsole.h"
#include "TTextEdit.h"
#include "TMap.h"
#include "dlgAliasMainArea.h"
#include "dlgScriptsMainArea.h"
#include "dlgTriggerEditor.h"
#include "dlgTriggerPatternEdit.h"
#include "SingleLineTextEdit.h"
#include "TelnetServerStub.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"
#include "SidebarItemDelegate.h"
#include "uiDesign.h"

#include <QListWidget>

#include "GroupedTest.h"

using namespace std::chrono_literals;

class TriggerEditorTest : public QObject {
  Q_OBJECT

private:
  QTemporaryDir mConfigDir;
  QByteArray mSavedXdg;
  TelnetServerStub *mpServer = nullptr;
  Host *mpHost = nullptr;
  const QString mHostname = "TriggerEditor-Test";
  QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
  const QString mLocalhost = "localhost";

  void startProfile(const QString &hostname, const QString &address,
                    const QString &port) {
    mpHost = TestProfile::create(hostname, address, port);
    if (!mpHost) {
      QFAIL("No active host available.");
    }

    QSignalSpy spy2(&(mpHost->mTelnet), &cTelnet::signal_connected);
    if (mpHost->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState && !spy2.wait(8s)) {
      QFAIL("Could not connect with the host.");
    }
  }

  void deleteProfileDirectory(const QString &profileName) {
    const QString path =
        MudletApp::getMudletPath(enums::profileHomePath, profileName);
    QDir dir(path);
    if (dir.exists()) {
      dir.removeRecursively();
    }
  }

  // doCleanReset() rebuilds the trees later, so wait for the item to come back
  QTreeWidgetItem *resetAndFindItem(dlgTriggerEditor *pEditor, QTreeWidget *pTree, const QString &name) {
    QTreeWidgetItem *pItem = nullptr;
    pEditor->doCleanReset();
    if (!QTest::qWaitFor([&]() {
          const auto found = pTree->findItems(name, Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive, 0);
          pItem = found.isEmpty() ? nullptr : found.first();
          return pItem != nullptr;
        })) {
      return nullptr;
    }
    return pItem;
  }

  // Opens the script in the editor and types over it without saving
  QTreeWidgetItem *typeIntoScript(dlgTriggerEditor *pEditor, const QString &name, const QString &text) {
    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_scripts"));
    QTreeWidgetItem *pItem = resetAndFindItem(pEditor, pTree, name);
    if (!pItem) {
      return nullptr;
    }
    pEditor->slot_showScripts();
    pTree->setCurrentItem(pItem);
    pEditor->slot_scriptsSelected(pItem);
    pEditor->mpSourceEditorEdbeeDocument->setText(text);
    return pItem;
  }

private slots:
  void initTestCase() {
    if (portableMarkerPresent()) {
      QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, "
            "so the config dir cannot be redirected");
    }

    // A config root of this process's own. Sharing the developer's
    // ~/.config/mudlet means sharing a profile list, so a second copy of this
    // test running at the same time is told the name it types is already in
    // use and never gets an enabled Connect button. Since #9712 the opt-in
    // that makes setupConfig() adopt a directory is
    // $XDG_CONFIG_HOME/mudlet/profiles, not the mudlet directory alone.
    QVERIFY(mConfigDir.isValid());
    QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
    mSavedXdg = qgetenv("XDG_CONFIG_HOME");
    qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

    mpServer = new TelnetServerStub(qApp);
    mpServer->start(mLocalhost, 0); // ephemeral OS-assigned port avoids collisions across concurrent test runs
    mPort = QString::number(mpServer->serverPort());
    mudlet::start();
    mudlet::self()->setupConfig();
    QCOMPARE(MudletApp::getMudletPath(enums::mainPath),
             qsl("%1/mudlet").arg(mConfigDir.path()));
    mudlet::self()->takeOwnershipOfInstanceCoordinator(
        std::make_unique<MudletInstanceCoordinator>(
            "MudletInstanceCoordinator"));
    mudlet::self()->init();
    mudlet::self()->setStorePasswordsSecurely(false);
    deleteProfileDirectory(mHostname);

    startProfile(mHostname, mLocalhost, mPort);
    mpHost = mudlet::self()->getActiveHost();
    QVERIFY2(mpHost, "No active host after profile creation");
  }

  void cleanupTestCase() {
    mpHost = nullptr;
    delete mpServer;
    mpServer = nullptr;
    // Null when initTestCase skipped or failed ahead of mudlet::start()
    if (mudlet::self()) {
      deleteProfileDirectory(mHostname);
      delete mudlet::self();
    }
    mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME")
                       : qputenv("XDG_CONFIG_HOME", mSavedXdg);
  }

  // Verify that copying text from the pattern editor strips the middle dot
  // whitespace markers (U+00B7) that visualise leading/trailing spaces
  void test_copyFromPatternEditorStripsWhitespaceMarks() {
    const QChar middleDot(0x00B7);

    SingleLineTextEdit edit;

    // Simulate what markQString produces for "  ^pattern$  "
    edit.setPlainText(QString("%1%1^pattern$%1%1").arg(middleDot));

    // Select all and copy via keyboard shortcut
    edit.selectAll();
    QTest::keyClick(&edit, Qt::Key_C, Qt::ControlModifier);

    const QClipboard *clipboard = QGuiApplication::clipboard();
    QVERIFY(clipboard);

    const QString copied = clipboard->text();
    QVERIFY2(!copied.contains(middleDot),
             "Copied text should not contain middle dot formatting marks");
    QCOMPARE(copied, qsl("  ^pattern$  "));
  }

  // Opening the context menu sends the focused editor a FocusOut with
  // Qt::PopupFocusReason, so a focus-out that drops the selection leaves the
  // menu's own Copy entry with nothing to copy (#10330)
  void test_copyFromPatternEditorContextMenu() {
    SingleLineTextEdit edit;
    edit.setPlainText(qsl("^pattern$"));
    edit.show();
    edit.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&edit));
    edit.setFocus();
    QTRY_VERIFY(edit.hasFocus());
    edit.selectAll();

    QClipboard *clipboard = QGuiApplication::clipboard();
    QVERIFY(clipboard);
    clipboard->setText(qsl("previous clipboard contents"));

    // Qt only sends that FocusOut for the first popup, and a menu left open
    // past a failed assertion would outlive the test
    QVERIFY2(!QApplication::activePopupWidget(), "a popup was already open");
    const auto closePopup = qScopeGuard([] {
      if (auto *popup = QApplication::activePopupWidget()) {
        popup->close();
      }
    });

    const QPoint pos(5, 5);
    QContextMenuEvent contextMenuEvent(QContextMenuEvent::Mouse, pos,
                                       edit.viewport()->mapToGlobal(pos));
    QApplication::sendEvent(edit.viewport(), &contextMenuEvent);

    auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
    QVERIFY2(menu, "right-clicking the pattern editor did not open its context menu");
    auto *copyAction = menu->findChild<QAction *>(qsl("edit-copy"));
    QVERIFY2(copyAction, "the context menu has no Copy entry named edit-copy");
    copyAction->trigger();

    QCOMPARE(clipboard->text(), qsl("^pattern$"));
  }

  // A pattern is one line, and the editor has no way to show a second one, so a
  // multi-line paste has to be cut down to its first line rather than hiding the
  // rest of what was pasted (#7633)
  void test_pastingSeveralLinesIntoAPatternKeepsOnlyTheFirst() {
    SingleLineTextEdit edit;

    QClipboard *clipboard = QGuiApplication::clipboard();
    QVERIFY(clipboard);
    clipboard->setText(qsl("^first pattern$\n^second pattern$"));

    QTest::keyClick(&edit, Qt::Key_V, Qt::ControlModifier);

    QCOMPARE(edit.toPlainText(), qsl("^first pattern$"));
  }

  // A clipboard of nothing but line breaks has no first line to keep (#10337)
  void test_pastingOnlyLineBreaksIntoAPatternInsertsNothing() {
    SingleLineTextEdit edit;
    edit.setPlainText(qsl("^pattern$"));
    edit.moveCursor(QTextCursor::End);

    QClipboard *clipboard = QGuiApplication::clipboard();
    QVERIFY(clipboard);
    clipboard->setText(qsl("\r\n\n\r\n"));

    QTest::keyClick(&edit, Qt::Key_V, Qt::ControlModifier);

    QCOMPARE(edit.toPlainText(), qsl("^pattern$"));
  }

  // In the trigger editor the lines after the first go on into the following
  // empty patterns, past any that take no text or already hold one, adding rows
  // of the pasted-into pattern's type as they run out (#8175)
  void test_pastingSeveralLinesIntoATriggerFillsTheFollowingPatterns() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");

    auto *pTrigger = new TTrigger(nullptr, mpHost);
    pTrigger->setName(qsl("qaPasteLines"));
    pTrigger->setRegexCodeList({qsl("old 1"), qsl("3"), qsl("old 3")},
                               {REGEX_PERL, REGEX_LINE_SPACER, REGEX_SUBSTRING});
    QVERIFY(pTrigger->registerTrigger());
    pEditor->doCleanReset();
    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_triggers"));
    QVERIFY(pTree);
    QTreeWidgetItem *pItem = nullptr;
    QVERIFY2(QTest::qWaitFor([&]() {
      const auto found = pTree->findItems(
          qsl("qaPasteLines"),
          Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive,
          0);
      pItem = found.isEmpty() ? nullptr : found.first();
      return pItem != nullptr;
    }), "the editor never rebuilt its tree around the planted trigger");
    pEditor->slot_showTriggers();
    pTree->setCurrentItem(pItem);
    pEditor->slot_triggerSelected(pItem);
    // A trigger shows only the rows it uses; there is no empty row waiting below them
    QCOMPARE(pEditor->mVisiblePatternCount, 3);

    auto row = [pEditor](const int index) {
      return pEditor->mTriggerPatternEdit.at(index);
    };
    auto text = [&row](const int index) {
      return row(index)->singleLineTextEdit_pattern->toPlainText();
    };
    auto *pFirst = row(0)->singleLineTextEdit_pattern;
    pFirst->selectAll();
    QGuiApplication::clipboard()->setText(qsl("a\r\n  \nb\nc"));
    QTest::keyClick(pFirst, Qt::Key_V, Qt::ControlModifier);

    QCOMPARE(text(0), qsl("a"));
    QCOMPARE(row(1)->comboBox_patternType->currentIndex(), REGEX_LINE_SPACER);
    QCOMPARE(row(1)->spinBox_lineSpacer->value(), 3);
    QCOMPARE(text(2), qsl("old 3"));
    QCOMPARE(row(2)->comboBox_patternType->currentIndex(), REGEX_SUBSTRING);
    QCOMPARE(text(3), qsl("b"));
    QCOMPARE(row(3)->comboBox_patternType->currentIndex(), REGEX_PERL);
    QCOMPARE(text(4), qsl("c"));
    QCOMPARE(row(4)->comboBox_patternType->currentIndex(), REGEX_PERL);
    QCOMPARE(pEditor->mVisiblePatternCount, 5);

    // Lua code split over several patterns would no longer be the code pasted
    row(3)->comboBox_patternType->setCurrentIndex(REGEX_LUA_CODE);
    auto *pLua = row(3)->singleLineTextEdit_pattern;
    pLua->selectAll();
    QGuiApplication::clipboard()->setText(qsl("return true\nreturn false"));
    QTest::keyClick(pLua, Qt::Key_V, Qt::ControlModifier);
    QCOMPARE(text(3), qsl("return true"));
    QCOMPARE(text(4), qsl("c"));
    QCOMPARE(pEditor->mVisiblePatternCount, 5);
  }

  // An alias's empty command sends nothing, so a pattern that matches an empty
  // line, such as one acting on a line of only spaces, cannot call itself
  void test_aliasWithNoCommandMatchingAnEmptyLineSaves() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");

    auto *pAlias = new TAlias(qsl("qaBareEnter"), mpHost);
    pAlias->setRegexCode(qsl("^\\s*$"));
    QVERIFY(mpHost->getAliasUnit()->registerAlias(pAlias));
    pEditor->doCleanReset();
    pEditor->slot_showAliases();
    QTreeWidgetItem *pItem = nullptr;
    QVERIFY2(QTest::qWaitFor([&]() {
      const auto found = pEditor->treeWidget_aliases->findItems(
          qsl("qaBareEnter"),
          Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive,
          0);
      pItem = found.isEmpty() ? nullptr : found.first();
      return pItem != nullptr;
    }), "the editor never rebuilt its tree around the planted alias");
    pEditor->treeWidget_aliases->setCurrentItem(pItem);
    pEditor->slot_aliasSelected(pItem);

    QVERIFY2(pEditor->saveAlias(), "an alias that sends nothing was refused as an infinite loop");

    pEditor->mpAliasMainArea->lineEdit_alias_command->setText(qsl("  "));
    QVERIFY2(!pEditor->saveAlias(), "a command its own pattern matches was not caught as a loop");
    pEditor->mpAliasMainArea->lineEdit_alias_command->clear();
  }

  // A colour pattern row's buttons have to show the colours its pattern text
  // holds, not whatever the picker last chose for some other row
  void test_colorPatternButtonsFollowTheirOwnRow() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");

    auto *pTrigger = new TTrigger(nullptr, mpHost);
    pTrigger->setName(qsl("qaColourRows"));
    pTrigger->setRegexCodeList(
        {TTrigger::createColorPatternText(1, TTrigger::scmIgnored),
         TTrigger::createColorPatternText(4, TTrigger::scmIgnored)},
        {REGEX_COLOR_PATTERN, REGEX_COLOR_PATTERN});
    QVERIFY(pTrigger->registerTrigger());
    // As left by picking red for the first row
    pTrigger->mColorTriggerFgAnsi = 1;
    pTrigger->mColorTriggerFgColor = mpHost->getAnsiColor(1, false);
    pEditor->doCleanReset();
    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_triggers"));
    QVERIFY(pTree);
    QTreeWidgetItem *pItem = nullptr;
    QVERIFY2(QTest::qWaitFor([&]() {
      const auto found = pTree->findItems(
          qsl("qaColourRows"),
          Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive,
          0);
      pItem = found.isEmpty() ? nullptr : found.first();
      return pItem != nullptr;
    }), "the editor never rebuilt its tree around the planted trigger");
    pEditor->slot_showTriggers();
    pTree->setCurrentItem(pItem);
    pEditor->slot_triggerSelected(pItem);

    auto *pBlueRow = pEditor->mTriggerPatternEdit.at(1);
    const QString blueStyleSheet = dlgTriggerEditor::generateButtonStyleSheet(mpHost->getAnsiColor(4, false));
    QCOMPARE(pBlueRow->pushButton_fgColor->styleSheet(), blueStyleSheet);

    QTimer::singleShot(0, qApp, []() {
      if (auto *pPicker = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
        pPicker->reject();
      }
    });
    pBlueRow->pushButton_fgColor->click();

    QCOMPARE(pBlueRow->singleLineTextEdit_pattern->toPlainText(), TTrigger::createColorPatternText(4, TTrigger::scmIgnored));
    QCOMPARE(pBlueRow->pushButton_fgColor->text(), qsl("Foreground color [ANSI 4]"));
    QCOMPARE(pBlueRow->pushButton_fgColor->styleSheet(), blueStyleSheet);

    QTimer::singleShot(0, qApp, []() {
      if (auto *pPicker = QApplication::activeModalWidget()) {
        if (auto *pGreen = pPicker->findChild<QPushButton *>(qsl("pushButton_green"))) {
          pGreen->click();
        }
      }
    });
    pBlueRow->pushButton_bgColor->click();

    QCOMPARE(pBlueRow->singleLineTextEdit_pattern->toPlainText(), TTrigger::createColorPatternText(4, 2));
    QCOMPARE(pBlueRow->pushButton_bgColor->text(), qsl("Background color [ANSI 2]"));
    QCOMPARE(pBlueRow->pushButton_bgColor->styleSheet(), dlgTriggerEditor::generateButtonStyleSheet(mpHost->getAnsiColor(2, true)));
    QCOMPARE(pBlueRow->pushButton_fgColor->styleSheet(), blueStyleSheet);
  }

  // The deselect on focus-out exists so a pattern line does not keep showing a
  // stale selection once another line is being edited, so it has to survive
  // only the reasons that give focus straight back
  void test_patternEditorDeselectsOnlyWhenFocusMovesOn() {
    SingleLineTextEdit edit;
    edit.setPlainText(qsl("^pattern$"));
    edit.selectAll();

    QFocusEvent popupFocusOut(QEvent::FocusOut, Qt::PopupFocusReason);
    QApplication::sendEvent(&edit, &popupFocusOut);
    QVERIFY2(edit.textCursor().hasSelection(), "a popup taking focus dropped the selection");

    QFocusEvent windowFocusOut(QEvent::FocusOut, Qt::ActiveWindowFocusReason);
    QApplication::sendEvent(&edit, &windowFocusOut);
    QVERIFY2(edit.textCursor().hasSelection(), "switching windows dropped the selection");

    QFocusEvent tabFocusOut(QEvent::FocusOut, Qt::TabFocusReason);
    QApplication::sendEvent(&edit, &tabFocusOut);
    QVERIFY2(!edit.textCursor().hasSelection(), "focus moving to another widget kept the selection");
  }
  // enableTrigger()/disableTrigger() from Lua used to leave the editor's tree
  // icon stale until something else rebuilt the tree. The repaint is deferred
  // to the next event-loop turn so a script toggling many triggers per line
  // pays one tree walk, not one per call - hence the QTRY_ waits.
  void test_luaToggleRepaintsTheTreeItem() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("permGroup(\"qaToggleFolder\", \"trigger\")\n"
            "permRegexTrigger(\"qaToggleLeaf\", \"qaToggleFolder\", "
            "{\"^qa toggle$\"}, \"\")")));
    pEditor->doCleanReset();
    QTreeWidgetItem *pLeaf = nullptr;
    // The tree is a private Ui member; its objectName is what the .ui gives it
    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_triggers"));
    QVERIFY(pTree);
    QVERIFY2(QTest::qWaitFor([&]() {
      const auto found = pTree->findItems(
          qsl("qaToggleLeaf"),
          Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive,
          0);
      pLeaf = found.isEmpty() ? nullptr : found.first();
      return pLeaf != nullptr;
    }), "the editor never rebuilt its tree around the planted trigger");
    QTreeWidgetItem *pFolder = pLeaf->parent();
    QVERIFY(pFolder);
    // The accessible description is written alongside the icon from the same
    // computed state, so it stands in for the icon here
    auto description = [](QTreeWidgetItem *pItem) {
      return pItem->data(0, Qt::AccessibleDescriptionRole).toString();
    };
    const QString active = dlgTriggerEditor::tr("activated");
    const QString inactive = dlgTriggerEditor::tr("deactivated");
    const QString activeFolder = dlgTriggerEditor::tr("activated folder");
    const QString inactiveFolder = dlgTriggerEditor::tr("deactivated folder");
    const QString inactiveParent = dlgTriggerEditor::tr("%1 in a deactivated group").arg(active);
    QCOMPARE(description(pLeaf), active);

    QVERIFY(pLua->compileAndExecuteScript(qsl("disableTrigger(\"qaToggleLeaf\")")));
    QTRY_COMPARE(description(pLeaf), inactive);

    QVERIFY(pLua->compileAndExecuteScript(qsl("enableTrigger(\"qaToggleLeaf\")")));
    QTRY_COMPARE(description(pLeaf), active);

    // A folder's state greys out everything under it
    QVERIFY(pLua->compileAndExecuteScript(qsl("disableTrigger(\"qaToggleFolder\")")));
    QTRY_COMPARE(description(pFolder), inactiveFolder);
    QCOMPARE(description(pLeaf), inactiveParent);

    // Toggled off and back on within one turn: the tree ends where it started
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("enableTrigger(\"qaToggleFolder\")\n"
            "disableTrigger(\"qaToggleLeaf\")\n"
            "enableTrigger(\"qaToggleLeaf\")")));
    QTRY_COMPARE(description(pFolder), activeFolder);
    QCOMPARE(description(pLeaf), active);
  }

  // refreshAliasIcon()/refreshTimerIcon()/refreshScriptIcon()/refreshKeyIcon()
  // were coalesced the same way as refreshTriggerIcon() above. The alias case
  // is the one worth guarding specifically: a fresh alias stays TAlias::mIsNew
  // until explicitly saved in the editor, and an earlier version of this fix
  // painted that "unsaved" disk icon over the active/inactive one on every
  // Lua-triggered repaint instead of the checkbox this asserts on.
  void test_luaToggleRepaintsAliasTimerScriptKeyIcons() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("permAlias(\"qaToggleAlias\", \"\", \"^qa toggle alias$\", \"\")\n"
            "permTimer(\"qaToggleTimer\", \"\", 3600, \"\")\n"
            "permScript(\"qaToggleScript\", \"\", \"-- deliberately does nothing\")\n"
            "permKey(\"qaToggleKey\", \"\", mudlet.key.F7, \"\")\n"
            // permScript()/permTimer() create their item disabled (unlike
            // permAlias()/permKey()) - enable explicitly for a common baseline.
            "enableTimer(\"qaToggleTimer\")\n"
            "enableScript(\"qaToggleScript\")")));
    pEditor->doCleanReset();

    auto description = [](QTreeWidgetItem *pItem) {
      return pItem->data(0, Qt::AccessibleDescriptionRole).toString();
    };
    const QString active = dlgTriggerEditor::tr("activated");
    const QString inactive = dlgTriggerEditor::tr("deactivated");

    struct Target {
      const char *treeName;
      const char *itemName;
      const char *enableFn;
      const char *disableFn;
      int dlgTriggerEditor::*flushCount;
      int dlgTriggerEditor::*paintCount;
    };
    const Target targets[] = {
        {"treeWidget_aliases", "qaToggleAlias", "enableAlias", "disableAlias",
         &dlgTriggerEditor::mAliasIconFlushCount, &dlgTriggerEditor::mAliasIconPaintCount},
        {"treeWidget_timers", "qaToggleTimer", "enableTimer", "disableTimer",
         &dlgTriggerEditor::mTimerIconFlushCount, &dlgTriggerEditor::mTimerIconPaintCount},
        {"treeWidget_scripts", "qaToggleScript", "enableScript", "disableScript",
         &dlgTriggerEditor::mScriptIconFlushCount, &dlgTriggerEditor::mScriptIconPaintCount},
        {"treeWidget_keys", "qaToggleKey", "enableKey", "disableKey",
         &dlgTriggerEditor::mKeyIconFlushCount, &dlgTriggerEditor::mKeyIconPaintCount},
    };

    for (const auto &target : targets) {
      auto *pTree = pEditor->findChild<QTreeWidget *>(QString::fromLatin1(target.treeName));
      QVERIFY(pTree);
      QTreeWidgetItem *pItem = nullptr;
      QVERIFY2(QTest::qWaitFor([&]() {
        const auto found = pTree->findItems(
            QString::fromLatin1(target.itemName),
            Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive,
            0);
        pItem = found.isEmpty() ? nullptr : found.first();
        return pItem != nullptr;
      }), qPrintable(qsl("the editor never rebuilt its tree around %1").arg(target.itemName)));
      QCOMPARE(description(pItem), active);

      // flushCount/paintCount prove the queue and the cacheKey() dedup guard
      // actually ran, not just that the description ends up correct either
      // way. Waiting on flushCount itself (rather than on description) is
      // what forces the wait for the deferred flush in the off-then-on case
      // below, where the description never changes value across it.
      int flushBefore = pEditor->*target.flushCount;
      int paintBefore = pEditor->*target.paintCount;
      QVERIFY(pLua->compileAndExecuteScript(
          qsl("%1(\"%2\")").arg(target.disableFn, target.itemName)));
      QTRY_COMPARE(pEditor->*target.flushCount, flushBefore + 1);
      QCOMPARE(description(pItem), inactive);
      QCOMPARE(pEditor->*target.paintCount, paintBefore + 1);

      flushBefore = pEditor->*target.flushCount;
      paintBefore = pEditor->*target.paintCount;
      QVERIFY(pLua->compileAndExecuteScript(
          qsl("%1(\"%2\")").arg(target.enableFn, target.itemName)));
      QTRY_COMPARE(pEditor->*target.flushCount, flushBefore + 1);
      QCOMPARE(description(pItem), active);
      QCOMPARE(pEditor->*target.paintCount, paintBefore + 1);

      // Toggled off and back on within one turn: coalescing must still land
      // on the correct final state, not the state before the flush ran - in
      // exactly one flush, and with paintCount unchanged since the final
      // icon matches the one already shown (the cacheKey() guard earns its
      // keep here, not just the final description).
      flushBefore = pEditor->*target.flushCount;
      paintBefore = pEditor->*target.paintCount;
      QVERIFY(pLua->compileAndExecuteScript(
          qsl("%1(\"%3\")\n%2(\"%3\")").arg(target.disableFn, target.enableFn, target.itemName)));
      QTRY_COMPARE(pEditor->*target.flushCount, flushBefore + 1);
      QCOMPARE(description(pItem), active);
      QCOMPARE(pEditor->*target.paintCount, paintBefore);
    }

    // Two different aliases toggled together must still collapse into one
    // flush - the queue is drained in a single tree walk per turn regardless
    // of how many distinct IDs were pending, not one walk per queued ID.
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("permAlias(\"qaToggleAlias2\", \"\", \"^qa toggle alias 2$\", \"\")")));
    pEditor->doCleanReset();
    auto *pAliasTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_aliases"));
    QVERIFY(pAliasTree);
    // doCleanReset() defers the actual tree rebuild, so a stale-but-still-
    // present old item can be found on an early poll and then get deleted
    // when the deferred rebuild finally runs mid-wait - fetch both pointers
    // from the same successful poll rather than one qWaitFor per name, so
    // neither can be invalidated between finding it and using it.
    QTreeWidgetItem *pAlias1 = nullptr;
    QTreeWidgetItem *pAlias2 = nullptr;
    QVERIFY2(QTest::qWaitFor([&]() {
      const auto found1 = pAliasTree->findItems(qsl("qaToggleAlias"), Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive, 0);
      const auto found2 = pAliasTree->findItems(qsl("qaToggleAlias2"), Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive, 0);
      pAlias1 = found1.isEmpty() ? nullptr : found1.first();
      pAlias2 = found2.isEmpty() ? nullptr : found2.first();
      return pAlias1 && pAlias2;
    }), "the editor never rebuilt its tree around both aliases");
    QCOMPARE(description(pAlias1), active);
    QCOMPARE(description(pAlias2), active);

    const int flushBefore = pEditor->mAliasIconFlushCount;
    const int paintBefore = pEditor->mAliasIconPaintCount;
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("disableAlias(\"qaToggleAlias\")\ndisableAlias(\"qaToggleAlias2\")")));
    QTRY_COMPARE(pEditor->mAliasIconFlushCount, flushBefore + 1);
    QCOMPARE(description(pAlias1), inactive);
    QCOMPARE(description(pAlias2), inactive);
    QCOMPARE(pEditor->mAliasIconPaintCount, paintBefore + 2);
  }

  // computeScriptIcon() was the only one of the five compute*Icon() helpers
  // that never consulted ancestorsActive() - so a script under a Lua-disabled
  // group kept its active icon/description instead of greying out like the
  // same case already does for triggers, aliases, timers and keys.
  void test_luaToggleGreysScriptUnderADeactivatedGroup() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("permGroup(\"qaScriptGroup\", \"script\")\n"
            "permScript(\"qaScriptGroupChild\", \"qaScriptGroup\", \"-- deliberately does nothing\")\n"
            "enableScript(\"qaScriptGroup\")\n"
            "enableScript(\"qaScriptGroupChild\")")));
    pEditor->doCleanReset();

    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_scripts"));
    QVERIFY(pTree);
    QTreeWidgetItem *pLeaf = nullptr;
    QVERIFY2(QTest::qWaitFor([&]() {
      const auto found = pTree->findItems(
          qsl("qaScriptGroupChild"),
          Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive,
          0);
      pLeaf = found.isEmpty() ? nullptr : found.first();
      return pLeaf != nullptr;
    }), "the editor never rebuilt its tree around the planted script");

    auto description = [](QTreeWidgetItem *pItem) {
      return pItem->data(0, Qt::AccessibleDescriptionRole).toString();
    };
    const QString active = dlgTriggerEditor::tr("activated");
    const QString inactiveParent = dlgTriggerEditor::tr("%1 in a deactivated group").arg(active);
    QCOMPARE(description(pLeaf), active);

    QVERIFY(pLua->compileAndExecuteScript(qsl("disableScript(\"qaScriptGroup\")")));
    QTRY_COMPARE(description(pLeaf), inactiveParent);
  }

  // A repaint queued while the editor was visible used to be dropped for
  // good if the editor was hidden before the deferred flush ran: the flush
  // checked isVisible() to decide whether to do the walk, but cleared the
  // pending IDs regardless of that check, so nothing repainted them even
  // once the editor became visible again. showEvent() now flushes anything
  // still queued when the editor is reshown.
  void test_luaToggleQueuedWhileHiddenIsNotDroppedOnReshow() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("permAlias(\"qaHiddenRaceAlias\", \"\", \"^qa hidden race$\", \"\")")));
    pEditor->doCleanReset();

    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_aliases"));
    QVERIFY(pTree);
    QTreeWidgetItem *pItem = nullptr;
    QVERIFY2(QTest::qWaitFor([&]() {
      const auto found = pTree->findItems(
          qsl("qaHiddenRaceAlias"),
          Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive,
          0);
      pItem = found.isEmpty() ? nullptr : found.first();
      return pItem != nullptr;
    }), "the editor never rebuilt its tree around the planted alias");

    auto description = [](QTreeWidgetItem *pItem) {
      return pItem->data(0, Qt::AccessibleDescriptionRole).toString();
    };
    const QString active = dlgTriggerEditor::tr("activated");
    const QString inactive = dlgTriggerEditor::tr("deactivated");
    QCOMPARE(description(pItem), active);

    // Toggle while visible (queues the repaint and arms the deferred flush),
    // then hide before that flush's 0ms timer fires.
    QVERIFY(pLua->compileAndExecuteScript(qsl("disableAlias(\"qaHiddenRaceAlias\")")));
    pEditor->hide();
    QTest::qWait(50ms);
    QVERIFY(!pEditor->isVisible());
    // Still queued, not yet repainted, and not dropped.
    QVERIFY(pEditor->mPendingAliasIconRefresh.contains(pItem->data(0, Qt::UserRole).toInt()));

    pEditor->show();
    QTRY_COMPARE(description(pItem), inactive);
  }

  // The editor is hidden, never deleted, when closed, so an item toggled from
  // Lua while it is closed must show its new state once it is reopened.
  void test_luaToggleWhileEditorClosedShowsOnReopen() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("permGroup(\"qaClosedFolder\", \"trigger\")\n"
            "permRegexTrigger(\"qaClosedLeaf\", \"qaClosedFolder\", {\"^qa closed leaf$\"}, \"\")\n"
            "permRegexTrigger(\"qaClosedDoomed\", \"qaClosedFolder\", {\"^qa closed doomed$\"}, \"\")\n"
            "permRegexTrigger(\"qaClosedTrigger\", \"\", {\"^qa closed trigger$\"}, \"\")\n"
            "permAlias(\"qaClosedAlias\", \"\", \"^qa closed alias$\", \"\")\n"
            "permTimer(\"qaClosedTimer\", \"\", 3600, \"\")\n"
            "permGroup(\"qaClosedTimerFolder\", \"timer\")\n"
            "permTimer(\"qaClosedNestedTimer\", \"qaClosedTimerFolder\", 3600, \"\")\n"
            "permScript(\"qaClosedScript\", \"\", \"-- deliberately does nothing\")\n"
            "permKey(\"qaClosedKey\", \"\", mudlet.key.F8, \"\")\n"
            "enableTimer(\"qaClosedTimer\")\n"
            "enableTimer(\"qaClosedTimerFolder\")\n"
            "enableTimer(\"qaClosedNestedTimer\")\n"
            "enableScript(\"qaClosedScript\")")));
    pEditor->doCleanReset();

    struct Target {
      const char *treeName;
      const char *itemName;
      const char *enableFn;
      const char *disableFn;
      QTreeWidgetItem *pItem = nullptr;
    };
    Target targets[] = {
        {"treeWidget_triggers", "qaClosedTrigger", "enableTrigger", "disableTrigger"},
        {"treeWidget_aliases", "qaClosedAlias", "enableAlias", "disableAlias"},
        {"treeWidget_timers", "qaClosedTimer", "enableTimer", "disableTimer"},
        {"treeWidget_scripts", "qaClosedScript", "enableScript", "disableScript"},
        {"treeWidget_keys", "qaClosedKey", "enableKey", "disableKey"},
    };
    Target leaf{"treeWidget_triggers", "qaClosedLeaf", "enableTrigger", "disableTrigger"};
    Target nestedTimer{"treeWidget_timers", "qaClosedNestedTimer", "enableTimer", "disableTimer"};
    auto findItem = [pEditor](const char *treeName, const char *itemName) -> QTreeWidgetItem * {
      auto *pTree = pEditor->findChild<QTreeWidget *>(QString::fromLatin1(treeName));
      if (!pTree) {
        return nullptr;
      }
      const auto found = pTree->findItems(QString::fromLatin1(itemName), Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive, 0);
      return found.isEmpty() ? nullptr : found.first();
    };
    // doCleanReset() rebuilds later, so take every pointer from one poll
    auto findAll = [&]() {
      bool all = true;
      for (auto *pTarget : {&targets[0], &targets[1], &targets[2], &targets[3], &targets[4], &leaf, &nestedTimer}) {
        pTarget->pItem = findItem(pTarget->treeName, pTarget->itemName);
        all = all && pTarget->pItem;
      }
      return all;
    };
    QVERIFY2(QTest::qWaitFor(findAll), "the editor never rebuilt its trees around the planted items");

    auto description = [](QTreeWidgetItem *pItem) {
      return pItem->data(0, Qt::AccessibleDescriptionRole).toString();
    };
    const QString active = dlgTriggerEditor::tr("activated");
    const QString inactive = dlgTriggerEditor::tr("deactivated");
    const QString inactiveParent = dlgTriggerEditor::tr("%1 in a deactivated group").arg(active);
    // Names every row that is wrong rather than stopping at the first, and
    // compares the row itself first: a rebuild would both repaint the row and
    // free the pointer taken before the editor was closed.
    auto staleRow = [&](const Target &target, const QString &expected, QStringList &stale) {
      if (findItem(target.treeName, target.itemName) != target.pItem) {
        stale << qsl("%1 (row rebuilt)").arg(QString::fromLatin1(target.itemName));
      } else if (description(target.pItem) != expected) {
        stale << QString::fromLatin1(target.itemName);
      }
    };
    auto staleRows = [&](const QString &expected, const QString &expectedLeaf) {
      QStringList stale;
      for (const auto &target : targets) {
        staleRow(target, expected, stale);
      }
      staleRow(leaf, expectedLeaf, stale);
      return stale;
    };
    QCOMPARE(staleRows(active, active), QStringList());
    QCOMPARE(description(nestedTimer.pItem), active);

    auto runWhileClosed = [&](const QString &script) {
      pEditor->hide();
      QCoreApplication::processEvents();
      QVERIFY(!pEditor->isVisible());
      QVERIFY(pLua->compileAndExecuteScript(script));
      QTest::qWait(50ms);
    };
    auto toggleAllScript = [&](bool enable) {
      QString script;
      for (const auto &target : targets) {
        script += qsl("%1(\"%2\")\n").arg(QString::fromLatin1(enable ? target.enableFn : target.disableFn), QString::fromLatin1(target.itemName));
      }
      return script + (enable ? qsl("enableTrigger(\"qaClosedFolder\")") : qsl("disableTrigger(\"qaClosedFolder\")"));
    };

    runWhileClosed(toggleAllScript(false));
    if (QTest::currentTestFailed()) {
      return;
    }
    pEditor->show();
    QTRY_COMPARE(staleRows(inactive, inactiveParent), QStringList());

    // The accessible description is set on every paint but the icon only when
    // it changes, so check the icon the reopen painted matches a fresh build.
    QHash<QString, qint64> repaintedIcons;
    for (const auto &target : targets) {
      repaintedIcons.insert(QString::fromLatin1(target.itemName), target.pItem->icon(0).cacheKey());
    }
    pEditor->doCleanReset();
    QTRY_VERIFY(!pEditor->mCleanResetQueued);
    QVERIFY2(QTest::qWaitFor(findAll), "the editor never rebuilt its trees after the reset");
    for (const auto &target : targets) {
      QCOMPARE(repaintedIcons.value(QString::fromLatin1(target.itemName)), target.pItem->icon(0).cacheKey());
    }

    // Reopen the way the main window's toolbar does.
    runWhileClosed(toggleAllScript(true));
    if (QTest::currentTestFailed()) {
      return;
    }
    mudlet::self()->slot_showTriggerDialog();
    QTRY_COMPARE(staleRows(active, active), QStringList());

    // Temporary items have no tree item, so toggling them while the editor
    // is closed must not pile their IDs up for the reopen.
    auto nothingQueued = [pEditor]() {
      return pEditor->mPendingTriggerIconRefresh.isEmpty() && pEditor->mPendingAliasIconRefresh.isEmpty()
             && pEditor->mPendingTimerIconRefresh.isEmpty() && pEditor->mPendingScriptIconRefresh.isEmpty()
             && pEditor->mPendingKeyIconRefresh.isEmpty();
    };
    QVERIFY(nothingQueued());
    runWhileClosed(
        qsl("local trigger = tempTrigger(\"qa closed temp\", \"\")\n"
            "local alias = tempAlias(\"^qa closed temp$\", \"\")\n"
            "local timer = tempTimer(3600, \"\")\n"
            "local key = tempKey(mudlet.key.F9, \"\")\n"
            "for i = 1, 3 do\n"
            "  assert(disableTrigger(tostring(trigger)) and enableTrigger(tostring(trigger)))\n"
            "  assert(disableAlias(tostring(alias)) and enableAlias(tostring(alias)))\n"
            "  assert(disableTimer(tostring(timer)) and enableTimer(tostring(timer)))\n"
            "  assert(disableKey(tostring(key)) and enableKey(tostring(key)))\n"
            "end\n"
            "killTrigger(trigger)\n"
            "killAlias(alias)\n"
            "killTimer(timer)\n"
            "killKey(key)"));
    QVERIFY(nothingQueued());

    // A tree rebuild paints every item from its current state, so it must
    // leave nothing queued for the reopen to repaint again.
    QVERIFY(pLua->compileAndExecuteScript(qsl("disableAlias(\"qaClosedAlias\")")));
    QVERIFY(!nothingQueued());
    pEditor->doCleanReset();
    QTRY_VERIFY(nothingQueued());
    pEditor->show();
    QVERIFY2(QTest::qWaitFor(findAll), "the editor never rebuilt its trees after the reset");
    QCOMPARE(description(targets[1].pItem), inactive);

    // A script that both adds an item and toggles one while the editor is
    // closed leaves the trees stale, so the reopen rebuilds them first.
    runWhileClosed(
        qsl("permAlias(\"qaClosedAddedAlias\", \"\", \"^qa closed added$\", \"\")\n"
            "enableAlias(\"qaClosedAlias\")\n"
            "disableTrigger(\"qaClosedTrigger\")"));
    if (QTest::currentTestFailed()) {
      return;
    }
    mudlet::self()->slot_showTriggerDialog();
    QVERIFY2(QTest::qWaitFor([&]() { return findAll() && findItem("treeWidget_aliases", "qaClosedAddedAlias"); }),
             "the reopened editor does not show the alias added while it was closed");
    QCOMPARE(description(targets[0].pItem), inactive);
    QCOMPARE(description(targets[1].pItem), active);
    QVERIFY(nothingQueued());

    // The trees leave out only top-level temporary items, so ones nested in a
    // permanent folder, as a package's XML can mark them, must still repaint.
    TTrigger *pNestedTrigger = mpHost->getTriggerUnit()->getTrigger(leaf.pItem->data(0, Qt::UserRole).toInt());
    TTimer *pNestedTimer = mpHost->getTimerUnit()->getTimer(nestedTimer.pItem->data(0, Qt::UserRole).toInt());
    QTreeWidgetItem *pDoomedItem = findItem("treeWidget_triggers", "qaClosedDoomed");
    QVERIFY(pDoomedItem);
    TTrigger *pDoomed = mpHost->getTriggerUnit()->getTrigger(pDoomedItem->data(0, Qt::UserRole).toInt());
    QVERIFY(pNestedTrigger && pNestedTrigger->getParent());
    QVERIFY(pNestedTimer && pNestedTimer->getParent());
    QVERIFY(pDoomed && pDoomed->getParent());
    pNestedTrigger->setTemporary(true);
    pNestedTimer->setTemporary(true);
    pDoomed->setTemporary(true);
    auto restorePermanent = qScopeGuard([pNestedTrigger, pNestedTimer]() {
      pNestedTrigger->setTemporary(false);
      pNestedTimer->setTemporary(false);
    });
    auto staleNested = [&](const QString &expected) {
      QStringList stale;
      staleRow(leaf, expected, stale);
      staleRow(nestedTimer, expected, stale);
      return stale;
    };
    // The doomed trigger is queued and then freed while closed, leaving its
    // row behind for the reopen's walk to skip.
    runWhileClosed(
        qsl("assert(disableTrigger(\"qaClosedLeaf\"))\n"
            "assert(disableTimer(\"qaClosedNestedTimer\"))\n"
            "assert(disableTrigger(\"qaClosedDoomed\"))\n"
            "assert(killTrigger(\"qaClosedDoomed\"))"));
    if (QTest::currentTestFailed()) {
      return;
    }
    mpHost->getTriggerUnit()->doCleanup();
    QVERIFY(!mpHost->getTriggerUnit()->getTrigger(pDoomedItem->data(0, Qt::UserRole).toInt()));
    pEditor->show();
    QTRY_COMPARE(staleNested(inactive), QStringList());
    QVERIFY(nothingQueued());

    runWhileClosed(
        qsl("assert(enableTrigger(\"qaClosedLeaf\"))\n"
            "assert(enableTimer(\"qaClosedNestedTimer\"))"));
    if (QTest::currentTestFailed()) {
      return;
    }
    pEditor->show();
    QTRY_COMPARE(staleNested(active), QStringList());

    QVERIFY(pLua->compileAndExecuteScript(
        qsl("disableTimer(\"qaClosedTimer\")\ndisableTimer(\"qaClosedTimerFolder\")\ndisableKey(\"qaClosedKey\")")));
  }

  // paintAliasItem()/paintTimerItem()/paintScriptItem()/paintKeyItem() (and
  // paintTriggerItem() from #10605) used to recompute touchNotification for
  // every item they painted, including descendants only swept in because an
  // ancestor folder toggled - so toggling a folder could wipe the shared
  // notification banner via a descendant that happened to be selected, even
  // though nothing about that descendant's own error/active state changed.
  // touchNotification must instead be decided once, by the actually-toggled
  // item's own selection state, and carried down to its descendants.
  void test_luaToggleOfFolderDoesNotClearNotificationOfUnrelatedSelectedDescendant() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("permGroup(\"qaNotifyFolder\", \"script\")\n"
            "permScript(\"qaNotifyLeaf\", \"qaNotifyFolder\", \"-- deliberately does nothing\")\n"
            "enableScript(\"qaNotifyFolder\")\n"
            "enableScript(\"qaNotifyLeaf\")")));
    pEditor->doCleanReset();

    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_scripts"));
    QVERIFY(pTree);
    QTreeWidgetItem *pLeaf = nullptr;
    QVERIFY2(QTest::qWaitFor([&]() {
      const auto found = pTree->findItems(
          qsl("qaNotifyLeaf"),
          Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive,
          0);
      pLeaf = found.isEmpty() ? nullptr : found.first();
      return pLeaf != nullptr;
    }), "the editor never rebuilt its tree around the planted script");

    // doCleanReset()'s deferred runScheduledCleanReset() always ends on
    // slot_showTriggers(), so the view has to be switched back to Scripts
    // again now that the reset has settled, before selecting the leaf makes
    // it the item that view has open.
    pEditor->slot_showScripts();
    pEditor->slot_scriptsSelected(pLeaf);
    QCOMPARE(pEditor->mCurrentView, EditorViewType::cmScriptView);
    QCOMPARE(pEditor->mpCurrentScriptItem, pLeaf);

    // Put an unrelated banner up, as if some other diagnostic were showing.
    pEditor->showError(qsl("an unrelated diagnostic"));
    QVERIFY(pEditor->mpSystemMessageArea->isVisible());

    const int flushBefore = pEditor->mScriptIconFlushCount;
    // Toggle the *folder*, not the selected leaf.
    QVERIFY(pLua->compileAndExecuteScript(qsl("disableScript(\"qaNotifyFolder\")")));
    QTRY_COMPARE(pEditor->mScriptIconFlushCount, flushBefore + 1);
    QVERIFY(pEditor->mpSystemMessageArea->isVisible());
  }

  // Lua's error and debug output, and the map's errors, go to the editor's
  // error console in the colours each sender picked
  void test_errorAndDebugLinesReachTheErrorConsole() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    pEditor->mpErrorConsole->hide();
    mpHost->markErrorsRead();

    QVERIFY(pLua->compileAndExecuteScript(
        qsl("debugc(\"qaDebugProbe\")\n"
            "showHandlerError(\"qaEventProbe\", \"qaHandlerProbe\")")));
    // On its own and split, as printError() heads its line with the whole
    // chunk's source
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("printError(\"qaPrint\" .. \"ErrorProbe\")")));
    QVERIFY(!pLua->compileAndExecuteScript(qsl("error(\"qaLogErrorProbe\")")));
    mpHost->mpMap->logError(qsl("qaMapProbe"));
    // Every one but the debug line
    QCOMPARE(mpHost->unreadErrorCount(), 4);
    pEditor->mpErrorConsole->show();

    const TBuffer &buffer = pEditor->mpErrorConsole->model().buffer;
    auto colourOf = [&buffer](const QString &probe) {
      for (int line = 0; line < buffer.lineBuffer.size(); ++line) {
        if (const int column = buffer.lineBuffer.at(line).indexOf(probe); column >= 0) {
          return buffer.buffer.at(line).at(column).foreground();
        }
      }
      return QColor();
    };
    QCOMPARE(colourOf(qsl("qaDebugProbe")), QColor(Qt::green));
    QCOMPARE(colourOf(qsl("qaPrintErrorProbe")), QColor(235, 235, 235));
    QCOMPARE(colourOf(qsl("qaEventProbe")), QColor(185, 185, 185));
    QCOMPARE(colourOf(qsl("qaHandlerProbe")), QColor(235, 235, 235));
    QCOMPARE(colourOf(qsl("qaLogErrorProbe")), QColor(235, 235, 235));
    QCOMPARE(colourOf(qsl("qaMapProbe")), QColor(255, 128, 0));
  }

  // The console is black in both themes, so every ink must clear the text contrast minimum on it
  void test_errorConsoleInksReadOnTheConsole() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    QVERIFY(!mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("error(\"qaInkProbe\")")));
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("debugc(\"qaDebugInkProbe\")")));

    const TBuffer &buffer = pEditor->mpErrorConsole->model().buffer;
    int checked = 0;
    for (int line = 0; line < buffer.lineBuffer.size(); ++line) {
      const QString &text = buffer.lineBuffer.at(line);
      const bool probeLine = text.contains(qsl("qaInkProbe")) || text.contains(qsl("qaDebugInkProbe"));
      const bool labelLine = text.startsWith(qsl("[ERROR:]")) || text.startsWith(qsl("[DEBUG:]"));
      if (!probeLine && !labelLine) {
        continue;
      }
      for (int column = 0; column < text.size(); ++column) {
        if (text.at(column).isSpace()) {
          continue;
        }
        const TChar &character = buffer.buffer.at(line).at(column);
        const qreal ratio = uiDesign::contrastRatio(character.foreground(), character.background());
        QVERIFY2(ratio >= uiDesign::scmTextMinimumRatio,
                 qPrintable(qsl("\"%1\" at column %2 reads at %3:1").arg(text).arg(column).arg(ratio)));
        ++checked;
      }
    }
    QVERIFY(checked > 0);
  }

  // The function an item's script is compiled into is called after its id, which the player never sees
  void test_errorConsoleNamesTheItemThatFailed() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("qaNamedAliasId = permAlias(\"qaNamedFailure\", \"\", \"^qaNamedFailure$\", [[qaNoSuchFunction()]])")));
    QVERIFY(pLua->compileAndExecuteScript(qsl("expandAlias(\"qaNamedFailure\", false)")));

    const TBuffer &buffer = pEditor->mpErrorConsole->model().buffer;
    int named = -1;
    for (int line = 0; line < buffer.lineBuffer.size(); ++line) {
      if (buffer.lineBuffer.at(line).contains(qsl("alias \"qaNamedFailure\""))) {
        named = line;
      }
    }
    QVERIFY2(named >= 0, "the error console does not name the alias");
    static const QRegularExpression withId(qsl("^\\[ERROR:\\] alias \"qaNamedFailure\" \\(ID \\d+\\)$"));
    QVERIFY2(withId.match(buffer.lineBuffer.at(named)).hasMatch(), qPrintable(buffer.lineBuffer.at(named)));
    // The message may wrap, at whatever width the console has been given
    QString message;
    for (int line = named + 1; line < buffer.lineBuffer.size() && !buffer.lineBuffer.at(line).startsWith(qsl("[ERROR:]")); ++line) {
      message += buffer.lineBuffer.at(line);
    }
    QVERIFY2(message.contains(qsl("qaNoSuchFunction")), qPrintable(message));
    QVERIFY(pLua->compileAndExecuteScript(qsl("killAlias(qaNamedAliasId)")));
  }

  // By default nothing on the main screen says a script failed, so the way to the console has to
  void test_unreadErrorsAreCountedUntilTheConsoleIsShown() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    pEditor->mpErrorConsole->hide();
    mpHost->markErrorsRead();
    const QString showErrors = mudlet::self()->dactionShowErrors->text();
    QVERIFY(!showErrors.contains(QLatin1Char('(')));

    auto *pSidebar = pEditor->findChild<QListWidget *>(qsl("editorSidebar"));
    QVERIFY(pSidebar);
    QListWidgetItem *pErrorsRow = nullptr;
    for (int row = 0; row < pSidebar->count(); ++row) {
      if (pSidebar->item(row)->text() == qsl("Errors")) {
        pErrorsRow = pSidebar->item(row);
      }
    }
    QVERIFY(pErrorsRow);
    const QRect rowRect = pSidebar->visualItemRect(pErrorsRow);
    const QImage unbadged = pSidebar->viewport()->grab(rowRect).toImage();

    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    QVERIFY(!pLua->compileAndExecuteScript(qsl("error(\"qaUnreadProbe\")")));
    QVERIFY(!pLua->compileAndExecuteScript(qsl("error(\"qaUnreadProbe\")")));
    QCOMPARE(mpHost->unreadErrorCount(), 2);
    QCOMPARE(pErrorsRow->data(uiDesign::scmRole_sidebarBadgeCount).toInt(), 2);
    QVERIFY2(pErrorsRow->data(Qt::AccessibleTextRole).toString().contains(QLatin1Char('2')), qPrintable(pErrorsRow->data(Qt::AccessibleTextRole).toString()));
    QCOMPARE(mudlet::self()->dactionShowErrors->text(), qsl("%1 (2 new)").arg(showErrors));
    QVERIFY2(pSidebar->viewport()->grab(rowRect).toImage() != unbadged, "the Errors row looks the same with errors waiting");

    mudlet::self()->dactionShowErrors->trigger();
    QTRY_COMPARE(mpHost->unreadErrorCount(), 0);
    QCOMPARE(pErrorsRow->data(uiDesign::scmRole_sidebarBadgeCount).toInt(), 0);
    QCOMPARE(mudlet::self()->dactionShowErrors->text(), showErrors);

    // Read as it arrives while the console is on screen
    // Set directly: the offscreen platform does not always pass activateWindow() on
    const auto activate = [](QWidget *pWindow) {
      QT_WARNING_PUSH
      QT_WARNING_DISABLE_DEPRECATED
      QApplication::setActiveWindow(pWindow);
      QT_WARNING_POP
    };
    activate(pEditor);
    QTRY_VERIFY(pEditor->isActiveWindow());
    QVERIFY(!pLua->compileAndExecuteScript(qsl("error(\"qaSeenProbe\")")));
    QCOMPARE(mpHost->unreadErrorCount(), 0);

    // But not while the editor is behind the main window, until it comes back to the front
    activate(mudlet::self());
    QTRY_VERIFY(mudlet::self()->isActiveWindow());
    QVERIFY(pEditor->mpErrorConsole->isVisible());
    QVERIFY(!pLua->compileAndExecuteScript(qsl("error(\"qaBehindProbe\")")));
    QCOMPARE(mpHost->unreadErrorCount(), 1);
    QCOMPARE(pErrorsRow->data(uiDesign::scmRole_sidebarBadgeCount).toInt(), 1);
    activate(pEditor);
    QTRY_VERIFY(pEditor->isActiveWindow());
    QTRY_COMPARE(mpHost->unreadErrorCount(), 0);
  }

  // Errors wrap to the console's width, including ones logged before it was first shown
  void test_errorConsoleWrapsToItsWidth() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TConsole *pConsole = pEditor->mpErrorConsole;
    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    const TBuffer &buffer = pConsole->model().buffer;
    const auto checkWrapped = [&](const QString &probe) {
      int first = -1;
      for (int line = 0; line < buffer.lineBuffer.size(); ++line) {
        if (buffer.lineBuffer.at(line).contains(probe)) {
          first = line;
          break;
        }
      }
      QVERIFY(first >= 0);
      for (int line = first; line < buffer.lineBuffer.size(); ++line) {
        QVERIFY2(buffer.lineBuffer.at(line).size() <= pConsole->getWrapAt(), qPrintable(buffer.lineBuffer.at(line)));
      }
    };

    // As an error logged before the console was first shown
    pConsole->hide();
    pConsole->setWrapAt(TBuffer::csmNoWrap);
    QVERIFY(!pLua->compileAndExecuteScript(qsl("error(\"qaEarlyWrapProbe \" .. string.rep(\"word \", 35))")));
    pConsole->show();
    // Wide enough that the error pane beside the item tree is past the 40 columns the wrap is held to
    pEditor->resize(1500, pEditor->height());
    QTest::qWait(200ms);
    const int columns = pConsole->mUpperPane->getColumnCount();
    QVERIFY2(columns > 60, qPrintable(QString::number(columns)));
    // The timestamp gutter is drawn outside the wrapped text
    QTRY_VERIFY(pConsole->getWrapAt() <= columns - TBuffer::smTimeStampFormat.size() - 1);
    checkWrapped(qsl("qaEarlyWrapProbe"));
    const auto linesFrom = [&buffer](const QString &probe, const int count) {
      QStringList lines;
      for (int line = 0; line < buffer.lineBuffer.size() && lines.size() < count; ++line) {
        if (!lines.isEmpty() || buffer.lineBuffer.at(line).contains(probe)) {
          lines << buffer.lineBuffer.at(line);
        }
      }
      return lines;
    };
    const QStringList early = linesFrom(qsl("qaEarlyWrapProbe"), buffer.lineBuffer.size());
    QVERIFY(early.size() > 2);
    // Every line of it but the last is filled to the width, short of a word
    for (int line = 0; line < early.size() - 2; ++line) {
      QVERIFY2(early.at(line).size() >= pConsole->getWrapAt() - 5, qPrintable(early.at(line)));
    }

    // A later, narrower width wraps what comes next and leaves what was already wrapped as it was
    const int firstWrap = pConsole->getWrapAt();
    pEditor->resize(1200, pEditor->height());
    QTRY_VERIFY(pConsole->getWrapAt() < firstWrap);
    QCOMPARE(linesFrom(qsl("qaEarlyWrapProbe"), early.size()), early);
    QVERIFY(!pLua->compileAndExecuteScript(qsl("error(\"qaWrapProbe \" .. string.rep(\"word \", 60))")));
    checkWrapped(qsl("qaWrapProbe"));
  }

  // Errors are read by scrolling back through the console, so clearing it
  // from there has to bring the view back to where new lines arrive
  void test_clearingAScrolledErrorConsoleShowsTheNewSession() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TConsole *pConsole = pEditor->mpErrorConsole;
    pConsole->show();
    for (int i = 0; i < 100; ++i) {
      pConsole->print(qsl("qaScrollbackProbe %1 %2\n").arg(i).arg(QString(300, QLatin1Char('x'))));
    }
    QTest::qWait(100ms);
    TTextEdit *pPane = pConsole->mUpperPane;
    pPane->scrollUp(50);
    pPane->scrollH(100);
    QTest::qWait(100ms);
    QVERIFY(!pPane->mIsTailMode);
    QVERIFY(pPane->mCursorX > 0);

    pPane->showContextMenu(pPane->mapToGlobal(pPane->rect().center()));
    QMenu *pMenu = pPane->findChildren<QMenu *>().value(0);
    QVERIFY(pMenu);
    QAction *pClear = pMenu->findChild<QAction *>(qsl("consoleClearErrorConsole"));
    QVERIFY(pClear);
    pClear->trigger();
    pMenu->close();
    QTest::qWait(100ms);

    QVERIFY(pConsole->model().buffer.lineBuffer.at(0).contains(qsl("starting new session")));
    QVERIFY(pPane->mIsTailMode);
    QCOMPARE(pPane->mCursorX, 0);
  }

  void test_setScriptRewritesTheScriptTheEditorShows() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    TLuaInterpreter *pLua = mpHost->getLuaInterpreter();
    QVERIFY(pLua->compileAndExecuteScript(
        qsl("permScript(\"qaShownScript\", \"\", \"-- before\")")));
    pEditor->doCleanReset();

    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_scripts"));
    QVERIFY(pTree);
    QTreeWidgetItem *pItem = nullptr;
    QVERIFY2(QTest::qWaitFor([&]() {
      const auto found = pTree->findItems(
          qsl("qaShownScript"),
          Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive,
          0);
      pItem = found.isEmpty() ? nullptr : found.first();
      return pItem != nullptr;
    }), "the editor never rebuilt its tree around the planted script");
    pEditor->slot_showScripts();
    pEditor->slot_scriptsSelected(pItem);
    QCOMPARE(pEditor->mpSourceEditorEdbeeDocument->text(), qsl("-- before"));

    QVERIFY(pLua->compileAndExecuteScript(
        qsl("setScript(\"qaShownScript\", \"-- after\")")));
    QCOMPARE(pEditor->mpSourceEditorEdbeeDocument->text(), qsl("-- after"));
  }

  // A package installing or a synced module reloading resets the editor while
  // the player may be partway through an edit
  void test_editorResetKeepsUnsavedEdits() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY(pEditor);
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(
        qsl("permScript(\"qaUnsavedScript\", \"\", \"-- saved\")")));
    QVERIFY(typeIntoScript(pEditor, qsl("qaUnsavedScript"), qsl("-- typed but not saved")));

    emit mpHost->signal_editorCleanResetRequested();
    QTRY_VERIFY(!pEditor->mCleanResetQueued);

    const auto ids = mpHost->getScriptUnit()->findItems(qsl("qaUnsavedScript"));
    QCOMPARE(ids.size(), 1);
    QCOMPARE(mpHost->getScriptUnit()->getScript(ids.front())->getScript(), qsl("-- typed but not saved"));
  }

  // The reset saves whatever view is open, not only scripts
  void test_editorResetKeepsUnsavedTriggerEdits() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY(pEditor);
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(
        qsl("permSubstringTrigger(\"qaUnsavedTrigger\", \"\", {\"qaUnsavedTrigger\"}, [[-- saved]])")));
    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_triggers"));
    QVERIFY(pTree);
    QTreeWidgetItem *pItem = resetAndFindItem(pEditor, pTree, qsl("qaUnsavedTrigger"));
    QVERIFY(pItem);
    pEditor->slot_showTriggers();
    pTree->setCurrentItem(pItem);
    pEditor->slot_triggerSelected(pItem);
    pEditor->mpSourceEditorEdbeeDocument->setText(qsl("-- typed but not saved"));

    emit mpHost->signal_editorCleanResetRequested();
    QTRY_VERIFY(!pEditor->mCleanResetQueued);

    const auto ids = mpHost->getTriggerUnit()->findItems(qsl("qaUnsavedTrigger"));
    QCOMPARE(ids.size(), 1);
    QCOMPARE(mpHost->getTriggerUnit()->getTrigger(ids.front())->getScript(), qsl("-- typed but not saved"));
  }

  void test_editorResetKeepsUnsavedVariableEdits() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY(pEditor);
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("qaResetVar = \"old\"")));
    pEditor->slot_showVariables();
    QTreeWidgetItem *pItem = nullptr;
    QTRY_VERIFY([&]() {
      pItem = pEditor->treeWidget_variables->findItems(qsl("qaResetVar"), Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive).value(0);
      return pItem != nullptr;
    }());
    pEditor->treeWidget_variables->setCurrentItem(pItem);
    pEditor->slot_variableSelected(pItem);
    pEditor->mpSourceEditorEdbeeDocument->setText(qsl("new"));

    emit mpHost->signal_editorCleanResetRequested();
    QTRY_VERIFY(!pEditor->mCleanResetQueued);

    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(qaResetVar == \"new\")")));
  }

  void test_editorResetWithHalfTypedTriggerLeavesItActive() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY(pEditor);
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(
        qsl("permSubstringTrigger(\"qaHalfTyped\", \"\", {\"qaHalfTyped\"}, [[-- ok]])")));
    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_triggers"));
    QVERIFY(pTree);
    QTreeWidgetItem *pItem = resetAndFindItem(pEditor, pTree, qsl("qaHalfTyped"));
    QVERIFY(pItem);
    pEditor->slot_showTriggers();
    pTree->setCurrentItem(pItem);
    pEditor->slot_triggerSelected(pItem);
    // No longer new, so the final save below cannot switch it back on and hide what the reset did
    pEditor->slot_saveSelectedItem();
    pEditor->mpSourceEditorEdbeeDocument->setText(qsl("if ("));

    emit mpHost->signal_editorCleanResetRequested();
    QTRY_VERIFY(!pEditor->mCleanResetQueued);

    const auto ids = mpHost->getTriggerUnit()->findItems(qsl("qaHalfTyped"));
    QCOMPARE(ids.size(), 1);
    TTrigger *pTrigger = mpHost->getTriggerUnit()->getTrigger(ids.front());
    QVERIFY(pTrigger);
    QVERIFY(pTrigger->shouldBeActive());
    QVERIFY2(pEditor->systemMessage().contains(qsl("unsaved edit")), qPrintable(pEditor->systemMessage()));

    pItem = resetAndFindItem(pEditor, pTree, qsl("qaHalfTyped"));
    QVERIFY(pItem);
    pTree->setCurrentItem(pItem);
    pEditor->slot_triggerSelected(pItem);
    pEditor->mpSourceEditorEdbeeDocument->setText(qsl("-- finished"));
    pEditor->slot_saveSelectedItem();
    QVERIFY(pTrigger->isActive());
  }

  // Saving a script runs its body, which an untouched script must not get from a reset
  void test_editorResetLeavesAnUneditedScriptUnrun() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY(pEditor);
    const QString body = qsl("qaResetRuns = (qaResetRuns or 0) + 1");
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(
        qsl("qaResetRuns = 0 permScript(\"qaUneditedScript\", \"\", [[%1]])").arg(body)));
    QVERIFY(typeIntoScript(pEditor, qsl("qaUneditedScript"), body));
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("qaResetRuns = 0")));

    emit mpHost->signal_editorCleanResetRequested();
    QTRY_VERIFY(!pEditor->mCleanResetQueued);

    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(qaResetRuns == 0)")));
  }

  // A script whose body is untouched still counts as edited when its name or event handlers changed
  void test_editorResetKeepsScriptNameAndHandlerEdits() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY(pEditor);
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(
        qsl("permScript(\"qaRenamedScript\", \"\", \"-- body\")")));
    QVERIFY(typeIntoScript(pEditor, qsl("qaRenamedScript"), qsl("-- body")));
    pEditor->mpScriptsMainArea->lineEdit_script_name->setText(qsl("qaRenamedScriptNew"));

    emit mpHost->signal_editorCleanResetRequested();
    QTRY_VERIFY(!pEditor->mCleanResetQueued);
    QCOMPARE(mpHost->getScriptUnit()->findItems(qsl("qaRenamedScriptNew")).size(), 1u);

    QVERIFY(typeIntoScript(pEditor, qsl("qaRenamedScriptNew"), qsl("-- body")));
    pEditor->mpChipRow_scriptEvents->setItems({qsl("qaAddedEvent")});

    emit mpHost->signal_editorCleanResetRequested();
    QTRY_VERIFY(!pEditor->mCleanResetQueued);
    const auto ids = mpHost->getScriptUnit()->findItems(qsl("qaRenamedScriptNew"));
    QCOMPARE(ids.size(), 1u);
    QCOMPARE(mpHost->getScriptUnit()->getScript(ids.front())->getEventHandlerList(), QStringList{qsl("qaAddedEvent")});
  }

  // The chip row shows a handler named twice in the profile file once
  void test_editorResetLeavesAnUneditedScriptWithARepeatedHandlerUnrun() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY(pEditor);
    const QString body = qsl("qaRepeatedHandlerRuns = (qaRepeatedHandlerRuns or 0) + 1");
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(
        qsl("permScript(\"qaRepeatedHandlerScript\", \"\", [[%1]])").arg(body)));
    const auto ids = mpHost->getScriptUnit()->findItems(qsl("qaRepeatedHandlerScript"));
    QCOMPARE(ids.size(), 1);
    mpHost->getScriptUnit()->getScript(ids.front())->setEventHandlerList({qsl("qaRepeatedEvent"), qsl("qaRepeatedEvent")});
    QVERIFY(typeIntoScript(pEditor, qsl("qaRepeatedHandlerScript"), body));
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("qaRepeatedHandlerRuns = 0")));

    emit mpHost->signal_editorCleanResetRequested();
    QTRY_VERIFY(!pEditor->mCleanResetQueued);

    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(qaRepeatedHandlerRuns == 0)")));
  }

  void test_editorResetAfterUninstallDropsEditsToTheRemovedItem() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY(pEditor);
    QTemporaryDir packageDir;
    QVERIFY(packageDir.isValid());
    const QString path = packageDir.filePath(qsl("qaUninstalledPackage.xml"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<!DOCTYPE MudletPackage>\n"
               "<MudletPackage version=\"1.001\">\n"
               "<ScriptPackage>\n"
               "<Script isActive=\"yes\" isFolder=\"no\">\n"
               "<name>qaUninstalledScript</name><packageName></packageName>\n"
               "<script>-- saved</script><eventHandlerList />\n"
               "</Script>\n"
               "</ScriptPackage>\n"
               "</MudletPackage>\n");
    file.close();
    QVERIFY(mpHost->installPackage(path, enums::PackageModuleType::Package).first);
    QVERIFY(typeIntoScript(pEditor, qsl("qaUninstalledScript"), qsl("-- typed but not saved")));

    mpHost->waitForProfileSave();
    QVERIFY(mpHost->uninstallPackage(qsl("qaUninstalledPackage"), enums::PackageModuleType::Package));
    QTRY_VERIFY(!pEditor->mCleanResetQueued);

    QVERIFY(mpHost->getScriptUnit()->findItems(qsl("qaUninstalledScript")).empty());
    auto *pTree = pEditor->findChild<QTreeWidget *>(qsl("treeWidget_scripts"));
    QVERIFY(pTree->findItems(qsl("qaUninstalledScript"), Qt::MatchCaseSensitive | Qt::MatchFixedString | Qt::MatchRecursive, 0).isEmpty());
  }

  // Items a script makes are picked up the next time the editor gets the
  // mouse or the focus, and a recompile of every script rebuilds the trees
  void test_scriptMadeItemsLeaveTheEditorStale() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");

    pEditor->mNeedUpdateData = false;
    QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(
        qsl("permAlias(\"qaStaleAlias\", \"\", \"^qa stale$\", \"\")")));
    QVERIFY2(pEditor->mNeedUpdateData, "the editor was not told a script made an alias");

    QTRY_VERIFY(!pEditor->mCleanResetQueued);
    mpHost->getScriptUnit()->compileAll();
    QVERIFY2(pEditor->mCleanResetQueued, "recompiling every script did not rebuild the editor's trees");
  }

  // The "Script editor" shortcut that opens the editor also takes the player
  // back to the main window from it, follows a change to it, and stands aside
  // while a key binding grabs a key (#6980)
  void test_scriptEditorShortcutLeavesTheEditor() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");

    auto it = mpHost->profileShortcuts.find(qsl("Script editor"));
    QVERIFY(it != mpHost->profileShortcuts.end());
    const QKeySequence original = *it->second;
    const QKeySequence changed(Qt::CTRL | Qt::ALT | Qt::Key_F12);
    auto restore = qScopeGuard([&] {
      *it->second = original;
      QMetaObject::invokeMethod(mudlet::self(), "slot_assignShortcutsFromProfile", Q_ARG(Host *, mpHost));
    });

    const auto shortcutFor = [pEditor](const QKeySequence &sequence) -> QShortcut * {
      for (auto *pShortcut : pEditor->findChildren<QShortcut *>()) {
        if (pShortcut->key() == sequence) {
          return pShortcut;
        }
      }
      return nullptr;
    };

    QVERIFY2(shortcutFor(original), "the editor has no shortcut back to the main window on the \"Script editor\" key");

    *it->second = changed;
    QVERIFY(QMetaObject::invokeMethod(mudlet::self(), "slot_assignShortcutsFromProfile", Q_ARG(Host *, mpHost)));
    QVERIFY2(!shortcutFor(original), "the editor kept the old \"Script editor\" key after it was changed");
    QShortcut *pShortcut = shortcutFor(changed);
    QVERIFY2(pShortcut, "the editor did not take up the changed \"Script editor\" key");
    QVERIFY(pShortcut->isEnabled());

    pEditor->slot_keyGrab();
    QVERIFY2(!pShortcut->isEnabled(), "the \"Script editor\" key stayed live while a key was being grabbed");
    QTest::keyClick(pEditor, Qt::Key_Escape);
    QVERIFY(!pEditor->mIsGrabKey);
    QVERIFY2(pShortcut->isEnabled(), "the \"Script editor\" key did not come back after grabbing a key");
  }
  // A list or tree a screen reader cannot name is announced as a bare "tree"
  // on Tab, with the item types' header hidden and no label beside it (#6159)
  void test_itemViewsHaveAccessibleNames() {
    mudlet::self()->slot_showScriptDialog();
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");

    QStringList unnamed;
    int checked = 0;
    for (auto *pView : pEditor->findChildren<QAbstractItemView *>()) {
      // Popups are named by the combo box or field that opens them, and a
      // header by its sections
      if (pView->window() != pEditor || qobject_cast<QHeaderView *>(pView) ||
          qobject_cast<QComboBox *>(pView->parent())) {
        continue;
      }
      ++checked;
      QAccessibleInterface *pInterface = QAccessible::queryAccessibleInterface(pView);
      QVERIFY(pInterface);
      if (pInterface->text(QAccessible::Name).trimmed().isEmpty()) {
        unnamed << pView->objectName();
      }
    }
    QVERIFY2(checked == 10, qPrintable(qsl("found %1 item views in the editor, expected 10").arg(checked)));
    QVERIFY2(unnamed.isEmpty(), qPrintable(qsl("item views without an accessible name: %1").arg(unnamed.join(qsl(", ")))));
  }

  // Adding a trigger with the tree's heading selected leaves both rows selected, so a click on the new trigger
  // changes the selection but not the row the form shows; only a save writes the patterns typed there
  void test_clickingTheShownTriggerKeepsItsUnsavedPatterns() {
    mudlet::self()->slot_showScriptDialog();
    QTest::qWait(100ms);
    dlgTriggerEditor *pEditor = HostDialogs::of(mpHost).mpEditorDialog;
    QVERIFY2(pEditor, "the editor dialog was not created");
    pEditor->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(pEditor));
    pEditor->slot_showTriggers();
    auto *pTree = pEditor->treeWidget_triggers;
    QTreeWidgetItem *pHeading = pTree->topLevelItem(0);
    QVERIFY(pHeading);
    QTest::mouseClick(pTree->viewport(), Qt::LeftButton, Qt::NoModifier, pTree->visualItemRect(pHeading).center());
    QTest::keyClick(pTree, Qt::Key_N, Qt::ControlModifier);
    QTreeWidgetItem *pNew = pEditor->mpCurrentTriggerItem;
    QVERIFY(pNew && pNew != pHeading);
    QVERIFY2(pTree->selectedItems().size() > 1, "the heading is no longer selected beside the new trigger, so this no longer covers a click that only narrows the selection");

    auto *pPattern = pEditor->mTriggerPatternEdit.at(0)->singleLineTextEdit_pattern;
    pPattern->setFocus(Qt::MouseFocusReason);
    QTest::keyClicks(pPattern, qsl("qa kept pattern"));
    QTest::mouseClick(pTree->viewport(), Qt::LeftButton, Qt::NoModifier, pTree->visualItemRect(pNew).center());
    QCOMPARE(pTree->selectedItems().size(), 1);
    QCOMPARE(pPattern->toPlainText(), qsl("qa kept pattern"));

    const int id = pNew->data(0, Qt::UserRole).toInt();

    // A click that moves the form to another row still saves the row it leaves
    QTest::mouseClick(pTree->viewport(), Qt::LeftButton, Qt::ControlModifier, pTree->visualItemRect(pHeading).center());
    QCOMPARE(pTree->selectedItems().size(), 2);
    QTest::mouseClick(pTree->viewport(), Qt::LeftButton, Qt::NoModifier, pTree->visualItemRect(pHeading).center());
    QVERIFY(pEditor->mpCurrentTriggerItem != pNew);
    TTrigger *pTrigger = mpHost->getTriggerUnit()->getTrigger(id);
    QVERIFY(pTrigger);
    QCOMPARE(pTrigger->getPatternsList(), QStringList{qsl("qa kept pattern")});
  }
};

#include "TriggerEditorTest.moc"
MUDLET_GROUPED_TEST_MAIN(TriggerEditorTest)

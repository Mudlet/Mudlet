/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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
 * What the script editor tells a new player: the examples in its intro pages
 * have to run as printed, a button made where a button cannot show has to be
 * given somewhere it can, and a pattern that does not compile is pointed out on
 * its own row rather than over the Lua script.
 */

#include <QAbstractButton>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextDocumentFragment>
#include <QTreeWidget>
#include <QtTest/QtTest>
#include <chrono>

#include "ActionUnit.h"
#include "AliasUnit.h"
#include "Host.h"
#include "HostDialogs.h"
#include "KeyUnit.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TAction.h"
#include "TAlias.h"
#include "TLuaInterpreter.h"
#include "TTrigger.h"
#include "TelnetServerStub.h"
#include "TriggerUnit.h"
#include "ctelnet.h"
#include "dlgActionMainArea.h"
#include "dlgAliasMainArea.h"
#include "dlgSystemMessageArea.h"
#include "dlgTriggerEditor.h"
#include "dlgTriggerPatternEdit.h"
#include "dlgTriggersMainArea.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class EditorGuidanceTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    dlgTriggerEditor* mpEditor = nullptr;
    const QString mProfileName = qsl("EditorGuidance-Test-Profile");
    const QString mLocalhost = qsl("localhost");

    static QString fieldState(const QWidget* pField) { return pField->property("editorFieldState").toString(); }

    void deleteProfileDirectory(const QString& profileName)
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, profileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

    QTreeWidgetItem* addTrigger()
    {
        mpEditor->slot_showTriggers();
        mpEditor->treeWidget_triggers->setCurrentItem(mpEditor->mpTriggerBaseItem);
        mpEditor->slot_addNewItem();
        mpEditor->showPatternItems(3);
        return mpEditor->treeWidget_triggers->currentItem();
    }

    void setPattern(const int row, const QString& pattern, const int type)
    {
        dlgTriggerPatternEdit* pRow = mpEditor->mTriggerPatternEdit.at(row);
        pRow->comboBox_patternType->setCurrentIndex(type);
        pRow->singleLineTextEdit_pattern->setPlainText(pattern);
    }

    QWidget* patternField(const int row) const { return mpEditor->mTriggerPatternEdit.at(row)->singleLineTextEdit_pattern; }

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

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        QVERIFY2(mpServer->isListening(), qPrintable(qsl("TelnetServerStub failed to start: %1").arg(mpServer->errorString())));
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mProfileName);

        mpHost = TestProfile::create(mProfileName, mLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY2(mpHost, "No active host available for the test.");
        QSignalSpy connectedSpy(&(mpHost->mTelnet), &cTelnet::signal_connected);
        QVERIFY2(connectedSpy.wait(1s), "Could not connect with the host.");

        mudlet::self()->slot_showScriptDialog();
        QTest::qWait(100ms);
        mpEditor = HostDialogs::of(mpHost).mpEditorDialog;
        QVERIFY2(mpEditor, "the editor dialog was not created");
    }

    void cleanupTestCase()
    {
        if (mpHost) {
            if (auto* pEditor = HostDialogs::of(mpHost).mpEditorDialog.data()) {
                HostDialogs::of(mpHost).mpEditorDialog = nullptr;
                delete pEditor;
            }
        }
        mpEditor = nullptr;
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        if (mudlet::self()) {
            deleteProfileDirectory(mProfileName);
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // A player copies these into the input line as printed
    void test_everyIntroExampleRuns()
    {
        static const QRegularExpression example(qsl("<code>lua (.*?)</code>"));
        int examples = 0;
        for (const auto& parts : std::as_const(mpEditor->introAddItem)) {
            for (const auto& option : parts.options) {
                for (const QRegularExpressionMatch& match : example.globalMatch(option.contents)) {
                    const QString code = QTextDocumentFragment::fromHtml(match.captured(1)).toPlainText();
                    QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(code), qPrintable(qsl("the \"%1\" example does not run: %2").arg(option.name, code)));
                    ++examples;
                }
            }
        }
        QCOMPARE(examples, 6);
        QVERIFY(!mpHost->getKeyUnit()->findItems(qsl("my jump key"), true, true).empty());
        const std::vector<int> aliases = mpHost->getAliasUnit()->findItems(qsl("My greetings"), true, true);
        QCOMPARE(aliases.size(), 1);
        QCOMPARE(mpHost->getAliasUnit()->getAlias(aliases.front())->getRegexCode(), qsl("hi"));
        const std::vector<int> triggers = mpHost->getTriggerUnit()->findItems(qsl("My drink trigger"));
        QCOMPARE(triggers.size(), 1);
        QCOMPARE(mpHost->getTriggerUnit()->getTrigger(triggers.front())->getPatternsList(), QStringList{qsl("You are thirsty.")});
    }

    void test_aButtonAddedAtTheTopGetsAToolbarOfItsOwn()
    {
        mpEditor->slot_showActions();
        mpEditor->treeWidget_actions->setCurrentItem(mpEditor->mpActionBaseItem);
        mpEditor->slot_addNewItem();
        QTreeWidgetItem* pButtonItem = mpEditor->treeWidget_actions->currentItem();
        QVERIFY(pButtonItem);
        const int buttonID = pButtonItem->data(0, Qt::UserRole).toInt();
        TAction* pButton = mpHost->getActionUnit()->getAction(buttonID);
        QVERIFY(pButton);
        QVERIFY(!pButton->isFolder());
        TAction* pToolBar = pButton->getParent();
        QVERIFY2(pToolBar, "a button added at the top level has no toolbar or menu to be shown in");
        QVERIFY(pToolBar->isFolder());
        QVERIFY2(pToolBar->isActive(), "switching the button on would still show nothing while its new toolbar is off");
        const int toolBarID = pToolBar->getID();
        QCOMPARE(pButtonItem->parent()->data(0, Qt::UserRole).toInt(), toolBarID);

        const QString name = qsl("qaTopLevelButton");
        mpEditor->mpActionsMainArea->lineEdit_action_name->setText(name);
        mpEditor->slot_saveEdits();
        mpEditor->activeToggle_action();
        QTRY_VERIFY2_WITH_TIMEOUT(
                [&] {
                    for (const QAbstractButton* pShown : mudlet::self()->findChildren<QAbstractButton*>()) {
                        if (pShown->text() == name && pShown->isVisible()) {
                            return true;
                        }
                    }
                    return false;
                }(),
                "the button switched on is not shown",
                2000);

        // The toggle, then the add with the save merged into it
        mpEditor->mpUndoStack->undo();
        QVERIFY2(mpEditor->mpUndoStack->undoText().contains(name), qPrintable(qsl("the undo step for the new button is called \"%1\"").arg(mpEditor->mpUndoStack->undoText())));
        mpEditor->mpUndoStack->undo();
        QVERIFY2(!mpHost->getActionUnit()->getAction(buttonID), "undoing the add left the button behind");
        QVERIFY2(!mpHost->getActionUnit()->getAction(toolBarID), "undoing the add left the toolbar made for the button behind");

        mpEditor->mpUndoStack->redo();
        const std::vector<int> redone = mpHost->getActionUnit()->findItems(name);
        QCOMPARE(redone.size(), 1);
        TAction* pRedoneButton = mpHost->getActionUnit()->getAction(redone.front());
        QVERIFY2(pRedoneButton->getParent() && pRedoneButton->getParent()->isFolder(), "redoing the add brought the button back without its toolbar");
        QVERIFY(pRedoneButton->getParent()->isActive());
        const int redoneToolBarID = pRedoneButton->getParent()->getID();
        mpEditor->mpUndoStack->undo();
        QVERIFY(mpHost->getActionUnit()->findItems(name).empty());
        QVERIFY(!mpHost->getActionUnit()->getAction(redoneToolBarID));
    }

    void test_aButtonAddedAtTheTopAndUndoneAtOnceLeavesNothing()
    {
        mpEditor->slot_showActions();
        mpEditor->treeWidget_actions->setCurrentItem(mpEditor->mpActionBaseItem);
        mpEditor->slot_addNewItem();
        const int buttonID = mpEditor->treeWidget_actions->currentItem()->data(0, Qt::UserRole).toInt();
        TAction* pHolder = mpHost->getActionUnit()->getAction(buttonID)->getParent();
        QVERIFY2(pHolder, "a button added at the top level has no toolbar to be shown in");
        const int toolBarID = pHolder->getID();
        mpEditor->mpUndoStack->undo();
        QVERIFY(!mpHost->getActionUnit()->getAction(buttonID));
        QVERIFY(!mpHost->getActionUnit()->getAction(toolBarID));
        mpEditor->mpUndoStack->redo();
        TAction* pToolBar = mpHost->getActionUnit()->getAction(mpEditor->treeWidget_actions->currentItem()->data(0, Qt::UserRole).toInt());
        QVERIFY(pToolBar);
        TAction* pBar = pToolBar->isFolder() ? pToolBar : pToolBar->getParent();
        QVERIFY2(pBar && pBar->isFolder() && pBar->getChildrenList()->size() == 1, "redoing an unsaved add did not bring back the toolbar holding one button");
        mpEditor->mpUndoStack->undo();
    }

    void test_aButtonAddedInsideAToolbarGetsNoSecondOne()
    {
        mpEditor->slot_showActions();
        mpEditor->treeWidget_actions->setCurrentItem(mpEditor->mpActionBaseItem);
        mpEditor->addAction(true);
        QTreeWidgetItem* pToolBarItem = mpEditor->treeWidget_actions->currentItem();
        const int toolBarID = pToolBarItem->data(0, Qt::UserRole).toInt();
        mpEditor->addAction(false);
        TAction* pButton = mpHost->getActionUnit()->getAction(mpEditor->treeWidget_actions->currentItem()->data(0, Qt::UserRole).toInt());
        QVERIFY(pButton);
        QVERIFY(pButton->getParent());
        QCOMPARE(pButton->getParent()->getID(), toolBarID);
    }

    void test_aBadPatternIsMarkedOnItsOwnRow()
    {
        addTrigger();
        mpEditor->mpTriggersMainArea->lineEdit_trigger_name->setText(qsl("qaBadPattern"));
        setPattern(0, QString(), REGEX_SUBSTRING);
        setPattern(1, qsl("fine"), REGEX_SUBSTRING);
        setPattern(2, qsl("broken("), REGEX_PERL);
        mpEditor->slot_saveEdits();

        QCOMPARE(fieldState(patternField(2)), qsl("error"));
        QVERIFY2(patternField(2)->toolTip().contains(qsl("failed to compile")), qPrintable(patternField(2)->toolTip()));
        QCOMPARE(fieldState(patternField(1)), QString());
        QCOMPARE(fieldState(patternField(0)), QString());
        QVERIFY2(mpEditor->mEditorCompileMessage.isEmpty(), qPrintable(qsl("a pattern error was put over the Lua script: %1").arg(mpEditor->mEditorCompileMessage)));
        QVERIFY2(mpEditor->mpSystemMessageArea->isVisibleTo(mpEditor), "nothing over the form says what is wrong with the pattern");

        mpEditor->slot_showActions();
        QVERIFY2(!mpEditor->mpSystemMessageArea->isVisibleTo(mpEditor) || !mpEditor->systemMessage().contains(qsl("failed to compile")),
                 "the trigger's pattern error followed the player to the Buttons view");
        mpEditor->slot_showTriggers();
        QVERIFY2(mpEditor->systemMessage().contains(qsl("failed to compile")), "coming back to the trigger did not show its pattern error again");

        // A healthy trigger opened after it is not marked
        QTreeWidgetItem* pBadItem = mpEditor->treeWidget_triggers->currentItem();
        addTrigger();
        mpEditor->mpTriggersMainArea->lineEdit_trigger_name->setText(qsl("qaGoodPattern"));
        setPattern(0, qsl("fine"), REGEX_SUBSTRING);
        mpEditor->slot_saveEdits();
        QTreeWidgetItem* pGoodItem = mpEditor->treeWidget_triggers->currentItem();
        mpEditor->treeWidget_triggers->setCurrentItem(pBadItem);
        mpEditor->treeWidget_triggers->setCurrentItem(pGoodItem);
        for (int row = 0; row < mpEditor->mTriggerPatternEdit.size(); ++row) {
            QCOMPARE(fieldState(patternField(row)), QString());
            QVERIFY(!patternField(row)->toolTip().contains(qsl("failed to compile")));
        }
        QVERIFY(!mpEditor->mpSystemMessageArea->isVisibleTo(mpEditor) || !mpEditor->systemMessage().contains(qsl("failed to compile")));
        mpEditor->treeWidget_triggers->setCurrentItem(pBadItem);

        // Opened again, the row is marked again
        QTreeWidgetItem* pItem = mpEditor->treeWidget_triggers->currentItem();
        mpEditor->treeWidget_triggers->setCurrentItem(mpEditor->mpTriggerBaseItem);
        mpEditor->treeWidget_triggers->setCurrentItem(pItem);
        const TTrigger* pTrigger = mpHost->getTriggerUnit()->getTrigger(pItem->data(0, Qt::UserRole).toInt());
        QVERIFY(pTrigger);
        const int savedRow = static_cast<int>(pTrigger->getPatternsList().indexOf(qsl("broken(")));
        QCOMPARE(fieldState(patternField(savedRow)), qsl("error"));

        setPattern(savedRow, qsl("mended"), REGEX_PERL);
        mpEditor->slot_saveEdits();
        QCOMPARE(fieldState(patternField(savedRow)), QString());
        QVERIFY(!patternField(savedRow)->toolTip().contains(qsl("failed to compile")));
        QVERIFY2(!mpEditor->mpSystemMessageArea->isVisibleTo(mpEditor), "the pattern error stayed up after the pattern was mended");
    }

    void test_aBadPatternAndABadScriptAreEachShownWhereTheyAre()
    {
        addTrigger();
        mpEditor->mpTriggersMainArea->lineEdit_trigger_name->setText(qsl("qaBadBoth"));
        setPattern(0, qsl("broken("), REGEX_PERL);
        mpEditor->mpSourceEditorEdbee->textDocument()->setText(qsl("send(\"a\""));
        mpEditor->slot_saveEdits();
        QVERIFY2(mpEditor->mEditorCompileMessage.contains(qsl("before the end of the script")), qPrintable(mpEditor->mEditorCompileMessage));
        QCOMPARE(fieldState(patternField(0)), qsl("error"));
        QVERIFY(patternField(0)->toolTip().contains(qsl("failed to compile")));

        mpEditor->mpSourceEditorEdbee->textDocument()->setText(QString());
        mpEditor->slot_saveEdits();
        QVERIFY2(mpEditor->mEditorCompileMessage.isEmpty(), qPrintable(mpEditor->mEditorCompileMessage));
        QCOMPARE(fieldState(patternField(0)), qsl("error"));
        QVERIFY2(mpEditor->mpSystemMessageArea->isVisibleTo(mpEditor) && mpEditor->systemMessage().contains(qsl("failed to compile")),
                 "with the script mended, nothing over the form says what is wrong with the pattern");

        // Recompiled from scratch, as undo does, each error still goes to its own place
        mpEditor->mpSourceEditorEdbee->textDocument()->setText(qsl("send(\"a\""));
        mpEditor->slot_saveEdits();
        QTreeWidgetItem* pItem = mpEditor->treeWidget_triggers->currentItem();
        mpHost->getTriggerUnit()->getTrigger(pItem->data(0, Qt::UserRole).toInt())->compileAll();
        mpEditor->treeWidget_triggers->setCurrentItem(mpEditor->mpTriggerBaseItem);
        mpEditor->treeWidget_triggers->setCurrentItem(pItem);
        QVERIFY2(mpEditor->mEditorCompileMessage.contains(qsl("before the end of the script")), qPrintable(mpEditor->mEditorCompileMessage));
        QVERIFY(mpEditor->systemMessage().contains(qsl("failed to compile")));

        // Mending the pattern while breaking the script takes the pattern's message down
        setPattern(0, qsl("mended"), REGEX_PERL);
        mpEditor->slot_saveEdits();
        QVERIFY2(mpEditor->mEditorCompileMessage.contains(qsl("before the end of the script")), qPrintable(mpEditor->mEditorCompileMessage));
        QVERIFY2(!mpEditor->mpSystemMessageArea->isVisibleTo(mpEditor) || !mpEditor->systemMessage().contains(qsl("failed to compile")), "the mended pattern's error stayed up beside the script's");
        mpEditor->mpSourceEditorEdbee->textDocument()->setText(QString());
        mpEditor->slot_saveEdits();
    }

    void test_aScriptErrorStillGoesOverTheScript()
    {
        addTrigger();
        mpEditor->mpTriggersMainArea->lineEdit_trigger_name->setText(qsl("qaBadScript"));
        setPattern(0, qsl("fine"), REGEX_SUBSTRING);
        mpEditor->mpSourceEditorEdbee->textDocument()->setText(qsl("send(\"a\""));
        mpEditor->slot_saveEdits();
        QVERIFY2(mpEditor->mEditorCompileMessage.contains(qsl("before the end of the script")), qPrintable(mpEditor->mEditorCompileMessage));
        QCOMPARE(fieldState(patternField(0)), QString());
        mpEditor->mpSourceEditorEdbee->textDocument()->setText(QString());
        mpEditor->slot_saveEdits();
    }

    void test_aBadAliasPatternIsMarked()
    {
        mpEditor->slot_showAliases();
        mpEditor->treeWidget_aliases->setCurrentItem(mpEditor->mpAliasBaseItem);
        mpEditor->slot_addNewItem();
        QLineEdit* pPattern = mpEditor->mpAliasMainArea->lineEdit_alias_pattern;
        const QString restingToolTip = pPattern->toolTip();
        mpEditor->mpAliasMainArea->lineEdit_alias_name->setText(qsl("qaBadAlias"));
        pPattern->setText(qsl("^broken($"));
        mpEditor->slot_saveEdits();

        QCOMPARE(fieldState(pPattern), qsl("error"));
        QVERIFY2(pPattern->toolTip().contains(qsl("faulty regular expression")), qPrintable(pPattern->toolTip()));
        QVERIFY2(mpEditor->mEditorCompileMessage.isEmpty(), qPrintable(qsl("a pattern error was put over the Lua script: %1").arg(mpEditor->mEditorCompileMessage)));

        // Saved on its own, as leaving the field does, it is marked the same way
        pPattern->setText(qsl("^fine$"));
        mpEditor->slot_saveProperty_AliasPattern();
        QCOMPARE(fieldState(pPattern), QString());
        pPattern->setText(qsl("^broken again($"));
        mpEditor->slot_saveProperty_AliasPattern();
        QCOMPARE(fieldState(pPattern), qsl("error"));
        QVERIFY2(mpEditor->mEditorCompileMessage.isEmpty(), qPrintable(qsl("a pattern error was put over the Lua script: %1").arg(mpEditor->mEditorCompileMessage)));

        // A healthy alias opened after it is not marked
        QTreeWidgetItem* pBadItem = mpEditor->treeWidget_aliases->currentItem();
        mpEditor->treeWidget_aliases->setCurrentItem(mpEditor->mpAliasBaseItem);
        mpEditor->slot_addNewItem();
        mpEditor->mpAliasMainArea->lineEdit_alias_name->setText(qsl("qaGoodAlias"));
        pPattern->setText(qsl("^fine$"));
        mpEditor->slot_saveEdits();
        QTreeWidgetItem* pGoodItem = mpEditor->treeWidget_aliases->currentItem();
        mpEditor->treeWidget_aliases->setCurrentItem(pBadItem);
        QCOMPARE(fieldState(pPattern), qsl("error"));
        mpEditor->treeWidget_aliases->setCurrentItem(pGoodItem);
        QCOMPARE(fieldState(pPattern), QString());
        QCOMPARE(pPattern->toolTip(), restingToolTip);
        mpEditor->treeWidget_aliases->setCurrentItem(pBadItem);

        pPattern->setText(qsl("^mended$"));
        mpEditor->slot_saveEdits();
        QCOMPARE(fieldState(pPattern), QString());
        QCOMPARE(pPattern->toolTip(), restingToolTip);
    }
};

#include "EditorGuidanceTest.moc"
MUDLET_GROUPED_TEST_MAIN(EditorGuidanceTest)

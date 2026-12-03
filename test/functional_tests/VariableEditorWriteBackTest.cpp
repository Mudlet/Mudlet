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
 * Tests for what the Variables editor writes back to Lua when the user leaves a
 * variable. The editor knows a variable by the name the variable tree gives it,
 * and for a string or number key that name is the text Lua has for the key -
 * which not every key comes back from. Lua names a number key with "%.14g", so
 * a key of 1/3 is shown as "0.33333333333333", which is a different key, and a
 * write made through the shown name lands beside the real variable instead of
 * on it.
 *
 * Run with: ctest -R VariableEditorWriteBackTest -V
 */

#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "HostDialogs.h"
#include "LuaInterface.h"
#include "MudletInstanceCoordinator.h"
#include "TLuaInterpreter.h"
#include "TTreeWidget.h"
#include "TVar.h"
#include "VarUnit.h"
#include "VariableTreeDelegate.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "dlgSystemMessageArea.h"
#include "dlgTriggerEditor.h"
#include "dlgVarsMainArea.h"
#include "edbee/models/textdocument.h"
#include "mudlet.h"

#include <QDropEvent>
#include <QMimeData>
#include <QTreeWidget>

using namespace std::chrono_literals;

extern "C" {
#if defined(INCLUDE_VERSIONED_LUA_HEADERS)
#include <lua5.1/lauxlib.h>
#include <lua5.1/lua.h>
#include <lua5.1/lualib.h>
#else
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#endif
}

#include "GroupedTest.h"

class VariableEditorWriteBackTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    dlgTriggerEditor* mpEditor = nullptr;
    QTreeWidget* mpVariablesTree = nullptr;
    const QString mHostname = "VariableEditorWriteBack-Test";
    const QString mLocalhost = "localhost";

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own. Sharing the developer's
        // ~/.config/mudlet means sharing a profile list, so a second copy of
        // this test running at the same time is told the name it types is
        // already in use and never gets an enabled Connect button. Since #9712
        // the opt-in that makes setupConfig() adopt a directory is
        // $XDG_CONFIG_HOME/mudlet/profiles, not the mudlet directory alone.
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        // port 0 asks the OS for an ephemeral port, so parallel test runs
        // (and other worktrees) cannot collide on a fixed one
        mpServer->start(mLocalhost, 0);
        QVERIFY2(mpServer->serverPort() != 0, "TelnetServerStub failed to bind a loopback port");
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mHostname);

        startProfile(mHostname, mLocalhost, QString::number(mpServer->serverPort()));
        mpHost = mudlet::self()->getActiveHost();
        QVERIFY2(mpHost, "No active host after profile creation");
        QVERIFY2(showEditorOnVariablesView(), "the script editor could not be opened on the Variables view");
        mpVariablesTree = mpEditor->findChild<QTreeWidget*>(qsl("treeWidget_variables"));
        QVERIFY2(mpVariablesTree, "the editor has no variables tree widget");
    }

    void cleanupTestCase()
    {
        mpVariablesTree = nullptr;
        mpEditor = nullptr;
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            deleteProfileDirectory(mHostname);
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // Selecting a member whose key the tree can only name approximately and
    // then clicking away: the editor has nothing it can write, and must not put
    // what it read under the name it has.
    void test_leavingAFractionKeyedMemberAddsNoSecondMember()
    {
        execLua(qsl("fractionKeyTable = {[1/3] = 'fraction member value'} fractionKeyDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pMember = findVariableItem({qsl("fractionKeyTable"), qsl("0.33333333333333")});
        QVERIFY2(pMember, "the Variables view did not show the member under the name Lua gives its key");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("fractionKeyDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pMember);
        QVERIFY2(bannerShowing(), "selecting a variable the editor cannot write has to say so");
        QVERIFY2(bannerText().contains(qsl("0.33333333333333")), "the message should name the variable it is about");

        selectVariable(pDecoy);
        QCOMPARE(luaMemberCount(qsl("fractionKeyTable")), 1);
        QVERIFY2(luaHolds(qsl("fractionKeyTable[1/3]"), qsl("fraction member value")), "leaving the member changed the value it was showing");
        QVERIFY2(!bannerShowing(), "the message belongs to the variable it is about, not to the next one");

        execLua(qsl("fractionKeyTable = nil fractionKeyDecoy = nil"));
    }

    // ...and it stays out of Lua when the user does type something, rather than
    // going to the key the name spells out.
    void test_editingAFractionKeyedMemberChangesNothing()
    {
        execLua(qsl("editedKeyTable = {[1/3] = 'fraction member value'} editedKeyDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pMember = findVariableItem({qsl("editedKeyTable"), qsl("0.33333333333333")});
        QVERIFY2(pMember, "the Variables view did not show the member under the name Lua gives its key");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("editedKeyDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pMember);
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("edited member value"));
        selectVariable(pDecoy);

        QCOMPARE(luaMemberCount(qsl("editedKeyTable")), 1);
        QVERIFY2(luaHolds(qsl("editedKeyTable[1/3]"), qsl("fraction member value")), "the edit reached a variable it was not meant to reach");

        execLua(qsl("editedKeyTable = nil editedKeyDecoy = nil"));
    }

    // Leaving the Variables view saves what is on screen as well, and that path
    // does not go through clicking another variable.
    void test_switchingViewsWithAnEditPendingChangesNothing()
    {
        execLua(qsl("viewSwitchTable = {[1/3] = 'fraction member value'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pMember = findVariableItem({qsl("viewSwitchTable"), qsl("0.33333333333333")});
        QVERIFY2(pMember, "the Variables view did not show the member under the name Lua gives its key");

        selectVariable(pMember);
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("edited member value"));
        mpEditor->slot_showTriggers();
        QTest::qWait(20ms);

        QCOMPARE(luaMemberCount(qsl("viewSwitchTable")), 1);
        QVERIFY2(luaHolds(qsl("viewSwitchTable[1/3]"), qsl("fraction member value")), "the edit reached a variable it was not meant to reach");

        QVERIFY2(showEditorOnVariablesView(), "the editor could not be put back on the Variables view");
        execLua(qsl("viewSwitchTable = nil"));
    }

    // A rename goes through the same name to find what it is renaming, so it is
    // refused on the same terms - and the tree keeps the name it had.
    void test_renamingAFractionKeyedMemberIsRefused()
    {
        execLua(qsl("renamedKeyTable = {[1/3] = 'fraction member value'} renamedKeyDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pMember = findVariableItem({qsl("renamedKeyTable"), qsl("0.33333333333333")});
        QVERIFY2(pMember, "the Variables view did not show the member under the name Lua gives its key");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("renamedKeyDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pMember);
        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("renamedMember"));
        selectVariable(pDecoy);

        QCOMPARE(luaMemberCount(qsl("renamedKeyTable")), 1);
        QVERIFY2(luaHolds(qsl("renamedKeyTable[1/3]"), qsl("fraction member value")), "the member did not survive the rename attempt");
        QCOMPARE(pMember->text(0), qsl("0.33333333333333"));

        execLua(qsl("renamedKeyTable = nil renamedKeyDecoy = nil"));
    }

    // The same for a table member under a string key that does not survive the
    // trip through the C string the tree names it with.
    void test_leavingAMemberWithANulInItsKeyAddsNoSecondMember()
    {
        execLua(qsl("nulKeyTable = {['before\\0after'] = 'nul member value'} nulKeyDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pMember = findVariableItem({qsl("nulKeyTable"), qsl("before")});
        QVERIFY2(pMember, "the Variables view did not show the member under the name Lua gives its key");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("nulKeyDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pMember);
        selectVariable(pDecoy);

        QCOMPARE(luaMemberCount(qsl("nulKeyTable")), 1);
        QVERIFY2(luaHolds(qsl("nulKeyTable['before\\0after']"), qsl("nul member value")), "leaving the member changed the value it was showing");

        execLua(qsl("nulKeyTable = nil nulKeyDecoy = nil"));
    }

    // A global whose own name holds a dot is not the editor's to write either:
    // the saved and hidden bookkeeping keys a member by its dotted path, so this
    // global and the member that path names are one entry to it.
    void test_editingAGlobalWithADotInItsNameLeavesOtherTablesAlone()
    {
        execLua(qsl("dotted = {} _G['dotted.global'] = 'dotted global value' dottedDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pGlobal = findVariableItem({qsl("dotted.global")});
        QVERIFY2(pGlobal, "the Variables view did not show the global");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("dottedDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pGlobal);
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("edited dotted value"));
        selectVariable(pDecoy);

        QCOMPARE(luaMemberCount(qsl("dotted")), 0);
        QVERIFY2(luaHolds(qsl("_G['dotted.global']"), qsl("dotted global value")), "the global was changed under a name that does not reach it");

        execLua(qsl("dotted = nil _G['dotted.global'] = nil dottedDecoy = nil"));
    }

    // The control: an integer key is named exactly, so this member is the
    // editor's to write - both when it is left alone and when it is edited.
    void test_anIntegerKeyedMemberIsStillEditable()
    {
        execLua(qsl("integerKeyTable = {[2] = 'integer member value'} integerKeyDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pMember = findVariableItem({qsl("integerKeyTable"), qsl("2")});
        QVERIFY2(pMember, "the Variables view did not show the member");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("integerKeyDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pMember);
        QVERIFY2(!bannerShowing(), "a variable the editor can write must not be reported as one it cannot");
        selectVariable(pDecoy);
        QCOMPARE(luaMemberCount(qsl("integerKeyTable")), 1);
        QVERIFY2(luaHolds(qsl("integerKeyTable[2]"), qsl("integer member value")), "leaving the member alone changed its value");

        selectVariable(pMember);
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("edited member value"));
        selectVariable(pDecoy);
        QCOMPARE(luaMemberCount(qsl("integerKeyTable")), 1);
        QVERIFY2(luaHolds(qsl("integerKeyTable[2]"), qsl("edited member value")), "editing the member did not reach Lua");

        execLua(qsl("integerKeyTable = nil integerKeyDecoy = nil"));
    }

    // ...and the same for a plain global, which the editor reaches without a
    // key of its own to name.
    void test_aStringKeyedGlobalIsStillEditable()
    {
        execLua(qsl("stringKeyGlobal = 'global value' stringKeyDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pGlobal = findVariableItem({qsl("stringKeyGlobal")});
        QVERIFY2(pGlobal, "the Variables view did not show the global");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("stringKeyDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pGlobal);
        QVERIFY2(!bannerShowing(), "a variable the editor can write must not be reported as one it cannot");
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("edited global value"));
        selectVariable(pDecoy);
        QVERIFY2(luaHolds(qsl("stringKeyGlobal"), qsl("edited global value")), "editing the global did not reach Lua");

        execLua(qsl("stringKeyGlobal = nil stringKeyDecoy = nil"));
    }

    // A key reaches Lua as bytes, so a quote in one is nothing the view has to
    // work around (#10114).
    void test_aMemberWhoseKeyHoldsAQuoteIsEditable()
    {
        execLua(qsl("quoteKeyTable = {} quoteKeyTable['say \"hi\"'] = 'quoted member value' quoteKeyDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pMember = findVariableItem({qsl("quoteKeyTable"), qsl("say \"hi\"")});
        QVERIFY2(pMember, "the Variables view did not show the member under the name Lua gives its key");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("quoteKeyDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pMember);
        QVERIFY2(!bannerShowing(), "a variable the editor can write must not be reported as one it cannot");
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("edited member value"));
        selectVariable(pDecoy);
        QCOMPARE(luaMemberCount(qsl("quoteKeyTable")), 1);
        QVERIFY2(luaHolds(qsl("quoteKeyTable['say \"hi\"']"), qsl("edited member value")), "editing the member did not reach Lua");

        execLua(qsl("quoteKeyTable = nil quoteKeyDecoy = nil"));
    }

    // ...and a global's name is no different, identifier or not.
    void test_aGlobalWhoseNameIsNotAnIdentifierIsEditable()
    {
        execLua(qsl("_G['a global with spaces'] = 'spaced global value' spacedDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pGlobal = findVariableItem({qsl("a global with spaces")});
        QVERIFY2(pGlobal, "the Variables view did not show the global");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("spacedDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pGlobal);
        QVERIFY2(!bannerShowing(), "a variable the editor can write must not be reported as one it cannot");
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("edited global value"));
        selectVariable(pDecoy);
        QVERIFY2(luaHolds(qsl("_G['a global with spaces']"), qsl("edited global value")), "editing the global did not reach Lua");

        execLua(qsl("_G['a global with spaces'] = nil spacedDecoy = nil"));
    }

    // Dropping an item somewhere else in the Variables view rearranges the view
    // and nothing else - the variable stays in the table Lua has it in - so the
    // view does not offer the move at all (#9958).
    void test_theVariablesTreeDoesNotOfferAMoveItCannotMake()
    {
        QCOMPARE(mpVariablesTree->dragDropMode(), QAbstractItemView::NoDragDrop);
        QVERIFY2(!mpVariablesTree->dragEnabled(), "the Variables view still lets an item be picked up, and a move it makes is not made in Lua");
        QVERIFY2(!mpVariablesTree->acceptDrops(), "the Variables view still takes drops");
        QVERIFY2(!mpVariablesTree->viewport()->acceptDrops(), "the viewport is what the window system asks about a drop, and it still says yes");

        // the other views do carry a move through to what they are showing, so
        // this must not have taken the drag away from all of them
        QTreeWidget* pTriggers = mpEditor->findChild<QTreeWidget*>(qsl("treeWidget_triggers"));
        QVERIFY2(pTriggers, "the editor has no triggers tree widget");
        QCOMPARE(pTriggers->dragDropMode(), QAbstractItemView::InternalMove);
        QVERIFY2(pTriggers->dragEnabled(), "the Triggers view lost the drag it can carry through");
    }

    // ...and a drop that arrives at the widget anyway moves nothing. Note this
    // stands on its own only so far: QDropEvent takes its source() from the drag
    // currently in flight, so a synthesised one is sourceless and QTreeWidget
    // declines to move for it whatever the drop mode is. The widget state above
    // is what stops a real drag.
    void test_aDropOnTheVariablesTreeMovesNothing()
    {
        execLua(qsl("dropTargetTable = {} droppedGlobal = 'dropped value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pTarget = findVariableItem({qsl("dropTargetTable")});
        QVERIFY2(pTarget, "the Variables view did not show the table to drop onto");
        QTreeWidgetItem* pDragged = findVariableItem({qsl("droppedGlobal")});
        QVERIFY2(pDragged, "the Variables view did not show the variable to drag");

        mpVariablesTree->expandItem(mpVariablesTree->topLevelItem(0));
        mpVariablesTree->scrollToItem(pTarget);
        const QRect targetRect = mpVariablesTree->visualItemRect(pTarget);
        QVERIFY2(!targetRect.isEmpty(), "the tree has not laid the target out, so the drop would land nowhere");

        selectVariable(pDragged);
        const QModelIndex draggedIndex = mpVariablesTree->currentIndex();
        QVERIFY2(draggedIndex.isValid(), "the tree has no model index for the variable being dragged");
        QScopedPointer<QMimeData> mimeData(mpVariablesTree->model()->mimeData({draggedIndex}));
        QVERIFY2(mimeData, "the tree gave nothing to carry in the drop");
        QDropEvent dropEvent(targetRect.center(), Qt::MoveAction, mimeData.data(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(mpVariablesTree->viewport(), &dropEvent);

        QVERIFY2(!dropEvent.isAccepted(), "the Variables view took a drop it cannot carry through to Lua");
        QCOMPARE(pTarget->childCount(), 0);
        QCOMPARE(luaMemberCount(qsl("dropTargetTable")), 0);
        QVERIFY2(luaHolds(qsl("droppedGlobal"), qsl("dropped value")), "the variable did not stay where Lua has it");

        execLua(qsl("dropTargetTable = nil droppedGlobal = nil"));
    }

    // The key type shown belongs to the variable selected, and a boolean key is
    // a key type of its own: showing the one the variable looked at before it
    // had says something untrue about this one (#9959).
    void test_aBooleanKeyedMemberNamesItsOwnKeyType()
    {
        execLua(qsl("booleanKeyTable = {[true] = 'boolean member value', [2] = 'integer member value'} booleanKeyDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pBooleanMember = findVariableItem({qsl("booleanKeyTable"), qsl("true")});
        QVERIFY2(pBooleanMember, "the Variables view did not show the member under its boolean key");
        QTreeWidgetItem* pIntegerMember = findVariableItem({qsl("booleanKeyTable"), qsl("2")});
        QVERIFY2(pIntegerMember, "the Variables view did not show the member under its integer key");
        QTreeWidgetItem* pStringKeyed = findVariableItem({qsl("booleanKeyDecoy")});
        QVERIFY2(pStringKeyed, "the Variables view did not show the string-keyed variable");

        selectVariable(pIntegerMember);
        selectVariable(pBooleanMember);
        const QString afterAnIntegerKey = keyTypeShown();

        selectVariable(pStringKeyed);
        selectVariable(pBooleanMember);
        const QString afterAStringKey = keyTypeShown();

        QCOMPARE(afterAStringKey, afterAnIntegerKey);
        QVERIFY2(afterAnIntegerKey.contains(qsl("boolean"), Qt::CaseInsensitive),
                 qPrintable(qsl("the key type shown for a boolean key was \"%1\", which does not name a boolean").arg(afterAnIntegerKey)));

        selectVariable(pStringKeyed);
        execLua(qsl("booleanKeyTable = nil booleanKeyDecoy = nil"));
    }

    // ...and what is shown for it is a description, not an instruction: leaving
    // the member alone leaves the key it is under boolean.
    void test_leavingABooleanKeyedMemberKeepsItsKey()
    {
        execLua(qsl("booleanRoundTripTable = {[true] = 'boolean member value'} booleanRoundTripDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pMember = findVariableItem({qsl("booleanRoundTripTable"), qsl("true")});
        QVERIFY2(pMember, "the Variables view did not show the member under its boolean key");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("booleanRoundTripDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pMember);
        selectVariable(pDecoy);

        QCOMPARE(luaMemberCount(qsl("booleanRoundTripTable")), 1);
        QVERIFY2(luaHolds(qsl("booleanRoundTripTable[true]"), qsl("boolean member value")), "the member did not stay under the boolean key it was read from");

        execLua(qsl("booleanRoundTripTable = nil booleanRoundTripDecoy = nil"));
    }

    // Qt's tristate cascade ticks rows the user cannot tick themselves, so a tick
    // on a table's parent reaches a table the size limit rules out - and what may
    // be saved has to be asked again rather than read off the check state
    // (#9957). The parent of an oversized table is over the limit itself, so
    // neither of them may be enrolled here.
    void test_tickingTheParentOfAnOversizedTableSavesNeitherOfThem()
    {
        execLua(qsl("bypassHolder = {small = 1, big = {}} for i = 1, 10001 do bypassHolder.big[i] = i end"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pParent = findVariableItem({qsl("bypassHolder")});
        QVERIFY2(pParent, "the Variables view did not show the holder table");
        QTreeWidgetItem* pBig = findVariableItem({qsl("bypassHolder"), qsl("big")});
        QVERIFY2(pBig, "the Variables view did not show the oversized table");

        VarUnit* pVarUnit = mpHost->getLuaInterface()->getVarUnit();
        pVarUnit->savedVars.clear();
        mpEditor->mpCurrentVarItem = nullptr; // nothing left over from an earlier test to be saved

        // the real signal path: setCheckState() cascades down and each change
        // reaches slot_variableChanged() through itemChanged
        pParent->setCheckState(0, Qt::Checked);

        QVERIFY2(!pVarUnit->savedVars.contains(qsl("bypassHolder")), "a table over the size limit was enrolled for saving by a tick on it");
        QVERIFY2(!pVarUnit->savedVars.contains(qsl("bypassHolder.big")), "the oversized table was enrolled for saving through its parent");
        QVERIFY2(pVarUnit->savedVars.contains(qsl("bypassHolder.small")), "a member that is saveable is still enrolled by the same tick");

        // ...and neither does clicking the row afterwards, which finds it ticked
        QCOMPARE(pBig->checkState(0), Qt::Checked);
        mpEditor->slot_variableSelected(pBig);
        QVERIFY2(!pVarUnit->savedVars.contains(qsl("bypassHolder.big")), "clicking a row left ticked from before enrolled the oversized table it stands for");
        QVERIFY2(!pVarUnit->savedVars.contains(qsl("bypassHolder")), "...and its parent with it");

        mpEditor->mpCurrentVarItem = nullptr;
        pVarUnit->savedVars.clear();
        execLua(qsl("bypassHolder = nil"));
        mpEditor->repopulateVars();
    }

    // The view walks the globals table with lua_next() rather than reading a
    // name out of it, and Mudlet leaves "line" and "multimatches" out of that
    // table until a script reads them. So the walk has to ask for what is still
    // owed before it starts, or the first thing anyone debugging a trigger
    // looks for is not on the list.
    void test_variablesViewShowsTheCaptureGlobalsNoScriptHasRead()
    {
        QVERIFY2(showEditorOnVariablesView(), "the script editor could not be opened on the Variables view");
        // The generic mapper reads "line" on every line, which would leave
        // nothing owed to ask for. It is not in this profile, but say so rather
        // than depend on that.
        execLua(qsl("disableTrigger('onNewLine Trigger')"));
        execLua(qsl("local id = tempRegexTrigger([[^VariablesViewLine (\\w+)$]], function() end) "
                    "feedTriggers('\\nVariablesViewLine word\\n') killTrigger(id) "
                    // rawget() would put an owed name in place, so walk the table instead
                    "local owed = {line = true, multimatches = true} "
                    "for key in next, _G do owed[key] = nil end "
                    "variablesViewOwed = tostring(owed.line == true and owed.multimatches == true)"));
        QVERIFY2(luaHolds(qsl("variablesViewOwed"), qsl("true")), "nothing was left owed, so this cannot tell whether the walk asks for it");

        mpEditor->repopulateVars();

        QVERIFY2(findVariableItem({qsl("line")}), "the Variables view did not show the line the deferral was holding");
        QVERIFY2(findVariableItem({qsl("multimatches")}), "the Variables view did not show the multimatches the deferral was holding");
        QVERIFY2(luaHolds(qsl("line"), qsl("VariablesViewLine word")), "the walk put something other than the line that was owed into the globals table");

        execLua(qsl("variablesViewOwed = nil enableTrigger('onNewLine Trigger')"));
        mpEditor->repopulateVars();
    }

    // The type a typed value is written back as was decided with toInt(), which
    // reads "2.71" as no number at all, so editing a decimal turned it into a
    // string (#9422).
    void test_editingADecimalValueKeepsItANumber()
    {
        execLua(qsl("decimalGlobal = 3.14 decimalDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pGlobal = findVariableItem({qsl("decimalGlobal")});
        QVERIFY2(pGlobal, "the Variables view did not show the global");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("decimalDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pGlobal);
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("2.71"));
        selectVariable(pDecoy);

        // neither of these catches the bug alone: the seed was already a number,
        // and luaHolds() reads a number as happily as the string it turned into
        QCOMPARE(luaTypeOf(qsl("decimalGlobal")), qsl("number"));
        QVERIFY2(luaHolds(qsl("decimalGlobal"), qsl("2.71")), "the edited value did not reach Lua as the number that was typed");

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("decimalGlobal = nil decimalDecoy = nil"));
        mpEditor->repopulateVars();
    }

    // Asking for a boolean value gets one: the combobox entry used to carry the
    // number type, which no "true" agrees with, so the value fell through to a
    // string (#1591).
    void test_choosingTheBooleanValueTypeStoresABoolean()
    {
        execLua(qsl("booleanTypeGlobal = 'not a boolean yet' booleanTypeDecoy = 'decoy value'"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pGlobal = findVariableItem({qsl("booleanTypeGlobal")});
        QVERIFY2(pGlobal, "the Variables view did not show the global");
        QTreeWidgetItem* pDecoy = findVariableItem({qsl("booleanTypeDecoy")});
        QVERIFY2(pDecoy, "the Variables view did not show the variable to click away to");

        selectVariable(pGlobal);
        auto* pValueType = mpEditor->mpVarsMainArea->comboBox_variable_value_type;
        const int booleanRow = pValueType->findText(dlgVarsMainArea::tr("boolean"));
        QVERIFY2(booleanRow >= 0, "the value type combobox does not offer a boolean");
        // if the entry ever went back to Auto-Type, a typed "true" would still
        // land as a boolean and the check below would not notice
        QCOMPARE(pValueType->itemData(booleanRow).toInt(), LUA_TBOOLEAN);
        pValueType->setCurrentIndex(booleanRow);
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("true"));
        selectVariable(pDecoy);

        QCOMPARE(luaTypeOf(qsl("booleanTypeGlobal")), qsl("boolean"));
        QVERIFY2(luaHolds(qsl("tostring(booleanTypeGlobal)"), qsl("true")), "the boolean that reached Lua is not the one that was typed");

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("booleanTypeGlobal = nil booleanTypeDecoy = nil"));
        mpEditor->repopulateVars();
    }

    // A variable added while a table is selected belongs to that table in the
    // tree the profile writer walks, or it is saved beside the table instead of
    // inside it (#9285).
    void test_aVariableAddedInsideATableHangsOffThatTable()
    {
        execLua(qsl("nestingHolder = {existing = 'existing value'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("nestingHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table to add into");
        VarUnit* pVarUnit = mpHost->getLuaInterface()->getVarUnit();
        TVar* pHolderVar = mpEditor->treeWidget_variables->variableForRow(pVarUnit, pHolder);
        QVERIFY2(pHolderVar, "the Variables view has no variable behind the table's row");

        selectVariable(pHolder);
        mpEditor->addVar(false);

        const QString addedName = dlgTriggerEditor::tr("variable_name");
        QVERIFY2(childNames(pHolderVar).contains(addedName), "the new variable was not attached to the table it was added into");
        QVERIFY2(!childNames(pVarUnit->getBase()).contains(addedName), "the new variable was attached to the root of the variable tree as well");

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("nestingHolder = nil"));
        mpEditor->repopulateVars();
    }

    // A variable added but not yet saved belongs to no table, so its row is all
    // that owns it. These only fail under LeakSanitizer, which the ASan CI build
    // runs this test with (#10579).
    void test_anUnsavedNewVariableIsFreedWhenTheViewIsRebuilt()
    {
        mpEditor->repopulateVars();
        VarUnit* pVarUnit = mpHost->getLuaInterface()->getVarUnit();
        auto* pItem = new QTreeWidgetItem(mpEditor->mpVarBaseItem, QStringList{qsl("unsavedNewVariable")});
        mpEditor->treeWidget_variables->setNewVariableForRow(pVarUnit, pItem, std::make_unique<TVar>(pVarUnit->getBase()));
        QVERIFY(mpEditor->treeWidget_variables->newVariableForRow(pVarUnit, pItem));

        mpEditor->repopulateVars();
    }

    void test_anUnsavedNewVariableInADeletedTableIsFreed()
    {
        execLua(qsl("unsavedNewVariableHolder = {existing = 'existing value'}"));
        mpEditor->repopulateVars();
        VarUnit* pVarUnit = mpHost->getLuaInterface()->getVarUnit();
        QTreeWidgetItem* pHolder = findVariableItem({qsl("unsavedNewVariableHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table to add into");
        TVar* pHolderVar = mpEditor->treeWidget_variables->variableForRow(pVarUnit, pHolder);
        QVERIFY2(pHolderVar, "the Variables view has no variable behind the table's row");
        auto* pChild = new QTreeWidgetItem(pHolder, QStringList{qsl("unsavedNewMember")});
        mpEditor->treeWidget_variables->setNewVariableForRow(pVarUnit, pChild, std::make_unique<TVar>(pHolderVar));

        mpEditor->mpCurrentVarItem = nullptr;
        mpVariablesTree->clearSelection();
        pHolder->setSelected(true);
        mpEditor->delete_variable();
        QCOMPARE(luaTypeOf(qsl("unsavedNewVariableHolder")), qsl("nil"));

        mpEditor->repopulateVars();
    }

    void test_aReplacedUnsavedNewVariableIsFreed()
    {
        mpEditor->repopulateVars();
        VarUnit* pVarUnit = mpHost->getLuaInterface()->getVarUnit();
        auto* pItem = new QTreeWidgetItem(mpEditor->mpVarBaseItem, QStringList{qsl("replacedNewVariable")});
        mpEditor->treeWidget_variables->setNewVariableForRow(pVarUnit, pItem, std::make_unique<TVar>(pVarUnit->getBase()));
        auto replacement = std::make_unique<TVar>(pVarUnit->getBase());
        TVar* pReplacement = replacement.get();
        mpEditor->treeWidget_variables->setNewVariableForRow(pVarUnit, pItem, std::move(replacement));
        QCOMPARE(mpEditor->treeWidget_variables->newVariableForRow(pVarUnit, pItem), pReplacement);

        mpEditor->repopulateVars();
    }

    // The Lua that saving a new variable runs can rebuild the variable tree, and
    // the rows' pending variables go with the old tree. Parentless, so it hangs
    // off the rebuilt base rather than off the one the rebuild freed.
    void test_aNewVariableIsKeptWhenItsSaveRebuildsTheTree()
    {
        mpEditor->repopulateVars();
        QTreeWidgetItem* pItem = addPendingVariableRow(qsl("rebuiltDuringSave"));
        VarUnit* pVarUnit = mpHost->getLuaInterface()->getVarUnit();
        const quint64 generationBefore = pVarUnit->treeGeneration();
        pauseWhenLuaSets(qsl("rebuiltDuringSave"));
        QTimer::singleShot(50ms, mpHost, [this]() {
            mpHost->getLuaInterface()->getVars(false);
        });

        mpEditor->saveVar();

        execLua(qsl("setmetatable(_G, nil)"));
        QVERIFY2(pVarUnit->treeGeneration() != generationBefore, "the variable tree was not rebuilt while the save ran");
        QCOMPARE(luaTypeOf(qsl("rebuiltDuringSave")), qsl("string"));
        TVar* pSaved = mpEditor->treeWidget_variables->variableForRow(pVarUnit, pItem);
        QVERIFY2(pSaved, "the saved variable's row stands for nothing");
        QCOMPARE(pSaved->getName(), qsl("rebuiltDuringSave"));

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("rebuiltDuringSave = nil"));
        mpEditor->repopulateVars();
    }

    void test_aNewVariableIsKeptWhenAnotherIsAddedDuringItsSave()
    {
        mpEditor->repopulateVars();
        QTreeWidgetItem* pItem = addPendingVariableRow(qsl("savedBesideAnAdd"));
        VarUnit* pVarUnit = mpHost->getLuaInterface()->getVarUnit();
        const quint64 generationBefore = pVarUnit->treeGeneration();
        const int rowsBefore = mpEditor->mpVarBaseItem->childCount();
        pauseWhenLuaSets(qsl("savedBesideAnAdd"));
        QTimer::singleShot(50ms, mpHost, [this]() {
            mpHost->getLuaInterface()->getVars(false);
        });
        QTimer::singleShot(100ms, mpEditor, [this]() {
            mpEditor->addVar(false);
        });

        mpEditor->saveVar();

        execLua(qsl("setmetatable(_G, nil)"));
        QVERIFY2(pVarUnit->treeGeneration() != generationBefore, "the variable tree was not rebuilt while the save ran");
        QCOMPARE(mpEditor->mpVarBaseItem->childCount(), rowsBefore + 1);
        QCOMPARE(luaTypeOf(qsl("savedBesideAnAdd")), qsl("string"));
        TVar* pSaved = mpEditor->treeWidget_variables->variableForRow(pVarUnit, pItem);
        QVERIFY2(pSaved, "the saved variable's row stands for nothing");
        QCOMPARE(pSaved->getName(), qsl("savedBesideAnAdd"));

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("savedBesideAnAdd = nil variable_name = nil"));
    }

    // A full rebuild sorts the rows by name, so naming a new row has to put it
    // where that rebuild would, not leave it where it was added
    void test_aNewVariableIsSortedIntoPlaceOnceNamed()
    {
        execLua(qsl("sortedHolder = {alpha = 'a', gamma = 'g'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("sortedHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table to add into");
        selectVariable(pHolder);
        pHolder->setExpanded(true);
        mpEditor->addVar(false);
        QTreeWidgetItem* pAdded = mpEditor->treeWidget_variables->currentItem();
        QVERIFY2(pAdded && pAdded->parent() == pHolder, "the new variable was not added inside the selected table");

        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("beta"));
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("b"));
        QTreeWidgetItem* pAlpha = findVariableItem({qsl("sortedHolder"), qsl("alpha")});
        QVERIFY(pAlpha);
        selectVariable(pAlpha);

        QStringList shown;
        for (int i = 0; i < pHolder->childCount(); ++i) {
            shown << pHolder->child(i)->text(0);
        }
        QCOMPARE(shown, QStringList({qsl("alpha"), qsl("beta"), qsl("gamma")}));
        QVERIFY2(luaHolds(qsl("sortedHolder.beta"), qsl("b")), "the new variable did not reach Lua");
        QCOMPARE(mpEditor->treeWidget_variables->currentItem(), pAlpha);

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("sortedHolder = nil"));
        mpEditor->repopulateVars();
    }

    // Save Variable saves the row that is still current, so moving it must
    // leave it current and showing in the form
    void test_savingANewVariableKeepsItCurrentInItsSortedPlace()
    {
        execLua(qsl("savedHolder = {alpha = 'a', gamma = 'g'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("savedHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table to add into");
        selectVariable(pHolder);
        pHolder->setExpanded(true);
        mpEditor->addVar(false);
        QTreeWidgetItem* pAdded = mpEditor->treeWidget_variables->currentItem();
        QVERIFY2(pAdded && pAdded->parent() == pHolder, "the new variable was not added inside the selected table");

        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("beta"));
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("b"));
        mpEditor->saveVar();

        QCOMPARE(rowNames(pHolder), QStringList({qsl("alpha"), qsl("beta"), qsl("gamma")}));
        QCOMPARE(mpEditor->treeWidget_variables->currentItem(), pAdded);
        QCOMPARE(mpEditor->mpVarsMainArea->lineEdit_var_name->text(), qsl("beta"));
        QVERIFY2(luaHolds(qsl("savedHolder.beta"), qsl("b")), "the new variable did not reach Lua");
        QVERIFY2(luaHolds(qsl("savedHolder.alpha"), qsl("a")) && luaHolds(qsl("savedHolder.gamma"), qsl("g")), "saving the moved row changed one of its siblings");

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("savedHolder = nil"));
        mpEditor->repopulateVars();
    }

    // A renamed row that sorts further down lands before the first sibling
    // that sorts after it, not past it
    void test_aRenamedVariableMovesDownIntoPlace()
    {
        execLua(qsl("renamedHolder = {alpha = 'a', delta = 'd', gamma = 'g'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("renamedHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table holding the row to rename");
        pHolder->setExpanded(true);
        QTreeWidgetItem* pAlpha = findVariableItem({qsl("renamedHolder"), qsl("alpha")});
        QVERIFY(pAlpha);
        selectVariable(pAlpha);
        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("epsilon"));
        mpEditor->saveVar();

        QCOMPARE(rowNames(pHolder), QStringList({qsl("delta"), qsl("epsilon"), qsl("gamma")}));
        QVERIFY2(luaHolds(qsl("renamedHolder.epsilon"), qsl("a")), "the renamed variable did not reach Lua under its new name");
        QVERIFY2(luaHolds(qsl("tostring(renamedHolder.alpha)"), qsl("nil")), "the renamed variable is still in Lua under its old name");

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("renamedHolder = nil"));
        mpEditor->repopulateVars();
    }

    // Moving a row takes its whole subtree out of the view and back, and the
    // view forgets what it had expanded in there
    void test_aMovedTableKeepsItsRowsExpanded()
    {
        execLua(qsl("expandHolder = {alpha = {inner = {deepest = 'x'}}, mid = 'm'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("expandHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table holding the table to rename");
        pHolder->setExpanded(true);
        QTreeWidgetItem* pAlpha = findVariableItem({qsl("expandHolder"), qsl("alpha")});
        QVERIFY(pAlpha);
        pAlpha->setExpanded(true);
        QTreeWidgetItem* pInner = findVariableItem({qsl("expandHolder"), qsl("alpha"), qsl("inner")});
        QVERIFY(pInner);
        pInner->setExpanded(true);

        selectVariable(pAlpha);
        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("zeta"));
        mpEditor->saveVar();

        QCOMPARE(rowNames(pHolder), QStringList({qsl("mid"), qsl("zeta")}));
        QVERIFY2(pAlpha->isExpanded(), "the renamed table was collapsed by its move");
        QVERIFY2(pInner->isExpanded(), "the table inside the renamed one was collapsed by its move");

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("expandHolder = nil"));
        mpEditor->repopulateVars();
    }

    // Clicking a row inside a renamed table saves the table first, which moves
    // it along with the row just clicked
    void test_clickingIntoARenamedTableKeepsTheClickedRowCurrent()
    {
        execLua(qsl("clickHolder = {alpha = {inner = 'i'}, mid = 'm'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("clickHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table holding the table to rename");
        pHolder->setExpanded(true);
        QTreeWidgetItem* pAlpha = findVariableItem({qsl("clickHolder"), qsl("alpha")});
        QVERIFY(pAlpha);
        pAlpha->setExpanded(true);
        QTreeWidgetItem* pInner = findVariableItem({qsl("clickHolder"), qsl("alpha"), qsl("inner")});
        QVERIFY(pInner);

        selectVariable(pAlpha);
        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("zeta"));
        selectVariable(pInner);

        QCOMPARE(rowNames(pHolder), QStringList({qsl("mid"), qsl("zeta")}));
        QCOMPARE(mpEditor->treeWidget_variables->currentItem(), pInner);
        QCOMPARE(mpEditor->mpVarsMainArea->lineEdit_var_name->text(), qsl("inner"));

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("clickHolder = nil"));
        mpEditor->repopulateVars();
    }

    // Ctrl+clicking a second row saves a renamed table, whose move takes it
    // and its rows out of the view's selection
    void test_ctrlClickingPastARenamedTableKeepsItsRowsSelected()
    {
        execLua(qsl("multiHolder = {alpha = {inner = 'i'}, mid = 'm'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("multiHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table holding the table to rename");
        pHolder->setExpanded(true);
        QTreeWidgetItem* pAlpha = findVariableItem({qsl("multiHolder"), qsl("alpha")});
        QVERIFY(pAlpha);
        pAlpha->setExpanded(true);
        QTreeWidgetItem* pInner = findVariableItem({qsl("multiHolder"), qsl("alpha"), qsl("inner")});
        QVERIFY(pInner);
        QTreeWidgetItem* pMid = findVariableItem({qsl("multiHolder"), qsl("mid")});
        QVERIFY(pMid);

        selectVariable(pAlpha);
        pInner->setSelected(true);
        // Named after the selection, which fills the form in again as it changes
        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("zeta"));
        mpVariablesTree->setCurrentItem(pMid, 0, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        mpEditor->slot_variableSelected(pMid);

        QCOMPARE(rowNames(pHolder), QStringList({qsl("mid"), qsl("zeta")}));
        QCOMPARE(mpVariablesTree->currentItem(), pMid);
        QVERIFY2(pAlpha->isSelected(), "the renamed table dropped out of the selection when it moved");
        QVERIFY2(pInner->isSelected(), "the row inside the renamed table dropped out of the selection when it moved");
        QVERIFY2(pMid->isSelected(), "the row ctrl+clicked to is not selected");

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("multiHolder = nil"));
        mpEditor->repopulateVars();
    }

    // Names such as "1" and "01" sort alike, so a row saved on the way past one
    // of them is already in its place beside the other
    void test_clickingPastRowsThatSortAlikeLeavesThemInPlace()
    {
        execLua(qsl("alikeHolder = {['01'] = 'x', ['1'] = 'y', b = 'b'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("alikeHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table holding the rows to click through");
        pHolder->setExpanded(true);
        const QStringList shown = rowNames(pHolder);
        QCOMPARE(shown.size(), 3);

        selectVariable(pHolder->child(0));
        selectVariable(pHolder->child(1));
        QCOMPARE(rowNames(pHolder), shown);
        selectVariable(pHolder->child(2));
        QCOMPARE(rowNames(pHolder), shown);

        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("alikeHolder = nil"));
        mpEditor->repopulateVars();
    }

    // A press that selected the row being ticked would save the row left, and
    // that one's move into place slides a different row under the cursor
    void test_tickingARowWhileARenameIsPendingTicksThatRow()
    {
        // the view ignores presses while it animates an expansion
        const bool wasAnimated = mpVariablesTree->isAnimated();
        mpVariablesTree->setAnimated(false);
        execLua(qsl("tickHolder = {b = 'b', c = 'c', d = 'd'}"));
        mpEditor->repopulateVars();
        VarUnit* pVarUnit = mpHost->getLuaInterface()->getVarUnit();
        pVarUnit->savedVars.clear();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("tickHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table holding the row to tick");
        pHolder->setExpanded(true);
        QTreeWidgetItem* pB = findVariableItem({qsl("tickHolder"), qsl("b")});
        QTreeWidgetItem* pC = findVariableItem({qsl("tickHolder"), qsl("c")});
        QTreeWidgetItem* pD = findVariableItem({qsl("tickHolder"), qsl("d")});
        QVERIFY(pB && pC && pD);
        selectVariable(pD);
        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("a0"));

        const QPoint corner = saveBoxCorner(pC);
        QCOMPARE(mpVariablesTree->itemAt(corner), pC);
        QTest::mousePress(mpVariablesTree->viewport(), Qt::LeftButton, {}, corner);
        QTest::mouseRelease(mpVariablesTree->viewport(), Qt::LeftButton, {}, corner);

        QCOMPARE(pC->checkState(0), Qt::Checked);
        // b's box reads ticked too, as b goes into the save along with its table, but only the row pressed has an entry
        QVERIFY2(!pVarUnit->savedVars.contains(qsl("tickHolder.b")), "the row that slid under the cursor was enrolled for saving");
        QVERIFY2(pVarUnit->savedVars.contains(qsl("tickHolder.c")), "the row ticked was not enrolled for saving");

        mpVariablesTree->setAnimated(wasAnimated);
        mpEditor->mpCurrentVarItem = nullptr;
        pVarUnit->savedVars.clear();
        execLua(qsl("tickHolder = nil"));
        mpEditor->repopulateVars();
    }

    // A press on the save box also makes the row current, so a rename pending on the row left is saved rather than lost
    void test_aPressOnARowsSaveBoxIsNotADragOrAClickOnTheRow()
    {
        const bool wasAnimated = mpVariablesTree->isAnimated();
        mpVariablesTree->setAnimated(false);
        // The function keeps the other members out of the save, so each press shows on c's own box
        execLua(qsl("dragHolder = {b = 'b', c = 'c', d = 'd', run = function() end}"));
        mpEditor->repopulateVars();
        VarUnit* pVarUnit = mpHost->getLuaInterface()->getVarUnit();
        pVarUnit->savedVars.clear();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("dragHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table holding the rows");
        pHolder->setExpanded(true);
        QTreeWidgetItem* pC = findVariableItem({qsl("dragHolder"), qsl("c")});
        QTreeWidgetItem* pD = findVariableItem({qsl("dragHolder"), qsl("d")});
        QVERIFY(pC && pD);
        // a real click, so the view remembers a press on d that a later drag could start from
        mpVariablesTree->scrollToItem(pD);
        QTest::qWait(50ms);
        QTest::mouseClick(mpVariablesTree->viewport(), Qt::LeftButton, {}, mpVariablesTree->visualItemRect(pD).center());
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        QCOMPARE(mpVariablesTree->currentItem(), pD);
        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("a0"));

        const QPoint corner = saveBoxCorner(pC);
        QTest::mousePress(mpVariablesTree->viewport(), Qt::LeftButton, {}, corner);
        QTest::mouseMove(mpVariablesTree->viewport(), corner + QPoint(1, 1));
        QTest::mouseRelease(mpVariablesTree->viewport(), Qt::LeftButton, {}, corner + QPoint(1, 1));

        QCOMPARE(pC->checkState(0), Qt::Checked);
        QCOMPARE(mpVariablesTree->selectedItems(), QList<QTreeWidgetItem*>{pC});
        QCOMPARE(mpEditor->mpVarsMainArea->lineEdit_var_name->text(), qsl("c"));
        QCOMPARE(rowNames(pHolder), (QStringList{qsl("a0"), qsl("b"), qsl("c"), qsl("run")}));

        // The rename moved the rows, so the box is looked for again
        QSignalSpy clickSpy(mpVariablesTree, &QTreeWidget::itemClicked);
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        const QPoint cornerNow = saveBoxCorner(pC);
        QTest::mousePress(mpVariablesTree->viewport(), Qt::LeftButton, {}, cornerNow);
        const QPoint cText(mpVariablesTree->visualItemRect(pC).center().x(), cornerNow.y());
        QTest::mouseMove(mpVariablesTree->viewport(), cText);
        QTest::mouseRelease(mpVariablesTree->viewport(), Qt::LeftButton, {}, cText);

        // Released on the row's text: the delegate keeps the whole press, so the box flips once and the row gets no click
        QCOMPARE(pC->checkState(0), Qt::Unchecked);
        QCOMPARE(clickSpy.count(), 0);
        QCOMPARE(mpVariablesTree->selectedItems(), QList<QTreeWidgetItem*>{pC});
        QCOMPARE(mpVariablesTree->currentItem(), pC);
        QCOMPARE(rowNames(pHolder), (QStringList{qsl("a0"), qsl("b"), qsl("c"), qsl("run")}));

        mpVariablesTree->setAnimated(wasAnimated);
        mpEditor->mpCurrentVarItem = nullptr;
        pVarUnit->savedVars.clear();
        execLua(qsl("dragHolder = nil"));
        mpEditor->repopulateVars();
    }

    void test_rightClickingARowsSaveBoxSelectsThatRow()
    {
        const bool wasAnimated = mpVariablesTree->isAnimated();
        mpVariablesTree->setAnimated(false);
        execLua(qsl("rightHolder = {b = 'b', c = 'c', d = 'd'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("rightHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table holding the rows");
        pHolder->setExpanded(true);
        QTreeWidgetItem* pC = findVariableItem({qsl("rightHolder"), qsl("c")});
        QTreeWidgetItem* pD = findVariableItem({qsl("rightHolder"), qsl("d")});
        QVERIFY(pC && pD);
        selectVariable(pD);

        const QPoint corner = saveBoxCorner(pC);
        QTest::mousePress(mpVariablesTree->viewport(), Qt::RightButton, {}, corner);
        QTest::mouseRelease(mpVariablesTree->viewport(), Qt::RightButton, {}, corner);
        QCOMPARE(mpVariablesTree->selectedItems(), QList<QTreeWidgetItem*>{pC});

        // what the context menu's Delete runs on
        QVERIFY(mpVariablesTree->actions().contains(mpEditor->mDeleteItem));
        mpEditor->mDeleteItem->trigger();
        QCOMPARE(luaTypeOf(qsl("rightHolder.c")), qsl("nil"));
        QCOMPARE(luaTypeOf(qsl("rightHolder.d")), qsl("string"));

        mpVariablesTree->setAnimated(wasAnimated);
        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("rightHolder = nil"));
        mpEditor->repopulateVars();
    }

    void test_clickingTheSaveBoxOfARowThatCannotBeSavedSelectsIt()
    {
        const bool wasAnimated = mpVariablesTree->isAnimated();
        mpVariablesTree->setAnimated(false);
        execLua(qsl("unsavableHolder = {a = 'a', f = function() end, g = 'g'}"));
        mpEditor->repopulateVars();

        QTreeWidgetItem* pHolder = findVariableItem({qsl("unsavableHolder")});
        QVERIFY2(pHolder, "the Variables view did not show the table holding the rows");
        pHolder->setExpanded(true);
        QTreeWidgetItem* pA = findVariableItem({qsl("unsavableHolder"), qsl("a")});
        QTreeWidgetItem* pF = findVariableItem({qsl("unsavableHolder"), qsl("f")});
        QVERIFY(pA && pF);
        QVERIFY2(!(pF->flags() & Qt::ItemIsUserCheckable), "a function value was offered for saving, so this row does not show an unsavable one");
        QVERIFY(pHolder->indexOfChild(pF) != 0);
        selectVariable(pA);

        QTest::mouseClick(mpVariablesTree->viewport(), Qt::LeftButton, {}, saveBoxCorner(pF));
        QCOMPARE(mpVariablesTree->currentItem(), pF);
        QCOMPARE(mpEditor->mpVarsMainArea->lineEdit_var_name->text(), qsl("f"));

        mpVariablesTree->setAnimated(wasAnimated);
        mpEditor->mpCurrentVarItem = nullptr;
        execLua(qsl("unsavableHolder = nil"));
        mpEditor->repopulateVars();
    }

private:
    // A selected, named row holding a new variable not yet saved, as addVar() leaves one
    QTreeWidgetItem* addPendingVariableRow(const QString& name)
    {
        VarUnit* pVarUnit = mpHost->getLuaInterface()->getVarUnit();
        auto* pItem = new QTreeWidgetItem(mpEditor->mpVarBaseItem, QStringList{name});
        mpEditor->treeWidget_variables->setNewVariableForRow(pVarUnit, pItem, std::make_unique<TVar>());
        mpEditor->mpCurrentVarItem = pItem;
        mpVariablesTree->setCurrentItem(pItem);
        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(name);
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("saved value"));
        return pItem;
    }

    // Runs the event loop from inside Lua's write of the global, as a script's
    // __newindex can, so that timers fire while the editor is mid-save
    void pauseWhenLuaSets(const QString& name)
    {
        execLua(qsl("setmetatable(_G, {__newindex = function(t, k, v) rawset(t, k, v) if k == '%1' then waitForEvent('neverRaised', 300) end end})").arg(name));
    }

    // VariableTreeDelegate answers a press anywhere inside the check box it draws the save box as
    QPoint saveBoxCorner(QTreeWidgetItem* pItem)
    {
        mpVariablesTree->scrollToItem(pItem);
        QCoreApplication::processEvents();
        auto* pDelegate = qobject_cast<uiDesign::VariableTreeDelegate*>(mpVariablesTree->itemDelegate());
        if (!pDelegate) {
            qWarning() << "saveBoxCorner(): the Variables tree is not drawn by its delegate";
            return {};
        }
        const auto keptBoxOf = [this, pDelegate](QTreeWidgetItem* pRow) {
            const QModelIndex index = mpVariablesTree->indexFromItem(pRow);
            return pDelegate->dotHitRect(pDelegate->rowOption(index), index);
        };
        QRect tickArea = keptBoxOf(pItem);
        // A row the profile cannot keep has no box, so the press goes where
        // a sibling's is drawn
        for (int i = 0; tickArea.isNull() && pItem->parent() && i < pItem->parent()->childCount(); ++i) {
            QTreeWidgetItem* pSibling = pItem->parent()->child(i);
            const QRect box = keptBoxOf(pSibling);
            if (!box.isNull()) {
                const int rowOffset = mpVariablesTree->visualItemRect(pItem).top() - mpVariablesTree->visualItemRect(pSibling).top();
                tickArea = box.translated(0, rowOffset);
            }
        }
        const QPoint corner(tickArea.left() + 1, tickArea.top() + 2);
        if (mpVariablesTree->itemAt(corner) != pItem) {
            qWarning() << "saveBoxCorner(): the point found is not on the row asked for";
        }
        return corner;
    }

    static QStringList rowNames(const QTreeWidgetItem* pParent)
    {
        QStringList names;
        for (int i = 0; i < pParent->childCount(); ++i) {
            names << pParent->child(i)->text(0);
        }
        return names;
    }

    QString keyTypeShown() const { return mpEditor->mpVarsMainArea->comboBox_variable_key_type->currentText(); }

    QStringList childNames(TVar* pVar) const
    {
        QStringList names;
        const QList<TVar*> children = pVar->getChildren(false);
        for (TVar* pChild : children) {
            names << pChild->getName();
        }
        return names;
    }

    QString luaTypeOf(const QString& expression)
    {
        lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
        const QString code = qsl("return type(%1)").arg(expression);
        if (luaL_dostring(L, code.toUtf8().constData()) != 0) {
            qWarning().noquote().nospace() << "luaTypeOf() could not run \"" << code << "\": " << lua_tostring(L, -1);
            lua_pop(L, 1);
            return QString();
        }
        const QString type = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        return type;
    }

    void execLua(const QString& code)
    {
        lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
        QCOMPARE(luaL_dostring(L, code.toUtf8().constData()), 0);
    }

    // How many keys the table has, so that a member the editor added beside the
    // real one is caught whatever it was named.
    int luaMemberCount(const QString& tableName)
    {
        lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
        const QString code = qsl("local n = 0 for _ in pairs(%1) do n = n + 1 end return n").arg(tableName);
        if (luaL_dostring(L, code.toUtf8().constData()) != 0) {
            lua_pop(L, 1);
            return -1;
        }
        const int count = static_cast<int>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        return count;
    }

    bool luaHolds(const QString& expression, const QString& value)
    {
        lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
        const QString code = qsl("return %1").arg(expression);
        if (luaL_dostring(L, code.toUtf8().constData()) != 0) {
            // otherwise a typo in the expression reads as a product bug
            qWarning().noquote().nospace() << "luaHolds() could not run \"" << code << "\": " << lua_tostring(L, -1);
            lua_pop(L, 1);
            return false;
        }
        const bool held = lua_isstring(L, -1) && QString::fromUtf8(lua_tostring(L, -1)) == value;
        lua_pop(L, 1);
        return held;
    }

    bool bannerShowing() const { return !mpEditor->mpSystemMessageArea->isHidden(); }

    QString bannerText() const { return mpEditor->mpSystemMessageArea->notificationAreaMessageBox->text(); }

    QTreeWidgetItem* findVariableItem(const QStringList& namePath)
    {
        QTreeWidgetItem* pItem = mpVariablesTree->topLevelItem(0);
        for (const QString& name : namePath) {
            QTreeWidgetItem* pNext = nullptr;
            for (int i = 0; pItem && i < pItem->childCount(); ++i) {
                if (pItem->child(i)->text(0) == name) {
                    pNext = pItem->child(i);
                    break;
                }
            }
            if (!pNext) {
                return nullptr;
            }
            pItem = pNext;
        }
        return pItem;
    }

    // What clicking an item in the Variables view does, which is also what saves
    // whatever was selected before it. Both calls are deliberate: setting the
    // current item already reaches slot_variableSelected() through
    // itemSelectionChanged, and the explicit call stands in for the itemClicked
    // that follows on the mouse release.
    void selectVariable(QTreeWidgetItem* pItem)
    {
        mpVariablesTree->setCurrentItem(pItem);
        mpEditor->slot_variableSelected(pItem);
    }

    // Returns false rather than asserting: QVERIFY expands to a bare return,
    // which would leave the caller to dereference a null editor.
    bool showEditorOnVariablesView()
    {
        if (!mpEditor) {
            mudlet::self()->slot_showScriptDialog();
            QTest::qWait(100ms);
            mpEditor = HostDialogs::of(mpHost).mpEditorDialog;
            if (!mpEditor) {
                return false;
            }
        }
        mpEditor->slot_showVariables();
        QTest::qWait(50ms);
        return true;
    }

    void startProfile(const QString& hostname, const QString& address, const QString& port)
    {
        auto host = TestProfile::create(hostname, address, port);
        if (!host) {
            QFAIL("No active host available for the test.");
        }

        QSignalSpy spy2(&(host->mTelnet), &cTelnet::signal_connected);
        if (!spy2.wait(1s)) {
            QFAIL("Could not connect with the host.");
        }
    }

    void deleteProfileDirectory(const QString& profileName)
    {
        const QString path = MudletApp::getMudletPath(enums::profileHomePath, profileName);
        QDir dir(path);

        if (!dir.exists()) {
            return;
        }
        dir.removeRecursively();
    }
};

#include "VariableEditorWriteBackTest.moc"
MUDLET_GROUPED_TEST_MAIN(VariableEditorWriteBackTest)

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
 * A profile's triggers, aliases, scripts, timers, keys and buttons, its packages, error console, key bindings and
 * Lua variables, as THeadlessSession reads and edits them for an app with its own script editor. Each write is
 * checked against the profile's own units and Lua, which are what the GUI's editor changes too.
 *
 * Run with: ctest -R HeadlessSessionScriptsTest -V
 */

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "ActionUnit.h"
#include "AliasUnit.h"
#include "Host.h"
#include "HostManager.h"
#include "KeyUnit.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ScriptUnit.h"
#include "TAction.h"
#include "TAlias.h"
#include "THeadlessSession.h"
#include "TKey.h"
#include "TLuaInterpreter.h"
#include "TScript.h"
#include "TTimer.h"
#include "TTrigger.h"
#include "TimerUnit.h"
#include "TriggerUnit.h"

#include "GroupedTest.h"

using Kind = THeadlessSession::ScriptItemKind;

class HeadlessSessionScriptsTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;

    // packages: the TriggerPackage, ScriptPackage and the like the profile's save holds
    static bool writeProfile(const QString& name, const QString& packages = QString())
    {
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, name);
        if (!QDir().mkpath(saveFolder)) {
            return false;
        }
        QFile saveFile(qsl("%1/2020-01-01#00-00-00.xml").arg(saveFolder));
        if (!saveFile.open(QIODevice::WriteOnly)) {
            return false;
        }
        saveFile.write(qsl(R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
<HostPackage><Host></Host></HostPackage>
%1
</MudletPackage>
)")
                               .arg(packages)
                               .toUtf8());
        return true;
    }

    static bool writeFile(const QString& path, const QByteArray& contents)
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
    }

    static QByteArray readFile(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    static QString luaGlobalString(THeadlessSession& session, const char* name)
    {
        lua_State* L = session.host()->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, name);
        const QString value = lua_isstring(L, -1) ? QString::fromUtf8(lua_tostring(L, -1)) : QString();
        lua_pop(L, 1);
        return value;
    }

    static std::optional<THeadlessSession::ScriptItemNode> node(THeadlessSession& session, const Kind kind, const int id)
    {
        for (const auto& item : session.scriptItems(kind)) {
            if (item.id == id) {
                return item;
            }
        }
        return std::nullopt;
    }

    static int idNamed(THeadlessSession& session, const Kind kind, const QString& name)
    {
        for (const auto& item : session.scriptItems(kind)) {
            if (item.name == name) {
                return item.id;
            }
        }
        return 0;
    }

    static QList<int> ids(THeadlessSession& session, const Kind kind)
    {
        QList<int> result;
        for (const auto& item : session.scriptItems(kind)) {
            result << item.id;
        }
        return result;
    }

    static QVariantMap pattern(const QString& text, const QString& type) { return {{qsl("text"), text}, {qsl("type"), type}}; }

    // keyBindingsChanged is worked out as the event loop is about to wait, which QTRY's polling never has it do
    static bool waitForSignals(QSignalSpy& spy, const qsizetype count)
    {
        while (spy.size() < count) {
            if (!spy.wait(5000)) {
                return false;
            }
        }
        return spy.size() == count;
    }

    static QString startEmpty(THeadlessSession& session, const QString& name, const QString& packages = QString())
    {
        if (!writeProfile(name, packages)) {
            return qsl("the profile could not be written");
        }
        const auto result = session.start({.profile = name, .connect = false});
        return result == THeadlessSession::StartResult::started ? QString() : qsl("start gave %1").arg(static_cast<int>(result));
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
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        QVERIFY2(!HostManager::self(), "A profile pool already exists, so a session cannot make its own.");
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    // As the editor's add and first save: switched on but not running until saved, then running once it compiled
    void test_aNewTriggerRunsFromItsFirstSave()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts New Trigger"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        TriggerUnit* pUnit = session.host()->getTriggerUnit();

        const int id = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("greeting"));
        QVERIFY2(id, qPrintable(session.errorString()));
        TTrigger* pTrigger = pUnit->getTrigger(id);
        QVERIFY(pTrigger);
        QVERIFY(pTrigger->shouldBeActive());
        QVERIFY(!pTrigger->isActive());
        auto item = node(session, Kind::trigger, id);
        QVERIFY(item);
        QVERIFY(item->enabled);
        QVERIFY(!item->active);

        QVERIFY2(session.editScriptItem(Kind::trigger,
                                        id,
                                        {{qsl("name"), qsl("  greeting  ")},
                                         {qsl("patterns"), QVariantList{pattern(qsl("hello"), qsl("substring")), pattern(qsl("^wave (\\w+)$"), qsl("regex"))}},
                                         {qsl("script"), qsl("headlessGreeted = (headlessGreeted or 0) + 1")}}),
                 qPrintable(session.errorString()));
        QCOMPARE(pTrigger->getName(), qsl("greeting"));
        QCOMPARE(pTrigger->getPatternsList(), QStringList({qsl("hello"), qsl("^wave (\\w+)$")}));
        QCOMPARE(pTrigger->getRegexCodePropertyList(), QList<int>({REGEX_SUBSTRING, REGEX_PERL}));
        QVERIFY(pTrigger->state());
        QVERIFY(pTrigger->isActive());
        item = node(session, Kind::trigger, id);
        QVERIFY(item->active);
        QCOMPARE(item->summary, qsl("hello\n^wave (\\w+)$"));

        QVERIFY(session.runLua(qsl(R"lua(feedTriggers("hello there\nwave back\n"))lua")));
        QCOMPARE(luaGlobalString(session, "headlessGreeted"), qsl("2"));

        QVariantMap fields;
        QVERIFY(session.scriptItem(Kind::trigger, id, fields));
        QCOMPARE(fields.value(qsl("script")).toString(), qsl("headlessGreeted = (headlessGreeted or 0) + 1"));
        QCOMPARE(fields.value(qsl("lineDelta")).toInt(), -1);
        QCOMPARE(fields.value(qsl("patterns")).toList().size(), 2);
        QVERIFY(session.shutdown(false));
    }

    // As the editor's save: kept, with its error, but stopped and switched off, and it cannot be switched on again
    void test_aTriggerThatDoesNotCompileIsSwitchedOffWithItsError()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Broken Trigger"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        const int id = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("broken"));
        QVERIFY(id);
        QVERIFY(session.editScriptItem(Kind::trigger, id, {{qsl("patterns"), QVariantList{pattern(qsl("boom"), qsl("substring"))}}, {qsl("script"), qsl("if then")}}));
        TTrigger* pTrigger = session.host()->getTriggerUnit()->getTrigger(id);
        QVERIFY(!pTrigger->state());
        QVERIFY(!pTrigger->isActive());
        QVERIFY(!pTrigger->shouldBeActive());
        QVERIFY(!pTrigger->getError().isEmpty());
        const auto item = node(session, Kind::trigger, id);
        QVERIFY(!item->enabled);
        QCOMPARE(item->error, TLuaInterpreter::compileErrorAsPlainText(pTrigger->getError()));

        QVERIFY(!session.setScriptItemEnabled(Kind::trigger, id, true));
        QCOMPARE(session.errorString(), item->error);
        QVERIFY(!pTrigger->isActive());

        // A pattern that does not compile is the trigger's error as well
        QVERIFY(session.editScriptItem(Kind::trigger, id, {{qsl("patterns"), QVariantList{pattern(qsl("(unclosed"), qsl("regex"))}}, {qsl("script"), QString()}}));
        QVERIFY(!pTrigger->state());
        QVERIFY(!node(session, Kind::trigger, id)->error.isEmpty());

        QVERIFY(session.editScriptItem(Kind::trigger, id, {{qsl("patterns"), QVariantList{pattern(qsl("(closed)"), qsl("regex"))}}}));
        QVERIFY(pTrigger->state());
        QVERIFY(session.setScriptItemEnabled(Kind::trigger, id, true));
        QVERIFY(pTrigger->isActive());
        QVERIFY(node(session, Kind::trigger, id)->error.isEmpty());
        QVERIFY(session.shutdown(false));
    }

    // TAlias::substitutionLoops(), which the editor's save asks too
    void test_anAliasIsRefusedOnlyWhenItWouldCallItself()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Alias"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        AliasUnit* pUnit = session.host()->getAliasUnit();
        const int id = session.addScriptItem(Kind::alias, 0, 0, false, QString());
        QVERIFY(id);

        QVERIFY(!session.editScriptItem(Kind::alias, id, {{qsl("pattern"), qsl("^go (\\w+)$")}, {qsl("command"), qsl("go north")}}));
        QVERIFY(session.errorString().contains(qsl("call itself")));
        QVERIFY(pUnit->getAlias(id)->getRegexCode().isEmpty());

        // An empty replacement sends nothing, so it cannot loop even where the pattern matches nothing
        QVERIFY2(session.editScriptItem(Kind::alias, id, {{qsl("pattern"), qsl("^$")}, {qsl("command"), QString()}}), qPrintable(session.errorString()));
        QCOMPARE(pUnit->getAlias(id)->getRegexCode(), qsl("^$"));

        QVERIFY2(session.editScriptItem(Kind::alias, id, {{qsl("name"), QString()}, {qsl("pattern"), qsl("^hop (\\w+)$")}, {qsl("script"), qsl("headlessHopped = matches[2]")}}),
                 qPrintable(session.errorString()));
        TAlias* pAlias = pUnit->getAlias(id);
        // Given no name, it takes its pattern's
        QCOMPARE(pAlias->getName(), qsl("^hop (\\w+)$"));
        QVERIFY(pAlias->isActive());
        QVERIFY(session.runLua(qsl(R"lua(expandAlias("hop east", false))lua")));
        QCOMPARE(luaGlobalString(session, "headlessHopped"), qsl("east"));
        // Against the pattern it keeps
        QVERIFY(!session.editScriptItem(Kind::alias, id, {{qsl("command"), qsl("hop west")}}));
        QVERIFY(pAlias->getCommand().isEmpty());
        QVERIFY(session.shutdown(false));
    }

    // As the editor's checkbox: ScriptUnit::compileSwitchedOn() runs a body the load skipped
    void test_switchingOnAScriptSwitchedOffAtLoadRunsItsBody()
    {
        THeadlessSession session;
        const QString failed = startEmpty(
                session,
                qsl("Headless Scripts Switched On"),
                qsl(R"(<ScriptPackage><Script isActive="no" isFolder="no"><name>waiting</name><packageName></packageName><script>headlessWaitingRan = (headlessWaitingRan or 0) + 1</script><eventHandlerList/></Script></ScriptPackage>)"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        const int id = idNamed(session, Kind::script, qsl("waiting"));
        QVERIFY(id);
        QVERIFY(luaGlobalString(session, "headlessWaitingRan").isEmpty());
        QVERIFY(!node(session, Kind::script, id)->enabled);

        QVERIFY(session.setScriptItemEnabled(Kind::script, id, true));
        QCOMPARE(luaGlobalString(session, "headlessWaitingRan"), qsl("1"));
        QVERIFY(session.host()->getScriptUnit()->getScript(id)->isActive());
        // Its body has run, so switching it off and on again leaves it
        QVERIFY(session.setScriptItemEnabled(Kind::script, id, false));
        QVERIFY(session.setScriptItemEnabled(Kind::script, id, true));
        QCOMPARE(luaGlobalString(session, "headlessWaitingRan"), qsl("1"));

        // Saving a script runs it, as in the GUI
        QVERIFY(session.editScriptItem(Kind::script, id, {{qsl("eventHandlers"), QVariantList{qsl("headlessEvent")}}}));
        QCOMPARE(luaGlobalString(session, "headlessWaitingRan"), qsl("2"));
        QCOMPARE(session.host()->getScriptUnit()->getScript(id)->getEventHandlerList(), QStringList({qsl("headlessEvent")}));
        QVERIFY(session.shutdown(false));
    }

    // Where the GUI's add and its first save put a toolbar, which is how it is drawn
    void test_aNewToolbarIsAtTheTopAndVertical()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Toolbar"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        const int barId = session.addScriptItem(Kind::button, 0, 0, true, qsl("bar"));
        QVERIFY(barId);
        TAction* pBar = session.host()->getActionUnit()->getAction(barId);
        QCOMPARE(pBar->mLocation, 0);
        QCOMPARE(pBar->mOrientation, 1);
        QVariantMap fields;
        QVERIFY(session.scriptItem(Kind::button, barId, fields));
        QCOMPARE(fields.value(qsl("location")).toString(), qsl("top"));
        QCOMPARE(fields.value(qsl("orientation")).toString(), qsl("vertical"));
        // A new button or toolbar is left switched off
        QVERIFY(!fields.value(qsl("enabled")).toBool());

        const int buttonId = session.addScriptItem(Kind::button, barId, 0, false, qsl("press"));
        QVERIFY(buttonId);
        QVERIFY(session.editScriptItem(Kind::button, buttonId, {{qsl("commandDown"), qsl("smile")}}));
        QVERIFY(session.setScriptItemEnabled(Kind::button, barId, true));
        QVERIFY(session.setScriptItemEnabled(Kind::button, buttonId, true));
        QCOMPARE(node(session, Kind::button, buttonId)->summary, qsl("smile"));
        QTRY_VERIFY_WITH_TIMEOUT(!session.buttonBars().isEmpty(), 5000);
        const auto bar = session.buttonBars().constFirst();
        QCOMPARE(bar.id, barId);
        QCOMPARE(bar.place, THeadlessSession::ButtonBar::Place::top);
        QCOMPARE(bar.orientation, Qt::Vertical);
        QCOMPARE(bar.buttons.size(), 1);
        QVERIFY(session.shutdown(false));
    }

    void test_aTimerNeedsATimeAndAKeyAKey()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Timer And Key"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));

        const int timerId = session.addScriptItem(Kind::timer, 0, 0, false, qsl("tick"));
        QVERIFY(timerId);
        QVERIFY(session.editScriptItem(Kind::timer, timerId, {{qsl("script"), qsl("headlessTicks = (headlessTicks or 0) + 1")}}));
        TTimer* pTimer = session.host()->getTimerUnit()->getTimer(timerId);
        QVERIFY(!pTimer->state());
        QVERIFY(!node(session, Kind::timer, timerId)->error.isEmpty());
        QVERIFY(!session.setScriptItemEnabled(Kind::timer, timerId, true));

        QVERIFY(session.editScriptItem(Kind::timer, timerId, {{qsl("time"), 50}}));
        QVERIFY(pTimer->state());
        QCOMPARE(node(session, Kind::timer, timerId)->summary, qsl("00:00:00.050"));
        // A new timer is left switched off until it is switched on
        QTest::qWait(150);
        QVERIFY(luaGlobalString(session, "headlessTicks").isEmpty());
        QVERIFY(session.setScriptItemEnabled(Kind::timer, timerId, true));
        QTRY_VERIFY_WITH_TIMEOUT(!luaGlobalString(session, "headlessTicks").isEmpty(), 5000);
        QVERIFY(session.setScriptItemEnabled(Kind::timer, timerId, false));
        QVERIFY(!pTimer->isActive());

        const int keyId = session.addScriptItem(Kind::key, 0, 0, false, QString());
        QVERIFY(keyId);
        QVERIFY(session.editScriptItem(Kind::key, keyId, {{qsl("script"), qsl("headlessKeyPressed = \"yes\"")}}));
        TKey* pKey = session.host()->getKeyUnit()->getKey(keyId);
        QVERIFY(!pKey->state());
        QVERIFY(!node(session, Kind::key, keyId)->error.isEmpty());
        QVERIFY(!session.keyBindings().contains(QKeyCombination(Qt::ControlModifier, Qt::Key_F2)));

        QVERIFY(session.editScriptItem(Kind::key, keyId, {{qsl("key"), static_cast<int>(Qt::Key_F2)}, {qsl("modifiers"), static_cast<int>(Qt::ControlModifier)}}));
        QVERIFY(pKey->state());
        QVERIFY(pKey->isActive());
        const QString keyName = session.host()->getKeyUnit()->getKeyName(Qt::Key_F2, Qt::ControlModifier);
        QVERIFY(!keyName.isEmpty());
        // Given no name, it takes its key's
        QCOMPARE(pKey->getName(), keyName);
        QCOMPARE(node(session, Kind::key, keyId)->summary, keyName);
        QVERIFY(session.keyBindings().contains(QKeyCombination(Qt::ControlModifier, Qt::Key_F2)));
        QCOMPARE(session.pressKey(Qt::Key_F2, Qt::ControlModifier), THeadlessSession::KeyResult::bindingRan);
        QCOMPARE(luaGlobalString(session, "headlessKeyPressed"), qsl("yes"));
        QVERIFY(session.shutdown(false));
    }

    void test_itemsAreMovedAndDeletedAsADragAndDeleteInTheEditor()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Move"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        const int folder = session.addScriptItem(Kind::alias, 0, 0, true, qsl("folder"));
        const int first = session.addScriptItem(Kind::alias, 0, 1, false, qsl("first"));
        const int second = session.addScriptItem(Kind::alias, 0, 2, false, qsl("second"));
        QVERIFY(folder && first && second);
        // A temporary alias is in the unit's lists, but not among those shown, so positions count past it
        QVERIFY(session.runLua(qsl(R"lua(tempAlias("^temporary$", ""))lua")));
        QCOMPARE(ids(session, Kind::alias), QList<int>({folder, first, second}));

        QVERIFY(session.moveScriptItem(Kind::alias, second, folder, 0));
        QVERIFY(session.moveScriptItem(Kind::alias, first, folder, 0));
        QCOMPARE(ids(session, Kind::alias), QList<int>({folder, first, second}));
        TAlias* pFolder = session.host()->getAliasUnit()->getAlias(folder);
        QCOMPARE(pFolder->getChildrenList()->size(), 2);
        QCOMPARE(session.host()->getAliasUnit()->getAlias(first)->getParent(), pFolder);
        QCOMPARE(node(session, Kind::alias, second)->parent, folder);

        const int inner = session.addScriptItem(Kind::alias, folder, 5, true, qsl("inner"));
        QVERIFY(inner);
        QCOMPARE(ids(session, Kind::alias), QList<int>({folder, first, second, inner}));
        QVERIFY(!session.moveScriptItem(Kind::alias, folder, inner, 0));
        QVERIFY(!session.moveScriptItem(Kind::alias, folder, folder, 0));
        QVERIFY(!session.moveScriptItem(Kind::alias, second, first, 0));
        QCOMPARE(node(session, Kind::alias, folder)->parent, 0);

        QVERIFY(session.moveScriptItem(Kind::alias, second, 0, 0));
        QCOMPARE(ids(session, Kind::alias), QList<int>({second, folder, first, inner}));

        QVERIFY(session.deleteScriptItem(Kind::alias, folder));
        QCOMPARE(ids(session, Kind::alias), QList<int>({second}));
        QVERIFY(!session.host()->getAliasUnit()->getAlias(first));
        QVERIFY(!session.host()->getAliasUnit()->getAlias(inner));
        QVERIFY(!session.deleteScriptItem(Kind::alias, folder));
        QVERIFY(session.shutdown(false));
    }

    void test_writesAreRefusedWithTheirReasonAndChangeNothing()
    {
        THeadlessSession session;
        QVERIFY(session.scriptItems(Kind::trigger).isEmpty());
        QVERIFY(!session.addScriptItem(Kind::trigger, 0, 0, false, qsl("none")));
        QVERIFY(!session.errorString().isEmpty());

        const QString failed = startEmpty(session, qsl("Headless Scripts Refusals"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        const int id = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("kept"));
        QVERIFY(id);
        QVERIFY(session.editScriptItem(Kind::trigger, id, {{qsl("command"), qsl("before")}}));
        TTrigger* pTrigger = session.host()->getTriggerUnit()->getTrigger(id);

        QVERIFY(!session.editScriptItem(Kind::trigger, id, {{qsl("command"), qsl("after")}, {qsl("eventHandlers"), QVariantList()}}));
        QVERIFY(session.errorString().contains(qsl("eventHandlers")));
        QVERIFY(!session.editScriptItem(Kind::trigger, id, {{qsl("command"), qsl("after")}, {qsl("fireLength"), -1}}));
        QVERIFY(!session.editScriptItem(Kind::trigger, id, {{qsl("command"), qsl("after")}, {qsl("patterns"), QVariantList{pattern(qsl("x"), qsl("nonsense"))}}}));
        QVERIFY(!session.editScriptItem(Kind::trigger, id, {{qsl("command"), 7}}));
        // A spacer is a count of lines, as the editor's box for it gives
        QVERIFY(!session.editScriptItem(Kind::trigger, id, {{qsl("command"), qsl("after")}, {qsl("patterns"), QVariantList{pattern(qsl("lines"), qsl("spacer"))}}}));
        QVERIFY(!session.editScriptItem(Kind::trigger, id, {{qsl("command"), qsl("after")}, {qsl("patterns"), QVariantList{pattern(QString(), qsl("spacer"))}}}));
        QVERIFY(!session.editScriptItem(Kind::trigger, id, {{qsl("command"), qsl("after")}, {qsl("patterns"), QVariantList{pattern(qsl("-1"), qsl("spacer"))}}}));
        QVERIFY(!session.editScriptItem(Kind::trigger, id, {{qsl("command"), qsl("after")}, {qsl("highlightFg"), qsl("#ff0000\n")}}));
        QCOMPARE(pTrigger->getCommand(), qsl("before"));
        QVERIFY2(session.editScriptItem(Kind::trigger, id, {{qsl("patterns"), QVariantList{pattern(qsl("2"), qsl("spacer"))}}}), qPrintable(session.errorString()));
        QCOMPARE(pTrigger->getRegexCodePropertyList(), QList<int>({REGEX_LINE_SPACER}));
        QCOMPARE(pTrigger->getPatternsList(), QStringList({qsl("2")}));

        QVERIFY(!session.editScriptItem(Kind::alias, id, {{qsl("command"), qsl("after")}}));
        QVERIFY(!session.addScriptItem(Kind::trigger, id, 0, false, qsl("not in a folder")));
        QCOMPARE(session.scriptItems(Kind::trigger).size(), 1);

        QVERIFY(session.runLua(qsl(R"lua(headlessTemporary = tempTrigger("temporary", ""))lua")));
        const int temporary = luaGlobalString(session, "headlessTemporary").toInt();
        QVERIFY(temporary);
        QVERIFY(session.host()->getTriggerUnit()->getTrigger(temporary));
        QVariantMap fields;
        QVERIFY(!session.scriptItem(Kind::trigger, temporary, fields));
        QVERIFY(!session.deleteScriptItem(Kind::trigger, temporary));
        QVERIFY(session.host()->getTriggerUnit()->getTrigger(temporary));
        QVERIFY(session.shutdown(false));
    }

    // What they change is written with the profile's save, as the GUI editor's is
    void test_editsAreKeptThroughASaveAndAReopen()
    {
        const QString name = qsl("Headless Scripts Reopened");
        {
            THeadlessSession session;
            const QString failed = startEmpty(session, name);
            QVERIFY2(failed.isEmpty(), qPrintable(failed));
            const int trigger = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("saved trigger"));
            QVERIFY(session.editScriptItem(Kind::trigger,
                                           trigger,
                                           {{qsl("patterns"), QVariantList{pattern(qsl("one"), qsl("exact")), pattern(qsl("two"), qsl("startOfLine"))}},
                                            {qsl("lineDelta"), 3},
                                            {qsl("highlight"), true},
                                            {qsl("highlightFg"), qsl("#ff0000")},
                                            {qsl("script"), qsl("-- kept")}}));
            const int script = session.addScriptItem(Kind::script, 0, 0, false, qsl("saved script"));
            QVERIFY(session.editScriptItem(Kind::script, script, {{qsl("eventHandlers"), QVariantList{qsl("sysLoadEvent")}}, {qsl("script"), qsl("function sysLoadEvent() end")}}));
            const int timer = session.addScriptItem(Kind::timer, 0, 0, false, qsl("saved timer"));
            QVERIFY(session.editScriptItem(Kind::timer, timer, {{qsl("time"), 3723004}, {qsl("command"), qsl("ping")}}));
            const int bar = session.addScriptItem(Kind::button, 0, 0, true, qsl("saved bar"));
            QVERIFY(session.editScriptItem(Kind::button, bar, {{qsl("location"), qsl("left")}, {qsl("orientation"), qsl("horizontal")}, {qsl("columns"), 2}}));
            QVERIFY2(session.save(), qPrintable(session.errorString()));
            QVERIFY(session.shutdown(false));
        }
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVariantMap fields;
        QVERIFY(session.scriptItem(Kind::trigger, idNamed(session, Kind::trigger, qsl("saved trigger")), fields));
        QCOMPARE(fields.value(qsl("patterns")).toList(), QVariantList({pattern(qsl("one"), qsl("exact")), pattern(qsl("two"), qsl("startOfLine"))}));
        QCOMPARE(fields.value(qsl("lineDelta")).toInt(), 3);
        QVERIFY(fields.value(qsl("highlight")).toBool());
        QCOMPARE(fields.value(qsl("highlightFg")).toString(), qsl("#ff0000"));
        QCOMPARE(fields.value(qsl("script")).toString(), qsl("-- kept"));
        QVERIFY(fields.value(qsl("active")).toBool());
        QVERIFY(session.scriptItem(Kind::script, idNamed(session, Kind::script, qsl("saved script")), fields));
        QCOMPARE(fields.value(qsl("eventHandlers")).toStringList(), QStringList({qsl("sysLoadEvent")}));
        QVERIFY(session.scriptItem(Kind::timer, idNamed(session, Kind::timer, qsl("saved timer")), fields));
        QCOMPARE(fields.value(qsl("time")).toInt(), 3723004);
        QCOMPARE(fields.value(qsl("command")).toString(), qsl("ping"));
        QVERIFY(session.scriptItem(Kind::button, idNamed(session, Kind::button, qsl("saved bar")), fields));
        QCOMPARE(fields.value(qsl("location")).toString(), qsl("left"));
        QCOMPARE(fields.value(qsl("orientation")).toString(), qsl("horizontal"));
        QCOMPARE(fields.value(qsl("columns")).toInt(), 2);
        QVERIFY(session.shutdown(false));
    }

    // The module's file is rewritten at the profile's save for a module synced, as the GUI does for an edit in its editor
    void test_anEditInASyncedModuleIsWrittenToTheModule()
    {
        const QString modulePath = mConfigDir.filePath(qsl("headlessSyncedModule.xml"));
        const QString unsyncedPath = mConfigDir.filePath(qsl("headlessUnsyncedModule.xml"));
        const auto moduleXml = [](const QByteArray& trigger) {
            return QByteArray(R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
<TriggerPackage><Trigger isActive="yes" isFolder="no" isTempTrigger="no" isMultiline="no" isPerlSlashGOption="no" isColorizerTrigger="no" isFilterTrigger="no" isSoundTrigger="no" isColorTrigger="no" isColorTriggerFg="no" isColorTriggerBg="no"><name>)")
                   + trigger
                   + R"(</name><script></script><triggerType>0</triggerType><conditonLineDelta>0</conditonLineDelta><mStayOpen>0</mStayOpen><mCommand></mCommand><packageName></packageName><mFgColor>#ff0000</mFgColor><mBgColor>#ffff00</mBgColor><mSoundFile></mSoundFile><colorTriggerFgColor>#000000</colorTriggerFgColor><colorTriggerBgColor>#000000</colorTriggerBgColor><regexCodeList><string>module line</string></regexCodeList><regexCodePropertyList><integer>0</integer></regexCodePropertyList></Trigger></TriggerPackage>
</MudletPackage>
)";
        };
        QVERIFY(writeFile(modulePath, moduleXml("syncedTrigger")));
        QVERIFY(writeFile(unsyncedPath, moduleXml("unsyncedTrigger")));
        const QByteArray unsyncedBefore = readFile(unsyncedPath);

        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Module"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        QVERIFY2(session.runLua(qsl(R"lua(
assert(installModule([==[%1]==]))
assert(installModule([==[%2]==]))
assert(enableModuleSync("headlessSyncedModule"))
)lua")
                                        .arg(modulePath, unsyncedPath)),
                 qPrintable(session.errorString()));
        QTRY_VERIFY_WITH_TIMEOUT(session.host()->mInstalledModules.contains(qsl("headlessUnsyncedModule")), 5000);

        const int synced = idNamed(session, Kind::trigger, qsl("syncedTrigger"));
        const int unsynced = idNamed(session, Kind::trigger, qsl("unsyncedTrigger"));
        QVERIFY(synced && unsynced);
        QCOMPARE(node(session, Kind::trigger, synced)->package, qsl("headlessSyncedModule"));
        const int moduleFolder = node(session, Kind::trigger, synced)->parent;
        QVERIFY(moduleFolder);

        QVERIFY(session.editScriptItem(Kind::trigger, synced, {{qsl("script"), qsl("headlessEditedInModule = true")}}));
        QVERIFY(session.editScriptItem(Kind::trigger, unsynced, {{qsl("script"), qsl("headlessEditedInUnsynced = true")}}));
        const int added = session.addScriptItem(Kind::trigger, moduleFolder, 1, false, qsl("addedToModule"));
        QVERIFY(added);
        QVERIFY(session.editScriptItem(Kind::trigger, added, {{qsl("patterns"), QVariantList{pattern(qsl("added line"), qsl("substring"))}}}));
        QVERIFY2(session.save(), qPrintable(session.errorString()));

        QTRY_VERIFY_WITH_TIMEOUT(readFile(modulePath).contains("headlessEditedInModule = true"), 5000);
        QVERIFY(readFile(modulePath).contains("addedToModule"));
        QCOMPARE(readFile(unsyncedPath), unsyncedBefore);
        // A module's items are its file's, not the profile's
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, qsl("Headless Scripts Module"));
        const QStringList saves = QDir(saveFolder).entryList({qsl("*.xml")}, QDir::Files, QDir::Name);
        QVERIFY(saves.size() >= 2);
        const QByteArray profileSave = readFile(qsl("%1/%2").arg(saveFolder, saves.constLast()));
        QVERIFY(!profileSave.contains("headlessEditedInModule"));
        QVERIFY(!profileSave.contains("addedToModule"));
        QVERIFY(session.shutdown(false));
    }

    void test_checkLuaFindsWhatTheSaveWouldWithoutRunningIt()
    {
        const QString broken = qsl("local a = 1\n\nif a then\nprint(");
        QVERIFY(!THeadlessSession::checkLua(Kind::script, qsl("x = 1")));
        const auto problem = THeadlessSession::checkLua(Kind::script, broken);
        QVERIFY(problem);
        QCOMPARE(problem->line, 4);
        QVERIFY(!problem->message.isEmpty());
        QVERIFY(!problem->message.startsWith(qsl("code:")));

        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Check Lua"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        QVERIFY(!THeadlessSession::checkLua(Kind::script, qsl("headlessChecked = true")));
        QVERIFY(luaGlobalString(session, "headlessChecked").isEmpty());
        // The save's compile finds the same
        const int id = session.addScriptItem(Kind::script, 0, 0, false, qsl("checked"));
        QVERIFY(session.editScriptItem(Kind::script, id, {{qsl("script"), broken}}));
        QVERIFY(!session.host()->getScriptUnit()->getScript(id)->state());
        QVERIFY(!THeadlessSession::checkLua(Kind::script, qsl("print(...)")));

        // A trigger's Lua is the body of a function, which takes no ...
        const int trigger = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("checked trigger"));
        QVERIFY(session.editScriptItem(Kind::trigger, trigger, {{qsl("patterns"), QVariantList{pattern(qsl("checked"), qsl("substring"))}}, {qsl("script"), qsl("print(...)")}}));
        QVERIFY(!session.host()->getTriggerUnit()->getTrigger(trigger)->state());
        QVERIFY(THeadlessSession::checkLua(Kind::trigger, qsl("print(...)")));
        // and ends a line after it, where Lua finds what it lacks
        QCOMPARE(THeadlessSession::checkLua(Kind::trigger, broken)->line, 5);
        QVERIFY(!THeadlessSession::checkLua(Kind::trigger, qsl("headlessChecked = true")));
        QVERIFY(session.shutdown(false));
    }

    // The editor pins a module's own folder in place, and offers to uninstall the module rather than delete it
    void test_aModulesOwnFolderIsNeitherMovedNorDeleted()
    {
        const QString modulePath = mConfigDir.filePath(qsl("headlessPinnedModule.xml"));
        QVERIFY(writeFile(modulePath, R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
<AliasPackage><Alias isActive="yes" isFolder="no"><name>pinnedAlias</name><script></script><command></command><packageName></packageName><regex>^pinned$</regex></Alias></AliasPackage>
</MudletPackage>
)"));
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Pinned Module"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        QVERIFY2(session.runLua(qsl(R"lua(assert(installModule([==[%1]==])))lua").arg(modulePath)), qPrintable(session.errorString()));
        QTRY_VERIFY_WITH_TIMEOUT(idNamed(session, Kind::alias, qsl("pinnedAlias")), 5000);
        const int alias = idNamed(session, Kind::alias, qsl("pinnedAlias"));
        const int moduleFolder = node(session, Kind::alias, alias)->parent;
        QVERIFY(moduleFolder);
        QVERIFY(session.host()->getAliasUnit()->getAlias(moduleFolder)->mModuleMasterFolder);
        const int folder = session.addScriptItem(Kind::alias, 0, 1, true, qsl("player's folder"));
        QVERIFY(folder);

        QVERIFY(!session.deleteScriptItem(Kind::alias, moduleFolder));
        QVERIFY(!session.errorString().isEmpty());
        QVERIFY(session.host()->getAliasUnit()->getAlias(alias));
        QVERIFY(!session.moveScriptItem(Kind::alias, moduleFolder, folder, 0));
        QVERIFY(!session.errorString().isEmpty());
        QCOMPARE(node(session, Kind::alias, moduleFolder)->parent, 0);
        // What is in it is the player's to move, as in the editor
        QVERIFY2(session.moveScriptItem(Kind::alias, alias, folder, 0), qPrintable(session.errorString()));
        QVERIFY(session.shutdown(false));
    }

    // A handler of what an item's Lua does may delete the session, as a frontend's can
    void test_aSessionDeletedWhileAnItemsLuaRunsIsLeftAlone()
    {
        const QString name = qsl("Headless Scripts Deleted While Running");
        QVERIFY(writeProfile(
                name,
                qsl(R"(<ScriptPackage><Script isActive="no" isFolder="no"><name>deleting</name><packageName></packageName><script>debugc("headless deleting")</script><eventHandlerList/></Script></ScriptPackage>)")));
        for (const bool byEdit : {false, true}) {
            QObject owner;
            auto* pSession = new THeadlessSession(&owner);
            const QPointer<THeadlessSession> session(pSession);
            QCOMPARE(pSession->start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
            const QPointer<Host> profile(pSession->host());
            const int id = idNamed(*pSession, Kind::script, qsl("deleting"));
            QVERIFY(id);
            if (byEdit) {
                QVERIFY(pSession->setScriptItemEnabled(Kind::script, id, true));
            }
            connect(pSession, &THeadlessSession::errorConsoleEntry, pSession, [pSession]() {
                delete pSession;
            });
            if (byEdit) {
                pSession->editScriptItem(Kind::script, id, {{qsl("name"), qsl("deleting")}});
            } else {
                pSession->setScriptItemEnabled(Kind::script, id, true);
            }
            QVERIFY2(session.isNull(), "SETUP: the handler did not delete the session");
            QTRY_VERIFY_WITH_TIMEOUT(profile.isNull(), 10000);
        }
    }

    // ScriptUnit::reParentScript() runs a script moved out of a folder switched off
    void test_aSessionDeletedWhileAMovedScriptRunsIsLeftAlone()
    {
        const QString name = qsl("Headless Scripts Deleted While Moving");
        QVERIFY(writeProfile(name,
                             qsl(R"(<ScriptPackage><ScriptGroup isActive="no" isFolder="yes"><name>off</name><packageName></packageName><script></script><eventHandlerList/>)"
                                 R"(<Script isActive="yes" isFolder="no"><name>moving</name><packageName></packageName><script>debugc("headless moving")</script><eventHandlerList/></Script>)"
                                 R"(</ScriptGroup></ScriptPackage>)")));
        QObject owner;
        auto* pSession = new THeadlessSession(&owner);
        const QPointer<THeadlessSession> session(pSession);
        QCOMPARE(pSession->start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        const QPointer<Host> profile(pSession->host());
        const int id = idNamed(*pSession, Kind::script, qsl("moving"));
        QVERIFY(id);
        QVERIFY2(pSession->host()->getScriptUnit()->getScript(id)->waitingToRun(), "SETUP: the script ran as the profile loaded");
        connect(pSession, &THeadlessSession::errorConsoleEntry, pSession, [pSession]() {
            delete pSession;
        });
        pSession->moveScriptItem(Kind::script, id, 0, 0);
        QVERIFY2(session.isNull(), "SETUP: the moved script did not run");
        QTRY_VERIFY_WITH_TIMEOUT(profile.isNull(), 10000);
    }

    // The editor's checkbox only flips an item, so it never switches one to what it is
    void test_switchingAnItemToWhatItIsChangesNothing()
    {
        THeadlessSession session;
        const QString failed = startEmpty(
                session,
                qsl("Headless Scripts Switched As It Is"),
                qsl(R"(<ScriptPackage><Script isActive="yes" isFolder="no"><name>broken</name><packageName></packageName><script>if then</script><eventHandlerList/></Script></ScriptPackage>)"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        const int script = idNamed(session, Kind::script, qsl("broken"));
        QVERIFY(script);
        QVERIFY2(node(session, Kind::script, script)->enabled, "SETUP: the load switched the broken script off");
        QVERIFY2(!node(session, Kind::script, script)->error.isEmpty(), "SETUP: the script compiled");
        QVERIFY(!session.setScriptItemEnabled(Kind::script, script, true));
        QCOMPARE(session.errorString(), node(session, Kind::script, script)->error);
        QVERIFY(node(session, Kind::script, script)->enabled);

        // A running timer keeps its count through that and through a save of the same time, and counts afresh from a new
        const int timer = session.addScriptItem(Kind::timer, 0, 0, false, qsl("counting"));
        QVERIFY(session.editScriptItem(Kind::timer, timer, {{qsl("time"), 10000}, {qsl("script"), qsl("headlessCounted = true")}}));
        QVERIFY(session.setScriptItemEnabled(Kind::timer, timer, true));
        QTimer* pQTimer = session.host()->getTimerUnit()->getTimer(timer)->getQTimer();
        QVERIFY(pQTimer->isActive());
        QTest::qWait(300);
        QVERIFY(session.setScriptItemEnabled(Kind::timer, timer, true));
        QVERIFY(pQTimer->isActive());
        QVERIFY(pQTimer->remainingTime() < 9800);
        QVERIFY(session.editScriptItem(Kind::timer, timer, {{qsl("time"), 10000}, {qsl("script"), qsl("headlessCounted = 1")}}));
        QVERIFY(pQTimer->isActive());
        QVERIFY(pQTimer->remainingTime() < 9800);
        QVERIFY(session.editScriptItem(Kind::timer, timer, {{qsl("time"), 20000}}));
        QVERIFY(pQTimer->isActive());
        QVERIFY(pQTimer->remainingTime() > 10000);
        QVERIFY(session.shutdown(false));
    }

    // As from a frontend's own function that an item's Lua calls, or while one waits on the event loop
    void test_itemsAreNotChangedWhileOneRuns()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts While Running"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        const int id = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("running"));
        QVERIFY(session.editScriptItem(
                Kind::trigger, id, {{qsl("patterns"), QVariantList{pattern(qsl("run"), qsl("substring"))}}, {qsl("script"), qsl("headlessDeleted = tostring(headlessDeleteRunning())")}}));
        static THeadlessSession* spSession = nullptr;
        static int sId = 0;
        static QString sError;
        spSession = &session;
        sId = id;
        lua_register(session.host()->getLuaInterpreter()->getLuaGlobalState(), "headlessDeleteRunning", [](lua_State* L) {
            lua_pushboolean(L, spSession->deleteScriptItem(Kind::trigger, sId));
            sError = spSession->errorString();
            return 1;
        });
        QVERIFY(session.runLua(qsl(R"lua(feedTriggers("run\n"))lua")));
        QCOMPARE(luaGlobalString(session, "headlessDeleted"), qsl("false"));
        QVERIFY(sError.contains(qsl("running")));
        QVERIFY(session.host()->getTriggerUnit()->getTrigger(id));
        QVERIFY(session.deleteScriptItem(Kind::trigger, id));
        QVERIFY(session.shutdown(false));
    }

    // As the Package Manager lists and removes them
    void test_packagesAreListedAndRemoved()
    {
        const QString packagePath = mConfigDir.filePath(qsl("headlessListedPackage.xml"));
        QVERIFY(writeFile(packagePath, R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
<AliasPackage><Alias isActive="yes" isFolder="no"><name>packagedAlias</name><script></script><command></command><packageName></packageName><regex>^packaged$</regex></Alias></AliasPackage>
</MudletPackage>
)"));
        THeadlessSession session;
        QVERIFY(session.installedPackages().isEmpty());
        const QString failed = startEmpty(session, qsl("Headless Scripts Packages"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        QSignalSpy changed(&session, &THeadlessSession::packagesChanged);
        QVERIFY(session.runLua(qsl(R"lua(registerAnonymousEventHandler("sysUninstall", function(_, name) headlessUninstalled = name end))lua")));

        QCOMPARE(session.installPackage(packagePath), THeadlessSession::PackageResult::installed);
        auto packages = session.installedPackages();
        QCOMPARE(packages.size(), 1);
        QCOMPARE(packages.constFirst().name, qsl("headlessListedPackage"));
        QVERIFY(idNamed(session, Kind::alias, qsl("packagedAlias")));
        QCOMPARE(node(session, Kind::alias, idNamed(session, Kind::alias, qsl("packagedAlias")))->package, qsl("headlessListedPackage"));
        QTRY_COMPARE_WITH_TIMEOUT(changed.size(), 1, 5000);

        QVERIFY(!session.uninstallPackage(qsl("not installed")));
        QVERIFY(!session.errorString().isEmpty());
        // As the Package Manager, which refuses a removal while the save that installing started is running
        QTRY_VERIFY_WITH_TIMEOUT(!session.host()->currentlySavingProfile(), 5000);
        QVERIFY2(session.uninstallPackage(qsl("headlessListedPackage")), qPrintable(session.errorString()));
        QVERIFY(session.installedPackages().isEmpty());
        QVERIFY(!session.host()->mInstalledPackages.contains(qsl("headlessListedPackage")));
        QVERIFY(!idNamed(session, Kind::alias, qsl("packagedAlias")));
        QCOMPARE(luaGlobalString(session, "headlessUninstalled"), qsl("headlessListedPackage"));
        QTRY_COMPARE_WITH_TIMEOUT(changed.size(), 2, 5000);
        QVERIFY(session.shutdown(false));
    }

    void test_errorConsoleEntriesNameTheItemThatRaisedThem()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Error Console"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        QList<THeadlessSession::ErrorConsoleEntry> entries;
        connect(&session, &THeadlessSession::errorConsoleEntry, this, [&entries](const QString&, const THeadlessSession::ErrorConsoleEntry& entry) {
            entries << entry;
        });

        const int trigger = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("raises"));
        QVERIFY(session.editScriptItem(
                Kind::trigger, trigger, {{qsl("patterns"), QVariantList{pattern(qsl("raise it"), qsl("substring"))}}, {qsl("script"), qsl("local a = 1\nerror(\"from a trigger\")")}}));
        QVERIFY(session.runLua(qsl(R"lua(feedTriggers("raise it\n"))lua")));
        QCOMPARE(entries.size(), 1);
        QVERIFY(entries.constFirst().message.contains(qsl("from a trigger")));
        QCOMPARE(entries.constFirst().kind, Kind::trigger);
        QCOMPARE(entries.constFirst().id, trigger);
        QCOMPARE(entries.constFirst().line, 2);
        QVERIFY(!entries.constFirst().debug);

        const int script = session.addScriptItem(Kind::script, 0, 0, false, qsl("handles"));
        QVERIFY(session.editScriptItem(
                Kind::script, script, {{qsl("eventHandlers"), QVariantList{qsl("headlessRaised")}}, {qsl("script"), qsl("function handles()\n  error(\"from a handler\")\nend")}}));
        entries.clear();
        QVERIFY(session.runLua(qsl(R"lua(raiseEvent("headlessRaised"))lua")));
        QCOMPARE(entries.size(), 1);
        // A script handles its events with the function named as the script is
        QCOMPARE(entries.constFirst().function, qsl("handles"));
        QVERIFY(entries.constFirst().message.contains(qsl("from a handler")));
        QCOMPARE(entries.constFirst().kind, Kind::script);
        QCOMPARE(entries.constFirst().id, script);
        QCOMPARE(entries.constFirst().line, 2);

        entries.clear();
        QVERIFY(session.runLua(qsl(R"lua(registerAnonymousEventHandler("headlessAnonymous", function() error("from an anonymous handler") end) raiseEvent("headlessAnonymous"))lua")));
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.constFirst().event, qsl("headlessAnonymous"));
        QVERIFY(entries.constFirst().message.contains(qsl("from an anonymous handler")));
        QCOMPARE(entries.constFirst().id, 0);

        entries.clear();
        QVERIFY(session.runLua(qsl(R"lua(debugc("headless debug line"))lua")));
        QCOMPARE(entries.size(), 1);
        QVERIFY(entries.constFirst().debug);
        QCOMPARE(entries.constFirst().message, qsl("headless debug line"));
        QCOMPARE(entries.constFirst().id, 0);

        // Lua cuts a chunk's name in bytes, which can split a character
        const int named = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("Бой: обработчик сообщений врага"));
        QVERIFY(session.editScriptItem(
                Kind::trigger, named, {{qsl("patterns"), QVariantList{pattern(qsl("raise named"), qsl("substring"))}}, {qsl("script"), qsl("local a = 1\nerror(\"from a long name\")")}}));
        entries.clear();
        QVERIFY(session.runLua(qsl(R"lua(feedTriggers("raise named\n"))lua")));
        QCOMPARE(entries.size(), 1);
        QVERIFY2(entries.constFirst().message.contains(QChar::ReplacementCharacter), "SETUP: the chunk's name was not cut inside a character");
        QCOMPARE(entries.constFirst().id, named);
        QCOMPARE(entries.constFirst().line, 2);

        // A name that ends as a cut one does is not taken for one
        const int loading = session.addScriptItem(Kind::script, 0, 0, false, qsl("Loading..."));
        QVERIFY(session.editScriptItem(Kind::script, loading, {{qsl("script"), qsl("registerAnonymousEventHandler(\"headlessLoading\", function()\n  error(\"from loading\")\nend)")}}));
        const int screen = session.addScriptItem(Kind::script, 0, 0, false, qsl("Loading screen"));
        QVERIFY(session.editScriptItem(Kind::script, screen, {{qsl("script"), qsl("-- draws the loading screen")}}));
        entries.clear();
        QVERIFY(session.runLua(qsl(R"lua(raiseEvent("headlessLoading"))lua")));
        QCOMPARE(entries.size(), 1);
        QVERIFY(entries.constFirst().message.contains(qsl("from loading")));
        QCOMPARE(entries.constFirst().id, loading);
        QCOMPARE(entries.constFirst().line, 2);

        // A folder's Lua is the one that can raise, not that of an item in it named the same with none
        const int mapper = session.addScriptItem(Kind::script, 0, 0, true, qsl("Mapper"));
        QVERIFY(session.editScriptItem(Kind::script, mapper, {{qsl("script"), qsl("registerAnonymousEventHandler(\"headlessMapper\", function()\n  error(\"from the mapper\")\nend)")}}));
        QVERIFY(session.addScriptItem(Kind::script, mapper, 0, false, qsl("Mapper")));
        entries.clear();
        QVERIFY(session.runLua(qsl(R"lua(raiseEvent("headlessMapper"))lua")));
        QCOMPARE(entries.size(), 1);
        QVERIFY(entries.constFirst().message.contains(qsl("from the mapper")));
        QCOMPARE(entries.constFirst().kind, Kind::script);
        QCOMPARE(entries.constFirst().id, mapper);
        QCOMPARE(entries.constFirst().line, 2);

        // A trigger that calls a function another trigger named the same defined is named, but the line is the other's
        const int defines = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("twin"));
        QVERIFY(session.editScriptItem(
                Kind::trigger,
                defines,
                {{qsl("patterns"), QVariantList{pattern(qsl("twin define"), qsl("substring"))}}, {qsl("script"), qsl("headlessTwinRaise = function()\n  error(\"from the first twin\")\nend")}}));
        const int calls = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("twin"));
        QVERIFY(session.editScriptItem(Kind::trigger, calls, {{qsl("patterns"), QVariantList{pattern(qsl("twin raise"), qsl("substring"))}}, {qsl("script"), qsl("headlessTwinRaise()")}}));
        entries.clear();
        QVERIFY(session.runLua(qsl(R"lua(feedTriggers("twin define\n") feedTriggers("twin raise\n"))lua")));
        QCOMPARE(entries.size(), 1);
        QVERIFY2(entries.constFirst().message.contains(qsl(R"([string "Trigger: twin"]:2:)")), qPrintable(entries.constFirst().message));
        QCOMPARE(entries.constFirst().kind, Kind::trigger);
        QCOMPARE(entries.constFirst().id, calls);
        QCOMPARE(entries.constFirst().line, 0);

        // A temporary item is none of the editor's
        entries.clear();
        QVERIFY(session.runLua(qsl(R"lua(tempTrigger("temporary raise", function() error("from a temporary trigger") end) feedTriggers("temporary raise\n"))lua")));
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.constFirst().id, 0);
        QVERIFY(session.shutdown(false));
    }

    void test_keyBindingsFollowTheProfilesKeys()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Key Bindings"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        QSignalSpy changed(&session, &THeadlessSession::keyBindingsChanged);
        QVERIFY(session.keyBindings().isEmpty());

        QVERIFY(session.runLua(qsl(R"lua(headlessKey = tempKey(mudlet.keymodifier.Alt, mudlet.key.F5, function() headlessF5 = true end))lua")));
        QVERIFY(session.keyBindings().contains(QKeyCombination(Qt::AltModifier, Qt::Key_F5)));
        QVERIFY(waitForSignals(changed, 1));
        QVERIFY(!changed.wait(200));

        QVERIFY(session.runLua(qsl(R"lua(killKey(headlessKey))lua")));
        QVERIFY(waitForSignals(changed, 2));
        QVERIFY(session.keyBindings().isEmpty());

        const int folder = session.addScriptItem(Kind::key, 0, 0, true, qsl("keys"));
        const int key = session.addScriptItem(Kind::key, folder, 0, false, qsl("f6"));
        QVERIFY(session.editScriptItem(Kind::key, key, {{qsl("key"), static_cast<int>(Qt::Key_F6)}}));
        QVERIFY(session.editScriptItem(Kind::key, folder, {}));
        QCOMPARE(session.keyBindings(), QList<QKeyCombination>({QKeyCombination(Qt::Key_F6)}));
        QVERIFY(waitForSignals(changed, 3));
        QVERIFY(session.setScriptItemEnabled(Kind::key, folder, false));
        QVERIFY(session.keyBindings().isEmpty());
        QVERIFY(waitForSignals(changed, 4));
        QCOMPARE(session.pressKey(Qt::Key_F6), THeadlessSession::KeyResult::noBinding);
        QVERIFY(session.shutdown(false));
    }

    void test_searchFindsTextWhereTheEditorsSearchDoes()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Search"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        const int trigger = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("Find me"));
        QVERIFY(session.editScriptItem(Kind::trigger, trigger, {{qsl("patterns"), QVariantList{pattern(qsl("find the find"), qsl("substring"))}}, {qsl("script"), qsl("-- one\n-- findable")}}));
        const int script = session.addScriptItem(Kind::script, 0, 0, false, qsl("other"));
        QVERIFY(session.editScriptItem(Kind::script, script, {{qsl("eventHandlers"), QVariantList{qsl("onFind")}}}));

        bool more = true;
        const auto matches = session.searchScriptItems(qsl("find"), false, false, 100, more);
        QVERIFY(!more);
        QList<std::tuple<Kind, int, THeadlessSession::ScriptSearchField, int, int>> found;
        for (const auto& match : matches) {
            found.append({match.kind, match.id, match.field, match.index, match.start});
        }
        using Field = THeadlessSession::ScriptSearchField;
        QCOMPARE(found,
                 (QList<std::tuple<Kind, int, Field, int, int>>{{Kind::trigger, trigger, Field::name, 0, 0},
                                                                {Kind::trigger, trigger, Field::pattern, 0, 0},
                                                                {Kind::trigger, trigger, Field::pattern, 0, 9},
                                                                {Kind::trigger, trigger, Field::lua, 1, 3},
                                                                {Kind::script, script, Field::event, 0, 2}}));

        QCOMPARE(session.searchScriptItems(qsl("find"), true, false, 100, more).size(), 3);
        QCOMPARE(session.searchScriptItems(qsl("find"), false, true, 100, more).size(), 3);
        QCOMPARE(session.searchScriptItems(qsl("find"), false, false, 2, more).size(), 2);
        QVERIFY(more);
        QVERIFY(session.shutdown(false));
    }

    // As the editor's whole-word option: beside punctuation, and in any script, not as \b would
    void test_wholeWordsAreFoundAsTheEditorFindsThem()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Whole Words"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        const int trigger = session.addScriptItem(Kind::trigger, 0, 0, false, qsl("words"));
        QVERIFY(session.editScriptItem(
                Kind::trigger, trigger, {{qsl("patterns"), QVariantList{pattern(qsl("^You see"), qsl("regex"))}}, {qsl("script"), qsl("send(\"a\")\nprint(\"привет мир\")\n-- 😀😀 young")}}));
        using Field = THeadlessSession::ScriptSearchField;
        const auto found = [&session](const QString& text, const bool caseSensitive = false) {
            bool more = false;
            QList<std::tuple<Field, int, int>> result;
            for (const auto& match : session.searchScriptItems(text, caseSensitive, true, 100, more)) {
                result.append({match.field, match.index, match.start});
            }
            return result;
        };
        QCOMPARE(found(qsl("^You")), (QList<std::tuple<Field, int, int>>{{Field::pattern, 0, 0}}));
        QCOMPARE(found(qsl("You")), (QList<std::tuple<Field, int, int>>{{Field::pattern, 0, 1}}));
        QCOMPARE(found(qsl("send(")), (QList<std::tuple<Field, int, int>>{{Field::lua, 0, 0}}));
        QCOMPARE(found(qsl("ПРИВЕТ")), (QList<std::tuple<Field, int, int>>{{Field::lua, 1, 7}}));
        QCOMPARE(found(qsl("😀")), (QList<std::tuple<Field, int, int>>{{Field::lua, 2, 3}, {Field::lua, 2, 5}}));
        QVERIFY(found(qsl("ou")).isEmpty());
        QCOMPARE(found(qsl("you")), (QList<std::tuple<Field, int, int>>{{Field::pattern, 0, 1}}));
        QVERIFY(found(qsl("you"), true).isEmpty());
        QVERIFY(session.shutdown(false));
    }

    void test_variablesAreListedAsTheVariablesViewListsThem()
    {
        THeadlessSession session;
        const QString failed = startEmpty(session, qsl("Headless Scripts Variables"));
        QVERIFY2(failed.isEmpty(), qPrintable(failed));
        QVERIFY(session.runLua(qsl(R"lua(headlessTable = {"one", "two", nested = {deep = 3}} headlessText = "words" headlessFlag = true)lua")));

        const auto globals = session.variables({}, false);
        QVERIFY(globals.found);
        const auto global = [&globals](const QString& name) -> std::optional<THeadlessSession::Variable> {
            for (const auto& variable : globals.variables) {
                if (variable.key.name == name) {
                    return variable;
                }
            }
            return std::nullopt;
        };
        QCOMPARE(global(qsl("headlessText"))->type, THeadlessSession::VariableType::string);
        QCOMPARE(global(qsl("headlessText"))->value, qsl("words"));
        QCOMPARE(global(qsl("headlessFlag"))->type, THeadlessSession::VariableType::boolean);
        QCOMPARE(global(qsl("headlessTable"))->type, THeadlessSession::VariableType::table);
        QCOMPARE(global(qsl("headlessTable"))->members, 3);
        QVERIFY(!global(qsl("headlessTable"))->membersIndexed);
        QVERIFY(!global(qsl("_G")));

        const auto members = session.variables({{qsl("headlessTable"), THeadlessSession::VariableType::string}}, false);
        QVERIFY(members.found);
        QStringList keys;
        for (const auto& variable : members.variables) {
            keys << variable.key.name;
        }
        QCOMPARE(keys, QStringList({qsl("1"), qsl("2"), qsl("nested")}));
        const auto nested = session.variables({{qsl("headlessTable"), THeadlessSession::VariableType::string}, {qsl("nested"), THeadlessSession::VariableType::string}}, false);
        QVERIFY(nested.found);
        QCOMPARE(nested.variables.size(), 1);
        QCOMPARE(nested.variables.constFirst().value, qsl("3"));
        QVERIFY(!session.variables({{qsl("headlessText"), THeadlessSession::VariableType::string}}, false).found);
        QVERIFY(session.shutdown(false));
    }
};

#include "HeadlessSessionScriptsTest.moc"
MUDLET_GROUPED_TEST_MAIN(HeadlessSessionScriptsTest)

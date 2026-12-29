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
 * Comprehensive tests for Host::resetProfile_phase1() / resetProfile_phase2().
 * Covers temp item removal, permanent item survival, stopwatches, events,
 * Lua state reinit, sysLoadEvent, flags, UI cleanup, two-phase correctness,
 * ANSI colors, map survival, telnet connection, Geyser reload, double reset,
 * and script event handler re-registration.
 *
 * The mudlet instance and profile are created once in initTestCase().
 * Each test calls resetProfile() at the end (via cleanup()) to restore
 * a clean state for the next test.
 *
 * Run with: ctest -R ResetProfileTest -V
 */

#include <QCryptographicHash>
#include <QDataStream>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <chrono>
#include <QMouseEvent>
#include <QPointer>
#include <QScopeGuard>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "LuaInterface.h"
#include "MudletInstanceCoordinator.h"
#include "TAction.h"
#include "TAlias.h"
#include "TBuffer.h"
#include "TConsoleModel.h"
#include "TEvent.h"
#include "TKey.h"
#include "TLabel.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TMap.h"
#include "TRoomDB.h"
#include "TScript.h"
#include "TTimer.h"
#include "TTrigger.h"
#include "TVar.h"
#include "TelnetServerStub.h"
#include "VarUnit.h"
#include "XMLexport.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "mapInfoContributorManager.h"
#include "mudlet.h"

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

using namespace std::chrono_literals;

class ResetProfileTest : public QObject {
  Q_OBJECT

private:
  QTemporaryDir mConfigDir;
  QByteArray mSavedXdg;
  QTemporaryDir mCacheDir;
  QByteArray mSavedXdgCache;
  TelnetServerStub *mpServer = nullptr;
  Host *mpHost = nullptr;
  const QString mHostname = "ResetProfile-Test";
  QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
  const QString mLocalhost = "localhost";

  void performReset() {
    mpHost->resetProfile_phase1();
    QCoreApplication::processEvents();
  }

  int countTempTriggers() {
    int count = 0;
    for (auto *trigger : mpHost->getTriggerUnit()->getTriggerRootNodeList()) {
      if (trigger->isTemporary()) {
        ++count;
      }
    }
    return count;
  }

  bool luaGlobalIsTrue(const char *name) {
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    lua_getglobal(L, name);
    const bool isTrue = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return isTrue;
  }

  int luaGlobalInt(const char *name) {
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    lua_getglobal(L, name);
    const int value = static_cast<int>(lua_tointeger(L, -1));
    lua_pop(L, 1);
    return value;
  }

  QString bytecodeCachePathFileName() const {
    return qsl("%1/lua-bytecode.dat")
        .arg(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
  }

  QHash<QByteArray, QByteArray> readBytecodeCache() const {
    QHash<QByteArray, QByteArray> entries;
    QFile file(bytecodeCachePathFileName());
    if (file.open(QIODevice::ReadOnly)) {
      QDataStream ifs(&file);
      ifs.setVersion(QDataStream::Qt_5_12);
      QByteArray magic;
      ifs >> magic;
      // Leaves a cache in a format these tests do not know looking empty
      if (magic == QByteArrayLiteral("Mudlet Lua bytecode 1")) {
        ifs >> entries;
      }
    }
    return entries;
  }

  void writeBytecodeCache(const QHash<QByteArray, QByteArray> &entries) const {
    QFile file(bytecodeCachePathFileName());
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QDataStream ofs(&file);
    ofs.setVersion(QDataStream::Qt_5_12);
    ofs << QByteArrayLiteral("Mudlet Lua bytecode 1") << entries;
  }

  // "ok", or what is wrong with the file and line that functions from
  // LuaGlobal.lua's files report
  QString luaGlobalFunctionOrigins() {
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    // A raw string literal here trips up moc
    const int error = luaL_dostring(
        L,
        "local sep = package.config:sub(1, 1)\n"
        "local function check(fn, file, definition)\n"
        "  local info = debug.getinfo(fn, \"S\")\n"
        "  local expected = \"@\" .. nativeLuaGlobalPath .. sep .. (file:gsub(\"/\", sep))\n"
        "  if info.source ~= expected then\n"
        "    return \"source \" .. info.source .. \" is not \" .. expected\n"
        "  end\n"
        "  local lineNumber = 0\n"
        "  for line in io.lines(luaGlobalPath .. \"/\" .. file) do\n"
        "    lineNumber = lineNumber + 1\n"
        "    if line:find(definition, 1, true) then\n"
        "      if info.linedefined == lineNumber then\n"
        "        return nil\n"
        "      end\n"
        "      return file .. \" line \" .. info.linedefined .. \" is not \" .. lineNumber\n"
        "    end\n"
        "  end\n"
        "  return definition .. \" is not in \" .. file\n"
        "end\n"
        "return check(string.cut, \"StringUtils.lua\", \"function string:cut(\")\n"
        "  or check(Geyser.Label.new, \"geyser/GeyserLabel.lua\", \"function Geyser.Label:new (\")\n"
        "  or \"ok\"\n");
    const QString result = QString::fromUtf8(lua_tostring(L, -1));
    lua_pop(L, 1);
    return error ? qsl("error: %1").arg(result) : result;
  }

  int countTempKeys() {
    int count = 0;
    for (auto *key : mpHost->getKeyUnit()->getKeyRootNodeList()) {
      if (key->isTemporary()) {
        ++count;
      }
    }
    return count;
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
    // Where the platform honours it, keeps the bytecode cache this test
    // tampers with away from the developer's own. Elsewhere the tests use the
    // real one, which every reset leaves holding freshly compiled entries.
    QVERIFY(mCacheDir.isValid());
    mSavedXdgCache = qgetenv("XDG_CACHE_HOME");
    qputenv("XDG_CACHE_HOME", mCacheDir.path().toUtf8());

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
    mSavedXdgCache.isNull() ? qunsetenv("XDG_CACHE_HOME")
                            : qputenv("XDG_CACHE_HOME", mSavedXdgCache);
  }

  // Per-test cleanup: reset the profile so each test starts from clean state.
  // Tests that exercise resetProfile() themselves may leave the profile already
  // reset, which is fine — a second reset is harmless.
  void cleanup() {
    if (mpHost && !mpHost->mResetProfile) {
      performReset();
    } else if (mpHost && mpHost->mResetProfile) {
      QCoreApplication::processEvents();
    }
  }

  // -----------------------------------------------------------------------
  // Group 1: Temporary Item Removal (#761)
  // -----------------------------------------------------------------------

  void test_tempTriggersRemovedAfterReset() {
    // preinstalled packages (the starter UI) register their own temp triggers
    // and re-register them when the profile comes back, so the count after a
    // reset returns to that baseline rather than zero
    const int baseline = countTempTriggers();
    int id = mpHost->mLuaInterpreter.startTempTrigger(qsl("test_pattern"),
                                                      qsl(""), -1);
    QVERIFY(id > 0);
    QVERIFY(countTempTriggers() > baseline);

    performReset();

    QCOMPARE(countTempTriggers(), baseline);
  }

  void test_silencingIsOffAfterReset() {
    QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("setSilenced(true)")));
    QVERIFY(mpHost->mainConsoleModel().mFormatCurrent.isSilenced());

    performReset();

    QVERIFY(!mpHost->mainConsoleModel().mFormatCurrent.isSilenced());
  }

  void test_tempAliasesRemovedAfterReset() {
    int id =
        mpHost->mLuaInterpreter.startTempAlias(qsl("^test_alias$"), qsl(""));
    QVERIFY(id > 0);
    QVERIFY(mpHost->getAliasUnit()->getAlias(id) != nullptr);

    performReset();

    // Our specific temp alias should be gone (Lua scripts may create their own
    // via sysLoadEvent)
    QVERIFY2(mpHost->getAliasUnit()->getAlias(id) == nullptr,
             "Temp alias should be removed after reset");
  }

  void test_tempTimersRemovedAfterReset() {
    auto result = mpHost->mLuaInterpreter.startTempTimer(60.0, qsl(""));
    int id = result.first;
    QVERIFY(id > 0);
    QVERIFY(mpHost->getTimerUnit()->getTimer(id) != nullptr);

    performReset();

    QVERIFY2(mpHost->getTimerUnit()->getTimer(id) == nullptr,
             "Temp timer should be removed after reset");
  }

  void test_tempKeysRemovedAfterReset() {
    int modifier = Qt::NoModifier;
    int keycode = Qt::Key_F12;
    int id = mpHost->mLuaInterpreter.startTempKey(modifier, keycode, qsl("")).first;
    QVERIFY(id > 0);
    QVERIFY(countTempKeys() > 0);

    performReset();

    QCOMPARE(countTempKeys(), 0);
  }

  // -----------------------------------------------------------------------
  // Group 2: Permanent Item Survival
  // -----------------------------------------------------------------------

  void test_permanentTriggerSurvivesReset() {
    QStringList patterns;
    patterns << qsl("perm_test_pattern");
    auto [id, msg] = mpHost->mLuaInterpreter.startPermSubstringTrigger(
        qsl("perm_trigger"), qsl(""), patterns, qsl(""));
    QVERIFY2(id > 0, qPrintable(msg));

    performReset();

    bool found = false;
    for (auto *trigger : mpHost->getTriggerUnit()->getTriggerRootNodeList()) {
      if (trigger->getID() == id) {
        found = true;
        QVERIFY(trigger->isActive());
        break;
      }
    }
    QVERIFY2(found, "Permanent trigger not found after reset");
  }

  void test_permanentAliasSurvivesReset() {
    auto [id, msg] = mpHost->mLuaInterpreter.startPermAlias(
        qsl("perm_alias"), qsl(""), qsl("^perm_test$"), qsl(""));
    QVERIFY2(id > 0, qPrintable(msg));

    performReset();

    bool found = false;
    for (auto *alias : mpHost->getAliasUnit()->getAliasRootNodeList()) {
      if (alias->getID() == id) {
        found = true;
        QVERIFY(alias->isActive());
        break;
      }
    }
    QVERIFY2(found, "Permanent alias not found after reset");
  }

  void test_permanentTimerSurvivesReset() {
    auto [id, msg] = mpHost->mLuaInterpreter.startPermTimer(
        qsl("perm_timer"), qsl(""), 300.0, qsl(""));
    QVERIFY2(id > 0, qPrintable(msg));

    performReset();

    bool found = false;
    for (auto *timer : mpHost->getTimerUnit()->getTimerRootNodeList()) {
      if (timer->getID() == id) {
        found = true;
        break;
      }
    }
    QVERIFY2(found, "Permanent timer not found after reset");
  }

  // A reset closes the Lua state every item's compiled function lived in, and
  // the units' compileAll() rebuilds them in the new one. An item the user had
  // switched off at the time has to come back with its function as well, or
  // switching it on afterwards runs nothing but "attempt to call a nil value".
  void test_disabledAliasRunsItsScriptAfterResetAndEnable() {
    auto [id, msg] = mpHost->mLuaInterpreter.startPermAlias(
        qsl("resetDisabledAlias"), qsl(""), qsl("^resetDisabledAliasProbe$"),
        qsl("resetDisabledAliasRan = true"));
    QVERIFY2(id > 0, qPrintable(msg));
    QVERIFY(mpHost->getAliasUnit()->disableAlias(qsl("resetDisabledAlias")));

    performReset();

    QVERIFY(mpHost->getAliasUnit()->enableAlias(qsl("resetDisabledAlias")));
    QVERIFY(!luaGlobalIsTrue("resetDisabledAliasRan"));
    QVERIFY(mpHost->getAliasUnit()->processDataStream(
        qsl("resetDisabledAliasProbe")));
    QVERIFY2(luaGlobalIsTrue("resetDisabledAliasRan"),
             "an alias switched off during a reset must run its script once "
             "switched back on");
    QVERIFY(mpHost->getAliasUnit()->disableAlias(qsl("resetDisabledAlias")));
  }

  void test_disabledTriggerRunsItsScriptAfterResetAndEnable() {
    auto [id, msg] = mpHost->mLuaInterpreter.startPermSubstringTrigger(
        qsl("resetDisabledTrigger"), qsl(""),
        QStringList{qsl("resetDisabledTriggerProbe")},
        qsl("resetDisabledTriggerRan = true"));
    QVERIFY2(id > 0, qPrintable(msg));
    QVERIFY(
        mpHost->getTriggerUnit()->disableTrigger(qsl("resetDisabledTrigger")));

    performReset();

    QVERIFY(
        mpHost->getTriggerUnit()->enableTrigger(qsl("resetDisabledTrigger")));
    QVERIFY(!luaGlobalIsTrue("resetDisabledTriggerRan"));
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QCOMPARE(luaL_dostring(L, "feedTriggers('resetDisabledTriggerProbe\\n')"),
             0);
    QVERIFY2(luaGlobalIsTrue("resetDisabledTriggerRan"),
             "a trigger switched off during a reset must run its script once "
             "switched back on");
    QVERIFY(
        mpHost->getTriggerUnit()->disableTrigger(qsl("resetDisabledTrigger")));
  }

  void test_disabledTimerRunsItsScriptAfterResetAndEnable() {
    // permTimer() makes its timer switched off
    auto [id, msg] = mpHost->mLuaInterpreter.startPermTimer(
        qsl("resetDisabledTimer"), qsl(""), 0.05,
        qsl("resetDisabledTimerRan = true"));
    QVERIFY2(id > 0, qPrintable(msg));
    QVERIFY(!mpHost->getTimerUnit()->getTimer(id)->isActive());

    performReset();

    QVERIFY(mpHost->getTimerUnit()->enableTimer(qsl("resetDisabledTimer")));
    QVERIFY(!luaGlobalIsTrue("resetDisabledTimerRan"));
    QTRY_VERIFY2_WITH_TIMEOUT(
        luaGlobalIsTrue("resetDisabledTimerRan"),
        "a timer switched off during a reset must run its script once "
        "switched back on",
        2s);
    QVERIFY(mpHost->getTimerUnit()->disableTimer(qsl("resetDisabledTimer")));
  }

  void test_disabledKeyRunsItsScriptAfterResetAndEnable() {
    QString name = qsl("resetDisabledKey");
    QString parent;
    int keyCode = Qt::Key_F11;
    int modifier = Qt::NoModifier;
    QString script = qsl("resetDisabledKeyRan = true");
    auto [id, msg] = mpHost->mLuaInterpreter.startPermKey(name, parent, keyCode,
                                                          modifier, script);
    QVERIFY2(id > 0, qPrintable(msg));
    QVERIFY(mpHost->getKeyUnit()->disableKey(qsl("resetDisabledKey")));

    performReset();

    QVERIFY(mpHost->getKeyUnit()->enableKey(qsl("resetDisabledKey")));
    QVERIFY(!luaGlobalIsTrue("resetDisabledKeyRan"));
    QVERIFY(mpHost->getKeyUnit()->processDataStream(Qt::Key_F11,
                                                     Qt::NoModifier));
    QVERIFY2(luaGlobalIsTrue("resetDisabledKeyRan"),
             "a key switched off during a reset must run its script once "
             "switched back on");
    QVERIFY(mpHost->getKeyUnit()->disableKey(qsl("resetDisabledKey")));
  }

  void test_childOfADisabledAliasGroupRunsItsScriptAfterResetAndEnable() {
    auto *group = new TAlias(qsl("resetDisabledAliasGroup"), mpHost);
    group->setIsFolder(true);
    group->setIsActive(false);
    QVERIFY(mpHost->getAliasUnit()->registerAlias(group));
    auto *child = new TAlias(group, mpHost);
    child->setName(qsl("resetDisabledAliasGroupChild"));
    child->setRegexCode(qsl("^resetDisabledAliasGroupChild$"));
    child->setIsActive(true);
    QVERIFY(mpHost->getAliasUnit()->registerAlias(child));
    QVERIFY(child->setScript(qsl("resetDisabledAliasGroupChildRan = true")));

    performReset();

    group->setIsActive(true);
    QVERIFY(!luaGlobalIsTrue("resetDisabledAliasGroupChildRan"));
    QVERIFY(mpHost->getAliasUnit()->processDataStream(
        qsl("resetDisabledAliasGroupChild")));
    QVERIFY2(luaGlobalIsTrue("resetDisabledAliasGroupChildRan"),
             "an alias in a group switched off during a reset must run its "
             "script once the group is switched back on");
    delete group;
  }

  void test_disabledScriptRunsAfterResetAndEnable() {
    const QString eventName = qsl("resetDisabledScriptEvent");
    // permScript() makes its script switched off
    auto [id, msg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetDisabledScript"), QString(),
        qsl("function resetDisabledScript() resetDisabledScriptRan = true "
            "end"));
    QVERIFY2(id > 0, qPrintable(msg));
    auto *pScript = mpHost->getScriptUnit()->getScript(id);
    QVERIFY(!pScript->isActive());
    pScript->setEventHandlerList({eventName});

    performReset();

    QVERIFY(mpHost->getScriptUnit()->enableScript(qsl("resetDisabledScript")));
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QCOMPARE(luaL_dostring(
                 L, "raiseEvent('resetDisabledScriptEvent')"),
             0);
    QVERIFY2(luaGlobalIsTrue("resetDisabledScriptRan"),
             "a script switched off during a reset must answer its event "
             "once switched back on");
    delete pScript;
  }

  void test_scriptInADisabledGroupRunsAfterResetAndEnable() {
    auto [groupId, groupMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetDisabledScriptGroup"), QString(), QString());
    QVERIFY2(groupId > 0, qPrintable(groupMsg));
    auto [id, msg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetDisabledScriptGroupChild"), qsl("resetDisabledScriptGroup"),
        qsl("resetDisabledScriptGroupChildRan = true"));
    QVERIFY2(id > 0, qPrintable(msg));
    auto *pChild = mpHost->getScriptUnit()->getScript(id);
    pChild->setIsActive(true);

    performReset();

    QVERIFY(!luaGlobalIsTrue("resetDisabledScriptGroupChildRan"));
    QVERIFY(mpHost->getScriptUnit()->enableScript(
        qsl("resetDisabledScriptGroup")));
    QVERIFY2(luaGlobalIsTrue("resetDisabledScriptGroupChildRan"),
             "a script in a group switched off during a reset must run once "
             "the group is switched back on");
    delete mpHost->getScriptUnit()->getScript(groupId);
  }

  void test_scriptSwitchingOnItsOwnGroupRunsOnce() {
    auto [groupId, groupMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetSelfEnablingGroup"), QString(), QString());
    QVERIFY2(groupId > 0, qPrintable(groupMsg));
    auto [id, msg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetSelfEnablingChild"), qsl("resetSelfEnablingGroup"),
        qsl("resetSelfEnablingRuns = (resetSelfEnablingRuns or 0) + 1 "
            "enableScript('resetSelfEnablingGroup')"));
    QVERIFY2(id > 0, qPrintable(msg));
    QCOMPARE(luaGlobalInt("resetSelfEnablingRuns"), 1);
    // Creating it ran the body, which switched the group on
    QVERIFY(mpHost->getScriptUnit()->disableScript(
        qsl("resetSelfEnablingGroup")));

    performReset();

    QVERIFY(mpHost->getScriptUnit()->enableScript(
        qsl("resetSelfEnablingGroup")));
    QCOMPARE(luaGlobalInt("resetSelfEnablingRuns"), 1);
    delete mpHost->getScriptUnit()->getScript(groupId);
  }

  void test_disabledScriptRunsAfterLoadAndEnable() {
    auto *scriptUnit = mpHost->getScriptUnit();
    // As when a profile loads: bodies run in compileAll(), not as each script is read
    mpHost->mBlockScriptCompile = true;
    auto *pScript = new TScript(nullptr, mpHost);
    scriptUnit->registerScript(pScript);
    pScript->setName(qsl("loadDisabledScript"));
    pScript->setScript(qsl("function loadDisabledScript() "
                           "loadDisabledScriptRan = true end"));
    pScript->setEventHandlerList({qsl("loadDisabledScriptEvent")});
    mpHost->mBlockScriptCompile = false;
    scriptUnit->compileAll(true);

    QVERIFY(scriptUnit->enableScript(qsl("loadDisabledScript")));
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QCOMPARE(luaL_dostring(L, "raiseEvent('loadDisabledScriptEvent')"), 0);
    QVERIFY2(luaGlobalIsTrue("loadDisabledScriptRan"),
             "a script switched off at load must answer its event once "
             "switched on");
    delete pScript;
  }

  void test_switchingAScriptOnAgainDoesNotRunItAgain() {
    auto [id, msg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetToggledScript"), QString(),
        qsl("resetToggledRuns = (resetToggledRuns or 0) + 1"));
    QVERIFY2(id > 0, qPrintable(msg));

    performReset();

    auto *scriptUnit = mpHost->getScriptUnit();
    QVERIFY(scriptUnit->enableScript(qsl("resetToggledScript")));
    QVERIFY(scriptUnit->disableScript(qsl("resetToggledScript")));
    QVERIFY(scriptUnit->enableScript(qsl("resetToggledScript")));
    QCOMPARE(luaGlobalInt("resetToggledRuns"), 1);
    delete scriptUnit->getScript(id);
  }

  void test_bodyThatStoppedPartWayIsNotRunAgain() {
    auto [groupId, groupMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetFailingGroup"), QString(), QString());
    QVERIFY2(groupId > 0, qPrintable(groupMsg));
    // permScript() refuses a body that fails, as it runs it
    mpHost->mBlockScriptCompile = true;
    auto [id, msg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetFailingChild"), qsl("resetFailingGroup"),
        qsl("resetFailingRuns = (resetFailingRuns or 0) + 1 error('stop')"));
    QVERIFY2(id > 0, qPrintable(msg));
    mpHost->mBlockScriptCompile = false;

    performReset();

    auto *scriptUnit = mpHost->getScriptUnit();
    QVERIFY(scriptUnit->enableScript(qsl("resetFailingGroup")));
    QVERIFY(scriptUnit->disableScript(qsl("resetFailingGroup")));
    QVERIFY(scriptUnit->enableScript(qsl("resetFailingGroup")));
    QCOMPARE(luaGlobalInt("resetFailingRuns"), 1);
    delete scriptUnit->getScript(groupId);
  }

  void test_bodyThatFailsWhenSwitchedOnIsReported() {
    auto [groupId, groupMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetWarnedGroup"), QString(), QString());
    QVERIFY2(groupId > 0, qPrintable(groupMsg));
    // permScript() refuses a body that fails, as it runs it
    mpHost->mBlockScriptCompile = true;
    auto [id, msg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetWarnedChild"), qsl("resetWarnedGroup"), qsl("error('stop')"));
    QVERIFY2(id > 0, qPrintable(msg));
    auto [offId, offMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetUnwarnedChild"), qsl("resetWarnedGroup"), qsl("error('stop')"));
    QVERIFY2(offId > 0, qPrintable(offMsg));
    mpHost->mBlockScriptCompile = false;
    mpHost->getScriptUnit()->getScript(id)->setIsActive(true);

    performReset();

    QVERIFY(mpHost->getScriptUnit()->enableScript(qsl("resetWarnedGroup")));
    TBuffer &buffer = mpHost->mainConsoleModel().buffer;
    // Joined: the console wraps a long line
    QString console;
    for (int i = 0; i <= buffer.getLastLineNumber(); ++i) {
      console += buffer.line(i);
    }
    const bool reported = console.contains(
        qsl("failed to run when switched on or moved into a switched on "
            "group: \"resetWarnedChild\""));
    const bool offChildReported = console.contains(qsl("resetUnwarnedChild"));
    QVERIFY2(reported, "a body that fails when its script is switched on "
                       "must be reported in the main console");
    QVERIFY2(!offChildReported, "a script switched off itself is left out, as "
                                "the load report leaves it out");
    delete mpHost->getScriptUnit()->getScript(groupId);
  }

  void test_scriptMovedIntoASwitchedOnGroupRunsItsBody() {
    auto *scriptUnit = mpHost->getScriptUnit();
    auto [offId, offMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetMoveFromGroup"), QString(), QString());
    QVERIFY2(offId > 0, qPrintable(offMsg));
    auto [onId, onMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetMoveToGroup"), QString(), QString());
    QVERIFY2(onId > 0, qPrintable(onMsg));
    scriptUnit->getScript(onId)->setIsActive(true);
    auto [id, msg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetMovedScript"), qsl("resetMoveFromGroup"),
        qsl("resetMovedRuns = (resetMovedRuns or 0) + 1"));
    QVERIFY2(id > 0, qPrintable(msg));
    scriptUnit->getScript(id)->setIsActive(true);

    performReset();

    QCOMPARE(luaGlobalInt("resetMovedRuns"), 0);
    scriptUnit->reParentScript(id, offId, onId, -1, -1);
    QCOMPARE(luaGlobalInt("resetMovedRuns"), 1);
    delete scriptUnit->getScript(offId);
    delete scriptUnit->getScript(onId);
  }

  void test_scriptSwitchingOnItsOwnGroupDuringResetRunsOnce() {
    auto [groupId, groupMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetDuringSelfEnablingGroup"), QString(), QString());
    QVERIFY2(groupId > 0, qPrintable(groupMsg));
    auto [id, msg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetDuringSelfEnablingChild"), qsl("resetDuringSelfEnablingGroup"),
        qsl("resetDuringSelfEnablingRuns = (resetDuringSelfEnablingRuns or 0) "
            "+ 1 enableScript('resetDuringSelfEnablingGroup')"));
    QVERIFY2(id > 0, qPrintable(msg));

    performReset();

    QCOMPARE(luaGlobalInt("resetDuringSelfEnablingRuns"), 1);
    delete mpHost->getScriptUnit()->getScript(groupId);
  }

  void test_scriptSwitchingOnALaterScriptDuringResetRunsItOnce() {
    auto [firstId, firstMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetEnablerScript"), QString(),
        qsl("enableScript('resetEnabledLaterScript')"));
    QVERIFY2(firstId > 0, qPrintable(firstMsg));
    // permScript() makes its scripts switched off; the later one stays so
    mpHost->getScriptUnit()->getScript(firstId)->setIsActive(true);
    auto [laterId, laterMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetEnabledLaterScript"), QString(),
        qsl("resetEnabledLaterRuns = (resetEnabledLaterRuns or 0) + 1"));
    QVERIFY2(laterId > 0, qPrintable(laterMsg));

    performReset();

    QCOMPARE(luaGlobalInt("resetEnabledLaterRuns"), 1);
    delete mpHost->getScriptUnit()->getScript(firstId);
    delete mpHost->getScriptUnit()->getScript(laterId);
  }

  void test_scriptSwitchedOnDuringResetRunsInItsTurn() {
    auto *scriptUnit = mpHost->getScriptUnit();
    auto [enablerId, enablerMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetOrderEnabler"), QString(),
        qsl("enableScript('resetOrderTarget')"));
    QVERIFY2(enablerId > 0, qPrintable(enablerMsg));
    scriptUnit->getScript(enablerId)->setIsActive(true);
    auto [libraryId, libraryMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetOrderLibrary"), QString(), qsl("resetOrderLibraryValue = 42"));
    QVERIFY2(libraryId > 0, qPrintable(libraryMsg));
    scriptUnit->getScript(libraryId)->setIsActive(true);
    auto [targetId, targetMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetOrderTarget"), QString(),
        qsl("resetOrderTargetSaw = resetOrderLibraryValue"));
    QVERIFY2(targetId > 0, qPrintable(targetMsg));

    performReset();

    QCOMPARE(luaGlobalInt("resetOrderTargetSaw"), 42);
    delete scriptUnit->getScript(enablerId);
    delete scriptUnit->getScript(libraryId);
    delete scriptUnit->getScript(targetId);
  }

  void test_earlierScriptSwitchedOnDuringResetRunsAtOnce() {
    auto *scriptUnit = mpHost->getScriptUnit();
    auto [modesId, modesMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetEarlierModes"), QString(),
        qsl("resetEarlierModesRuns = (resetEarlierModesRuns or 0) + 1"));
    QVERIFY2(modesId > 0, qPrintable(modesMsg));
    auto [initId, initMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetEarlierInit"), QString(),
        qsl("enableScript('resetEarlierModes') resetEarlierInitSaw = resetEarlierModesRuns or 0"));
    QVERIFY2(initId > 0, qPrintable(initMsg));
    scriptUnit->getScript(initId)->setIsActive(true);
    // The init body's enableScript() switched it on at creation
    scriptUnit->getScript(modesId)->setIsActive(false);

    performReset();

    QCOMPARE(luaGlobalInt("resetEarlierInitSaw"), 1);
    QCOMPARE(luaGlobalInt("resetEarlierModesRuns"), 1);
    delete scriptUnit->getScript(modesId);
    delete scriptUnit->getScript(initId);
  }

  void test_scriptSetByAnEarlierBodyDuringResetRunsOnce() {
    auto *scriptUnit = mpHost->getScriptUnit();
    // Postponed: the script it sets does not exist yet
    mpHost->mBlockScriptCompile = true;
    auto [setterId, setterMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetLateSetter"), QString(),
        qsl("setScript('resetLateChild', 'resetLateChildRuns = (resetLateChildRuns or 0) + 1')"));
    mpHost->mBlockScriptCompile = false;
    QVERIFY2(setterId > 0, qPrintable(setterMsg));
    scriptUnit->getScript(setterId)->setIsActive(true);
    auto [groupId, groupMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetLateGroup"), QString(), QString());
    QVERIFY2(groupId > 0, qPrintable(groupMsg));
    auto [childId, childMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetLateChild"), qsl("resetLateGroup"), QString());
    QVERIFY2(childId > 0, qPrintable(childMsg));
    scriptUnit->getScript(childId)->setIsActive(true);

    performReset();

    QCOMPARE(luaGlobalInt("resetLateChildRuns"), 1);
    scriptUnit->enableScript(qsl("resetLateGroup"));
    QCOMPARE(luaGlobalInt("resetLateChildRuns"), 1);
    delete scriptUnit->getScript(setterId);
    delete scriptUnit->getScript(groupId);
  }

  void test_scriptSwitchingOnItsOwnGroupLeavesItsSiblingsInOrder() {
    auto [groupId, groupMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetSiblingOrderGroup"), QString(), QString());
    QVERIFY2(groupId > 0, qPrintable(groupMsg));
    auto [firstId, firstMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetSiblingOrderFirst"), qsl("resetSiblingOrderGroup"),
        qsl("enableScript('resetSiblingOrderGroup') "
            "resetSiblingOrderFirstDone = true"));
    QVERIFY2(firstId > 0, qPrintable(firstMsg));
    auto [secondId, secondMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetSiblingOrderSecond"), qsl("resetSiblingOrderGroup"),
        qsl("resetSiblingOrderSecondSaw = resetSiblingOrderFirstDone"));
    QVERIFY2(secondId > 0, qPrintable(secondMsg));
    QVERIFY(mpHost->getScriptUnit()->disableScript(
        qsl("resetSiblingOrderGroup")));

    performReset();

    QVERIFY(mpHost->getScriptUnit()->enableScript(
        qsl("resetSiblingOrderGroup")));
    QVERIFY2(luaGlobalIsTrue("resetSiblingOrderSecondSaw"),
             "a script must run after the sibling before it has finished");
    delete mpHost->getScriptUnit()->getScript(groupId);
  }

  void test_enablingDoesNotRunAScriptWhosePackageWasJustUninstalled() {
    const QString packageName = qsl("resetEnableUninstalledPackage");
    mpHost->mInstalledPackages << packageName;
    auto *scriptUnit = mpHost->getScriptUnit();
    // Neither body may run before the reset
    mpHost->mBlockScriptCompile = true;
    auto *pUninstaller = new TScript(nullptr, mpHost);
    scriptUnit->registerScript(pUninstaller);
    pUninstaller->setName(qsl("resetEnableSameName"));
    pUninstaller->setScript(
        qsl("uninstallPackage('%1')").arg(packageName));
    auto *pPackaged = new TScript(nullptr, mpHost);
    scriptUnit->registerScript(pPackaged);
    pPackaged->mPackageName = packageName;
    pPackaged->setName(qsl("resetEnableSameName"));
    pPackaged->setScript(qsl("resetEnableUninstalledRan = true"));
    mpHost->mBlockScriptCompile = false;
    const int uninstallerId = pUninstaller->getID();

    performReset();

    QVERIFY(scriptUnit->enableScript(qsl("resetEnableSameName")));
    QVERIFY2(!mpHost->mInstalledPackages.contains(packageName),
             "the package was not uninstalled");
    QVERIFY2(!luaGlobalIsTrue("resetEnableUninstalledRan"),
             "a script whose package was uninstalled must not run");
    QVERIFY2(!pPackaged->shouldBeActive(),
             "a script whose package was uninstalled must stay switched off");
    scriptUnit->doCleanup();
    delete scriptUnit->getScript(uninstallerId);
  }

  void test_handlerOfALaterScriptIsNotCalledBeforeItsBodyRuns() {
    auto [raiserId, raiserMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetEarlyRaiser"), QString(),
        qsl("function resetLateHandler() resetLateHandlerCalledEarly = true "
            "end raiseEvent('resetLateEvent')"));
    QVERIFY2(raiserId > 0, qPrintable(raiserMsg));
    mpHost->getScriptUnit()->getScript(raiserId)->setIsActive(true);
    auto [handlerId, handlerMsg] = mpHost->mLuaInterpreter.createPermScript(
        qsl("resetLateHandler"), QString(), qsl("resetLateHandlerBodyRan = true"));
    QVERIFY2(handlerId > 0, qPrintable(handlerMsg));
    auto *pHandler = mpHost->getScriptUnit()->getScript(handlerId);
    pHandler->setIsActive(true);
    pHandler->setEventHandlerList({qsl("resetLateEvent")});

    performReset();

    QVERIFY(luaGlobalIsTrue("resetLateHandlerBodyRan"));
    QVERIFY2(!luaGlobalIsTrue("resetLateHandlerCalledEarly"),
             "an event handler must not be called before its script's body "
             "has run");
    delete mpHost->getScriptUnit()->getScript(raiserId);
    delete pHandler;
  }

  void test_buttonOnAHiddenToolbarRunsItsScriptAfterResetAndShow() {
    auto *actionUnit = mpHost->getActionUnit();
    auto *toolbar = new TAction(qsl("resetHiddenToolbar"), mpHost);
    toolbar->setIsFolder(true);
    toolbar->setIsActive(true);
    QVERIFY(actionUnit->registerAction(toolbar));
    auto *button = new TAction(toolbar, mpHost);
    button->setName(qsl("resetHiddenToolbarButton"));
    button->setIsActive(true);
    QVERIFY(actionUnit->registerAction(button));
    QVERIFY(button->setScript(qsl("resetHiddenToolbarButtonRan = true")));
    QVERIFY(actionUnit->hideToolBar(qsl("resetHiddenToolbar")).first);

    performReset();

    QVERIFY(actionUnit->showToolBar(qsl("resetHiddenToolbar")).first);
    QVERIFY(!luaGlobalIsTrue("resetHiddenToolbarButtonRan"));
    button->execute();
    QVERIFY2(luaGlobalIsTrue("resetHiddenToolbarButtonRan"),
             "a button on a toolbar hidden during a reset must run its script "
             "once the toolbar is shown again");
    delete toolbar;
  }

  // -----------------------------------------------------------------------
  // Group 3: Stopwatch Handling (#4715)
  // -----------------------------------------------------------------------

  void test_nonPersistentStopWatchRemovedAfterReset() {
    mpHost->mBlockStopWatchCreation = false;
    auto result = mpHost->createStopWatch(qsl("test_sw"));
    int id = result.first;
    QVERIFY2(id > 0, qPrintable(result.second));
    QVERIFY(mpHost->getStopWatch(id) != nullptr);

    performReset();

    QVERIFY2(mpHost->getStopWatch(id) == nullptr,
             "Non-persistent stopwatch should be removed after reset");
  }

  void test_persistentStopWatchSurvivesReset() {
    mpHost->mBlockStopWatchCreation = false;
    auto result = mpHost->createStopWatch(qsl("persistent_sw"));
    int id = result.first;
    QVERIFY2(id > 0, qPrintable(result.second));
    mpHost->makeStopWatchPersistent(id, true);

    performReset();

    auto *sw = mpHost->getStopWatch(id);
    QVERIFY2(sw != nullptr, "Persistent stopwatch should survive reset");
    QVERIFY(sw->persistent());
  }

  void test_stopWatchCreationBlockedDuringReset() {
    mpHost->mBlockStopWatchCreation = false;

    mpHost->resetProfile_phase1();
    // Blocked until phase2 has the new Lua state ready
    auto result = mpHost->createStopWatch(qsl("blocked_sw"));
    QCOMPARE(result.first, 0);

    QCoreApplication::processEvents();

    // After phase2, creation should work again
    auto result2 = mpHost->createStopWatch(qsl("unblocked_sw"));
    QVERIFY2(result2.first > 0,
             "Stopwatch creation should work after reset completes");
  }

  void test_scriptCreatesItsStopWatchWhenResetRunsIt() {
    const QString watchName = qsl("loadTimeStopWatch");
    mpHost->mBlockStopWatchCreation = false;
    auto *pScript = new TScript(qsl("stopWatchAtLoadScript"), mpHost);
    const auto removeScript = qScopeGuard([pScript]() { delete pScript; });
    pScript->setScript(
        qsl("loadTimeStopWatchId = createStopWatch(\"%1\")").arg(watchName));
    mpHost->getScriptUnit()->registerScript(pScript);
    pScript->setIsActive(true);
    pScript->compile();
    QVERIFY(mpHost->findStopWatchId(watchName) > 0);

    performReset();

    const int id = mpHost->findStopWatchId(watchName);
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    lua_getglobal(L, "loadTimeStopWatchId");
    const int luaId =
        lua_isnumber(L, -1) ? static_cast<int>(lua_tointeger(L, -1)) : 0;
    lua_pop(L, 1);
    QVERIFY2(id > 0,
             "A script run by the reset should be able to create its stopwatch");
    QCOMPARE(luaId, id);
  }

  // The reset's teardown still runs code on the old Lua state (sysMediaFinished
  // handlers, the DeferredDelete drain used here), and a stopwatch made there
  // would outlive the reset that was meant to remove it
  void test_stopWatchCreationStaysBlockedThroughResetTeardown() {
    const QString watchName = qsl("teardown_sw");
    QPointer<QObject> doomed = new QObject;
    int teardownId = -1;
    const auto destroyedConnection =
        connect(doomed, &QObject::destroyed, this,
                [this, &teardownId, watchName]() {
                  teardownId = mpHost->createStopWatch(watchName).first;
                });
    const auto resettingConnection =
        connect(mpHost, &Host::signal_profileResetting, doomed.data(),
                &QObject::deleteLater);

    performReset();
    disconnect(resettingConnection);
    disconnect(destroyedConnection);
    const bool drainedByReset = doomed.isNull();
    delete doomed.data();

    QVERIFY2(drainedByReset,
             "The reset never drained the deleteLater() posted while it ran");
    QCOMPARE(teardownId, 0);
    QCOMPARE(mpHost->findStopWatchId(watchName), 0);
  }

  // Finalisers on the old Lua state run inside initLuaGlobals()'s lua_close(),
  // the last point of the teardown
  void test_stopWatchCreationStaysBlockedInFinalisersRunByReset() {
    QTemporaryDir markerDir;
    QVERIFY(markerDir.isValid());
    const QString markerPath = markerDir.filePath(qsl("finaliser-ran"));
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    lua_pushstring(L, markerPath.toUtf8().constData());
    lua_setglobal(L, "resetGcMarkerPath");
    QCOMPARE(luaL_dostring(
                 L, "resetGcProxy = newproxy(true)\n"
                    "getmetatable(resetGcProxy).__gc = function()\n"
                    "  createStopWatch('gc_sw')\n"
                    "  io.open(resetGcMarkerPath, 'w'):close()\n"
                    "end"),
             0);

    performReset();

    QVERIFY2(QFileInfo::exists(markerPath),
             "The finaliser did not run during the reset");
    QCOMPARE(mpHost->findStopWatchId(qsl("gc_sw")), 0);
  }

  void test_refusedResetLeavesStopWatchCreationWorking() {
    mpHost->mLuaInterpreter.enterNestedEventLoop();
    const bool started = mpHost->resetProfile_phase1();
    mpHost->mLuaInterpreter.leaveNestedEventLoop();
    QVERIFY(!started);

    const auto result =
        mpHost->createStopWatch(qsl("after_refused_reset"));
    QVERIFY2(result.first > 0, qPrintable(result.second));
  }

  // -----------------------------------------------------------------------
  // Group 4: Event System Cleanup (#4970, #7698)
  // -----------------------------------------------------------------------

  void test_eventHandlerMapClearedAfterReset() {
    mpHost->mEventHandlerMap[qsl("testEvent")] = QList<TScript *>();
    QVERIFY(!mpHost->mEventHandlerMap.isEmpty());

    performReset();

    // mEventHandlerMap is cleared, then repopulated by compileAll
    // re-registering script handlers. Our manually-inserted "testEvent" entry
    // should be gone.
    QVERIFY2(!mpHost->mEventHandlerMap.contains(qsl("testEvent")),
             "Manually inserted event handler should be cleared after reset");
  }

  void test_anonymousEventHandlersClearedAfterReset() {
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    luaL_dostring(
        L, "function anonHandlerTestFunc() anonHandlerCalled = true end");
    mpHost->registerAnonymousEventHandler(qsl("testAnonymousEvent"),
                                          qsl("anonHandlerTestFunc"));

    performReset();

    // The Lua function no longer exists in the new state
    lua_State *newL = mpHost->mLuaInterpreter.getLuaGlobalState();
    lua_getglobal(newL, "anonHandlerTestFunc");
    QVERIFY2(lua_isnil(newL, -1), "Lua function referenced by anonymous "
                                  "handler should not exist in new Lua state");
    lua_pop(newL, 1);

    // Raise the event - if the anonymous handler map was properly cleared,
    // this won't attempt to call the now-nonexistent function
    TEvent event{};
    event.mArgumentList.append(qsl("testAnonymousEvent"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mpHost->raiseEvent(event);
  }

  // -----------------------------------------------------------------------
  // Group 5: Lua State Reinitialization (#3692)
  // -----------------------------------------------------------------------

  void test_luaCustomGlobalsClearedAfterReset() {
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QVERIFY(L);
    luaL_dostring(L, "resetProfileTestGlobal = 42");

    lua_getglobal(L, "resetProfileTestGlobal");
    QVERIFY(!lua_isnil(L, -1));
    lua_pop(L, 1);

    performReset();

    lua_State *newL = mpHost->mLuaInterpreter.getLuaGlobalState();
    lua_getglobal(newL, "resetProfileTestGlobal");
    QVERIFY2(lua_isnil(newL, -1),
             "Custom Lua global should be gone after reset");
    lua_pop(newL, 1);
  }

  void test_luaStandardFunctionsAvailableAfterReset() {
    performReset();

    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QVERIFY(L);

    lua_getglobal(L, "assert");
    QVERIFY2(!lua_isnil(L, -1), "assert should be available after reset");
    lua_pop(L, 1);

    lua_getglobal(L, "pcall");
    QVERIFY2(!lua_isnil(L, -1), "pcall should be available after reset");
    lua_pop(L, 1);

    lua_getglobal(L, "string");
    QVERIFY2(!lua_isnil(L, -1),
             "string library should be available after reset");
    lua_pop(L, 1);

    lua_getglobal(L, "table");
    QVERIFY2(!lua_isnil(L, -1),
             "table library should be available after reset");
    lua_pop(L, 1);
  }

  void test_luaStateIsNewAfterReset() {
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QVERIFY(L);
    luaL_dostring(L, "resetTestSentinel = 42");

    performReset();

    lua_State *newL = mpHost->mLuaInterpreter.getLuaGlobalState();
    QVERIFY(newL);
    lua_getglobal(newL, "resetTestSentinel");
    QVERIFY2(lua_isnil(newL, -1), "Lua state should be fresh after reset");
    lua_pop(newL, 1);
  }

  // -----------------------------------------------------------------------
  // Group 6: sysLoadEvent (#4779, #5005)
  // -----------------------------------------------------------------------

  void test_sysLoadEventFiredExactlyOnce() {
    auto *pScript = new TScript(qsl("sysLoadEventCounter"), mpHost);
    pScript->setScript(qsl("sysLoadCounter = (sysLoadCounter or 0) + 1"));
    QStringList events;
    events << qsl("sysLoadEvent");
    pScript->setEventHandlerList(events);
    mpHost->getScriptUnit()->registerScript(pScript);
    pScript->setIsActive(true);
    pScript->compile();

    performReset();

    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    lua_getglobal(L, "sysLoadCounter");
    QVERIFY2(!lua_isnil(L, -1),
             "sysLoadCounter should be set by the event handler");
    int counter = lua_tointeger(L, -1);
    lua_pop(L, 1);
    QCOMPARE(counter, 1);
  }

  // -----------------------------------------------------------------------
  // Group 7: Flag Lifecycle
  // -----------------------------------------------------------------------

  void test_mResetProfileFlagLifecycle() {
    QVERIFY2(!mpHost->mResetProfile,
             "mResetProfile should be false before reset");

    mpHost->resetProfile_phase1();
    QVERIFY2(mpHost->mResetProfile,
             "mResetProfile should be true after phase1");

    QCoreApplication::processEvents();
    QVERIFY2(!mpHost->mResetProfile,
             "mResetProfile should be false after phase2");
  }

  void test_mBlockScriptCompileFalseAfterReset() {
    mpHost->mBlockScriptCompile = true;

    performReset();

    QVERIFY2(!mpHost->mBlockScriptCompile,
             "mBlockScriptCompile should be false after reset");
  }

  void test_mEmergencyStopNotSetDuringReset() {
    QVERIFY2(!mpHost->mEmergencyStop,
             "mEmergencyStop should be false before reset");

    mpHost->resetProfile_phase1();
    QVERIFY2(!mpHost->mEmergencyStop,
             "mEmergencyStop should stay false during phase1 (phase1 calls "
             "unit-level stop, not Host::stopAllTriggers)");

    QCoreApplication::processEvents();
    QVERIFY2(!mpHost->mEmergencyStop,
             "mEmergencyStop should stay false after phase2");
  }

  // -----------------------------------------------------------------------
  // Group 8: UI Cleanup
  // -----------------------------------------------------------------------

  void test_miniConsolesRemovedAfterReset() {
    auto [ok, msg] =
        mpHost->createMiniConsole(qsl("main"), qsl("test_mc"), 0, 0, 100, 100);
    QVERIFY2(ok, qPrintable(msg));
    QVERIFY(mpHost->windowRegistry().hasSubConsole(qsl("test_mc")));

    performReset();

    QVERIFY2(!mpHost->windowRegistry().hasSubConsole(qsl("test_mc")),
             "Mini console should be removed after reset");
  }

  void test_labelsRemovedAfterReset() {
    auto [ok, msg] = mpHost->createLabel(qsl("main"), qsl("test_label"), 0, 0,
                                         100, 100, true, false);
    QVERIFY2(ok, qPrintable(msg));
    QVERIFY(mpHost->mainConsoleView()->labelWidget(qsl("test_label")));

    performReset();

    QVERIFY2(!mpHost->mainConsoleView()->labelWidget(qsl("test_label")),
             "Label should be removed after reset");
  }

  // -----------------------------------------------------------------------
  // Group 9: Two-Phase Correctness
  // -----------------------------------------------------------------------

  void test_phase2RunsDeferredNotImmediate() {
    const int baseline = countTempTriggers();
    int triggerId = mpHost->mLuaInterpreter.startTempTrigger(
        qsl("deferred_test"), qsl(""), -1);
    QVERIFY(triggerId > 0);

    mpHost->resetProfile_phase1();

    // Phase2 has NOT run yet
    QVERIFY2(mpHost->mResetProfile,
             "mResetProfile should be true before processEvents");
    QVERIFY2(countTempTriggers() > baseline,
             "Temp triggers should still exist before processEvents");

    QCoreApplication::processEvents();

    QVERIFY2(!mpHost->mResetProfile,
             "mResetProfile should be false after processEvents");
    QCOMPARE(countTempTriggers(), baseline);
  }

  // -----------------------------------------------------------------------
  // Group 10: ANSI Color Table
  // -----------------------------------------------------------------------

  void test_ansiColorTableUpdatedAfterReset() {
    mpHost->mBlack = QColor(10, 20, 30);

    performReset();

    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QVERIFY(L);

    lua_getglobal(L, "color_table");
    QVERIFY2(!lua_isnil(L, -1), "color_table should exist after reset");

    lua_getfield(L, -1, "ansi_000");
    QVERIFY2(!lua_isnil(L, -1), "color_table.ansi_000 should exist");

    lua_rawgeti(L, -1, 1);
    int r = lua_tointeger(L, -1);
    lua_pop(L, 1);

    lua_rawgeti(L, -1, 2);
    int g = lua_tointeger(L, -1);
    lua_pop(L, 1);

    lua_rawgeti(L, -1, 3);
    int b = lua_tointeger(L, -1);
    lua_pop(L, 1);

    lua_pop(L, 2);

    QCOMPARE(r, 10);
    QCOMPARE(g, 20);
    QCOMPARE(b, 30);
  }

  // -----------------------------------------------------------------------
  // Group 11: Map System Survival
  // -----------------------------------------------------------------------

  void test_mapDataSurvivesReset() {
    QVERIFY(mpHost->mpMap);
    int roomId = mpHost->mpMap->createNewRoomID();
    QVERIFY(roomId > 0);
    QVERIFY(mpHost->mpMap->addRoom(roomId));

    performReset();

    QVERIFY2(mpHost->mpMap, "TMap pointer should survive reset");
    auto *room = mpHost->mpMap->mpRoomDB->getRoom(roomId);
    QVERIFY2(room != nullptr, "Room added before reset should still exist");
  }

  // -----------------------------------------------------------------------
  // Group 12: Telnet Connection Survives
  // -----------------------------------------------------------------------

  void test_telnetConnectionSurvivesReset() {
    auto stateBefore = mpHost->mTelnet.getConnectionState();
    QCOMPARE(stateBefore, QAbstractSocket::ConnectedState);

    performReset();

    auto stateAfter = mpHost->mTelnet.getConnectionState();
    QCOMPARE(stateAfter, QAbstractSocket::ConnectedState);
  }

  // -----------------------------------------------------------------------
  // Group 13: Geyser/LuaGlobal Framework Reload
  // -----------------------------------------------------------------------

  void test_geyserFrameworkAvailableAfterReset() {
    performReset();

    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QVERIFY(L);

    lua_getglobal(L, "Geyser");
    QVERIFY2(!lua_isnil(L, -1),
             "Geyser framework should be loaded after reset");
    lua_pop(L, 1);
  }

  void test_resetLoadsLuaGlobalFilesFromBytecodeCache() {
    QVERIFY2(readBytecodeCache().contains("StringUtils.lua"),
             "opening the profile should have cached LuaGlobal.lua's files");
    const QDateTime written =
        QFileInfo(bytecodeCachePathFileName()).lastModified();

    performReset();

    QCOMPARE(QFileInfo(bytecodeCachePathFileName()).lastModified(), written);
    QCOMPARE(luaGlobalFunctionOrigins(), qsl("ok"));
  }

  void test_editedLuaGlobalFileIsRecompiled() {
    auto entries = readBytecodeCache();
    QVERIFY(entries.contains("StringUtils.lua"));
    QVERIFY(entries.contains("TableUtils.lua"));
    // Another file's bytecode, filed under a source that no longer matches
    const QByteArray otherSourceHash(20, '\0');
    entries.insert("StringUtils.lua",
                   otherSourceHash + entries.value("TableUtils.lua").mid(20));
    writeBytecodeCache(entries);

    performReset();

    QCOMPARE(luaGlobalFunctionOrigins(), qsl("ok"));
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    lua_getglobal(L, "luaGlobalPath");
    QFile source(
        qsl("%1/StringUtils.lua").arg(QString::fromUtf8(lua_tostring(L, -1))));
    lua_pop(L, 1);
    QVERIFY(source.open(QIODevice::ReadOnly));
    QCOMPARE(readBytecodeCache().value("StringUtils.lua").left(20),
             QCryptographicHash::hash(source.readAll(),
                                      QCryptographicHash::Sha1));
  }

  void test_damagedBytecodeIsRecompiled() {
    auto entries = readBytecodeCache();
    QVERIFY(entries.contains("StringUtils.lua"));
    QVERIFY(entries.contains("TableUtils.lua"));
    // StringUtils.lua's source and bytecode hashes, over bytecode that no
    // longer matches the second of them
    const QByteArray damaged = entries.value("StringUtils.lua").left(40) +
                               entries.value("TableUtils.lua").mid(40);
    entries.insert("StringUtils.lua", damaged);
    writeBytecodeCache(entries);

    performReset();

    QCOMPARE(luaGlobalFunctionOrigins(), qsl("ok"));
    QVERIFY(readBytecodeCache().value("StringUtils.lua") != damaged);
  }

  void test_unreadableBytecodeCacheIsReplaced() {
    QFile file(bytecodeCachePathFileName());
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("not a bytecode cache");
    file.close();

    performReset();

    QCOMPARE(luaGlobalFunctionOrigins(), qsl("ok"));
    QVERIFY(readBytecodeCache().contains("StringUtils.lua"));
  }

  void test_gmcpTableFreshAfterReset() {
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    luaL_dostring(L, "gmcp.testField = 'stale_data'");

    performReset();

    lua_State *newL = mpHost->mLuaInterpreter.getLuaGlobalState();
    lua_getglobal(newL, "gmcp");
    QVERIFY2(!lua_isnil(newL, -1), "gmcp table should exist after reset");

    lua_getfield(newL, -1, "testField");
    QVERIFY2(lua_isnil(newL, -1),
             "gmcp.testField should be nil after reset (fresh table)");
    lua_pop(newL, 2);
  }

  // -----------------------------------------------------------------------
  // Group 14: Double Reset Safety
  // -----------------------------------------------------------------------

  void test_doubleResetIsGuarded() {
    const int baseline = countTempTriggers();
    mpHost->mLuaInterpreter.startTempTrigger(qsl("double_reset_test"), qsl(""),
                                             -1);

    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    luaL_dostring(L, "doubleResetSentinel = 99");

    // Call phase1 twice - the second call should be a no-op
    QVERIFY2(mpHost->resetProfile_phase1(),
             "First resetProfile_phase1() should succeed");
    QVERIFY2(!mpHost->resetProfile_phase1(),
             "Second resetProfile_phase1() should be guarded");

    QCoreApplication::processEvents();

    // Verify reset actually happened by checking the Lua state is fresh
    lua_State *afterL = mpHost->mLuaInterpreter.getLuaGlobalState();
    QVERIFY(afterL);
    lua_getglobal(afterL, "doubleResetSentinel");
    QVERIFY2(lua_isnil(afterL, -1), "Lua state should be fresh after reset");
    lua_pop(afterL, 1);
    QVERIFY2(!mpHost->mResetProfile,
             "mResetProfile should be false after reset");
    QCOMPARE(countTempTriggers(), baseline);
  }

  // -----------------------------------------------------------------------
  // Group 15: Script Recompilation and Event Handler Re-registration
  // -----------------------------------------------------------------------

  void test_permanentScriptEventHandlerReregisteredAfterReset() {
    const QString eventName = qsl("customResetTestEvent");

    auto *pScript = new TScript(qsl("eventHandlerScript"), mpHost);
    pScript->setScript(qsl("-- handler for customResetTestEvent"));
    QStringList events;
    events << eventName;
    pScript->setEventHandlerList(events);
    mpHost->getScriptUnit()->registerScript(pScript);
    pScript->setIsActive(true);
    pScript->compile();

    QVERIFY2(mpHost->mEventHandlerMap.contains(eventName),
             "Event handler should be registered before reset");

    performReset();

    QVERIFY2(
        mpHost->mEventHandlerMap.contains(eventName),
        "Event handler should be re-registered after reset via compileAll");
  }

  // -----------------------------------------------------------------------
  // Group 16: Lua Registry Corruption (TLabel destructor timing)
  // -----------------------------------------------------------------------

  // PR #9141 added a TLabel destructor that frees its 7 callback indices
  // via luaL_unref. resetMainConsole() destroys labels via deleteLater(),
  // so without an explicit drain those destructors fire AFTER phase2 has
  // swapped in a new Lua state via initLuaGlobals(). The luaL_unref calls
  // then write into the new state's registry — any slots already populated
  // by compileAll() during the same phase2 (e.g. Adjustable.Container's
  // many label callbacks) get overwritten with freelist-chain numbers,
  // surfacing as "attempt to call a number value" the first time the user
  // hovers a label.
  //
  // The fix in Host::resetProfile_phase2() drains DeferredDelete events
  // between resetMainConsole() and initLuaGlobals(), so the old destructors
  // run their unrefs against the still-live original state. This test
  // reproduces the conditions: a script that creates many labels with
  // click callbacks at top level, so compileAll re-executes it during
  // phase2 and populates the new registry with the exact slot indices the
  // queued old destructors would have corrupted.
  void test_labelCallbacksWorkAfterResetWithManyLabels() {
    const int kNumLabels = 50;

    auto *pScript = new TScript(qsl("labelCallbackRegressionScript"), mpHost);
    pScript->setScript(qsl("labelCallbackHits = 0\n"
                           "for i = 1, %1 do\n"
                           "  local n = 'cb_label_'..i\n"
                           "  createLabel(n, 0, 0, 10, 10, true)\n"
                           "  setLabelClickCallback(n, function()\n"
                           "    labelCallbackHits = labelCallbackHits + 1\n"
                           "  end)\n"
                           "end\n")
                           .arg(kNumLabels));
    mpHost->getScriptUnit()->registerScript(pScript);
    pScript->setIsActive(true);
    pScript->compile();

    performReset();
    // Force any DeferredDelete events still pending after phase2 to fire
    // before we trigger callbacks. With the fix, phase2 already drained
    // them; without the fix, this is when corruption would land.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    for (int i = 1; i <= kNumLabels; ++i) {
      auto *pL = mpHost->mainConsoleView()->labelWidget(qsl("cb_label_%1").arg(i));
      QVERIFY2(pL, qPrintable(qsl("post-reset label cb_label_%1 missing").arg(i)));
      QMouseEvent ev(QEvent::MouseButtonPress, QPointF(1, 1), QPointF(1, 1),
                     QPointF(1, 1), Qt::LeftButton, Qt::LeftButton,
                     Qt::NoModifier);
      QCoreApplication::sendEvent(pL, &ev);
    }

    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    lua_getglobal(L, "labelCallbackHits");
    QVERIFY2(lua_isnumber(L, -1),
             "labelCallbackHits should be a number after firing callbacks");
    int hits = lua_tointeger(L, -1);
    lua_pop(L, 1);
    QCOMPARE(hits, kNumLabels);

    // Neutralize the script so it doesn't keep recreating labels in
    // subsequent tests' compileAll passes.
    pScript->setScript(qsl(""));
    pScript->setIsActive(false);
  }

  // -----------------------------------------------------------------------
  // Group 17: VarUnit saved/hidden variable bookkeeping (#9430 follow-up)
  // -----------------------------------------------------------------------

  // The VarUnit's savedVars/leftOutVars/hiddenByUser sets are name-keyed and
  // independent of the lua_State (VarUnit::clear() deliberately preserves
  // them). A reset puts back the savedVars entry of each value it restores, so
  // only carrying the sets over keeps the user's hidden and left-out choices,
  // and a saved name with no value at the reset. If replacing the LuaInterface
  // in resetProfile_phase2() loses them, the first profile save after a reset
  // silently drops them from the profile XML.
  void test_savedAndHiddenVarSetsSurviveReset() {
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    luaL_dostring(L, "resetSavedTestVar = 'important'");

    LuaInterface *lI = mpHost->getLuaInterface();
    VarUnit *vu = lI->getVarUnit();
    lI->getVars(false);
    TVar *var = findGlobalVar(vu, qsl("resetSavedTestVar"));
    QVERIFY2(var, "test variable not found in the variable tree");
    // as the Variables view does when the user ticks the save checkbox:
    vu->addSavedVar(var);
    // with no value at the reset, so nothing but the carried-over set keeps it saved
    luaL_dostring(L, "resetSavedTestVar = nil");
    // and as it does when the user hides a variable:
    vu->addHidden(qsl("resetHiddenTestVar"));
    // and when the user unticks a member of a table the save writes:
    vu->leftOutVars.insert(qsl("resetSavedTestTable.leftOutMember"));
    QVERIFY(vu->savedVars.contains(qsl("resetSavedTestVar")));
    QVERIFY(vu->hiddenByUser.contains(qsl("resetHiddenTestVar")));

    performReset();

    VarUnit *newVu = mpHost->getLuaInterface()->getVarUnit();
    QVERIFY2(newVu->savedVars.contains(qsl("resetSavedTestVar")),
             "user's saved-variable marking should survive resetProfile()");
    QVERIFY2(newVu->hiddenByUser.contains(qsl("resetHiddenTestVar")),
             "user's hidden-variable preference should survive resetProfile()");
    QVERIFY2(newVu->leftOutVars.contains(qsl("resetSavedTestTable.leftOutMember")),
             "user's left-out member should survive resetProfile()");
    newVu->leftOutVars.remove(qsl("resetSavedTestTable.leftOutMember"));
  }

  // End-to-end version of the above: the saved variable must still be
  // written out to profile XML after a reset.
  void test_savedVariableExportedToXmlAfterReset() {
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    luaL_dostring(L, "xmlSavedTestVar = 'survives'");

    LuaInterface *lI = mpHost->getLuaInterface();
    VarUnit *vu = lI->getVarUnit();
    lI->getVars(false);
    TVar *var = findGlobalVar(vu, qsl("xmlSavedTestVar"));
    QVERIFY2(var, "test variable not found in the variable tree");
    vu->addSavedVar(var);

    performReset();

    const QString xmlPath =
        MudletApp::getMudletPath(enums::profileHomePath, mHostname) +
        qsl("/reset-var-test.xml");
    auto writer = std::make_shared<XMLexport>(mpHost);
    QVERIFY(writer->exportPackage(xmlPath, true, false));
    QFile file(xmlPath);
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString xml = QString::fromUtf8(file.readAll());
    file.close();
    QFile::remove(xmlPath);
    QVERIFY2(xml.contains(qsl("xmlSavedTestVar")),
             "saved variable should still be exported to profile XML after "
             "a reset");
    QVERIFY2(xml.contains(qsl("<value>survives</value>")),
             "saved variable should keep its value through a reset");
  }

  // A fresh profile load runs hideMudletsVariables() right after
  // loadGlobal() so the Variables view only shows the user's variables;
  // a reset must do the same or the view fills up with Mudlet's entire
  // internal Lua API.
  void test_mudletInternalVariablesHiddenAfterReset() {
    mpHost->hideMudletsVariables();
    VarUnit *vu = mpHost->getLuaInterface()->getVarUnit();
    QVERIFY(vu->hidden.contains(qsl("color_table")));
    QVERIFY(vu->hidden.contains(qsl("Geyser")));

    performReset();

    VarUnit *newVu = mpHost->getLuaInterface()->getVarUnit();
    QVERIFY2(newVu->hidden.contains(qsl("color_table")),
             "Mudlet's internal variables should be re-hidden after reset, "
             "as on profile load");
    QVERIFY2(newVu->hidden.contains(qsl("Geyser")),
             "Mudlet's internal variables should be re-hidden after reset, "
             "as on profile load");
  }

  // -----------------------------------------------------------------------
  // Group 18: MapInfoContributorManager stale lua_State (#10001)
  // -----------------------------------------------------------------------

  // registerMapInfo() stores the lua_State it was called on plus a registry
  // reference, and the callback captures that state too, while phase2's
  // initLuaGlobals() closes it. A contributor left registered across a reset
  // therefore holds a dangling state: the next killMapInfo()/registerMapInfo()
  // on that name unrefs into freed memory - which a package that does both in
  // its init hits from compileAll() later in the same phase2 - and one that
  // nothing re-registers is called on that state by every later map redraw.
  void test_luaMapInfoContributorsRemovedByReset() {
    auto *pManager = mpHost->mpMap->mMapInfoContributorManager;
    QVERIFY(pManager);
    QSignalSpy spy(pManager,
                   &MapInfoContributorManager::signal_contributorsUpdated);
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QCOMPARE(luaL_dostring(L, "registerMapInfo('reset.contrib', function() "
                              "return 'info' end)\n"
                              "registerMapInfo('reset.contrib2', function() "
                              "return 'info' end)"),
             0);
    QVERIFY(pManager->getContributorKeys().contains(qsl("reset.contrib")));
    QVERIFY(pManager->getContributorKeys().contains(qsl("reset.contrib2")));
    spy.clear();

    performReset();

    QCOMPARE(mpHost->mpMap->mMapInfoContributorManager, pManager);
    QVERIFY2(!pManager->getContributorKeys().contains(qsl("reset.contrib")),
             "Lua map info contributor should not outlive the lua_State it was "
             "registered on");
    QVERIFY2(!pManager->getContributorKeys().contains(qsl("reset.contrib2")),
             "every Lua map info contributor should go, not just one");
    QVERIFY2(pManager->getContributorKeys().contains(qsl("Short")),
             "built-in contributors have no Lua reference and must stay");
    QVERIFY2(pManager->getContributorKeys().contains(qsl("Full")),
             "built-in contributors have no Lua reference and must stay");
    QVERIFY2(
        !spy.isEmpty(),
        "the mapper rebuilds its info menu from signal_contributorsUpdated");
  }

  // The reporter's package kills a contributor before re-registering it, and
  // after a reset that kill is the call that unrefs into the closed state. The
  // dangling unref is not what fails here without the fix: liblua is linked as
  // a prebuilt system library and so is not ASan-instrumented, and ASan leaves
  // freed memory intact by default, so on Linux the read of the closed state
  // goes unnoticed (on Windows it crashes with an access violation). What goes
  // red is the kill still finding a contributor - which is also what a fix that
  // dropped the name from the ordering but left it in the contributor map would
  // do.
  void test_mapInfoKillAfterResetFindsNothingToRemove() {
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QCOMPARE(luaL_dostring(L, "registerMapInfo('reset.stale', function() "
                              "return 'info' end)"),
             0);

    performReset();

    lua_State *newL = mpHost->mLuaInterpreter.getLuaGlobalState();
    QCOMPARE(luaL_dostring(newL,
                           "resetStaleKilled, resetStaleMessage = "
                           "killMapInfo('reset.stale')\n"
                           "registerMapInfo('reset.stale', function() return "
                           "'info' end)"),
             0);
    lua_getglobal(newL, "resetStaleKilled");
    QVERIFY2(lua_isnil(newL, -1),
             "the reset should have left killMapInfo() nothing to remove");
    lua_pop(newL, 1);
    lua_getglobal(newL, "resetStaleMessage");
    QVERIFY2(
        lua_isstring(newL, -1),
        "killMapInfo() should report the label as missing, as it does on a "
        "profile that has just been loaded");
    lua_pop(newL, 1);
    QVERIFY2(mpHost->mpMap->mMapInfoContributorManager->getContributorKeys()
                 .contains(qsl("reset.stale")),
             "re-registering after a reset should work");

    QCOMPARE(luaL_dostring(newL, "killMapInfo('reset.stale')"), 0);
  }

  // registerMapInfo() can be given a built-in's name, which replaces the
  // built-in callback. Dropping that on reset must not leave the profile with
  // fewer contributors than a freshly loaded one has.
  void test_builtinMapInfoRestoredAfterShadowingContributorDropped() {
    auto *pManager = mpHost->mpMap->mMapInfoContributorManager;
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QCOMPARE(luaL_dostring(L, "registerMapInfo('Short', function() return "
                              "'shadowed' end)"),
             0);

    performReset();

    QVERIFY2(pManager->getContributorKeys().contains(qsl("Short")),
             "the built-in contributor should be back once the Lua one that "
             "replaced it is dropped");
    QColor color;
    auto info = pManager->getContributor(qsl("Short"))(0, 0, -1, -1, color);
    QVERIFY2(info.text.isEmpty(),
             "'Short' should be Mudlet's own contributor again, which reports "
             "nothing for a room that does not exist");
  }

  // Dropping the contributors is only acceptable because the script that
  // registered them runs again in the same reset, in compileAll(); the enabled
  // state is the user's saved choice and is deliberately not dropped with them,
  // so the contributor comes back exactly as it was.
  void test_scriptRegisteredMapInfoReturnsAfterReset() {
    auto *pScript = new TScript(qsl("mapInfoRegisteringScript"), mpHost);
    pScript->setScript(qsl("registerMapInfo('reset.pkg', function() return "
                           "'info' end)"));
    mpHost->getScriptUnit()->registerScript(pScript);
    pScript->setIsActive(true);
    pScript->compile();
    lua_State *L = mpHost->mLuaInterpreter.getLuaGlobalState();
    QCOMPARE(luaL_dostring(L, "enableMapInfo('reset.pkg')"), 0);
    QVERIFY(mpHost->mMapInfoContributors.contains(qsl("reset.pkg")));

    performReset();

    lua_State *newL = mpHost->mLuaInterpreter.getLuaGlobalState();
    QCOMPARE(luaL_dostring(newL, "resetPkgEnabled = getMapInfo()['reset.pkg']"),
             0);
    lua_getglobal(newL, "resetPkgEnabled");
    QVERIFY2(lua_isboolean(newL, -1),
             "the registering script should have put its contributor back");
    QVERIFY2(lua_toboolean(newL, -1),
             "the user's enabled choice should survive the reset");
    lua_pop(newL, 1);

    // stop the script re-registering into every later test's reset
    pScript->setScript(qsl(""));
    pScript->setIsActive(false);
    QCOMPARE(luaL_dostring(newL, "killMapInfo('reset.pkg')"), 0);
  }

  // -----------------------------------------------------------------------
  // Helpers (reused from TOscTerminatorTest pattern)
  // -----------------------------------------------------------------------

  TVar *findGlobalVar(VarUnit *vu, const QString &name) {
    for (auto *child : vu->getBase()->getChildren(false)) {
      if (child->getName() == name) {
        return child;
      }
    }
    return nullptr;
  }

  void startProfile(const QString &hostname, const QString &address,
                    const QString &port) {
    auto host = TestProfile::create(hostname, address, port);
    if (!host) {
      QFAIL("No active host available for the test.");
    }

    QSignalSpy spy2(&(host->mTelnet), &cTelnet::signal_connected);
    if (host->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState && !spy2.wait(8s)) {
      QFAIL("Could not connect with the host.");
    }
  }

  void deleteProfileDirectory(const QString &profileName) {
    const QString path =
        MudletApp::getMudletPath(enums::profileHomePath, profileName);
    QDir dir(path);

    if (!dir.exists()) {
      return;
    }
    dir.removeRecursively();
  }
};

#include "ResetProfileTest.moc"
MUDLET_GROUPED_TEST_MAIN(ResetProfileTest)

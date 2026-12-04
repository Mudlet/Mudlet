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
 * The command line must claim the ShortcutOverride exactly when a live user key
 * binding matches a press that would otherwise activate a profile switching
 * shortcut (Ctrl+1 to Ctrl+9, Ctrl+Tab) - including presses QShortcutMap
 * matches to a differently spelt shortcut - and never otherwise. Claiming it is
 * the only way the binding survives, since QShortcutMap otherwise runs the
 * shortcut and never delivers the KeyPress.
 *
 * Run with: ctest -R ProfileSwitchShortcutTest -V
 */

#include <QFileInfo>
#include <QLineEdit>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <chrono>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "KeyUnit.h"
#include "MudletInstanceCoordinator.h"
#include "TCommandLine.h"
#include "TKey.h"
#include "TLuaInterpreter.h"
#include "ShortcutsManager.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "dlgTriggerEditor.h"
#include "mudlet.h"
#if defined(Q_OS_MACOS)
#include "modern_glwidget.h"
#endif

#include <QShortcut>
#if defined(MUDLET_TEST_NATIVE_SHORTCUT)
#include <qpa/qwindowsysteminterface.h>
#endif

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

// Qt::CTRL is Cmd on macOS, where "next profile" uses Qt::META - see mudlet::mudlet()
#if defined(Q_OS_MACOS)
static constexpr Qt::KeyboardModifier nextProfileModifier = Qt::MetaModifier;
#else
static constexpr Qt::KeyboardModifier nextProfileModifier = Qt::ControlModifier;
#endif

class ProfileSwitchShortcutTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = "ProfileSwitchShortcut-Test";
    QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
    const QString mLocalhost = "localhost";

    TCommandLine* commandLine() const
    {
        if (!mpHost || !mpHost->mainConsoleView()) {
            return nullptr;
        }
        return mpHost->mainConsoleView()->mpCommandLine;
    }

    // QShortcutMap offers the key as an ignored ShortcutOverride and only runs
    // the shortcut if nobody accepted it
    bool overrideClaimed(int key, Qt::KeyboardModifiers modifiers) const
    {
        QKeyEvent event(QEvent::ShortcutOverride, key, modifiers);
        event.ignore();
        QApplication::sendEvent(commandLine(), &event);
        return event.isAccepted();
    }

    void sendKeyPress(int key, Qt::KeyboardModifiers modifiers) const
    {
        QKeyEvent event(QEvent::KeyPress, key, modifiers);
        QApplication::sendEvent(commandLine(), &event);
    }

    // Asserted where a claim is expected, so a mis-mapped sequence cannot
    // masquerade as a code failure
    bool shortcutInstalledFor(const QKeySequence& sequence) const
    {
        const auto shortcuts = mudlet::self()->findChildren<QShortcut*>();
        for (auto* shortcut : shortcuts) {
            if (shortcut->key() == sequence && shortcut->isEnabled()) {
                return true;
            }
        }
        return false;
    }

#if defined(MUDLET_TEST_NATIVE_SHORTCUT)
    static void deliverNativeRightArrow(QWindow* pWindow, Qt::KeyboardModifiers flags, quint32 virtualKey)
    {
        if (!QWindowSystemInterface::handleShortcutEvent(pWindow, 0, Qt::Key_Right, flags, 0, virtualKey, 0)) {
            QWindowSystemInterface::handleExtendedKeyEvent(pWindow, QEvent::KeyPress, Qt::Key_Right, flags, 0, virtualKey, 0);
            QWindowSystemInterface::flushWindowSystemEvents();
        }
    }
#endif

    // Alt+E on Linux and Windows, Ctrl+E on macOS
    std::pair<int, Qt::KeyboardModifiers> scriptEditorShortcut() const
    {
        auto* sequence = mudlet::self()->shortcutsManager()->getSequence(qsl("Script editor"));
        if (!sequence || sequence->isEmpty()) {
            return {Qt::Key_unknown, Qt::NoModifier};
        }
        const QKeyCombination combination = (*sequence)[0];
        return {combination.key(), combination.keyboardModifiers()};
    }

    int luaCounter(const QString& globalName) const
    {
        lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
        lua_getglobal(L, globalName.toUtf8().constData());
        const int value = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        return value;
    }

    int createCountingKey(const QString& name, int keycode, int modifier, const QString& counterName, const QString& parent = QString())
    {
        QString keyName = name;
        QString parentName = parent;
        QString script = qsl("%1 = (%1 or 0) + 1").arg(counterName);
        auto [id, message] = mpHost->mLuaInterpreter.startPermKey(keyName, parentName, keycode, modifier, script);
        if (id <= 0) {
            qWarning() << "createCountingKey failed:" << message;
        }
        return id;
    }

    // Safe only while every key here is permanent and none is killed or
    // uninstalled, leaving KeyUnit's deferred-delete set empty; otherwise this
    // has to go through markCleanup()/doCleanup()
    void removeAllKeys()
    {
        auto* keyUnit = mpHost->getKeyUnit();
        const auto rootKeys = keyUnit->getKeyRootNodeList(); // by value: ~TKey mutates the real list
        for (auto* key : rootKeys) {
            delete key;
        }
    }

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
        mpServer->start(mLocalhost, 0); // ephemeral OS-assigned port avoids collisions across concurrent test runs
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mHostname);

        startProfile(mHostname, mLocalhost, mPort);
        mpHost = mudlet::self()->getActiveHost();
        QVERIFY2(mpHost, "No active host after profile creation");
        QVERIFY2(commandLine(), "No command line available for the test");

        // Checked ahead of the claim in TCommandLine::event(), so CtrlTab here
        // would take Ctrl+Tab out of these tests' hands
        mpHost->mCaretShortcut = Host::CaretShortcut::None;
    }

    void cleanupTestCase()
    {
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

    void cleanup() { removeAllKeys(); }

    void test_userBindingOnCtrlNumberClaimsTheShortcut()
    {
        QVERIFY2(shortcutInstalledFor(QKeySequence(Qt::CTRL | Qt::Key_1)), "No profile switching shortcut is installed for Ctrl+1, so this test proves nothing");

        QVERIFY(createCountingKey(qsl("Ctrl+1 binding"), Qt::Key_1, Qt::ControlModifier, qsl("_testCtrl1")) > 0);

        QVERIFY2(overrideClaimed(Qt::Key_1, Qt::ControlModifier), "A user key binding on Ctrl+1 did not claim the key, so the profile switch shortcut swallows it");
    }

    void test_withoutUserBindingTheShortcutKeepsTheKey()
    {
        QVERIFY2(!overrideClaimed(Qt::Key_1, Qt::ControlModifier), "Ctrl+1 was claimed even though no user key binding matches it - profile switching would stop working");
    }

    // Only nine shortcuts are installed, so Ctrl+0 has nothing to beat
    void test_bindingOnAnUnshadowedKeyIsNotClaimed()
    {
        QVERIFY(createCountingKey(qsl("Ctrl+0 binding"), Qt::Key_0, Qt::ControlModifier, qsl("_testCtrl0")) > 0);

        QVERIFY2(!overrideClaimed(Qt::Key_0, Qt::ControlModifier), "Ctrl+0 is not a profile switching shortcut, so the command line must not claim it");
    }

    void test_disabledUserBindingDoesNotClaimTheShortcut()
    {
        const QString name = qsl("Disabled Ctrl+2 binding");
        QVERIFY(createCountingKey(name, Qt::Key_2, Qt::ControlModifier, qsl("_testCtrl2")) > 0);
        QVERIFY(overrideClaimed(Qt::Key_2, Qt::ControlModifier));

        QVERIFY(mpHost->getKeyUnit()->disableKey(name));

        QVERIFY2(!overrideClaimed(Qt::Key_2, Qt::ControlModifier), "A disabled key binding still claimed Ctrl+2");
    }

    void test_userBindingOnCtrlNineClaimsTheShortcut()
    {
        QVERIFY2(shortcutInstalledFor(QKeySequence(Qt::CTRL | Qt::Key_9)), "No profile switching shortcut is installed for Ctrl+9, so this test proves nothing");

        QVERIFY(createCountingKey(qsl("Ctrl+9 binding"), Qt::Key_9, Qt::ControlModifier, qsl("_testCtrl9")) > 0);

        QVERIFY2(overrideClaimed(Qt::Key_9, Qt::ControlModifier), "A user key binding on Ctrl+9 did not claim the key");
    }

    void test_userBindingInDisabledGroupDoesNotClaimTheShortcut()
    {
        const int groupId = createCountingKey(qsl("Key Group"), -1, 0, qsl("_testGroup"));
        QVERIFY(groupId > 0);
        auto* group = mpHost->getKeyUnit()->getKey(groupId);
        QVERIFY(group);
        group->setIsActive(true);

        QVERIFY(createCountingKey(qsl("Grouped Ctrl+3 binding"), Qt::Key_3, Qt::ControlModifier, qsl("_testCtrl3"), qsl("Key Group")) > 0);
        QVERIFY2(overrideClaimed(Qt::Key_3, Qt::ControlModifier), "A binding in an enabled group should claim Ctrl+3");

        group->setIsActive(false);
        QVERIFY2(!overrideClaimed(Qt::Key_3, Qt::ControlModifier), "A binding inside a disabled group still claimed Ctrl+3");
    }

    void test_userBindingOnCtrlTabClaimsTheShortcut()
    {
        QVERIFY2(shortcutInstalledFor(QKeySequence(nextProfileModifier | Qt::Key_Tab)), "No 'Next profile' shortcut is installed for Ctrl+Tab, so this test proves nothing");
        QVERIFY2(!overrideClaimed(Qt::Key_Tab, nextProfileModifier), "Ctrl+Tab was claimed with no user key binding present");

        QVERIFY(createCountingKey(qsl("Ctrl+Tab binding"), Qt::Key_Tab, nextProfileModifier, qsl("_testCtrlTab")) > 0);

        QVERIFY2(overrideClaimed(Qt::Key_Tab, nextProfileModifier), "A user key binding on Ctrl+Tab did not claim the key");
    }

    // The caret mode key wins over the next profile shortcut while the input line or main window has the keyboard,
    // so the balloon a second game opens with must not offer it as the way to switch
    void test_theTipLeavesOutTheNextProfileKeyWhenItIsTheCaretKey()
    {
        const auto savedChoice = mpHost->mCaretShortcut;
        const auto restore = qScopeGuard([this, savedChoice]() {
            mpHost->mCaretShortcut = savedChoice;
        });
        const QString nextKey = mudlet::keySequenceForProse(QKeySequence(nextProfileModifier | Qt::Key_Tab));
        const QString firstKey = mudlet::keySequenceForProse(QKeySequence(Qt::CTRL | Qt::Key_1));

        mpHost->mCaretShortcut = Host::CaretShortcut::F6;
        QVERIFY2(mudlet::self()->profileSwitchingTip(mpHost).contains(nextKey), qPrintable(mudlet::self()->profileSwitchingTip(mpHost)));

        mpHost->mCaretShortcut = Host::CaretShortcut::CtrlTab;
        const QString tip = mudlet::self()->profileSwitchingTip(mpHost);
        QVERIFY2(!tip.contains(nextKey), qPrintable(qsl("the tip offers %1, the caret mode key: %2").arg(nextKey, tip)));
        QVERIFY2(tip.contains(firstKey), qPrintable(tip));

        // The Ctrl+Tab caret key takes Ctrl+Tab with Alt held too
        QKeySequence* pNext = mudlet::self()->mpShortcutsManager->getSequence(qsl("Next profile"));
        QVERIFY(pNext);
        const QKeySequence savedNext = *pNext;
        const auto restoreNext = qScopeGuard([pNext, savedNext]() {
            *pNext = savedNext;
        });
        *pNext = QKeySequence(nextProfileModifier | Qt::AltModifier | Qt::Key_Tab);
        const QString altKey = mudlet::keySequenceForProse(*pNext);
        const QString altTip = mudlet::self()->profileSwitchingTip(mpHost);
        QVERIFY2(!altTip.contains(altKey), qPrintable(qsl("the tip offers %1, which the caret mode key takes: %2").arg(altKey, altTip)));
    }

    // macOS sends Ctrl+Tab only as a possible shortcut, with no key press after it, so the claim alone has to run the binding
    void test_userBindingOnCtrlTabRunsWhenTheKeyArrivesOnlyAsAShortcut()
    {
#if !defined(Q_OS_MACOS)
        QSKIP("only macOS delivers Ctrl+Tab without a key press");
#else
        QVERIFY(createCountingKey(qsl("Ctrl+Tab binding"), Qt::Key_Tab, nextProfileModifier, qsl("_testCtrlTabShortcutOnly")) > 0);

        // As QNSView sends it: the native Tab key code, then nothing if the override is claimed
        QKeyEvent event(QEvent::ShortcutOverride, Qt::Key_Tab, nextProfileModifier, 0, 0x30, 0, qsl("\t"));
        event.ignore();
        QApplication::sendEvent(commandLine(), &event);
        QVERIFY(event.isAccepted());

        QTRY_COMPARE(luaCounter(qsl("_testCtrlTabShortcutOnly")), 1);
#endif
    }

    // Shift+Tab reaches the widget as Key_Backtab while the sequence is spelt
    // with Key_Tab, so the match has to bridge the two spellings
    void test_userBindingOnCtrlShiftTabClaimsTheShortcut()
    {
        const auto modifiers = nextProfileModifier | Qt::ShiftModifier;
        QVERIFY2(!overrideClaimed(Qt::Key_Backtab, modifiers), "Ctrl+Shift+Tab was claimed with no user key binding present");

        QVERIFY(createCountingKey(qsl("Ctrl+Shift+Tab binding"), Qt::Key_Backtab, modifiers, qsl("_testCtrlShiftTab")) > 0);

        QVERIFY2(overrideClaimed(Qt::Key_Backtab, modifiers), "A user key binding on Ctrl+Shift+Tab did not claim the key");
    }

    void test_bindingOnAnotherApplicationShortcutIsNotClaimed()
    {
        auto [key, modifiers] = scriptEditorShortcut();
        QVERIFY2(key != Qt::Key_unknown, "Could not read the script editor shortcut");

        QVERIFY(createCountingKey(qsl("Script editor shortcut binding"), key, modifiers, qsl("_testEditor")) > 0);

        QVERIFY2(!overrideClaimed(key, modifiers), "A key binding claimed the script editor shortcut, which is outside the profile switching set");
    }

#if defined(Q_OS_MACOS)
    void test_arrowBindingBeatsAnInstalledProfileShortcut()
    {
#if !defined(MUDLET_TEST_NATIVE_SHORTCUT)
        QSKIP("Qt GuiPrivate headers are needed to deliver native shortcut events");
#else
        auto* pMudlet = mudlet::self();
        const QString secondProfile = qsl("ProfileSwitchShortcut-Second");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, secondProfile)));
        pMudlet->doAutoLogin(secondProfile, true);
        auto* pSecond = pMudlet->getActiveHost();
        QVERIFY(pSecond && pSecond->getName() == secondProfile);
        pMudlet->activateProfile(mpHost);
        const auto modifiers = Qt::AltModifier | Qt::MetaModifier;
        const auto keypadModifiers = modifiers | Qt::KeypadModifier;
        auto* pNext = pMudlet->shortcutsManager()->getSequence(qsl("Next profile"));
        QVERIFY(pNext);
        const QKeySequence saved = *pNext;
        const auto restore = qScopeGuard([this, pMudlet, pNext, saved] {
            *pNext = saved;
            pMudlet->activateProfile(mpHost);
            QMetaObject::invokeMethod(pMudlet, "slot_assignShortcutsFromProfile", Q_ARG(Host*, nullptr));
        });
        const QKeySequence sequence(QKeyCombination(modifiers, Qt::Key_Right));
        *pNext = sequence;
        QVERIFY(QMetaObject::invokeMethod(pMudlet, "slot_assignShortcutsFromProfile", Q_ARG(Host*, nullptr)));
        QVERIFY(shortcutInstalledFor(sequence));
        pMudlet->show();
        pMudlet->activateWindow();
        commandLine()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), commandLine());
        QVERIFY(pMudlet->windowHandle());

        const auto deliver = [pMudlet](Qt::KeyboardModifiers flags, quint32 virtualKey) {
            deliverNativeRightArrow(pMudlet->windowHandle(), flags, virtualKey);
        };
        // Prove the shortcut really switches profiles before testing the binding that takes precedence.
        deliver(modifiers, 0x7c);
        QTRY_COMPARE(pMudlet->getActiveHost(), pSecond);
        pMudlet->activateProfile(mpHost);
        *pNext = sequence;
        QVERIFY(QMetaObject::invokeMethod(pMudlet, "slot_assignShortcutsFromProfile", Q_ARG(Host*, nullptr)));
        QVERIFY(shortcutInstalledFor(sequence));
        commandLine()->setFocus();

        const int bindingId = createCountingKey(qsl("Keypad arrow"), Qt::Key_Right, keypadModifiers.toInt(), qsl("_testKeypadArrow"));
        QVERIFY(bindingId > 0);
        deliver(keypadModifiers, 0x7c);
        QCOMPARE(luaCounter(qsl("_testKeypadArrow")), 1);
        deliver(modifiers, 0x7c);
        QCOMPARE(luaCounter(qsl("_testKeypadArrow")), 2);
        QCOMPARE(pMudlet->getActiveHost(), mpHost);

        QVERIFY(createCountingKey(qsl("Exact arrow"), Qt::Key_Right, modifiers.toInt(), qsl("_testExactArrow")) > 0);
        deliver(modifiers, 0x7c);
        QCOMPARE(luaCounter(qsl("_testExactArrow")), 1);
        QCOMPARE(luaCounter(qsl("_testKeypadArrow")), 2);
        QVERIFY(mpHost->getKeyUnit()->disableKey(qsl("Exact arrow")));
        deliver(modifiers, 0);
        QTRY_COMPARE(pMudlet->getActiveHost(), pSecond);
        QCOMPARE(luaCounter(qsl("_testKeypadArrow")), 2);

        pMudlet->activateProfile(mpHost);
        *pNext = saved;
        QVERIFY(QMetaObject::invokeMethod(pMudlet, "slot_assignShortcutsFromProfile", Q_ARG(Host*, nullptr)));
        commandLine()->setFocus();
        QShortcut unrelated(sequence, pMudlet);
        QSignalSpy unrelatedActivated(&unrelated, &QShortcut::activated);
        auto* pEditorShortcut = pMudlet->shortcutsManager()->getSequence(qsl("Script editor"));
        QVERIFY(pEditorShortcut);
        const auto savedEditorShortcut = *pEditorShortcut;
        const auto restoreEditorShortcut = qScopeGuard([pEditorShortcut, savedEditorShortcut] {
            *pEditorShortcut = savedEditorShortcut;
        });
        *pEditorShortcut = unrelated.key();

        deliver(modifiers, 0x7c);
        QCOMPARE(unrelatedActivated.count(), 1);
        deliver(keypadModifiers, 0x7c);
        QCOMPARE(unrelatedActivated.count(), 2);
        QCOMPARE(luaCounter(qsl("_testKeypadArrow")), 2);
        QCOMPARE(pMudlet->getActiveHost(), mpHost);

        const QString warning = dlgTriggerEditor::takenKeyWarning(mpHost, mpHost->getKeyUnit()->getKey(bindingId));
        QVERIFY2(warning.contains(qsl("may prevent this key binding from firing")), qPrintable(warning));
#endif
    }

    void test_mapperArrowBindingAndProfileShortcut_data()
    {
        QTest::addColumn<Qt::FocusReason>("focusReason");
        QTest::addColumn<Qt::KeyboardModifiers>("flags");
        QTest::addColumn<bool>("hasExactBinding");
        QTest::addColumn<bool>("searching");
        const auto modified = Qt::AltModifier | Qt::MetaModifier;
        const auto flagged = modified | Qt::KeypadModifier;
        QTest::newRow("click-missing-keypad") << Qt::MouseFocusReason << modified << false << false;
        QTest::newRow("tab-missing-keypad") << Qt::TabFocusReason << modified << false << false;
        QTest::newRow("click-with-keypad") << Qt::MouseFocusReason << flagged << false << false;
        QTest::newRow("tab-with-keypad") << Qt::TabFocusReason << flagged << false << false;
        QTest::newRow("tab-exact-before-fallback") << Qt::TabFocusReason << modified << true << false;
        QTest::newRow("tab-plain-missing-keypad") << Qt::TabFocusReason << Qt::KeyboardModifiers(Qt::NoModifier) << false << false;
        QTest::newRow("tab-plain-with-keypad") << Qt::TabFocusReason << Qt::KeyboardModifiers(Qt::KeypadModifier) << false << false;
        QTest::newRow("search-missing-keypad") << Qt::TabFocusReason << Qt::KeyboardModifiers(Qt::NoModifier) << false << true;
        QTest::newRow("search-with-keypad") << Qt::TabFocusReason << Qt::KeyboardModifiers(Qt::KeypadModifier) << false << true;
    }

    void test_mapperArrowBindingAndProfileShortcut()
    {
#if !defined(MUDLET_TEST_NATIVE_SHORTCUT)
        QSKIP("Qt GuiPrivate headers are needed to deliver native shortcut events");
#else
        QFETCH(Qt::FocusReason, focusReason);
        QFETCH(Qt::KeyboardModifiers, flags);
        QFETCH(bool, hasExactBinding);
        QFETCH(bool, searching);
        const auto modifiers = flags & ~Qt::KeypadModifier;
        const QKeySequence sequence(QKeyCombination(modifiers, Qt::Key_Right));
        auto* pMudlet = mudlet::self();
        const QString secondProfile = qsl("ProfileSwitchShortcut-Second");
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, secondProfile)));
        pMudlet->doAutoLogin(secondProfile, true);
        pMudlet->activateProfile(mpHost);
        auto* pNext = pMudlet->shortcutsManager()->getSequence(qsl("Next profile"));
        QVERIFY(pNext);
        const QKeySequence saved = *pNext;
        const auto restore = qScopeGuard([this, pMudlet, pNext, saved] {
            *pNext = saved;
            pMudlet->activateProfile(mpHost);
            QMetaObject::invokeMethod(pMudlet, "slot_assignShortcutsFromProfile", Q_ARG(Host*, nullptr));
        });
        *pNext = sequence;
        QVERIFY(QMetaObject::invokeMethod(pMudlet, "slot_assignShortcutsFromProfile", Q_ARG(Host*, nullptr)));
        QVERIFY(shortcutInstalledFor(sequence));

        QVERIFY(mpHost->mpMap);
        ModernGLWidget mapper(mpHost->mpMap.data(), mpHost, pMudlet);
        mapper.resize(400, 300);
        pMudlet->show();
        mapper.show();
        pMudlet->activateWindow();
        QTRY_COMPARE(QApplication::activeWindow(), pMudlet);
        commandLine()->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), commandLine());
        mapper.setFocus(focusReason);
        QTRY_COMPARE(QApplication::focusWidget(), &mapper);
        QVERIFY(pMudlet->windowHandle());

        const QString keypadCounter = qsl("_testMapperKeypadArrow");
        const QString exactCounter = qsl("_testMapperExactArrow");
        const int keypadHits = luaCounter(keypadCounter);
        const int exactHits = luaCounter(exactCounter);
        QVERIFY(createCountingKey(qsl("Mapper keypad arrow"), Qt::Key_Right, (modifiers | Qt::KeypadModifier).toInt(), keypadCounter) > 0);
        if (hasExactBinding) {
            QVERIFY(createCountingKey(qsl("Mapper exact arrow"), Qt::Key_Right, modifiers.toInt(), exactCounter) > 0);
        }

        constexpr quint32 nativeRight = 0x7c;
        if (searching) {
            mapper.openSearch();
            QTRY_VERIFY(mapper.isAncestorOf(QApplication::focusWidget()));
            auto* pSearch = qobject_cast<QLineEdit*>(QApplication::focusWidget());
            QVERIFY(pSearch);
            pSearch->setText(qsl("a room"));
            pSearch->setCursorPosition(0);
            QKeyEvent probe(QEvent::ShortcutOverride, Qt::Key_Right, flags, 0, nativeRight, 0);
            probe.ignore();
            QApplication::sendEvent(&mapper, &probe);
            QVERIFY(!probe.isAccepted());
            deliverNativeRightArrow(pMudlet->windowHandle(), flags, nativeRight);
            QCOMPARE(pSearch->cursorPosition(), 1);
            QCOMPARE(pMudlet->getActiveHost(), mpHost);
        } else if (modifiers == Qt::NoModifier) {
            const bool wouldNeedFallback = !flags.testFlag(Qt::KeypadModifier);
            if (wouldNeedFallback) {
                *pNext = QKeySequence();
                QVERIFY(QMetaObject::invokeMethod(pMudlet, "slot_assignShortcutsFromProfile", Q_ARG(Host*, nullptr)));
            }
            const auto center = mapper.viewCenter();
            deliverNativeRightArrow(pMudlet->windowHandle(), flags, nativeRight);
            QCOMPARE(pMudlet->getActiveHost(), mpHost);
            QCOMPARE(QApplication::focusWidget(), &mapper);
            QVERIFY(mapper.viewCenter() != center);
            if (wouldNeedFallback) {
                // A fallback binding must leave the profile shortcut free to intercept an arrow reserved for panning.
                *pNext = sequence;
                QVERIFY(QMetaObject::invokeMethod(pMudlet, "slot_assignShortcutsFromProfile", Q_ARG(Host*, nullptr)));
                deliverNativeRightArrow(pMudlet->windowHandle(), flags, nativeRight);
                QCOMPARE(pMudlet->getActiveHost()->getName(), secondProfile);
            }
        } else {
            deliverNativeRightArrow(pMudlet->windowHandle(), flags, nativeRight);
            QCOMPARE(pMudlet->getActiveHost()->getName(), mpHost->getName());
            QCOMPARE(QApplication::focusWidget(), commandLine());
        }
        const bool forwarded = !searching && modifiers != Qt::NoModifier;
        QCOMPARE(luaCounter(keypadCounter), keypadHits + (forwarded && !hasExactBinding));
        QCOMPARE(luaCounter(exactCounter), exactHits + (forwarded && hasExactBinding));
#endif
    }
#endif

    // These keys build non-empty candidate sequences, which cannot compare equal
    // to a cleared shortcut whether or not profileSwitchShortcutMatches() guards
    // against empty ones - the press that can is covered by
    // test_aClearedProfileShortcutDoesNotMatchAnUnnamedKeyPress()
    void test_aClearedProfileShortcutDoesNotClaimEveryKey()
    {
        auto [key, modifiers] = scriptEditorShortcut();
        QVERIFY(createCountingKey(qsl("Script editor shortcut binding"), key, modifiers, qsl("_testEditorCleared")) > 0);
        QVERIFY(createCountingKey(qsl("F5 binding"), Qt::Key_F5, Qt::NoModifier, qsl("_testF5")) > 0);

        auto* sequence = mudlet::self()->shortcutsManager()->getSequence(qsl("Switch to profile 1"));
        QVERIFY2(sequence, "'Switch to profile 1' is not registered with the shortcuts manager");
        const QKeySequence saved = *sequence;
        *sequence = QKeySequence();

        const bool editorClaimed = overrideClaimed(key, modifiers);
        const bool f5Claimed = overrideClaimed(Qt::Key_F5, Qt::NoModifier);
        *sequence = saved;

        QVERIFY2(!editorClaimed, "A cleared profile switching shortcut made an unrelated bound key claim the override");
        QVERIFY2(!f5Claimed, "A cleared profile switching shortcut made an unrelated bound key claim the override");
    }

    // Qt spells a press it cannot name as either key() == 0 or Qt::Key_unknown,
    // and only the 0 spelling builds an empty candidate sequence. A shortcut
    // cleared in the preferences is empty too, and two empty sequences compare
    // equal, so for as long as any one profile switching shortcut is cleared an
    // unnamed press matches it unless profileSwitchShortcutMatches() rejects
    // empty sequences. Every modifier that function strips reaches that point,
    // so a guard applied to only some of the candidates is caught too.
    //
    // Asserted on profileSwitchShortcutMatches() rather than through
    // overrideClaimed() because QPlainTextEdit's own ShortcutOverride handling
    // (QWidgetTextControl) accepts any unmodified key below Qt::Key_Escape as a
    // text editing shortcut, so the command line claims an unnamed press either
    // way and the end-to-end path cannot tell the two apart.
    void test_aClearedProfileShortcutDoesNotMatchAnUnnamedKeyPress()
    {
        constexpr int unnamedKey = 0;

        auto* sequence = mudlet::self()->shortcutsManager()->getSequence(qsl("Switch to profile 1"));
        QVERIFY2(sequence, "'Switch to profile 1' is not registered with the shortcuts manager");
        const QKeySequence saved = *sequence;
        *sequence = QKeySequence();

        const bool clearedShortcutIsEmpty = sequence->isEmpty();
        QStringList matchedModifiers;
        for (const auto modifiers :
             {Qt::KeyboardModifiers(Qt::NoModifier), Qt::KeyboardModifiers(Qt::KeypadModifier), Qt::KeyboardModifiers(Qt::ShiftModifier), Qt::ShiftModifier | Qt::KeypadModifier}) {
            const QKeyEvent unnamedPress(QEvent::ShortcutOverride, unnamedKey, modifiers);
            if (mudlet::self()->profileSwitchShortcutMatches(&unnamedPress)) {
                matchedModifiers << qsl("0x%1").arg(modifiers.toInt(), 0, 16);
            }
        }
        *sequence = saved;

        QVERIFY2(clearedShortcutIsEmpty, "Clearing the shortcut did not leave it empty, so this test proves nothing");
        QVERIFY2(QKeySequence(QKeyCombination(Qt::NoModifier, static_cast<Qt::Key>(unnamedKey))).isEmpty(), "An unnamed key no longer builds an empty sequence, so this test proves nothing");
        QVERIFY2(matchedModifiers.isEmpty(), qPrintable(qsl("A cleared profile switching shortcut matched a key press Qt could not name, with modifiers %1").arg(matchedModifiers.join(qsl(", ")))));
    }

    // QShortcutMap retries with the keypad modifier stripped, so Ctrl and a
    // numpad digit activates the plain Ctrl+1 shortcut
    void test_userBindingOnAKeypadDigitClaimsTheShortcut()
    {
        const auto modifiers = Qt::ControlModifier | Qt::KeypadModifier;
        QVERIFY(createCountingKey(qsl("Ctrl+keypad 1 binding"), Qt::Key_1, modifiers, qsl("_testKeypad1")) > 0);

        QVERIFY2(overrideClaimed(Qt::Key_1, modifiers), "A user key binding on Ctrl and a keypad digit did not claim the key");
    }

    // Layouts needing Shift for a top-row digit (French AZERTY) record the
    // binding with Shift, and QShortcutMap drops the Shift it consumed
    void test_userBindingOnAShiftedDigitClaimsTheShortcut()
    {
        const auto modifiers = Qt::ControlModifier | Qt::ShiftModifier;
        QVERIFY(createCountingKey(qsl("Ctrl+Shift+1 binding"), Qt::Key_1, modifiers, qsl("_testShift1")) > 0);

        QVERIFY2(overrideClaimed(Qt::Key_1, modifiers), "A user key binding on Ctrl+Shift and a digit did not claim the key");
    }

    void test_claimedBindingRunsExactlyOnce()
    {
        QVERIFY(createCountingKey(qsl("Ctrl+4 binding"), Qt::Key_4, Qt::ControlModifier, qsl("_testCtrl4")) > 0);
        QCOMPARE(luaCounter(qsl("_testCtrl4")), 0);

        QVERIFY(overrideClaimed(Qt::Key_4, Qt::ControlModifier));
        QCOMPARE(luaCounter(qsl("_testCtrl4")), 0); // the probe must not execute anything

        sendKeyPress(Qt::Key_4, Qt::ControlModifier);
        QCOMPARE(luaCounter(qsl("_testCtrl4")), 1);
    }

private:
    void startProfile(const QString& hostname, const QString& address, const QString& port)
    {
        auto host = TestProfile::create(hostname, address, port);
        if (!host) {
            QFAIL("No active host available for the test.");
        }

        QSignalSpy connectionSpy(&(host->mTelnet), &cTelnet::signal_connected);
        if (!connectionSpy.wait(2s)) {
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

#include "ProfileSwitchShortcutTest.moc"
MUDLET_GROUPED_TEST_MAIN(ProfileSwitchShortcutTest)

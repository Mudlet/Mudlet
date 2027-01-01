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

// Everything TCommandLine::event() does with a key press: sending a command,
// walking the history, completing from the game's output and from the
// registered suggestions, and the editing keys it has to intercept to keep its
// completion state honest.
//
// None of it is reachable from a Lua spec. Lua can put text into a command line
// and read it back, but it has no way to press a key in one - which is exactly
// why UI_spec.lua:6734 ("the callback only fires on a typed Enter"),
// GeyserCommandLine_spec.lua:152 and GeyserMiniConsole_spec.lua:294 are marked
// pending. Every branch below hangs off a QKeyEvent arriving at the widget.
//
// A fresh sub command line per test rather than the profile's main one: the
// history list is private and has no reset, so a shared command line would
// make each test's history depend on the ones that ran before it.

#include <QClipboard>
#include <QFileInfo>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextLayout>
#include <QtTest/QtTest>

#include <chrono>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "ProfileTestHelper.h"
#include "RecordingTelnetServer.h"
#include "KeyUnit.h"
#include "TCommandLine.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TTextEdit.h"
#include "TUiTour.h"
#include "ctelnet.h"
#include "mudlet.h"
#include "utils.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// Qt::ControlModifier is Command on macOS, where the Ctrl key arrives as Qt::MetaModifier
#if defined(Q_OS_MACOS)
static constexpr Qt::KeyboardModifier controlKey = Qt::MetaModifier;
#else
static constexpr Qt::KeyboardModifier controlKey = Qt::ControlModifier;
#endif

class CommandLineKeyHandlingTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    RecordingTelnetServer* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("Test-CommandLine-Keys");
    const QString mLocalhost = qsl("localhost");
    int mLineCounter = 0;
    QString mLineName;
    QStringList mPermKeyNames;

    // setupConfig() consults portable.txt before the XDG logic
    static bool portableMarkerPresent()
    {
        return QFileInfo::exists(qsl("%1/portable.txt").arg(QCoreApplication::applicationDirPath())) || QFileInfo::exists(qsl("%1/.config/mudlet/portable.txt").arg(QDir::homePath()));
    }

    // A command line of this test's own, with an empty history and no
    // suggestions. Lua cannot delete one again, but it is parented into the
    // console so the profile's teardown takes it with it.
    TCommandLine* freshCommandLine()
    {
        mLineName = qsl("keyHandlingLine%1").arg(++mLineCounter);
        auto [created, message] = mpHost->mainConsoleView()->createCommandLine(QString(), mLineName, 0, 0, 300, 30);
        if (!created) {
            qWarning() << "CommandLineKeyHandlingTest - could not create a command line:" << message;
            return nullptr;
        }
        TCommandLine* pCommandLine = mpHost->mainConsoleView()->subCommandLineWidget(mLineName);
        if (pCommandLine) {
            pCommandLine->mSaveCommands = false;
        }
        return pCommandLine;
    }

    static void type(TCommandLine* pCommandLine, const QString& text) { QTest::keyClicks(pCommandLine, text); }

    static void addAutoClearRows()
    {
        QTest::addColumn<bool>("autoClear");
        QTest::newRow("auto-clear off") << false;
        QTest::newRow("auto-clear on") << true;
    }

    // Model the usual macOS Up/Down event. Tests for the alternate event spell
    // out their modifiers in QTest::keyClick instead.
    static void press(TCommandLine* pCommandLine, const Qt::Key key, const Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        Qt::KeyboardModifiers sentModifiers = modifiers;
#if defined(Q_OS_MACOS)
        if (key == Qt::Key_Up || key == Qt::Key_Down) {
            sentModifiers |= Qt::KeypadModifier;
        }
#endif
        QTest::keyClick(pCommandLine, key, sentModifiers);
    }

    static void sendArrow(TCommandLine* pCommandLine, Qt::Key key, Qt::KeyboardModifiers modifiers)
    {
#if defined(Q_OS_MACOS)
        const quint32 virtualKeys[] = {0x7b, 0x7e, 0x7c, 0x7d}; // Left, Up, Right, Down in Qt key order
        QKeyEvent event(QEvent::KeyPress, key, modifiers, 0, virtualKeys[key - Qt::Key_Left], 0);
        QApplication::sendEvent(pCommandLine, &event);
#else
        QTest::keyClick(pCommandLine, key, modifiers);
#endif
    }

    static QString selection(const TCommandLine* pCommandLine) { return pCommandLine->textCursor().selectedText(); }

    static void select(TCommandLine* pCommandLine, const int from, const int to)
    {
        QTextCursor cursor = pCommandLine->textCursor();
        cursor.setPosition(from);
        cursor.setPosition(to, QTextCursor::KeepAnchor);
        pCommandLine->setTextCursor(cursor);
    }

    // Puts text into the command line without going through the keys, for the
    // cases whose subject is what a key does to text that is already there - a
    // pasted line feed is not something QTest::keyClicks can type.
    static void setText(TCommandLine* pCommandLine, const QString& text)
    {
        pCommandLine->setPlainText(text);
        pCommandLine->moveCursor(QTextCursor::End);
    }

    // The bytes a run of commands makes on the wire, so a test can tell one
    // command carrying a line feed from two separate commands - the console
    // echo cannot, since it shows the same thing either way.
    QByteArray asSent(const QStringList& commands) const
    {
        const QByteArray eol = mpHost->mUSE_UNIX_EOL ? QByteArrayLiteral("\n") : QByteArrayLiteral("\r\n");
        QByteArray wire;
        for (const QString& command : commands) {
            wire += command.toUtf8() + eol;
        }
        return wire;
    }

    // Sends a command and puts the history position back to the newest end.
    // Sending leaves it one step in, on the command just sent, and typing the
    // next command is what normally puts it back - Escape is the other way, and
    // needs no text of its own that a later recall could then find.
    void sendCommand(TCommandLine* pCommandLine, const QString& command)
    {
        setText(pCommandLine, QString());
        type(pCommandLine, command);
        press(pCommandLine, Qt::Key_Return);
        press(pCommandLine, Qt::Key_Escape);
        setText(pCommandLine, QString());
    }

    bool runLua(const QString& script) { return mpHost->mLuaInterpreter.compileAndExecuteScript(script); }

    // What a script would see, so a callback that never ran is an empty string
    // rather than a stale one - every test that reads this clears it first.
    QString luaGlobal(const char* name) const
    {
        lua_State* L = mpHost->mLuaInterpreter.getLuaGlobalState();
        lua_getglobal(L, name);
        const QString value = lua_isstring(L, -1) ? QString::fromUtf8(lua_tostring(L, -1)) : QString();
        lua_pop(L, 1);
        return value;
    }

    // A permanent key cannot be deleted from Lua, only switched off, and one
    // left active on a plain letter would eat that letter in every test that
    // runs after it.
    void switchOffAfterwards(const QStringList& names) { mPermKeyNames << names; }

#if defined(Q_OS_MACOS)
    std::pair<int, QString> registerArrowBinding(QString name, int key, Qt::KeyboardModifiers modifiers, QString script, QString parent = QString())
    {
        int mask = modifiers.toInt();
        switchOffAfterwards({name});
        return mpHost->mLuaInterpreter.startPermKey(name, parent, key, mask, script);
    }
#endif

    bool waitForServerToReceive(const QByteArray& text) const
    {
        return QTest::qWaitFor(
                [this, &text]() {
                    return mpServer->received().contains(text);
                },
                5s);
    }

    QString lineContaining(const QString& text) const
    {
        TBuffer& buffer = mpHost->mainConsoleView()->buffer;
        for (int i = 0; i <= buffer.getLastLineNumber(); ++i) {
            if (buffer.line(i).contains(text)) {
                return buffer.line(i);
            }
        }
        return QString();
    }

    bool bufferContains(const QString& text) const { return !lineContaining(text).isEmpty(); }

    int countLines(const QString& text) const
    {
        int found = 0;
        TBuffer& buffer = mpHost->mainConsoleView()->buffer;
        for (int i = 0; i <= buffer.getLastLineNumber(); ++i) {
            if (buffer.line(i).contains(text)) {
                ++found;
            }
        }
        return found;
    }

    // signal_disconnected comes ahead of the messages that report the disconnection, the connection time among them
    bool disconnectAndWait()
    {
        const int endingsBefore = countLines(qsl("Connection time:"));
        mpHost->mTelnet.disconnectIt();
        return QTest::qWaitFor(
                [&]() {
                    return countLines(qsl("Connection time:")) > endingsBefore;
                },
                10s);
    }

    bool connectAgain()
    {
        QSignalSpy connected(&mpHost->mTelnet, &cTelnet::signal_connected);
        mpHost->mTelnet.connectIt(mLocalhost, mpServer->serverPort());
        return !connected.isEmpty() || connected.wait(15s);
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

        mpServer = new RecordingTelnetServer(qApp);
        QVERIFY2(mpServer->start(), "RecordingTelnetServer failed to bind a loopback port");

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        // A config dir of this test's own reads as a brand new installation, so
        // the first-run interface tour would open a second after the profile
        // loads and its application-wide event filter would swallow every key
        // aimed at the main window - silently, for as many slots as the tour
        // stays up. Written before init(), which is what stamps an untouched
        // config as a first launch: a settings file that already holds
        // something is how mudletUsedBefore() recognises an existing player,
        // which keeps the rest of the first-run interface away as well.
        TUiTour::rememberShown();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        QVERIFY2(mudlet::self()->experiencedMudletPlayer(), "the first-run UI would open over these tests and eat their key presses");
        QDir(MudletApp::getMudletPath(enums::profileHomePath, mHostname)).removeRecursively();

        mpHost = TestProfile::create(mHostname, mLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY2(mpHost, "Could not create the test profile - see the warning above for the step that timed out.");

        QSignalSpy connected(&mpHost->mTelnet, &cTelnet::signal_connected);
        if (connected.isEmpty()) {
            QVERIFY2(connected.wait(15s), "The test profile never connected to the recording server.");
        }
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            QDir(MudletApp::getMudletPath(enums::profileHomePath, mHostname)).removeRecursively();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // Both preferences change what a key press does rather than only what it
    // looks like, so each test starts from the shipped defaults.
    void init()
    {
        QVERIFY(mpHost);
        mpHost->mAutoClearCommandLineAfterSend = false;
        mpHost->mHighlightHistory = true;
        mpServer->forgetReceived();
    }

    void cleanup()
    {
        if (!mLineName.isEmpty()) {
            mpHost->resetCmdLineAction(mLineName);
            mLineName.clear();
        }
        for (const QString& name : mPermKeyNames) {
            mpHost->getKeyUnit()->disableKey(name);
        }
        mPermKeyNames.clear();
    }

    // The floor the rest of the file stands on: without this, a command line
    // that quietly ignored every key press would still satisfy assertions that
    // only ever look at what was sent.
    void test_typedCharactersReachTheDocument()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(pCommandLine->toPlainText().isEmpty());

        type(pCommandLine, qsl("say hello"));

        QCOMPARE(pCommandLine->toPlainText(), qsl("say hello"));
    }

    // Return with no modifiers is what puts a command on the wire.
    void test_returnSendsWhatWasTyped()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QSignalSpy submitted(pCommandLine, &TCommandLine::commandSubmitted);

        type(pCommandLine, qsl("look north"));
        QVERIFY2(!mpServer->received().contains("look north"), "the command reached the game before Return was pressed");

        press(pCommandLine, Qt::Key_Return);

        QCOMPARE(submitted.count(), 1);
        QVERIFY2(waitForServerToReceive("look north"), qPrintable(qsl("the game never received the command - it got: %1").arg(QString::fromUtf8(mpServer->received()))));
    }

    // The keypad's Enter arrives with the keypad modifier set and has to do the
    // same thing as the main Return.
    void test_keypadEnterSendsTheCommandToo()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("kneel"));
        press(pCommandLine, Qt::Key_Enter, Qt::KeypadModifier);

        QVERIFY2(waitForServerToReceive("kneel"), qPrintable(qsl("the game never received the command - it got: %1").arg(QString::fromUtf8(mpServer->received()))));
    }

    // A pasted block of several lines is several commands, not one. Sent as a
    // single command it would lose the line feed on the way past
    // cTelnet::sendData, so the game would be asked to run the two lines run
    // together as one word.
    void test_returnSendsEachLineAsItsOwnCommand()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        setText(pCommandLine, qsl("firstofthepair\nsecondofthepair"));
        press(pCommandLine, Qt::Key_Return);

        QVERIFY2(waitForServerToReceive(asSent({qsl("firstofthepair"), qsl("secondofthepair")})),
                 qPrintable(qsl("the two lines did not reach the game as two commands - the wire holds %1").arg(QString::fromUtf8(mpServer->received().toPercentEncoding()))));
    }

    // Ctrl+Return scrolls the console back to the bottom, and must not also send
    void test_ctrlReturnDoesNotSendTheCommand()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("neversentcommand"));
        press(pCommandLine, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(pCommandLine->toPlainText(), qsl("neversentcommand"));

        // A command that does go, so that by the time the wire is read it has
        // had every chance to carry the one before it as well
        sendCommand(pCommandLine, qsl("commandsentafterwards"));
        QVERIFY2(waitForServerToReceive("commandsentafterwards"), "the command sent afterwards never arrived, so nothing can be concluded about the one before it");

        QVERIFY2(!mpServer->received().contains(QByteArrayLiteral("neversentcommand")), "Ctrl+Return sent the command as well as scrolling to the bottom");
    }

    // UI_spec.lua:6734 and GeyserCommandLine_spec.lua:152: setCmdLineAction
    // redirects a command line away from the game and into a Lua function, and
    // only a typed Enter makes that happen.
    void test_returnRunsTheCommandLineActionInsteadOfSending()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        QVERIFY(runLua(qsl("cmdLineActionSaw = ''")));
        QVERIFY(runLua(qsl("setCmdLineAction('%1', function(text) cmdLineActionSaw = text end)").arg(mLineName)));
        QVERIFY2(pCommandLine->mActionFunction, "setCmdLineAction did not reach the command line, so the rest of this proves nothing");

        type(pCommandLine, qsl("into the action"));
        QCOMPARE(luaGlobal("cmdLineActionSaw"), QString());

        press(pCommandLine, Qt::Key_Return);

        QCOMPARE(luaGlobal("cmdLineActionSaw"), qsl("into the action"));
        // Two escapes rather than one: the action replaces the send, it does not
        // run alongside it.
        QTest::qWait(200ms);
        QVERIFY2(!mpServer->received().contains("into the action"), "the command went to the game as well as to the action");
    }

    // resetCmdLineAction hands the command line back to the game.
    void test_resettingTheActionSendsToTheGameAgain()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        QVERIFY(runLua(qsl("cmdLineActionSaw = ''")));
        QVERIFY(runLua(qsl("setCmdLineAction('%1', function(text) cmdLineActionSaw = text end)").arg(mLineName)));
        QVERIFY(runLua(qsl("resetCmdLineAction('%1')").arg(mLineName)));
        QCOMPARE(pCommandLine->mActionFunction, 0);

        type(pCommandLine, qsl("back to the game"));
        press(pCommandLine, Qt::Key_Return);

        QCOMPARE(luaGlobal("cmdLineActionSaw"), QString());
        QVERIFY2(waitForServerToReceive("back to the game"), qPrintable(qsl("the game never received the command - it got: %1").arg(QString::fromUtf8(mpServer->received()))));
    }

    // Shift+Return is the multi-line escape hatch: it adds a line rather than
    // sending, and the whole lot goes out one command per line afterwards.
    void test_shiftReturnAddsALineInsteadOfSending()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("north"));
        press(pCommandLine, Qt::Key_Return, Qt::ShiftModifier);
        type(pCommandLine, qsl("east"));

        QCOMPARE(pCommandLine->document()->blockCount(), 2);
        QVERIFY2(!mpServer->received().contains("north"), "Shift+Return sent the line instead of adding to it");

        press(pCommandLine, Qt::Key_Return);

        QVERIFY2(waitForServerToReceive("north"), "the first of the two lines never reached the game");
        QVERIFY2(waitForServerToReceive("east"), "the second of the two lines never reached the game");
    }

    // An action that resets itself on the first of several lines leaves the rest to go to the game
    void test_linesAfterAnActionResetsItselfGoToTheGame()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("cmdLineActionSaw = ''")));
        QVERIFY(runLua(qsl("setCmdLineAction('%1', function(text) cmdLineActionSaw = text resetCmdLineAction('%1') end)").arg(mLineName)));

        type(pCommandLine, qsl("to the action"));
        press(pCommandLine, Qt::Key_Return, Qt::ShiftModifier);
        type(pCommandLine, qsl("to the game"));
        press(pCommandLine, Qt::Key_Return);

        QCOMPARE(luaGlobal("cmdLineActionSaw"), qsl("to the action"));
        QVERIFY2(waitForServerToReceive("to the game"), qPrintable(qsl("the game never received the second line - it got: %1").arg(QString::fromUtf8(mpServer->received()))));
    }

    // The preference decides what is left in the box afterwards: cleared, or
    // kept and selected so the next thing typed replaces it.
    void test_autoClearPreferenceDecidesWhatIsLeftBehind()
    {
        mpHost->mAutoClearCommandLineAfterSend = false;
        TCommandLine* pKept = freshCommandLine();
        QVERIFY(pKept);
        type(pKept, qsl("kept"));
        press(pKept, Qt::Key_Return);
        QCOMPARE(pKept->toPlainText(), qsl("kept"));
        QCOMPARE(selection(pKept), qsl("kept"));

        mpHost->mAutoClearCommandLineAfterSend = true;
        TCommandLine* pCleared = freshCommandLine();
        QVERIFY(pCleared);
        type(pCleared, qsl("cleared"));
        press(pCleared, Qt::Key_Return);
        QCOMPARE(pCleared->toPlainText(), QString());
    }

    // An alias that fills the line in for the player, like "t bob" writing
    // "tell bob ", must not have that cleared, or selected for the next key
    // to replace.
    void test_textAnAliasWritesIsLeftForThePlayerToFinish_data() { addAutoClearRows(); }

    void test_textAnAliasWritesIsLeftForThePlayerToFinish()
    {
        QFETCH(const bool, autoClear);
        mpHost->mAutoClearCommandLineAfterSend = autoClear;
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("specPrefillAlias = tempAlias([[^specPrefill (\\w+)$]], [[printCmdLine('%1', 'tell ' .. matches[2] .. ' ')]])").arg(mLineName)));
        const auto killPrefillAlias = qScopeGuard([this] {
            runLua(qsl("killAlias(specPrefillAlias)"));
        });

        type(pCommandLine, qsl("specPrefill bob"));
        press(pCommandLine, Qt::Key_Return);

        QCOMPARE(pCommandLine->toPlainText(), qsl("tell bob "));
        QCOMPARE(selection(pCommandLine), QString());
        type(pCommandLine, qsl("hi"));
        QCOMPARE(pCommandLine->toPlainText(), qsl("tell bob hi"));
    }

    // Writing back the very text that was sent still counts as the script's
    void test_aCommandAnAliasWritesBackIsLeftAsWritten()
    {
        mpHost->mAutoClearCommandLineAfterSend = true;
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("specStickyAlias = tempAlias([[^specSticky$]], [[printCmdLine('%1', 'specSticky')]])").arg(mLineName)));
        const auto killStickyAlias = qScopeGuard([this] {
            runLua(qsl("killAlias(specStickyAlias)"));
        });

        type(pCommandLine, qsl("specSticky"));
        press(pCommandLine, Qt::Key_Return);

        QCOMPARE(pCommandLine->toPlainText(), qsl("specSticky"));
    }

    // A setCmdLineAction() field that writes to its line, as packages' settings
    // fields do, is still cleared or selected for the next value to replace
    void test_anActionFieldThatWritesItsLineIsClearedOrSelected_data() { addAutoClearRows(); }

    void test_anActionFieldThatWritesItsLineIsClearedOrSelected()
    {
        QFETCH(const bool, autoClear);
        mpHost->mAutoClearCommandLineAfterSend = autoClear;
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("setCmdLineAction('%1', function(text) printCmdLine('%1', text .. '0') end)").arg(mLineName)));

        type(pCommandLine, qsl("25"));
        press(pCommandLine, Qt::Key_Return);

        const QString expected = autoClear ? QString() : qsl("250");
        QCOMPARE(pCommandLine->toPlainText(), expected);
        QCOMPARE(selection(pCommandLine), expected);
    }

    // As does a one-shot field whose action resets itself before writing its value back
    void test_anActionFieldThatResetsItselfKeepsItsValueSelected()
    {
        mpHost->mAutoClearCommandLineAfterSend = false;
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("setCmdLineAction('%1', function(text) resetCmdLineAction('%1') printCmdLine('%1', text .. '0') end)").arg(mLineName)));

        type(pCommandLine, qsl("25"));
        press(pCommandLine, Qt::Key_Return);

        QCOMPARE(pCommandLine->toPlainText(), qsl("250"));
        QCOMPARE(selection(pCommandLine), qsl("250"));
    }

    // An alias that leaves the line alone has it cleared or selected as usual
    void test_anAliasThatDoesNotWriteLeavesTheUsualClearOrSelect_data() { addAutoClearRows(); }

    void test_anAliasThatDoesNotWriteLeavesTheUsualClearOrSelect()
    {
        QFETCH(const bool, autoClear);
        mpHost->mAutoClearCommandLineAfterSend = autoClear;
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("specQuietAlias = tempAlias([[^specQuiet$]], [[specQuietSaw = getCmdLine('%1')]])").arg(mLineName)));
        const auto killQuietAlias = qScopeGuard([this] {
            runLua(qsl("killAlias(specQuietAlias)"));
        });

        type(pCommandLine, qsl("specQuiet"));
        press(pCommandLine, Qt::Key_Return);

        QCOMPARE(luaGlobal("specQuietSaw"), qsl("specQuiet"));
        const QString expected = autoClear ? QString() : qsl("specQuiet");
        QCOMPARE(pCommandLine->toPlainText(), expected);
        QCOMPARE(selection(pCommandLine), expected);
    }

    void test_upAndDownWalkTheCommandHistory_data()
    {
        QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
        QTest::newRow("without keypad flag") << Qt::KeyboardModifiers(Qt::NoModifier);
#if defined(Q_OS_MACOS)
        QTest::newRow("with keypad flag") << Qt::KeyboardModifiers(Qt::KeypadModifier);
#endif
    }

    // Up walks back through what was sent, Down comes forward again, and the
    // walk stops at the oldest entry rather than running off the end.
    void test_upAndDownWalkTheCommandHistory()
    {
        QFETCH(Qt::KeyboardModifiers, modifiers);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("alpha"));
        press(pCommandLine, Qt::Key_Return);
        type(pCommandLine, qsl("beta"));
        press(pCommandLine, Qt::Key_Return);

        sendArrow(pCommandLine, Qt::Key_Up, modifiers);
        QCOMPARE(pCommandLine->toPlainText(), qsl("alpha"));
        sendArrow(pCommandLine, Qt::Key_Up, modifiers);
        QCOMPARE(pCommandLine->toPlainText(), qsl("alpha"));

        sendArrow(pCommandLine, Qt::Key_Down, modifiers);
        QCOMPARE(pCommandLine->toPlainText(), qsl("beta"));
    }

#if defined(Q_OS_MACOS)
    void test_arrowsWithoutKeypadMatchSavedKeypadBindings_data()
    {
        QTest::addColumn<Qt::Key>("key");
        QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
        QTest::newRow("Up") << Qt::Key_Up << Qt::KeyboardModifiers(Qt::NoModifier);
        QTest::newRow("Down") << Qt::Key_Down << Qt::KeyboardModifiers(Qt::NoModifier);
        QTest::newRow("Shift+Right") << Qt::Key_Right << Qt::KeyboardModifiers(Qt::ShiftModifier);
        QTest::newRow("Command+Down") << Qt::Key_Down << Qt::KeyboardModifiers(Qt::ControlModifier);
        QTest::newRow("Option+Left") << Qt::Key_Left << Qt::KeyboardModifiers(Qt::AltModifier);
        QTest::newRow("Control+Up") << Qt::Key_Up << Qt::KeyboardModifiers(Qt::MetaModifier);
        QTest::newRow("Shift+Option+Right") << Qt::Key_Right << (Qt::ShiftModifier | Qt::AltModifier);
    }

    void test_arrowsWithoutKeypadMatchSavedKeypadBindings()
    {
        QFETCH(Qt::Key, key);
        QFETCH(Qt::KeyboardModifiers, modifiers);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("a history entry"));
        QVERIFY(runLua(qsl("arrowTrace = ''")));

        const QString name = qsl("keypad arrow %1").arg(mLineCounter);
        const auto keypadModifiers = modifiers | Qt::KeypadModifier;
        const auto [id, message] = registerArrowBinding(name, key, keypadModifiers, qsl("arrowTrace = arrowTrace .. 'K'"));
        QVERIFY2(id > 0, qPrintable(message));

        sendArrow(pCommandLine, key, keypadModifiers);
        QCOMPARE(luaGlobal("arrowTrace"), qsl("K"));
        sendArrow(pCommandLine, key, modifiers);
        QCOMPARE(luaGlobal("arrowTrace"), qsl("KK"));
        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    void test_arrowMatchesOnlyOneModifierSet_data()
    {
        QTest::addColumn<bool>("runAll");
        QTest::newRow("first match") << false;
        QTest::newRow("all matches") << true;
    }

    void test_arrowMatchesOnlyOneModifierSet()
    {
        QFETCH(bool, runAll);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("a history entry"));
        QVERIFY(runLua(qsl("arrowTrace = ''")));
        KeyUnit* pKeys = mpHost->getKeyUnit();
        const bool previousRunAll = pKeys->mRunAllKeyMatches;
        const auto restoreRunAll = qScopeGuard([pKeys, previousRunAll] {
            pKeys->mRunAllKeyMatches = previousRunAll;
        });
        pKeys->mRunAllKeyMatches = runAll;

        const QString prefix = qsl("arrows %1 ").arg(mLineCounter);
        const QString group = prefix + qsl("group");
        const auto [groupId, groupMessage] = registerArrowBinding(group, -1, Qt::NoModifier, QString());
        QVERIFY2(groupId > 0, qPrintable(groupMessage));
        for (const auto& marker : {qsl("F"), qsl("G"), qsl("A"), qsl("B")}) {
            const bool keypad = marker == qsl("F") || marker == qsl("G");
            const auto [id, message] =
                    registerArrowBinding(prefix + marker, Qt::Key_Up, keypad ? Qt::KeypadModifier : Qt::NoModifier, qsl("arrowTrace = arrowTrace .. '%1'").arg(marker), keypad ? group : QString());
            QVERIFY2(id > 0, qPrintable(message));
        }

        sendArrow(pCommandLine, Qt::Key_Up, Qt::NoModifier);
        QCOMPARE(luaGlobal("arrowTrace"), runAll ? qsl("AB") : qsl("A"));
        QCOMPARE(pCommandLine->toPlainText(), QString());

        QVERIFY(pKeys->disableKey(prefix + qsl("A")));
        QVERIFY(pKeys->disableKey(prefix + qsl("B")));
        QVERIFY(runLua(qsl("arrowTrace = ''")));
        sendArrow(pCommandLine, Qt::Key_Up, Qt::NoModifier);
        QCOMPARE(luaGlobal("arrowTrace"), runAll ? qsl("FG") : qsl("F"));
        QCOMPARE(pCommandLine->toPlainText(), QString());

        QVERIFY(pKeys->disableKey(group));
        QVERIFY(pKeys->enableKey(prefix + qsl("A")));
        QVERIFY(runLua(qsl("arrowTrace = ''")));
        sendArrow(pCommandLine, Qt::Key_Up, Qt::KeypadModifier);
        QCOMPARE(luaGlobal("arrowTrace"), QString());
        QCOMPARE(pCommandLine->toPlainText(), qsl("a history entry"));

        QVERIFY(pKeys->disableKey(prefix + qsl("A")));
        setText(pCommandLine, QString());
        sendArrow(pCommandLine, Qt::Key_Up, Qt::NoModifier);
        QCOMPARE(luaGlobal("arrowTrace"), QString());
        QCOMPARE(pCommandLine->toPlainText(), qsl("a history entry"));
    }

    void test_unconfirmedArrowKeepsExactMatchingAndQtNavigation_data()
    {
        QTest::addColumn<quint32>("virtualKey");
        QTest::newRow("keypad eight") << quint32(0x5b);
        QTest::newRow("no metadata") << quint32(0);
        QTest::newRow("mismatched arrow") << quint32(0x7d);
    }

    void test_unconfirmedArrowKeepsExactMatchingAndQtNavigation()
    {
        QFETCH(quint32, virtualKey);
        auto* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("a history entry"));
        QVERIFY(runLua(qsl("arrowTrace = ''")));
        const QString exact = qsl("exact unconfirmed arrow %1").arg(mLineCounter);
        const QString flagged = qsl("flagged unconfirmed arrow %1").arg(mLineCounter);
        QVERIFY(registerArrowBinding(exact, Qt::Key_Up, Qt::NoModifier, qsl("arrowTrace = arrowTrace .. 'E'")).first > 0);
        QVERIFY(registerArrowBinding(flagged, Qt::Key_Up, Qt::KeypadModifier, qsl("arrowTrace = arrowTrace .. 'K'")).first > 0);
        const auto deliver = [pCommandLine, virtualKey](Qt::KeyboardModifiers modifiers) {
            QKeyEvent event(QEvent::KeyPress, Qt::Key_Up, modifiers, 0, virtualKey, 0);
            QApplication::sendEvent(pCommandLine, &event);
        };
        deliver(Qt::NoModifier);
        deliver(Qt::KeypadModifier);
        QCOMPARE(luaGlobal("arrowTrace"), qsl("EK"));
        QVERIFY(mpHost->getKeyUnit()->disableKey(exact));
        deliver(Qt::NoModifier);
        QCOMPARE(luaGlobal("arrowTrace"), qsl("EK"));
        QVERIFY(mpHost->getKeyUnit()->disableKey(flagged));
        deliver(Qt::NoModifier);
        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    void test_shiftAndPhysicalControlKeepTheirEditingBehavior()
    {
        auto* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("a history entry"));
        const QString command = qsl("one\ntwo\nthree");
        setText(pCommandLine, command);
        QPlainTextEdit reference(command);
        reference.moveCursor(QTextCursor::End);
        QKeyEvent physicalControl(QEvent::KeyPress, Qt::Key_Up, Qt::MetaModifier, 0, 0x7e, 0);
        QApplication::sendEvent(&reference, &physicalControl);
        sendArrow(pCommandLine, Qt::Key_Up, Qt::MetaModifier);
        QCOMPARE(pCommandLine->textCursor().position(), reference.textCursor().position());
        QCOMPARE(pCommandLine->toPlainText(), command);
        pCommandLine->moveCursor(QTextCursor::End);
        sendArrow(pCommandLine, Qt::Key_Left, Qt::ShiftModifier);
        QCOMPARE(selection(pCommandLine), qsl("e"));
    }
#endif

    void test_downOnFreshTextBanksItAndClearsTheLine_data() { test_upAndDownWalkTheCommandHistory_data(); }

    // Down on freshly typed text banks it into the history and clears the line -
    // the "I'll come back to this" gesture.
    void test_downOnFreshTextBanksItAndClearsTheLine()
    {
        QFETCH(Qt::KeyboardModifiers, modifiers);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("half written"));
        sendArrow(pCommandLine, Qt::Key_Down, modifiers);

        QCOMPARE(pCommandLine->toPlainText(), QString());
        QVERIFY2(!mpServer->received().contains("half written"), "banking the line sent it to the game");

        sendArrow(pCommandLine, Qt::Key_Up, modifiers);
        QCOMPARE(pCommandLine->toPlainText(), qsl("half written"));
    }

    // With only part of the line selected, Up completes from the history rather
    // than replacing the line: the matched entry is filled in and the part the
    // user did not type is left selected, so typing on replaces it.
    void test_upCompletesFromTheHistoryWhenTheLineIsOnlyPartlySelected()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("hello world"));
        press(pCommandLine, Qt::Key_Return);
        // Return leaves the whole line selected, so typing replaces it and
        // leaves nothing selected - which is the state this branch needs.
        type(pCommandLine, qsl("hel"));
        QCOMPARE(pCommandLine->toPlainText(), qsl("hel"));
        QVERIFY(selection(pCommandLine).isEmpty());

        press(pCommandLine, Qt::Key_Up);

        QCOMPARE(pCommandLine->toPlainText(), qsl("hello world"));
        QCOMPARE(selection(pCommandLine), qsl("lo world"));
    }

    // Each further Up moves on to the next older entry that starts with what was
    // typed, passing over the rest, and once none is left the typed text stays
    // with the caret at its end.
    void test_upStepsOnlyThroughEntriesThatStartWithTheTypedText()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        for (const QString& command : {qsl("look"), qsl("north"), qsl("look at sign"), qsl("say look")}) {
            type(pCommandLine, command);
            press(pCommandLine, Qt::Key_Return);
        }
        type(pCommandLine, qsl("lo"));
        QVERIFY(selection(pCommandLine).isEmpty());

        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look at sign"));
        QCOMPARE(selection(pCommandLine), qsl("ok at sign"));

        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look"));
        QCOMPARE(selection(pCommandLine), qsl("ok"));

        press(pCommandLine, Qt::Key_Escape);
        type(pCommandLine, qsl("xyz"));
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("xyz"));
        QVERIFY(selection(pCommandLine).isEmpty());
        QCOMPARE(pCommandLine->textCursor().position(), 3);
    }

    // Down after Up's completion steps back to the newer match and then to what was
    // typed, rather than banking the completed line and clearing the box.
    void test_downWalksBackThroughUpsCompletions()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        for (const QString& command : {qsl("look"), qsl("north"), qsl("look at sign")}) {
            sendCommand(pCommandLine, command);
        }
        type(pCommandLine, qsl("lo"));

        press(pCommandLine, Qt::Key_Up);
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look"));

        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look at sign"));
        QCOMPARE(selection(pCommandLine), qsl("ok at sign"));

        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), qsl("lo"));
        QVERIFY(selection(pCommandLine).isEmpty());

        // Back on what was typed, Down banks it as it does any fresh text
        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), QString());
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("lo"));
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look at sign"));
    }

    // Up's completion to just what was typed, with no newer match left, is the player's own line, so Down banks it at once
    void test_downBanksALineUpCompletedToItself()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("look"));
        type(pCommandLine, qsl("look"));

        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look"));
        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    // Up past a longer match onto one that is just what was typed leaves nothing selected, yet Down still goes back
    void test_downWalksBackFromACompletionThatIsWhatWasTyped()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        for (const QString& command : {qsl("look"), qsl("north"), qsl("look at sign")}) {
            sendCommand(pCommandLine, command);
        }
        type(pCommandLine, qsl("look"));

        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look at sign"));
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look"));

        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look at sign"));
        QCOMPARE(selection(pCommandLine), qsl(" at sign"));
        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look"));
        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    // With "Highlight history" turned off mid-walk, Down banks the line as it would without one
    void test_downBanksACompletionOnceHighlightHistoryIsOff()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("look at sign"));
        sendCommand(pCommandLine, qsl("look"));
        type(pCommandLine, qsl("lo"));
        press(pCommandLine, Qt::Key_Up);
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look at sign"));
        mpHost->mHighlightHistory = false;
        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), QString());
        press(pCommandLine, Qt::Key_Up);
        const QString after = pCommandLine->toPlainText();
        mpHost->mHighlightHistory = true;
        QCOMPARE(after, qsl("look at sign"));
    }

    // A key that changes nothing between Up and Down leaves the walk where it was
    void test_aKeyThatChangesNothingKeepsTheHistoryWalk()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        for (const QString& command : {qsl("look"), qsl("north"), qsl("look at sign")}) {
            sendCommand(pCommandLine, command);
        }
        type(pCommandLine, qsl("lo"));
        press(pCommandLine, Qt::Key_Up);
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look"));
        press(pCommandLine, Qt::Key_Shift);
        QCOMPARE(selection(pCommandLine), qsl("ok"));
        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look at sign"));
    }

    // Up after accepting a completion looks for longer lines from the newest again
    void test_upAfterAcceptingACompletionSearchesFromTheNewest()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("look at sign"));
        sendCommand(pCommandLine, qsl("look at sign 2"));
        type(pCommandLine, qsl("lo"));

        press(pCommandLine, Qt::Key_Up);
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look at sign"));
        press(pCommandLine, Qt::Key_End);
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look at sign 2"));
        QCOMPARE(selection(pCommandLine), qsl(" 2"));
    }

    // Once the completion is accepted, the line is the player's own and Down banks it
    void test_downBanksAnAcceptedCompletion()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("look"));
        sendCommand(pCommandLine, qsl("look at sign"));
        type(pCommandLine, qsl("lo"));

        press(pCommandLine, Qt::Key_Up);
        press(pCommandLine, Qt::Key_End);
        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), QString());

        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("look at sign"));
    }

    // A selection in the middle of the line is the player's own text, not a completion tail.
    void test_upWithAMidLineSelectionKeepsTheTypedText()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("north"));

        const QString typed = qsl("say abcdefghij KLMNOPQRST");
        setText(pCommandLine, typed);
        select(pCommandLine, 4, 9);
        QCOMPARE(selection(pCommandLine), qsl("abcde"));

        press(pCommandLine, Qt::Key_Up);

        QCOMPARE(pCommandLine->toPlainText(), typed);
        QCOMPARE(selection(pCommandLine), qsl("abcde"));
    }

    // The completed tail starts where the typed prefix ends in UTF-16 units, so
    // a second Up can cut it again and step on to the next older entry.
    void test_upKeepsCyclingWhenThePrefixHoldsAnEmoji()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        // QTest cannot type an emoji, so these are put in place before Return
        for (const QString& command : {qsl("say \U0001F600 ho"), qsl("say \U0001F600 hi")}) {
            setText(pCommandLine, command);
            press(pCommandLine, Qt::Key_Return);
            press(pCommandLine, Qt::Key_Escape);
        }

        const QString prefix = qsl("say \U0001F600");
        setText(pCommandLine, prefix);

        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("say \U0001F600 hi"));
        QCOMPARE(selection(pCommandLine), qsl(" hi"));

        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("say \U0001F600 ho"));
        QCOMPARE(selection(pCommandLine), qsl(" ho"));
    }

    // Shift+End or a double-clicked last word ends where a completion tail does,
    // but was never filled in by Up, so it is not cut off either.
    void test_upWithASelectionThePlayerMadeAtTheEndKeepsTheTypedText()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("north"));

        const QString typed = qsl("say hello world");
        setText(pCommandLine, typed);
        select(pCommandLine, 10, typed.size());
        QCOMPARE(selection(pCommandLine), qsl("world"));

        press(pCommandLine, Qt::Key_Up);

        QCOMPARE(pCommandLine->toPlainText(), typed);
        QCOMPARE(selection(pCommandLine), qsl("world"));
    }

    // With a selection that is not a completion tail, the whole line is what
    // the history entries have to start with.
    void test_upWithAMidLineSelectionCompletesTheWholeLine()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("say hi there friend"));
        sendCommand(pCommandLine, qsl("say hello"));

        setText(pCommandLine, qsl("say hi there"));
        select(pCommandLine, 4, 6);

        press(pCommandLine, Qt::Key_Up);

        QCOMPARE(pCommandLine->toPlainText(), qsl("say hi there friend"));
        QCOMPARE(selection(pCommandLine), qsl(" friend"));
    }

    // A password typed at a game's login prompt arrives with remote echo on -
    // past the hidden-input box, after an Esc - and must not be left in a
    // history the next player at the keyboard can page through.
    void test_aPasswordIsNotKeptInTheHistory()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        sendCommand(pCommandLine, qsl("ordinarycommandbefore"));

        mpHost->setRemoteEchoingActive(true);
        sendCommand(pCommandLine, qsl("hunter2secret"));
        mpHost->setRemoteEchoingActive(false);

        press(pCommandLine, Qt::Key_Up);

        QVERIFY2(pCommandLine->toPlainText() != qsl("hunter2secret"), "the password typed at the game's prompt was kept in the command history");
        QCOMPARE(pCommandLine->toPlainText(), qsl("ordinarycommandbefore"));
    }

    // Tab completes the word being typed from what the game has said recently,
    // and pressing it again cycles on to the next match.
    void test_tabCompletesAWordFromTheConsoleBuffer()
    {
        mpHost->mainConsoleView()->print(qsl("qzxalpha qzxbravo\n"));
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("qzx"));
        press(pCommandLine, Qt::Key_Tab);
        const QString first = pCommandLine->toPlainText();
        QVERIFY2(first == qsl("qzxalpha") || first == qsl("qzxbravo"), qPrintable(qsl("Tab completed to '%1' rather than to either of the words in the buffer").arg(first)));

        press(pCommandLine, Qt::Key_Tab);
        const QString second = pCommandLine->toPlainText();
        QVERIFY2(second == qsl("qzxalpha") || second == qsl("qzxbravo"), qPrintable(qsl("a second Tab left '%1', which is neither of the words in the buffer").arg(second)));
        QVERIFY2(second != first, "a second Tab did not cycle on to the other match");

        // Backtab is the same cycle in reverse
        press(pCommandLine, Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(pCommandLine->toPlainText(), first);
    }

    // Only the word under the cursor is replaced - the words accepted before it
    // are already what the player meant.
    void test_tabCompletesOnlyTheWordBeingTyped()
    {
        mpHost->mainConsoleView()->print(qsl("a qzxquinquagenarian appears\n"));
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("greet qzxquinq"));
        press(pCommandLine, Qt::Key_Tab);

        QCOMPARE(pCommandLine->toPlainText(), qsl("greet qzxquinquagenarian"));
    }

    // The word boundaries the completion works out, both in the game's output and
    // in what has been typed, have to be the Unicode ones, or a player of a game
    // that is not in English gets no completion past the first accented letter
    // (#1954)
    void test_tabCompletesPastANonAsciiLetter()
    {
        mpHost->mainConsoleView()->print(qsl("qzvbjörnsson waves\n"));
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("qzvbj"));
        // QTest's key helpers assert on anything outside ASCII, so the letter this
        // test is about has to be sent as the event a real keyboard produces
        QKeyEvent accentedLetter(QEvent::KeyPress, Qt::Key_Odiaeresis, Qt::NoModifier, qsl("ö"));
        QApplication::sendEvent(pCommandLine, &accentedLetter);
        QCOMPARE(pCommandLine->toPlainText(), qsl("qzvbjö"));

        press(pCommandLine, Qt::Key_Tab);

        QCOMPARE(pCommandLine->toPlainText(), qsl("qzvbjörnsson"));
    }

    // There is no part-word to complete after a space, and guessing one from the
    // word before it would overwrite what was already accepted.
    void test_tabDoesNothingAfterASpace()
    {
        mpHost->mainConsoleView()->print(qsl("the qzxbrachiosaurus lumbers past\n"));
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("qzxbrachiosaurus "));
        press(pCommandLine, Qt::Key_Tab);

        QCOMPARE(pCommandLine->toPlainText(), qsl("qzxbrachiosaurus "));
    }

    // Punctuation ends a word as a space does, so a Tab after it has no part-word to
    // complete and must not glue some word from the game's output onto the line
    void test_tabDoesNothingAfterPunctuation_data()
    {
        QTest::addColumn<QString>("typed");
        QTest::newRow("comma") << qsl("qzxpterodactyl,");
        QTest::newRow("full stop after a space") << qsl("look .");
        QTest::newRow("exclamation mark") << qsl("say hello qzxpterodactyl!");
    }

    void test_tabDoesNothingAfterPunctuation()
    {
        QFETCH(QString, typed);
        mpHost->mainConsoleView()->print(qsl("a qzxpterodactyl circles overhead\n"));
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, typed);
        press(pCommandLine, Qt::Key_Tab);

        QCOMPARE(pCommandLine->toPlainText(), typed);
    }

    // Typing a space accepts the completion. A Tab straight after it must not
    // carry on cycling through the matches and swap the accepted word for the
    // other one - which is what it would do if the space left the cycle where
    // it was, since a space is the one key that goes past the typing tracker.
    // Which of the two matches comes first is not part of the promise, so the
    // test takes whichever Tab offered.
    void test_aSpaceAcceptsTheCompletionSoTabNoLongerCyclesIt()
    {
        mpHost->mainConsoleView()->print(qsl("qzxobstreperous qzxobfuscatory\n"));
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("qzxob"));
        press(pCommandLine, Qt::Key_Tab);
        const QString first = pCommandLine->toPlainText();
        QVERIFY2(first == qsl("qzxobstreperous") || first == qsl("qzxobfuscatory"), qPrintable(qsl("Tab completed to '%1' rather than to either of the words in the buffer").arg(first)));

        press(pCommandLine, Qt::Key_Space);
        press(pCommandLine, Qt::Key_Tab);

        QCOMPARE(pCommandLine->toPlainText(), first + QChar::Space);
    }

    // Once a completion has been accepted, a fresh part-word typed after it
    // starts a new completion from the first match rather than carrying on
    // from wherever the last one was.
    void test_aNewPartWordStartsTheCompletionOver()
    {
        mpHost->mainConsoleView()->print(qsl("qzxobstreperous qzxobfuscatory\n"));
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("qzxob"));
        press(pCommandLine, Qt::Key_Tab);
        const QString first = pCommandLine->toPlainText();
        QVERIFY2(first == qsl("qzxobstreperous") || first == qsl("qzxobfuscatory"), qPrintable(qsl("Tab completed to '%1' rather than to either of the words in the buffer").arg(first)));

        setText(pCommandLine, QString());
        type(pCommandLine, qsl("say "));
        type(pCommandLine, qsl("qzxob"));
        press(pCommandLine, Qt::Key_Tab);

        QCOMPARE(pCommandLine->toPlainText(), qsl("say %1").arg(first));
    }

    // addSuggestion puts a word into the completion pool that the game never
    // said, and clearSuggestions takes the whole pool away again.
    void test_tabCompletesRegisteredSuggestionsUntilTheyAreCleared()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        pCommandLine->addSuggestion(qsl("qzxsuggested"));

        type(pCommandLine, qsl("qzxsug"));
        press(pCommandLine, Qt::Key_Tab);
        QCOMPARE(pCommandLine->toPlainText(), qsl("qzxsuggested"));

        TCommandLine* pAfterClearing = freshCommandLine();
        QVERIFY(pAfterClearing);
        pAfterClearing->addSuggestion(qsl("qzxsuggested"));
        pAfterClearing->clearSuggestions();
        type(pAfterClearing, qsl("qzxsug"));
        press(pAfterClearing, Qt::Key_Tab);
        QCOMPARE(pAfterClearing->toPlainText(), qsl("qzxsug"));
    }

    // A blacklisted word is dropped from the pool even though it is right there
    // in the game's output, and taking it off the blacklist puts it back.
    void test_blacklistedWordsAreNeverOffered()
    {
        mpHost->mainConsoleView()->print(qsl("qzxkeepme qzxdropme\n"));
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        pCommandLine->addBlacklist(qsl("qzxdropme"));

        // A prefix both words in the buffer match, so cycling has somewhere to
        // go and skipping the blacklisted one is a choice rather than a refusal
        type(pCommandLine, qsl("qzx"));
        for (int press_ = 0; press_ < 4; ++press_) {
            press(pCommandLine, Qt::Key_Tab);
            QVERIFY2(pCommandLine->toPlainText() != qsl("qzxdropme"), "Tab offered a blacklisted word");
        }

        pCommandLine->clear();
        type(pCommandLine, qsl("qzxdrop"));
        press(pCommandLine, Qt::Key_Tab);
        QCOMPARE(pCommandLine->toPlainText(), qsl("qzxdrop"));

        // The same command line, because the blacklist is a member of it: a
        // fresh one starts with an empty blacklist and would complete whether
        // or not removeBlacklist() did anything.
        pCommandLine->removeBlacklist(qsl("qzxdropme"));
        pCommandLine->clear();
        type(pCommandLine, qsl("qzxdrop"));
        press(pCommandLine, Qt::Key_Tab);
        QCOMPARE(pCommandLine->toPlainText(), qsl("qzxdropme"));
    }

    // The whole cycle, in order: each word once, the most recent first and the
    // registered suggestions ahead of the buffer. Case tells words apart, but the
    // blacklist ignores it, and a match has to start at the beginning of a word.
    void test_tabCyclesEachMatchOnceMostRecentFirst()
    {
        mpHost->mainConsoleView()->print(qsl("qzyalpha qzybravo qzyalpha\n"));
        mpHost->mainConsoleView()->print(qsl("QZYALPHA x-qzycharlie zqzydelta qzyecho_x qzyecho, qzyalpha.\n"));
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        pCommandLine->addSuggestion(qsl("qzysuggested"));
        pCommandLine->addBlacklist(qsl("QZYBRAVO"));

        type(pCommandLine, qsl("say qzy"));
        QStringList offered;
        for (int press_ = 0; press_ < 7; ++press_) {
            press(pCommandLine, Qt::Key_Tab);
            offered << pCommandLine->toPlainText();
        }

        const QStringList expected{qsl("say qzysuggested"), qsl("say qzyalpha"), qsl("say qzyecho"), qsl("say qzyecho_x"), qsl("say qzycharlie"), qsl("say QZYALPHA"), qsl("say QZYALPHA")};
        QCOMPARE(offered, expected);
    }

    // The completion pool and the blacklist cannot be read back from Lua, so
    // only a Tab shows that the Lua functions filling them reached the command
    // line they named.
    void test_luaSuggestionsAndBlacklistReachTheNamedCommandLine()
    {
        mpHost->mainConsoleView()->print(qsl("qzxluadropme\n"));
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        const auto completes = [pCommandLine](const QString& typed) {
            pCommandLine->clear();
            type(pCommandLine, typed);
            press(pCommandLine, Qt::Key_Tab);
            return pCommandLine->toPlainText();
        };

        QVERIFY(runLua(qsl("addCmdLineSuggestion('%1', 'qzxluasuggested')").arg(mLineName)));
        QCOMPARE(completes(qsl("qzxluasug")), qsl("qzxluasuggested"));
        QVERIFY(runLua(qsl("removeCmdLineSuggestion('%1', 'qzxluasuggested')").arg(mLineName)));
        QCOMPARE(completes(qsl("qzxluasug")), qsl("qzxluasug"));
        QVERIFY(runLua(qsl("addCmdLineSuggestion('%1', 'qzxluasuggested')").arg(mLineName)));
        QVERIFY(runLua(qsl("clearCmdLineSuggestions('%1')").arg(mLineName)));
        QCOMPARE(completes(qsl("qzxluasug")), qsl("qzxluasug"));

        QCOMPARE(completes(qsl("qzxluadrop")), qsl("qzxluadropme"));
        QVERIFY(runLua(qsl("addCmdLineBlacklist('%1', 'qzxluadropme')").arg(mLineName)));
        QCOMPARE(completes(qsl("qzxluadrop")), qsl("qzxluadrop"));
        QVERIFY(runLua(qsl("removeCmdLineBlacklist('%1', 'qzxluadropme')").arg(mLineName)));
        QCOMPARE(completes(qsl("qzxluadrop")), qsl("qzxluadropme"));
        QVERIFY(runLua(qsl("addCmdLineBlacklist('%1', 'qzxluadropme')").arg(mLineName)));
        QVERIFY(runLua(qsl("clearCmdLineBlacklist('%1')").arg(mLineName)));
        QCOMPARE(completes(qsl("qzxluadrop")), qsl("qzxluadropme"));

        QVERIFY(runLua(qsl("addCommandLineMenuEvent('%1', 'qzxMenuLabel', 'qzxMenuEvent')").arg(mLineName)));
        QCOMPARE(pCommandLine->contextMenuItems.value(qsl("qzxMenuLabel")), qsl("qzxMenuEvent"));
    }

    // Text put into a command line from Lua is left the way typing would leave
    // it, so the next key typed carries on from the end; selecting it from Lua
    // is what Escape does.
    void test_luaTextLeavesTheCaretAtTheEndOfTheNamedCommandLine()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("typed"));
        pCommandLine->selectAll();
        QVERIFY(runLua(qsl("printCmdLine('%1', 'printed')").arg(mLineName)));
        QVERIFY(selection(pCommandLine).isEmpty());
        type(pCommandLine, qsl("X"));
        QCOMPARE(pCommandLine->toPlainText(), qsl("printedX"));

        pCommandLine->selectAll();
        QVERIFY(runLua(qsl("appendCmdLine('%1', ' appended')").arg(mLineName)));
        QVERIFY(selection(pCommandLine).isEmpty());
        type(pCommandLine, qsl("Y"));
        QCOMPARE(pCommandLine->toPlainText(), qsl("printedX appendedY"));

        QVERIFY(runLua(qsl("selectCmdLineText('%1')").arg(mLineName)));
        QCOMPARE(selection(pCommandLine), qsl("printedX appendedY"));

        QVERIFY(runLua(qsl("printCmdLine('%1', 'row one\\nrow two')").arg(mLineName)));
        type(pCommandLine, qsl("X"));
        QCOMPARE(pCommandLine->toPlainText(), qsl("row one\nrow twoX"));

        QVERIFY(runLua(qsl("appendCmdLine('%1', '\\nrow three')").arg(mLineName)));
        type(pCommandLine, qsl("Y"));
        QCOMPARE(pCommandLine->toPlainText(), qsl("row one\nrow twoX\nrow threeY"));

        // A row that only wraps on screen ends its first row the same way
        const QString wrapping = qsl("word ").repeated(200).trimmed();
        QVERIFY(runLua(qsl("printCmdLine('%1', '%2')").arg(mLineName, wrapping)));
        QVERIFY2(pCommandLine->document()->firstBlock().layout()->lineCount() > 1, "the long text did not wrap, so this case would prove nothing");
        type(pCommandLine, qsl("Z"));
        QCOMPARE(pCommandLine->toPlainText(), wrapping + qsl("Z"));
    }

    // The main command line grows to show every row of what Lua puts into it,
    // and shrinks again when Lua clears it.
    void test_luaTextResizesTheMainCommandLine()
    {
        QVERIFY(mpHost->mainConsoleView()->mpCommandLine);
        QWidget* pLayer = mpHost->mainConsoleView()->layerCommandLine;
        QVERIFY(pLayer);
        const auto clearMain = qScopeGuard([this]() {
            runLua(qsl("clearCmdLine()"));
        });

        QVERIFY(runLua(qsl("printCmdLine('one row')")));
        qApp->processEvents();
        const int oneRow = pLayer->maximumHeight();

        QVERIFY(runLua(qsl("printCmdLine('row one\\nrow two')")));
        qApp->processEvents();
        const int twoRows = pLayer->maximumHeight();
        QVERIFY2(twoRows > oneRow, qPrintable(qsl("two printed rows left the command line %1 high, one row %2").arg(twoRows).arg(oneRow)));

        QVERIFY(runLua(qsl("appendCmdLine('\\nrow three')")));
        qApp->processEvents();
        const int threeRows = pLayer->maximumHeight();
        QVERIFY2(threeRows > twoRows, qPrintable(qsl("a third appended row left the command line %1 high, two rows %2").arg(threeRows).arg(twoRows)));

        QVERIFY(runLua(qsl("clearCmdLine()")));
        qApp->processEvents();
        QCOMPARE(pLayer->maximumHeight(), oneRow);
    }

    // A completion long enough to wrap needs the line to grow as typing would
    void test_tabCompletionThatWrapsResizesTheMainCommandLine()
    {
        TCommandLine* pMain = mpHost->mainConsoleView()->mpCommandLine;
        QVERIFY(pMain);
        QWidget* pLayer = mpHost->mainConsoleView()->layerCommandLine;
        QVERIFY(pLayer);
        const auto cleanUp = qScopeGuard([this]() {
            runLua(qsl("clearCmdLineSuggestions('main')"));
            runLua(qsl("clearCmdLine()"));
        });
        QVERIFY(runLua(qsl("clearCmdLine()")));
        qApp->processEvents();
        const int oneRow = pLayer->maximumHeight();
        QVERIFY(runLua(qsl("addCmdLineSuggestion('main', 'qzxwrap' .. string.rep('a', 600))")));

        pMain->setFocus();
        type(pMain, qsl("qzxwr"));
        press(pMain, Qt::Key_Tab);
        qApp->processEvents();

        QVERIFY(pMain->toPlainText().size() > 600);
        const int completedHeight = pLayer->maximumHeight();
        QVERIFY2(completedHeight > oneRow, qPrintable(qsl("a wrapped completion left the command line %1 high, one row %2").arg(completedHeight).arg(oneRow)));
    }

    // Chinese, Japanese or Korean text from an input method arrives as one
    // InputMethod event, never as a KeyPress
    void test_inputMethodTextResizesTheMainCommandLine()
    {
        TCommandLine* pMain = mpHost->mainConsoleView()->mpCommandLine;
        QVERIFY(pMain);
        QWidget* pLayer = mpHost->mainConsoleView()->layerCommandLine;
        QVERIFY(pLayer);
        const auto clearMain = qScopeGuard([this]() {
            runLua(qsl("clearCmdLine()"));
        });
        QVERIFY(runLua(qsl("clearCmdLine()")));
        qApp->processEvents();
        const int oneRow = pLayer->maximumHeight();

        QInputMethodEvent commit;
        commit.setCommitString(QString(600, QChar(0x4E2D)));
        QApplication::sendEvent(pMain, &commit);
        qApp->processEvents();

        QCOMPARE(pMain->toPlainText().size(), 600);
        QVERIFY2(pLayer->maximumHeight() > oneRow, qPrintable(qsl("600 committed characters left the command line %1 high, one row %2").arg(pLayer->maximumHeight()).arg(oneRow)));
    }

    // Text an input method adds to a recalled command is the player's own, so
    // Down banks it as it would typed text, rather than walking the history over it
    void test_downBanksInputMethodTextAddedToARecalledCommand()
    {
        mpHost->mAutoClearCommandLineAfterSend = true;
        mpHost->mHighlightHistory = false;
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("say"));
        press(pCommandLine, Qt::Key_Return);
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("say"));

        QInputMethodEvent commit;
        commit.setCommitString(qsl(" \u4F60\u597D"));
        QApplication::sendEvent(pCommandLine, &commit);
        QCOMPARE(pCommandLine->toPlainText(), qsl("say \u4F60\u597D"));

        press(pCommandLine, Qt::Key_Down);
        QVERIFY(pCommandLine->toPlainText().isEmpty());

        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("say \u4F60\u597D"));
    }

    // A composition the player cancels leaves the line as it was, so Down still
    // walks on from the recalled command rather than banking it
    void test_aCancelledCompositionKeepsTheHistoryPosition()
    {
        mpHost->mAutoClearCommandLineAfterSend = true;
        mpHost->mHighlightHistory = false;
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("one"));
        press(pCommandLine, Qt::Key_Return);
        type(pCommandLine, qsl("two"));
        press(pCommandLine, Qt::Key_Return);
        press(pCommandLine, Qt::Key_Up);
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("one"));

        QInputMethodEvent composing(qsl("ni"), {});
        QApplication::sendEvent(pCommandLine, &composing);
        QInputMethodEvent cancel;
        QApplication::sendEvent(pCommandLine, &cancel);
        QCOMPARE(pCommandLine->toPlainText(), qsl("one"));

        press(pCommandLine, Qt::Key_Down);
        QCOMPARE(pCommandLine->toPlainText(), qsl("two"));
    }

    // With the recalled command selected, as history highlighting leaves it, the
    // first composed letter deletes it, so even a cancelled composition is an edit
    // and Up starts over from the most recent command
    void test_aCompositionOverARecalledCommandRestartsTheHistoryWalk()
    {
        mpHost->mAutoClearCommandLineAfterSend = true;
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("one"));
        press(pCommandLine, Qt::Key_Return);
        type(pCommandLine, qsl("two"));
        press(pCommandLine, Qt::Key_Return);
        press(pCommandLine, Qt::Key_Up);
        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(selection(pCommandLine), qsl("one"));

        QInputMethodEvent composing(qsl("ni"), {});
        QApplication::sendEvent(pCommandLine, &composing);
        QInputMethodEvent cancel;
        QApplication::sendEvent(pCommandLine, &cancel);
        QVERIFY(pCommandLine->toPlainText().isEmpty());

        press(pCommandLine, Qt::Key_Up);
        QCOMPARE(pCommandLine->toPlainText(), qsl("two"));
    }

    // A long phrase is often composed in full before it is converted, so the
    // line grows while it is still being composed
    void test_aLongCompositionResizesTheMainCommandLine()
    {
        TCommandLine* pMain = mpHost->mainConsoleView()->mpCommandLine;
        QVERIFY(pMain);
        QWidget* pLayer = mpHost->mainConsoleView()->layerCommandLine;
        QVERIFY(pLayer);
        const auto clearMain = qScopeGuard([this, pMain]() {
            QInputMethodEvent cancel;
            QApplication::sendEvent(pMain, &cancel);
            runLua(qsl("clearCmdLine()"));
        });
        QVERIFY(runLua(qsl("clearCmdLine()")));
        qApp->processEvents();
        const int oneRow = pLayer->maximumHeight();

        QInputMethodEvent composing(QString(600, QChar(u'n')), {});
        QApplication::sendEvent(pMain, &composing);
        qApp->processEvents();

        QVERIFY(pMain->toPlainText().isEmpty());
        QVERIFY2(pLayer->maximumHeight() > oneRow, qPrintable(qsl("600 composed characters left the command line %1 high, one row %2").arg(pLayer->maximumHeight()).arg(oneRow)));
    }

    // The context menu's Paste, a middle-click and a drop bypass the key handler,
    // so the line has to grow for a pasted block of rows by itself
    void test_pastingSeveralRowsResizesTheMainCommandLine()
    {
        TCommandLine* pMain = mpHost->mainConsoleView()->mpCommandLine;
        QVERIFY(pMain);
        QWidget* pLayer = mpHost->mainConsoleView()->layerCommandLine;
        QVERIFY(pLayer);
        const auto clearMain = qScopeGuard([this]() {
            runLua(qsl("clearCmdLine()"));
        });
        QVERIFY(runLua(qsl("clearCmdLine()")));
        qApp->processEvents();
        const int oneRow = pLayer->maximumHeight();

        QGuiApplication::clipboard()->setText(qsl("row one\nrow two\nrow three"));
        pMain->paste();
        qApp->processEvents();

        QCOMPARE(pMain->document()->blockCount(), 3);
        QVERIFY2(pLayer->maximumHeight() > oneRow, qPrintable(qsl("three pasted rows left the command line %1 high, one row %2").arg(pLayer->maximumHeight()).arg(oneRow)));
    }

    // Escape leaves completion mode, and selects the line so the next thing
    // typed replaces it.
    void test_escapeSelectsTheWholeLine()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("abandon this"));
        QVERIFY(selection(pCommandLine).isEmpty());

        press(pCommandLine, Qt::Key_Escape);

        QCOMPARE(selection(pCommandLine), qsl("abandon this"));
    }

    // Backspace and Delete are intercepted rather than left to QPlainTextEdit,
    // so that the completion state shrinks along with the text - but the text
    // still has to shrink.
    void test_backspaceAndDeleteStillEditTheLine()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        type(pCommandLine, qsl("abc"));
        press(pCommandLine, Qt::Key_Backspace);
        QCOMPARE(pCommandLine->toPlainText(), qsl("ab"));

        pCommandLine->moveCursor(QTextCursor::Start);
        press(pCommandLine, Qt::Key_Delete);
        QCOMPARE(pCommandLine->toPlainText(), qsl("b"));
    }

    // A key the switch names but no binding matches has to fall through to
    // QPlainTextEdit rather than be swallowed as handled, or the editing shortcuts
    // the editor brings with it - Ctrl+Delete among them - stop working (#2755)
    void test_ctrlDeleteStillDeletesTheWordAhead()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        // which modifier deletes a word is the platform's to say, and macOS has no
        // binding for it at all, so ask rather than assume
        const QList<QKeySequence> deleteWordBindings = QKeySequence::keyBindings(QKeySequence::DeleteEndOfWord);
        if (deleteWordBindings.isEmpty()) {
            QSKIP("this platform binds no key to delete-end-of-word, so there is nothing to fall through to");
        }
        const QKeyCombination deleteWord = deleteWordBindings.first()[0];

        type(pCommandLine, qsl("keep this"));
        pCommandLine->moveCursor(QTextCursor::Start);

        press(pCommandLine, static_cast<Qt::Key>(deleteWord.key()), deleteWord.keyboardModifiers());

        QCOMPARE(pCommandLine->toPlainText(), qsl("this"));
    }

    void test_ctrlUpAndDownMoveTheCaretRatherThanTheHistory_data() { test_upAndDownWalkTheCommandHistory_data(); }

    // Ctrl (Command on macOS) and Up/Down move the caret inside a multi-line command instead
    // of walking the history away from under it.
    void test_ctrlUpAndDownMoveTheCaretRatherThanTheHistory()
    {
        QFETCH(Qt::KeyboardModifiers, modifiers);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        sendCommand(pCommandLine, qsl("first"));
        setText(pCommandLine, qsl("one\ntwo\nthree"));
        QCOMPARE(pCommandLine->textCursor().blockNumber(), 2);

        sendArrow(pCommandLine, Qt::Key_Up, modifiers | Qt::ControlModifier);

        QCOMPARE(pCommandLine->textCursor().blockNumber(), 1);
        QCOMPARE(pCommandLine->toPlainText(), qsl("one\ntwo\nthree"));

        sendArrow(pCommandLine, Qt::Key_Down, modifiers | Qt::ControlModifier);
        QCOMPARE(pCommandLine->textCursor().blockNumber(), 2);
    }

    // Ctrl+C copies what is selected in the game window rather than what is on
    // the line, and the split-screen scrollback pane is as much the game window
    // as the pane above it - selecting there and pressing Ctrl+C used to copy
    // the command line instead (#8551)
    void test_copyTakesTheScrollbackPanesSelectionOverTheLine()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        TMainConsole* pConsole = mpHost->mainConsoleView();
        const QString sentinel = qsl("qzxscrollbackline");
        for (int line = 0; line < 60; ++line) {
            pConsole->print(qsl("%1 %2\n").arg(sentinel, QString::number(line)));
        }

        QClipboard* pClipboard = QApplication::clipboard();
        QVERIFY(pClipboard);
        pClipboard->setText(qsl("nothing has been copied yet"));
        // Selecting in the command line drops the console's selection, so the
        // contest has to be set up in this order to exist at all.
        type(pCommandLine, qsl("a command in the way"));
        pCommandLine->selectAll();

        // Scrolling back is what opens the lower pane; without it there is no
        // second pane to select in. A selection in a pane of no height cannot be
        // worked out, and the panes are only laid out once the window they are in
        // is up, so it has to be shown and sized first.
        const QSize windowSize = mudlet::self()->size();
        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        const auto restoreTheWindow = qScopeGuard([pConsole, windowSize]() {
            pConsole->scrollDown(100);
            // scrolling back down hides the lower pane but leaves it selected, for
            // the next test that presses Ctrl+C to copy; blanking mSelectedRegion
            // is not enough, the buffer cells stay flagged until unHighlight()
            pConsole->clearSelection();
            mudlet::self()->hide();
            mudlet::self()->resize(windowSize);
        });
        QVERIFY2(QTest::qWaitForWindowExposed(mudlet::self()), "the main window never came up");
        pConsole->scrollUp(30);
        // the upper pane's half of the scroll runs on a 0ms timer, and the lower
        // pane only gets a height once the layout has run, so neither is true yet
        QTRY_VERIFY2(!pConsole->mUpperPane->mIsTailMode, "the console never actually scrolled back");
        QTRY_VERIFY2(pConsole->mLowerPane->isVisible() && pConsole->mLowerPane->height() > 0, "scrolling back did not open the split-screen scrollback");

        pConsole->mLowerPane->slot_selectAll();
        // the upper pane is asked first, so it has to be out of the running for
        // this to be about the lower one at all
        QVERIFY2(pConsole->mUpperPane->mSelectedRegion.isEmpty(), "the upper pane holds a selection, so a copy from it would prove nothing about the lower one");
        QVERIFY2(!pConsole->mLowerPane->mSelectedRegion.isEmpty(), "select-all put no selection on the scrollback pane");
        QVERIFY2(pCommandLine->textCursor().hasSelection(), "the command line lost the selection it is meant to lose the contest with");

        press(pCommandLine, Qt::Key_C, Qt::ControlModifier);

        QVERIFY2(pClipboard->text().contains(sentinel), qPrintable(qsl("Ctrl+C copied '%1' rather than the scrollback pane's selection").arg(pClipboard->text().left(60))));
    }

    // A real keyboard sends Ctrl on its own ahead of the C, and the line spell checks
    // that press - with no word at the caret after "('')"
    void test_pressingCtrlKeepsTheGameWindowsSelectionForCopy()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        TMainConsole* pConsole = mpHost->mainConsoleView();
        QVERIFY(pConsole);
        const bool spellCheckWas = mpHost->getEnableSpellCheck();
        mpHost->setEnableSpellCheck(true);
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, pConsole, windowSize, spellCheckWas]() {
            pConsole->clearSelection();
            mudlet::self()->hide();
            mudlet::self()->resize(windowSize);
            mpHost->setEnableSpellCheck(spellCheckWas);
        });

        const QString sentinel = qsl("qzxupperpaneline");
        pConsole->print(qsl("%1\n").arg(sentinel));

        QClipboard* pClipboard = QApplication::clipboard();
        QVERIFY(pClipboard);
        pClipboard->setText(qsl("nothing has been copied yet"));
        type(pCommandLine, qsl("lua echo('')"));
        pCommandLine->selectAll();

        // A selection in a pane of no height cannot be worked out
        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        QVERIFY2(QTest::qWaitForWindowExposed(mudlet::self()), "the main window never came up");
        QTRY_VERIFY2(pConsole->mUpperPane->height() > 0, "the game window was never laid out");

        pConsole->mUpperPane->slot_selectAll();
        QVERIFY2(!pConsole->mUpperPane->mSelectedRegion.isEmpty(), "select-all put no selection on the game window");
        QVERIFY2(pCommandLine->textCursor().hasSelection(), "the command line lost the selection it is meant to lose the contest with");

        QTest::keyPress(pCommandLine, Qt::Key_Control, Qt::ControlModifier);
        const bool keptAfterCtrl = !pConsole->mUpperPane->mSelectedRegion.isEmpty();
        press(pCommandLine, Qt::Key_C, Qt::ControlModifier);
        QTest::keyRelease(pCommandLine, Qt::Key_Control);

        QVERIFY2(keptAfterCtrl, "pressing Ctrl on its own cleared the game window's selection");
        QVERIFY2(pClipboard->text().contains(sentinel), qPrintable(qsl("Ctrl+C copied '%1' rather than the game window's selection").arg(pClipboard->text().left(60))));
    }

    // A miniconsole hands its focus to the main command line, so Ctrl+C after
    // selecting in one lands there; it must copy that selection, not an older
    // one still highlighted in the game window
    void test_copyTakesTheLatestSelectionFromAMiniconsole()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        TMainConsole* pConsole = mpHost->mainConsoleView();
        QVERIFY(pConsole);
        const QString mainSentinel = qsl("qzxgamewindowline");
        pConsole->print(qsl("%1\n").arg(mainSentinel));
        const QString miniSentinel = qsl("qzxminiconsoleline");
        QVERIFY(runLua(qsl("createMiniConsole('copyFromMini', 0, 0, 400, 200)\necho('copyFromMini', '%1\\n')").arg(miniSentinel)));
        TConsole* pMini = pConsole->subConsoleWidget(qsl("copyFromMini"));
        QVERIFY(pMini);

        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, pConsole, pMini, windowSize]() {
            pConsole->clearSelection();
            pMini->clearSelection();
            runLua(qsl("hideWindow('copyFromMini')"));
            mudlet::self()->hide();
            mudlet::self()->resize(windowSize);
        });

        QClipboard* pClipboard = QApplication::clipboard();
        QVERIFY(pClipboard);
        pClipboard->setText(qsl("nothing has been copied yet"));

        // A selection in a pane of no height cannot be worked out
        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        QVERIFY2(QTest::qWaitForWindowExposed(mudlet::self()), "the main window never came up");
        QTRY_VERIFY2(pConsole->mUpperPane->height() > 0 && pMini->mUpperPane->height() > 0, "the windows were never laid out");

        pConsole->mUpperPane->slot_selectAll();
        pMini->mUpperPane->slot_selectAll();
        QVERIFY2(!pConsole->mUpperPane->mSelectedRegion.isEmpty(), "select-all put no selection on the game window");
        QVERIFY2(!pMini->mUpperPane->mSelectedRegion.isEmpty(), "select-all put no selection on the miniconsole");

        press(pCommandLine, Qt::Key_C, Qt::ControlModifier);

        QVERIFY2(pClipboard->text().contains(miniSentinel), qPrintable(qsl("Ctrl+C copied '%1' rather than the miniconsole's selection").arg(pClipboard->text().left(60))));

        // Selecting in the game window again makes it the latest
        pConsole->mUpperPane->slot_selectAll();
        press(pCommandLine, Qt::Key_C, Qt::ControlModifier);

        QVERIFY2(pClipboard->text().contains(mainSentinel), qPrintable(qsl("Ctrl+C copied '%1' rather than the game window's selection").arg(pClipboard->text().left(60))));

        // A hidden miniconsole keeps its selection, but the player can no longer see it
        pMini->mUpperPane->slot_selectAll();
        QVERIFY(runLua(qsl("hideWindow('copyFromMini')")));
        press(pCommandLine, Qt::Key_C, Qt::ControlModifier);

        QVERIFY2(pClipboard->text().contains(mainSentinel), qPrintable(qsl("Ctrl+C copied '%1' from a hidden miniconsole rather than the game window's selection").arg(pClipboard->text().left(60))));

        // Selecting on the line after the miniconsole makes the line's text the latest
        QVERIFY(runLua(qsl("showWindow('copyFromMini')")));
        pMini->mUpperPane->slot_selectAll();
        const QString lineText = qsl("qzxcommandlinetext");
        type(pCommandLine, lineText);
        pCommandLine->selectAll();
        QVERIFY2(pMini->mUpperPane->mSelectedRegion.isEmpty(), "selecting on the command line left the miniconsole's selection behind");
        press(pCommandLine, Qt::Key_C, Qt::ControlModifier);

        QCOMPARE(pClipboard->text(), lineText);
    }

    // A double-click on a separator leaves a region that copies nothing, which
    // must not stop the game window's selection from being copied
    void test_copySkipsAMiniconsoleSeparatorDoubleClick()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        TMainConsole* pConsole = mpHost->mainConsoleView();
        QVERIFY(pConsole);
        const QString mainSentinel = qsl("qzxgamewindowseparator");
        pConsole->print(qsl("%1\n").arg(mainSentinel));
        QVERIFY(runLua(qsl("createMiniConsole('copySeparator', 0, 0, 400, 200)\necho('copySeparator', 'qzx mini\\n')")));
        TConsole* pMini = pConsole->subConsoleWidget(qsl("copySeparator"));
        QVERIFY(pMini);

        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, pConsole, pMini, windowSize]() {
            pConsole->clearSelection();
            pMini->clearSelection();
            runLua(qsl("hideWindow('copySeparator')"));
            mudlet::self()->hide();
            mudlet::self()->resize(windowSize);
        });

        QClipboard* pClipboard = QApplication::clipboard();
        QVERIFY(pClipboard);
        pClipboard->setText(qsl("nothing has been copied yet"));

        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        QVERIFY2(QTest::qWaitForWindowExposed(mudlet::self()), "the main window never came up");
        TTextEdit* pPane = pMini->mUpperPane;
        QTRY_VERIFY2(pConsole->mUpperPane->height() > 0 && pPane->height() > 0, "the windows were never laid out");

        pConsole->mUpperPane->slot_selectAll();
        const int line = pPane->mpBuffer->lineBuffer.indexOf(qsl("qzx mini"));
        QVERIFY2(line >= 0, "the miniconsole never got its line");
        const QPointF space((3 + 0.5) * pPane->mFontWidth, (line - pPane->imageTopLine() + 0.5) * pPane->mFontHeight);
        for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            const bool down = type == QEvent::MouseButtonPress;
            QMouseEvent event(type, space, pPane->mapToGlobal(space.toPoint()), Qt::LeftButton, down ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(pPane, &event);
        }
        QVERIFY2(!pPane->mSelectedRegion.isEmpty(), "the double-click never registered, so this proves nothing");
        QVERIFY2(pConsole->mpLastSelectedPane == pPane, "the double-click did not make the miniconsole the latest selection");
        QVERIFY2(!pPane->hasSelectedText(), "the double-click on the space selected something, so this proves nothing");

        press(pCommandLine, Qt::Key_C, Qt::ControlModifier);

        QVERIFY2(pClipboard->text().contains(mainSentinel), qPrintable(qsl("Ctrl+C copied '%1' rather than the game window's selection").arg(pClipboard->text().left(60))));
    }

    // Switching spell checking off strips the marks from every command line,
    // which must not count as the player selecting text in one of them
    void test_switchingSpellCheckOffKeepsTheGameWindowsSelection()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        TMainConsole* pConsole = mpHost->mainConsoleView();
        QVERIFY(pConsole);
        const bool spellCheckWas = mpHost->getEnableSpellCheck();
        mpHost->setEnableSpellCheck(true);
        const QSize windowSize = mudlet::self()->size();
        const auto restore = qScopeGuard([this, pConsole, windowSize, spellCheckWas]() {
            pConsole->clearSelection();
            mudlet::self()->hide();
            mudlet::self()->resize(windowSize);
            mpHost->setEnableSpellCheck(spellCheckWas);
        });

        pConsole->print(qsl("qzxupperpaneline\n"));
        type(pCommandLine, qsl("some typed words"));
        QVERIFY(!pCommandLine->textCursor().hasSelection());

        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        QVERIFY2(QTest::qWaitForWindowExposed(mudlet::self()), "the main window never came up");
        QTRY_VERIFY2(pConsole->mUpperPane->height() > 0, "the game window was never laid out");

        pConsole->mUpperPane->slot_selectAll();
        QVERIFY2(!pConsole->mUpperPane->mSelectedRegion.isEmpty(), "select-all put no selection on the game window");

        mpHost->setEnableSpellCheck(false);

        QVERIFY2(!pConsole->mUpperPane->mSelectedRegion.isEmpty(), "switching spell checking off cleared the game window's selection");
    }

    // #10764: a key put in a group made by permGroup(name, "key") reported
    // itself active and still never fired, because the group above it was
    // created switched off and KeyUnit never descends into an inactive folder.
    // Only a real key press shows that, which is why this lives here and not in
    // KeyBinds_spec.lua - Lua can read a key's state but cannot press one.
    //
    // permGroup() itself is mudlet-lua, which a functional test profile does not
    // load, so the group is made the way permGroup(name, "key") makes it: the
    // keycode of -1 that permKey() passes on for a folder. Other_spec.lua pins
    // that permGroup still dispatches to permKey(name, parent, -1, "").
    void test_aKeyInAFreshPermGroupFires()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("keyGroupFired = ''")));
        QString group = qsl("keyGroupSpecGroup");
        QString key = qsl("keyGroupSpecKey");
        QString noParent;
        QString noScript;
        QString keyScript = qsl("keyGroupFired = 'yes'");
        int folderKeycode = -1;
        int noModifier = Qt::NoModifier;
        int letterJ = Qt::Key_J;

        auto [groupId, groupMessage] = mpHost->mLuaInterpreter.startPermKey(group, noParent, folderKeycode, noModifier, noScript);
        QVERIFY2(groupId > 0, qPrintable(groupMessage));
        auto [keyId, keyMessage] = mpHost->mLuaInterpreter.startPermKey(key, group, letterJ, noModifier, keyScript);
        QVERIFY2(keyId > 0, qPrintable(keyMessage));
        switchOffAfterwards({key, group});

        press(pCommandLine, Qt::Key_J);

        QCOMPARE(luaGlobal("keyGroupFired"), qsl("yes"));
        // and the press belongs to the binding now: TCommandLine::event() takes
        // a match as handled, so the character it was typed with never reaches
        // the document - a binding on a plain letter costs the user that letter
        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    // The control for the test above: a key that fired whatever state the group
    // above it was in would pass that one just as well.
    void test_aKeyInASwitchedOffPermGroupDoesNotFire()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);

        QVERIFY(runLua(qsl("keyGroupFired = ''")));
        QString group = qsl("keyGroupSpecOffGroup");
        QString key = qsl("keyGroupSpecOffKey");
        QString noParent;
        QString noScript;
        QString keyScript = qsl("keyGroupFired = 'yes'");
        int folderKeycode = -1;
        int noModifier = Qt::NoModifier;
        int letterK = Qt::Key_K;

        auto [groupId, groupMessage] = mpHost->mLuaInterpreter.startPermKey(group, noParent, folderKeycode, noModifier, noScript);
        QVERIFY2(groupId > 0, qPrintable(groupMessage));
        auto [keyId, keyMessage] = mpHost->mLuaInterpreter.startPermKey(key, group, letterK, noModifier, keyScript);
        QVERIFY2(keyId > 0, qPrintable(keyMessage));
        switchOffAfterwards({key, group});
        QVERIFY(mpHost->getKeyUnit()->disableKey(group));

        press(pCommandLine, Qt::Key_K);

        QCOMPARE(luaGlobal("keyGroupFired"), QString());
        // nothing claimed the press, so it is the command line's again
        QCOMPARE(pCommandLine->toPlainText(), qsl("k"));
    }

    // Ctrl+F opens the console's search bar, but a player who had already bound
    // it themselves keeps their binding - it is asked first (#6694)
    void test_aCtrlFBindingRunsInsteadOfOpeningTheSearchBar()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("ctrlFKeyFired = ''")));
        QString key = qsl("ctrlFSpecKey");
        QString noParent;
        QString keyScript = qsl("ctrlFKeyFired = 'yes'");
        int letterF = Qt::Key_F;
        int controlModifier = Qt::ControlModifier;

        auto [keyId, keyMessage] = mpHost->mLuaInterpreter.startPermKey(key, noParent, letterF, controlModifier, keyScript);
        QVERIFY2(keyId > 0, qPrintable(keyMessage));
        switchOffAfterwards({key});

        // opening the search bar selects whatever is in it, so a search bar that
        // was left deselected and comes back selected is one that opened
        QLineEdit* pSearchBox = mpHost->mainConsoleView()->mpBufferSearchBox;
        QVERIFY(pSearchBox);
        pSearchBox->setText(qsl("a search that was already there"));
        pSearchBox->deselect();

        press(pCommandLine, Qt::Key_F, Qt::ControlModifier);

        QCOMPARE(luaGlobal("ctrlFKeyFired"), qsl("yes"));
        QVERIFY2(!pSearchBox->hasSelectedText(), "the search bar opened as well as the binding running");
    }

    // The control for the test above, and what Ctrl+F is for: with no binding
    // of the player's own it opens the search bar, bringing back an input line
    // that had been hidden with Alt+L on the way
    void test_ctrlFOpensTheSearchBarWhenNothingIsBoundToIt()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QLineEdit* pSearchBox = mpHost->mainConsoleView()->mpBufferSearchBox;
        QVERIFY(pSearchBox);
        pSearchBox->setText(qsl("a search that was already there"));
        pSearchBox->deselect();
        mudlet::self()->dactionInputLine->setChecked(true);
        mpHost->setCompactInputLine(true);
        const auto restoreTheInputLine = qScopeGuard([this]() {
            mudlet::self()->dactionInputLine->setChecked(false);
            mpHost->setCompactInputLine(false);
        });

        press(pCommandLine, Qt::Key_F, Qt::ControlModifier);

        QVERIFY2(pSearchBox->hasSelectedText(), "Ctrl+F did not open the search bar");
        QVERIFY2(!mudlet::self()->dactionInputLine->isChecked(), "the input line was left hidden behind the search bar");
        QVERIFY2(!mpHost->getCompactInputLine(), "the profile still has its compact input line");
        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    // Keypad keys are how a lot of players walk, so a binding on one is asked
    // before anything else looks at the press - including the digit it would
    // otherwise type
    void test_aKeypadBindingFiresInsteadOfTypingTheDigit()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("keypadKeyFired = ''")));
        QString key = qsl("keypadEightSpecKey");
        QString noParent;
        QString keyScript = qsl("keypadKeyFired = 'yes'");
        int digitEight = Qt::Key_8;
        int keypadModifier = Qt::KeypadModifier;

        auto [keyId, keyMessage] = mpHost->mLuaInterpreter.startPermKey(key, noParent, digitEight, keypadModifier, keyScript);
        QVERIFY2(keyId > 0, qPrintable(keyMessage));
        switchOffAfterwards({key});

        // the same digit off the top row is not the keypad one
        press(pCommandLine, Qt::Key_8);
        QCOMPARE(luaGlobal("keypadKeyFired"), QString());
        QCOMPARE(pCommandLine->toPlainText(), qsl("8"));

        press(pCommandLine, Qt::Key_8, Qt::KeypadModifier);
        QCOMPARE(luaGlobal("keypadKeyFired"), qsl("yes"));
        QCOMPARE(pCommandLine->toPlainText(), qsl("8"));
    }

    // Every digit has its own case in TCommandLine::event() for the Ctrl+digit
    // tab switching, so each has to hand an unmodified press back for typing
    void test_everyDigitTypesIntoTheLine()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        const QList<Qt::Key> digits{Qt::Key_1, Qt::Key_2, Qt::Key_3, Qt::Key_4, Qt::Key_5, Qt::Key_6, Qt::Key_7, Qt::Key_8, Qt::Key_9, Qt::Key_0};

        for (const Qt::Key digit : digits) {
            press(pCommandLine, digit);
        }

        QCOMPARE(pCommandLine->toPlainText(), qsl("1234567890"));
    }

    // Alt+digit is not the tab switching Ctrl+digit is, so a binding on it is
    // just a binding
    void test_anAltDigitBindingFires()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("altDigitKeyFired = ''")));
        QString key = qsl("altOneSpecKey");
        QString noParent;
        QString keyScript = qsl("altDigitKeyFired = 'yes'");
        int digitOne = Qt::Key_1;
        int altModifier = Qt::AltModifier;

        auto [keyId, keyMessage] = mpHost->mLuaInterpreter.startPermKey(key, noParent, digitOne, altModifier, keyScript);
        QVERIFY2(keyId > 0, qPrintable(keyMessage));
        switchOffAfterwards({key});

        press(pCommandLine, Qt::Key_1, Qt::AltModifier);

        QCOMPARE(luaGlobal("altDigitKeyFired"), qsl("yes"));
        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    // A plain or shifted space resets the completion state and types a space;
    // with any other modifier it is offered to the bindings first
    void test_aCtrlSpaceBindingFiresInsteadOfTypingASpace()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(runLua(qsl("ctrlSpaceKeyFired = ''")));
        QString key = qsl("ctrlSpaceSpecKey");
        QString noParent;
        QString keyScript = qsl("ctrlSpaceKeyFired = 'yes'");
        int space = Qt::Key_Space;
        int controlModifier = Qt::ControlModifier;

        auto [keyId, keyMessage] = mpHost->mLuaInterpreter.startPermKey(key, noParent, space, controlModifier, keyScript);
        QVERIFY2(keyId > 0, qPrintable(keyMessage));
        switchOffAfterwards({key});
        type(pCommandLine, qsl("look"));

        press(pCommandLine, Qt::Key_Space, Qt::ControlModifier);

        QCOMPARE(luaGlobal("ctrlSpaceKeyFired"), qsl("yes"));
        QCOMPARE(pCommandLine->toPlainText(), qsl("look"));
    }

    // Page Up and Page Down page through the scrollback without the player
    // having to leave the command line
    // Qt flags the number pad's Page Up and Page Down, and Fn keys that send them, with Qt::KeypadModifier
    void test_pageUpAndPageDownScrollTheScrollback_data()
    {
        QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
        QTest::newRow("main key block") << Qt::KeyboardModifiers(Qt::NoModifier);
        QTest::newRow("number pad") << Qt::KeyboardModifiers(Qt::KeypadModifier);
    }

    void test_pageUpAndPageDownScrollTheScrollback()
    {
        QFETCH(Qt::KeyboardModifiers, modifiers);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        TMainConsole* pConsole = mpHost->mainConsoleView();
        for (int line = 0; line < 200; ++line) {
            pConsole->print(qsl("paging line %1\n").arg(line));
        }

        // a pane that was never laid out is zero lines high, and paging by
        // zero lines goes nowhere
        const QSize windowSize = mudlet::self()->size();
        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        const auto restoreTheWindow = qScopeGuard([pConsole, windowSize]() {
            pConsole->scrollDown(1000);
            mudlet::self()->hide();
            mudlet::self()->resize(windowSize);
        });
        QVERIFY2(QTest::qWaitForWindowExposed(mudlet::self()), "the main window never came up");
        QTRY_VERIFY2(pConsole->mUpperPane->getScreenHeight() > 0, "the console never got a height to page by");
        QVERIFY2(pConsole->mUpperPane->mIsTailMode, "the console was already scrolled back");

        press(pCommandLine, Qt::Key_PageUp, modifiers);

        // the upper pane's half of the scroll runs on a 0ms timer
        QTRY_VERIFY2(!pConsole->mUpperPane->mIsTailMode, "Page Up did not scroll the console back");
        QTRY_VERIFY2(pConsole->mLowerPane->isVisible(), "Page Up did not open the split-screen scrollback");

        press(pCommandLine, Qt::Key_PageDown, modifiers);

        QTRY_VERIFY2(pConsole->mUpperPane->mIsTailMode, "Page Down did not bring the console back to the newest line");
        QCOMPARE(pCommandLine->toPlainText(), QString());
    }

    // The accessibility preference picks which key turns caret mode on, and
    // it works from the command line - where Tab would otherwise complete
    void test_theChosenCaretKeyTurnsCaretModeOn_data()
    {
        QTest::addColumn<Host::CaretShortcut>("shortcut");
        QTest::addColumn<Qt::Key>("key");
        QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
        QTest::newRow("F6") << Host::CaretShortcut::F6 << Qt::Key_F6 << Qt::KeyboardModifiers();
        QTest::newRow("Tab") << Host::CaretShortcut::Tab << Qt::Key_Tab << Qt::KeyboardModifiers();
        QTest::newRow("Ctrl+Tab") << Host::CaretShortcut::CtrlTab << Qt::Key_Tab << Qt::KeyboardModifiers(controlKey);
    }

    void test_theChosenCaretKeyTurnsCaretModeOn()
    {
        QFETCH(Host::CaretShortcut, shortcut);
        QFETCH(Qt::Key, key);
        QFETCH(Qt::KeyboardModifiers, modifiers);
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        QVERIFY(!mpHost->caretEnabled());

        // with no caret key chosen the press leaves caret mode alone
        press(pCommandLine, key, modifiers);
        QVERIFY2(!mpHost->caretEnabled(), "caret mode came on with no caret key chosen");

        mpHost->mCaretShortcut = shortcut;
        const auto restoreCaretMode = qScopeGuard([this]() {
            mpHost->mCaretShortcut = Host::CaretShortcut::None;
            if (mpHost->caretEnabled()) {
                mpHost->setCaretEnabled(false);
            }
            // the keyboard is released on a 0ms timer
            QTest::qWait(80ms);
        });

        QKeyEvent override(QEvent::ShortcutOverride, key, modifiers);
        QVERIFY2(pCommandLine->claimsShortcutOverride(&override), "the chosen caret key was left to the application's shortcuts");

        press(pCommandLine, key, modifiers);

        QVERIFY2(mpHost->caretEnabled(), "the chosen caret key did not turn caret mode on");
    }

    // Ctrl+Tab is "next profile" by default, so Tab as the caret key must leave it alone
    void test_tabAsTheCaretKeyLeavesCtrlTabToTheApplication()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        mpHost->mCaretShortcut = Host::CaretShortcut::Tab;
        const auto restoreCaretMode = qScopeGuard([this]() {
            mpHost->mCaretShortcut = Host::CaretShortcut::None;
            if (mpHost->caretEnabled()) {
                mpHost->setCaretEnabled(false);
            }
            QTest::qWait(80ms);
        });

        QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_Tab, controlKey);
        QVERIFY2(!pCommandLine->claimsShortcutOverride(&override), "Tab as the caret key claimed Ctrl+Tab from the profile-switching shortcut");

        press(pCommandLine, Qt::Key_Tab, controlKey);

        QVERIFY2(!mpHost->caretEnabled(), "Ctrl+Tab turned caret mode on when Tab is the caret key");
    }

    // macOS sends Ctrl+Tab only as a possible shortcut, with no key press after it, so the claim alone has to toggle
    void test_ctrlTabArrivingOnlyAsAShortcutTurnsCaretModeOn()
    {
#if !defined(Q_OS_MACOS)
        QSKIP("only macOS delivers Ctrl+Tab without a key press");
#else
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        mpHost->mCaretShortcut = Host::CaretShortcut::CtrlTab;
        const auto restoreCaretMode = qScopeGuard([this]() {
            mpHost->mCaretShortcut = Host::CaretShortcut::None;
            if (mpHost->caretEnabled()) {
                mpHost->setCaretEnabled(false);
            }
            QTest::qWait(80ms);
        });

        // As QNSView sends it: the native Tab key code, then nothing if the override is claimed
        QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_Tab, controlKey, 0, 0x30, 0, qsl("\t"));
        override.ignore();
        QApplication::sendEvent(pCommandLine, &override);
        QVERIFY(override.isAccepted());

        QTRY_VERIFY2(mpHost->caretEnabled(), "Ctrl+Tab sent as macOS sends it did not turn caret mode on");
#endif
    }

    // A plain Tab from macOS carries the same native key code, but its press does follow, so it must not be posted another
    void test_plainTabAsTheCaretKeyIsPressedOnceOnMacOS()
    {
#if !defined(Q_OS_MACOS)
        QSKIP("only macOS posts a key press for a claimed Tab");
#else
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        mpHost->mCaretShortcut = Host::CaretShortcut::Tab;
        const auto restoreCaretMode = qScopeGuard([this]() {
            mpHost->mCaretShortcut = Host::CaretShortcut::None;
            if (mpHost->caretEnabled()) {
                mpHost->setCaretEnabled(false);
            }
            QTest::qWait(80ms);
        });
        const quint64 handOffsBefore = mpHost->mKeyboardHandOffs;

        // As QNSView's keyDown sends it: the override, then the press
        QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_Tab, Qt::NoModifier, 0, 0x30, 0, qsl("\t"));
        override.ignore();
        QApplication::sendEvent(pCommandLine, &override);
        QVERIFY(override.isAccepted());
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier, 0, 0x30, 0, qsl("\t"));
        QApplication::sendEvent(pCommandLine, &press);
        QCoreApplication::processEvents();

        QVERIFY(mpHost->caretEnabled());
        QCOMPARE(mpHost->mKeyboardHandOffs, handOffsBefore + 1);
#endif
    }

    // With no connection a typed command is only echoed, which reads as the game ignoring it
    void test_aCommandTypedWhileDisconnectedSaysItWasNotSent()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        const QString notice = qsl("your command wasn't sent");
        auto reconnectAfterwards = qScopeGuard([this]() {
            if (mpHost->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState) {
                QVERIFY(connectAgain());
            }
        });

        sendCommand(pCommandLine, qsl("look"));
        QVERIFY2(waitForServerToReceive("look"), "the control command never reached the game");
        const int noticesBefore = countLines(notice);
        QCOMPARE(noticesBefore, 0);

        QVERIFY(disconnectAndWait());
        QVERIFY2(bufferContains(qsl("Disconnected, as requested")), "the disconnect the player asked for was not reported as such");
        QVERIFY2(bufferContains(qsl("Reconnect")), "the disconnect message did not say how to connect again");

        sendCommand(pCommandLine, qsl("help"));
        QCOMPARE(countLines(notice), 1);
        QVERIFY2(lineContaining(notice).contains(qsl("Reconnect")), qPrintable(lineContaining(notice)));
        sendCommand(pCommandLine, qsl("look"));
        QCOMPARE(countLines(notice), 1);
        // A script's send() gets no notice
        QVERIFY(runLua(qsl("send('score')")));
        QCOMPARE(countLines(notice), 1);

        // Each new attempt to connect earns the player one more notice
        QVERIFY(connectAgain());
        QVERIFY(disconnectAndWait());
        QVERIFY(runLua(qsl("send('score')")));
        QCOMPARE(countLines(notice), 1);
        sendCommand(pCommandLine, qsl("help"));
        QCOMPARE(countLines(notice), 2);
    }

    void test_aCommandTypedWhileConnectingSaysSoAndALaterDisconnectionIsStillNoticed()
    {
        TCommandLine* pCommandLine = freshCommandLine();
        QVERIFY(pCommandLine);
        auto reconnectAfterwards = qScopeGuard([this]() {
            if (mpHost->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState) {
                QVERIFY(connectAgain());
            }
        });
        QVERIFY(disconnectAndWait());
        const int stillConnectingBefore = countLines(qsl("Still connecting - your command wasn't sent."));
        const int notConnectedBefore = countLines(qsl("Not connected - your command wasn't sent."));

        QSignalSpy connected(&mpHost->mTelnet, &cTelnet::signal_connected);
        mpHost->mTelnet.connectIt(mLocalhost, mpServer->serverPort());
        const QAbstractSocket::SocketState state = mpHost->mTelnet.getConnectionState();
        QVERIFY2(state == QAbstractSocket::HostLookupState || state == QAbstractSocket::ConnectingState, "the attempt was already over, so this proves nothing");
        sendCommand(pCommandLine, qsl("help"));
        QCOMPARE(countLines(qsl("Still connecting - your command wasn't sent.")), stillConnectingBefore + 1);
        QCOMPARE(countLines(qsl("Not connected - your command wasn't sent.")), notConnectedBefore);
        QVERIFY(!connected.isEmpty() || connected.wait(15s));

        QVERIFY(disconnectAndWait());
        sendCommand(pCommandLine, qsl("help"));
        QCOMPARE(countLines(qsl("Not connected - your command wasn't sent.")), notConnectedBefore + 1);

        // An attempt called off before it connects ends no connection to reset the notice with
        mpHost->mTelnet.connectIt(mLocalhost, mpServer->serverPort());
        sendCommand(pCommandLine, qsl("help"));
        QCOMPARE(countLines(qsl("Still connecting - your command wasn't sent.")), stillConnectingBefore + 2);
        mpHost->mTelnet.disconnectIt();
        QTest::qWait(500ms);
        sendCommand(pCommandLine, qsl("help"));
        QCOMPARE(countLines(qsl("Not connected - your command wasn't sent.")), notConnectedBefore + 2);
    }
};

#include "CommandLineKeyHandlingTest.moc"
MUDLET_GROUPED_TEST_MAIN(CommandLineKeyHandlingTest)

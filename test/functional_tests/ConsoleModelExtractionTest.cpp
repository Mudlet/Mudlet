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

#include <QCursor>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QElapsedTimer>
#include <QAbstractButton>
#include <QApplication>
#include <QMessageBox>
#include <QMovie>
#include <QPointer>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <QScopeGuard>

#include <chrono>
#include <cstdio>
#include <memory>
#include <tuple>

#include <fcntl.h>
#include <unistd.h>

#include "GifTestHelper.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "FontManager.h"
#include "GifTracker.h"
#include "Host.h"
#include "HostManager.h"
#include "MudletInstanceCoordinator.h"
#include "TCommandLine.h"
#include "TConsoleModel.h"
#include "TDockWidget.h"
#include "TLabel.h"
#include "TLabelModel.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TScrollBox.h"
#include "TSpellChecker.h"
#include "TTextBox.h"
#include "TTrigger.h"
#include "TWindowRegistry.h"
#include "TelnetServerStub.h"
#include "XMLimport.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

#include <hunspell/hunspell.h>

extern "C" {
#if defined(INCLUDE_VERSIONED_LUA_HEADERS)
#include <lua5.1/lua.h>
#else
#include <lua.h>
#endif
}

extern int qInitResources_mudlet();
extern int qInitResources_qm();
extern int qInitResources_additional_splash_screens();
extern int qInitResources_mudlet_fonts_common();
extern int qInitResources_mudlet_fonts_posix();
void initializeQRCResourcesForConsoleModelExtraction();

using namespace std::chrono_literals;
// QObject::receivers() is protected; naming it through a subclass is how a test may call it.
struct SignalReceiverCount : QObject
{
    static int of(const QObject* object, const char* signal) { return (object->*(&SignalReceiverCount::receivers))(signal); }
};

// The main console's text buffer, cursor/prompt state, fg/bg colours and log
// lifecycle were lifted out of the TConsole widget into a core TConsoleModel
// that Host owns, and the per-line trigger orchestration moved from
// TMainConsole::runTriggers() to Host::runTriggers() (#8681). The widget keeps
// the former members as references aliasing the model, so these tests pin down
// that the aliasing really is one object, that the pipeline runs off the model,
// and that the model stays usable once its view has been destroyed - the
// model belongs to Host precisely so it can outlive the view, and the
// chosen system spell dictionary lives on Host for that same reason.
class ConsoleModelExtractionTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mHostname = "Test-ConsoleModelExtraction";
    const QString mColourHostname = "Test-ConsoleModelColours";
    const QString mSpellHostname = "Test-ConsoleModelSpellDic";
    const QString mViewlessHostname = "Test-ConsoleModelViewless";
    const QString mNawsHostname = "Test-ConsoleModelNaws";
    const QString mTimeStampHostname = "Test-ConsoleModelTimeStamps";
    const QString mWrapHostname = "Test-ConsoleModelWrap";
    const QString mAutoLogHostname = "Test-ConsoleModelAutoLog";
    const QString mLocalhost = "localhost";
    QString mPort;
    const QColor mProfileFgColor{0xFF, 0x00, 0xFF};
    const QColor mProfileBgColor{0x00, 0x00, 0x80};
    // Deliberately not a locale code, so it can never be the starting dictionary
    // getSpellDic() falls back to: the seeded save is then the only place a
    // profile could have got this name from.
    const QString mProfileSpellDic = "mudlet_test_dictionary";
    QString mStdOutCapturePath;
    int mSavedStdOut = -1;

private slots:
    void initTestCase()
    {
        initializeQRCResourcesForConsoleModelExtraction();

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
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        // Bind an ephemeral OS-assigned port so parallel test runs (e.g. across
        // git worktrees) do not collide on a shared fixed port.
        mpServer->start(mLocalhost, 0);
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mHostname);
        deleteProfileDirectory(mColourHostname);
        deleteProfileDirectory(mSpellHostname);
        deleteProfileDirectory(mViewlessHostname);
        deleteProfileDirectory(mNawsHostname);
        deleteProfileDirectory(mTimeStampHostname);
        deleteProfileDirectory(mWrapHostname);
        deleteProfileDirectory(mAutoLogHostname);
    }

    // The view's members must be the model's fields, not copies of them: same
    // addresses, and a write through either side seen by the other.
    void test_mainConsoleMembersAliasTheModel()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        QPointer<TMainConsole> console = host->mainConsoleView();
        TConsoleModel& model = host->mainConsoleModel();

        QCOMPARE(&host->mainConsoleModel(), &model);
        QCOMPARE(&console->model(), &model);
        QCOMPARE(&console->buffer, &model.buffer);
        QCOMPARE(&console->mFgColor, &model.mFgColor);
        QCOMPARE(&console->mBgColor, &model.mBgColor);
        QCOMPARE(&console->mCurrentLine, &model.mCurrentLine);
        QCOMPARE(&console->mEngineCursor, &model.mEngineCursor);
        QCOMPARE(&console->mUserCursor, &model.mUserCursor);
        QCOMPARE(&console->mIsPromptLine, &model.mIsPromptLine);
        QCOMPARE(&console->mTriggerEngineMode, &model.mTriggerEngineMode);
        QCOMPARE(&console->mLogFile, &model.mLogFile);
        QCOMPARE(&console->mLogFileName, &model.mLogFileName);
        QCOMPARE(&console->mLogStream, &model.mLogStream);
        QCOMPARE(&console->mLogToLogFile, &model.mLogToLogFile);
        QCOMPARE(&console->mWrapAt, &model.mWrapAt);
        QCOMPARE(&console->mIndentCount, &model.mIndentCount);
        QCOMPARE(&console->mHangingIndentCount, &model.mHangingIndentCount);

        model.mFgColor = QColorConstants::Svg::orange;
        QCOMPARE(console->mFgColor, QColorConstants::Svg::orange);
        console->mBgColor = QColorConstants::Svg::navy;
        QCOMPARE(model.mBgColor, QColorConstants::Svg::navy);

        model.mUserCursor = QPoint(7, 11);
        QCOMPARE(console->mUserCursor, QPoint(7, 11));

        console->mLogFileName = qsl("aliased-log-name");
        QCOMPARE(model.mLogFileName, qsl("aliased-log-name"));
        model.mLogFileName.clear();

        host->getLuaInterpreter()->compileAndExecuteScript(qsl("cecho('<white>AliasedBufferWrite\\n')\n"));
        QVERIFY2(joinedBuffer().contains(qsl("AliasedBufferWrite")), "Text echoed through the view must be visible in the model's buffer.");
    }

    // Only the main console shares Host's model; a user window gets its own, so
    // its buffer must be a different object.
    void test_subConsoleOwnsItsOwnModel()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        host->getLuaInterpreter()->compileAndExecuteScript(qsl("openUserWindow('modelWindow')\n"));
        auto* subConsole = host->mainConsoleView()->subConsoleWidget(qsl("modelWindow"));
        QVERIFY2(subConsole, "The user window was not created.");

        QVERIFY2(&subConsole->model() != &host->mainConsoleModel(), "A user window must not share the main console's model.");
        QVERIFY2(&subConsole->buffer != &host->mainConsoleModel().buffer, "A user window must not share the main console's buffer.");
    }

    // Host::runTriggers() is the relocated per-line orchestration. Feeding a
    // line has to reach it through the buffer, and calling it directly - with
    // no view involved - has to drive the same model state and fire triggers
    // again.
    void test_hostRunTriggersDrivesThePipeline()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        host->mEchoLuaErrors = true;

        // 'line' is the Lua global Host::runTriggers() sets for every line, so
        // recording it proves the orchestration ran, not just the trigger.
        host->getLuaInterpreter()->compileAndExecuteScript(qsl("modelHits = {}\n"
                                                               "tempRegexTrigger('^ModelPipeline', [[table.insert(modelHits, line)]], 10)\n"
                                                               "feedTriggers('ModelPipeline alpha\\n')\n"));

        TConsoleModel& model = host->mainConsoleModel();
        const int fedLine = model.mEngineCursor;
        QVERIFY2(fedLine >= 0, "Feeding a line must have left the model's engine cursor on it.");
        QCOMPARE(model.mCurrentLine, qsl("ModelPipeline alpha"));
        QCOMPARE(model.buffer.line(fedLine), qsl("ModelPipeline alpha"));
        QVERIFY2(!model.mIsPromptLine, "runTriggers() must clear the prompt flag once the line is processed.");
        QCOMPARE(host->mainConsoleView()->mCurrentLine, model.mCurrentLine);
        QCOMPARE(host->mainConsoleView()->mEngineCursor, fedLine);

        host->runTriggers(fedLine);
        QCOMPARE(model.mEngineCursor, fedLine);
        QCOMPARE(model.mUserCursor, QPoint(0, fedLine));

        host->getLuaInterpreter()->compileAndExecuteScript(qsl("echo('MODELHITS=' .. table.concat(modelHits, '|') .. '#\\n')\n"));
        QVERIFY2(joinedBuffer().contains(qsl("MODELHITS=ModelPipeline alpha|ModelPipeline alpha#")),
                 "Driving Host::runTriggers() straight off the model must fire the trigger with the same line the fed one did.");
    }

    // Host owns the model, so closing the profile destroys the console
    // widget while the model - and its buffer - live on. Buffer work done in
    // that window used to reach through the buffer's back-pointer to the view
    // that has just gone (TBuffer::log() and TBuffer::shrinkBuffer()) and
    // crashed on the null pointer.
    void test_modelStaysUsableAfterItsViewIsDestroyed()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();

        // The floor for a buffer limit is 100 lines, so a couple of hundred
        // appends are needed to reach the shrink.
        model->buffer.setBufferSize(100, 10);

        destroyTheView(host);
        QCOMPARE(&host->mainConsoleModel(), model);

        QString lastAppended;
        for (int i = 0; i < 200; ++i) {
            lastAppended = qsl("view-less line %1").arg(i);
            // Only a line feed starts a new buffer line, and the shrink is what
            // has to be reached here:
            const QString text = lastAppended + QChar::LineFeed;
            model->buffer.append(text, 0, text.size(), QColorConstants::LightGray, QColorConstants::Black, TChar::None, 0);
        }

        QVERIFY2(model->buffer.size() <= 110, "The view-less buffer was never shrunk back to its limit.");

        bool firstAppendedFound = false;
        bool lastAppendedFound = false;
        for (int i = 0; i <= model->buffer.getLastLineNumber(); ++i) {
            const QString& bufferLine = model->buffer.line(i);
            firstAppendedFound = firstAppendedFound || bufferLine.contains(qsl("view-less line 0"));
            lastAppendedFound = lastAppendedFound || bufferLine.contains(lastAppended);
        }
        QVERIFY2(!firstAppendedFound, "shrinkBuffer() never ran on the view-less buffer - its earliest lines are still there.");
        QVERIFY2(lastAppendedFound, "The last line appended to the view-less buffer is not in it.");
    }

    // The whole point of the split: the telnet -> trigger pipeline must run off
    // the model with no widget anywhere in it. Feed a line into the view-less
    // buffer, drive Host::runTriggers() over it and the trigger has to fire.
    void test_triggersRunOffTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        // The trigger's body only writes a Lua global: echoing would need the
        // very view this test destroys. 'line' is the global Host::runTriggers()
        // sets for every line, so recording it proves the orchestration ran.
        runLua(host,
               qsl("viewlessTriggerHit = 'none'\n"
                   "tempRegexTrigger('^ViewlessPipeline', [[viewlessTriggerHit = line]], 10)\n"));

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        // Closing the profile emergency-stops the trigger engine
        // (Host::closeChildren()), which a profile that simply never had a view
        // would not do:
        host->reenableAllTriggers();

        const int fedLine = appendModelLine(model->buffer, qsl("ViewlessPipeline gamma"));
        QCOMPARE(model->buffer.line(fedLine), qsl("ViewlessPipeline gamma"));

        host->runTriggers(fedLine);

        QCOMPARE(luaGlobalString(host, "viewlessTriggerHit"), qsl("ViewlessPipeline gamma"));
        QCOMPARE(model->mCurrentLine, qsl("ViewlessPipeline gamma"));
        QCOMPARE(model->mEngineCursor, fedLine);
        QVERIFY2(!model->mIsPromptLine, "runTriggers() must clear the prompt flag once the line is processed.");
    }

    // isPrompt() and getLines() read only the model, so they answer with no view.
    void test_triggerContextQueriesAnswerWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        runLua(host,
               qsl("viewlessPrompt = 'none'\n"
                   "tempRegexTrigger('^ViewlessContext', [[viewlessPrompt = tostring(isPrompt())]], 10)\n"));

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        host->reenableAllTriggers();

        // Both answers from the prompt flag of the line under the cursor; the
        // trigger-context fallback is the next test's
        const int promptLine = appendModelLine(model->buffer, qsl("ViewlessContext prompt>"));
        model->buffer.promptBuffer[promptLine] = true;
        host->runTriggers(promptLine);
        QCOMPARE(luaGlobalString(host, "viewlessPrompt"), qsl("true"));

        const int fedLine = appendModelLine(model->buffer, qsl("ViewlessContext delta"));
        host->runTriggers(fedLine);
        QCOMPARE(luaGlobalString(host, "viewlessPrompt"), qsl("false"));

        const auto [success, lines] = host->getLines(qsl("main"), fedLine, fedLine + 1);
        QVERIFY2(success, qPrintable(lines.join(QChar::LineFeed)));
        QCOMPARE(lines, QStringList{qsl("ViewlessContext delta")});
    }

    // With the cursor past the prompt flags, isPrompt() falls back to the
    // model's trigger-context flag, and reads it with no view.
    void test_isPromptFallsBackToTheModelsTriggerContextWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        model->mUserCursor.setY(model->buffer.promptBuffer.size());
        model->mIsPromptLine = true;

        model->mTriggerEngineMode = true;
        runLua(host, qsl("viewlessFallback = tostring(isPrompt())"));
        QCOMPARE(luaGlobalString(host, "viewlessFallback"), qsl("true"));

        model->mTriggerEngineMode = false;
        runLua(host, qsl("viewlessFallback = tostring(isPrompt())"));
        QCOMPARE(luaGlobalString(host, "viewlessFallback"), qsl("false"));
        model->mIsPromptLine = false;
    }

    // Game text comes in through Host::printOnDisplay(), which has to run it
    // with no view: the line reaches the model's buffer, its trigger fires and
    // can ask whether its line is a prompt, and an MXP element's event reaches
    // Lua after that.
    void test_incomingTextIsProcessedWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        runLua(host,
               qsl("viewlessIncoming = ''\n"
                   "tempRegexTrigger('^ViewlessIncoming', [[viewlessIncoming = viewlessIncoming .. 'trigger:' .. line .. ':' .. tostring(isPrompt()) .. ';']], 10)\n"
                   "registerAnonymousEventHandler('mxp.rviewless', function() viewlessIncoming = viewlessIncoming .. 'event' end)\n"));

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        // Closing the profile emergency-stops the trigger engine
        // (Host::closeChildren()), which a profile that simply never had a view
        // would not do:
        host->reenableAllTriggers();
        host->setForceMXPProcessorOn(true);
        host->mMxpProcessor.enable();
        // defining an element is only allowed in secure mode
        host->mMxpProcessor.setMode(MXP_MODE_CODE_LOCK_SECURE);

        std::string definition{"<!ELEMENT RViewless FLAG=\"RoomViewless\">\n"};
        host->printOnDisplay(definition, true);
        std::string data{"<RViewless>ViewlessIncoming delta</RViewless>\n"};
        host->printOnDisplay(data, true);

        QVERIFY2(lastLineHolding(model->buffer, qsl("ViewlessIncoming delta")) >= 0, qPrintable(qsl("The line never reached the model's buffer: '%1'").arg(joinedBuffer(model->buffer))));
        QCOMPARE(luaGlobalString(host, "viewlessIncoming"), qsl("trigger:ViewlessIncoming delta:false;event"));
        QVERIFY2(!model->mTriggerEngineMode, "The trigger-context flag was left set after the text was processed.");
    }

    // Core code prints to the main console through Host - telnet and MMCP
    // messages, media errors and Lua error reports - so it has to reach the
    // model with no view.
    void test_printsReachTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        TBuffer& buffer = model->buffer;

        host->printToMainConsole(qsl("ViewlessPlain\n"));
        QVERIFY2(lastLineHolding(buffer, qsl("ViewlessPlain")) >= 0, qPrintable(qsl("The plain print never reached the model's buffer: '%1'").arg(joinedBuffer(buffer))));

        const QColor tintFg(0x10, 0x20, 0x30);
        const QColor tintBg(0x40, 0x50, 0x60);
        host->printToMainConsole(qsl("ViewlessTinted\n"), tintFg, tintBg);
        const int tintedLine = lastLineHolding(buffer, qsl("ViewlessTinted"));
        QVERIFY2(tintedLine >= 0, "The coloured print never reached the model's buffer.");
        QCOMPARE(buffer.buffer.at(tintedLine).front().foreground(), tintFg);
        QCOMPARE(buffer.buffer.at(tintedLine).front().background(), tintBg);
    }

    void test_systemMessageReachesTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        TBuffer& buffer = model->buffer;

        host->printSystemMessage(qsl("ViewlessSystem\n"));
        const int systemLine = lastLineHolding(buffer, qsl("ViewlessSystem"));
        QVERIFY2(systemLine >= 0, "The system message never reached the model's buffer.");
        QVERIFY2(buffer.line(systemLine) != qsl("ViewlessSystem"), "The system message label is missing.");
        QCOMPARE(buffer.buffer.at(systemLine).front().foreground(), model->mSystemMessageFgColor);
    }

    // Host::send() echoes the command it sends: on a line of its own in the
    // colour a script chose for it, or onto the prompt it answers.
    void test_commandEchoReachesTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        TBuffer& buffer = model->buffer;

        const QColor commandFg(0x65, 0x43, 0x21);
        runLua(host, qsl("setCommandForegroundColor(0x65, 0x43, 0x21)\nsend('ViewlessCommand', true)\n"));
        const int commandLine = lastLineHolding(buffer, qsl("ViewlessCommand"));
        QVERIFY2(commandLine >= 0, qPrintable(qsl("The command echo never reached the model's buffer: '%1'").arg(joinedBuffer(buffer))));
        QCOMPARE(buffer.line(commandLine), qsl("ViewlessCommand"));
        QCOMPARE(buffer.buffer.at(commandLine).front().foreground(), commandFg);

        const int promptLine = appendModelLine(buffer, qsl("ViewlessPrompt>"));
        buffer.promptBuffer[promptLine] = true;
        runLua(host, qsl("send('ViewlessAnswer', true)\n"));
        QCOMPARE(buffer.line(promptLine), qsl("ViewlessPrompt>ViewlessAnswer"));
        QVERIFY2(!buffer.promptBuffer.at(promptLine), "The prompt flag was not cleared once the command was echoed onto it.");
    }

    // --mirror copies game text as it arrives whether or not a view shows it, in
    // step with the client output around it: an unfinished print is written out
    // ahead of the game line committed below it.
    void test_incomingTextIsMirroredWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        destroyTheView(host);

        const bool savedMirrorToStdOut = MudletApp::smMirrorToStdOut;
        auto restoreMirrorToStdOut = qScopeGuard([savedMirrorToStdOut]() {
            MudletApp::smMirrorToStdOut = savedMirrorToStdOut;
        });
        MudletApp::smMirrorToStdOut = true;
        startStdOutCapture();
        host->printToMainConsole(qsl("ViewlessOpen"));
        std::string gameLines{"ViewlessGame one\nViewlessGame two\n"};
        host->printOnDisplay(gameLines, true);
        std::string prompt{"ViewlessPrompt> \xff"};
        host->printOnDisplay(prompt, true);
        host->printSystemMessage(qsl("ViewlessAfter\n"));
        MudletApp::smMirrorToStdOut = false;
        const QStringList captured = stopStdOutCapture();

        const QString prefix = qsl("%1.main| ").arg(mHostname);
        const QStringList mirrored = captured.filter(qsl("Viewless"));
        QCOMPARE(mirrored.size(), 5);
        QCOMPARE(mirrored.mid(0, 4), QStringList({prefix + qsl("ViewlessOpen"), prefix + qsl("ViewlessGame one"), prefix + qsl("ViewlessGame two"), prefix + qsl("ViewlessPrompt> ")}));
        QVERIFY2(mirrored.at(4).startsWith(prefix) && mirrored.at(4).endsWith(qsl(": ViewlessAfter")), qPrintable(mirrored.at(4)));
    }

    // A colorizer trigger recolors its match by selecting a run of the line and
    // painting it, all of which is model state. The return that used to guard
    // those calls left the whole function, so with no view the trigger did not
    // merely lose its color - the script, the capture groups and any child
    // filters never ran either. One case per matcher that carried the guard;
    // the color-pattern matcher is the case after this one.
    void test_colorizerTriggersRunAndPaintTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QColor highlightFg(12, 34, 56);
        const QColor highlightBg(65, 43, 21);
        struct ColorizerCase
        {
            QString name;
            int patternKind;
            QString pattern;
            QString lineText;
            int matchStart;
        };
        // A pattern of its own per case, so a line can only ever be painted by
        // the trigger it is meant for. Each holds a character that takes two bytes
        // in UTF-8, so painting a byte count spills past the match, or past the
        // line, which the selection refuses.
        const QList<ColorizerCase> colorizerCases{
                {qsl("substring"), REGEX_SUBSTRING, qsl("paint ålpha"), qsl("before paint ålpha after"), 7},
                {qsl("perl"), REGEX_PERL, qsl("paint bëta"), qsl("before paint bëta after"), 7},
                {qsl("beginOfLine"), REGEX_BEGIN_OF_LINE_SUBSTRING, qsl("paint gämma"), qsl("paint gämma and the rest"), 0},
                {qsl("exact"), REGEX_EXACT_MATCH, qsl("paint délta"), qsl("paint délta"), 0},
        };

        // Built while the view is still up: setScript() compiles against the
        // profile's Lua state, which is what the trigger's own script proves ran.
        for (const ColorizerCase& colorizerCase : colorizerCases) {
            auto* trigger = new TTrigger(qsl("viewless-%1").arg(colorizerCase.name), QStringList{colorizerCase.pattern}, QList<int>{colorizerCase.patternKind}, false, host);
            trigger->setIsColorizerTrigger(true);
            trigger->setColorizerFgColor(highlightFg);
            trigger->setColorizerBgColor(highlightBg);
            trigger->setIsActive(true);
            QVERIFY2(host->getTriggerUnit()->registerTrigger(trigger), qPrintable(qsl("%1: the colorizer trigger was not registered.").arg(colorizerCase.name)));
            // Only registering gives a trigger its id, and the script is compiled
            // into a Lua function named after that id: scripted before it is
            // registered, every one of these would compile into Trigger0 and the
            // last body would answer for all of them.
            QVERIFY2(trigger->setScript(qsl("viewlessColorizerRan = '%1'").arg(colorizerCase.name)), qPrintable(qsl("%1: the colorizer trigger's script did not compile.").arg(colorizerCase.name)));
        }

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        // Closing the profile emergency-stops the trigger engine
        // (Host::closeChildren()), which a profile that simply never had a view
        // would not do:
        host->reenableAllTriggers();

        for (const ColorizerCase& colorizerCase : colorizerCases) {
            const QString& name = colorizerCase.name;
            runLua(host, qsl("viewlessColorizerRan = 'none'"));

            const int fedLine = appendModelLine(model->buffer, colorizerCase.lineText);
            QVERIFY2(fedLine >= 0, qPrintable(qsl("%1: the line never reached the view-less buffer.").arg(name)));
            QCOMPARE(model->buffer.line(fedLine), colorizerCase.lineText);

            host->runTriggers(fedLine);

            QVERIFY2(luaGlobalString(host, "viewlessColorizerRan") == name, qPrintable(qsl("%1: the colorizer trigger's own script never ran, so the trigger was skipped entirely.").arg(name)));

            const auto& chars = model->buffer.buffer.at(fedLine);
            const int start = colorizerCase.matchStart;
            const int end = start + colorizerCase.pattern.size() - 1;
            QVERIFY2(static_cast<int>(chars.size()) > end, qPrintable(qsl("%1: the buffer line is shorter than the match.").arg(name)));
            QVERIFY2(chars.at(start).foreground() == highlightFg && chars.at(start).background() == highlightBg,
                     qPrintable(qsl("%1: the start of the match was not painted with the trigger's colors.").arg(name)));
            QVERIFY2(chars.at(end).foreground() == highlightFg && chars.at(end).background() == highlightBg,
                     qPrintable(qsl("%1: the end of the match was not painted with the trigger's colors.").arg(name)));
            if (start > 0) {
                QVERIFY2(chars.at(start - 1).foreground() != highlightFg, qPrintable(qsl("%1: the color spilled in front of the match.").arg(name)));
            }
            if (end + 1 < static_cast<int>(chars.size())) {
                QVERIFY2(chars.at(end + 1).foreground() != highlightFg, qPrintable(qsl("%1: the color spilled past the match.").arg(name)));
            }
        }

        // The format the model prints with has to be back to the profile's own
        // pair, which is what the reset at the end of each colorizer pass does.
        QCOMPARE(model->mFormatCurrent.foreground(), model->mFgColor);
        QCOMPARE(model->mFormatCurrent.background(), model->mBgColor);
    }

    // The fifth guarded matcher. A color pattern is matched out of the model's
    // buffer rather than compiled as a regex, so it takes a trigger built the
    // way tempAnsiColorTrigger() builds one.
    void test_aColorPatternColorizerTriggerRunsWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QColor highlightFg(9, 87, 65);
        const QColor highlightBg(21, 43, 65);
        auto* trigger = new TTrigger(nullptr, host);
        trigger->setIsFolder(false);
        trigger->setTemporary(true);
        QVERIFY2(trigger->setupTmpColorTrigger(TTrigger::scmDefault, TTrigger::scmIgnored), "The color pattern was not set up.");
        trigger->setIsColorizerTrigger(true);
        trigger->setColorizerFgColor(highlightFg);
        trigger->setColorizerBgColor(highlightBg);
        trigger->setIsActive(true);
        QVERIFY2(trigger->registerTrigger(), "The color pattern trigger was not registered.");
        QVERIFY2(trigger->setScript(qsl("viewlessColorPatternRan = 'yes'")), "The color pattern trigger's script did not compile.");

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        host->reenableAllTriggers();

        runLua(host, qsl("viewlessColorPatternRan = 'none'"));
        // The default foreground is what the pattern matches, and it is the one
        // an unstyled appended line is stamped with:
        QCOMPARE(model->mFgColor, QColorConstants::LightGray);
        const int fedLine = appendModelLine(model->buffer, qsl("color pattern line"));
        host->runTriggers(fedLine);

        QCOMPARE(luaGlobalString(host, "viewlessColorPatternRan"), qsl("yes"));
        const auto& chars = model->buffer.buffer.at(fedLine);
        QVERIFY2(!chars.empty(), "The line never reached the view-less buffer.");
        QVERIFY2(chars.front().foreground() == highlightFg && chars.front().background() == highlightBg, "The color pattern's match was not painted with the trigger's colors.");
        QVERIFY2(chars.back().foreground() == highlightFg && chars.back().background() == highlightBg, "The color pattern's match was not painted to the end of the line.");
    }

    // sysBufferShrinkEvent tells scripts their stored line indexes just shifted.
    // With a view attached it has to carry that console's name and the batch
    // size that went away.
    void test_bufferShrinkEventWithAView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        registerShrinkHandler(host);

        TConsoleModel& model = host->mainConsoleModel();
        model.buffer.setBufferSize(100, 10);
        runLua(host, qsl("for i = 1, 200 do echo('shrink line ' .. i .. '\\n') end\n"));

        QVERIFY2(luaGlobalNumber(host, "shrinkCount") >= 1, "Echoing past the buffer limit raised no sysBufferShrinkEvent.");
        QCOMPARE(luaGlobalString(host, "shrinkReport"), qsl("main:10"));
    }

    // The model outlives the view, and scripts keeping their own line-index
    // bookkeeping still need to hear that the indexes moved. The console name
    // the event carries is the model's own, so it survives the view.
    void test_bufferShrinkEventWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        registerShrinkHandler(host);

        TConsoleModel* model = &host->mainConsoleModel();
        model->buffer.setBufferSize(100, 10);

        destroyTheView(host);
        // Event handlers are emergency-stopped by the close as well:
        host->reenableAllTriggers();

        for (int i = 0; i < 200; ++i) {
            appendModelLine(model->buffer, qsl("view-less shrink line %1").arg(i));
        }

        QVERIFY2(luaGlobalNumber(host, "shrinkCount") >= 1, "The view-less buffer shrank without raising sysBufferShrinkEvent.");
        QCOMPARE(luaGlobalString(host, "shrinkReport"), qsl("main:10"));
    }

    // An MXP tag the game never closes is given up on after two watchdog
    // timeouts and written out as the literal text it was.
    void test_aStalledMxpTagIsWrittenOutWithAView()
    {
        // A line ending that arrives while the tag is open writes it out too,
        // and cTelnet's posting timer supplies one shortly after any game output,
        // so the stub sends no welcome
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TBuffer& buffer = host->mainConsoleModel().buffer;
        feedStalledMxpTag(host, buffer, "WDOGVIEW <send");
        runTagWatchdogEarly(buffer, qsl("WDOGVIEW"));
        if (QTest::currentTestFailed()) {
            return;
        }

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return lastLineHolding(buffer, qsl("WDOGVIEW <send")) >= 0;
                         },
                         8s),
                 "The stalled tag was never written out as text.");
    }

    // The line the watchdog writes out came from the game, so its triggers have
    // to run in trigger context: replace() shifting the capture positions is
    // one of the things that depends on it.
    void test_aStalledMxpTagLineRunsItsTriggersInTriggerContext()
    {
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        runLua(host,
               qsl("wdogCapture = 'trigger never ran'\n"
                   "wdogTriggerId = tempRegexTrigger([[^WDOGCTX (<\\w+)]], function()\n"
                   "  selectString('WDOGCTX', 1)\n"
                   "  replace('WDOGCONTEXT')\n"
                   "  selectCaptureGroup(2)\n"
                   "  wdogCapture = getSelection()\n"
                   "  deselect()\n"
                   "end)"));
        TBuffer& buffer = host->mainConsoleModel().buffer;
        feedStalledMxpTag(host, buffer, "WDOGCTX <send");
        // Anything else writing the line out would already be in trigger context
        runTagWatchdogEarly(buffer, qsl("WDOGC"));
        if (QTest::currentTestFailed()) {
            return;
        }

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return luaGlobalString(host, "wdogCapture") != qsl("trigger never ran");
                         },
                         8s),
                 "The trigger never ran on the line the watchdog wrote out.");
        runLua(host, qsl("killTrigger(wdogTriggerId)"));
        QCOMPARE(luaGlobalString(host, "wdogCapture"), qsl("<send"));
    }

    // A watchdog the game's last tag armed must not give up on the next tag
    // when it fires while that one is only split between two reads.
    void test_aSplitMxpTagIsNotWrittenOutByAnEarlierTagsWatchdog()
    {
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TBuffer& buffer = host->mainConsoleModel().buffer;
        feedStalledMxpTag(host, buffer, "WDOGFIRST <B");
        if (QTest::currentTestFailed()) {
            return;
        }
        std::string rest = ">bold</B>";
        buffer.translateToPlainText(rest, true);
        QVERIFY2(!buffer.mTagWatchdog->isActive(), "The watchdog was left armed once its tag closed.");
        // Its first phase comes round with no tag open
        if (buffer.mTagWatchdog->isActive()) {
            runTagWatchdogPhase(buffer);
            if (QTest::currentTestFailed()) {
                return;
            }
        }

        // A watchdog already running when a tag begins is due before any that tag arms
        const bool armedBeforeTheSplitTag = buffer.mTagWatchdog->isActive();
        std::string head = " WDOGSPLIT <SEN";
        buffer.translateToPlainText(head, true);
        QVERIFY2(host->mMxpProcessor.getMxpTagBuilder().isInsideTag(), "The head of the split tag left no tag open.");
        if (armedBeforeTheSplitTag) {
            runTagWatchdogPhase(buffer);
            if (QTest::currentTestFailed()) {
                return;
            }
        }
        // Room for a continuation the second phase queued to run
        QTest::qWait(200ms);

        std::string tail = "D href=\"look\">look</SEND> WDOGEND\n";
        buffer.translateToPlainText(tail, true);
        const int line = lastLineHolding(buffer, qsl("WDOGEND"));
        QVERIFY2(line >= 0, "The line never arrived.");
        QCOMPARE(buffer.lineBuffer.at(line), qsl("WDOGFIRST bold WDOGSPLIT look WDOGEND"));
    }

    // A '<' inside a tag writes that tag out and starts another, which the
    // watchdog snapshot of the one written out must not stand in for.
    void test_aSplitMxpTagAfterAnAbandonedOneIsNotWrittenOutByItsWatchdog()
    {
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TBuffer& buffer = host->mainConsoleModel().buffer;
        feedStalledMxpTag(host, buffer, "WDOGNEST <SEN");
        if (QTest::currentTestFailed()) {
            return;
        }
        runTagWatchdogPhase(buffer);
        if (QTest::currentTestFailed()) {
            return;
        }

        std::string head = "<SEND hr";
        buffer.translateToPlainText(head, true);
        // The second phase, armed before this tag began, is due before any phase this tag arms
        if (buffer.mWatchdogPhase == TBuffer::WatchdogPhase::Phase2_Unfreeze) {
            runTagWatchdogPhase(buffer);
            if (QTest::currentTestFailed()) {
                return;
            }
        }
        // Room for a continuation the second phase queued to run
        QTest::qWait(200ms);

        std::string tail = "ef=\"look\">look</SEND> WDOGEND\n";
        buffer.translateToPlainText(tail, true);
        const int line = lastLineHolding(buffer, qsl("WDOGEND"));
        QVERIFY2(line >= 0, "The line never arrived.");
        QCOMPARE(buffer.lineBuffer.at(line), qsl("WDOGNEST <SENlook WDOGEND"));
    }

    // The line a disconnect writes out is from the game too
    void test_aHeldServerWrappedLineWrittenOutByADisconnectRunsItsTriggersInTriggerContext()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        runLua(host,
               qsl("dcCapture = 'trigger never ran'\n"
                   "dcTriggerId = tempRegexTrigger([[^x+ (alpha)$]], function()\n"
                   "  selectString('xxxx', 1)\n"
                   "  replace('y')\n"
                   "  selectCaptureGroup(2)\n"
                   "  dcCapture = getSelection()\n"
                   "  deselect()\n"
                   "end)"));
        TBuffer& buffer = host->mainConsoleModel().buffer;
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;
        auto restoreWrap = qScopeGuard([host]() {
            host->mUndoServerWrap = false;
        });

        // 70 characters, inside the join band for a wrap column of 80
        const QString heldLine = QString(64, QChar('x')) + qsl(" alpha");
        std::string data = heldLine.toStdString() + "\n";
        buffer.translateToPlainText(data, true);
        QCOMPARE(buffer.mServerWrapPendingLine, heldLine);

        host->mTelnet.slot_socketDisconnected();
        runLua(host, qsl("killTrigger(dcTriggerId)"));
        QVERIFY2(buffer.mServerWrapPendingLine.isEmpty(), "The disconnect did not write the held line out.");
        QCOMPARE(luaGlobalString(host, "dcCapture"), qsl("alpha"));
    }

    // Writing the stalled tag out commits it and finalizes through the main
    // console's view, so with none the watchdog has to leave it be rather than
    // reach for one.
    void test_aStalledMxpTagIsLeftAloneWithNoView()
    {
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        feedStalledMxpTag(host, model->buffer, "WDOGNOVIEW <send");
        runTagWatchdogEarly(model->buffer, qsl("WDOGNOVIEW"));
        if (QTest::currentTestFailed()) {
            return;
        }

        // Room for a continuation the second phase queued to run
        QTest::qWait(200ms);
        QVERIFY2(lastLineHolding(model->buffer, qsl("WDOGNOVIEW")) < 0, "The stalled tag was written out with no view.");
        QCOMPARE(QString::fromStdString(host->mMxpProcessor.getMxpTagBuilder().getRawTagContent()), qsl("send"));
    }

    // The watchdog writes the stalled tag out into its own buffer but
    // finalizes the main console, so only the main console's buffer may do it:
    // for any other the text and the repaint would land on different consoles.
    void test_aStalledMxpTagInAnotherBufferIsLeftAlone()
    {
        // The MXP tag builder is the profile's, so no game text may reach it
        // while a tag is held open in it.
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        runLua(host, qsl("createMiniConsole('wdogsub', 0, 0, 300, 100)"));
        TConsoleModel* subModel = host->windowRegistry().subConsoleModel(qsl("wdogsub"));
        QVERIFY2(subModel, "The mini console has no model.");
        feedStalledMxpTag(host, subModel->buffer, "WDOGSUB <send");
        runTagWatchdogEarly(subModel->buffer, qsl("WDOGSUB"));
        if (QTest::currentTestFailed()) {
            return;
        }

        // Room for a continuation the second phase queued to run
        QTest::qWait(200ms);
        QVERIFY2(lastLineHolding(subModel->buffer, qsl("WDOGSUB")) < 0, "The stalled tag was written out into a buffer that is not the main console's.");
    }

    // Host hears that a line is being held back for its continuation straight
    // from the model, so the flush timer starts whether or not a view is there.
    void test_aHeldServerWrappedLineStartsTheFlushTimerWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;
        QVERIFY2(!host->mServerWrapFlushTimer.isActive(), "The flush timer was running before any line was held back.");

        // 70 characters, inside the join band for a wrap column of 80
        const QString heldLine = QString(64, QChar('z')) + qsl(" sigma");
        std::string data = heldLine.toStdString() + "\n";
        model->buffer.translateToPlainText(data, true);
        QCOMPARE(model->buffer.mServerWrapPendingLine, heldLine);
        QVERIFY2(host->mServerWrapFlushTimer.isActive(), "Holding a line back with no view did not start the flush timer.");
    }

    // A line that ends at the game's wrap column is held back for a
    // continuation; when none comes, the flush timer has to commit it and run
    // its triggers with no view just as with one.
    void test_aHeldServerWrappedLineIsCommittedWithNoView()
    {
        // A profile that never had a view, rather than one whose view was
        // closed: a closing profile drops held lines.
        QVERIFY2(HostManager::self()->addHost(mViewlessHostname, QString(), QString(), QString()), "Could not create a profile with no view.");
        Host* host = HostManager::self()->getHost(mViewlessHostname);
        QVERIFY2(host, "The profile with no view is not in the pool.");
        QVERIFY2(!host->mainConsoleView(), "The profile has a main console.");

        // The trigger's body only writes a Lua global, as echoing would need
        // a view.
        runLua(host,
               qsl("viewlessHeldLine = 'none'\n"
                   "tempRegexTrigger('^x+ alpha$', [[viewlessHeldLine = line]], 10)\n"));

        TConsoleModel* model = &host->mainConsoleModel();
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;

        // 70 characters, inside the join band for a wrap column of 80, and
        // nothing follows it
        const QString heldLine = QString(64, QChar('x')) + qsl(" alpha");
        std::string data = heldLine.toStdString() + "\n";
        QElapsedTimer sinceFeed;
        sinceFeed.start();
        model->buffer.translateToPlainText(data, true);
        QCOMPARE(model->buffer.mServerWrapPendingLine, heldLine);
        QVERIFY2(lastLineHolding(model->buffer, heldLine) < 0, "The full-width line was committed at once rather than held back for a continuation.");

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return lastLineHolding(model->buffer, heldLine) >= 0;
                         },
                         3s),
                 "The held line was never committed with no view.");
        // A timer may fire slightly early, hence the margin
        QVERIFY2(sinceFeed.elapsed() >= TBuffer::csmServerWrapFlushDelayMs - 50, qPrintable(qsl("The held line was committed after %1ms, before the flush delay was up.").arg(sinceFeed.elapsed())));
        QVERIFY2(model->buffer.mServerWrapPendingLine.isEmpty(), "The committed line is still held back as well.");
        QCOMPARE(luaGlobalString(host, "viewlessHeldLine"), heldLine);
    }

    // Closing the profile drops a held line, as the connection's teardown does
    // on a closing profile, rather than running its triggers on a profile that
    // is being taken apart.
    void test_closingTheProfileDropsAHeldServerWrappedLine()
    {
        // The close saves the profile before it drops anything, and
        // Host::waitForProfileSave() runs the event loop with the profile still
        // live - so text from the game arriving meanwhile commits the held line.
        // That is not the close dropping it, so this game says nothing.
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;

        const QString heldLine = QString(64, QChar('y')) + qsl(" omega");
        std::string data = heldLine.toStdString() + "\n";
        TConsoleModel* model = &host->mainConsoleModel();
        model->buffer.translateToPlainText(data, true);
        QVERIFY2(host->mServerWrapFlushTimer.isActive(), "The full-width line was not held back for a continuation.");

        destroyTheView(host);
        QVERIFY2(!host->mServerWrapFlushTimer.isActive(), "Closing the profile left the flush timer running.");
        QTest::qWait(TBuffer::csmServerWrapFlushDelayMs * 3);
        QVERIFY2(lastLineHolding(model->buffer, heldLine) < 0, "The held line was committed on a closed profile.");
    }

    // The close asks whether to save, and its box runs an event loop of its
    // own: the held line must not be committed, running its triggers, while
    // the player has yet to decide - and once they cancel, it is committed as
    // any other is.
    void test_aHeldServerWrappedLineStaysHeldWhileTheSaveQuestionIsUp()
    {
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;
        host->mFORCE_SAVE_ON_EXIT = false;

        // From the game, so that cTelnet's posting timer runs as well: its
        // flush marker would commit the held line just as the flush timer does
        const QString heldLine = QString(64, QChar('v')) + qsl(" sigma");
        TConsoleModel* model = &host->mainConsoleModel();
        mpServer->sendRaw(heldLine.toUtf8() + "\n");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return model->buffer.mServerWrapPendingLine == heldLine;
                         },
                         3s),
                 "The full-width line was not held back for a continuation.");
        QVERIFY2(host->mServerWrapFlushTimer.isActive(), "The held line did not start the flush timer.");

        bool sawQuestion = false;
        bool heldDuringQuestion = false;
        QElapsedTimer sinceShown;
        QTimer answer;
        answer.setInterval(20ms);
        connect(&answer, &QTimer::timeout, this, [&]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) {
                return;
            }
            if (!sawQuestion) {
                sawQuestion = true;
                sinceShown.start();
                return;
            }
            if (sinceShown.elapsed() < TBuffer::csmServerWrapFlushDelayMs * 3) {
                return;
            }
            heldDuringQuestion = model->buffer.mServerWrapPendingLine == heldLine && lastLineHolding(model->buffer, heldLine) < 0;
            answer.stop();
            if (auto* cancel = box->button(QMessageBox::Cancel)) {
                cancel->click();
            } else {
                box->reject();
            }
        });
        answer.start();

        QVERIFY2(!host->requestClose(), "Cancelling the save question did not keep the profile open.");
        QVERIFY2(sawQuestion, "The close did not ask whether to save the profile.");
        QVERIFY2(heldDuringQuestion, "The held line was committed while the save question was up.");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return lastLineHolding(model->buffer, heldLine) >= 0;
                         },
                         3s),
                 "The held line was never committed after the close was cancelled.");
        destroyTheView(host);
    }

    // A line the game sends while the question is up is held all the same.
    void test_aLineHeldWhileTheSaveQuestionIsUpStaysHeld()
    {
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;
        host->mFORCE_SAVE_ON_EXIT = false;

        const QString heldLine = QString(64, QChar('u')) + qsl(" kappa");
        TConsoleModel* model = &host->mainConsoleModel();
        QElapsedTimer sinceSent;
        QElapsedTimer sinceHeld;
        bool heldDuringQuestion = false;
        QTimer answer;
        answer.setInterval(20ms);
        connect(&answer, &QTimer::timeout, this, [&]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) {
                return;
            }
            if (!sinceSent.isValid()) {
                sinceSent.start();
                mpServer->sendRaw(heldLine.toUtf8() + "\n");
                return;
            }
            if (!sinceHeld.isValid() && model->buffer.mServerWrapPendingLine == heldLine) {
                sinceHeld.start();
            }
            if (sinceHeld.isValid() ? sinceHeld.elapsed() < TBuffer::csmServerWrapFlushDelayMs * 3 : sinceSent.elapsed() < 3000) {
                return;
            }
            heldDuringQuestion = sinceHeld.isValid() && model->buffer.mServerWrapPendingLine == heldLine && lastLineHolding(model->buffer, heldLine) < 0;
            answer.stop();
            if (auto* cancel = box->button(QMessageBox::Cancel)) {
                cancel->click();
            } else {
                box->reject();
            }
        });
        answer.start();

        QVERIFY2(!host->requestClose(), "Cancelling the save question did not keep the profile open.");
        QVERIFY2(sinceSent.isValid(), "The close did not ask whether to save the profile.");
        QVERIFY2(sinceHeld.isValid(), "The full-width line sent during the question was not held back for a continuation.");
        QVERIFY2(heldDuringQuestion, "The line held during the save question was committed while it was still up.");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return lastLineHolding(model->buffer, heldLine) >= 0;
                         },
                         3s),
                 "The held line was never committed after the close was cancelled.");
        destroyTheView(host);
    }

    // The close going ahead drops the held line, and its triggers do not run
    // while the player is still being asked.
    void test_aHeldServerWrappedLineIsDroppedWhenTheSaveQuestionIsAnsweredNo()
    {
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;
        host->mFORCE_SAVE_ON_EXIT = false;
        runLua(host, qsl("heldTriggerRan = 'no'\ntempRegexTrigger('^t+ theta$', [[heldTriggerRan = 'yes']])\n"));

        const QString heldLine = QString(64, QChar('t')) + qsl(" theta");
        TConsoleModel* model = &host->mainConsoleModel();
        mpServer->sendRaw(heldLine.toUtf8() + "\n");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return model->buffer.mServerWrapPendingLine == heldLine;
                         },
                         3s),
                 "The full-width line was not held back for a continuation.");

        bool heldDuringQuestion = false;
        QString triggerDuringQuestion;
        QElapsedTimer sinceShown;
        QTimer answer;
        answer.setInterval(20ms);
        connect(&answer, &QTimer::timeout, this, [&]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) {
                return;
            }
            if (!sinceShown.isValid()) {
                sinceShown.start();
                return;
            }
            if (sinceShown.elapsed() < TBuffer::csmServerWrapFlushDelayMs * 3) {
                return;
            }
            heldDuringQuestion = model->buffer.mServerWrapPendingLine == heldLine && lastLineHolding(model->buffer, heldLine) < 0;
            triggerDuringQuestion = luaGlobalString(host, "heldTriggerRan");
            answer.stop();
            if (auto* no = box->button(QMessageBox::No)) {
                no->click();
            } else {
                box->reject();
            }
        });
        answer.start();

        QVERIFY2(host->requestClose(), "Answering No to the save question did not close the profile.");
        QVERIFY2(sinceShown.isValid(), "The close did not ask whether to save the profile.");
        QVERIFY2(heldDuringQuestion, "The held line was committed while the save question was up.");
        QCOMPARE(triggerDuringQuestion, qsl("no"));
        QTest::qWait(TBuffer::csmServerWrapFlushDelayMs * 3);
        QVERIFY2(lastLineHolding(model->buffer, heldLine) < 0, "The held line was committed although the close went ahead.");
    }

    // A line held by something other than the game has no posting timer behind
    // it, so only the flush timer coming back after Cancel commits it.
    void test_aHeldPrintedLineIsCommittedOnceTheSaveQuestionIsCancelled()
    {
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;
        host->mFORCE_SAVE_ON_EXIT = false;
        QTest::qWait(500ms);

        const QString heldLine = QString(64, QChar('p')) + qsl(" iota");
        TConsoleModel* model = &host->mainConsoleModel();
        std::string data = heldLine.toStdString() + "\n";
        host->printOnDisplay(data, true);
        QCOMPARE(model->buffer.mServerWrapPendingLine, heldLine);

        bool heldDuringQuestion = false;
        QElapsedTimer sinceShown;
        QTimer answer;
        answer.setInterval(20ms);
        connect(&answer, &QTimer::timeout, this, [&]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) {
                return;
            }
            if (!sinceShown.isValid()) {
                sinceShown.start();
                return;
            }
            if (sinceShown.elapsed() < TBuffer::csmServerWrapFlushDelayMs * 3) {
                return;
            }
            heldDuringQuestion = model->buffer.mServerWrapPendingLine == heldLine && lastLineHolding(model->buffer, heldLine) < 0;
            answer.stop();
            if (auto* cancel = box->button(QMessageBox::Cancel)) {
                cancel->click();
            } else {
                box->reject();
            }
        });
        answer.start();

        QVERIFY2(!host->requestClose(), "Cancelling the save question did not keep the profile open.");
        QVERIFY2(sinceShown.isValid(), "The close did not ask whether to save the profile.");
        QVERIFY2(heldDuringQuestion, "The held line was committed while the save question was up.");
        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return lastLineHolding(model->buffer, heldLine) >= 0;
                         },
                         TBuffer::csmServerWrapFlushDelayMs * 3),
                 "The held line was not committed once the close was cancelled.");
        destroyTheView(host);
    }

    // With no line held, a prompt the game sends while the question is up is
    // shown, and its triggers run, as at any other time.
    void test_aPromptSentWhileTheSaveQuestionIsUpIsShown()
    {
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        host->mFORCE_SAVE_ON_EXIT = false;
        runLua(host, qsl("questionPrompt = 'no'\ntempRegexTrigger('^HP:100>', [[questionPrompt = 'yes']])\n"));
        QTest::qWait(500ms);

        bool shownDuringQuestion = false;
        QElapsedTimer sinceShown;
        QTimer answer;
        answer.setInterval(20ms);
        connect(&answer, &QTimer::timeout, this, [&]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) {
                return;
            }
            if (!sinceShown.isValid()) {
                sinceShown.start();
                mpServer->sendRaw("HP:100> ");
                return;
            }
            shownDuringQuestion = luaGlobalString(host, "questionPrompt") == qsl("yes");
            if (!shownDuringQuestion && sinceShown.elapsed() < 3000) {
                return;
            }
            answer.stop();
            if (auto* cancel = box->button(QMessageBox::Cancel)) {
                cancel->click();
            } else {
                box->reject();
            }
        });
        answer.start();

        QVERIFY2(!host->requestClose(), "Cancelling the save question did not keep the profile open.");
        QVERIFY2(sinceShown.isValid(), "The close did not ask whether to save the profile.");
        QVERIFY2(shownDuringQuestion, "A prompt sent while the save question was up was not shown until it went away.");
        destroyTheView(host);
    }

    // A forced close asks nothing but waits for the save, running the event
    // loop meanwhile; the flush timer must not commit the held line then.
    void test_aHeldServerWrappedLineIsDroppedByAForcedClose()
    {
        mpServer->setSendsWelcome(false);
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;
        QPointer<TMainConsole> console = host->mainConsoleView();
        // Before the line is held: this runs the event loop
        host->forceClose();

        const QString heldLine = QString(64, QChar('f')) + qsl(" kappa");
        TConsoleModel* model = &host->mainConsoleModel();
        std::string data = heldLine.toStdString() + "\n";
        model->buffer.translateToPlainText(data, true);
        QCOMPARE(model->buffer.mServerWrapPendingLine, heldLine);
        // Due by the first pass of the save wait's event loop
        host->mServerWrapFlushTimer.setInterval(1ms);

        QVERIFY2(host->requestClose(), "The forced close was refused.");
        QVERIFY2(QTest::qWaitFor(
                         [&console]() {
                             return console.isNull();
                         },
                         5s),
                 "The main console view was not destroyed by closing the profile.");
        QTest::qWait(TBuffer::csmServerWrapFlushDelayMs * 3);
        QVERIFY2(lastLineHolding(model->buffer, heldLine) < 0, "The held line was committed while the forced close waited for the save.");
    }

    // A line held after the close starts the flush timer again, and is
    // dropped all the same.
    void test_aLineHeldAfterTheProfileClosedIsDropped()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;

        const QString lateLine = QString(64, QChar('w')) + qsl(" delta");
        std::string data = lateLine.toStdString() + "\n";
        model->buffer.translateToPlainText(data, true);
        QCOMPARE(model->buffer.mServerWrapPendingLine, lateLine);
        QVERIFY2(host->mServerWrapFlushTimer.isActive(), "Holding a line back after the close did not start the flush timer, so the assertion below cannot fail.");
        QVERIFY2(QTest::qWaitFor(
                         [host]() {
                             return !host->mServerWrapFlushTimer.isActive();
                         },
                         5s),
                 "The flush timer never fired.");
        QTest::qWait(100ms);
        QVERIFY2(lastLineHolding(model->buffer, lateLine) < 0, "A line held after the close was committed on a closed profile.");
    }

    // The OSC 8 documentation examples are injected into the main console's
    // buffer by the trigger phrase, which is swallowed rather than displayed.
    // None of that needs a view, and it must not reach for one.
    void test_osc8DocsInjectionWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        const QString phrase = qsl("!osc8-docs");
        model->buffer.appendLine(phrase, 0, phrase.size(), QColorConstants::LightGray, QColorConstants::Black, TChar::None, 0);

        const QString bufferText = joinedBuffer(model->buffer);
        QVERIFY2(!bufferText.contains(phrase), "The OSC 8 trigger phrase was displayed instead of being swallowed.");
        QVERIFY2(bufferText.contains(qsl("OSC 8 Hyperlink Examples")), "The OSC 8 documentation examples were not injected into the view-less buffer.");
    }

    // The OSC 8 hyperlink managers are the model's, so the translation has to
    // reach them through the model rather than through the view, or a link
    // arriving while there is no view is left unmanaged.
    void test_osc8LinkStateReachesTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        host->mEnableOSC8Hyperlinks = true;

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        std::string preset = "\x1b]8;;preset:modelpreset?config={\"style\":{\"color\":\"red\"}}\x1b\\";
        model->buffer.translateToPlainText(preset, true);
        QVERIFY2(model->mHyperlinkCompactManager.hasPreset(qsl("modelpreset")), "The preset the server defined never reached the model's compact manager.");

        // A reveal link starts concealed, and only its visibility manager can
        // say so - an unregistered one is written out as plain text.
        std::string link =
                "OSCMODEL(\x1b]8;;send:osc8model?config={\"visibility\":{\"action\":\"reveal\",\"delay\":600000},\"selection\":{\"group\":\"modelgroup\",\"value\":\"modelvalue\",\"selected\":true}}"
                "\x1b\\HIDDENWORD\x1b]8;;\x1b\\)OSCMODEL\n";
        model->buffer.translateToPlainText(link, true);
        const int line = model->buffer.getLastLineNumber() - 1;
        QVERIFY2(line >= 0 && model->buffer.line(line).startsWith(qsl("OSCMODEL(")), "The line carrying the link never reached the model's buffer.");
        QCOMPARE(model->buffer.line(line), qsl("OSCMODEL(          )OSCMODEL"));
        QVERIFY2(!model->mHyperlinkVisibilityManager.trackedLinkIds().isEmpty(), "The link was never registered with the model's visibility manager.");
        QVERIFY2(model->mHyperlinkSelectionManager.isSelected(qsl("modelgroup"), qsl("modelvalue")), "The link's selection never reached the model's selection manager.");
    }

    // The format a short line is padded with and the background an HTML export
    // falls back to are the model's, so neither needs a view to be right.
    void test_paddingAndHtmlBackgroundComeFromTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        const QColor background{12, 34, 56};
        host->mBgColor = background;
        host->refreshMainConsoleColors();
        const int line = appendModelLine(model->buffer, qsl("padded"));
        QVERIFY2(model->buffer.bufferToHtml(true, line).contains(qsl("background: #0c2238;")), "The HTML timestamp does not take the model's background.");

        const QColor paddingFg{1, 2, 3};
        model->mFormatCurrent.setColors(paddingFg, background);
        const int lineLength = model->buffer.line(line).size();
        QPoint beyondTheEnd(lineLength + 3, line);
        QVERIFY(model->buffer.insertInLine(beyondTheEnd, qsl("X"), TChar(QColorConstants::White, QColorConstants::Black)));
        QCOMPARE(model->buffer.buffer.at(line).at(lineLength).foreground(), paddingFg);
    }

    // The HTML log and Copy as HTML escape '&' as well as '<' and '>', so text
    // that already looks like an entity reads in a browser as the game sent it.
    void test_htmlExportEscapesAmpersands()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        TConsoleModel* model = &host->mainConsoleModel();
        const int line = appendModelLine(model->buffer, qsl("Tom & Jerry: &amp; and &lt;3 <b>"));
        const QString html = model->buffer.bufferToHtml(false, line);
        QVERIFY2(html.contains(qsl("Tom &amp; Jerry: &amp;amp; and &amp;lt;3 &lt;b&gt;")), qPrintable(html));
    }

    // An <OSC>R palette reset re-seeds the format that pads lines and fills
    // cuts from the profile's colours, with a view or without one.
    void test_paletteResetReseedsTheCurrentFormatWithAndWithoutAView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();
        const QColor staleFg{1, 2, 3};
        const QColor staleBg{4, 5, 6};
        QVERIFY2(host->mFgColor != staleFg && host->mBgColor != staleBg, "The profile already uses the stale colours, so the assertions cannot fail.");
        host->setMayRedefineColors(true);

        model->mFormatCurrent.setColors(staleFg, staleBg);
        std::string reset = "\x1b]R\x07";
        model->buffer.translateToPlainText(reset, true);
        QCOMPARE(model->mFormatCurrent.foreground(), host->mFgColor);
        QCOMPARE(model->mFormatCurrent.background(), host->mBgColor);

        destroyTheView(host);
        model->mFormatCurrent.setColors(staleFg, staleBg);
        reset = "\x1b]R\x07";
        model->buffer.translateToPlainText(reset, true);
        QCOMPARE(model->mFormatCurrent.foreground(), host->mFgColor);
        QCOMPARE(model->mFormatCurrent.background(), host->mBgColor);
    }

    // The log file, its stream and the on/off flag are core model state, so the
    // announcement and the log button are all a logging change still needs this
    // view for. TConsoleModel raises both through Host and TMainConsole acts on
    // them; the announcement has to carry the file that was actually opened.
    void test_loggingChangeIsAnnouncedByTheView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        QPointer<TMainConsole> console = host->mainConsoleView();
        // Through TMainConsole::tr() rather than the English literal, so the
        // assertions hold whatever interface language the run picks up.
        const QString offerToStart = TMainConsole::tr("Start logging game output to log file.");
        const QString offerToStop = TMainConsole::tr("Stop logging game output to log file.");
        const QString startAnnouncement = TMainConsole::tr("Logging has started. Log file is %1");
        const QString stopAnnouncement = TMainConsole::tr("Logging has been stopped. Log file is %1");
        // The sentinel is what makes logging resume at the next launch
        // (Host::startSavedLogging()), so it has to appear and disappear with the log.
        const QString sentinel = MudletApp::getMudletPath(enums::profileDataItemPath, host->getName(), qsl("autolog"));
        QVERIFY2(console->logButton->toolTip().contains(offerToStart), "The log button does not offer to start logging before one has been started.");

        // Through the toolbar button rather than toggleLogging() directly: that
        // is the path asking for the announcement, TConsole::slot_toggleLogging.
        console->logButton->click();
        QVERIFY2(host->mainConsoleModel().mLogToLogFile, "Clicking the log button did not start a log.");
        const QString logFileName = host->mainConsoleModel().mLogFileName;
        QVERIFY2(QFile::exists(sentinel), "Starting a log left no autolog sentinel, so logging would not resume next launch.");
        QVERIFY2(consoleTextContains(startAnnouncement.arg(logFileName)), "Starting a log was not announced on the console.");
        QVERIFY2(console->logButton->toolTip().contains(offerToStop), "The log button still offers to start logging while a log is running.");

        // A user window's own text must not be interleaved into the game log -
        // TBuffer::log() runs for every buffer and only the main one may write.
        runLua(host, qsl("openUserWindow('logSpy')\n"));
        auto* subConsole = console->subConsoleWidget(qsl("logSpy"));
        QVERIFY2(subConsole, "The user window was not created.");
        // Two lines, because log() holds each one back until the next commits:
        // with only one the leak would still be sitting in the sub-console
        // buffer's deferred slot when logging stopped.
        appendModelLine(subConsole->buffer, qsl("user-window-only-text"));
        appendModelLine(subConsole->buffer, qsl("user-window-second-line"));
        appendModelLine(host->mainConsoleModel().buffer, qsl("main-console-logged-text"));

        console->logButton->click();
        QVERIFY2(!host->mainConsoleModel().mLogToLogFile, "Clicking the log button again did not stop the log.");
        QVERIFY2(!QFile::exists(sentinel), "Stopping a log left the autolog sentinel behind, so logging would resume unasked.");
        QVERIFY2(consoleTextContains(stopAnnouncement.arg(logFileName)), "Stopping a log was not announced on the console.");
        QVERIFY2(console->logButton->toolTip().contains(offerToStart), "The log button does not offer to start logging again once the log has stopped.");

        const QString contents = readFile(logFileName);
        QVERIFY2(!contents.isEmpty(), "The log file that was closed is not readable.");
        QVERIFY2(contents.contains(qsl("main-console-logged-text")), "The main console's line never reached the log file.");
        QVERIFY2(!contents.contains(qsl("user-window-only-text")), "A user window's own text was written into the game log.");
        QVERIFY2(!contents.contains(qsl("user-window-second-line")), "A user window's own text was written into the game log.");
        // The announcements are printed on the console on purpose either side
        // of the logging flag, so neither may end up in the file itself.
        // Whitespace-insensitive, because the console wraps a line this long
        // and the log records it wrapped - a plain contains() would miss it and
        // pass for the wrong reason.
        QVERIFY2(!logTextContains(contents, startAnnouncement.arg(logFileName)), "The start announcement was logged into the file it announced.");
        QVERIFY2(!logTextContains(contents, stopAnnouncement.arg(logFileName)), "The stop announcement was logged into the file it closed.");

        QFile::remove(logFileName);
    }

    // The point of moving the whole lifecycle rather than the stream alone: a
    // profile with no view has to be able to *start* a log, write to it and
    // stop it. Every step here runs against the model with the widget gone.
    void test_loggingRunsWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        // false = no announcement, the way startLogging() calls it from Lua
        model->toggleLogging(false);
        QVERIFY2(model->mLogToLogFile, "A view-less profile could not start a log.");
        const QString logFileName = model->mLogFileName;
        QVERIFY2(!logFileName.isEmpty(), "Starting a view-less log named no file.");
        QVERIFY2(QFile::exists(logFileName), "Starting a view-less log opened no file.");

        // append() logs the line it completes, so this is the ordinary per-line
        // path rather than a direct poke at TBuffer::log().
        appendModelLine(model->buffer, qsl("view-less-logged-line"));
        model->buffer.appendLog(qsl("view-less-appended-text\n"));

        model->toggleLogging(false);
        QVERIFY2(!model->mLogToLogFile, "A view-less profile could not stop its log.");
        QVERIFY2(!model->mLogFile.isOpen(), "Stopping a view-less log left its file open.");

        const QString contents = readFile(logFileName);
        QVERIFY2(!contents.isEmpty(), "The view-less log file is not readable.");
        // The literal half of the format string, so the assertion survives a
        // translated run: "'Log session starting at 'hh:mm..." -> the quoted run.
        QVERIFY2(contents.contains(QCoreApplication::translate("TMainConsole", "'Log session starting at 'hh:mm:ss' on 'dddd', 'd' 'MMMM' 'yyyy'.").section(QChar('\''), 1, 1)),
                 "The view-less log has no session-start banner.");
        QVERIFY2(contents.contains(QCoreApplication::translate("TMainConsole", "'Log session ending at 'hh:mm:ss' on 'dddd', 'd' 'MMMM' 'yyyy'.").section(QChar('\''), 1, 1)),
                 "The view-less log has no session-end banner, so the session was never closed off.");
        QVERIFY2(contents.contains(qsl("view-less-appended-text")), "appendLog() never reached the view-less log file.");
        // The most recent line is held back for duplicate detection and only
        // written out as logging stops, so finding it proves the view-less stop
        // flushed as well as the view-less writes landing.
        QVERIFY2(contents.contains(qsl("view-less-logged-line")), "The line the view-less buffer logged never reached the log file.");

        // The deferred-logging state is the buffer's own, so it has to be
        // cleared whatever the log did - otherwise a later session replays the
        // last line of this one.
        model->buffer.lastTextToLog = qsl("still pending once the session ended\n");
        model->buffer.lastLoggedFromLine = 3;
        model->buffer.lastloggedToLine = 4;
        model->buffer.logRemainingOutput();
        QVERIFY2(model->buffer.lastTextToLog.isEmpty(), "logRemainingOutput() left its pending line behind for a later session to replay.");
        QCOMPARE(model->buffer.lastLoggedFromLine, -1);
        QCOMPARE(model->buffer.lastloggedToLine, -1);

        QFile::remove(logFileName);
    }

    // Lines are flushed once per pass of the event loop rather than one by
    // one, so a reader tailing the file must still see them without logging
    // having to stop first.
    void test_loggedLinesReachTheFileWhileLogging()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        TConsoleModel& model = host->mainConsoleModel();

        model.toggleLogging(false);
        QVERIFY2(model.mLogToLogFile, "Could not start a log.");
        const QString logFileName = model.mLogFileName;
        auto stopLogging = qScopeGuard([&model, &logFileName] {
            if (model.mLogToLogFile) {
                model.toggleLogging(false);
            }
            QFile::remove(logFileName);
        });

        appendModelLine(model.buffer, qsl("logged-while-running-one"));
        appendModelLine(model.buffer, qsl("logged-while-running-two"));
        // Held back for duplicate detection, so this one only lets the second
        // line out of the deferred slot.
        appendModelLine(model.buffer, qsl("logged-while-running-three"));

        QVERIFY2(!readFile(logFileName).contains(qsl("logged-while-running-two")), "A logged line was flushed on its own, before the event loop ran.");
        QTRY_VERIFY2(readFile(logFileName).contains(qsl("logged-while-running-two")), "Logged lines never reached the file while the log was still running.");
        QVERIFY2(model.mLogToLogFile, "The log stopped on its own.");
        QVERIFY2(readFile(logFileName).contains(qsl("logged-while-running-one")), "The first logged line never reached the file.");
    }

    // rgb(22,22,22) is the colour the console's own background replaced (#9419)
    void test_htmlLogTimestampTakesTheConsoleBackground()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QColor background{12, 34, 56};
        QVERIFY2(background != QColorConstants::Black, "The colour under test is the default background, which cannot tell a hardcoded colour apart.");
        host->mBgColor = background;
        host->refreshMainConsoleColors();
        QCOMPARE(host->mainConsoleView()->getConsoleBgColor(), background);
        host->mIsNextLogFileInHtmlFormat = true;
        host->mIsLoggingTimestamps = true;

        auto& model = host->mainConsoleModel();
        model.toggleLogging(false);
        QVERIFY2(model.mLogToLogFile, "The log the timestamp colour is read back from never started.");
        const QString logFileName = model.mLogFileName;

        appendModelLine(model.buffer, qsl("timestamped-line"));
        model.toggleLogging(false);

        const QString contents = readFile(logFileName);
        QVERIFY2(contents.contains(qsl("timestamped-line")), "The logged line never reached the HTML log file.");
        // The timestamp's background is written in #rrggbb form, the text's in
        // rgb() form, so this cannot match a span of ordinary text.
        QVERIFY2(contents.contains(qsl("background: #0c2238;")), "The HTML log's timestamp does not use the console's background colour.");
        QVERIFY2(!contents.contains(qsl("rgb(22,22,22)")), "The HTML log's timestamp still carries the hardcoded background colour.");

        QFile::remove(logFileName);
    }

    void test_profileLoadFillsTheModelColoursWithNoView()
    {
        pinTheFixtureColoursAreNotTheDefaults();
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, mColourHostname);
        QVERIFY2(QDir().mkpath(saveFolder), "Could not create the seeded profile's save directory.");
        const QString savePath = qsl("%1profileColours.xml").arg(saveFolder);
        writeProfileColourSave(savePath);
        // loadProfile() reports a profile with no save at all as loaded fine, so
        // a save that never landed would read as a bare colour mismatch below:
        QVERIFY2(QFileInfo(savePath).size() > 0, "The seeded profile save is missing or empty.");

        Host* host = mudlet::self()->loadProfile(mColourHostname, false);
        QVERIFY2(host, "The seeded profile was not loaded.");
        QVERIFY2(host->mProfileLoadError.isEmpty(), qPrintable(qsl("Reading the seeded profile save failed: %1").arg(host->mProfileLoadError)));
        QVERIFY2(!host->mainConsoleView(), "loadProfile() built a view, so this no longer tests the view-less path.");
        QCOMPARE(host->mFgColor, mProfileFgColor);
        QCOMPARE(host->mBgColor, mProfileBgColor);

        TConsoleModel& model = host->mainConsoleModel();
        QCOMPARE(model.mFgColor, mProfileFgColor);
        QCOMPARE(model.mBgColor, mProfileBgColor);

        // The buffer's own copy of the pair is what unstyled text is stamped
        // with, so the load has to have landed that too:
        std::string plainText = "ProfileColour plain\n";
        model.buffer.translateToPlainText(plainText, true);
        const int plainLine = model.buffer.getLastLineNumber() - 1;
        QVERIFY2(plainLine >= 0, "The plain text never reached the view-less buffer.");
        QCOMPARE(model.buffer.line(plainLine), qsl("ProfileColour plain"));
        QCOMPARE(model.buffer.buffer.at(plainLine).at(0).foreground(), mProfileFgColor);
    }

    // The trigger is made before the colours change on purpose - a colour
    // pattern also snapshots the colour it was built with, and one made
    // afterwards would match on that snapshot whatever the model held.
    void test_colourTriggerMatchesTheProfileColoursWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        // matches[1] rather than line, so a match elsewhere on the line cannot
        // satisfy the assertions. The long bracket has to be levelled: plain
        // [[ ]] would end at the first ]] inside matches[1].
        runLua(host,
               qsl("colourTriggerHit = 'none'\n"
                   "tempAnsiColorTrigger(%1, %2, [==[colourTriggerHit = matches[1]]==])\n")
                       .arg(QString::number(TTrigger::scmDefault), QString::number(TTrigger::scmIgnored)));

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        // Closing the profile emergency-stops the trigger engine, which a
        // profile that simply never had a view would not do:
        host->reenableAllTriggers();

        // Magenta is not the default yet, so this line must not match - which is
        // what proves the match below turns on the model rather than on the
        // pattern's snapshot:
        QCOMPARE(model->mFgColor, QColorConstants::LightGray);
        const int staleLine = appendModelLine(model->buffer, qsl("ProfileColour before"), mProfileFgColor, mProfileBgColor);
        host->runTriggers(staleLine);
        QCOMPARE(luaGlobalString(host, "colourTriggerHit"), qsl("none"));

        importProfileColours(host);
        QCOMPARE(model->mFgColor, mProfileFgColor);

        const int fedLine = appendModelLine(model->buffer, qsl("ProfileColour delta"), mProfileFgColor, mProfileBgColor);
        host->runTriggers(fedLine);

        QCOMPARE(luaGlobalString(host, "colourTriggerHit"), qsl("ProfileColour delta"));
    }

    // Driven both ways, so the model is shown to track the restyle rather than
    // to have been set once.
    void test_restylingTheViewKeepsTheModelColoursInStep()
    {
        pinTheFixtureColoursAreNotTheDefaults();
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        QCOMPARE(host->mainConsoleModel().mFgColor, QColorConstants::LightGray);
        QCOMPARE(host->mainConsoleModel().mBgColor, QColorConstants::Black);

        host->mFgColor = mProfileFgColor;
        host->mBgColor = mProfileBgColor;
        host->mainConsoleView()->changeColors();

        QCOMPARE(host->mainConsoleModel().mFgColor, mProfileFgColor);
        QCOMPARE(host->mainConsoleModel().mBgColor, mProfileBgColor);

        host->mFgColor = QColorConstants::LightGray;
        host->mBgColor = QColorConstants::Black;
        host->mainConsoleView()->changeColors();

        QCOMPARE(host->mainConsoleModel().mFgColor, QColorConstants::LightGray);
        QCOMPARE(host->mainConsoleModel().mBgColor, QColorConstants::Black);
    }

    // The same XML arrives as a package import into a live profile, and there
    // the model on its own is not enough - the view has to be restyled with it,
    // or the console keeps painting the old background behind the panes.
    void test_importingColoursIntoALiveProfileRestylesTheView()
    {
        pinTheFixtureColoursAreNotTheDefaults();
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        QVERIFY2(!host->mainConsoleView()->mBgImageMode, "A background image is set, so the console is not styled by colour here.");

        const QString expectedBackground = qsl("rgba(%1,%2,%3,%4)").arg(mProfileBgColor.red()).arg(mProfileBgColor.green()).arg(mProfileBgColor.blue()).arg(mProfileBgColor.alpha());
        QVERIFY2(!host->mainConsoleView()->mpMainDisplay->styleSheet().contains(expectedBackground), "The console already carries the imported background, so the assertion below cannot fail.");

        importProfileColours(host);

        QCOMPARE(host->mainConsoleModel().mBgColor, mProfileBgColor);
        QVERIFY2(host->mainConsoleView()->mpMainDisplay->styleSheet().contains(expectedBackground),
                 qPrintable(qsl("The console was not restyled by the import: %1").arg(host->mainConsoleView()->mpMainDisplay->styleSheet())));
        // changeColors() leaves the buffer's copy of the colours to
        // refreshMainConsoleColors(), so this walks that hand-off with a view
        // present:
        QCOMPARE(plainStamp(host->mainConsoleModel().buffer).background(), mProfileBgColor);
    }

    // The server can redefine the sixteen ANSI colours (<OSC>P) and reset them
    // again (<OSC>R), and the buffer stamps text from its own copy of them
    // rather than from the Host's - so both paths have to refresh that copy
    // whether or not there is a console to refresh it.
    void test_ansiPaletteRedefinitionReachesTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        const QColor redefinedRed(0x12, 0x34, 0x56);
        QVERIFY2(host->mRed != redefinedRed, "The profile's red is already the redefined one, so the assertions on it cannot fail.");
        QCOMPARE(ansiRedStamp(model->buffer), QColor(QColorConstants::DarkRed));

        // <OSC>P<colour number><RRGGBB><BEL> - the xterm palette redefinition,
        // hex throughout, so this makes colour 1 (red) #123456
        std::string refused = "\x1b]P1123456\x07";
        model->buffer.translateToPlainText(refused, true);
        QVERIFY2(host->mRed != redefinedRed, "A server redefined the palette although the profile forbids it.");

        host->setMayRedefineColors(true);
        std::string redefine = "\x1b]P1123456\x07";
        model->buffer.translateToPlainText(redefine, true);
        QCOMPARE(host->mRed, redefinedRed);
        QCOMPARE(ansiRedStamp(model->buffer), redefinedRed);

        std::string reset = "\x1b]R\x07";
        model->buffer.translateToPlainText(reset, true);
        QCOMPARE(host->mRed, QColor(QColorConstants::DarkRed));
        QCOMPARE(ansiRedStamp(model->buffer), QColor(QColorConstants::DarkRed));
    }

    // setBackgroundColor with no window name targets the main console: it
    // writes the profile's background itself and leaves the view to carry that
    // into the model. This pins that the model and the buffer's copy of the
    // colours still get it when there is no view to route it through.
    void test_scriptedBackgroundColourReachesTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        const QColor scriptedBackground(0x11, 0x22, 0x33);
        QVERIFY2(host->mBgColor != scriptedBackground, "The profile already carries the scripted background, so the assertions below cannot fail.");

        runLua(host, qsl("setBackgroundColor(0x11, 0x22, 0x33)"));

        QCOMPARE(host->mBgColor, scriptedBackground);
        QCOMPARE(model->mBgColor, scriptedBackground);
        QCOMPARE(plainStamp(model->buffer).background(), scriptedBackground);
    }

    // A profile is loaded and saved before it has a view, so the name of the
    // system spell dictionary it chose has to make the whole round trip through
    // Host - a save that reaches into the main console widget for it dereferences
    // a null pointer here.
    void test_spellDictionaryRoundTripsWithNoView()
    {
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, mSpellHostname);
        QVERIFY2(QDir().mkpath(saveFolder), "Could not create the seeded profile's save directory.");
        const QString savePath = qsl("%1profileSpellDic.xml").arg(saveFolder);
        writeProfileSave(savePath, qsl("      <mSpellDic>%1</mSpellDic>\n").arg(mProfileSpellDic));
        // loadProfile() reports a profile with no save at all as loaded fine, so
        // a save that never landed would read as a bare dictionary mismatch below:
        QVERIFY2(QFileInfo(savePath).size() > 0, "The seeded profile save is missing or empty.");

        Host* host = mudlet::self()->loadProfile(mSpellHostname, false);
        QVERIFY2(host, "The seeded profile was not loaded.");
        QVERIFY2(host->mProfileLoadError.isEmpty(), qPrintable(qsl("Reading the seeded profile save failed: %1").arg(host->mProfileLoadError)));
        QVERIFY2(!host->mainConsoleView(), "loadProfile() built a view, so this no longer tests the view-less path.");
        QCOMPARE(host->getSpellDic(), mProfileSpellDic);

        const auto [xml, saveError] = savedProfileXml(host);
        QVERIFY2(!xml.isEmpty(), qPrintable(qsl("Saving the view-less profile produced nothing: %1").arg(saveError)));
        QVERIFY2(xml.contains(qsl("<mSpellDic>%1</mSpellDic>").arg(mProfileSpellDic)),
                 qPrintable(qsl("The view-less profile save did not carry the spell dictionary \"%1\" back out.").arg(mProfileSpellDic)));
    }

    // The same read the other way round: with nothing chosen the member is empty,
    // so the save has to go through getSpellDic() to keep naming a dictionary at
    // all.
    void test_spellDictionarySaveKeepsTheStartingDictionary()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        // Spelled out rather than read back from getSpellDic(), which is the
        // expression under test: a fallback quietly changed to some other
        // non-empty value has to redden this, not follow it. A profile made
        // moments ago in this test's own config directory has picked nothing.
#if defined(Q_OS_OPENBSD)
        const QString startingDictionary = qsl("en-GB");
#else
        const QString startingDictionary = qsl("en_US");
#endif
        QCOMPARE(host->getSpellDic(), startingDictionary);

        const auto [xml, saveError] = savedProfileXml(host);
        QVERIFY2(!xml.isEmpty(), qPrintable(qsl("Saving the profile produced nothing: %1").arg(saveError)));
        QVERIFY2(xml.contains(qsl("<mSpellDic>%1</mSpellDic>").arg(startingDictionary)),
                 qPrintable(qsl("The profile save did not carry the starting spell dictionary \"%1\".").arg(startingDictionary)));
    }

    // Saving the name is only half the wire: Host owning it is worth nothing
    // unless something carries it into a Hunspell handle. Both directions are
    // driven here - the handle the profile's spell checker builds for itself,
    // and the reload Host::setSpellDic() has to push into a built one.
    void test_choosingADictionaryReachesTheSpellChecker()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        // A dictionary with no files is not loaded at all, so the reload shows as
        // the starting one going away - which needs it to have been loaded, and
        // a machine without it installed cannot supply that. Asked of the files
        // rather than of the handle, so a dictionary that is there but loads no
        // words is a failure and not a skip.
        const QString startingDictionary = host->getSpellDic();
        const QString folder = MudletApp::getMudletPath(enums::hunspellDictionaryPath, startingDictionary);
        if (!QFileInfo::exists(qsl("%1%2.aff").arg(folder, startingDictionary)) || !QFileInfo::exists(qsl("%1%2.dic").arg(folder, startingDictionary))) {
            QSKIP(qPrintable(qsl("no \"%1\" dictionary is installed here, so a reload cannot be told apart from a failed load").arg(startingDictionary)));
        }

        Hunhandle* handle = host->spellChecker().systemHandle();
        QVERIFY2(handle, "The spell checker built no system dictionary handle for the profile's dictionary.");
        QVERIFY2(Hunspell_spell(handle, "the"), qPrintable(qsl("The installed \"%1\" dictionary loaded no words.").arg(startingDictionary)));
        // Hunspell reports the encoding of what it loaded, so an empty one is a
        // handle that was never given a dictionary to read:
        QVERIFY2(!host->spellChecker().systemCodecName().isEmpty(), "The system dictionary was loaded but its encoding was never read off it.");

        host->setSpellDic(mProfileSpellDic);
        QVERIFY2(!host->spellChecker().systemHandle(), "Choosing a dictionary that does not exist left the previous one loaded, so Host::setSpellDic() never reached the spell checker.");
    }

    // Nothing reads profile.dic until something asks for the dictionary handle,
    // and a profile with no view never runs the warm-up that would. Listing the
    // words has to build it itself, or a script that asks before the profile
    // has spell-checked anything is told the dictionary is empty.
    void test_theWordListReadsTheDictionaryFileItself()
    {
        const QString dictionaryPath = MudletApp::getMudletPath(enums::profileDataItemPath, mSpellHostname, qsl("profile.dic"));
        QVERIFY2(QDir().mkpath(QFileInfo(dictionaryPath).absolutePath()), "Could not create the seeded profile's data directory.");
        // A word twice over and a count that matches neither, so a list that
        // matches below has to have come from a real scan of the file:
        QFile seed(dictionaryPath);
        QVERIFY2(seed.open(QFile::WriteOnly | QFile::Text), qPrintable(qsl("Could not seed \"%1\".").arg(dictionaryPath)));
        QVERIFY(seed.write("3\nfoo\nfoo\nbar") > 0);
        seed.close();

        Host* host = mudlet::self()->loadProfile(mSpellHostname, false);
        QVERIFY2(host, "The seeded profile was not loaded.");
        QVERIFY2(!host->mainConsoleView(), "loadProfile() built a view, which warms the dictionary up and so hides what this tests.");

        runLua(host, qsl("dictionaryList = table.concat(getDictionaryWordList(), ',')\n"));
        QCOMPARE(luaGlobalString(host, "dictionaryList"), qsl("bar,foo"));

        // Reading the file in is also what rewrites the pair of them, so the
        // duplicate and the wrong count are gone and hunspell has its affixes:
        QCOMPARE(readFile(dictionaryPath), qsl("2\nbar\nfoo"));
        QVERIFY2(QFileInfo::exists(MudletApp::getMudletPath(enums::profileDataItemPath, mSpellHostname, qsl("profile.aff"))), "No affix file was written beside the dictionary.");
    }

    void cleanup()
    {
        delete mpServer;
        mpServer = nullptr;
        delete mudlet::self();
        deleteProfileDirectory(mHostname);
        deleteProfileDirectory(mColourHostname);
        deleteProfileDirectory(mSpellHostname);
        deleteProfileDirectory(mViewlessHostname);
        deleteProfileDirectory(mNawsHostname);
        deleteProfileDirectory(mTimeStampHostname);
        deleteProfileDirectory(mWrapHostname);
        deleteProfileDirectory(mAutoLogHostname);
    }

    // Not a spec: Lua cannot delete a command line named "main", and the one left behind changes later specs.
    void test_aSubCommandLineNamedMainLeavesTheMainStyleSheet()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");

        runLua(host, qsl(R"LUA(
setCmdLineStyleSheet("main", "color: rgb(7,8,9);")
createScrollBox("mainNamedHost", 0, 0, 50, 50)
mainNamedCreated = tostring(createCommandLine("mainNamedHost", "main", 0, 0, 50, 20))
mainNamedSheets = getCmdLineStyleSheet() .. "|" .. getCmdLineStyleSheet("main")
)LUA"));
        QCOMPARE(luaGlobalString(host, "mainNamedCreated"), qsl("true"));
        QCOMPARE(luaGlobalString(host, "mainNamedSheets"), qsl("color: rgb(7,8,9);|color: rgb(7,8,9);"));
    }

    // Every one of these Lua functions used to reach through Host::mpConsole
    // without checking it, so calling any of them on a profile whose window had
    // been closed took the whole client down with it. Each has to report that it
    // cannot do what it was asked here, or answer from the main console's model.
    void test_viewOnlyUiFunctionsReportWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        QVERIFY2(!FontManager::availableFonts().isEmpty(), "No font is installed, so setFont() refuses every family before it looks for a console.");
        runLua(host, qsl("setSaveCommandHistory(false)"));
        destroyTheView(host);
        // The key is set the other way before each save, so the save is seen to write it. The view's setting goes on without it.
        const QString key = qsl("CommandLines/SaveHistory/main");
        host->writeProfileIniData(key, qsl("true"));
        QTRY_VERIFY(!host->currentlySavingProfile());
        QVERIFY(std::get<0>(host->saveProfile()));
        QCOMPARE(host->readProfileIniData(key), qsl("false"));
        QTRY_VERIFY(!host->currentlySavingProfile());
        // So the save below is seen to write what the Lua sets
        host->writeProfileIniData(key, qsl("false"));

        runLua(host, qsl(R"LUA(
noViewProblems = {}

-- nil or false plus a reason, which is what a Mudlet Lua function answers when
-- the thing it was handed does not exist
local function expectRefusal(name, ...)
    local first, second = ...
    if first ~= nil and first ~= false then
        table.insert(noViewProblems, name .. ' returned ' .. tostring(first))
    elseif type(second) ~= 'string' or second == '' then
        table.insert(noViewProblems, name .. ' gave no reason')
    end
end

-- functions that answer a plain value rather than reporting a failure
local function expectValue(name, expected, ...)
    local first = ...
    if first ~= expected then
        table.insert(noViewProblems, name .. ' returned ' .. tostring(first) .. ' rather than ' .. tostring(expected))
    end
end

-- how many values a function answers, and the first of them
local function expectAnswer(name, expected, ...)
    local answered = '[' .. select('#', ...) .. ']' .. tostring((...))
    if answered ~= expected then
        table.insert(noViewProblems, name .. ' answered ' .. answered .. ' rather than ' .. expected)
    end
end

-- a family setFont() takes, which it checks for before it looks for a console
local anyFont = next(getAvailableFonts())

-- a command line is a record the null view keeps
expectValue('createCommandLine', true, createCommandLine('noViewCl', 0, 0, 100, 20))
expectValue('deleteCommandLine', true, deleteCommandLine('noViewCl'))
-- and so is a text edit
expectValue('createTextEdit', true, createTextEdit('noViewTe', 0, 0, 100, 20))
expectValue('deleteTextEdit', true, deleteTextEdit('noViewTe'))
expectRefusal('deleteLabel', deleteLabel('noViewLbl'))
expectRefusal('deleteMiniConsole', deleteMiniConsole('noViewMc'))
expectRefusal('deleteScrollBox', deleteScrollBox('noViewSb'))
expectRefusal('getTextEditText', getTextEditText('noViewTe'))
expectRefusal('setTextEditText', setTextEditText('noViewTe', 'x'))
expectRefusal('clearTextEdit', clearTextEdit('noViewTe'))
expectRefusal('setTextEditReadOnly', setTextEditReadOnly('noViewTe', true))
expectRefusal('setTextEditPlaceholder', setTextEditPlaceholder('noViewTe', 'p'))
expectRefusal('setTextEditStyleSheet', setTextEditStyleSheet('noViewTe', ''))
expectRefusal('setTextEditFont', setTextEditFont('noViewTe', 'Courier'))
expectRefusal('setTextEditFontSize', setTextEditFontSize('noViewTe', 10))
expectRefusal('setTextEditTabMovesFocus', setTextEditTabMovesFocus('noViewTe', true))
-- the border colour is the main console model's, so it answers with no view
setBorderColor(1, 2, 3)
expectValue('getBorderColor', 1, getBorderColor())
expectRefusal('getLabelSizeHint', getLabelSizeHint('noViewLbl'))
expectRefusal('getLabelStyleSheet', getLabelStyleSheet('noViewLbl'))
expectRefusal('setLabelStyleSheet', setLabelStyleSheet('noViewLbl', ''))
expectRefusal('getLabelToolTip', getLabelToolTip('noViewLbl'))
expectRefusal('setLabelToolTip', setLabelToolTip('noViewLbl', 't'))
expectRefusal('getLabelAccessibleName', getLabelAccessibleName('noViewLbl'))
expectRefusal('setLabelAccessibleName', setLabelAccessibleName('noViewLbl', 'n'))
expectRefusal('getLabelAccessibleRole', getLabelAccessibleRole('noViewLbl'))
expectRefusal('setLabelAccessibleRole', setLabelAccessibleRole('noViewLbl', 'text'))
expectRefusal('getLabelLiveRegion', getLabelLiveRegion('noViewLbl'))
expectRefusal('setLabelLiveRegion', setLabelLiveRegion('noViewLbl', 'polite'))
expectRefusal('getLabelAccessibleValue', getLabelAccessibleValue('noViewLbl'))
expectRefusal('setLabelAccessibleValue', setLabelAccessibleValue('noViewLbl', 1))
expectRefusal('clearLabelAccessibleValue', clearLabelAccessibleValue('noViewLbl'))
expectRefusal('setLabelCursor', setLabelCursor('noViewLbl', 0))
expectRefusal('setLabelCustomCursor', setLabelCustomCursor('noViewLbl', '/nowhere.png'))
expectRefusal('getLabelText', getLabelText('noViewLbl'))
expectRefusal('startMovie', startMovie('noViewLbl'))
expectRefusal('pauseMovie', pauseMovie('noViewLbl'))
expectRefusal('setMovieFrame', setMovieFrame('noViewLbl', 0))
expectRefusal('setMovieSpeed', setMovieSpeed('noViewLbl', 100))
expectRefusal('scaleMovie', scaleMovie('noViewLbl'))
-- the main command line goes on without its view, its setting written by a save, so it answers as a real one does
expectAnswer('clearCmdLine', '[0]nil', clearCmdLine())
expectValue('getCmdLine', '', getCmdLine())
expectAnswer('printCmdLine', '[0]nil', printCmdLine('main', 'x'))
expectAnswer('appendCmdLine', '[0]nil', appendCmdLine('main', 'y'))
expectValue('getCmdLine after printing', 'xy', getCmdLine())
expectValue('selectCmdLineText', true, selectCmdLineText())
expectAnswer('addCmdLineSuggestion', '[0]nil', addCmdLineSuggestion('main', 'x'))
expectAnswer('removeCmdLineSuggestion', '[0]nil', removeCmdLineSuggestion('main', 'x'))
expectAnswer('clearCmdLineSuggestions', '[0]nil', clearCmdLineSuggestions())
expectAnswer('addCmdLineBlacklist', '[0]nil', addCmdLineBlacklist('main', 'x'))
expectAnswer('removeCmdLineBlacklist', '[0]nil', removeCmdLineBlacklist('main', 'x'))
expectAnswer('clearCmdLineBlacklist', '[0]nil', clearCmdLineBlacklist())
expectValue('addCommandLineMenuEvent', true, addCommandLineMenuEvent('l', 'e'))
expectValue('removeCommandLineMenuEvent', true, removeCommandLineMenuEvent('l'))
expectValue('getSaveCommandHistory', false, getSaveCommandHistory())
expectValue('setSaveCommandHistory', true, setSaveCommandHistory(true))
expectValue('getSaveCommandHistory after setting it', true, getSaveCommandHistory())
expectRefusal('enableCommandLine', enableCommandLine('noViewCl'))
expectRefusal('disableCommandLine', disableCommandLine('noViewCl'))
expectValue('setCmdLineStyleSheet', true, setCmdLineStyleSheet('color: red;'))
expectValue('getCmdLineStyleSheet', 'color: red;', getCmdLineStyleSheet())
expectRefusal('getMousePosition', getMousePosition())
-- the main console is the character grid NAWS reports; a name with no user window has no size of its own
expectValue('getMainWindowSize', 'number', type(getMainWindowSize()))
expectRefusal('getUserWindowSize', getUserWindowSize('noViewUw'))
expectRefusal('getUserWindowTitle', getUserWindowTitle('noViewUw'))
expectRefusal('setUserWindowTitle', setUserWindowTitle('noViewUw', 't'))
expectRefusal('getUserWindowStyleSheet', getUserWindowStyleSheet('noViewUw'))
expectRefusal('setUserWindowStyleSheet', setUserWindowStyleSheet('noViewUw', ''))
-- the main console's scrolling is its model's, so these answer as a real one's do
expectAnswer('enableScrollBar', '[0]nil', enableScrollBar())
expectAnswer('disableScrollBar', '[0]nil', disableScrollBar())
expectAnswer('enableHorizontalScrollBar', '[0]nil', enableHorizontalScrollBar())
expectAnswer('disableHorizontalScrollBar', '[0]nil', disableHorizontalScrollBar())
expectAnswer('getScrollBarVisible', '[1]false', getScrollBarVisible())
-- scrolling is never switched for the main console, by whichever name it is given
expectRefusal('enableScrolling', enableScrolling())
expectRefusal('disableScrolling', disableScrolling())
expectAnswer('scrollingActive', '[1]true', scrollingActive())
expectAnswer('getScroll', '[1]' .. getLastLineNumber('main'), getScroll())
expectAnswer('scrollTo', '[0]nil', scrollTo(1))
expectAnswer('getScroll after scrollTo', '[1]1', getScroll())
expectAnswer('scrollTo end', '[0]nil', scrollTo())
expectAnswer('getScroll after scrollTo end', '[1]' .. getLastLineNumber('main'), getScroll())
expectRefusal('getWindowWrap of a sub-console', getWindowWrap('noViewMc'))
expectRefusal('setWindowWrap of a sub-console', setWindowWrap('noViewMc', 80))
expectRefusal('moveCursor', moveCursor('noViewMc', 0, 0))
expectRefusal('moveCursorEnd', moveCursorEnd('noViewMc'))
expectRefusal('getLineNumber', getLineNumber('noViewMc'))
expectRefusal('getLineCount', getLineCount('noViewMc'))
expectRefusal('getColumnNumber', getColumnNumber('noViewMc'))
expectValue('getColumnCount', 'number', type(getColumnCount()))
expectValue('getRowCount', 'number', type(getRowCount()))
expectRefusal('deleteLine', deleteLine('noViewMc'))
-- the main console's font is the profile's display font
expectValue('getFont', 'string', type(getFont()))
expectValue('getFont main', getFont(), getFont('main'))
expectValue('setFont', true, setFont(anyFont))
expectValue('setFontSize', true, setFontSize(10))
expectValue('getFontSize', 10, getFontSize())
-- the main console's clipboard and buffer size are its model's, but there are
-- no other consoles
expectRefusal('copy', copy('noViewMini'))
expectRefusal('paste', paste('noViewMini'))
expectRefusal('appendBuffer', appendBuffer('noViewMini'))
expectRefusal('getConsoleBufferSize', getConsoleBufferSize('noViewMini'))
expectRefusal('setConsoleBufferSize', setConsoleBufferSize('noViewMini', 1000, 100))

expectValue('hasFocus', false, hasFocus())
expectValue('lowerWindow', false, lowerWindow('noViewUw'))
expectValue('raiseWindow', false, raiseWindow('noViewUw'))
-- both of these answer for "main" before they look for any console
expectValue('scrollingActive main', true, scrollingActive('main'))
expectValue('enableScrolling main', "scrolling cannot be enabled/disabled for the 'main' window", select(2, enableScrolling('main')))
-- the main console's wrap is its model's, so it answers with no view
expectValue('setWindowWrap', true, setWindowWrap(80))
expectValue('getWindowWrap', 80, getWindowWrap())
expectValue('setWindowWrapIndent', true, setWindowWrapIndent('main', 1))
expectValue('setWindowWrapHangingIndent', true, setWindowWrapHangingIndent('main', 1))
expectValue('setWindowWrap 0', 'wrapAt must be greater than zero, got 0', select(2, setWindowWrap(0)))
-- these two answer something other than nil when they find no console
expectValue('getLastLineNumber', -1, getLastLineNumber('noViewMc'))
expectValue('getCurrentLine', 'ERROR: mini console does not exist', getCurrentLine('noViewMc'))
expectValue('getCurrentLine reason', 'window "noViewMc" not found', select(2, getCurrentLine('noViewMc')))
-- whereas the font and the size are checked before any console is looked for
expectValue('setFont empty', 'font must not be empty', select(2, setFont('')))
expectValue('setFontSize 0', 'size cannot be 0 or negative', select(2, setFontSize(0)))
expectValue('copy reason', 'window "noViewMini" not found', select(2, copy('noViewMini')))
-- the window is looked for before the maximum is refused for anything but the main console
expectValue('setConsoleBufferSize reason', 'window "noViewMini" not found', select(2, setConsoleBufferSize('noViewMini', 1000, 100, true)))

noViewReport = table.concat(noViewProblems, '; ')
)LUA"));

        QCOMPARE(luaGlobalString(host, "noViewReport"), QString());
        QTRY_VERIFY(!host->currentlySavingProfile());
        QVERIFY(std::get<0>(host->saveProfile()));
        QCOMPARE(host->readProfileIniData(key), qsl("true"));
        QTRY_VERIFY(!host->currentlySavingProfile());
    }

    // echo(), insertHTML() and isPrompt() on the main console are its model's
    // work, so they answer with no view as they do with one.
    void test_mainConsoleEchoInsertAndPromptWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        appendModelLine(model->buffer, QString());
        const int echoLine = model->buffer.getLastLineNumber();
        runLua(host,
               qsl("noViewEcho = {echo('NoViewEcho one\\r\\nNoViewEcho t\\rwo\\n')}\n"
                   "noViewEchoMain = {echo('main', 'NoViewEcho main\\n')}\n"
                   "noViewEchoAnswers = #noViewEcho .. tostring(noViewEcho[1]) .. #noViewEchoMain .. tostring(noViewEchoMain[1])\n"));
        QCOMPARE(luaGlobalString(host, "noViewEchoAnswers"), qsl("1true1true"));
        QCOMPARE(model->buffer.line(echoLine), qsl("NoViewEcho one"));
        QCOMPARE(model->buffer.line(echoLine + 1), qsl("NoViewEcho two"));
        QCOMPARE(model->buffer.line(echoLine + 2), qsl("NoViewEcho main"));
        const TChar& format = model->mFormatCurrent;
        TChar echoed = model->buffer.buffer.at(echoLine).at(0);
        QVERIFY2(echoed == TChar(format.foreground(), format.background(), format.allDisplayAttributes() | TChar::Echo), "echo() did not write in the current format, marked as echoed.");

        model->mUserCursor = QPoint(0, echoLine + 1);
        runLua(host, qsl("noViewInsertAnswers = select('#', insertHTML('Inserted '))\n"));
        QCOMPARE(luaGlobalNumber(host, "noViewInsertAnswers"), 0);
        QCOMPARE(model->buffer.line(echoLine + 1), qsl("Inserted NoViewEcho two"));

        model->buffer.promptBuffer[echoLine + 1] = true;
        runLua(host, qsl("noViewPrompt = tostring(isPrompt())\n"));
        QCOMPARE(luaGlobalString(host, "noViewPrompt"), qsl("true"));
        model->mUserCursor = QPoint(0, echoLine);
        runLua(host, qsl("noViewPrompt = tostring(isPrompt())\n"));
        QCOMPARE(luaGlobalString(host, "noViewPrompt"), qsl("false"));
    }

    // echo() to a sub-console writes its model, so it reaches one that no view
    // shows, as a frontend without widgets would register.
    void test_subConsoleEchoWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        destroyTheView(host);

        const QString name = qsl("noViewEchoMini");
        TConsoleModel model(host);
        host->windowRegistry().registerSubConsole(name, &model, TWindowRegistry::SubConsoleKind::MiniConsole);
        const auto deregister = qScopeGuard([host, &name, &model]() {
            host->windowRegistry().deregisterSubConsole(name, &model);
        });
        const QColor foreground(12, 34, 56);
        model.mFormatCurrent.setForeground(foreground);

        runLua(host,
               qsl("noViewSubEcho = {echo('noViewEchoMini', 'NoViewSubEcho one\\nNoViewSubEcho open')}\n"
                   "noViewSubEchoAnswers = #noViewSubEcho .. tostring(noViewSubEcho[1]) .. select('#', echoUserWindow('noViewEchoMini', ', closed\\n'))\n"));
        QCOMPARE(luaGlobalString(host, "noViewSubEchoAnswers"), qsl("1true1"));
        QCOMPARE(model.buffer.line(0), qsl("NoViewSubEcho one"));
        QCOMPARE(model.buffer.line(1), qsl("NoViewSubEcho open, closed"));
        QCOMPARE(model.buffer.buffer.at(1).at(0).foreground(), foreground);
    }

    // The link and text functions write the console's model, so the main
    // console takes them with no view at all.
    void test_linksAndTextReachTheMainModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        destroyTheView(host);

        TConsoleModel& model = host->mainConsoleModel();
        const int line = appendModelLine(model.buffer, qsl("link popup"));
        model.P_begin = QPoint(0, line);
        model.P_end = QPoint(4, line);
        runLua(host, qsl("noViewSetLink = tostring(setLink('cmd', 'hint'))\n"));
        QCOMPARE(luaGlobalString(host, "noViewSetLink"), qsl("true"));
        const int linkId = model.buffer.getLinkIndexAt(line, 0);
        QVERIFY2(linkId > 0, "setLink() put no link on the main model's selection.");
        QCOMPARE(model.buffer.getLinkIndexAt(line, 3), linkId);
        QCOMPARE(model.buffer.getLinkIndexAt(line, 4), 0);

        model.P_begin = QPoint(5, line);
        model.P_end = QPoint(10, line);
        runLua(host, qsl("noViewSetPopup = tostring(setPopup('main', {'one', 'two'}, {'one', 'two'}))\n"));
        QCOMPARE(luaGlobalString(host, "noViewSetPopup"), qsl("true"));
        const int popupId = model.buffer.getLinkIndexAt(line, 5);
        QVERIFY2(popupId > 0 && popupId != linkId, "setPopup() put no link of its own on the main model's selection.");
        QCOMPARE(model.buffer.mLinkStore.getLinksConst(popupId), QStringList({qsl("one"), qsl("two")}));

        // replace() is wrapped in Lua by a function that reads the selection
        // back through getSelection() first, so the one it wraps is called
        runLua(host, qsl(R"LUA(
for index = 1, math.huge do
    local name, value = debug.getupvalue(replace, index)
    if not name then
        error('the function replace() wraps was not found')
    end
    if name == 'oldreplace' then
        noViewReplace = value
        break
    end
end
)LUA"));
        model.P_begin = QPoint(0, line);
        model.P_end = QPoint(4, line);
        runLua(host, qsl("noViewReplace('main', 'LINKED')\n"));
        QCOMPARE(model.buffer.line(line), qsl("LINKED popup"));

        model.mUserCursor = QPoint(6, line);
        runLua(host, qsl("noViewInsertText = tostring(insertText(' and'))\n"));
        QCOMPARE(luaGlobalString(host, "noViewInsertText"), qsl("true"));
        QCOMPARE(model.buffer.line(line), qsl("LINKED and popup"));
        QCOMPARE(model.mUserCursor, QPoint(6, line));

        runLua(host, qsl("noViewInsertLink = tostring(insertLink('', ' a', 'cmd', 'hint'))\n"));
        QCOMPARE(luaGlobalString(host, "noViewInsertLink"), qsl("true"));
        QCOMPARE(model.buffer.line(line), qsl("LINKED a and popup"));
        QVERIFY2(model.buffer.getLinkIndexAt(line, 7) > 0, "insertLink() put no link on the text it inserted.");
        QCOMPARE(model.mUserCursor, QPoint(8, line));

        const int echoLine = model.buffer.getLastLineNumber();
        runLua(host,
               qsl("noViewEchoLink = tostring(echoLink('echoed', 'cmd', 'hint'))\n"
                   "noViewEchoPopup = tostring(echoPopup('main', ' popup', {'cmd'}, {'hint'}))\n"));
        QCOMPARE(luaGlobalString(host, "noViewEchoLink"), qsl("true"));
        QCOMPARE(luaGlobalString(host, "noViewEchoPopup"), qsl("true"));
        QCOMPARE(model.buffer.line(echoLine), qsl("echoed popup"));
        const int echoId = model.buffer.getLinkIndexAt(echoLine, 0);
        QVERIFY2(echoId > 0, "echoLink() put no link on the text it echoed.");
        QVERIFY2(model.buffer.getLinkIndexAt(echoLine, 7) > 0 && model.buffer.getLinkIndexAt(echoLine, 7) != echoId, "echoPopup() put no link of its own on the text it echoed.");
    }

    // The cursor and line functions work on the console's model, so on the
    // main console they answer for real with no view.
    void test_cursorAndLineFunctionsWorkWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        const int first = appendModelLine(model->buffer, qsl("NoViewCursor first"));
        appendModelLine(model->buffer, qsl("NoViewCursor second"));
        appendModelLine(model->buffer, qsl("NoViewCursor third"));

        runLua(host,
               qsl(R"LUA(
local first = %1
local results = {}
local function add(value) results[#results + 1] = tostring(value) end
add(moveCursor(4, first + 1))
add(getLineNumber())
add(getColumnNumber('main'))
add(getCurrentLine())
add(moveCursor('main', 0, first + 10))
add(getLineNumber(''))
add(getLastLineNumber())
add(getLineCount())
add(select('#', deleteLine()))
add(getCurrentLine('main'))
add(getLastLineNumber())
add(select('#', moveCursorEnd()))
add(getLineNumber())
noViewCursor = table.concat(results, '|')
)LUA")
                       .arg(first));

        const QString expected = qsl("true|%1|4|NoViewCursor second|false|%1|%2|%2|1|NoViewCursor third|%3|0|%3").arg(first + 1).arg(first + 3).arg(first + 2);
        QCOMPARE(luaGlobalString(host, "noViewCursor"), expected);
        QCOMPARE(model->mUserCursor, QPoint(0, first + 2));
        QCOMPARE(model->buffer.line(first + 1), qsl("NoViewCursor third"));
    }

    // The main console's wrap width and indents are also the profile's, which
    // the preferences dialog shows and saves, so setting them by either name of
    // the main console has to reach the profile, and setting another's must not.
    void test_theMainConsoleWrapIsTheProfiles()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const int wrapAt = host->mWrapAt;
        const int indent = host->mWrapIndentCount;
        const int hangingIndent = host->mWrapHangingIndentCount;
        const QString setAll = qsl("setWindowWrap('%1', %2)\nsetWindowWrapIndent('%1', %3)\nsetWindowWrapHangingIndent('%1', %4)\n");

        const QString miniConsole = qsl("wrapSpy");
        runLua(host, qsl("createMiniConsole('%1', 0, 0, 100, 100)\n").arg(miniConsole));
        runLua(host, setAll.arg(miniConsole).arg(wrapAt + 1).arg(indent + 1).arg(hangingIndent + 1));
        auto pMiniConsole = host->mainConsoleView()->subConsoleWidget(miniConsole);
        QVERIFY2(pMiniConsole, "The mini console was not created.");
        QCOMPARE(pMiniConsole->getWrapAt(), wrapAt + 1);
        QCOMPARE(host->mWrapAt, wrapAt);
        QCOMPARE(host->mWrapIndentCount, indent);
        QCOMPARE(host->mWrapHangingIndentCount, hangingIndent);

        for (const auto& [name, offset] : {std::pair{QString(), 2}, std::pair{qsl("main"), 3}}) {
            runLua(host, setAll.arg(name).arg(wrapAt + offset).arg(indent + offset).arg(hangingIndent + offset));
            QCOMPARE(host->mainConsoleView()->getWrapAt(), wrapAt + offset);
            QCOMPARE(host->mWrapAt, wrapAt + offset);
            QCOMPARE(host->mWrapIndentCount, indent + offset);
            QCOMPARE(host->mWrapHangingIndentCount, hangingIndent + offset);
        }
    }

    // The main console's buffer size is also the profile's, which the
    // preferences dialog shows and saves, so setting it by either name of the
    // main console has to reach the profile, and setting another's must not.
    void test_theMainConsoleBufferSizeIsTheProfiles()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString miniConsole = qsl("bufferSizeSpy");
        runLua(host, qsl("createMiniConsole('%1', 0, 0, 100, 100)\n").arg(miniConsole));
        auto pMiniConsole = host->mainConsoleView()->subConsoleWidget(miniConsole);
        QVERIFY2(pMiniConsole, "The mini console was not created.");
        const int maxBufferSize = host->mainConsoleView()->buffer.getMaxBufferSize();
        QVERIFY(maxBufferSize > 1000);

        host->setConsoleBufferSize(12345);
        host->setUseMaxConsoleBufferSize(true);
        runLua(host, qsl("setConsoleBufferSize('%1', 500, 50)\n").arg(miniConsole));
        QCOMPARE(pMiniConsole->buffer.mLinesLimit, 500);
        QCOMPARE(pMiniConsole->buffer.mBatchDeleteSize, 50);
        runLua(host, qsl("setConsoleBufferSize('%1', 600, 60, true)\n").arg(miniConsole));
        QCOMPARE(pMiniConsole->buffer.mLinesLimit, 500);
        QCOMPARE(host->getConsoleBufferSize(), 12345);
        QVERIFY(host->getUseMaxConsoleBufferSize());
        QVERIFY(host->mainConsoleView()->buffer.mLinesLimit != 500);

        for (const QString& call : {qsl("setConsoleBufferSize(50, 10)"), qsl("setConsoleBufferSize('', 50, 10)"), qsl("setConsoleBufferSize('main', 50, 10)")}) {
            host->setConsoleBufferSize(12345);
            host->setUseMaxConsoleBufferSize(true);
            runLua(host, call);
            // the profile keeps the limit asked for, and the buffer the one it can have
            QCOMPARE(host->getConsoleBufferSize(), 50);
            QVERIFY(!host->getUseMaxConsoleBufferSize());
            QCOMPARE(host->mainConsoleView()->buffer.mLinesLimit, 100);
            QCOMPARE(host->mainConsoleView()->buffer.mBatchDeleteSize, 10);
        }

        for (const QString& name : {QString(), qsl("main")}) {
            host->setConsoleBufferSize(12345);
            host->setUseMaxConsoleBufferSize(false);
            runLua(host, qsl("setConsoleBufferSize('%1', 700, 70, true)\n").arg(name));
            QCOMPARE(host->getConsoleBufferSize(), 12345);
            QVERIFY(host->getUseMaxConsoleBufferSize());
            QCOMPARE(host->mainConsoleView()->buffer.mLinesLimit, maxBufferSize);
            QCOMPARE(host->mainConsoleView()->buffer.mBatchDeleteSize, 70);
        }
        QCOMPARE(pMiniConsole->buffer.mLinesLimit, 500);
    }

    // Pasting or appending the clipboard writes the console's model; its view
    // only shows the new text once told to, which brings the upper pane's
    // cursor, and the buffer's with it, down to the end.
    void test_clipboardTextReachesTheView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString miniConsole = qsl("clipboardView");
        runLua(host, qsl("createMiniConsole('%1', 0, 0, 300, 100)\necho('%1', 'one\\ntwo\\n')\nmoveCursor('%1', 0, 0)\nselectCurrentLine('%1')\ncopy('%1')\n").arg(miniConsole));
        auto pMiniConsole = host->mainConsoleView()->subConsoleWidget(miniConsole);
        QVERIFY2(pMiniConsole, "The mini console was not created.");

        const QStringList calls{qsl("appendBuffer('%1')"), qsl("moveCursorEnd('%1') paste('%1')"), qsl("moveCursor('%1', 0, 0) paste('%1')"), qsl("pasteWindow('%1')")};
        for (const QString& call : calls) {
            pMiniConsole->buffer.mCursorY = -1;
            runLua(host, call.arg(miniConsole));
            QVERIFY2(pMiniConsole->buffer.mCursorY == pMiniConsole->buffer.size(), qPrintable(call));
        }
        for (const QString& call : {qsl("appendBuffer('main')"), qsl("paste()")}) {
            host->mainConsoleView()->buffer.mCursorY = -1;
            runLua(host, call);
            QVERIFY2(host->mainConsoleView()->buffer.mCursorY == host->mainConsoleView()->buffer.size(), qPrintable(call));
        }
    }

    // The clipboard and the main console's buffer size live in Host and the
    // main console's model, so they answer with no view at all.
    void test_theClipboardAndBufferSizeWorkWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        const int line = appendModelLine(model->buffer, qsl("headless alpha beta"));
        model->P_begin = QPoint(9, line);
        model->P_end = QPoint(14, line);
        model->mUserCursor = QPoint(0, line);
        const int maxBufferSize = model->buffer.getMaxBufferSize();
        host->setConsoleBufferSize(12345);
        host->setUseMaxConsoleBufferSize(true);

        runLua(host, qsl(R"LUA(
headlessProblems = {}
local function expectNothing(name, ...)
    if select('#', ...) ~= 0 then
        table.insert(headlessProblems, name .. ' answered ' .. tostring((...)) .. ', ' .. tostring((select(2, ...))))
    end
end
expectNothing('copy', copy())
expectNothing('appendBuffer', appendBuffer('main'))
local cutAnswer = cut()
if cutAnswer ~= true then
    table.insert(headlessProblems, 'cut answered ' .. tostring(cutAnswer))
end
expectNothing('paste', paste(''))
if not setConsoleBufferSize(700, 70) then
    table.insert(headlessProblems, 'setConsoleBufferSize refused')
end
local lines, batch = getConsoleBufferSize()
headlessBufferSize = tostring(lines) .. '/' .. tostring(batch)
headlessProblems = table.concat(headlessProblems, '; ')
)LUA"));

        QCOMPARE(luaGlobalString(host, "headlessProblems"), QString());
        // appended onto the line the feed left open after the fed one
        QCOMPARE(model->buffer.line(line + 1), qsl("alpha"));
        QCOMPARE(model->buffer.line(line), qsl("alphaheadless  beta"));
        QCOMPARE(luaGlobalString(host, "headlessBufferSize"), qsl("700/70"));
        QCOMPARE(model->buffer.mLinesLimit, 700);
        QCOMPARE(host->getConsoleBufferSize(), 700);
        QVERIFY(!host->getUseMaxConsoleBufferSize());

        runLua(host, qsl("setConsoleBufferSize('main', 700, 70, true)\n"));
        QCOMPARE(model->buffer.mLinesLimit, maxBufferSize);
        QCOMPARE(host->getConsoleBufferSize(), 700);
        QVERIFY(host->getUseMaxConsoleBufferSize());
    }

    void test_clearWindowClearsTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        appendModelLine(model->buffer, qsl("headless one"));
        appendModelLine(model->buffer, qsl("headless two"));
        QVERIFY(model->buffer.size() > 2);

        runLua(host, qsl("headlessClearAnswers = select('#', clearWindow('main'))"));

        QCOMPARE(luaGlobalNumber(host, "headlessClearAnswers"), 0);
        QCOMPARE(static_cast<int>(model->buffer.size()), 1);
        QCOMPARE(model->buffer.line(0), QString());
        QVERIFY(!host->clearWindow(qsl("noSuchWindow")));
        QVERIFY(host->clearWindow(QString()));
    }

    // A write past the end of a line pads it out in the model's current format,
    // which a profile with no view has as much as one with a view.
    void test_writingPastTheLineEndPadsInTheCurrentFormatWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        const QColor pastedFg(200, 0, 0);
        const int clipLine = appendModelLine(model->buffer, qsl("gamma"), pastedFg);
        const int first = appendModelLine(model->buffer, qsl("ab"));
        appendModelLine(model->buffer, qsl("ab"));
        appendModelLine(model->buffer, qsl("ab"));
        appendModelLine(model->buffer, qsl("yyy"));

        runLua(host,
               qsl(R"LUA(
moveCursor('main', 0, %1)
selectString('main', 'gamma', 1)
copy('main')
deselect('main')
setFgColor('main', 0, 200, 0)
setBgColor('main', 0, 0, 128)
moveCursor('main', 6, %2)
insertText('main', 'X')
moveCursor('main', 6, %2 + 1)
insertLink('main', 'L', '', '', false)
moveCursor('main', 6, %2 + 2)
paste('main')
)LUA")
                       .arg(clipLine)
                       .arg(first));

        QCOMPARE(model->buffer.line(first), qsl("ab    X"));
        QCOMPARE(model->buffer.line(first + 1), qsl("ab    L"));
        QCOMPARE(model->buffer.line(first + 2), qsl("ab    gamma"));
        for (int y = first; y <= first + 2; ++y) {
            for (int x = 2; x < 6; ++x) {
                const TChar& padded = model->buffer.buffer.at(y).at(x);
                QCOMPARE(padded.foreground(), QColor(0, 200, 0));
                QCOMPARE(padded.background(), QColor(0, 0, 128));
            }
        }
        QCOMPARE(model->buffer.buffer.at(first + 2).at(6).foreground(), pastedFg);
    }

    // With no view the main console's wrap settings still belong to its model
    // and to the profile, and wrapLine() then rewraps to them.
    void test_windowWrapReachesTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        runLua(host, qsl("setWindowWrap('main', 23)\nsetWindowWrapIndent('', 2)\nsetWindowWrapHangingIndent('main', 3)\nnoViewWrap = getWindowWrap()\n"));

        QCOMPARE(model->buffer.mWrapAt, 23);
        QCOMPARE(model->buffer.mWrapIndent, 2);
        QCOMPARE(model->buffer.mWrapHangingIndent, 3);
        QCOMPARE(model->mWrapAt, 23);
        QCOMPARE(model->mIndentCount, 2);
        QCOMPARE(model->mHangingIndentCount, 3);
        QCOMPARE(host->mWrapAt, 23);
        QCOMPARE(host->mWrapIndentCount, 2);
        QCOMPARE(host->mWrapHangingIndentCount, 3);
        QCOMPARE(luaGlobalNumber(host, "noViewWrap"), 23);
    }

    // The main console's timestamp flag lives in its model: the toolbar button and
    // Lua both set it there, the button and the autotimestamp file follow it, and
    // it outlives the view.
    void test_mainConsoleTimeStampsLiveInTheModel()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel& model = host->mainConsoleModel();
        const QString autoTimeStampPath = MudletApp::getMudletPath(enums::profileDataItemPath, host->getName(), qsl("autotimestamp"));
        QVERIFY2(!model.mShowTimeStamps, "The profile started with timestamps on, so turning them on proves nothing.");
        QVERIFY(!QFile::exists(autoTimeStampPath));

        host->mainConsoleView()->timeStampButton->click();
        QVERIFY(model.mShowTimeStamps);
        QVERIFY(host->mainConsoleView()->showTimeStamps());
        QVERIFY(host->mainConsoleShowsTimeStamps());
        QVERIFY(QFile::exists(autoTimeStampPath));
        runLua(host, qsl("timeStampsShown = tostring(timeStampsEnabled())\n"));
        QCOMPARE(luaGlobalString(host, "timeStampsShown"), qsl("true"));

        runLua(host, qsl("disableTimeStamps()\n"));
        QVERIFY(!model.mShowTimeStamps);
        QVERIFY(!host->mainConsoleShowsTimeStamps());
        QVERIFY2(!host->mainConsoleView()->timeStampButton->isChecked(), "The toolbar button did not follow timestamps turned off from Lua.");
        QVERIFY(!QFile::exists(autoTimeStampPath));

        runLua(host, qsl("enableTimeStamps()\n"));
        QVERIFY(model.mShowTimeStamps);
        QVERIFY2(host->mainConsoleView()->timeStampButton->isChecked(), "The toolbar button did not follow timestamps turned on from Lua.");
        QVERIFY(QFile::exists(autoTimeStampPath));

        destroyTheView(host);
        QVERIFY(host->mainConsoleShowsTimeStamps());
    }

    // With a view, turning timestamps on from the toolbar button or from Lua saves
    // the choice once, not once for the model and again for the view. A directory
    // in the file's place makes every save attempt warn, so the warnings count them.
    void test_timeStampsTurnedOnWithAViewAreSavedOnce()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        QVERIFY2(!host->mainConsoleShowsTimeStamps(), "The profile started with timestamps on, so turning them on proves nothing.");
        const QString autoTimeStampPath = MudletApp::getMudletPath(enums::profileDataItemPath, host->getName(), qsl("autotimestamp"));
        QVERIFY(QDir().mkpath(autoTimeStampPath));
        const QRegularExpression saveFailed(qsl("failed to open autotimestamp file"));
        QTest::failOnWarning(saveFailed);

        QTest::ignoreMessage(QtWarningMsg, saveFailed);
        host->mainConsoleView()->timeStampButton->click();
        QVERIFY(host->mainConsoleShowsTimeStamps());

        runLua(host, qsl("disableTimeStamps()\n"));
        QVERIFY(!host->mainConsoleShowsTimeStamps());

        QTest::ignoreMessage(QtWarningMsg, saveFailed);
        runLua(host, qsl("enableTimeStamps()\n"));
        QVERIFY(host->mainConsoleShowsTimeStamps());
    }

    // Timestamps turned on or off from Lua change the width the game is told,
    // by the gutter they take, as the toolbar button does.
    void test_luaTimeStampsOnTheMainConsoleResendNaws()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        QVERIFY2(!host->mainConsoleShowsTimeStamps(), "The profile started with timestamps on, so turning them on proves nothing.");
        const auto sizeWithGutter = [host](const int gutter) {
            return QSize(std::min(host->mScreenWidth, host->mWrapAt) - gutter, host->mScreenHeight);
        };
        const auto nawsReaches = [this, &sizeWithGutter](const int gutter) {
            return QTest::qWaitFor(
                    [this, &sizeWithGutter, gutter]() {
                        return !mpServer->nawsUpdates().isEmpty() && mpServer->nawsUpdates().constLast() == sizeWithGutter(gutter);
                    },
                    5s);
        };

        // IAC DO NAWS
        mpServer->sendRaw(QByteArray("\xFF\xFD\x1F", 3));
        QVERIFY2(nawsReaches(0), "The profile never reported its size with no timestamps.");

        runLua(host, qsl("enableTimeStamps()\n"));
        QVERIFY2(nawsReaches(TBuffer::smTimeStampFormat.size()), "Timestamps turned on from Lua left the game's width alone.");

        runLua(host, qsl("disableTimeStamps()\n"));
        QVERIFY2(nawsReaches(0), "Timestamps turned off from Lua left the game's width alone.");
    }

    // The timestamp functions set and read the console model's flag, so the main
    // console answers them with no view, as it does with one, and the profile
    // still loads next time as they left it. The size report belongs to the view.
    void test_timeStampFunctionsWorkWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        const QString autoTimeStampPath = MudletApp::getMudletPath(enums::profileDataItemPath, host->getName(), qsl("autotimestamp"));
        QVERIFY2(!host->mainConsoleShowsTimeStamps(), "The profile started with timestamps on, so turning them on proves nothing.");
        destroyTheView(host);

        runLua(host, qsl(R"LUA(
noViewTimeStampProblems = {}
noViewSizeReports = 0
registerAnonymousEventHandler('sysConsoleSizeChanged', function() noViewSizeReports = noViewSizeReports + 1 end)

-- the answer is one value, or nil and a reason
function expectTimeStampAnswer(name, first, reason, ...)
    local count, actualFirst, actualReason = select('#', ...), ...
    if count ~= (reason and 2 or 1) or actualFirst ~= first or actualReason ~= reason then
        table.insert(noViewTimeStampProblems, name .. ' returned ' .. count .. ' values: ' .. tostring(actualFirst) .. ', ' .. tostring(actualReason))
    end
end

byEmptyName = 'timestamps were not enabled for the main console'
byMain = 'timestamps were not enabled for the "main" console'
expectTimeStampAnswer('timeStampsEnabled before', false, nil, timeStampsEnabled())
expectTimeStampAnswer('enableTimeStamps', true, nil, enableTimeStamps())
expectTimeStampAnswer('timeStampsEnabled on', true, nil, timeStampsEnabled('main'))
expectTimeStampAnswer('enableTimeStamps again', nil, 'timestamps were already enabled for the main console', enableTimeStamps())
expectTimeStampAnswer('enableTimeStamps main again', nil, 'timestamps were already enabled for the "main" console', enableTimeStamps('main'))
)LUA"));
        QVERIFY(host->mainConsoleShowsTimeStamps());
        QVERIFY2(QFile::exists(autoTimeStampPath), "Timestamps turned on with no view were not saved for the next load.");

        runLua(host, qsl(R"LUA(
local unknown = 'noViewNoSuchConsole'
local notFound = 'window "' .. unknown .. '" not found'
expectTimeStampAnswer('disableTimeStamps', true, nil, disableTimeStamps('main'))
expectTimeStampAnswer('timeStampsEnabled off', false, nil, timeStampsEnabled(''))
expectTimeStampAnswer('disableTimeStamps again', nil, byEmptyName, disableTimeStamps(''))
expectTimeStampAnswer('disableTimeStamps main again', nil, byMain, disableTimeStamps('main'))
expectTimeStampAnswer('enableTimeStamps unknown', nil, notFound, enableTimeStamps(unknown))
expectTimeStampAnswer('disableTimeStamps unknown', nil, notFound, disableTimeStamps(unknown))
expectTimeStampAnswer('timeStampsEnabled unknown', nil, notFound, timeStampsEnabled(unknown))
noViewTimeStampReport = table.concat(noViewTimeStampProblems, '; ')
)LUA"));
        QVERIFY(!host->mainConsoleShowsTimeStamps());
        QVERIFY2(!QFile::exists(autoTimeStampPath), "Timestamps turned off with no view were not saved for the next load.");
        QCOMPARE(luaGlobalString(host, "noViewTimeStampReport"), QString());
        QCOMPARE(luaGlobalNumber(host, "noViewSizeReports"), 0);
    }

    // The saved choice is applied to the model as the profile loads, not by the
    // view, so a profile loaded with no view starts with its timestamps on too.
    void test_aProfileLoadedWithNoViewStartsWithItsSavedTimeStamps()
    {
        seedSavedProfile(mTimeStampHostname);
        QFile autoTimeStamp(MudletApp::getMudletPath(enums::profileDataItemPath, mTimeStampHostname, qsl("autotimestamp")));
        QVERIFY(autoTimeStamp.open(QIODevice::WriteOnly));
        autoTimeStamp.close();

        Host* host = mudlet::self()->loadProfile(mTimeStampHostname, false);
        QVERIFY2(host, "The seeded profile was not loaded.");
        QVERIFY2(!host->mainConsoleView(), "loadProfile() built a view, so this no longer tests the view-less path.");
        QVERIFY2(host->mainConsoleShowsTimeStamps(), "A profile loaded with no view ignored its saved timestamps.");
        runLua(host, qsl("timeStampsShown = tostring(timeStampsEnabled())\n"));
        QCOMPARE(luaGlobalString(host, "timeStampsShown"), qsl("true"));
    }

    // A view built for a profile that loads with timestamps on shows them and
    // checks its button, and turns nothing on a second time: loading saves
    // nothing. A directory in the file's place reads as "on" and makes any save
    // attempt warn.
    void test_aProfileLoadedWithAViewShowsItsSavedTimeStampsWithoutSavingThem()
    {
        seedSavedProfile(mTimeStampHostname);
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileDataItemPath, mTimeStampHostname, qsl("autotimestamp"))));
        QTest::failOnWarning(QRegularExpression(qsl("failed to open autotimestamp file")));

        mudlet::self()->doAutoLogin(mTimeStampHostname, true);
        Host* host = HostManager::self()->getHost(mTimeStampHostname);
        QVERIFY2(host, "The seeded profile was not loaded.");
        QVERIFY2(host->mainConsoleView(), "The profile was loaded with no view.");
        QVERIFY2(host->mainConsoleShowsTimeStamps(), "A profile loaded with a view ignored its saved timestamps.");
        QVERIFY2(host->mainConsoleView()->timeStampButton->isChecked(), "The toolbar button does not show the timestamps the profile loaded with.");
    }

    // The saved choice is acted on by Host as the profile loads, not by the
    // view, so a profile loaded with no view starts its log too, and the
    // announcement a view would print waits in the buffer for one.
    void test_aProfileLoadedWithNoViewStartsItsSavedLog()
    {
        seedSavedProfile(mAutoLogHostname);
        QFile autoLog(MudletApp::getMudletPath(enums::profileDataItemPath, mAutoLogHostname, qsl("autolog")));
        QVERIFY(autoLog.open(QIODevice::WriteOnly));
        autoLog.close();

        Host* host = mudlet::self()->loadProfile(mAutoLogHostname, false);
        QVERIFY2(host, "The seeded profile was not loaded.");
        QVERIFY2(!host->mainConsoleView(), "loadProfile() built a view, so this no longer tests the view-less path.");
        TConsoleModel& model = host->mainConsoleModel();
        QVERIFY2(model.mLogToLogFile, "A profile loaded with no view did not start its saved log.");
        const QString logFileName = model.mLogFileName;
        QVERIFY2(QFile::exists(logFileName), "A profile loaded with no view opened no log file.");
        const QString startAnnouncement = TMainConsole::tr("Logging has started. Log file is %1").arg(logFileName);
        QCOMPARE(announcementCount(model, startAnnouncement), 1);

        // Stopping the log is what flushes it to the file
        model.toggleLogging(true);
        QVERIFY2(!logTextContains(readFile(logFileName), startAnnouncement), "The start announcement was logged into the file it announced.");
    }

    // A view built for a profile whose log has already started shows it on its
    // button, and starts nothing a second time - which would stop the log.
    void test_aProfileLoadedWithAViewStartsItsSavedLogOnce()
    {
        seedSavedProfile(mAutoLogHostname);
        QFile autoLog(MudletApp::getMudletPath(enums::profileDataItemPath, mAutoLogHostname, qsl("autolog")));
        QVERIFY(autoLog.open(QIODevice::WriteOnly));
        autoLog.close();

        mudlet::self()->doAutoLogin(mAutoLogHostname, true);
        Host* host = HostManager::self()->getHost(mAutoLogHostname);
        QVERIFY2(host, "The seeded profile was not loaded.");
        QVERIFY2(host->mainConsoleView(), "The profile was loaded with no view.");
        TConsoleModel& model = host->mainConsoleModel();
        QVERIFY2(model.mLogToLogFile, "A profile loaded with a view did not start its saved log.");
        QVERIFY2(host->mainConsoleView()->logButton->isChecked(), "The log button does not show the log the profile loaded with.");
        QVERIFY2(host->mainConsoleView()->logButton->toolTip().contains(TMainConsole::tr("Stop logging game output to log file.")), "The log button offers to start a log that is already running.");
        QCOMPARE(announcementCount(model, TMainConsole::tr("Logging has started. Log file is %1").arg(model.mLogFileName)), 1);
    }

    // A profile with no view still tells the game its size when asked: the
    // character grid it would wrap to. Timestamps turned on leave out no gutter,
    // as none is drawn.
    void test_nawsReportsTheCharacterGridWithNoView()
    {
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, mNawsHostname);
        QVERIFY2(QDir().mkpath(saveFolder), "Could not create the seeded profile's save directory.");
        // A save of its own, or loading the profile goes off to install the default packages
        writeProfileSave(qsl("%1profileNaws.xml").arg(saveFolder), QString());

        Host* host = mudlet::self()->loadProfile(mNawsHostname, false);
        QVERIFY2(host, "The seeded profile was not loaded.");
        QVERIFY2(!host->mainConsoleView(), "loadProfile() built a view, so this no longer tests the view-less path.");
        runLua(host, qsl("enableTimeStamps()\n"));
        QVERIFY(host->mainConsoleShowsTimeStamps());

        host->mTelnet.connectIt(mLocalhost, mPort.toInt());
        QVERIFY2(QTest::qWaitFor(
                         [host]() {
                             return host->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState;
                         },
                         5s),
                 "The view-less profile did not connect.");
        // IAC DO NAWS
        mpServer->sendRaw(QByteArray("\xFF\xFD\x1F", 3));
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return !mpServer->nawsUpdates().isEmpty();
                         },
                         5s),
                 "The view-less profile never answered IAC DO NAWS.");
        QCOMPARE(mpServer->nawsUpdates().constLast(), QSize(std::min(host->mScreenWidth, host->mWrapAt), host->mScreenHeight));
    }

    // With no view no timestamp gutter is drawn, so timestamps turned on or off
    // from Lua leave the width the game is told as it was.
    void test_luaTimeStampsLeaveTheReportedWidthAloneWithNoView()
    {
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, mNawsHostname);
        QVERIFY2(QDir().mkpath(saveFolder), "Could not create the seeded profile's save directory.");
        writeProfileSave(qsl("%1profileNaws.xml").arg(saveFolder), QString());

        Host* host = mudlet::self()->loadProfile(mNawsHostname, false);
        QVERIFY2(host, "The seeded profile was not loaded.");
        QVERIFY2(!host->mainConsoleView(), "loadProfile() built a view, so this no longer tests the view-less path.");
        QVERIFY(!host->mainConsoleShowsTimeStamps());
        const auto sizeWithGutter = [host](const int gutter) {
            return QSize(std::min(host->mScreenWidth, host->mWrapAt) - gutter, host->mScreenHeight);
        };
        const auto nawsReaches = [this, &sizeWithGutter](const int gutter) {
            return QTest::qWaitFor(
                    [this, &sizeWithGutter, gutter]() {
                        return !mpServer->nawsUpdates().isEmpty() && mpServer->nawsUpdates().constLast() == sizeWithGutter(gutter);
                    },
                    5s);
        };

        host->mTelnet.connectIt(mLocalhost, mPort.toInt());
        QVERIFY2(QTest::qWaitFor(
                         [host]() {
                             return host->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState;
                         },
                         5s),
                 "The view-less profile did not connect.");
        // IAC DO NAWS
        mpServer->sendRaw(QByteArray("\xFF\xFD\x1F", 3));
        QVERIFY2(nawsReaches(0), "The view-less profile never reported its size with no timestamps.");

        const auto onlyFullWidthSince = [this, &sizeWithGutter](const qsizetype from) {
            const auto updates = mpServer->nawsUpdates();
            for (qsizetype i = from; i < updates.size(); ++i) {
                if (updates.at(i) != sizeWithGutter(0)) {
                    return false;
                }
            }
            return true;
        };

        qsizetype reported = mpServer->nawsUpdates().size();
        runLua(host, qsl("enableTimeStamps()\n"));
        QVERIFY(host->mainConsoleShowsTimeStamps());
        QTest::qWait(500ms);
        QVERIFY2(onlyFullWidthSince(reported), "Timestamps turned on from Lua with no view took a gutter off the game's width.");

        reported = mpServer->nawsUpdates().size();
        runLua(host, qsl("disableTimeStamps()\n"));
        QTest::qWait(500ms);
        QVERIFY2(onlyFullWidthSince(reported), "Timestamps turned off from Lua with no view changed the game's width.");
    }

    // A profile that never had a view, whose changeColors() would otherwise
    // hand the model the profile's wrap, still wraps as its save says.
    void test_profileLoadSeedsTheWrapWithNoView()
    {
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, mWrapHostname);
        QVERIFY2(QDir().mkpath(saveFolder), "Could not create the seeded profile's save directory.");
        const QString savePath = qsl("%1profileWrap.xml").arg(saveFolder);
        writeProfileSave(savePath,
                         qsl("      <wrapAt>57</wrapAt>\n"
                             "      <wrapIndentCount>3</wrapIndentCount>\n"
                             "      <wrapHangingIndentCount>5</wrapHangingIndentCount>\n"));
        QVERIFY2(QFileInfo(savePath).size() > 0, "The seeded profile save is missing or empty.");

        Host* host = mudlet::self()->loadProfile(mWrapHostname, false);
        QVERIFY2(host, "The seeded profile was not loaded.");
        QVERIFY2(host->mProfileLoadError.isEmpty(), qPrintable(qsl("Reading the seeded profile save failed: %1").arg(host->mProfileLoadError)));
        QVERIFY2(!host->mainConsoleView(), "loadProfile() built a view, so this no longer tests the view-less path.");
        QCOMPARE(host->mWrapAt, 57);

        runLua(host, qsl("loadedWrap = getWindowWrap('main')\n"));
        QCOMPARE(luaGlobalNumber(host, "loadedWrap"), 57);
        const TConsoleModel& model = host->mainConsoleModel();
        QCOMPARE(model.mWrapAt, 57);
        QCOMPARE(model.mIndentCount, 3);
        QCOMPARE(model.mHangingIndentCount, 5);
        QCOMPARE(model.buffer.mWrapIndent, 3);
        QCOMPARE(model.buffer.mWrapHangingIndent, 5);

        // a profile with no save at all is never read by XMLimport
        Host* freshHost = mudlet::self()->loadProfile(mHostname, false);
        QVERIFY2(freshHost && freshHost != host, "The unsaved profile was not loaded.");
        QVERIFY2(!freshHost->mainConsoleView(), "loadProfile() built a view, so this no longer tests the view-less path.");
        runLua(freshHost, qsl("freshWrap = getWindowWrap('main')\n"));
        QCOMPARE(luaGlobalNumber(freshHost, "freshWrap"), freshHost->mWrapAt);
    }

    // changeColors() hands the profile's wrap over without setWindowWrap(), and
    // wrapLine('main') rewraps to it alike with a view and without one.
    void test_wrapLineUsesTheProfilesWrapWithAndWithoutAView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel& model = host->mainConsoleModel();

        const QString token = qsl("abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ");
        QVERIFY2(model.buffer.mWrapAt > token.size() + 10, "The profile already wraps narrower than the test lines.");
        // The view-less line goes first, so rewrapping the other cannot move it.
        const int viewlessLine = appendModelLine(model.buffer, qsl("viewless-%1").arg(token));
        const int viewLine = appendModelLine(model.buffer, qsl("view-%1").arg(token));

        host->mWrapAt = 20;
        host->mWrapIndentCount = 2;
        host->mWrapHangingIndentCount = 4;
        host->mainConsoleView()->changeColors();

        runLua(host, qsl("wrapLine('main', %1)\n").arg(viewLine));
        verifyRewrappedTo20(model.buffer, viewLine, qsl("  view-"));

        destroyTheView(host);
        runLua(host, qsl("wrapLine('main', %1)\n").arg(viewlessLine));
        verifyRewrappedTo20(model.buffer, viewlessLine, qsl("  viewless-"));
    }

    // A profile with no view owns its Hunspell handles and word set, so every
    // spelling function answers for real - the headless contract the split is
    // for.
    void test_spellingFunctionsWorkWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        // Five of the seven calls answer "no user dictionary enabled" before they
        // ever reach a dictionary, so without one they would report a refusal here
        // whatever the spell checker did.
        bool hasUserDictionary = false;
        bool hasSharedDictionary = false;
        host->getUserDictionaryOptions(hasUserDictionary, hasSharedDictionary);
        QVERIFY2(hasUserDictionary, "The profile has no user dictionary, so the dictionary functions never reach one.");
        destroyTheView(host);

        runLua(host, qsl(R"LUA(
noViewSpellProblems = {}

local function expectTrue(name, ...)
    local first, second = ...
    if first ~= true then
        table.insert(noViewSpellProblems, name .. ' returned ' .. tostring(first) .. ' (' .. tostring(second) .. ')')
    end
end

-- The system dictionary arms answer for real on a machine that has en_US
-- installed and refuse by naming the missing dictionary on one that does not.
-- Either is a working view-less profile; a refusal about a missing window is not.
local function expectAnswerOrNoDictionary(name, wanted, ...)
    local first, second = ...
    if type(first) == wanted then
        return
    end
    if first == nil and type(second) == 'string' and (second:find('no main dictionaries', 1, true) or second:find('dictionary this profile uses is not available', 1, true)) then
        return
    end
    table.insert(noViewSpellProblems, name .. ' returned ' .. tostring(first) .. ' (' .. tostring(second) .. ')')
end

expectTrue('addWordToDictionary', addWordToDictionary('noviewword'))

local wordList = getDictionaryWordList()
if type(wordList) ~= 'table' then
    table.insert(noViewSpellProblems, 'getDictionaryWordList returned ' .. tostring(wordList))
else
    local listed = false
    for _, word in ipairs(wordList) do
        if word == 'noviewword' then
            listed = true
        end
    end
    if not listed then
        table.insert(noViewSpellProblems, 'getDictionaryWordList did not list the word just added')
    end
end

expectTrue('spellCheckWord user', spellCheckWord('noviewword', true))

local suggestions = spellSuggestWord('noviewword', true)
if type(suggestions) ~= 'table' then
    table.insert(noViewSpellProblems, 'spellSuggestWord user returned ' .. tostring(suggestions))
end

expectAnswerOrNoDictionary('spellCheckWord', 'boolean', spellCheckWord('noviewword'))
expectAnswerOrNoDictionary('spellSuggestWord', 'table', spellSuggestWord('noviewword'))

expectTrue('removeWordFromDictionary', removeWordFromDictionary('noviewword'))

noViewSpellReport = table.concat(noViewSpellProblems, '; ')
)LUA"));

        QCOMPARE(luaGlobalString(host, "noViewSpellReport"), QString());
    }

    // A word added through Lua is only in a Hunspell handle until the profile
    // goes down: writing it back into profile.dic is the whole of the feature,
    // and it is the spell checker's destructor - no view involved - that does it.
    void test_aWordAddedThroughLuaOutlivesTheProfile()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        QVERIFY2(!host->spellChecker().usingSharedDictionary(), "The profile is on the shared dictionary, so profile.dic is not where its words are saved.");

        runLua(host, qsl("dictionaryAdd = tostring(addWordToDictionary('outlivingword'))\n"));
        QCOMPARE(luaGlobalString(host, "dictionaryAdd"), qsl("true"));

        const QString dictionaryPath = MudletApp::getMudletPath(enums::profileDataItemPath, mHostname, qsl("profile.dic"));
        // Tearing the application down destroys the Host, and with it the spell
        // checker that owes the file its words.
        delete mudlet::self();

        const QString contents = readFile(dictionaryPath);
        QVERIFY2(!contents.isEmpty(), qPrintable(qsl("Nothing was written to \"%1\".").arg(dictionaryPath)));
        QStringList lines = contents.split(QChar::LineFeed, Qt::SkipEmptyParts);
        QVERIFY2(!lines.isEmpty(), qPrintable(qsl("\"%1\" holds no lines at all.").arg(dictionaryPath)));
        const QString countLine = lines.takeFirst();
        QVERIFY2(lines.contains(qsl("outlivingword")), qPrintable(qsl("The saved dictionary does not carry the added word, it holds: %1").arg(lines.join(QChar::Space))));
        // The count on the first line is what Hunspell reads the file by, so a
        // word written under a stale one is not really saved.
        QCOMPARE(countLine.toInt(), lines.count());
    }

    // The two user dictionary options pick which handle every spelling function
    // gets, and dlgProfilePreferences drives them through Host alone.
    void test_theUserDictionaryOptionsPickTheHandle()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        host->setUserDictionaryOptions(true, true);
        Hunhandle* shared = host->spellChecker().userHandle();
        QVERIFY2(shared, "Asking for the shared dictionary produced no handle.");
        QCOMPARE(shared, TSpellChecker::sharedDictionary());

        host->setUserDictionaryOptions(true, false);
        Hunhandle* ownDictionary = host->spellChecker().userHandle();
        QVERIFY2(ownDictionary, "Switching back to the profile's own dictionary produced no handle.");
        QVERIFY2(ownDictionary != shared, "The profile was still handed the shared dictionary after being switched off it.");
    }

    // The shared dictionary outlives every profile, so nothing but the
    // application going down writes it - and that write has to carry both what
    // a profile put into it and what a profile took back out.
    void test_closingTheSharedDictionarySavesWhatAProfileChangedInIt()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        host->setUserDictionaryOptions(true, true);
        QVERIFY2(host->spellChecker().userHandle() == TSpellChecker::sharedDictionary(), "The profile is not on the shared dictionary, so this proves nothing about it.");

        runLua(host, qsl(R"LUA(
sharedDictionaryReport = {}
if addWordToDictionary('sharedoutlivingword') ~= true then
    table.insert(sharedDictionaryReport, 'the kept word was not added')
end
if addWordToDictionary('sharedremovedword') ~= true then
    table.insert(sharedDictionaryReport, 'the word to remove was not added')
end
if removeWordFromDictionary('sharedremovedword') ~= true then
    table.insert(sharedDictionaryReport, 'the word was not removed')
end
local listed = {}
for _, word in ipairs(getDictionaryWordList()) do
    listed[word] = true
end
if not listed['sharedoutlivingword'] then
    table.insert(sharedDictionaryReport, 'the kept word is not listed')
end
if listed['sharedremovedword'] then
    table.insert(sharedDictionaryReport, 'the removed word is still listed')
end
sharedDictionaryReport = table.concat(sharedDictionaryReport, '; ')
)LUA"));
        QCOMPARE(luaGlobalString(host, "sharedDictionaryReport"), QString());

        const QString dictionaryPath = MudletApp::getMudletPath(enums::mainDataItemPath, qsl("mudlet.dic"));
        // Through the application going down rather than by calling the static
        // here, so this also pins that ~mudlet() is what closes it:
        delete mudlet::self();

        const QString contents = readFile(dictionaryPath);
        QVERIFY2(!contents.isEmpty(), qPrintable(qsl("Nothing was written to \"%1\".").arg(dictionaryPath)));
        QStringList lines = contents.split(QChar::LineFeed, Qt::SkipEmptyParts);
        QVERIFY2(!lines.isEmpty(), qPrintable(qsl("\"%1\" holds no lines at all.").arg(dictionaryPath)));
        const QString countLine = lines.takeFirst();
        QVERIFY2(lines.contains(qsl("sharedoutlivingword")), qPrintable(qsl("The saved shared dictionary does not carry the added word, it holds: %1").arg(lines.join(QChar::Space))));
        QVERIFY2(!lines.contains(qsl("sharedremovedword")), qPrintable(qsl("The saved shared dictionary still carries the removed word, it holds: %1").arg(lines.join(QChar::Space))));
        QCOMPARE(countLine.toInt(), lines.count());
    }

    // The selection lives in the model, so a trigger with no window can still
    // select what it captured, and gets back the success a view would give it.
    void test_selectCaptureGroupSelectsInTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        runLua(host,
               qsl("captureGroupResult = 'the trigger did not run'\n"
                   "tempRegexTrigger([[^NoViewCapture (\\w+)]], [[captureGroupResult = tostring(selectCaptureGroup(2))]], 10)\n"));

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        host->reenableAllTriggers();
        host->deselectMainConsole();

        const int fedLine = appendModelLine(model->buffer, qsl("NoViewCapture alpha"));
        host->runTriggers(fedLine);

        QCOMPARE(luaGlobalString(host, "captureGroupResult"), qsl("1"));
        QCOMPARE(model->P_begin, QPoint(14, fedLine));
        QCOMPARE(model->P_end, QPoint(19, fedLine));
    }

    // What a view-less selectCaptureGroup() selects is what the model's
    // selection-based calls then act on: painting after it colours exactly the
    // captured word.
    void test_selectCaptureGroupSelectionIsPaintedWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        runLua(host,
               qsl("noViewPaintRan = 'no'\n"
                   "tempRegexTrigger([[^NoViewPaint (\\w+) after]], [[noViewPaintRan = 'yes'; selectCaptureGroup(2)]], 10)\n"));

        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        host->reenableAllTriggers();
        host->deselectMainConsole();

        const int fedLine = appendModelLine(model->buffer, qsl("NoViewPaint beta after"));
        host->runTriggers(fedLine);
        QVERIFY2(luaGlobalString(host, "noViewPaintRan") == qsl("yes"), "The capture group trigger never ran, so there is no selection to paint.");

        const QColor paint(13, 57, 91);
        host->setMainConsoleFgColor(paint);

        const auto& chars = model->buffer.buffer.at(fedLine);
        QVERIFY2(chars.size() == static_cast<std::size_t>(qsl("NoViewPaint beta after").size()), "The fed line did not reach the view-less buffer whole.");
        for (int i = 0; i < static_cast<int>(chars.size()); ++i) {
            const bool captured = i >= 12 && i < 16;
            QVERIFY2((chars.at(i).foreground() == paint) == captured, qPrintable(qsl("Character %1 of \"NoViewPaint beta after\" is %2 painted.").arg(i).arg(captured ? qsl("not") : qsl("wrongly"))));
        }
    }

    // Selection and format are the model's cursor, selection and characters, so
    // a script reaches them on the main console with no window at all, while a
    // console that does not exist is still refused by name.
    void test_selectionAndFormatWorkWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        const int line = appendModelLine(model->buffer, qsl("noview alpha bravo"));
        model->mUserCursor = QPoint(0, line);

        runLua(host, qsl(R"LUA(
noViewSelectionProblems = {}

local function expectValues(name, expected, ...)
    local got = {...}
    for i = 1, math.max(#expected, select('#', ...)) do
        if got[i] ~= expected[i] then
            table.insert(noViewSelectionProblems, name .. ' answered ' .. tostring(got[i]) .. ' rather than ' .. tostring(expected[i]) .. ' at ' .. i)
        end
    end
end

local function expectMissing(name, first, second)
    if first ~= nil or type(second) ~= 'string' or not second:find('nosuchwindow', 1, true) then
        table.insert(noViewSelectionProblems, name .. ' did not refuse the missing window: ' .. tostring(first) .. ', ' .. tostring(second))
    end
end

expectValues('selectCurrentLine', {}, selectCurrentLine())
expectValues('getSelection after selectCurrentLine', {'noview alpha bravo', 0, 18}, getSelection())
expectValues('selectSection', {true}, selectSection(0, 6))
expectValues('getSelection after selectSection', {'noview', 0, 6}, getSelection())
expectValues('deselect', {true}, deselect())
expectValues('selectString', {7}, selectString('alpha', 1))
expectValues('setBold', {true}, setBold(true))
expectValues('setUnderline', {true}, setUnderline(true))
expectValues('setFgColor', {true}, setFgColor(1, 2, 3))
expectValues('setBgColor', {true}, setBgColor(4, 5, 6))
local format = getTextFormat()
if type(format) ~= 'table' then
    table.insert(noViewSelectionProblems, 'getTextFormat answered ' .. tostring(format))
else
    expectValues('getTextFormat', {true, true, false, 1, 2, 3, 4, 5, 6}, format.bold, format.underline, format.italic,
        format.foreground[1], format.foreground[2], format.foreground[3], format.background[1], format.background[2], format.background[3])
end
expectValues('getFgColor', {1, 2, 3}, getFgColor())
expectValues('getBgColor', {4, 5, 6}, getBgColor('main'))
expectValues('isAnsiFgColor', {false}, isAnsiFgColor(1))
expectValues('isAnsiBgColor', {false}, isAnsiBgColor(1))
expectValues('isAnsiFgColor out of range', {nil, 'ANSI color 99 out of range (0 to 16)'}, isAnsiFgColor(99))
expectValues('resetFormat', {true}, resetFormat())
expectValues('setTextFormat', {true}, setTextFormat('main', 7, 8, 9, 10, 11, 12, false, false, false))

expectMissing('deselect', deselect('nosuchwindow'))
expectMissing('selectCurrentLine', selectCurrentLine('nosuchwindow'))
expectMissing('selectSection', selectSection('nosuchwindow', 0, 1))
expectMissing('selectString', selectString('nosuchwindow', 'x', 1))
expectMissing('getSelection', getSelection('nosuchwindow'))
expectMissing('getTextFormat', getTextFormat('nosuchwindow'))
expectMissing('setBold', setBold('nosuchwindow', true))
expectMissing('setFgColor', setFgColor('nosuchwindow', 1, 2, 3))
expectMissing('setBgColor', setBgColor('nosuchwindow', 1, 2, 3))
expectMissing('resetFormat', resetFormat('nosuchwindow'))
expectMissing('getFgColor', getFgColor('nosuchwindow'))
expectValues('setTextFormat of a missing window', {false, "window 'nosuchwindow' does not exist"}, setTextFormat('nosuchwindow', 0, 0, 0, 0, 0, 0, false, false, false))

noViewSelectionReport = table.concat(noViewSelectionProblems, '; ')
)LUA"));

        QCOMPARE(luaGlobalString(host, "noViewSelectionReport"), QString());
        // "alpha" is characters 7 to 11; the script painted it and left the rest alone
        const TChar& painted = model->buffer.buffer.at(line).at(7);
        QVERIFY(painted.isBold());
        QCOMPARE(painted.foreground(), QColor(1, 2, 3));
        QCOMPARE(painted.background(), QColor(4, 5, 6));
        QVERIFY(!model->buffer.buffer.at(line).at(6).isBold());
        QCOMPARE(model->P_begin, QPoint());
        QCOMPARE(model->P_end, QPoint());
        QCOMPARE(model->mFormatCurrent.foreground(), QColor(10, 11, 12));
        QCOMPARE(model->mFormatCurrent.background(), QColor(7, 8, 9));
    }

    // With no view the window functions still refuse a window that does not exist by name.
    void test_windowFunctionsRefuseWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);
        const int line = appendModelLine(model->buffer, qsl("noview wrap me"));

        runLua(host,
               qsl(R"LUA(
noViewWindowProblems = {}
local notFound = 'window "nosuchwindow" not found'
local labelNotFound = "label name 'nosuchwindow' not found"

local function expectValues(name, expected, ...)
    local got = {...}
    for i = 1, math.max(#expected, select('#', ...)) do
        if got[i] ~= expected[i] then
            table.insert(noViewWindowProblems, name .. ' answered ' .. tostring(got[i]) .. ' rather than ' .. tostring(expected[i]) .. ' at ' .. i)
        end
    end
end

local width, height = calcFontSize('main')
if type(width) ~= 'number' or type(height) ~= 'number' then
    table.insert(noViewWindowProblems, 'calcFontSize of the main console answered ' .. tostring(width) .. ', ' .. tostring(height))
end
expectValues('calcFontSize of a missing window', {nil, notFound}, calcFontSize('nosuchwindow'))
expectValues('hideWindow', {nil, notFound}, hideWindow('nosuchwindow'))
expectValues('moveWindow', {nil, notFound}, moveWindow('nosuchwindow', 1, 1))
expectValues('resizeWindow', {nil, notFound}, resizeWindow('nosuchwindow', 1, 1))
expectValues('enableClickthrough', {nil, labelNotFound}, enableClickthrough('nosuchwindow'))
expectValues('disableClickthrough', {nil, labelNotFound}, disableClickthrough('nosuchwindow'))
expectValues('wrapLine of a missing window', {nil, notFound}, wrapLine('nosuchwindow', 0))
expectValues('wrapLine of the main console', {true}, wrapLine('main', %1))
expectValues('getBgColor of a missing window', {nil, notFound}, getBgColor('nosuchwindow'))

noViewWindowReport = table.concat(noViewWindowProblems, '; ')
)LUA")
                       .arg(line));

        QCOMPARE(luaGlobalString(host, "noViewWindowReport"), QString());
    }

    // The main console's background is the model's, so a script can still read
    // back what it set with no window in between.
    void test_backgroundColourRoundTripsThroughTheModelWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        const QColor scriptedBackground(0x44, 0x55, 0x66);
        QVERIFY2(host->mBgColor != scriptedBackground, "The profile already carries the scripted background, so the assertions below cannot fail.");
        runLua(host,
               qsl("setBackgroundColor(0x44, 0x55, 0x66)\n"
                   "readBackR, readBackG, readBackB, readBackA = getBackgroundColor()\n"));

        QCOMPARE(model->mBgColor, scriptedBackground);
        QCOMPARE(luaGlobalNumber(host, "readBackR"), 0x44);
        QCOMPARE(luaGlobalNumber(host, "readBackG"), 0x55);
        QCOMPARE(luaGlobalNumber(host, "readBackB"), 0x66);
        QCOMPARE(luaGlobalNumber(host, "readBackA"), 255);
    }

    // The command line's colours live on Host, and the widget only caches them -
    // TConsole re-reads both when one is built. So with no window the write still
    // has somewhere to land and still reports success.
    void test_commandLineColoursReachTheProfileWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        destroyTheView(host);

        const QColor scriptedBackground(0x12, 0x34, 0x56, 255);
        const QColor scriptedForeground(0x65, 0x43, 0x21, 255);
        QVERIFY2(host->mCommandBgColor != scriptedBackground, "The profile already carries the scripted command line background.");
        QVERIFY2(host->mCommandFgColor != scriptedForeground, "The profile already carries the scripted command line foreground.");

        runLua(host,
               qsl("commandColoursSet = tostring(setCommandBackgroundColor(0x12, 0x34, 0x56))\n"
                   "  .. ',' .. tostring(setCommandForegroundColor(0x65, 0x43, 0x21))\n"));

        QCOMPARE(luaGlobalString(host, "commandColoursSet"), qsl("true,true"));
        QCOMPARE(host->mCommandBgColor, scriptedBackground);
        QCOMPARE(host->mCommandFgColor, scriptedForeground);
    }

    // wrapLine() rewrites the buffer, which is the model's, and the wrap width it
    // has to use is the one the buffer carries - not the profile's, which the view
    // only copies in when it restyles.
    void test_wrapLineRewrapsTheModelBufferWithNoView()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        TConsoleModel* model = &host->mainConsoleModel();
        destroyTheView(host);

        const QString longLine = qsl("alpha bravo charlie delta echo foxtrot golf hotel");
        const int wrappedLine = appendModelLine(model->buffer, longLine);
        QCOMPARE(model->buffer.line(wrappedLine), longLine);
        const int linesBefore = model->buffer.getLastLineNumber();

        // narrower than the profile's own width, so reading the wrap settings
        // from anywhere but the buffer leaves the line alone
        model->buffer.setWrapAt(20);
        model->buffer.setWrapIndent(0);
        model->buffer.setWrapHangingIndent(0);
        QVERIFY2(host->mWrapAt > longLine.size(), "The profile wraps narrower than the test line, so this cannot tell the two widths apart.");

        runLua(host, qsl("wrapLine('main', %1)").arg(wrappedLine));

        QVERIFY2(model->buffer.getLastLineNumber() > linesBefore, "wrapLine() did not rewrap the model's buffer.");
        QVERIFY2(model->buffer.line(wrappedLine).size() <= 20, qPrintable(qsl("The rewrapped line is wider than the buffer's wrap width: '%1'").arg(model->buffer.line(wrappedLine))));
        QVERIFY2(joinedBuffer(model->buffer).contains(longLine), "Rewrapping the model's buffer lost the line's text.");
    }

    // A label's core-side handle is its TLabelModel in the profile's window
    // registry. Core has no widget map to consult, so a creation that filled
    // only the console's own map would leave the registry-answered lookups in
    // Host blind to the label.
    void test_creatingALabelRegistersItsModel()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString labelName = qsl("registryCreatedLabel");
        QVERIFY2(!host->windowRegistry().hasLabel(labelName), "The registry claims a label that was never created.");

        const auto [created, message] = host->createLabel(QString(), labelName, 10, 20, 100, 50, true, false);
        QVERIFY2(created, qPrintable(message));

        TLabel* widget = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(widget, "Creating a label left the console's own widget map empty.");

        QVERIFY2(host->windowRegistry().hasLabel(labelName), "Creating a label registered no model in the profile's window registry.");
        QCOMPARE(host->windowRegistry().labelModel(labelName), &widget->model());
        QCOMPARE(widget->model().mName, labelName);
        QCOMPARE(widget->model().mpHost.data(), host);

        QCOMPARE(&widget->mName, &widget->model().mName);
        QCOMPARE(&widget->mClickFunction, &widget->model().mClickFunction);
        QCOMPARE(&widget->mLinkColor, &widget->model().mLinkColor);
        QCOMPARE(&widget->mVisitedLinks, &widget->model().mVisitedLinks);

        // The callback registry indexes are the model's, so the registry entry
        // is the whole of what a callback setter needs - no widget in between
        runLua(host, qsl("setLabelClickCallback('%1', function() end)\n").arg(labelName));
        QVERIFY2(host->windowRegistry().labelModel(labelName)->mClickFunction != 0, "Registering a click callback left nothing on the label's model.");
    }

    // Destroying a label has to take its model back out, or the name stays
    // taken: the refusal to create a second label of the same name is answered
    // from the registry, as is every other by-name lookup in Host.
    void test_deletingALabelDeregistersItsModel()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString labelName = qsl("registryDeletedLabel");
        const auto [created, message] = host->createLabel(QString(), labelName, 0, 0, 40, 40, true, false);
        QVERIFY2(created, qPrintable(message));
        const TLabelModel* firstModel = host->windowRegistry().labelModel(labelName);
        QVERIFY2(firstModel, "Creating a label registered no model in the profile's window registry.");
        QPointer<TLabel> firstWidget = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(firstWidget, "Creating a label left the console's own widget map empty.");

        const auto [deleted, deleteMessage] = host->deleteLabel(labelName);
        QVERIFY2(deleted, qPrintable(deleteMessage));

        QVERIFY2(!host->windowRegistry().hasLabel(labelName), "Deleting a label left its model in the profile's window registry.");
        QVERIFY2(!host->windowRegistry().labelModel(labelName), "Deleting a label left a stale model handle in the profile's window registry.");
        QVERIFY2(!host->windowType(labelName).has_value(), "Host still reports a window type for the deleted label.");

        const auto [recreated, recreateMessage] = host->createLabel(QString(), labelName, 0, 0, 40, 40, true, false);
        QVERIFY2(recreated, qPrintable(qsl("The name of a deleted label could not be used again: %1").arg(recreateMessage)));
        const TLabelModel* secondModel = host->windowRegistry().labelModel(labelName);
        QVERIFY2(secondModel, "The replacement label registered no model.");
        QVERIFY2(secondModel != firstModel, "The replacement label registered the model of the one it replaced.");

        // deleteLabel() only defers the widget's destruction, so the first
        // label's destructor runs from here - after its replacement has already
        // claimed the name. Deregistration is identity-checked for exactly this,
        // and that destruction is asserted rather than waited on, so the checks
        // below cannot pass by never having reached it.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(firstWidget.isNull(), "The deleted label was never destroyed, so nothing below tests the identity check.");
        QVERIFY2(host->windowRegistry().labelModel(labelName) == secondModel, "The deferred destruction of a deleted label evicted the replacement that had taken its name.");
        QVERIFY2(host->mainConsoleView()->labelWidget(labelName), "The replacement label lost its widget.");
    }

    // Resetting the profile destroys every label the console built without going
    // anywhere near deleteLabel(), so that second destruction path has to clear
    // the registry as well.
    void test_resettingTheMainConsoleDeregistersItsLabels()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString labelName = qsl("registryResetLabel");
        const auto [created, message] = host->createLabel(QString(), labelName, 0, 0, 40, 40, true, false);
        QVERIFY2(created, qPrintable(message));
        QVERIFY2(host->windowRegistry().hasLabel(labelName), "Creating a label registered no model in the profile's window registry.");

        host->mainConsoleView()->resetMainConsole();

        QVERIFY2(!host->windowRegistry().hasLabel(labelName), "Resetting the main console left its labels in the profile's window registry.");
        const auto [recreated, recreateMessage] = host->createLabel(QString(), labelName, 0, 0, 40, 40, true, false);
        QVERIFY2(recreated, qPrintable(qsl("The name of a label the reset destroyed could not be used again: %1").arg(recreateMessage)));
    }

    // Closing the profile takes the console down and every label with it, as Qt
    // children, without anything having emptied the console's map first. Host
    // outlives all of that, so a label that goes this way has to take itself out
    // of the registry or leave a handle on a freed model behind.
    void test_destroyingTheViewDeregistersItsLabels()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString labelName = qsl("registryOrphanedLabel");
        const auto [created, message] = host->createLabel(QString(), labelName, 0, 0, 40, 40, true, false);
        QVERIFY2(created, qPrintable(message));
        QVERIFY2(host->windowRegistry().hasLabel(labelName), "Creating a label registered no model in the profile's window registry.");

        destroyTheView(host);

        QVERIFY2(!host->windowRegistry().hasLabel(labelName), "Destroying the console left its labels in the profile's window registry, pointing at models that have gone.");
        QVERIFY2(!host->windowRegistry().labelModel(labelName), "Destroying the console left a handle on a freed label model in the profile's window registry.");
    }

    // A label created into a user window is a child widget of that window's dock,
    // so deleting the window destroys the label without deleteLabel() ever
    // running. Both halves of the pair have to notice: the console's map holds
    // raw pointers, so an entry left behind is read as a live widget by every
    // by-name setter Host still forwards through the view.
    void test_deletingAUserWindowTakesItsLabelsWithIt()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString windowName = qsl("registryParentWindow");
        const QString labelName = qsl("registryChildLabel");
        runLua(host, qsl("openUserWindow('%1')\n").arg(windowName));
        const auto [created, message] = host->createLabel(windowName, labelName, 0, 0, 10, 10, true, false);
        QVERIFY2(created, qPrintable(message));
        QPointer<TLabel> widget = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(widget, "Creating a label into a user window left the console's own widget map empty.");

        const auto [deleted, deleteMessage] = host->deleteMiniConsole(windowName);
        QVERIFY2(deleted, qPrintable(deleteMessage));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(widget.isNull(), "Deleting the user window did not destroy the label it contained, so the checks below prove nothing.");

        QVERIFY2(!host->windowRegistry().hasLabel(labelName), "A label destroyed with its parent window stayed in the profile's window registry.");
        QVERIFY2(!host->mainConsoleView()->labelWidget(labelName), "A label destroyed with its parent window left a dangling widget in the console's map.");
        // The call that reads the map entry and dies in the freed widget
        QVERIFY2(!host->setClickthrough(labelName, true), "setClickthrough reached a label that had been destroyed with its parent window.");

        // The name has to be usable again, not refused as still taken
        const auto [recreated, recreateMessage] = host->createLabel(QString(), labelName, 0, 0, 10, 10, true, false);
        QVERIFY2(recreated, qPrintable(qsl("The name of a label destroyed with its window could not be used again: %1").arg(recreateMessage)));
    }

    // A scroll box is the other thing a label can be created into, and it is torn
    // down by a different call, so it needs its own pass over the same ground.
    void test_deletingAScrollBoxTakesItsLabelsWithIt()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString scrollBoxName = qsl("registryParentScrollBox");
        const QString labelName = qsl("registryScrollBoxChildLabel");
        runLua(host, qsl("createScrollBox('%1', 0, 0, 200, 200)\n").arg(scrollBoxName));
        const auto [created, message] = host->createLabel(scrollBoxName, labelName, 0, 0, 10, 10, true, false);
        QVERIFY2(created, qPrintable(message));
        QPointer<TLabel> widget = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(widget, "Creating a label into a scroll box left the console's own widget map empty.");

        const auto [deleted, deleteMessage] = host->mainConsoleView()->deleteScrollBox(scrollBoxName);
        QVERIFY2(deleted, qPrintable(deleteMessage));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(widget.isNull(), "Deleting the scroll box did not destroy the label it contained, so the checks below prove nothing.");

        QVERIFY2(!host->windowRegistry().hasLabel(labelName), "A label destroyed with its scroll box stayed in the profile's window registry.");
        QVERIFY2(!host->mainConsoleView()->labelWidget(labelName), "A label destroyed with its scroll box left a dangling widget in the console's map.");
        QVERIFY2(!host->setClickthrough(labelName, true), "setClickthrough reached a label that had been destroyed with its scroll box.");
    }

    // A label's movie is the profile's to count, and the tracker holds it as a raw
    // pointer while Qt holds it as the label's child. Deleting the user window the
    // label was created into destroys both without deleteLabel() ever running, so
    // an entry left behind is read through by every later report - which is what
    // getProfileStats() asks for.
    void test_aLabelsMovieLeavesTheGifTrackerWithItsUserWindow()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString gifPath = writeTestGif();
        QVERIFY2(!gifPath.isEmpty(), "Could not write a GIF that Qt reads back as a movie.");
        const QString windowName = qsl("gifParentWindow");
        const QString labelName = qsl("gifChildLabel");
        runLua(host, qsl("openUserWindow('%1')\ncreateLabel('%1', '%2', 0, 0, 10, 10, 1)\nsetMovie('%2', '%3')\n").arg(windowName, labelName, gifPath));

        TLabel* label = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(label, "Creating a label into a user window left the console's own widget map empty.");
        const QPointer<QMovie> movie = label->mpMovie;
        QVERIFY2(movie, "setMovie gave the label no movie, so the checks below prove nothing.");
        QCOMPARE(registeredGifs(host), 1);

        runLua(host, qsl("deleteMiniConsole('%1')\n").arg(windowName));
        QTRY_VERIFY_WITH_TIMEOUT(movie.isNull(), 5s);

        QCOMPARE(luaGifTotal(host), 0);
    }

    // The other parent a label can be created into, torn down by a different call
    // and so needing its own pass over the same ground.
    void test_aLabelsMovieLeavesTheGifTrackerWithItsScrollBox()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString gifPath = writeTestGif();
        QVERIFY2(!gifPath.isEmpty(), "Could not write a GIF that Qt reads back as a movie.");
        const QString scrollBoxName = qsl("gifParentScrollBox");
        const QString labelName = qsl("gifScrollBoxChildLabel");
        runLua(host, qsl("createScrollBox('%1', 0, 0, 200, 200)\ncreateLabel('%1', '%2', 0, 0, 10, 10, 1)\nsetMovie('%2', '%3')\n").arg(scrollBoxName, labelName, gifPath));

        TLabel* label = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(label, "Creating a label into a scroll box left the console's own widget map empty.");
        const QPointer<QMovie> movie = label->mpMovie;
        QVERIFY2(movie, "setMovie gave the label no movie, so the checks below prove nothing.");
        QCOMPARE(registeredGifs(host), 1);

        runLua(host, qsl("deleteScrollBox('%1')\n").arg(scrollBoxName));
        QTRY_VERIFY_WITH_TIMEOUT(movie.isNull(), 5s);

        QCOMPARE(luaGifTotal(host), 0);
    }

    // The console's own labels die after its members have, so their destroyed()
    // handlers would run against a map that has already gone. ~TMainConsole
    // severs them first, and the console's own destroyed() - emitted before Qt
    // deletes the children - is the one place that can still be asked.
    void test_destroyingTheViewSeversItsLabelDestroyedHandlers()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString labelName = qsl("registrySweptLabel");
        const auto [created, message] = host->createLabel(QString(), labelName, 0, 0, 10, 10, true, false);
        QVERIFY2(created, qPrintable(message));
        TLabel* label = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(label, "Creating a label left the console's own widget map empty.");

        TMainConsole* console = host->mainConsoleView();
        bool consoleWasDestroyed = false;
        bool alreadySevered = false;
        const auto probe = QObject::connect(console, &QObject::destroyed, [&consoleWasDestroyed, &alreadySevered, label, console]() {
            consoleWasDestroyed = true;
            alreadySevered = !QObject::disconnect(label, &QObject::destroyed, console, nullptr);
        });

        destroyTheView(host);
        // The lambda writes to this frame, so it must not outlive it
        QObject::disconnect(probe);

        QVERIFY2(consoleWasDestroyed, "The console never emitted destroyed(), so the check below was never made.");
        QVERIFY2(alreadySevered, "A label of the console still had its destroyed() handler attached when the console went, so it would have run against a destroyed map.");
    }

    // Host answers "is there a label called this, and what is it" from the
    // registry alone. Filling the console's widget map without registering the
    // model has to leave every one of these unable to find the label.
    void test_coreLabelLookupsReadTheRegistry()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString labelName = qsl("registryLookupLabel");
        const QString absentName = qsl("registryNoSuchLabel");
        const auto [created, message] = host->createLabel(QString(), labelName, 10, 20, 100, 50, true, false);
        QVERIFY2(created, qPrintable(message));

        QCOMPARE(host->windowType(labelName), std::optional<QString>(qsl("label")));
        QCOMPARE(host->windowGeometry(labelName), std::optional<QRect>(QRect(10, 20, 100, 50)));
        QCOMPARE(host->windowVisible(labelName), std::optional<bool>(true));

        // The name is taken, and both refusals are the registry's answer
        const auto [second, secondMessage] = host->createLabel(QString(), labelName, 0, 0, 10, 10, true, false);
        QVERIFY2(!second, "A second label was created under a name already in use.");
        QCOMPARE(secondMessage, qsl("label '%1' already exists").arg(labelName));
        const auto [window, windowMessage] = host->openWindow(labelName, false, false, qsl("f"));
        QVERIFY2(!window, "A user window was created under the name of an existing label.");
        QCOMPARE(windowMessage, qsl("label with the name '%1' already exists").arg(labelName));

        // setMovie() decides whether the label is there before it ever looks at
        // the file, so the two refusals tell the registry hit from the miss
        const QString absentMovie = qsl("no-such-movie.gif");
        const auto [movie, movieMessage] = host->setMovie(labelName, absentMovie);
        QVERIFY2(!movie, "setMovie() accepted a file that is not there.");
        QCOMPARE(movieMessage, qsl("no valid movie found at '%1'").arg(absentMovie));
        const auto [strayMovie, strayMovieMessage] = host->setMovie(absentName, absentMovie);
        QVERIFY2(!strayMovie, "setMovie() found a label that was never created.");
        QCOMPARE(strayMovieMessage, qsl("label '%1' does not exist").arg(absentName));

        // and the registry is what routes each of these to the label
        QVERIFY2(host->hideWindow(labelName), "hideWindow() did not find the label.");
        QVERIFY2(host->showWindow(labelName), "showWindow() did not find the label.");
        QVERIFY2(host->moveWindow(labelName, 5, 6), "moveWindow() did not find the label.");
        QVERIFY2(host->resizeWindow(labelName, 70, 30), "resizeWindow() did not find the label.");
        QString imagePath = writeTestImage();
        QVERIFY2(!imagePath.isEmpty(), "Could not write the image to hand to setBackgroundImage().");
        QVERIFY2(host->setBackgroundImage(labelName, imagePath, 1, false), "setBackgroundImage() did not find the label.");
        QVERIFY2(host->resetBackgroundImage(labelName, false), "resetBackgroundImage() did not find the label.");

        QVERIFY2(!host->windowType(absentName).has_value(), "Host reports a window type for a label that was never created.");
        QVERIFY2(!host->windowGeometry(absentName).has_value(), "Host reports a geometry for a label that was never created.");
        QVERIFY2(!host->windowVisible(absentName).has_value(), "Host reports a visibility for a label that was never created.");
        QVERIFY2(!host->showWindow(absentName), "showWindow() found a label that was never created.");
    }

    // Core reaches a label only by name: Host hands the console the name and the
    // console resolves it against its own widget map. A forwarder that reported
    // success without acting would leave the label untouched, so each named
    // operation is checked on the widget rather than on its return value.
    void test_namedLabelOpsReachTheWidget()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString labelName = qsl("registryOpsLabel");
        const auto [created, message] = host->createLabel(QString(), labelName, 10, 20, 100, 50, true, false);
        QVERIFY2(created, qPrintable(message));
        TLabel* widget = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(widget, "Creating a label left the console's own widget map empty.");
        QWidget* const mainParent = widget->parentWidget();
        QVERIFY2(mainParent, "The label was created with no parent.");

        QVERIFY2(host->echoWindow(labelName, qsl("registry echo")), "echoWindow() did not find the label.");
        QCOMPARE(widget->text(), qsl("registry echo"));

        QVERIFY2(host->moveWindow(labelName, 33, 44), "moveWindow() did not find the label.");
        QCOMPARE(widget->pos(), QPoint(33, 44));

        QVERIFY2(host->resizeWindow(labelName, 120, 60), "resizeWindow() did not find the label.");
        QCOMPARE(widget->size(), QSize(120, 60));

        QCOMPARE(host->windowGeometry(labelName), std::optional<QRect>(QRect(33, 44, 120, 60)));

        QVERIFY2(host->hideWindow(labelName), "hideWindow() did not find the label.");
        QVERIFY2(widget->isHidden(), "hideWindow() left the label showing.");
        QCOMPARE(host->windowVisible(labelName), std::optional<bool>(false));

        QVERIFY2(host->showWindow(labelName), "showWindow() did not find the label.");
        QVERIFY2(!widget->isHidden(), "showWindow() left the label hidden.");
        QCOMPARE(host->windowVisible(labelName), std::optional<bool>(true));

        // setWindow() is the one named operation that has a destination to
        // resolve as well, and the label has to end up parented to it
        const QString userWindowName = qsl("registryOpsWindow");
        runLua(host, qsl("openUserWindow('%1')\n").arg(userWindowName));
        auto* dockWidget = host->mainConsoleView()->dockWidget(userWindowName);
        QVERIFY2(dockWidget, "The user window to move the label into was not created.");

        const auto [moved, moveMessage] = host->setWindow(userWindowName, labelName, 5, 6, true);
        QVERIFY2(moved, qPrintable(moveMessage));
        QCOMPARE(widget->parentWidget(), dockWidget->widget());
        QCOMPARE(widget->pos(), QPoint(5, 6));

        const auto [movedBack, moveBackMessage] = host->setWindow(qsl("main"), labelName, 7, 8, true);
        QVERIFY2(movedBack, qPrintable(moveBackMessage));
        QCOMPARE(widget->parentWidget(), mainParent);
        QCOMPARE(widget->pos(), QPoint(7, 8));
    }

    // The same for the named operations that restyle a label rather than move it.
    void test_namedLabelStyleOpsReachTheWidget()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString labelName = qsl("registryStyleLabel");
        const auto [created, message] = host->createLabel(QString(), labelName, 10, 20, 100, 50, true, false);
        QVERIFY2(created, qPrintable(message));
        TLabel* widget = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(widget, "Creating a label left the console's own widget map empty.");

        QVERIFY2(host->setClickthrough(labelName, true), "setClickthrough() did not find the label.");
        QVERIFY2(widget->testAttribute(Qt::WA_TransparentForMouseEvents), "setClickthrough() did not reach the widget.");
        QVERIFY2(host->setClickthrough(labelName, false), "setClickthrough() did not find the label.");
        QVERIFY2(!widget->testAttribute(Qt::WA_TransparentForMouseEvents), "Switching clickthrough back off did not reach the widget.");

        QVERIFY2(host->setLabelStyleSheet(labelName, qsl("padding: 3px;")), "setLabelStyleSheet() did not find the label.");
        QCOMPARE(widget->styleSheet(), qsl("padding: 3px;"));

        QVERIFY2(host->setLinkStyle(labelName, qsl("#ff0000"), qsl("#00ff00"), false), "setLinkStyle() did not find the label.");
        QCOMPARE(widget->mLinkColor, qsl("#ff0000"));
        QCOMPARE(widget->mLinkVisitedColor, qsl("#00ff00"));
        QVERIFY2(!widget->mLinkUnderline, "setLinkStyle() did not reach the widget's underlining.");
        QCOMPARE(widget->palette().color(QPalette::Active, QPalette::Link), QColor(255, 0, 0));

        QVERIFY2(host->resetLinkStyle(labelName), "resetLinkStyle() did not find the label.");
        QVERIFY2(widget->mLinkColor.isEmpty(), "resetLinkStyle() did not reach the widget.");
        QVERIFY2(widget->mLinkVisitedColor.isEmpty(), "resetLinkStyle() left the visited-link colour behind.");
        QVERIFY2(widget->mLinkUnderline, "resetLinkStyle() did not restore the widget's underlining.");

        widget->mVisitedLinks.insert(qsl("https://example.invalid/visited"));
        QVERIFY2(host->clearVisitedLinks(labelName), "clearVisitedLinks() did not find the label.");
        QVERIFY2(widget->mVisitedLinks.isEmpty(), "clearVisitedLinks() did not reach the widget.");

        QVERIFY2(host->setBackgroundColor(labelName, 12, 34, 56, 255), "setBackgroundColor() did not find the label.");
        QCOMPARE(widget->palette().color(QPalette::Window), QColor(12, 34, 56, 255));
        QCOMPARE(host->getBackgroundColor(labelName), std::optional<QColor>(QColor(12, 34, 56, 255)));

        QString imagePath = writeTestImage();
        QVERIFY2(!imagePath.isEmpty(), "Could not write the image to hand to setBackgroundImage().");
        QVERIFY2(host->setBackgroundImage(labelName, imagePath, 1, false), "setBackgroundImage() did not find the label.");
        QVERIFY2(!widget->pixmap().isNull(), "setBackgroundImage() did not reach the widget.");
        QVERIFY2(host->resetBackgroundImage(labelName, false), "resetBackgroundImage() did not find the label.");
        QVERIFY2(widget->pixmap().isNull(), "resetBackgroundImage() did not reach the widget.");
    }

    // Each of the three things a sub-console can be has to reach the registry
    // with its own model and the kind it was created as, and only a user window
    // brings a dock with it.
    void test_creatingSubConsolesRegistersTheirModels()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString miniName = qsl("registryMini");
        const QString userWindowName = qsl("registryUserWindow");
        const QString bufferName = qsl("registryBuffer");
        QVERIFY2(!host->windowRegistry().hasSubConsole(miniName), "The registry claims a sub-console that was never created.");

        const auto [mini, miniMessage] = host->createMiniConsole(QString(), miniName, 10, 20, 100, 50);
        QVERIFY2(mini, qPrintable(miniMessage));
        TConsole* miniWidget = host->mainConsoleView()->subConsoleWidget(miniName);
        QVERIFY2(miniWidget, "Creating a miniconsole left the console's own widget map empty.");
        QVERIFY2(host->windowRegistry().hasSubConsole(miniName), "Creating a miniconsole registered no model in the profile's window registry.");
        QCOMPARE(host->windowRegistry().subConsoleModel(miniName), &miniWidget->model());
        QCOMPARE(host->windowRegistry().subConsoleKind(miniName), std::optional<TWindowRegistry::SubConsoleKind>(TWindowRegistry::SubConsoleKind::MiniConsole));
        QVERIFY2(!host->windowRegistry().hasDockWidget(miniName), "A miniconsole was registered as having a dock widget.");
        QCOMPARE(host->windowType(miniName), std::optional<QString>(qsl("miniconsole")));

        const auto [userWindow, userWindowMessage] = host->openWindow(userWindowName, false, false, qsl("f"));
        QVERIFY2(userWindow, qPrintable(userWindowMessage));
        TConsole* userWindowWidget = host->mainConsoleView()->subConsoleWidget(userWindowName);
        QVERIFY2(userWindowWidget, "Creating a user window left the console's own widget map empty.");
        QCOMPARE(host->windowRegistry().subConsoleModel(userWindowName), &userWindowWidget->model());
        QCOMPARE(host->windowRegistry().subConsoleKind(userWindowName), std::optional<TWindowRegistry::SubConsoleKind>(TWindowRegistry::SubConsoleKind::UserWindow));
        QVERIFY2(host->windowRegistry().hasDockWidget(userWindowName), "Creating a user window registered no dock widget.");
        QCOMPARE(host->windowType(userWindowName), std::optional<QString>(qsl("userwindow")));

        QVERIFY2(host->createBuffer(bufferName), "createBuffer() refused a name that was not in use.");
        TConsole* bufferWidget = host->mainConsoleView()->subConsoleWidget(bufferName);
        QVERIFY2(bufferWidget, "Creating a buffer left the console's own widget map empty.");
        QCOMPARE(host->windowRegistry().subConsoleModel(bufferName), &bufferWidget->model());
        QCOMPARE(host->windowRegistry().subConsoleKind(bufferName), std::optional<TWindowRegistry::SubConsoleKind>(TWindowRegistry::SubConsoleKind::Buffer));
        QVERIFY2(!host->windowRegistry().hasDockWidget(bufferName), "A buffer was registered as having a dock widget.");
        QCOMPARE(host->windowType(bufferName), std::optional<QString>(qsl("buffer")));

        // Each carries a model of its own, and none of them is the main
        // console's - a registry that handed out one shared model would satisfy
        // every check above
        QVERIFY2(host->windowRegistry().subConsoleModel(miniName) != &host->mainConsoleModel(), "A miniconsole registered the main console's model.");
        QVERIFY2(host->windowRegistry().subConsoleModel(miniName) != host->windowRegistry().subConsoleModel(userWindowName), "Two sub-consoles registered the same model.");
        QVERIFY2(host->windowRegistry().subConsoleModel(miniName) != host->windowRegistry().subConsoleModel(bufferName), "Two sub-consoles registered the same model.");
    }

    // Deleting a sub-console has to take its model - and, for a user window, its
    // dock - back out, or the name stays taken. The delete is deferred, so the
    // destructor runs after a replacement may already hold the name.
    void test_deletingASubConsoleDeregistersItsModel()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString miniName = qsl("registryDeletedMini");
        const auto [mini, miniMessage] = host->createMiniConsole(QString(), miniName, 0, 0, 40, 40);
        QVERIFY2(mini, qPrintable(miniMessage));
        const TConsoleModel* firstModel = host->windowRegistry().subConsoleModel(miniName);
        QVERIFY2(firstModel, "Creating a miniconsole registered no model in the profile's window registry.");
        const QPointer<TConsole> firstWidget = host->mainConsoleView()->subConsoleWidget(miniName);
        QVERIFY2(firstWidget, "Creating a miniconsole left no widget in the console's own map.");

        const auto [deleted, deleteMessage] = host->deleteMiniConsole(miniName);
        QVERIFY2(deleted, qPrintable(deleteMessage));
        QVERIFY2(!host->windowRegistry().hasSubConsole(miniName), "Deleting a miniconsole left its model in the profile's window registry.");
        QVERIFY2(!host->windowRegistry().subConsoleModel(miniName), "Deleting a miniconsole left a stale model handle in the profile's window registry.");
        QVERIFY2(!host->windowType(miniName).has_value(), "Host still reports a window type for the deleted miniconsole.");

        const auto [recreated, recreateMessage] = host->createMiniConsole(QString(), miniName, 0, 0, 40, 40);
        QVERIFY2(recreated, qPrintable(qsl("The name of a deleted miniconsole could not be used again: %1").arg(recreateMessage)));
        const TConsoleModel* secondModel = host->windowRegistry().subConsoleModel(miniName);
        QVERIFY2(secondModel, "The replacement miniconsole registered no model.");
        QVERIFY2(secondModel != firstModel, "The replacement miniconsole registered the model of the one it replaced.");
        const QPointer<TConsole> secondWidget = host->mainConsoleView()->subConsoleWidget(miniName);

        // deleteMiniConsole() only defers the widget's destruction, so the first
        // console's destructor runs from here - after its replacement has taken
        // the name. Deregistration is identity-checked for exactly this. Waiting
        // on the widget itself rather than on a fixed delay, because the whole
        // point of the assertion below is that the destructor has already run.
        QTRY_VERIFY_WITH_TIMEOUT(firstWidget.isNull(), 5s);
        QVERIFY2(host->windowRegistry().subConsoleModel(miniName) == secondModel,
                 qPrintable(qsl("The deferred destruction of a deleted miniconsole evicted the replacement that had taken its name: registered %1, expected %2, the deleted one was %3, the console's "
                                "own widget map holds %4, the replacement widget is %5.")
                                    .arg(QString::number(reinterpret_cast<quintptr>(host->windowRegistry().subConsoleModel(miniName)), 16),
                                         QString::number(reinterpret_cast<quintptr>(secondModel), 16),
                                         QString::number(reinterpret_cast<quintptr>(firstModel), 16),
                                         QString::number(reinterpret_cast<quintptr>(host->mainConsoleView()->subConsoleWidget(miniName)), 16),
                                         secondWidget.isNull() ? qsl("destroyed") : qsl("alive"))));
        QVERIFY2(host->mainConsoleView()->subConsoleWidget(miniName), "The replacement miniconsole lost its widget.");

        // A user window goes the same way, and has to surrender its dock too
        const QString userWindowName = qsl("registryDeletedUserWindow");
        const auto [userWindow, userWindowMessage] = host->openWindow(userWindowName, false, false, qsl("f"));
        QVERIFY2(userWindow, qPrintable(userWindowMessage));
        QVERIFY2(host->windowRegistry().hasDockWidget(userWindowName), "Creating a user window registered no dock widget.");

        const auto [windowDeleted, windowDeleteMessage] = host->deleteMiniConsole(userWindowName);
        QVERIFY2(windowDeleted, qPrintable(windowDeleteMessage));
        QVERIFY2(!host->windowRegistry().hasSubConsole(userWindowName), "Deleting a user window left its model in the profile's window registry.");
        QVERIFY2(!host->windowRegistry().hasDockWidget(userWindowName), "Deleting a user window left its dock in the profile's window registry.");
        QVERIFY2(!host->windowType(userWindowName).has_value(), "Host still reports a window type for the deleted user window.");
    }

    // A miniconsole created into a user window is parented into that window's
    // dock, so deleting the window destroys it as a Qt child - nothing takes its
    // name out of the registry along the way, and no close event reaches it
    // either. ~TConsole's deregistration is the only thing that clears it.
    void test_deletingAUserWindowDeregistersTheMiniConsolesInsideIt()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString userWindowName = qsl("registryNestingUserWindow");
        const auto [userWindow, userWindowMessage] = host->openWindow(userWindowName, false, false, qsl("f"));
        QVERIFY2(userWindow, qPrintable(userWindowMessage));
        QVERIFY2(host->windowRegistry().hasDockWidget(userWindowName), "Creating a user window registered no dock widget.");

        const QString nestedName = qsl("registryNestedMini");
        const auto [nested, nestedMessage] = host->createMiniConsole(userWindowName, nestedName, 0, 0, 40, 40);
        QVERIFY2(nested, qPrintable(nestedMessage));
        const QPointer<TConsole> nestedWidget = host->mainConsoleView()->subConsoleWidget(nestedName);
        QVERIFY2(nestedWidget, "Creating a miniconsole inside a user window left no widget in the console's own map.");
        QCOMPARE(host->windowType(nestedName), std::optional<QString>(qsl("miniconsole")));
        QVERIFY2(!host->windowRegistry().hasDockWidget(nestedName), "A miniconsole inside a user window was registered as having a dock of its own.");

        const auto [windowDeleted, windowDeleteMessage] = host->deleteMiniConsole(userWindowName);
        QVERIFY2(windowDeleted, qPrintable(windowDeleteMessage));
        QVERIFY2(!host->windowRegistry().hasSubConsole(userWindowName), "Deleting a user window left its own model in the profile's window registry.");

        // Still registered at this point, because the dock is only queued for
        // deletion. That is what makes the assertion after the wait a test of
        // the destructor's deregistration and of nothing else.
        QVERIFY2(host->windowRegistry().hasSubConsole(nestedName), "Deleting a user window deregistered the miniconsole inside it before the widget was destroyed.");

        QTRY_VERIFY_WITH_TIMEOUT(nestedWidget.isNull(), 5s);
        QVERIFY2(!host->windowRegistry().hasSubConsole(nestedName), "Destroying a user window left the miniconsole inside it in the profile's window registry.");
        QVERIFY2(!host->windowType(nestedName).has_value(), "Host still reports a window type for a miniconsole destroyed with the user window it was in.");
    }

    // Nothing removes that miniconsole from the console's own map - the map is
    // never told its Qt child went away - so the entry has to read back as null
    // rather than as the address of a freed console. Held as a raw pointer the
    // map hands that address out, the by-name operations below write through
    // it, and the name is unusable for ever after because every create path
    // sees the entry and refuses.
    void test_aDeadNestedMiniConsoleIsASafeMissInTheViewMap()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString userWindowName = qsl("registryStaleUserWindow");
        const auto [userWindow, userWindowMessage] = host->openWindow(userWindowName, false, false, qsl("f"));
        QVERIFY2(userWindow, qPrintable(userWindowMessage));
        const QString nestedName = qsl("registryStaleNestedMini");
        const auto [nested, nestedMessage] = host->createMiniConsole(userWindowName, nestedName, 0, 0, 40, 40);
        QVERIFY2(nested, qPrintable(nestedMessage));
        const QPointer<TConsole> nestedWidget = host->mainConsoleView()->subConsoleWidget(nestedName);
        QVERIFY2(nestedWidget, "Creating a miniconsole inside a user window left no widget in the console's own map.");

        const auto [windowDeleted, windowDeleteMessage] = host->deleteMiniConsole(userWindowName);
        QVERIFY2(windowDeleted, qPrintable(windowDeleteMessage));
        QTRY_VERIFY_WITH_TIMEOUT(nestedWidget.isNull(), 5s);

        // First, because the ones after it act on whatever this hands back
        QVERIFY2(!host->mainConsoleView()->subConsoleWidget(nestedName), "The console's own map still hands out a miniconsole destroyed with the user window it was in.");
        QVERIFY2(!host->mainConsoleView()->moveSubConsole(nestedName, 5, 6), "Moving a destroyed miniconsole by name reported success.");
        QVERIFY2(!host->mainConsoleView()->showSubConsole(nestedName), "Showing a destroyed miniconsole by name reported success.");
        QVERIFY2(!host->windowGeometry(nestedName).has_value(), "A destroyed miniconsole still reported a geometry.");

        const auto [recreated, recreateMessage] = host->createMiniConsole(QString(), nestedName, 0, 0, 40, 40);
        QVERIFY2(recreated, qPrintable(qsl("The name of a miniconsole destroyed with its user window could not be used again: %1").arg(recreateMessage)));
        QVERIFY2(host->mainConsoleView()->subConsoleWidget(nestedName), "The replacement miniconsole is not in the console's own map.");
        QVERIFY2(host->windowRegistry().hasSubConsole(nestedName), "The replacement miniconsole is not in the profile's window registry.");
    }

    // Resetting the profile destroys every sub-console the console built without
    // going anywhere near deleteMiniConsole(), so that path has to clear the
    // registry as well - and it walks its own map while the removals empty it.
    void test_resettingTheMainConsoleDeregistersItsSubConsoles()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString miniName = qsl("registryResetMini");
        const QString userWindowName = qsl("registryResetUserWindow");
        const QString bufferName = qsl("registryResetBuffer");
        const auto [mini, miniMessage] = host->createMiniConsole(QString(), miniName, 0, 0, 40, 40);
        QVERIFY2(mini, qPrintable(miniMessage));
        const auto [userWindow, userWindowMessage] = host->openWindow(userWindowName, false, false, qsl("f"));
        QVERIFY2(userWindow, qPrintable(userWindowMessage));
        QVERIFY2(host->createBuffer(bufferName), "createBuffer() refused a name that was not in use.");

        host->mainConsoleView()->resetMainConsole();

        QVERIFY2(!host->windowRegistry().hasSubConsole(miniName), "Resetting the main console left a miniconsole in the profile's window registry.");
        QVERIFY2(!host->windowRegistry().hasSubConsole(userWindowName), "Resetting the main console left a user window in the profile's window registry.");
        QVERIFY2(!host->windowRegistry().hasSubConsole(bufferName), "Resetting the main console left a buffer in the profile's window registry.");
        QVERIFY2(!host->windowRegistry().hasDockWidget(userWindowName), "Resetting the main console left a user window's dock in the profile's window registry.");

        const auto [recreated, recreateMessage] = host->createMiniConsole(QString(), miniName, 0, 0, 40, 40);
        QVERIFY2(recreated, qPrintable(qsl("The name of a sub-console the reset destroyed could not be used again: %1").arg(recreateMessage)));
    }

    // Closing the profile takes the console down and every sub-console with it.
    // Host outlives that, and walks the registry to close them: the walk reads a
    // detached snapshot of the names because closing a user window takes both its
    // own entry and its dock's out from under it.
    void test_destroyingTheViewDeregistersItsSubConsoles()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString miniName = qsl("registryOrphanedMini");
        const QString userWindowName = qsl("registryOrphanedUserWindow");
        const QString bufferName = qsl("registryOrphanedBuffer");
        const auto [mini, miniMessage] = host->createMiniConsole(QString(), miniName, 0, 0, 40, 40);
        QVERIFY2(mini, qPrintable(miniMessage));
        const auto [userWindow, userWindowMessage] = host->openWindow(userWindowName, false, false, qsl("f"));
        QVERIFY2(userWindow, qPrintable(userWindowMessage));
        QVERIFY2(host->createBuffer(bufferName), "createBuffer() refused a name that was not in use.");
        const QStringList before = host->windowRegistry().subConsoleNames();
        QVERIFY2(before.contains(miniName) && before.contains(userWindowName) && before.contains(bufferName),
                 qPrintable(qsl("Not every sub-console reached the registry to start with: %1").arg(before.join(QChar::Space))));

        destroyTheView(host);

        const QStringList after = host->windowRegistry().subConsoleNames();
        QVERIFY2(!after.contains(miniName), "Destroying the console left a miniconsole in the profile's window registry, pointing at a model that has gone.");
        QVERIFY2(!after.contains(userWindowName), "Destroying the console left a user window in the profile's window registry, pointing at a model that has gone.");
        QVERIFY2(!after.contains(bufferName), "Destroying the console left a buffer in the profile's window registry, pointing at a model that has gone.");
        QVERIFY2(!host->windowRegistry().hasDockWidget(userWindowName), "Destroying the console left a user window's dock in the profile's window registry.");
    }

    // The names accessor is the primitive every walk-and-close caller relies on,
    // so it has to hand back a list that survives what the walk does to the
    // registry underneath it.
    void test_subConsoleNamesAreADetachedSnapshot()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString firstName = qsl("registrySnapshotOne");
        const QString secondName = qsl("registrySnapshotTwo");
        const auto [first, firstMessage] = host->createMiniConsole(QString(), firstName, 0, 0, 40, 40);
        QVERIFY2(first, qPrintable(firstMessage));
        const auto [second, secondMessage] = host->openWindow(secondName, false, false, qsl("f"));
        QVERIFY2(second, qPrintable(secondMessage));

        const QStringList names = host->windowRegistry().subConsoleNames();
        QVERIFY2(names.contains(firstName) && names.contains(secondName), qPrintable(qsl("Not every sub-console reached the snapshot: %1").arg(names.join(QChar::Space))));

        const auto [deleted, deleteMessage] = host->deleteMiniConsole(secondName);
        QVERIFY2(deleted, qPrintable(deleteMessage));
        QVERIFY2(!host->windowRegistry().hasSubConsole(secondName), "Deleting the user window left it in the registry, so the snapshot is not being tested against a real removal.");
        QVERIFY2(names.contains(firstName) && names.contains(secondName), "Removing a sub-console changed a snapshot of the names that had already been taken.");
    }

    // Host answers "is there a sub-console called this, and what is it" from the
    // registry alone, including every refusal that turns on the name being taken.
    void test_coreSubConsoleLookupsReadTheRegistry()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString miniName = qsl("registryLookupMini");
        const QString userWindowName = qsl("registryLookupUserWindow");
        const QString bufferName = qsl("registryLookupBuffer");
        const QString absentName = qsl("registryNoSuchWindow");
        const auto [mini, miniMessage] = host->createMiniConsole(QString(), miniName, 10, 20, 100, 50);
        QVERIFY2(mini, qPrintable(miniMessage));
        const auto [userWindow, userWindowMessage] = host->openWindow(userWindowName, false, false, qsl("f"));
        QVERIFY2(userWindow, qPrintable(userWindowMessage));
        QVERIFY2(host->createBuffer(bufferName), "createBuffer() refused a name that was not in use.");

        QCOMPARE(host->windowGeometry(miniName), std::optional<QRect>(QRect(10, 20, 100, 50)));
        QCOMPARE(host->windowVisible(miniName), std::optional<bool>(true));

        // The name is taken, and every one of these refusals is the registry's
        // answer rather than a widget lookup
        QVERIFY2(!host->createBuffer(bufferName), "A second buffer was created under a name already in use.");
        const auto [secondWindow, secondWindowMessage] = host->createMiniConsole(QString(), userWindowName, 0, 0, 10, 10);
        QVERIFY2(!secondWindow, "A miniconsole was created under the name of an existing user window.");
        QCOMPARE(secondWindowMessage, qsl("miniconsole/userwindow '%1' already exists").arg(userWindowName));
        const auto [label, labelMessage] = host->createLabel(QString(), miniName, 0, 0, 10, 10, true, false);
        QVERIFY2(!label, "A label was created under the name of an existing miniconsole.");
        QCOMPARE(labelMessage, qsl("a miniconsole/userwindow with the name '%1' already exists").arg(miniName));
        const auto [moved, moveMessage] = host->setWindow(qsl("main"), userWindowName, 0, 0, true);
        QVERIFY2(!moved, "setWindow() agreed to move the base of a floating user window.");
        QCOMPARE(moveMessage, qsl("element '%1' is the base of a floating/dockable user window and may not be moved").arg(userWindowName));

        // Reusing a miniconsole's name moves and resizes the one that is there,
        // and says so rather than reporting success
        const auto [reused, reuseMessage] = host->createMiniConsole(QString(), miniName, 30, 40, 60, 70);
        QVERIFY2(!reused, "Reusing a miniconsole's name reported the creation of a second one.");
        QCOMPARE(reuseMessage, qsl("miniconsole '%1' already exists, moving/resizing '%1'").arg(miniName));
        QCOMPARE(host->windowGeometry(miniName), std::optional<QRect>(QRect(30, 40, 60, 70)));

        // getLines() reads the model the registry holds, with no widget in between
        QVERIFY2(host->echoWindow(bufferName, qsl("registry buffer line")), "echoWindow() did not find the buffer.");
        const auto [gotLines, lines] = host->getLines(bufferName, 0, 2);
        QVERIFY2(gotLines, qPrintable(lines.join(QChar::Space)));
        QVERIFY2(lines.join(QChar::Space).contains(qsl("registry buffer line")), qPrintable(qsl("getLines() did not read the buffer's own model: %1").arg(lines.join(QChar::Space))));

        QVERIFY2(!host->windowType(absentName).has_value(), "Host reports a window type for a sub-console that was never created.");
        QVERIFY2(!host->windowGeometry(absentName).has_value(), "Host reports a geometry for a sub-console that was never created.");
        QVERIFY2(!host->windowVisible(absentName).has_value(), "Host reports a visibility for a sub-console that was never created.");
        QVERIFY2(!host->showWindow(absentName), "showWindow() found a sub-console that was never created.");
        QVERIFY2(!host->closeWindow(absentName), "closeWindow() found a sub-console that was never created.");
        QVERIFY2(!host->pasteWindow(absentName), "pasteWindow() found a sub-console that was never created.");
        QCOMPARE(host->calcFontSize(absentName), QSize(-1, -1));
        const auto [absentLines, absentMessage] = host->getLines(absentName, 0, 1);
        QVERIFY2(!absentLines, "getLines() found a sub-console that was never created.");
        QCOMPARE(absentMessage, QStringList({qsl("mini console, user window or buffer '%1' not found").arg(absentName)}));
    }

    // Core reaches a sub-console only by name: Host hands the console the name
    // and the console resolves it against its own widget map. A forwarder that
    // reported success without acting would leave the widget untouched, so each
    // named operation is checked on the widget rather than on its return value.
    void test_namedSubConsoleOpsReachTheWidget()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString miniName = qsl("registryOpsMini");
        const auto [mini, miniMessage] = host->createMiniConsole(QString(), miniName, 10, 20, 100, 50);
        QVERIFY2(mini, qPrintable(miniMessage));
        TConsole* widget = host->mainConsoleView()->subConsoleWidget(miniName);
        QVERIFY2(widget, "Creating a miniconsole left the console's own widget map empty.");
        QWidget* const mainParent = widget->parentWidget();
        QVERIFY2(mainParent, "The miniconsole was created with no parent.");

        QVERIFY2(host->echoWindow(miniName, qsl("registry echo")), "echoWindow() did not find the miniconsole.");
        QVERIFY2(joinedBuffer(widget->buffer).contains(qsl("registry echo")), "echoWindow() did not reach the miniconsole's buffer.");

        QVERIFY2(host->moveWindow(miniName, 33, 44), "moveWindow() did not find the miniconsole.");
        QCOMPARE(widget->pos(), QPoint(33, 44));

        QVERIFY2(host->resizeWindow(miniName, 120, 60), "resizeWindow() did not find the miniconsole.");
        QCOMPARE(widget->size(), QSize(120, 60));
        QCOMPARE(host->windowGeometry(miniName), std::optional<QRect>(QRect(33, 44, 120, 60)));

        QVERIFY2(host->hideWindow(miniName), "hideWindow() did not find the miniconsole.");
        QVERIFY2(widget->isHidden(), "hideWindow() left the miniconsole showing.");
        QVERIFY2(host->showWindow(miniName), "showWindow() did not find the miniconsole.");
        QVERIFY2(!widget->isHidden(), "showWindow() left the miniconsole hidden.");
        QVERIFY2(host->closeWindow(miniName), "closeWindow() did not find the miniconsole.");
        QVERIFY2(widget->isHidden(), "closeWindow() left the miniconsole showing.");
        QVERIFY2(host->showWindow(miniName), "showWindow() did not find the miniconsole.");

        QVERIFY2(host->pasteWindow(miniName), "pasteWindow() did not find the miniconsole.");

        const QSize fontSize = host->calcFontSize(miniName);
        QVERIFY2(fontSize.width() > 0 && fontSize.height() > 0, "calcFontSize() did not measure the miniconsole's own pane.");

        QVERIFY2(host->setBackgroundColor(miniName, 12, 34, 56, 255), "setBackgroundColor() did not find the miniconsole.");
        QCOMPARE(widget->mBgColor, QColor(12, 34, 56, 255));
        QCOMPARE(host->getBackgroundColor(miniName), std::optional<QColor>(QColor(12, 34, 56, 255)));

        QVERIFY2(host->setCommandBackgroundColor(miniName, 1, 2, 3, 255), "setCommandBackgroundColor() did not find the miniconsole.");
        QCOMPARE(widget->mCommandBgColor, QColor(1, 2, 3, 255));
        QVERIFY2(host->setCommandForegroundColor(miniName, 4, 5, 6, 255), "setCommandForegroundColor() did not find the miniconsole.");
        QCOMPARE(widget->mCommandFgColor, QColor(4, 5, 6, 255));

        QString imagePath = writeTestImage();
        QVERIFY2(!imagePath.isEmpty(), "Could not write the image to hand to setBackgroundImage().");
        QVERIFY2(host->setBackgroundImage(miniName, imagePath, 1, false), "setBackgroundImage() did not find the miniconsole.");
        QCOMPARE(widget->mBgImageMode, 1);
        QCOMPARE(widget->mBgImagePath, imagePath);
        QVERIFY2(host->resetBackgroundImage(miniName, false), "resetBackgroundImage() did not find the miniconsole.");
        QCOMPARE(widget->mBgImageMode, 0);

        // setWindow() is the one named operation with a destination to resolve as
        // well, and the miniconsole has to end up parented to it
        const QString userWindowName = qsl("registryOpsHostWindow");
        const auto [userWindow, userWindowMessage] = host->openWindow(userWindowName, false, false, qsl("f"));
        QVERIFY2(userWindow, qPrintable(userWindowMessage));
        TDockWidget* dockWidget = host->mainConsoleView()->dockWidget(userWindowName);
        QVERIFY2(dockWidget, "The user window to move the miniconsole into was not created.");

        const auto [moved, moveMessage] = host->setWindow(userWindowName, miniName, 5, 6, true);
        QVERIFY2(moved, qPrintable(moveMessage));
        QCOMPARE(widget->parentWidget(), dockWidget->widget());
        QCOMPARE(widget->pos(), QPoint(5, 6));

        const auto [movedBack, moveBackMessage] = host->setWindow(qsl("main"), miniName, 7, 8, true);
        QVERIFY2(movedBack, qPrintable(moveBackMessage));
        QCOMPARE(widget->parentWidget(), mainParent);
        QCOMPARE(widget->pos(), QPoint(7, 8));
    }

    // A user window is moved, resized, shown and read back through its dock
    // rather than through the console inside it, so every named operation has to
    // fold the dock in behind the same name.
    void test_namedUserWindowOpsReachItsDock()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString userWindowName = qsl("registryDockOpsWindow");
        const auto [userWindow, userWindowMessage] = host->openWindow(userWindowName, false, true, qsl("r"));
        QVERIFY2(userWindow, qPrintable(userWindowMessage));
        TDockWidget* dockWidget = host->mainConsoleView()->dockWidget(userWindowName);
        QVERIFY2(dockWidget, "Creating a user window left the console's own dock map empty.");
        TConsole* widget = host->mainConsoleView()->subConsoleWidget(userWindowName);
        QVERIFY2(widget, "Creating a user window left the console's own widget map empty.");
        QVERIFY2(!dockWidget->isFloating(), "The user window was asked to dock on the right but came up floating, so floating it is not a change.");

        // Resizing has to float the dock first: a docked one is sized by the main
        // window's layout
        QVERIFY2(host->resizeWindow(userWindowName, 320, 240), "resizeWindow() did not find the user window.");
        QVERIFY2(dockWidget->isFloating(), "resizeWindow() left the user window docked, where its size is not its own.");
        QCOMPARE(dockWidget->size(), QSize(320, 240));

        // and the geometry read back is the dock's, not the console's
        QVERIFY2(QRect(widget->pos(), widget->size()) != QRect(dockWidget->pos(), dockWidget->size()),
                 "The user window's console and its dock have the same geometry, so reading the wrong one cannot be detected.");
        QCOMPARE(host->windowGeometry(userWindowName), std::optional<QRect>(QRect(dockWidget->pos(), dockWidget->size())));

        QVERIFY2(host->hideWindow(userWindowName), "hideWindow() did not find the user window.");
        QVERIFY2(dockWidget->isHidden(), "hideWindow() left the user window's dock showing.");
        QCOMPARE(host->windowVisible(userWindowName), std::optional<bool>(false));
        QVERIFY2(host->showWindow(userWindowName), "showWindow() did not find the user window.");
        QVERIFY2(!dockWidget->isHidden(), "showWindow() left the user window's dock hidden.");
        QCOMPARE(host->windowVisible(userWindowName), std::optional<bool>(true));

        // The profile's stylesheet reaches every dock by way of the console
        const QString styleSheet = qsl("QDockWidget { border: 2px solid #123456; }");
        QVERIFY2(host->setProfileStyleSheet(styleSheet), "setProfileStyleSheet() was refused.");
        QCOMPARE(host->mainConsoleView()->styleSheet(), styleSheet);
        QCOMPARE(dockWidget->styleSheet(), styleSheet);

        // and the layout-changed flag is raised and cleared on the dock, by name.
        // Floating the dock above already raised it, so that is cleared first.
        host->commitLayoutUpdates();
        QVERIFY2(!dockWidget->property("layoutChanged").toBool(), "Committing the layout updates left the dock's flag raised.");
        host->setDockLayoutUpdated(userWindowName);
        QVERIFY2(dockWidget->property("layoutChanged").toBool(), "setDockLayoutUpdated() did not reach the dock widget.");
        QVERIFY2(host->commitLayoutUpdates(), "commitLayoutUpdates() did not report the dock's raised flag.");
        QVERIFY2(!dockWidget->property("layoutChanged").toBool(), "commitLayoutUpdates() left the dock's flag raised.");
    }

    // openWindow() shows a user window and docks or floats it where it is told,
    // refusing names that are something else and areas it does not know.
    void test_openWindowShowsAndPlacesTheUserWindow()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        QCOMPARE(host->openWindow(QString(), false, true, QString()), std::make_pair(false, qsl("an userwindow cannot have an empty string as its name")));

        const QString miniConsoleName = qsl("openWindowMiniConsole");
        QVERIFY2(host->createMiniConsole(qsl("main"), miniConsoleName, 0, 0, 50, 50).first, "The miniconsole was not created.");
        QCOMPARE(host->openWindow(miniConsoleName, false, true, QString()), std::make_pair(false, qsl("userwindow '%1' already exists").arg(miniConsoleName)));
        QVERIFY2(!host->mainConsoleView()->dockWidget(miniConsoleName), "Refusing a miniconsole's name still made a dock for it.");

        const QString name = qsl("openWindowPlacement");
        const std::pair<bool, QString> opened{true, QString()};
        QCOMPARE(host->openWindow(name, false, false, QString()), opened);
        TDockWidget* dockWidget = host->mainConsoleView()->dockWidget(name);
        QVERIFY2(dockWidget, "openWindow() made no dock.");
        QCOMPARE(host->mainConsoleView()->subConsoleWidget(name)->getType(), TConsole::UserWindow);
        QVERIFY2(!dockWidget->isHidden(), "openWindow() left the new user window hidden.");
        QCOMPARE(dockWidget->allowedAreas(), Qt::NoDockWidgetArea);
        QCOMPARE(mudlet::self()->dockWidgetArea(dockWidget), Qt::RightDockWidgetArea);
        QVERIFY2(!dockWidget->hasLayoutAlready, "openWindow() marked the layout as loaded when it was told not to load it.");

        // Re-opening shows the same dock again rather than refusing the name
        QVERIFY2(host->hideWindow(name), "hideWindow() did not find the user window.");
        QCOMPARE(host->openWindow(name, false, true, QString()), opened);
        QCOMPARE(host->mainConsoleView()->dockWidget(name), dockWidget);
        QVERIFY2(!dockWidget->isHidden(), "Re-opening the user window left it hidden.");
        QCOMPARE(dockWidget->allowedAreas(), Qt::AllDockWidgetAreas);

        // Floating it between each docking tells a dock that stayed put from one
        // that went where it was sent
        const QList<std::pair<QString, Qt::DockWidgetArea>> areas{{qsl("l"), Qt::LeftDockWidgetArea},
                                                                  {qsl("t"), Qt::TopDockWidgetArea},
                                                                  {qsl("b"), Qt::BottomDockWidgetArea},
                                                                  {qsl("r"), Qt::RightDockWidgetArea},
                                                                  {qsl("left"), Qt::LeftDockWidgetArea},
                                                                  {qsl("top"), Qt::TopDockWidgetArea},
                                                                  {qsl("bottom"), Qt::BottomDockWidgetArea},
                                                                  {qsl("right"), Qt::RightDockWidgetArea}};
        bool floatingWord = false;
        for (const auto& [area, expected] : areas) {
            const QString floating = floatingWord ? qsl("floating") : qsl("f");
            floatingWord = !floatingWord;
            QCOMPARE(host->openWindow(name, false, true, floating), opened);
            QVERIFY2(dockWidget->isFloating(), qPrintable(qsl("Area '%1' did not float the user window.").arg(floating)));
            QCOMPARE(host->openWindow(name, false, true, area), opened);
            QVERIFY2(!dockWidget->isFloating(), qPrintable(qsl("Area '%1' left the user window floating.").arg(area)));
            QCOMPARE(mudlet::self()->dockWidgetArea(dockWidget), expected);
        }

        // An unknown area is refused, but only once the window is showing
        QVERIFY2(host->hideWindow(name), "hideWindow() did not find the user window.");
        QCOMPARE(host->openWindow(name, false, true, qsl("middle")),
                 std::make_pair(false, qsl(R"(docking option "middle" not available. available docking options are "t" top, "b" bottom, "r" right, "l" left and "f" floating)")));
        QVERIFY2(!dockWidget->isHidden(), "Refusing an unknown area left the user window hidden.");
        QCOMPARE(mudlet::self()->dockWidgetArea(dockWidget), Qt::RightDockWidgetArea);
        QVERIFY2(!dockWidget->isFloating(), "Refusing an unknown area floated the user window.");

        // The first open that asks for the saved layout restores it; later ones
        // leave the window where the script has since put it.
        auto removeLayout = qScopeGuard([]() {
            QFile::remove(MudletApp::getMudletPath(enums::mainDataItemPath, qsl("windowLayout.dat")));
            QFile::remove(MudletApp::getMudletPath(enums::mainDataItemPath, qsl("windowLayoutGeometry.dat")));
        });
        QCOMPARE(host->openWindow(name, false, true, qsl("l")), opened);
        runLua(host, qsl("layoutSavedForOpenWindow = tostring(saveWindowLayout())\n"));
        QCOMPARE(luaGlobalString(host, "layoutSavedForOpenWindow"), qsl("true"));
        QCOMPARE(host->openWindow(name, false, true, qsl("b")), opened);
        QCOMPARE(mudlet::self()->dockWidgetArea(dockWidget), Qt::BottomDockWidgetArea);
        QCOMPARE(host->openWindow(name, true, true, QString()), opened);
        QVERIFY2(dockWidget->hasLayoutAlready, "Loading the layout did not mark it as loaded.");
        QCOMPARE(mudlet::self()->dockWidgetArea(dockWidget), Qt::LeftDockWidgetArea);
        QCOMPARE(host->openWindow(name, false, true, qsl("b")), opened);
        QCOMPARE(host->openWindow(name, true, true, QString()), opened);
        QCOMPARE(mudlet::self()->dockWidgetArea(dockWidget), Qt::BottomDockWidgetArea);

        // A miniconsole inside a user window is destroyed with it, later and
        // without being deregistered, so its name is only free once that has run
        const QString childName = qsl("openWindowChildConsole");
        QVERIFY2(host->createMiniConsole(name, childName, 0, 0, 50, 50).first, "The miniconsole inside the user window was not created.");
        const QPointer<TConsole> child = host->mainConsoleView()->subConsoleWidget(childName);
        QVERIFY2(host->deleteMiniConsole(name).first, "The user window was not deleted.");
        QCOMPARE(host->openWindow(childName, false, true, QString()), std::make_pair(false, qsl("userwindow '%1' already exists").arg(childName)));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(child.isNull(), "The miniconsole inside the deleted user window was never destroyed.");
        QCOMPARE(host->openWindow(childName, false, true, QString()), opened);
        QCOMPARE(host->mainConsoleView()->subConsoleWidget(childName)->getType(), TConsole::UserWindow);
    }

    // mudlet::slot_tabMoved() pairs each tab with its console by the console's
    // HostName property, so renaming a profile has to rename that too.
    void test_renamingAProfileRenamesItsConsoleWidget()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        QCOMPARE(host->mainConsoleView()->property("HostName").toString(), mHostname);

        const QString newName = qsl("Test-ConsoleModelRenamed");
        auto restoreName = qScopeGuard([host, this]() {
            host->setName(mHostname);
        });
        host->setName(newName);
        QCOMPARE(host->mainConsoleView()->property("HostName").toString(), newName);
    }

    // New borders lay the main console out again, and scripts hear the room
    // they leave: the console's own size less the borders and the command line.
    void test_newBordersRaiseTheResizeEventForTheRoomTheyLeave()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");
        const QSize consoleSize = host->mainConsoleView()->size();
        QVERIFY2(consoleSize.width() != consoleSize.height(), "The console is square, so a width and height swapped over would go unnoticed.");

        runLua(host,
               qsl("borderResizeWidth, borderResizeHeight = -1, -1\n"
                   "registerAnonymousEventHandler('sysWindowResizeEvent', function(_, w, h) borderResizeWidth, borderResizeHeight = w, h end)\n"));
        host->setUserBorders(QMargins(30, 20, 10, 5));

        QCOMPARE(host->mainConsoleView()->size(), consoleSize);
        QCOMPARE(luaGlobalNumber(host, "borderResizeWidth"), consoleSize.width() - 30 - 10);
        QCOMPARE(luaGlobalNumber(host, "borderResizeHeight"), consoleSize.height() - 20 - 5 - host->mainConsoleView()->mpCommandLine->height());
    }

    // Every profile's sub-consoles are restyled when the application palette
    // changes, and that walk reads the registry rather than the view's map.
    void test_changingAllHostColoursWalksEverySubConsole()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString miniName = qsl("registryRecolouredMini");
        const auto [mini, miniMessage] = host->createMiniConsole(QString(), miniName, 0, 0, 40, 40);
        QVERIFY2(mini, qPrintable(miniMessage));
        TConsole* widget = host->mainConsoleView()->subConsoleWidget(miniName);
        QVERIFY2(widget, "Creating a miniconsole left the console's own widget map empty.");
        QVERIFY2(widget->mpMainDisplay, "The miniconsole has no display to restyle.");

        QVERIFY2(host->setBackgroundColor(miniName, 12, 34, 56, 255), "setBackgroundColor() did not find the miniconsole.");
        const QString sentinel = qsl("QWidget#MainDisplay{background-color: rgba(0,0,0,0);}");
        widget->mpMainDisplay->setStyleSheet(sentinel);

        HostManager::self()->changeAllHostColour(host);

        QVERIFY2(widget->mpMainDisplay->styleSheet() != sentinel, "Changing every host's colours did not reach the miniconsole.");
        QVERIFY2(widget->mpMainDisplay->styleSheet().contains(qsl("12,34,56")),
                 qPrintable(qsl("The miniconsole was restyled with something other than its own background colour: %1").arg(widget->mpMainDisplay->styleSheet())));
    }

    // Resetting the profile destroys every scroll box, command line and text box
    // the console built without going near any of the delete paths, so that walk
    // has to clear the registry too - and it empties the maps it is walking as it
    // goes.
    void test_resettingTheMainConsoleDeregistersItsPlainWindows()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString scrollBoxName = qsl("registryResetScrollBox");
        const QString commandLineName = qsl("registryResetCommandLine");
        const QString textBoxName = qsl("registryResetTextBox");
        const auto [scrollBox, scrollBoxMessage] = host->createScrollBox(QString(), scrollBoxName, 0, 0, 40, 40);
        QVERIFY2(scrollBox, qPrintable(scrollBoxMessage));
        const auto [commandLine, commandLineMessage] = host->mainConsoleView()->createCommandLine(QString(), commandLineName, 0, 50, 40, 20);
        QVERIFY2(commandLine, qPrintable(commandLineMessage));
        const auto [textBox, textBoxMessage] = host->mainConsoleView()->createTextBox(QString(), textBoxName, 0, 80, 40, 40);
        QVERIFY2(textBox, qPrintable(textBoxMessage));
        QVERIFY2(host->windowRegistry().hasScrollBox(scrollBoxName), "Creating a scroll box registered nothing in the profile's window registry.");
        QVERIFY2(host->windowRegistry().hasCommandLine(commandLineName), "Creating a command line registered nothing in the profile's window registry.");
        QVERIFY2(host->windowRegistry().hasTextBox(textBoxName), "Creating a text box registered nothing in the profile's window registry.");

        host->mainConsoleView()->resetMainConsole();

        QVERIFY2(!host->windowRegistry().hasScrollBox(scrollBoxName), "Resetting the main console left a scroll box in the profile's window registry.");
        QVERIFY2(!host->windowRegistry().hasCommandLine(commandLineName), "Resetting the main console left a command line in the profile's window registry.");
        QVERIFY2(!host->windowRegistry().hasTextBox(textBoxName), "Resetting the main console left a text box in the profile's window registry.");
        QVERIFY2(!host->windowType(scrollBoxName).has_value(), "Host still reports a window type for a scroll box the reset destroyed.");
        QVERIFY2(!host->windowType(commandLineName).has_value(), "Host still reports a window type for a command line the reset destroyed.");
        QVERIFY2(!host->windowType(textBoxName).has_value(), "Host still reports a window type for a text box the reset destroyed.");

        const auto [recreated, recreateMessage] = host->createScrollBox(QString(), scrollBoxName, 0, 0, 40, 40);
        QVERIFY2(recreated, qPrintable(qsl("The name of a scroll box the reset destroyed could not be used again: %1").arg(recreateMessage)));
    }

    // A command line created into a scroll box is that box's Qt child, so
    // deleting the box destroys it without anything having taken it out of the
    // view's map first. Its destroyed() handler is the only thing that can clear
    // the registry entry, and it runs long after the delete was asked for.
    void test_aCommandLineDestroyedWithItsParentDeregisters()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString scrollBoxName = qsl("registryHostingScrollBox");
        const QString commandLineName = qsl("registryNestedCommandLine");
        const auto [scrollBox, scrollBoxMessage] = host->createScrollBox(QString(), scrollBoxName, 0, 0, 100, 100);
        QVERIFY2(scrollBox, qPrintable(scrollBoxMessage));
        const auto [commandLine, commandLineMessage] = host->mainConsoleView()->createCommandLine(scrollBoxName, commandLineName, 0, 0, 80, 20);
        QVERIFY2(commandLine, qPrintable(commandLineMessage));
        const QPointer<TCommandLine> commandLineWidget = host->mainConsoleView()->subCommandLineWidget(commandLineName);
        QVERIFY2(commandLineWidget, "Creating a command line inside a scroll box left no widget in the console's own map.");
        QCOMPARE(host->windowType(commandLineName), std::optional<QString>(qsl("commandline")));

        const auto [deleted, deleteMessage] = host->mainConsoleView()->deleteScrollBox(scrollBoxName);
        QVERIFY2(deleted, qPrintable(deleteMessage));

        // Still registered at this point, because the scroll box is only queued
        // for deletion. That is what makes the assertions after the wait a test
        // of the destroyed() handler and of nothing else.
        QVERIFY2(host->windowRegistry().hasCommandLine(commandLineName), "Deleting a scroll box deregistered the command line inside it before the widget was destroyed.");

        QTRY_VERIFY_WITH_TIMEOUT(commandLineWidget.isNull(), 5s);

        QVERIFY2(!host->windowRegistry().hasCommandLine(commandLineName), "Destroying a scroll box left the command line inside it in the profile's window registry.");
        QVERIFY2(!host->windowType(commandLineName).has_value(), "Host still reports a window type for a command line destroyed with the scroll box it was in.");
        QVERIFY2(!host->mainConsoleView()->subCommandLineWidget(commandLineName), "The console's own map still hands out a command line destroyed with its scroll box.");
    }

    // Deleting a command line only queues the widget for deletion, so a
    // replacement takes the name while the old widget is still alive, and the old
    // one's deferred delete lands afterwards. The registry has to come out of that
    // holding the replacement, not the leftovers of either step.
    void test_aReplacedCommandLineKeepsTheReplacementRegistered()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString commandLineName = qsl("registryReplacedCommandLine");
        const auto [commandLine, commandLineMessage] = host->mainConsoleView()->createCommandLine(QString(), commandLineName, 0, 50, 40, 20);
        QVERIFY2(commandLine, qPrintable(commandLineMessage));
        const QPointer<TCommandLine> original = host->mainConsoleView()->subCommandLineWidget(commandLineName);
        QVERIFY2(original, "Creating a command line left no widget in the console's own map.");

        const auto [deleted, deleteMessage] = host->mainConsoleView()->deleteCommandLine(commandLineName);
        QVERIFY2(deleted, qPrintable(deleteMessage));
        QVERIFY2(!host->windowRegistry().hasCommandLine(commandLineName), "Deleting a command line left it in the profile's window registry.");

        // A QPointer that has gone null compares unequal to anything, so the identity
        // check below would take a plain second create for a replacement.
        QVERIFY2(!original.isNull(), "The old command line was already destroyed before its replacement was made, so nothing below tests a replacement outliving a deferred delete.");

        const auto [recreated, recreateMessage] = host->mainConsoleView()->createCommandLine(QString(), commandLineName, 0, 50, 40, 20);
        QVERIFY2(recreated, qPrintable(recreateMessage));
        TCommandLine* replacement = host->mainConsoleView()->subCommandLineWidget(commandLineName);
        QVERIFY2(replacement && replacement != original, "Creating a command line over a deleted name did not produce a new widget.");

        QTRY_VERIFY_WITH_TIMEOUT(original.isNull(), 5s);

        QVERIFY2(host->windowRegistry().hasCommandLine(commandLineName), "The old command line's deferred delete took its replacement's registry entry with it.");
        QCOMPARE(host->windowType(commandLineName), std::optional<QString>(qsl("commandline")));
        QVERIFY2(host->mainConsoleView()->subCommandLineWidget(commandLineName) == replacement, "The old command line's deferred delete took its replacement out of the console's own map.");
    }

    // A mini console's command line takes the name of a standalone one, which stays on screen and can
    // still be typed in; what is typed there must not become the name's text.
    void test_aDisplacedCommandLineLeavesItsNamesTextAlone()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString name = qsl("displacedCommandLine");
        const auto [commandLine, commandLineMessage] = host->mainConsoleView()->createCommandLine(QString(), name, 0, 50, 40, 20);
        QVERIFY2(commandLine, qPrintable(commandLineMessage));
        const QPointer<TCommandLine> displaced = host->mainConsoleView()->subCommandLineWidget(name);
        QVERIFY2(displaced, "Creating a command line left no widget in the console's own map.");

        runLua(host, qsl("createMiniConsole('%1', 0, 100, 200, 100)\nenableCommandLine('%1')\nprintCmdLine('%1', 'mini console text')\n").arg(name));
        TCommandLine* replacement = host->mainConsoleView()->subCommandLineWidget(name);
        QVERIFY2(replacement && replacement != displaced, "The mini console's command line did not take the name, so nothing below tests a displaced one.");
        QCOMPARE(host->commandLineText(name), std::optional<QString>(qsl("mini console text")));

        displaced->setPlainText(qsl("typed into the displaced one"));

        QCOMPARE(host->commandLineText(name), std::optional<QString>(qsl("mini console text")));
    }

    void test_aCommandLineStartsWithItsSavedHistorySetting()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString name = qsl("historylessCommandLine");
        host->setCmdLineSettings(enums::SubCommandLine, false, name);
        const auto [commandLine, commandLineMessage] = host->mainConsoleView()->createCommandLine(QString(), name, 0, 50, 40, 20);
        QVERIFY2(commandLine, qPrintable(commandLineMessage));
        QVERIFY2(!host->mainConsoleView()->subCommandLineWidget(name)->mSaveCommands, "The command line did not take its saved setting, so nothing below tests reading it.");

        QCOMPARE(host->commandLineSavesHistory(name), std::optional<bool>(false));
    }

    // setTextEditFont() and setTextEditFontSize() change one part of the font the
    // registry holds, so it must follow every font the widget takes.
    void test_aTextBoxsFontFollowsTheWidget()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString name = qsl("fontFollowingTextBox");
        runLua(host, qsl("createTextEdit('main', '%1', 0, 0, 100, 50)\n").arg(name));
        TTextBox* textBox = host->mainConsoleView()->textBoxWidget(name);
        QVERIFY2(textBox, "createTextEdit() made no widget.");
        QCOMPARE(host->textBoxFont(name), std::optional<QFont>(textBox->font()));

        runLua(host, qsl("setTextEditStyleSheet('%1', 'QPlainTextEdit { font-size: 23pt; }')\n").arg(name));
        QVERIFY2(textBox->font().pointSize() == 23, "The style sheet did not change the widget's font, so nothing below tests following it.");
        QCOMPARE(host->textBoxFont(name), std::optional<QFont>(textBox->font()));

        runLua(host, qsl("setTextEditStyleSheet('%1', '')\nsetTextEditFontSize('%1', 9)\n").arg(name));
        QCOMPARE(textBox->font().pointSize(), 9);
        QCOMPARE(host->textBoxFont(name), std::optional<QFont>(textBox->font()));
    }

    // No Lua getter reads a text edit's font, so only here can a test see that a
    // refused name left the family alone rather than set the part before the NUL.
    void test_aTextBoxKeepsItsFamilyWhenAFontNameHasANul()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString name = qsl("nulFontNameTextBox");
        runLua(host, qsl("createTextEdit('main', '%1', 0, 0, 100, 50)\nsetTextEditFont('%1', 'Ubuntu Mono')\n").arg(name));
        TTextBox* textBox = host->mainConsoleView()->textBoxWidget(name);
        QVERIFY2(textBox, "createTextEdit() made no widget.");
        QCOMPARE(textBox->font().family(), qsl("Ubuntu Mono"));

        runLua(host,
               qsl("nulFontNameResult = {setTextEditFont('%1', 'Bitstream Vera Sans Mono\\0Garbage')}\n"
                   "nulFontNameRefused = nulFontNameResult[1] == nil and nulFontNameResult[2] == 'font name must not contain a NUL character'\n")
                       .arg(name));
        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "nulFontNameRefused");
        const bool refused = lua_toboolean(L, -1);
        lua_pop(L, 1);
        QVERIFY2(refused, "setTextEditFont() did not refuse a font name with a NUL in it.");
        QCOMPARE(textBox->font().family(), qsl("Ubuntu Mono"));
        QCOMPARE(host->textBoxFont(name)->family(), qsl("Ubuntu Mono"));
    }

    // The label getters read the model, so whatever restyles, retips or refonts the
    // widget - a script, the label itself or an application stylesheet - must reach it.
    void test_aLabelsStyleSheetToolTipAndFontFollowTheWidget()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString name = qsl("followedLabel");
        const auto [created, message] = host->createLabel(QString(), name, 0, 0, 100, 40, true, false);
        QVERIFY2(created, qPrintable(message));
        QPointer<TLabel> label = host->mainConsoleView()->labelWidget(name);
        QVERIFY2(label, "Creating a label left no widget in the console's own map.");
        auto restoreAppStyleSheet = qScopeGuard([previous = qApp->styleSheet()]() {
            qApp->setStyleSheet(previous);
        });

        auto compareWithTheWidget = [&](const char* step) {
            QVERIFY2(label, step);
            QVERIFY2(host->labelStyleSheet(name) == std::optional<QString>(label->styleSheet()), step);
            QVERIFY2(host->labelToolTip(name) == std::optional<QString>(label->toolTip()), step);
            QVERIFY2(host->labelFont(name) == std::optional<QFont>(label->font()), step);
        };

        compareWithTheWidget("a new label");
        if (QTest::currentTestFailed()) {
            return;
        }
        runLua(host, qsl("setLabelStyleSheet('%1', 'font-size: 23pt; color: red;')").arg(name));
        compareWithTheWidget("a script set a stylesheet with a font in it");
        if (QTest::currentTestFailed()) {
            return;
        }
        QCOMPARE(host->labelFont(name)->pointSize(), 23);
        runLua(host, qsl("setLabelToolTip('%1', 'followed tip', 2)").arg(name));
        compareWithTheWidget("a script set a tooltip");
        if (QTest::currentTestFailed()) {
            return;
        }
        QCOMPARE(host->labelToolTip(name), std::optional<QString>(qsl("followed tip")));
        runLua(host, qsl("setLabelStyleSheet('%1', '')").arg(name));
        compareWithTheWidget("a script cleared the stylesheet");
        if (QTest::currentTestFailed()) {
            return;
        }
        qApp->setStyleSheet(qsl("QLabel { font-size: 17pt; }"));
        compareWithTheWidget("an application stylesheet set the font");
        if (QTest::currentTestFailed()) {
            return;
        }
        QCOMPARE(host->labelFont(name)->pointSize(), 17);
        qApp->setStyleSheet(QString());
        label->setFont(QFont(label->font().family(), 31));
        compareWithTheWidget("the widget's font was set directly");
        if (QTest::currentTestFailed()) {
            return;
        }
        label->setToolTip(QString());
        compareWithTheWidget("the widget's tooltip was cleared directly");
    }

    // A scroll box, a command line and a text box are the three kinds nothing
    // deregisters from its own destructor, so closing the profile is the moment
    // their registry entries can outlive the widgets they name.
    void test_destroyingTheViewDeregistersItsPlainWindows()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString scrollBoxName = qsl("registryOrphanedScrollBox");
        const QString commandLineName = qsl("registryOrphanedCommandLine");
        const QString textBoxName = qsl("registryOrphanedTextBox");
        const auto [scrollBox, scrollBoxMessage] = host->createScrollBox(QString(), scrollBoxName, 0, 0, 40, 40);
        QVERIFY2(scrollBox, qPrintable(scrollBoxMessage));
        const auto [commandLine, commandLineMessage] = host->mainConsoleView()->createCommandLine(QString(), commandLineName, 0, 50, 40, 20);
        QVERIFY2(commandLine, qPrintable(commandLineMessage));
        const auto [textBox, textBoxMessage] = host->mainConsoleView()->createTextBox(QString(), textBoxName, 0, 80, 40, 40);
        QVERIFY2(textBox, qPrintable(textBoxMessage));
        QCOMPARE(host->windowType(scrollBoxName), std::optional<QString>(qsl("scrollbox")));
        QCOMPARE(host->windowType(commandLineName), std::optional<QString>(qsl("commandline")));
        QCOMPARE(host->windowType(textBoxName), std::optional<QString>(qsl("textedit")));

        destroyTheView(host);

        QVERIFY2(!host->windowRegistry().hasScrollBox(scrollBoxName), "Destroying the console left a scroll box in the profile's window registry, naming a widget that has gone.");
        QVERIFY2(!host->windowRegistry().hasCommandLine(commandLineName), "Destroying the console left a command line in the profile's window registry, naming a widget that has gone.");
        QVERIFY2(!host->windowRegistry().hasTextBox(textBoxName), "Destroying the console left a text box in the profile's window registry, naming a widget that has gone.");
        QVERIFY2(!host->windowType(scrollBoxName).has_value(), "Host still reports a window type for a scroll box destroyed with the console.");
        QVERIFY2(!host->windowType(commandLineName).has_value(), "Host still reports a window type for a command line destroyed with the console.");
        QVERIFY2(!host->windowType(textBoxName).has_value(), "Host still reports a window type for a text box destroyed with the console.");
    }

    // A scroll box created into a user window is a Qt child of that window's dock,
    // so deleting the window destroys it with deleteScrollBox() never called. The
    // console's map holds no QPointers and Host answers "is this name taken" from
    // the registry beside it, so an entry left behind sends the next
    // createScrollBox() of that name into resizing a freed widget.
    void test_deletingAUserWindowTakesItsScrollBoxesWithIt()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString windowName = qsl("registryScrollBoxParentWindow");
        const QString scrollBoxName = qsl("registryOrphanedChildScrollBox");
        runLua(host, qsl("openUserWindow('%1')\ncreateScrollBox('%1', '%2', 0, 0, 40, 40)\n").arg(windowName, scrollBoxName));
        QVERIFY2(host->windowRegistry().hasScrollBox(scrollBoxName), "Creating a scroll box into a user window registered nothing in the profile's window registry.");
        TDockWidget* dock = host->mainConsoleView()->dockWidget(windowName);
        QVERIFY2(dock, "Opening a user window left no dock in the console's own map.");
        QPointer<TScrollBox> widget = dock->findChild<TScrollBox*>(scrollBoxName);
        QVERIFY2(widget, "The scroll box was not created inside the user window's dock, so the checks below prove nothing.");

        runLua(host, qsl("deleteMiniConsole('%1')\n").arg(windowName));

        // Still registered at this point, because the dock is only queued for
        // deletion. That is what makes the assertions after the wait a test of
        // the destroyed() handler and of nothing else.
        QVERIFY2(host->windowRegistry().hasScrollBox(scrollBoxName), "Deleting a user window deregistered the scroll box inside it before the widget was destroyed.");

        QTRY_VERIFY_WITH_TIMEOUT(widget.isNull(), 5s);

        QVERIFY2(!host->windowType(scrollBoxName).has_value(), "Host still reports a window type for a scroll box destroyed with its user window.");
        QVERIFY2(!host->windowRegistry().hasScrollBox(scrollBoxName), "A scroll box destroyed with its user window stayed in the profile's window registry.");

        // The crashing call: with the registry entry left behind this takes the
        // "already exists" branch and resizes the freed widget, and with only the
        // console's map entry left behind it refuses the name as still taken
        runLua(host, qsl("recreated, recreateError = createScrollBox('%1', 0, 0, 40, 40)\nrecreated = tostring(recreated)\nrecreateError = tostring(recreateError)\n").arg(scrollBoxName));
        QVERIFY2(luaGlobalString(host, "recreated") == qsl("true"),
                 qPrintable(qsl("The name of a scroll box destroyed with its window could not be used again: %1").arg(luaGlobalString(host, "recreateError"))));
    }

    // The same for a text edit, which cannot be reached the same way -
    // createTextEdit refuses a name it already holds rather than resizing it - but
    // is read straight out of the console's map by every getter and setter.
    void test_deletingAUserWindowTakesItsTextBoxesWithIt()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString windowName = qsl("registryTextBoxParentWindow");
        const QString textBoxName = qsl("registryOrphanedChildTextBox");
        runLua(host, qsl("openUserWindow('%1')\ncreateTextEdit('%1', '%2', 0, 0, 40, 40)\n").arg(windowName, textBoxName));
        QVERIFY2(host->windowRegistry().hasTextBox(textBoxName), "Creating a text edit into a user window registered nothing in the profile's window registry.");
        QPointer<TTextBox> widget = host->mainConsoleView()->textBoxWidget(textBoxName);
        QVERIFY2(widget, "Creating a text edit into a user window left the console's own widget map empty.");

        runLua(host, qsl("deleteMiniConsole('%1')\n").arg(windowName));

        // Still registered at this point, because the dock is only queued for
        // deletion. That is what makes the assertions after the wait a test of
        // the destroyed() handler and of nothing else.
        QVERIFY2(host->windowRegistry().hasTextBox(textBoxName), "Deleting a user window deregistered the text edit inside it before the widget was destroyed.");

        QTRY_VERIFY_WITH_TIMEOUT(widget.isNull(), 5s);

        QVERIFY2(!host->windowType(textBoxName).has_value(), "Host still reports a window type for a text edit destroyed with its user window.");
        QVERIFY2(!host->windowRegistry().hasTextBox(textBoxName), "A text edit destroyed with its user window stayed in the profile's window registry.");
        QVERIFY2(!host->mainConsoleView()->textBoxWidget(textBoxName), "A text edit destroyed with its user window left a dangling widget in the console's map.");

        // The crashing call, which reads that map entry and dies in the freed widget
        runLua(host, qsl("textEditText, textEditError = getTextEditText('%1')\ntextEditText = tostring(textEditText)\ntextEditError = tostring(textEditError)\n").arg(textBoxName));
        QCOMPARE(luaGlobalString(host, "textEditText"), qsl("nil"));
        QVERIFY2(luaGlobalString(host, "textEditError").contains(qsl("not found")),
                 qPrintable(qsl("getTextEditText did not report the name as gone, it answered: %1").arg(luaGlobalString(host, "textEditError"))));

        const auto [recreated, recreateMessage] = host->mainConsoleView()->createTextBox(QString(), textBoxName, 0, 0, 40, 40);
        QVERIFY2(recreated, qPrintable(qsl("The name of a text edit destroyed with its window could not be used again: %1").arg(recreateMessage)));
        // createTextBox() gates on the console's map alone, so on its own that
        // only restates the check above it. Writing through the name and reading
        // back out of it is what says the map now holds a live replacement.
        runLua(host, qsl("setTextEditText('%1', 'the replacement is reachable')\nroundTrippedText = tostring(getTextEditText('%1'))\n").arg(textBoxName));
        QCOMPARE(luaGlobalString(host, "roundTrippedText"), qsl("the replacement is reachable"));
    }

    // Most of the text edit setters go to the view by name and cannot be read
    // back by a script, so this checks that each reaches the widget.
    void test_textEditSettersReachTheirWidget()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString textBoxName = qsl("byNameTextBox");
        runLua(host, qsl("createTextEdit('main', '%1', 0, 0, 100, 50)\n").arg(textBoxName));
        TTextBox* textBox = host->mainConsoleView()->textBoxWidget(textBoxName);
        QVERIFY2(textBox, "createTextEdit() made no widget.");

        runLua(host,
               qsl("setTextEditReadOnly('%1', true)\n"
                   "setTextEditTabMovesFocus('%1', true)\n"
                   "setTextEditPlaceholder('%1', 'type here')\n"
                   "setTextEditStyleSheet('%1', 'QPlainTextEdit { color: red; }')\n"
                   "setTextEditFontSize('%1', 17)\n"
                   "setTextEditFont('%1', 'Ubuntu Mono')\n")
                       .arg(textBoxName));
        QVERIFY(textBox->isReadOnly());
        QVERIFY(textBox->tabChangesFocus());
        QCOMPARE(textBox->placeholderText(), qsl("type here"));
        QCOMPARE(textBox->styleSheet(), qsl("QPlainTextEdit { color: red; }"));
        QCOMPARE(textBox->font().family(), qsl("Ubuntu Mono"));
        QCOMPARE(textBox->font().pointSize(), 17);

        runLua(host, qsl("setTextEditReadOnly('%1', false)\nsetTextEditTabMovesFocus('%1', false)\nsetTextEditFontSize('%1', 11)\n").arg(textBoxName));
        QVERIFY(!textBox->isReadOnly());
        QVERIFY(!textBox->tabChangesFocus());
        QCOMPARE(textBox->font().family(), qsl("Ubuntu Mono"));
        QCOMPARE(textBox->font().pointSize(), 11);
    }

    // setFont() gives a label a new family and weight but keeps its size, which
    // getFont() does not report.
    void test_setFontKeepsALabelsPointSize()
    {
#ifndef INCLUDE_FONTS
        QSKIP("Built with WITH_FONTS=NO, so there is no bundled Ubuntu Mono to give the label");
#else
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString labelName = qsl("byNameLabel");
        runLua(host, qsl("createLabel('%1', 0, 0, 100, 20, 1)\n").arg(labelName));
        TLabel* label = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(label, "createLabel() made no widget.");
        QFont sizedFont = label->font();
        sizedFont.setPointSize(19);
        label->setFont(sizedFont);
        QVERIFY2(host->getDisplayFont().pointSize() != 19, "The label's size is the display font's, so this cannot tell the two apart.");

        // A test binary never copies the bundled fonts out of the resources the
        // way a real start does, and setFont() refuses a family it cannot find
        const int fontId = QFontDatabase::addApplicationFont(qsl(":/fonts/ubuntu-font-family-0.83/UbuntuMono-R.ttf"));
        QVERIFY2(fontId != -1, "Could not register the bundled Ubuntu Mono font.");
        const auto unregisterFont = qScopeGuard([fontId]() {
            QFontDatabase::removeApplicationFont(fontId);
        });

        runLua(host, qsl("labelFontSet, labelFontError = setFont('%1', 'Ubuntu Mono Bold')\nlabelFontSet = tostring(labelFontSet)\nlabelFontError = tostring(labelFontError)\n").arg(labelName));
        QVERIFY2(luaGlobalString(host, "labelFontSet") == qsl("true"), qPrintable(qsl("setFont() refused the label: %1").arg(luaGlobalString(host, "labelFontError"))));
        QCOMPARE(label->font().family(), qsl("Ubuntu Mono"));
        QCOMPARE(label->font().weight(), QFont::Bold);
        QCOMPARE(label->font().pointSize(), 19);
#endif
    }

    // Labels are placed below a top button bar and right of a left one, so a
    // label made at the reported position has to land under the pointer
    void test_getMousePositionIsRelativeToWhereLabelsArePlaced()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        TMainConsole* console = host->mainConsoleView();
        QVERIFY2(console, "The active host has no main console.");
        // Anywhere else this would move the real pointer (X11), or not move it at all (Wayland)
        if (QGuiApplication::platformName() != qsl("offscreen")) {
            QSKIP("Needs the offscreen platform, which ctest sets, to place the pointer.");
        }

        // With no bar shown, scripts rely on the reading being relative to the whole console
        const QPoint local(13, 7);
        const QPoint global = console->mapToGlobal(local);
        QVERIFY2(global != local, "The main console sits at the screen origin, so this cannot tell its coordinates from the screen's.");
        QCursor::setPos(global);
        QCOMPARE(QCursor::pos(), global);

        runLua(host, qsl("mouseX, mouseY = getMousePosition()\n"));
        QCOMPARE(luaGlobalNumber(host, "mouseX"), local.x());
        QCOMPARE(luaGlobalNumber(host, "mouseY"), local.y());

        runLua(host,
               qsl("tempButtonToolbar('mouseTopBar', 0, 0)\ntempButton('mouseTopBar', 'top', 0)\n"
                   "tempButtonToolbar('mouseLeftBar', 1, 1)\ntempButton('mouseLeftBar', 'left', 1)\n"
                   "tempButtonToolbar('mouseRightBar', 2, 1)\ntempButton('mouseRightBar', 'right', 1)\n"));
        QVERIFY2(QTest::qWaitFor(
                         [console]() {
                             const QPoint frameOrigin = console->mpMainFrame->mapTo(console, QPoint(0, 0));
                             return frameOrigin.x() > 0 && frameOrigin.y() > 0 && console->mpRightToolBar->width() > 0;
                         },
                         5s),
                 "Showing button bars along the top and down both sides did not lay them out around the frame labels are placed in.");

        QCursor::setPos(console->mpTopToolBar->mapToGlobal(QPoint(5, 2)));
        runLua(host, qsl("mouseX, mouseY = getMousePosition()\n"));
        QVERIFY2(luaGlobalNumber(host, "mouseY") < 0, "A pointer over the top button bar did not read as above the frame labels are placed in.");
        QCursor::setPos(console->mpLeftToolBar->mapToGlobal(QPoint(2, 5)));
        runLua(host, qsl("mouseX, mouseY = getMousePosition()\n"));
        QVERIFY2(luaGlobalNumber(host, "mouseX") < 0, "A pointer over the left button bar did not read as left of the frame labels are placed in.");

        const QPoint pastBars = console->mpMainFrame->mapToGlobal(local);
        QCursor::setPos(pastBars);
        QCOMPARE(QCursor::pos(), pastBars);

        runLua(host, qsl("mouseX, mouseY = getMousePosition()\ncreateLabel('atPointer', mouseX, mouseY, 10, 10, 1)\n"));
        QCOMPARE(luaGlobalNumber(host, "mouseX"), local.x());
        QCOMPARE(luaGlobalNumber(host, "mouseY"), local.y());
        TLabel* label = console->labelWidget(qsl("atPointer"));
        QVERIFY2(label, "createLabel() made no widget.");
        QCOMPARE(label->mapToGlobal(QPoint(0, 0)), pastBars);
    }

    // A script can read back neither the speed of a label's movie nor the size
    // it is scaled to.
    void test_movieSpeedAndScalingReachTheLabelsMovie()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString gifPath = writeTestGif();
        QVERIFY2(!gifPath.isEmpty(), "Could not write a GIF that Qt reads back as a movie.");
        const QString labelName = qsl("scaledMovieLabel");
        runLua(host, qsl("createLabel('%1', 0, 0, 60, 30, 1)\nsetMovie('%1', '%2')\n").arg(labelName, gifPath));
        TLabel* label = host->mainConsoleView()->labelWidget(labelName);
        QVERIFY2(label, "createLabel() made no widget.");
        QMovie* movie = label->movie();
        QVERIFY2(movie, "setMovie() gave the label no movie, so the checks below prove nothing.");
        const auto deleteTheLabel = qScopeGuard([host, labelName]() {
            host->deleteLabel(labelName);
        });

        runLua(host, qsl("setMovieSpeed('%1', 250)\n").arg(labelName));
        QCOMPARE(movie->speed(), 250);

        // scaling must leave any other listener to the label's resizes connected
        QSignalSpy resizes(label, &TLabel::resized);
        QVERIFY(resizes.isValid());

        const int listenersBefore = SignalReceiverCount::of(label, SIGNAL(resized()));
        runLua(host, qsl("scaleMovie('%1')\n").arg(labelName));
        QCOMPARE(movie->scaledSize(), QSize(60, 30));
        runLua(host, qsl("scaleMovie('%1')\n").arg(labelName));
        QVERIFY2(SignalReceiverCount::of(label, SIGNAL(resized())) == listenersBefore + 1, "Asking twice for a movie to be scaled connected it to the label's resizes twice.");
        runLua(host, qsl("resizeWindow('%1', 90, 45)\n").arg(labelName));
        QTRY_COMPARE(movie->scaledSize(), QSize(90, 45));

        runLua(host, qsl("scaleMovie('%1', false)\n").arg(labelName));
        QCOMPARE(movie->scaledSize(), QSize(90, 45));
        const int resizesBefore = resizes.count();
        runLua(host, qsl("resizeWindow('%1', 70, 35)\n").arg(labelName));
        QTRY_VERIFY2(resizes.count() > resizesBefore, "Turning movie scaling off cut the label's other resize listeners off too.");
        QCOMPARE(label->size(), QSize(70, 35));
        QCOMPARE(movie->scaledSize(), QSize(90, 45));
    }

    // A scroll box inside a scroll box is one of this console's own recursive
    // children, which ~TMainConsole's sweep finds and severs, where a user window's
    // child hangs off a dock and never is. deleteScrollBox() severs only the outer
    // box's own destroyed() connection, so the nested ones have to still be there
    // to fire - a disconnect widened to a blanket form would leave the user window
    // case green and break this one.
    void test_deletingAScrollBoxTakesItsPlainWindowsWithIt()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString outerName = qsl("registryOuterScrollBox");
        const QString innerName = qsl("registryNestedScrollBox");
        const QString textBoxName = qsl("registryNestedTextBox");
        runLua(host,
               qsl("createScrollBox('%1', 0, 0, 200, 200)\n"
                   "createScrollBox('%1', '%2', 0, 0, 100, 100)\n"
                   "createTextEdit('%1', '%3', 0, 110, 100, 60)\n")
                       .arg(outerName, innerName, textBoxName));
        TScrollBox* outer = host->mainConsoleView()->findChild<TScrollBox*>(outerName);
        QVERIFY2(outer, "Creating the outer scroll box left no widget under the console.");
        QPointer<TScrollBox> inner = outer->findChild<TScrollBox*>(innerName);
        QVERIFY2(inner, "The inner scroll box was not created inside the outer one, so the checks below prove nothing.");
        QPointer<TTextBox> textBox = host->mainConsoleView()->textBoxWidget(textBoxName);
        QVERIFY2(textBox, "Creating a text edit into a scroll box left the console's own widget map empty.");
        // Not findChild() by name as for the scroll box: a text edit's object
        // name is decorated with the profile's, so ask the parentage instead
        QVERIFY2(outer->isAncestorOf(textBox), "The text edit was not created inside the outer scroll box, so the checks below prove nothing.");
        QCOMPARE(host->windowType(innerName), std::optional<QString>(qsl("scrollbox")));
        QCOMPARE(host->windowType(textBoxName), std::optional<QString>(qsl("textedit")));

        const auto [deleted, deleteMessage] = host->mainConsoleView()->deleteScrollBox(outerName);
        QVERIFY2(deleted, qPrintable(deleteMessage));

        // Still registered at this point, because the outer box is only queued
        // for deletion. That is what makes the assertions after the wait a test
        // of the nested widgets' destroyed() handlers and of nothing else.
        QVERIFY2(host->windowRegistry().hasScrollBox(innerName), "Deleting a scroll box deregistered the scroll box inside it before the widget was destroyed.");
        QVERIFY2(host->windowRegistry().hasTextBox(textBoxName), "Deleting a scroll box deregistered the text edit inside it before the widget was destroyed.");

        QTRY_VERIFY_WITH_TIMEOUT(inner.isNull() && textBox.isNull(), 5s);

        QVERIFY2(!host->windowRegistry().hasScrollBox(innerName), "A scroll box destroyed with the scroll box it was in stayed in the profile's window registry.");
        QVERIFY2(!host->windowRegistry().hasTextBox(textBoxName), "A text edit destroyed with the scroll box it was in stayed in the profile's window registry.");
        QVERIFY2(!host->windowType(innerName).has_value(), "Host still reports a window type for a scroll box destroyed with the scroll box it was in.");
        QVERIFY2(!host->windowType(textBoxName).has_value(), "Host still reports a window type for a text edit destroyed with the scroll box it was in.");
        QVERIFY2(!host->mainConsoleView()->textBoxWidget(textBoxName), "A text edit destroyed with the scroll box it was in left a dangling widget in the console's map.");

        // The scroll box goes through Host, which reads the registry; the text edit
        // is read straight out of the console's map, so it is written through and
        // read back to show the map holds a live one.
        const auto [recreatedScrollBox, scrollBoxMessage] = host->createScrollBox(QString(), innerName, 0, 0, 40, 40);
        QVERIFY2(recreatedScrollBox, qPrintable(qsl("The name of a scroll box destroyed with its scroll box could not be used again: %1").arg(scrollBoxMessage)));
        const auto [recreatedTextBox, textBoxMessage] = host->mainConsoleView()->createTextBox(QString(), textBoxName, 0, 50, 40, 40);
        QVERIFY2(recreatedTextBox, qPrintable(qsl("The name of a text edit destroyed with its scroll box could not be used again: %1").arg(textBoxMessage)));
        runLua(host, qsl("setTextEditText('%1', 'the nested replacement is reachable')\nnestedRoundTrippedText = tostring(getTextEditText('%1'))\n").arg(textBoxName));
        QCOMPARE(luaGlobalString(host, "nestedRoundTrippedText"), qsl("the nested replacement is reachable"));
    }

    // The console's own scroll boxes and text edits die after its members have, so
    // their destroyed() handlers would run against maps that have already gone.
    // ~TMainConsole severs them first, and the console's own destroyed() - emitted
    // before Qt deletes the children - is the one place that can still be asked.
    void test_destroyingTheViewSeversItsPlainWindowDestroyedHandlers()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString scrollBoxName = qsl("registrySweptScrollBox");
        const QString textBoxName = qsl("registrySweptTextBox");
        runLua(host, qsl("createScrollBox('%1', 0, 0, 40, 40)\ncreateTextEdit('%2', 0, 50, 40, 40)\n").arg(scrollBoxName, textBoxName));
        TScrollBox* scrollBox = host->mainConsoleView()->findChild<TScrollBox*>(scrollBoxName);
        QVERIFY2(scrollBox, "Creating a scroll box left no widget under the console.");
        TTextBox* textBox = host->mainConsoleView()->textBoxWidget(textBoxName);
        QVERIFY2(textBox, "Creating a text edit left the console's own widget map empty.");

        TMainConsole* console = host->mainConsoleView();
        bool consoleWasDestroyed = false;
        bool scrollBoxSevered = false;
        bool textBoxSevered = false;
        const auto probe = QObject::connect(console, &QObject::destroyed, [&consoleWasDestroyed, &scrollBoxSevered, &textBoxSevered, scrollBox, textBox, console]() {
            consoleWasDestroyed = true;
            scrollBoxSevered = !QObject::disconnect(scrollBox, &QObject::destroyed, console, nullptr);
            textBoxSevered = !QObject::disconnect(textBox, &QObject::destroyed, console, nullptr);
        });

        destroyTheView(host);
        // The lambda writes to this frame, so it must not outlive it
        QObject::disconnect(probe);

        QVERIFY2(consoleWasDestroyed, "The console never emitted destroyed(), so the checks below were never made.");
        QVERIFY2(scrollBoxSevered, "A scroll box of the console still had its destroyed() handler attached when the console went, so it would have run against a destroyed map.");
        QVERIFY2(textBoxSevered, "A text edit of the console still had its destroyed() handler attached when the console went, so it would have run against a destroyed map.");
    }

    // Deleting a scroll box only queues the widget for deletion, so a replacement
    // takes the name while the old widget is still alive, and the old one's
    // deferred delete lands afterwards. The registry and the console's map both
    // have to come out of that holding the replacement.
    void test_aReplacedScrollBoxKeepsTheReplacementRegistered()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString scrollBoxName = qsl("registryReplacedScrollBox");
        runLua(host, qsl("createScrollBox('%1', 0, 0, 40, 40)\n").arg(scrollBoxName));
        const QPointer<TScrollBox> original = host->mainConsoleView()->findChild<TScrollBox*>(scrollBoxName);
        QVERIFY2(original, "Creating a scroll box left no widget under the console.");

        const auto [deleted, deleteMessage] = host->mainConsoleView()->deleteScrollBox(scrollBoxName);
        QVERIFY2(deleted, qPrintable(deleteMessage));
        QVERIFY2(!host->windowRegistry().hasScrollBox(scrollBoxName), "Deleting a scroll box left it in the profile's window registry.");

        // A QPointer that has gone null compares unequal to anything, so the identity
        // check below would take a plain second create for a replacement.
        QVERIFY2(!original.isNull(), "The old scroll box was already destroyed before its replacement was made, so nothing below tests a replacement outliving a deferred delete.");

        runLua(host, qsl("createScrollBox('%1', 0, 0, 40, 40)\n").arg(scrollBoxName));
        TScrollBox* replacement = nullptr;
        for (auto candidate : host->mainConsoleView()->findChildren<TScrollBox*>(scrollBoxName)) {
            if (candidate != original) {
                replacement = candidate;
            }
        }
        QVERIFY2(replacement, "Creating a scroll box over a deleted name did not produce a new widget.");

        QTRY_VERIFY_WITH_TIMEOUT(original.isNull(), 5s);

        QVERIFY2(host->windowRegistry().hasScrollBox(scrollBoxName), "The old scroll box's deferred delete took its replacement's registry entry with it.");
        QCOMPARE(host->windowType(scrollBoxName), std::optional<QString>(qsl("scrollbox")));
        QVERIFY2(host->mainConsoleView()->resizePlainWindow(scrollBoxName, 33, 44), "The old scroll box's deferred delete took its replacement out of the console's own map.");
        QCOMPARE(replacement->size(), QSize(33, 44));
    }

    // The same for a text edit, whose deregistration is a hand-copied twin of the
    // scroll box's. A slip there takes a live text edit out of the console's map
    // without a word - no crash, no error, just getTextEditText(),
    // setTextEditText(), resizeWindow() and moveWindow() all ceasing to find it.
    void test_aReplacedTextBoxKeepsTheReplacementRegistered()
    {
        startProfile();
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host, "No active host available for the test.");
        QVERIFY2(host->mainConsoleView(), "The active host has no main console.");

        const QString textBoxName = qsl("registryReplacedTextBox");
        const auto [created, createMessage] = host->mainConsoleView()->createTextBox(QString(), textBoxName, 0, 80, 40, 40);
        QVERIFY2(created, qPrintable(createMessage));
        const QPointer<TTextBox> original = host->mainConsoleView()->textBoxWidget(textBoxName);
        QVERIFY2(original, "Creating a text edit left no widget in the console's own map.");

        const auto [deleted, deleteMessage] = host->mainConsoleView()->deleteTextBox(textBoxName);
        QVERIFY2(deleted, qPrintable(deleteMessage));
        QVERIFY2(!host->windowRegistry().hasTextBox(textBoxName), "Deleting a text edit left it in the profile's window registry.");

        // A QPointer that has gone null compares unequal to anything, so the identity
        // check below would take a plain second create for a replacement.
        QVERIFY2(!original.isNull(), "The old text edit was already destroyed before its replacement was made, so nothing below tests a replacement outliving a deferred delete.");

        const auto [recreated, recreateMessage] = host->mainConsoleView()->createTextBox(QString(), textBoxName, 0, 80, 40, 40);
        QVERIFY2(recreated, qPrintable(recreateMessage));
        TTextBox* replacement = host->mainConsoleView()->textBoxWidget(textBoxName);
        QVERIFY2(replacement && replacement != original, "Creating a text edit over a deleted name did not produce a new widget.");

        QTRY_VERIFY_WITH_TIMEOUT(original.isNull(), 5s);

        QVERIFY2(host->windowRegistry().hasTextBox(textBoxName), "The old text edit's deferred delete took its replacement's registry entry with it.");
        QCOMPARE(host->windowType(textBoxName), std::optional<QString>(qsl("textedit")));
        QVERIFY2(host->mainConsoleView()->textBoxWidget(textBoxName) == replacement, "The old text edit's deferred delete took its replacement out of the console's own map.");
        runLua(host, qsl("setTextEditText('%1', 'the replacement is still reachable')\nreplacedRoundTrippedText = tostring(getTextEditText('%1'))\n").arg(textBoxName));
        QCOMPARE(luaGlobalString(host, "replacedRoundTrippedText"), qsl("the replacement is still reachable"));
    }

private:
    // Utility function to manually start a profile like a user would do via the
    // GUI
    void startProfile()
    {
        Host* host = TestProfile::create(mHostname, mLocalhost, mPort);
        if (!host) {
            QFAIL("The profile did not load.");
        }
        if (!QTest::qWaitFor(
                    [host]() {
                        return host->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState;
                    },
                    5s)) {
            QFAIL("Could not connect with the host.");
        }
    }

    // Utility function joining every physical buffer line and normalising
    // whitespace, so a needle the console word-wraps across lines is still found.
    QString joinedBuffer(TBuffer& buffer)
    {
        QString allText;
        for (int i = 0; i <= buffer.getLastLineNumber(); ++i) {
            allText.append(buffer.line(i)).append(QChar::Space);
        }
        return allText.simplified();
    }

    QString joinedBuffer() { return joinedBuffer(mudlet::self()->getActiveHost()->mainConsoleModel().buffer); }

    // Utility function destroying the main console widget while Host - and the
    // model it owns - live on, which is the window every view-less test here
    // needs.
    void destroyTheView(Host* host)
    {
        QPointer<TMainConsole> console = host->mainConsoleView();
        // Forcing the close stops TMainConsole::closeEvent() asking whether the
        // profile should be saved, which would block on a modal dialog here.
        host->forceClose();
        QVERIFY2(host->requestClose(), "Closing the profile was refused.");
        // the console carries WA_DeleteOnClose, so it goes on a later turn of the event loop
        QVERIFY2(QTest::qWaitFor(
                         [&console]() {
                             return console.isNull();
                         },
                         5s),
                 "The main console view was not destroyed by closing the profile.");
        QVERIFY2(!host->mainConsoleView(), "The host still points at a main console.");
    }

    // Utility function redirecting this process's standard output into a file
    // until stopStdOutCapture(), so what is checked is the bytes --mirror wrote.
    // Nothing may assert in between: a failure report would be captured too.
    void startStdOutCapture()
    {
        mStdOutCapturePath = qsl("%1/captured-stdout.txt").arg(mConfigDir.path());
        std::fflush(stdout);
        mSavedStdOut = dup(fileno(stdout));
        QVERIFY(mSavedStdOut != -1);
        const int captureFd = open(mStdOutCapturePath.toLocal8Bit().constData(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        QVERIFY(captureFd != -1);
        QVERIFY(dup2(captureFd, fileno(stdout)) != -1);
        close(captureFd);
    }

    // The captured lines, without the carriage return Windows' text mode adds
    QStringList stopStdOutCapture()
    {
        std::fflush(stdout);
        dup2(mSavedStdOut, fileno(stdout));
        close(mSavedStdOut);
        mSavedStdOut = -1;

        QFile captured(mStdOutCapturePath);
        if (!captured.open(QIODevice::ReadOnly)) {
            return {};
        }
        QStringList lines = QString::fromUtf8(captured.readAll()).split(QChar::LineFeed, Qt::SkipEmptyParts);
        for (QString& line : lines) {
            if (line.endsWith(QChar::CarriageReturn)) {
                line.chop(1);
            }
        }
        return lines;
    }

    // Utility function opening an MXP tag the game never closes, which arms the
    // buffer's tag watchdog. The text before the tag is left on the line being
    // built, so it is what the written-out tag lands behind.
    void feedStalledMxpTag(Host* host, TBuffer& buffer, std::string text)
    {
        host->setForceMXPProcessorOn(true);
        host->mMxpProcessor.enable();
        // <send> is only allowed in secure mode
        host->mMxpProcessor.setMode(MXP_MODE_CODE_LOCK_SECURE);
        host->mMxpProcessor.getMxpTagBuilder().reset();
        host->mMxpProcessor.setLastEntityValue(QString());
        buffer.translateToPlainText(text, true);
        QVERIFY2(host->mMxpProcessor.getMxpTagBuilder().isInsideTag(), "The feed left no tag open, so no watchdog was armed.");
    }

    // Utility function running both phases of the tag watchdog the feed armed
    // without waiting MAX_TAG_TIMEOUT_MS out for each, once the buffer is seen
    // to have armed each phase for that long. Nothing holding text may have
    // been written out before the second phase runs.
    void runTagWatchdogEarly(TBuffer& buffer, const QString& text)
    {
        for (const auto phase : {TBuffer::WatchdogPhase::Phase1_Snapshot, TBuffer::WatchdogPhase::Phase2_Unfreeze}) {
            QVERIFY2(buffer.mTagWatchdog->isActive(), "The tag watchdog was not armed.");
            QVERIFY(buffer.mWatchdogPhase == phase);
            QCOMPARE(buffer.mTagWatchdog->interval(), TBuffer::MAX_TAG_TIMEOUT_MS);
            QVERIFY2(lastLineHolding(buffer, text) < 0, "The stalled tag was written out before the watchdog's second phase.");
            runTagWatchdogPhase(buffer);
            if (QTest::currentTestFailed()) {
                return;
            }
        }
    }

    void runTagWatchdogPhase(TBuffer& buffer)
    {
        const auto phase = buffer.mWatchdogPhase;
        buffer.mTagWatchdog->start(0);
        QVERIFY2(QTest::qWaitFor(
                         [&buffer, phase]() {
                             return buffer.mWatchdogPhase != phase;
                         },
                         5s),
                 "The tag watchdog did not run its phase.");
    }

    static int lastLineHolding(TBuffer& buffer, const QString& text)
    {
        for (int i = buffer.getLastLineNumber(); i >= 0; --i) {
            if (buffer.lineBuffer.at(i).contains(text)) {
                return i;
            }
        }
        return -1;
    }

    void runLua(Host* host, const QString& code) { QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(code), qPrintable(qsl("Lua snippet failed to run: %1").arg(code))); }

    // Utility function recording every sysBufferShrinkEvent the profile sees
    void registerShrinkHandler(Host* host)
    {
        runLua(host,
               qsl("shrinkReport = 'none'\n"
                   "shrinkCount = 0\n"
                   "function onModelBufferShrink(_, consoleName, batchSize)\n"
                   "  shrinkReport = tostring(consoleName) .. ':' .. tostring(batchSize)\n"
                   "  shrinkCount = shrinkCount + 1\n"
                   "end\n"
                   "registerAnonymousEventHandler('sysBufferShrinkEvent', 'onModelBufferShrink')\n"));
    }

    // Utility function checking a line was rewrapped at 20 columns with an
    // indent of 2 and a hanging indent of 4.
    void verifyRewrappedTo20(TBuffer& buffer, int lineNumber, const QString& start)
    {
        const QString firstLine = buffer.line(lineNumber);
        const QString secondLine = buffer.line(lineNumber + 1);
        QVERIFY2(firstLine.size() <= 20, qPrintable(qsl("The line was not rewrapped to the profile's width: '%1'").arg(firstLine)));
        QVERIFY2(firstLine.startsWith(start), qPrintable(qsl("The first line did not get the profile's indent: '%1'").arg(firstLine)));
        QVERIFY2(secondLine.startsWith(qsl("    ")), qPrintable(qsl("The second line did not get the profile's hanging indent: '%1'").arg(secondLine)));
    }

    // Utility function appending one whole line - only a line feed starts a new
    // buffer line - and handing back the index it landed on.
    int appendModelLine(TBuffer& buffer, const QString& text, const QColor& fgColor = QColorConstants::LightGray, const QColor& bgColor = QColorConstants::Black)
    {
        const QString line = text + QChar::LineFeed;
        buffer.append(line, 0, line.size(), fgColor, bgColor, TChar::None, 0);
        return buffer.getLastLineNumber() - 1;
    }

    // Utility function feeding one unstyled line and handing back the character
    // it was stamped with, which carries the buffer's own copy of the profile's
    // colours - as long as no earlier feed left SGR state latched in this
    // buffer. A blank TChar back means the line never landed; it is spelled out
    // because TChar's no-argument constructor is explicit, which rules out
    // `return {}`, and it is white on black - so a caller expecting either of
    // those cannot tell a miss from a pass.
    TChar plainStamp(TBuffer& buffer)
    {
        std::string plainText = "Model stamp\n";
        buffer.translateToPlainText(plainText, true);
        const int line = buffer.getLastLineNumber() - 1;
        if (line < 0 || buffer.buffer.at(line).empty()) {
            return TChar();
        }
        return buffer.buffer.at(line).at(0);
    }

    // Utility function feeding one SGR-red line and handing back the colour it
    // was stamped with, which is the buffer's copy of red rather than the
    // Host's. An invalid colour back means the line never landed.
    QColor ansiRedStamp(TBuffer& buffer)
    {
        std::string redText = "\x1b[31mPalette red\n";
        buffer.translateToPlainText(redText, true);
        const int line = buffer.getLastLineNumber() - 1;
        if (line < 0 || buffer.buffer.at(line).empty()) {
            return {};
        }
        return buffer.buffer.at(line).at(0).foreground();
    }

    // Utility function: a model that was never given the profile's colours holds
    // the built-in pair, so an assertion written against either of those would
    // pass whether the refresh ran or not.
    void pinTheFixtureColoursAreNotTheDefaults()
    {
        QVERIFY2(mProfileFgColor != QColorConstants::LightGray, "The foreground colour under test is the built-in default, so the assertions on it cannot fail.");
        QVERIFY2(mProfileBgColor != QColorConstants::Black, "The background colour under test is the built-in default, so the assertions on it cannot fail.");
    }

    // Utility function spelling the colour elements the way
    // XMLexport::exportHost() writes them.
    void writeProfileColourSave(const QString& filePath)
    {
        writeProfileSave(filePath,
                         qsl("      <mFgColor>%1</mFgColor>\n"
                             "      <mBgColor alpha=\"%2\">%3</mBgColor>\n")
                                 .arg(mProfileFgColor.name(), QString::number(mProfileBgColor.alpha()), mProfileBgColor.name()));
    }

    // Utility function giving a profile a save of its own, or loading it goes
    // off to install the default packages
    void seedSavedProfile(const QString& profileName)
    {
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, profileName);
        QVERIFY2(QDir().mkpath(saveFolder), "Could not create the seeded profile's save directory.");
        writeProfileSave(qsl("%1profile.xml").arg(saveFolder), QString());
    }

    // Utility function: how many times the console announces this, ignoring
    // where the console wrapped it
    int announcementCount(TConsoleModel& model, const QString& announcement)
    {
        QString wanted = announcement;
        return joinedBuffer(model.buffer).remove(QChar::Space).count(wanted.remove(QChar::Space));
    }

    // Utility function writing the smallest profile save readHost() accepts,
    // holding nothing but the given <Host> children. Not surgical: readHost()
    // reads a missing boolean attribute as "off", so importing one into a live
    // profile also turns some three dozen of its settings off and zeroes its
    // borders.
    void writeProfileSave(const QString& filePath, const QString& hostChildren)
    {
        QFile file(filePath);
        QVERIFY2(file.open(QFile::WriteOnly | QFile::Text), qPrintable(qsl("Could not write the profile save %1.").arg(filePath)));
        QTextStream out(&file);
        out << qsl("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   "<MudletPackage version=\"1.001\">\n"
                   "  <HostPackage>\n"
                   "    <Host>\n"
                   "%1"
                   "    </Host>\n"
                   "  </HostPackage>\n"
                   "</MudletPackage>\n")
                        .arg(hostChildren);
        out.flush();
        QVERIFY2(out.status() == QTextStream::Ok && file.error() == QFile::NoError, qPrintable(qsl("Writing the profile save %1 failed: %2").arg(filePath, file.errorString())));
    }

    // Utility function handing back either the XML the production save wrote or
    // the reason there is none. Both waits matter: saveProfile() refuses to
    // start while another save is in flight, and the one it does start only
    // finishes on a background thread.
    std::pair<QString, QString> savedProfileXml(Host* host)
    {
        QTemporaryDir saveDir;
        if (!saveDir.isValid()) {
            return {{}, qsl("could not create a directory to save the profile into")};
        }
        host->waitForProfileSave();
        auto [saved, xmlPath, saveError] = host->saveProfile(saveDir.path(), qsl("spellDictionary"));
        if (!saved) {
            return {{}, saveError};
        }
        host->waitForProfileSave();
        QFile file(xmlPath);
        if (!file.open(QFile::ReadOnly | QFile::Text)) {
            return {{}, qsl("could not read %1 back: %2").arg(xmlPath, file.errorString())};
        }
        const QString xml = QString::fromUtf8(file.readAll());
        if (xml.isEmpty()) {
            return {{}, qsl("%1 was written empty").arg(xmlPath)};
        }
        return {xml, {}};
    }

    // Utility function reading a profile's Host settings into a live profile, as
    // a profile load does. importPackage() only reports XML well-formedness, so
    // the colour it was asked for is checked here rather than by each caller.
    void importProfileColours(Host* host)
    {
        QTemporaryDir importDir;
        QVERIFY2(importDir.isValid(), "Could not create a directory to write the profile save into.");
        const QString filePath = qsl("%1/profileColours.xml").arg(importDir.path());
        writeProfileColourSave(filePath);

        QFile file(filePath);
        QVERIFY2(file.open(QFile::ReadOnly | QFile::Text), "Could not read back the profile save just written.");
        XMLimport importer(host);
        const auto [success, message] = importer.importPackage(&file);
        QVERIFY2(success, qPrintable(qsl("Reading the profile save failed: %1").arg(message)));
        QCOMPARE(host->mFgColor, mProfileFgColor);
        QCOMPARE(host->mBgColor, mProfileBgColor);
    }

    // Utility function: the console word-wraps, and joinedBuffer() glues the
    // pieces back together with a space, so compare with every space removed
    // rather than betting on where a long line was broken.
    bool consoleTextContains(const QString& needle)
    {
        QString haystack = joinedBuffer();
        QString wanted = needle;
        return haystack.remove(QChar::Space).contains(wanted.remove(QChar::Space));
    }

    // Utility function: the console wraps long lines and the log records them
    // wrapped, so an assertion about a long message has to ignore where the
    // break landed.
    static bool logTextContains(const QString& contents, const QString& needle)
    {
        QString haystack = contents;
        QString wanted = needle;
        return haystack.remove(QRegularExpression(qsl("\\s"))).contains(wanted.remove(QRegularExpression(qsl("\\s"))));
    }

    QString readFile(const QString& path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return QString();
        }
        return QString::fromUtf8(file.readAll());
    }

    QString luaGlobalString(Host* host, const char* name)
    {
        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, name);
        const QString value = lua_isstring(L, -1) ? QString::fromUtf8(lua_tostring(L, -1)) : QString();
        lua_pop(L, 1);
        return value;
    }

    int luaGlobalNumber(Host* host, const char* name)
    {
        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, name);
        const int value = lua_isnumber(L, -1) ? static_cast<int>(lua_tonumber(L, -1)) : -1;
        lua_pop(L, 1);
        return value;
    }

    // Writes a movie out, since setLabelMovie() reads the file before it
    // registers anything with the profile's tracker. An empty path back means Qt
    // would not have taken it.
    QString writeTestGif()
    {
        const QByteArray gif = threeFrameGif();
        const QString path = qsl("%1/label-movie.gif").arg(mConfigDir.path());
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(gif) != gif.size()) {
            return QString();
        }
        file.close();
        return QMovie(path).isValid() ? path : QString();
    }

    // Utility function: the count the profile's tracker reports is produced by
    // reading state() off every movie it holds, so this is the call that walks a
    // freed one rather than merely a tally beside it.
    static int registeredGifs(Host* host) { return std::get<1>(host->getGifTracker()->assembleReport()); }

    // Utility function asking the same question the way a script does. A -1 back
    // means the snippet never ran, which no real count can be mistaken for.
    int luaGifTotal(Host* host)
    {
        if (!host->getLuaInterpreter()->compileAndExecuteScript(qsl("gifTotal = getProfileStats().gifs.total\n"))) {
            return -1;
        }
        return luaGlobalNumber(host, "gifTotal");
    }

    // Writes a real image out, so a background image that landed can be told from
    // one that did not: QPixmap turns a path it cannot read into a null pixmap
    // without complaining.
    QString writeTestImage()
    {
        const QString path = qsl("%1/label-background.png").arg(mConfigDir.path());
        QImage image(4, 4, QImage::Format_ARGB32);
        image.fill(QColorConstants::Svg::orange);
        return image.save(path) ? path : QString();
    }

    // Utility function
    void deleteProfileDirectory(const QString& profileName) { TestProfile::removeProfileDirectory(profileName); }
};

void initializeQRCResourcesForConsoleModelExtraction()
{
#ifdef INCLUDE_VARIABLE_SPLASH_SCREEN
    qInitResources_additional_splash_screens();
#endif
#ifdef INCLUDE_FONTS
    qInitResources_mudlet_fonts_common();
#ifdef INCLUDE_EMOJI_FONT
    qInitResources_mudlet_fonts_posix();
#endif
#endif
    qInitResources_mudlet();
    qInitResources_qm();
}

#include "ConsoleModelExtractionTest.moc"
MUDLET_GROUPED_TEST_MAIN(ConsoleModelExtractionTest)

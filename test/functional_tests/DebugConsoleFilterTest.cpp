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

#include <QtTest/QtTest>

#include <QAccessible>
#include <QClipboard>
#include <QLineEdit>

#include <algorithm>
#include <utility>

#include "GroupedTest.h"
#include "Host.h"
#include "HostDialogs.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TAccessibleTextEdit.h"
#include "TBuffer.h"
#include "TConsole.h"
#include "TDebug.h"
#include "TDebugFilterBar.h"
#include "TLuaInterpreter.h"
#include "TTabBar.h"
#include "TTextEdit.h"
#include "TelnetServerStub.h"
#include "dlgConnectionProfiles.h"
#include "dlgTriggerEditor.h"
#include "mudlet.h"

using namespace std::chrono_literals;

// The Central Debug Console filters at the point a message is written rather
// than when it is drawn, so that switching a filter leaves what is already on
// screen alone and a filtered-out message costs nothing at all. These tests pin
// down that contract: which messages get through, that continuation fragments
// follow the message they belong to, and that pausing holds messages back
// rather than losing them. The console's own controls are covered here too,
// since bringing one up needs the same running profile.
//
// Where a line ends up is a separate contract: TDebug hands it to whatever
// TDebug::Sink is installed, and the Central Debug Console is one implementation
// of that. The sink cases below read lines back through a stand-in instead.
namespace {
class RecordingDebugSink : public TDebug::Sink
{
public:
    struct Line
    {
        QString text;
        QColor foreground;
        QColor background;
        qint64 arrivalMSecs;
    };
    QList<Line> lines;

    ~RecordingDebugSink()
    {
        if (TDebug::sink() == this) {
            TDebug::setSink(nullptr);
        }
    }

    void printDebugLine(const QString& text, const QColor& foreground, const QColor& background, const qint64 arrivalMSecs) override { lines.append(Line{text, foreground, background, arrivalMSecs}); }
};

class RecordingProfileObserver : public TDebug::ProfileObserver
{
public:
    QStringList calls;

    ~RecordingProfileObserver()
    {
        if (TDebug::profileObserver() == this) {
            TDebug::setProfileObserver(nullptr);
        }
    }

    void profilesChanged() override { calls.append(qsl("profilesChanged")); }
    void profileRenamed(const QString& newName, const QString& tag) override { calls.append(qsl("profileRenamed %1 %2").arg(newName, tag)); }
    void profileAddedInDebugMode() override { calls.append(qsl("profileAddedInDebugMode")); }
};

// TDebug only ever uses a Host* as a key, so any address will do. It unregisters
// itself, so a check that fails part way through cannot leave a phantom profile
// behind for the methods that run after it.
class StandInHost
{
public:
    ~StandInHost()
    {
        if (!TDebug::getTag(host()).isNull()) {
            TDebug::removeHost(host(), QString());
        }
    }

    Host* host() { return reinterpret_cast<Host*>(&mStorage); }

private:
    int mStorage = 0;
};
} // namespace

class DebugConsoleFilterTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mHostname = "Test-DebugConsoleFilter";
    QString mPort; // assigned the stub's actual loopback port in init()
    const QString mLocalhost = "localhost";

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        QVERIFY(mConfigDir.isValid());
        // pre-create $XDG_CONFIG_HOME/mudlet/profiles so setupConfig() adopts it
        // and the test never touches the real profiles or settings
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        // Port 0 asks the OS for an ephemeral port so parallel test runs do
        // not collide on a hardcoded one
        mpServer->start(mLocalhost, 0);
        QVERIFY2(mpServer->isListening(), "TelnetServerStub failed to bind a loopback port");
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mHostname);
    }

    // Only the enabled categories reach the console; the rest are dropped
    // before they are ever appended.
    void test_disabledCategoryNeverReachesTheConsole()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories({TDebug::Category::TriggerMatch});

        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "a trigger matched\n" >> host;
        TDebug(Qt::darkGreen, Qt::black, TDebug::Category::GameLine) << "a line from the game\n" >> host;

        QVERIFY2(debugBufferContains(qsl("a trigger matched")), "Enabled category did not reach the debug console");
        QVERIFY2(!debugBufferContains(qsl("a line from the game")), "Disabled category leaked into the debug console");
    }

    // Turning a category back on must not retroactively reveal what was
    // filtered out, nor disturb what is already on screen.
    void test_reenablingACategoryDoesNotRewriteHistory()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories({TDebug::Category::TriggerMatch});
        TDebug(Qt::darkGreen, Qt::black, TDebug::Category::GameLine) << "hidden while off\n" >> host;

        TDebug::setEnabledCategories({TDebug::Category::TriggerMatch, TDebug::Category::GameLine});
        TDebug(Qt::darkGreen, Qt::black, TDebug::Category::GameLine) << "shown once on\n" >> host;

        QVERIFY2(!debugBufferContains(qsl("hidden while off")), "Enabling a category brought back a message that was filtered out when it arrived");
        QVERIFY2(debugBufferContains(qsl("shown once on")), "Message did not appear after its category was enabled");
    }

    // The text filter matches on the whole composed message.
    void test_textFilterKeepsOnlyMatchingMessages()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setTextFilter(qsl("goblin"), Qt::CaseInsensitive);

        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "a Goblin appears\n" >> host;
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "a merchant appears\n" >> host;

        QVERIFY2(debugBufferContains(qsl("a Goblin appears")), "Message matching the text filter was dropped");
        QVERIFY2(!debugBufferContains(qsl("a merchant appears")), "Message not matching the text filter got through");
    }

    void test_textFilterHonoursCaseSensitivity()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setTextFilter(qsl("Goblin"), Qt::CaseSensitive);

        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "a Goblin appears\n" >> host;
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "a goblin appears\n" >> host;

        QVERIFY2(debugBufferContains(qsl("a Goblin appears")), "Case-sensitive text filter dropped an exact match");
        QVERIFY2(!debugBufferContains(qsl("a goblin appears")), "Case-sensitive text filter let a differently-cased message through");
    }

    // With a category of their own to hide behind, protocol events print the
    // data they arrived with instead of asking for a display() call to see it.
    void test_protocolEventPrintsItsPayload()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);

        QString key = qsl("Char.Vitals");
        host->getLuaInterpreter()->setGMCPTable(key, qsl("{\"hp\":\"100\",\"maxhp\":\"100\"}"));

        const QString buffer = joinedDebugBuffer();
        QVERIFY2(buffer.contains(qsl("gmcp event <gmcp.Char.Vitals> {\"hp\":\"100\",\"maxhp\":\"100\"}")), "The GMCP frame was not printed with the event it arrived on");
        QVERIFY2(!buffer.contains(qsl("display(gmcp)")), "A payload that fitted was elided anyway");
    }

    // One event is raised per level of the key, all carrying the same frame -
    // printing it on each would triple every message for a two-level key.
    void test_protocolPayloadIsNotRepeatedForEveryKeyLevel()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);

        QString key = qsl("Char.Vitals");
        host->getLuaInterpreter()->setGMCPTable(key, qsl("{\"hp\":\"100\"}"));

        const QString buffer = joinedDebugBuffer();
        QVERIFY2(buffer.contains(qsl("gmcp event <gmcp.Char>")), "The event raised for the parent key was not printed");
        QCOMPARE(buffer.count(qsl("\"hp\":\"100\"")), 1);
    }

    // A single frame can run to tens of kilobytes, which would bury everything
    // around it - so past the cap the rest is left to display().
    void test_longProtocolPayloadIsElided()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        // Wide enough that what is printed lands on one buffer line, so this
        // tests the eliding rather than the console's wrapping:
        mudlet::smpDebugConsole->setWrapAt(4000);

        // 1211 characters in total, of which the first 1000 are inlined:
        const QString filler = QString(1200, QLatin1Char('x'));
        QString key = qsl("Room.Info");
        host->getLuaInterpreter()->setGMCPTable(key, qsl("{\"desc\":\"%1\"}").arg(filler));

        const QString buffer = joinedDebugBuffer();
        QVERIFY2(buffer.contains(qsl("gmcp event <gmcp.Room.Info> {\"desc\":\"xxx")), "The start of an over-long payload was not printed");
        QVERIFY2(buffer.contains(qsl("... (211 more characters, display(gmcp) to see all)")), "An elided payload did not say how much of it was left out");
        QVERIFY2(!buffer.contains(QString(1000, QLatin1Char('x'))), "The whole of an over-long payload reached the console");
    }

    // Several call sites emit a header and then a csmContinue fragment as two
    // separate TDebug objects. The fragment has to share the header's fate, or
    // the console is left with a bare "<some captured text>" hanging on its own.
    void test_continuationFollowsItsHeader()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setTextFilter(qsl("capture group"), Qt::CaseInsensitive);

        TDebug(Qt::darkCyan, Qt::black, TDebug::Category::TriggerDetail) << "capture group #1 = " >> host;
        TDebug(Qt::darkMagenta, Qt::black, TDebug::Category::TriggerDetail) << TDebug::csmContinue << "<the captured text>\n" >> host;

        QVERIFY2(debugBufferContains(qsl("capture group #1")), "Header matching the text filter was dropped");
        QVERIFY2(debugBufferContains(qsl("<the captured text>")), "Continuation fragment was orphaned by the text filter");
    }

    void test_continuationIsDroppedWithItsHeader()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setTextFilter(qsl("something else entirely"), Qt::CaseInsensitive);

        TDebug(Qt::darkCyan, Qt::black, TDebug::Category::TriggerDetail) << "capture group #1 = " >> host;
        TDebug(Qt::darkMagenta, Qt::black, TDebug::Category::TriggerDetail) << TDebug::csmContinue << "<the captured text>\n" >> host;

        QVERIFY2(!debugBufferContains(qsl("<the captured text>")), "Continuation fragment survived although its header was filtered out");
    }

    // The text worth searching for usually sits in the fragment, not the head -
    // the game line in "new line arrived:", the trigger name in "ERROR:". A
    // fragment that matches has to bring its head back with it, or filtering on
    // the obvious thing hides the message it belongs to.
    void test_matchingFragmentBringsBackItsHeader()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setTextFilter(qsl("wandering merchant"), Qt::CaseInsensitive);

        TDebug(Qt::darkGreen, Qt::black, TDebug::Category::GameLine) << "new line arrived:" >> host;
        TDebug(Qt::lightGray, Qt::black, TDebug::Category::GameLine) << TDebug::csmContinue << "You see a wandering merchant here.\n" >> host;

        const QString buffer = joinedDebugBuffer();
        QVERIFY2(buffer.contains(qsl("You see a wandering merchant here.")), "Fragment matching the text filter was dropped");
        QVERIFY2(buffer.contains(qsl("new line arrived:")), "Fragment matched the text filter but its header was left behind");
        QVERIFY2(buffer.indexOf(qsl("new line arrived:")) < buffer.indexOf(qsl("wandering merchant")), "Header was printed after the fragment it introduces");
    }

    // A category the head fails is a real "no" - unlike the text filter, no
    // fragment can talk its way past it.
    void test_matchingFragmentCannotDefeatACategoryFilter()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories({TDebug::Category::TriggerMatch});
        TDebug::setTextFilter(qsl("wandering merchant"), Qt::CaseInsensitive);

        TDebug(Qt::darkGreen, Qt::black, TDebug::Category::GameLine) << "new line arrived:" >> host;
        TDebug(Qt::lightGray, Qt::black, TDebug::Category::GameLine) << TDebug::csmContinue << "You see a wandering merchant here.\n" >> host;

        QVERIFY2(!debugBufferContains(qsl("wandering merchant")), "A fragment matching the text filter got past a disabled category");
    }

    // Past the cap the OLDEST held messages are discarded and counted, so that
    // resuming can say how much of the history is missing. The cap is asserted
    // on the queue rather than the console: replaying a full queue is by
    // definition enough to overflow the console's own line limit, which is also
    // why the notice has to come after the replay to survive in it.
    void test_pausedQueueDropsTheOldestPastItsCap()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setPaused(true);

        // Two more than the queue can hold, so exactly the first two go:
        const int limit = TDebug::pausedMessageLimit();
        for (int i = 0; i < limit + 2; ++i) {
            TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << qsl("held message %1\n").arg(i) >> host;
        }

        QCOMPARE(TDebug::pausedMessageCount(), limit);
        QCOMPARE(TDebug::pausedDroppedCount(), 2);

        TDebug::setPaused(false);

        QCOMPARE(TDebug::pausedMessageCount(), 0);
        QVERIFY2(!TDebug::pausedDroppedCount(), "The dropped count survived the replay that was supposed to report it");
        // The newest is at the tail of the replay, so it outlives any trimming:
        QVERIFY2(debugBufferContains(qsl("held message %1").arg(limit + 1)), "The newest held message did not survive the replay");
        QVERIFY2(debugBufferContains(qsl("2 message(s) dropped while paused")), "The dropped-message notice was pushed out of the console by the replay it introduces");
    }

    // A message held back keeps the time it arrived, so a replayed burst does
    // not look as though it all happened the moment the user hit Resume.
    void test_replayedMessageKeepsItsArrivalTime()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setPaused(true);
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "timed message\n" >> host;
        const QString arrivalTime = QTime::currentTime().toString(TBuffer::smTimeStampFormat);

        QTest::qWait(1200ms);
        TDebug::setPaused(false);

        auto* console = mudlet::smpDebugConsole.data();
        int lineOfMessage = -1;
        for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
            if (console->buffer.line(i).contains(qsl("timed message"))) {
                lineOfMessage = i;
                break;
            }
        }
        QVERIFY2(lineOfMessage >= 0, "Held-back message never arrived on resume");
        // Same second, rather than the same millisecond, to stay clear of the
        // wait's own jitter:
        QCOMPARE(console->buffer.timeStampText(lineOfMessage).left(8), arrivalTime.left(8));
    }

    // Narrowing to one trigger is the point of the item filter, so anything
    // belonging to a different one has to go.
    void test_itemFilterKeepsOnlyThatItem()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setItemFilter(qsl("Combat trigger"));

        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch, qsl("Combat trigger")) << "the one being watched\n" >> host;
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch, qsl("Healing trigger")) << "a different trigger\n" >> host;
        TDebug(Qt::darkGreen, Qt::black, TDebug::Category::GameLine) << "a message about no item at all\n" >> host;

        QVERIFY2(debugBufferContains(qsl("the one being watched")), "The item being filtered for was dropped");
        QVERIFY2(!debugBufferContains(qsl("a different trigger")), "Another item's message got past the item filter");
        QVERIFY2(!debugBufferContains(qsl("a message about no item at all")), "A message belonging to no item got past the item filter");
    }

    // The completer offers names case-insensitively, so the filter has to match
    // that way too or picking what was offered silences the console.
    void test_itemFilterIgnoresCase()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setItemFilter(qsl("combat trigger"));

        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch, qsl("Combat Trigger")) << "differently cased\n" >> host;

        QVERIFY2(debugBufferContains(qsl("differently cased")), "The item filter matched case-sensitively");
    }

    // ...but a console that shows literally nothing while a profile starts and
    // stops is indistinguishable from a broken one.
    void test_itemFilterStillShowsSystemMessages()
    {
        startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setItemFilter(qsl("Combat trigger"));

        TDebug(Qt::blue, Qt::white, TDebug::Category::System) << "a profile came or went\n" >> nullptr;

        QVERIFY2(debugBufferContains(qsl("a profile came or went")), "The item filter silenced system messages too");
    }

    void test_clearingTheItemFilterRestoresEverything()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setItemFilter(qsl("Combat trigger"));
        TDebug::setItemFilter(QString());

        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch, qsl("Healing trigger")) << "back again\n" >> host;

        QVERIFY2(debugBufferContains(qsl("back again")), "Clearing the item filter did not restore other items' messages");
    }

    // Closing a profile must not leave its pointer behind in the filter state -
    // a later profile allocated at the same address would start life silenced.
    void test_closingAProfileForgetsItsFilterSetting()
    {
        auto* host = startDebuggingProfile();

        TDebug::setHostEnabled(host, false);
        QVERIFY2(!TDebug::hostEnabled(host), "Profile was not muted to begin with");

        // Mirrors what Host's destructor does - it has no pointer to pass:
        TDebug::removeHost(nullptr, host->getName());

        QVERIFY2(TDebug::hostEnabled(host), "A closed profile's muted setting outlived it");
    }

    // Filtering by profile keeps another profile's chatter out without
    // silencing messages that belong to no profile at all.
    void test_disabledProfileIsSilencedButSystemMessagesAreNot()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setHostEnabled(host, false);

        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "from the muted profile\n" >> host;
        TDebug(Qt::blue, Qt::white, TDebug::Category::System) << "not from any profile\n" >> nullptr;

        QVERIFY2(!debugBufferContains(qsl("from the muted profile")), "Message from a disabled profile reached the console");
        QVERIFY2(debugBufferContains(qsl("not from any profile")), "System message was silenced by a profile filter");

        TDebug::setHostEnabled(host, true);
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "from the profile again\n" >> host;
        QVERIFY2(debugBufferContains(qsl("from the profile again")), "Re-enabling a profile did not restore its messages");
    }

    // Pausing holds messages back rather than throwing them away, and resuming
    // replays them in the order they arrived.
    void test_pauseHoldsMessagesAndResumeReplaysThemInOrder()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setPaused(true);

        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "first while paused\n" >> host;
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "second while paused\n" >> host;

        QCOMPARE(TDebug::pausedMessageCount(), 2);
        QVERIFY2(!debugBufferContains(qsl("first while paused")), "A message arriving while paused was shown anyway");

        TDebug::setPaused(false);

        const QString buffer = joinedDebugBuffer();
        QVERIFY2(buffer.contains(qsl("first while paused")), "A message held back while paused was lost on resume");
        QVERIFY2(buffer.contains(qsl("second while paused")), "A message held back while paused was lost on resume");
        QVERIFY2(buffer.indexOf(qsl("first while paused")) < buffer.indexOf(qsl("second while paused")), "Held-back messages were replayed out of order");
        QCOMPARE(TDebug::pausedMessageCount(), 0);
    }

    // A filtered-out message must not even be held back, so that pausing with
    // the noisy categories off stays cheap.
    void test_pauseDoesNotHoldFilteredOutMessages()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories({TDebug::Category::TriggerMatch});
        TDebug::setPaused(true);

        TDebug(Qt::darkGreen, Qt::black, TDebug::Category::GameLine) << "filtered out while paused\n" >> host;

        QCOMPARE(TDebug::pausedMessageCount(), 0);
        TDebug::setPaused(false);
        QVERIFY2(!debugBufferContains(qsl("filtered out while paused")), "A filtered-out message appeared after resuming");
    }

    // Clearing the console while paused must also drop what is being held, or
    // resuming would immediately refill the console the user just emptied.
    void test_discardingPausedMessagesEmptiesTheQueue()
    {
        auto* host = startDebuggingProfile();

        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setPaused(true);
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "about to be discarded\n" >> host;
        QCOMPARE(TDebug::pausedMessageCount(), 1);

        TDebug::discardPausedMessages();
        QCOMPARE(TDebug::pausedMessageCount(), 0);

        TDebug::setPaused(false);
        QVERIFY2(!debugBufferContains(qsl("about to be discarded")), "A discarded message was replayed on resume");
    }

    void test_lineReachesTheSinkOnceWithItsColours()
    {
        RecordingDebugSink sink;
        installSink(sink);
        TDebug::setEnabledCategories(TDebug::csmAllCategories);

        const qint64 before = QDateTime::currentMSecsSinceEpoch();
        TDebug(Qt::red, Qt::yellow, TDebug::Category::TriggerMatch) << "one line\n" >> nullptr;
        const qint64 after = QDateTime::currentMSecsSinceEpoch();

        QCOMPARE(sink.lines.size(), 1);
        QVERIFY2(sink.lines.at(0).text.endsWith(qsl("one line\n")), qPrintable(sink.lines.at(0).text));
        QCOMPARE(sink.lines.at(0).foreground, QColor(Qt::red));
        QCOMPARE(sink.lines.at(0).background, QColor(Qt::yellow));
        QVERIFY2(before <= sink.lines.at(0).arrivalMSecs && sink.lines.at(0).arrivalMSecs <= after, "A line shown as it arrived was not stamped with its arrival time");
    }

    // A profile can start, and say so, before anyone has opened the console.
    // Those lines are kept, and the first one to find a sink brings them out
    // ahead of itself in the order they came.
    void test_linesWrittenWithoutASinkAreReplayedInOrderOnceOneIsInstalled()
    {
        RecordingDebugSink sink;
        installSink(sink);
        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setSink(nullptr);

        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "first with no sink\n" >> nullptr;
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "second with no sink\n" >> nullptr;

        TDebug::setSink(&sink);
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "first with a sink\n" >> nullptr;

        QCOMPARE(sink.lines.size(), 3);
        QVERIFY2(sink.lines.at(0).text.contains(qsl("first with no sink")), qPrintable(sink.lines.at(0).text));
        QVERIFY2(sink.lines.at(1).text.contains(qsl("second with no sink")), qPrintable(sink.lines.at(1).text));
        QVERIFY2(sink.lines.at(2).text.contains(qsl("first with a sink")), qPrintable(sink.lines.at(2).text));
    }

    // The backlog is stamped when it is written, not when the console that
    // finally shows it turns up - otherwise five minutes of play looks like it
    // all happened the moment the Central Debug Console was first opened.
    void test_backlogIsStampedWhenItIsWrittenNotWhenItIsReplayed()
    {
        RecordingDebugSink sink;
        installSink(sink);
        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setSink(nullptr);

        const qint64 before = QDateTime::currentMSecsSinceEpoch();
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "written with no sink\n" >> nullptr;
        const qint64 after = QDateTime::currentMSecsSinceEpoch();
        QVERIFY2(sink.lines.isEmpty(), "A line written with no sink installed reached one anyway");

        // Long enough that a stamp taken when the sink arrives cannot land
        // inside the arrival window:
        QTest::qWait(100ms);
        TDebug::setSink(&sink);
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "written with a sink\n" >> nullptr;

        QCOMPARE(sink.lines.size(), 2);
        QVERIFY2(sink.lines.at(0).text.contains(qsl("written with no sink")), qPrintable(sink.lines.at(0).text));
        const qint64 stamped = sink.lines.at(0).arrivalMSecs;
        QVERIFY2(before <= stamped && stamped <= after, qPrintable(qsl("Backlog line was stamped %1, outside its arrival window %2 - %3").arg(stamped).arg(before).arg(after)));
    }

    // Lines written with no sink wait for one, but only as many as the console
    // could show: a run that never opens it would otherwise keep them all for as
    // long as it lasts. The oldest go first, and the sink that finally turns up
    // is told how many - once.
    void test_backlogDropsTheOldestPastItsCapAndSaysHowMany()
    {
        RecordingDebugSink sink;
        installSink(sink);
        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setSink(nullptr);

        // Two more than the backlog can hold, so exactly the first two go:
        const int limit = TDebug::messageQueueLimit();
        for (int i = 0; i < limit + 2; ++i) {
            TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << qsl("backlog message %1\n").arg(i) >> nullptr;
        }

        TDebug::setSink(&sink);
        TDebug::flushMessageQueue();

        QCOMPARE(sink.lines.size(), limit + 1);
        QVERIFY2(sink.lines.at(0).text.endsWith(qsl("backlog message 2\n")), qPrintable(sink.lines.at(0).text));
        QVERIFY2(sink.lines.at(limit - 1).text.endsWith(qsl("backlog message %1\n").arg(limit + 1)), qPrintable(sink.lines.at(limit - 1).text));
        QVERIFY2(sink.lines.last().text.contains(qsl("2 older message(s) were dropped")), qPrintable(sink.lines.last().text));

        sink.lines.clear();
        TDebug::setSink(nullptr);
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "later backlog\n" >> nullptr;
        TDebug::setSink(&sink);
        TDebug::flushMessageQueue();
        QCOMPARE(sink.lines.size(), 1);
        QVERIFY2(sink.lines.at(0).text.endsWith(qsl("later backlog\n")), qPrintable(sink.lines.at(0).text));
    }

    // The notice has to survive the console it is replayed into: a full backlog
    // is as many lines as that console keeps, so it must not push the notice out.
    void test_droppedBacklogNoticeSurvivesAFullReplayIntoTheConsole()
    {
        startDebuggingProfile();
        auto* console = mudlet::smpDebugConsole.data();
        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug::setSink(nullptr);

        const int limit = TDebug::messageQueueLimit();
        for (int i = 0; i < limit + 2; ++i) {
            TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << qsl("backlog message %1\n").arg(i) >> nullptr;
        }

        TDebug::setSink(console);
        TDebug::flushMessageQueue();

        QVERIFY2(debugBufferContains(qsl("backlog message %1").arg(limit + 1)), "The newest backlog line did not reach the console");
        QVERIFY2(debugBufferContains(qsl("2 older message(s) were dropped while the Central Debug Console was closed")),
                 "The dropped-message notice was pushed out of the console by the backlog it introduces");
    }

    // Resuming hands each held line to the sink stamped with the time it
    // arrived, not the time it was let through.
    void test_resumingHandsHeldLinesToTheSinkWithTheirArrivalTimes()
    {
        RecordingDebugSink sink;
        installSink(sink);
        TDebug::setEnabledCategories(TDebug::csmAllCategories);

        TDebug::setPaused(true);
        const qint64 before = QDateTime::currentMSecsSinceEpoch();
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "held first\n" >> nullptr;
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "held second\n" >> nullptr;
        const qint64 after = QDateTime::currentMSecsSinceEpoch();
        QVERIFY2(sink.lines.isEmpty(), "A line arriving while paused reached the sink");
        QCOMPARE(TDebug::pausedMessageCount(), 2);

        // Long enough that a stamp taken on resume cannot land inside the
        // arrival window:
        QTest::qWait(100ms);
        TDebug::setPaused(false);

        QCOMPARE(sink.lines.size(), 2);
        QVERIFY2(sink.lines.at(0).text.contains(qsl("held first")), qPrintable(sink.lines.at(0).text));
        QVERIFY2(sink.lines.at(1).text.contains(qsl("held second")), qPrintable(sink.lines.at(1).text));
        for (const auto& line : sink.lines) {
            QVERIFY2(before <= line.arrivalMSecs && line.arrivalMSecs <= after,
                     qPrintable(qsl("Replayed line was stamped %1, outside its arrival window %2 - %3").arg(line.arrivalMSecs).arg(before).arg(after)));
        }
    }

    // Opening the Central Debug Console makes it the sink...
    void test_centralDebugConsoleIsInstalledAsTheSink()
    {
        startDebuggingProfile();

        QVERIFY(mudlet::smpDebugConsole);
        QCOMPARE(TDebug::sink(), static_cast<TDebug::Sink*>(mudlet::smpDebugConsole.data()));
    }

    void test_spawnCallbackErrorReachesTheDebugConsole()
    {
#if defined(Q_OS_WIN)
        QSKIP("no /bin/echo for the child");
#endif
#if !defined(INCLUDE_SPAWN)
        QSKIP("this build of Mudlet cannot start processes");
#endif
        auto* host = startDebuggingProfile();
        TDebug::setEnabledCategories({TDebug::Category::Error});

        host->getLuaInterpreter()->compileAndExecuteScript(qsl(R"(spawn(function() error("spawnCallbackBoom") end, "/bin/echo", "x"))"));

        QTRY_VERIFY2_WITH_TIMEOUT(debugBufferContains(qsl("spawnCallbackBoom")), qPrintable(joinedDebugBuffer()), 5000);
    }

    // ...and destroying it takes it back out, so nothing is left pointing at a
    // console that has gone. Closing its window is what destroys it, both when
    // the profile it belongs to closes and when Mudlet does.
    void test_destroyingTheCentralDebugConsoleDetachesTheSink()
    {
        startDebuggingProfile();
        QVERIFY(TDebug::sink());

        mudlet::smpDebugArea->setAttribute(Qt::WA_DeleteOnClose);
        mudlet::smpDebugArea->close();
        QTRY_VERIFY2(!mudlet::smpDebugConsole, "Closing the debug area did not destroy its console");

        QVERIFY2(!TDebug::sink(), "The Central Debug Console was destroyed but is still installed as the sink");

        // ...and lines written afterwards wait for the next console instead
        // of going to the old one:
        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        TDebug(Qt::blue, Qt::black, TDebug::Category::TriggerMatch) << "after the console went\n" >> nullptr;
        RecordingDebugSink late;
        TDebug::setSink(&late);
        TDebug::flushMessageQueue();
        QCOMPARE(late.lines.size(), 1);
        QVERIFY2(late.lines.at(0).text.contains(qsl("after the console went")), qPrintable(late.lines.at(0).text));
    }

    void test_announcingFiltersNamesBothKindsAndNeverQueues()
    {
        RecordingDebugSink sink;
        installSink(sink);
        TDebug::setEnabledCategories({TDebug::Category::TriggerMatch});
        TDebug::setItemFilter(qsl("Combat trigger"));

        TDebug::announceFilters();
        QCOMPARE(sink.lines.size(), 2);
        QVERIFY2(sink.lines.at(0).text.contains(qsl("kind(s) of message are hidden")), qPrintable(sink.lines.at(0).text));
        QVERIFY2(sink.lines.at(1).text.contains(qsl("Showing only messages about \"Combat trigger\"")), qPrintable(sink.lines.at(1).text));

        // The notice is re-issued every time the console opens, so with no
        // console it must not pile up for the next one:
        TDebug::setSink(nullptr);
        TDebug::announceFilters();
        RecordingDebugSink late;
        TDebug::setSink(&late);
        TDebug::flushMessageQueue();
        QVERIFY2(late.lines.isEmpty(), qPrintable(late.lines.isEmpty() ? QString() : late.lines.at(0).text));
    }

    // TDebug reports profile identifier changes rather than reaching into the
    // GUI itself; the tab refresh is only asked for in debug mode.
    void test_profileChangesAreReportedToTheObserver()
    {
        auto* previous = TDebug::profileObserver();
        RecordingProfileObserver observer;
        TDebug::setProfileObserver(&observer);
        StandInHost standIn;
        auto* pOther = standIn.host();

        TDebug::smDebugMode = false;
        TDebug::addHost(pOther, qsl("Observed profile"));
        QCOMPARE(observer.calls, QStringList{qsl("profilesChanged")});

        observer.calls.clear();
        TDebug::removeHost(pOther, qsl("Observed profile"));
        QCOMPARE(observer.calls, QStringList{qsl("profilesChanged")});

        observer.calls.clear();
        TDebug::smDebugMode = true;
        TDebug::addHost(pOther, qsl("Observed profile"));
        QCOMPARE(observer.calls, (QStringList{qsl("profilesChanged"), qsl("profileAddedInDebugMode")}));

        observer.calls.clear();
        TDebug::changeHostName(pOther, qsl("Renamed profile"));
        QCOMPARE(observer.calls, (QStringList{qsl("profileRenamed Renamed profile %1").arg(TDebug::getTag(pOther)), qsl("profilesChanged")}));

        TDebug::removeHost(pOther, qsl("Renamed profile"));
        TDebug::setProfileObserver(previous);
    }

    // The GUI's observer is installed by mudlet's constructor, before init()
    // makes the tab bar, and is never uninstalled, so it outlives mudlet too.
    void test_aRenameBeforeTheTabBarExistsIsSafe()
    {
        StandInHost standIn;
        TDebug::addHost(standIn.host(), qsl("Early profile"));
        auto* tabBar = std::exchange(mudlet::self()->mpTabBar, nullptr);

        TDebug::changeHostName(standIn.host(), qsl("Renamed early"));

        mudlet::self()->mpTabBar = tabBar;
        QCOMPARE(TDebug::getTag(standIn.host()).isNull(), false);
    }

    void test_aRenameAfterTheWindowIsGoneIsSafe()
    {
        StandInHost standIn;
        TDebug::addHost(standIn.host(), qsl("Late profile"));
        delete mudlet::self();

        TDebug::changeHostName(standIn.host(), qsl("Renamed late"));

        QCOMPARE(TDebug::getTag(standIn.host()).isNull(), false);
    }

    void test_aProfileAddedInDebugModeAfterTheWindowIsGoneIsSafe()
    {
        StandInHost standIn;
        delete mudlet::self();
        TDebug::smDebugMode = true;

        TDebug::addHost(standIn.host(), qsl("Late profile"));
        // the tab refresh is asked for once idle
        QTest::qWait(50ms);

        QCOMPARE(TDebug::getTag(standIn.host()).isNull(), false);
    }

    // The GUI's observer keeps the filter bar's profile menu and the profile
    // tabs' identifier prefixes in step with those changes.
    void test_profileChangesReachTheFilterBarAndTabs()
    {
        auto* host = startDebuggingProfile();
        auto* tabBar = mudlet::self()->mpTabBar;
        const int tab = tabBar->tabIndex(mHostname);
        QVERIFY(tab > -1);
        tabBar->applyPrefixToDisplayedText(tab, QString());
        QCOMPARE(tabBar->tabText(tab), mHostname);
        StandInHost standIn;
        auto* pOther = standIn.host();

        TDebug::addHost(pOther, qsl("Second profile"));
        QVERIFY2(profileMenuLists(qsl("Second profile")), "Adding a profile did not refresh the filter bar's profile menu");
        QTRY_COMPARE(tabBar->tabText(tab), TDebug::getTag(host) + mHostname);

        // Taking this profile's name makes the stand-in's tag land on its tab,
        // which tells it apart from the tag the tab already carries:
        TDebug::changeHostName(pOther, mHostname);
        QCOMPARE(tabBar->tabText(tab), TDebug::getTag(pOther) + mHostname);
        QVERIFY2(!profileMenuLists(qsl("Second profile")), "Renaming a profile did not refresh the filter bar's profile menu");

        TDebug::removeHost(pOther, mHostname);
        QVERIFY2(profileMenuEntries().size() == 1, qPrintable(profileMenuEntries().join(qsl(", "))));
    }

    // The find bar floats over the console rather than sitting in a layout, so
    // nothing but the console itself keeps it in the corner and inside the
    // window.
    void test_findBarFloatsInTheBottomRightCorner()
    {
        startDebuggingProfile();

        auto* console = mudlet::smpDebugConsole.data();
        console->resize(800, 600);
        console->showSearchBar();

        auto* findBar = console->mpFindBar.data();
        QVERIFY2(findBar, "The Central Debug Console has no find bar");
        QVERIFY2(!findBar->isHidden(), "Asking for the find bar left it hidden");
        QVERIFY2(findBar->width() < console->width() / 2, "The find bar takes up the width of the console instead of only the room it needs");
        QVERIFY2(console->rect().contains(findBar->geometry()), "The find bar hangs outside the console");
        const QPoint middle = findBar->geometry().center();
        QVERIFY2(middle.x() > console->width() / 2 && middle.y() > console->height() / 2, "The find bar is not in the bottom right corner");
    }

    void test_findBarKeepsItsCornerOnResize()
    {
        startDebuggingProfile();

        auto* console = mudlet::smpDebugConsole.data();
        console->resize(800, 600);
        console->showSearchBar();

        auto* findBar = console->mpFindBar.data();
        const QRect wasAt = findBar->geometry();
        const QSize wasSized = console->size();
        console->resize(1000, 700);
        // Nothing delivers a resize event to a console that is not on screen,
        // so hand it the one the window system would have:
        QResizeEvent resizeEvent(console->size(), wasSized);
        QCoreApplication::sendEvent(console, &resizeEvent);

        QVERIFY2(findBar->geometry() != wasAt, "The find bar stayed where it was when the console was resized around it");
        QVERIFY2(console->rect().contains(findBar->geometry()), "Resizing the console left the find bar outside it");
        const QPoint middle = findBar->geometry().center();
        QVERIFY2(middle.x() > console->width() / 2 && middle.y() > console->height() / 2, "The find bar did not follow the corner it hangs off");
    }

    // #604: the console has no command line to copy for it, so clicking into
    // the text has to take the focus from wherever it was, here the filter
    // bar's text box, for Ctrl+C to reach the console at all.
    void test_ctrlCCopiesTheSelectedText()
    {
        startDebuggingProfile();
        auto* console = mudlet::smpDebugConsole.data();
        const QString sentinel = qsl("qzxdebugcopyline");
        console->print(qsl("%1\n").arg(sentinel));

        mudlet::smpDebugArea->show();
        mudlet::smpDebugArea->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(mudlet::smpDebugArea), "the debug window never became active");
        auto* textFilter = mudlet::smpDebugFilterBar->findChild<QLineEdit*>();
        QVERIFY2(textFilter, "the filter bar has no text box to start with the focus");
        textFilter->setFocus();
        QTRY_VERIFY2(textFilter->hasFocus(), "the filter bar's text box would not take the focus");

        QClipboard* clipboard = QApplication::clipboard();
        QVERIFY(clipboard);
        clipboard->setText(qsl("nothing has been copied yet"));

        QTest::mouseClick(console->mUpperPane, Qt::LeftButton, Qt::NoModifier, console->mUpperPane->rect().center());
        console->mUpperPane->slot_selectAll();
        QVERIFY2(!console->mUpperPane->mSelectedRegion.isEmpty(), "select-all put no selection on the console");

        QWidget* focused = QApplication::focusWidget();
        QVERIFY2(focused, "nothing in the application has the focus to press Ctrl+C in");
        QTest::keyClick(focused, Qt::Key_C, Qt::ControlModifier);

        QVERIFY2(clipboard->text().contains(sentinel), qPrintable(qsl("Ctrl+C copied '%1' rather than the console's selection").arg(clipboard->text().left(60))));
    }

    // The script editor's error console has no command line either, and people
    // copy errors out of it to report them
    void test_ctrlCCopiesTheErrorConsolesSelection()
    {
        auto* host = startDebuggingProfile();
        mudlet::self()->slot_showScriptDialog();
        dlgTriggerEditor* editor = HostDialogs::of(host).mpEditorDialog;
        QVERIFY2(editor, "the editor dialog was not created");
        TConsole* console = editor->mpErrorConsole;
        console->show();
        editor->resize(1200, 900);
        QTRY_VERIFY2(!console->mUpperPane->visibleRegion().isEmpty(), "the error console never came into view");
        editor->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(editor), "the editor never became active");
        const QString sentinel = qsl("qzxerrorcopyline");
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("debugc(\"%1\")").arg(sentinel)));

        QClipboard* clipboard = QApplication::clipboard();
        QVERIFY(clipboard);
        clipboard->setText(qsl("nothing has been copied yet"));

        QTest::mouseClick(console->mUpperPane, Qt::LeftButton, Qt::NoModifier, console->mUpperPane->rect().center());
        console->mUpperPane->slot_selectAll();
        QVERIFY2(!console->mUpperPane->mSelectedRegion.isEmpty(), "select-all put no selection on the error console");

        QWidget* focused = QApplication::focusWidget();
        QVERIFY2(focused, "nothing in the application has the focus to press Ctrl+C in");
        QTest::keyClick(focused, Qt::Key_C, Qt::ControlModifier);

        QVERIFY2(clipboard->text().contains(sentinel), qPrintable(qsl("Ctrl+C copied '%1' rather than the error console's selection").arg(clipboard->text().left(60))));
    }

    // Nor may leaving the error console for the script editor's own widgets
    void test_leavingTheErrorConsoleKeepsTheProfilesCaretMode()
    {
        auto* host = startDebuggingProfile();
        mudlet::self()->slot_showScriptDialog();
        dlgTriggerEditor* editor = HostDialogs::of(host).mpEditorDialog;
        QVERIFY2(editor, "the editor dialog was not created");
        TConsole* console = editor->mpErrorConsole;
        console->show();
        editor->resize(1200, 900);
        QTRY_VERIFY2(!console->mUpperPane->visibleRegion().isEmpty(), "the error console never came into view");
        editor->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(editor), "the editor never became active");
        host->setCaretEnabled(true);
        QVERIFY2(QApplication::activeWindow() == editor, "turning caret mode on took the editor's activation");

        QTest::mouseClick(console->mUpperPane, Qt::LeftButton, Qt::NoModifier, console->mUpperPane->rect().center());
        QTRY_VERIFY2(console->mUpperPane->hasFocus(), "clicking the error console did not give it the focus");
        QVERIFY2(host->caretEnabled(), "caret mode was off before the focus left the error console");

        auto* searchArea = editor->findChild<QLineEdit*>();
        QVERIFY2(searchArea, "the editor has no text box to move the focus to");
        searchArea->setFocus(Qt::MouseFocusReason);
        QTRY_VERIFY2(!console->mUpperPane->hasFocus(), "the error console kept the focus");

        QVERIFY2(host->caretEnabled(), "leaving the error console turned off the profile's caret mode");
    }

    // Caret mode belongs to the profile's own console, so leaving a debug pane for the filter box must not turn it off
    void test_leavingADebugPaneKeepsTheProfilesCaretMode()
    {
        auto* host = startDebuggingProfile();
        auto* console = mudlet::smpDebugConsole.data();
        QCOMPARE(console->mpHost.data(), host);

        mudlet::smpDebugArea->show();
        mudlet::smpDebugArea->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(mudlet::smpDebugArea), "the debug window never became active");
        host->setCaretEnabled(true);
        QVERIFY2(QApplication::activeWindow() == mudlet::smpDebugArea, "turning caret mode on took the debug window's activation");
        QTest::mouseClick(console->mUpperPane, Qt::LeftButton, Qt::NoModifier, console->mUpperPane->rect().center());
        QTRY_VERIFY2(console->mUpperPane->hasFocus(), "clicking the debug pane did not give it the focus");
        QVERIFY2(host->caretEnabled(), "caret mode was off before the focus left the debug pane");

        auto* textFilter = mudlet::smpDebugFilterBar->findChild<QLineEdit*>();
        QVERIFY2(textFilter, "the filter bar has no text box to move the focus to");
        textFilter->setFocus();
        QTRY_VERIFY2(textFilter->hasFocus(), "the filter bar's text box would not take the focus");

        QVERIFY2(host->caretEnabled(), "leaving the debug pane turned off the profile's caret mode");
    }

    // #7525: a screen reader user reaches the debug window's text with Tab and can leave it the same way
    void test_tabReachesAndLeavesTheDebugPane()
    {
        startDebuggingProfile();
        auto* pane = mudlet::smpDebugConsole->mUpperPane;
        QVERIFY2(pane->focusPolicy() & Qt::TabFocus, "the debug pane is left out of the Tab order");
        QVERIFY2(showDebugWindow(), "the debug window never became active");

        auto* textFilter = mudlet::smpDebugFilterBar->findChild<QLineEdit*>();
        QVERIFY2(textFilter, "the filter bar has no text box to start tabbing from");
        textFilter->setFocus(Qt::OtherFocusReason);
        QTRY_VERIFY2(textFilter->hasFocus(), "the filter bar's text box would not take the focus");
        for (int presses = 0; presses < 50 && !pane->hasFocus() && QApplication::focusWidget(); ++presses) {
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        }
        QVERIFY2(pane->hasFocus(), "Tab never reached the debug pane");

        QTest::keyClick(pane, Qt::Key_Tab);
        QVERIFY2(!pane->hasFocus(), "Tab could not leave the debug pane");
    }

    // #7525: the arrow keys read the debug window's text by itself, with the profile's caret mode left off
    void test_arrowKeysMoveThroughTheDebugPaneWithoutCaretMode()
    {
        QAccessible::installFactory(TAccessibleTextEdit::textEditFactory);
        auto* host = startDebuggingProfile();
        QVERIFY2(!host->caretEnabled(), "the profile started in caret mode");
        auto* console = mudlet::smpDebugConsole.data();
        console->print(qsl("qzxfirst\nqzxsecond\nqzxthird\n"));
        auto* pane = console->mUpperPane;
        QVERIFY2(showDebugWindow(), "the debug window never became active");

        pane->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY2(pane->hasFocus(), "the debug pane would not take the focus");
        const int lastLine = lineHolding(qsl("qzxthird"));
        QVERIFY2(lastLine > 0, "the printed lines never reached the debug console");
        QCOMPARE(pane->mCaretLine, lastLine);

        QTest::keyClick(pane, Qt::Key_Up);
        QCOMPARE(pane->mCaretLine, lastLine - 1);
        QTest::keyClick(pane, Qt::Key_Right);
        QCOMPARE(pane->mCaretColumn, 1);

        QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(pane);
        QVERIFY2(iface && iface->textInterface(), "the debug pane offers a screen reader no text to read");
        auto* ti = iface->textInterface();
        int start = 0;
        int end = 0;
        const QString line = ti->textAtOffset(ti->cursorPosition(), QAccessible::LineBoundary, &start, &end);
        QVERIFY2(line.contains(qsl("qzxsecond")), qPrintable(qsl("a screen reader would read '%1' at the caret rather than the line it moved to").arg(line)));
        QCOMPARE(ti->cursorPosition() - start, 1);

        QVERIFY2(!host->caretEnabled(), "reading the debug pane turned on the profile's caret mode");
    }

    // A click is mapped onto the view as it stands, so taking the focus by mouse must not scroll it to the caret
    void test_clickingIntoTheDebugPaneLeavesItsScrollAlone()
    {
        startDebuggingProfile();
        auto* console = mudlet::smpDebugConsole.data();
        for (int i = 0; i < 200; ++i) {
            console->print(qsl("qzxline %1\n").arg(i));
        }
        auto* pane = console->mUpperPane;
        QVERIFY2(showDebugWindow(), "the debug window never became active");
        auto* textFilter = mudlet::smpDebugFilterBar->findChild<QLineEdit*>();
        QVERIFY2(textFilter, "the filter bar has no text box to hold the focus");
        textFilter->setFocus(Qt::OtherFocusReason);
        QTRY_VERIFY2(textFilter->hasFocus(), "the filter bar's text box would not take the focus");
        pane->scrollTo(80);
        const int topLine = pane->imageTopLine();

        QTest::mouseClick(pane, Qt::LeftButton, Qt::NoModifier, pane->rect().center());
        QTRY_VERIFY2(pane->hasFocus(), "clicking the debug pane did not give it the focus");

        QCOMPARE(pane->imageTopLine(), topLine);
    }

    // Windows and Linux only: nothing grabs the keyboard for caret mode elsewhere
    void test_aDebugPaneMenuClosingLeavesTheKeyboardGrabAlone()
    {
        auto* host = startDebuggingProfile();
        auto* pane = mudlet::smpDebugConsole->mUpperPane;
        host->setCaretEnabled(true);

        QFocusEvent menuClosed(QEvent::FocusIn, Qt::PopupFocusReason);
        QApplication::sendEvent(pane, &menuClosed);

        QVERIFY2(QWidget::keyboardGrabber() != pane, "closing a debug pane's menu took the keyboard from the profile's console");
    }

    void cleanup()
    {
        TDebug::setPaused(false);
        TDebug::discardPausedMessages();
        TDebug::setTextFilter(QString(), Qt::CaseInsensitive);
        TDebug::setItemFilter(QString());
        TDebug::setEnabledCategories(TDebug::csmAllCategories);
        // A profile muted by a test that failed part way through would
        // otherwise silence whatever runs next:
        TDebug::enableAllHosts();
        TDebug::setSink(nullptr);
        TDebug::smDebugMode = false;

        // The debug area has no parent and only the profile-close and
        // application-close paths take it down, neither of which deleting
        // mudlet runs - so a console left here would outlive its Host and
        // make attachDebugArea() a no-op for the next method:
        delete mudlet::smpDebugArea.data();
        delete mpServer;
        mpServer = nullptr;
        delete mudlet::self();
        deleteProfileDirectory(mHostname);
    }

private:
    // Starts a profile and brings the Central Debug Console into existence, the
    // way toggling Debug in the editor does.
    Host* startDebuggingProfile()
    {
        startProfile(mHostname, mLocalhost, mPort);
        auto* host = mudlet::self()->getActiveHost();

        mudlet::self()->attachDebugArea(host->getName());
        TDebug::smDebugMode = true;
        // Drain anything the profile emitted while starting up, so each test
        // only sees what it wrote itself:
        TDebug::flushMessageQueue();
        mudlet::smpDebugConsole->clear();
        return host;
    }

    // Installs the stand-in and drains into it whatever earlier methods left
    // queued while no console existed, so a test only sees the lines it wrote
    // itself.
    void installSink(RecordingDebugSink& sink)
    {
        TDebug::setSink(&sink);
        TDebug::flushMessageQueue();
        sink.lines.clear();
    }

    QString joinedDebugBuffer()
    {
        auto* console = mudlet::smpDebugConsole.data();
        QString allText;
        for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
            allText.append(console->buffer.line(i)).append(QChar::Space);
        }
        return allText.simplified();
    }

    bool debugBufferContains(const QString& needle) { return joinedDebugBuffer().contains(needle); }

    bool showDebugWindow()
    {
        mudlet::smpDebugArea->show();
        mudlet::smpDebugArea->activateWindow();
        return QTest::qWaitForWindowActive(mudlet::smpDebugArea);
    }

    int lineHolding(const QString& needle)
    {
        auto* console = mudlet::smpDebugConsole.data();
        for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
            if (console->buffer.line(i).contains(needle)) {
                return i;
            }
        }
        return -1;
    }

    // The filter bar's profile menu is the one whose entries carry a "[A] "
    // style identifier; the category menu's do not.
    QStringList profileMenuEntries()
    {
        QStringList entries;
        const auto menus = mudlet::smpDebugFilterBar->findChildren<QMenu*>();
        for (const auto* menu : menus) {
            const auto actions = menu->actions();
            for (const auto* action : actions) {
                if (action->text().startsWith(QLatin1Char('['))) {
                    entries.append(action->text());
                }
            }
        }
        return entries;
    }

    bool profileMenuLists(const QString& profileName)
    {
        const auto entries = profileMenuEntries();
        return std::any_of(entries.cbegin(), entries.cend(), [&profileName](const QString& entry) {
            return entry.endsWith(profileName);
        });
    }

    void deleteProfileDirectory(const QString& profileName) { TestProfile::removeProfileDirectory(profileName); }

    // Starts a profile by driving the connection dialog, as a user would.
    void startProfile(const QString& hostname, const QString& address, const QString& port)
    {
        QTimer::singleShot(0ms, qApp, [hostname, address, port]() {
            const auto dialog = []() {
                return mudlet::self()->mpConnectionDialog.data();
            };

            mudlet::self()->startAutoLogin({});

            // slot_showConnectionDialog() defers the dialog's show() to a zero
            // timer, and a field cannot take focus before its window is up, so
            // this wait has to spin the event loop to get there. A predicate
            // already true on entry - the dialog merely existing, say - would
            // not: qWaitFor returns without processing anything in that case.
            if (!QTest::qWaitFor(
                        [&dialog]() {
                            return dialog() && dialog()->isVisible();
                        },
                        5s)) {
                qWarning() << "the connection dialog never appeared";
                return;
            }

            // Focus is what each step hands to the next, so the field about to
            // be typed into is the real precondition. Naming it also keeps a
            // missed handoff a legible warning, rather than the null-widget
            // assert QTest::keyClicks() aborts the whole process with.
            const auto waitForFocus = [](QWidget* field, const char* name) {
                if (QTest::qWaitFor(
                            [field]() {
                                return QApplication::focusWidget() == field;
                            },
                            5s)) {
                    return true;
                }
                qWarning() << "focus never reached the" << name << "field";
                return false;
            };

            QTest::mouseClick(dialog()->new_profile_button, Qt::LeftButton);
            if (!waitForFocus(dialog()->profile_name_entry, "profile name")) {
                return;
            }
            QTest::keyClicks(dialog()->profile_name_entry, hostname);
            QTest::keyClick(dialog()->profile_name_entry, Qt::Key_Tab);

            if (!waitForFocus(dialog()->host_name_entry, "server address")) {
                return;
            }
            QTest::keyClicks(dialog()->host_name_entry, address);
            QTest::keyClick(dialog()->host_name_entry, Qt::Key_Tab);

            if (!waitForFocus(dialog()->port_entry, "port")) {
                return;
            }
            QTest::keyClicks(dialog()->port_entry, port);
            QTest::keyClick(dialog()->port_entry, Qt::Key_Return);
        });

        QSignalSpy spy(mudlet::self(), &mudlet::signal_profileLoaded);
        if (!spy.wait(5s)) {
            QFAIL("Profile took too long to load.");
        }
        auto host = mudlet::self()->getActiveHost();
        if (!host) {
            QFAIL("No active host available for the test.");
        }

        if (!TestProfile::waitForConnection(host)) {
            QFAIL("Could not connect with the host.");
        }
    }
};

#include "DebugConsoleFilterTest.moc"
MUDLET_GROUPED_TEST_MAIN(DebugConsoleFilterTest)

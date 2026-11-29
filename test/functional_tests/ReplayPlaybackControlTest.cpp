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
 * Tests the replay toolbar's Pause/Resume and Stop buttons - issue #603.
 *
 * Until these existed a replay could only be got rid of by letting it run to
 * the end or by closing the profile: the main window built a toolbar of Faster,
 * Slower and two labels, and the replay was released from the end of the file,
 * a corrupt-file abort and ~cTelnet(), but from nothing the user could press.
 *
 * The tests drive the QActions by the object name the main window puts on each of
 * them rather than calling cTelnet directly, because a pause that works
 * perfectly but is wired to nothing is the failure worth guarding against - and
 * severing only that wiring does turn them red.
 *
 * The ones that bite hardest:
 *   - resumeWaitsOnlyTheRemainderOfTheHeldGap() covers the remaining-time
 *     banking. Asserting only that a chunk eventually arrives cannot tell a
 *     100ms wait from a 4000ms one, so this one times it.
 *   - theToolbarDrivesTheReplayingProfileNotTheActiveOne() is the reason
 *     MudletReplay::start() takes a Host*. With one profile an implementation that used
 *     getActiveHost() would pass everything else here.
 *   - stopLeavesTheReplaySystemFree(): the replay file and the toolbar are
 *     global to the application rather than per profile, so a Stop that failed
 *     to release them would block every later replay in every profile.
 *
 * Run with: ctest -R ReplayPlaybackControlTest -V
 */

#include <QAction>
#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QToolBar>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "MudletReplay.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class ReplayPlaybackControlTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QTemporaryDir mReplayDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    // Only the last test makes a second profile, to prove the toolbar reaches
    // the profile that started the replay rather than the one in front.
    Host* mpOtherHost = nullptr;
    const QString mHostname = qsl("ReplayControlTest-Host");
    const QString mOtherHostname = qsl("ReplayControlTest-Other");
    QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
    const QString mLocalhost = qsl("localhost");

    // Long enough that a chunk cannot arrive by accident inside a pause, short
    // enough to keep the test a few seconds rather than a few minutes.
    static constexpr int scmChunkGapMsec = 600;
    // The gap the timing test holds a pause inside, and how far into it the
    // pause lands. Banking the remainder then takes a quarter of the gap where
    // restarting it takes the whole gap, and the assertion sits between them -
    // so both margins are a generous fraction of the gap rather than a fixed
    // number of milliseconds that a loaded runner can eat.
    static constexpr int scmLongGapMsec = 4000;
    static constexpr int scmPauseAfterMsec = (scmLongGapMsec * 3) / 4;

    struct Chunk
    {
        qint32 gapMsec = 0;
        QByteArray bytes;
    };

    // Writes a replay in the format cTelnet::processSocketData() records: per
    // chunk a qint32 of milliseconds since the previous one, a qint32 length,
    // then that many raw bytes. The stream version is the one every Mudlet file
    // is pinned to.
    QString writeReplay(const QString& fileName, const QVector<Chunk>& chunks)
    {
        const QString path = qsl("%1/%2").arg(mReplayDir.path(), fileName);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            QWARN(qPrintable(qsl("could not write the replay fixture \"%1\": %2").arg(path, file.errorString())));
            return QString();
        }
        QDataStream stream(&file);
        stream.setVersion(QDataStream::Qt_5_12);
        for (const Chunk& chunk : chunks) {
            stream << chunk.gapMsec;
            stream << static_cast<qint32>(chunk.bytes.size());
            stream.writeRawData(chunk.bytes.constData(), static_cast<int>(chunk.bytes.size()));
        }
        file.close();
        // A short write makes a replay the reader calls corrupt, which would
        // otherwise surface much later as a baffling timing failure:
        if (stream.status() != QDataStream::Ok) {
            QWARN(qPrintable(qsl("the replay fixture \"%1\" was written short").arg(path)));
            return QString();
        }
        return path;
    }

    QString writeThreeChunkReplay(const QString& fileName)
    {
        return writeReplay(fileName, {{20, QByteArrayLiteral("REPLAY_ONE\r\n")}, {scmChunkGapMsec, QByteArrayLiteral("REPLAY_TWO\r\n")}, {scmChunkGapMsec, QByteArrayLiteral("REPLAY_THREE\r\n")}});
    }

    // The console lines carrying the given text, so a chunk that got played
    // twice shows up as two entries rather than merging into one.
    QStringList linesContaining(const QString& text, const Host* pHost = nullptr) const
    {
        QStringList lines;
        TMainConsole* console = (pHost ? pHost : mpHost)->mainConsoleView();
        for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
            if (console->buffer.line(i).contains(text)) {
                lines << console->buffer.line(i);
            }
        }
        return lines;
    }

    bool bufferContains(const QString& text, const Host* pHost = nullptr) const { return !linesContaining(text, pHost).isEmpty(); }

    // The toolbar's controls as a user reaches them: by the object name
    // the main window puts on the action, not by a pointer the test was handed.
    static QAction* replayAction(const QString& objectName) { return mudlet::self()->findChild<QAction*>(objectName); }

    static QLabel* replayTimeLabel() { return mudlet::self()->findChild<QLabel*>(qsl("replay_time_label")); }

    // The main window does not name the toolbar, so it is reached through a
    // button it carries rather than looked up.
    static QToolBar* replayToolBar()
    {
        QAction* pause = replayAction(qsl("replay_pause_action"));
        if (!pause) {
            return nullptr;
        }
        for (QObject* object : pause->associatedObjects()) {
            if (auto* toolBar = qobject_cast<QToolBar*>(object)) {
                return toolBar;
            }
        }
        return nullptr;
    }

    // Opens a profile the way a user would, through the connection dialog. The
    // replay path never touches the socket, but the profile is not usable until
    // it has settled, and the suite's other tests wait the same way.
    Host* startProfile(const QString& hostname)
    {
        Host* pHost = TestProfile::create(hostname, mLocalhost, mPort);
        if (!pHost) {
            return nullptr;
        }
        QSignalSpy connected(&(pHost->mTelnet), &cTelnet::signal_connected);
        if (!connected.wait(3s)) {
            return nullptr;
        }
        return pHost;
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own - see cTelnetBufferTest for why
        // sharing the developer's one breaks profile creation.
        QVERIFY(mConfigDir.isValid());
        QVERIFY(mReplayDir.isValid());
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

        for (const QString& name : {mHostname, mOtherHostname}) {
            QDir(MudletApp::getMudletPath(enums::profileHomePath, name)).removeRecursively();
        }

        mpHost = startProfile(mHostname);
        if (!mpHost) {
            QFAIL("No active host available for the test.");
        }
    }

    void init()
    {
        QVERIFY(mpHost);
        QVERIFY(mpHost->mainConsoleView());
        mpHost->mainConsoleView()->buffer.clear();
        // The replay file and the toolbar are one per application, so a test
        // that left one running would decide the next one's result.
        QVERIFY(!mpHost->mTelnet.isReplaying());
        QVERIFY(!replayAction(qsl("replay_pause_action")));
    }

    void cleanup()
    {
        // Leave nothing running even if an assertion above bailed out early.
        mpHost->mTelnet.stopReplay();
        if (mpOtherHost) {
            mpOtherHost->mTelnet.stopReplay();
        }
        QTRY_VERIFY(!replayAction(qsl("replay_stop_action")));
    }

    // The buttons exist at all, and they are on the replay toolbar rather than
    // merely parented to the main window where no user could reach them.
    void toolbarCarriesPauseAndStopButtons()
    {
        const QString file = writeThreeChunkReplay(qsl("buttons.dat"));
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));

        QAction* pause = replayAction(qsl("replay_pause_action"));
        QAction* stop = replayAction(qsl("replay_stop_action"));
        QVERIFY(pause);
        QVERIFY(stop);
        QVERIFY(pause->isCheckable());
        QVERIFY(!pause->isChecked());
        QToolBar* toolBar = replayToolBar();
        QVERIFY(toolBar);
        QVERIFY(toolBar->actions().contains(pause));
        QVERIFY(toolBar->actions().contains(stop));
        // The pre-existing speed controls survived the two new buttons being
        // inserted ahead of them.
        QVERIFY(toolBar->actions().contains(replayAction(qsl("replay_speed_up_action"))));
        QVERIFY(toolBar->actions().contains(replayAction(qsl("replay_speed_down_action"))));
    }

    // A paused replay plays nothing more until it is resumed, and then carries
    // on from where it was rather than starting over.
    void pauseHoldsPlaybackAndResumeCarriesOn()
    {
        const QString file = writeThreeChunkReplay(qsl("pause.dat"));
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));

        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        QAction* pause = replayAction(qsl("replay_pause_action"));
        QVERIFY(pause);
        // What was on screen when the pause landed, rather than an assumption
        // that the next chunk cannot already have played on a slow machine.
        const int playedWhenPaused = linesContaining(qsl("REPLAY_TWO")).size();
        pause->trigger();

        QVERIFY(pause->isChecked());
        QCOMPARE(pause->text(), qsl("Resume"));
        QVERIFY(mpHost->mTelnet.replayPaused());
        QVERIFY2(replayTimeLabel() && replayTimeLabel()->text().contains(qsl("(paused)")),
                 qPrintable(qsl("the time readout does not say the replay is held: \"%1\"").arg(replayTimeLabel() ? replayTimeLabel()->text() : qsl("<no label>"))));

        // Well past the gap the file asks for before the next chunk.
        QTest::qWait(scmChunkGapMsec * 2);
        QCOMPARE(linesContaining(qsl("REPLAY_TWO")).size(), playedWhenPaused);
        QVERIFY(mpHost->mTelnet.isReplaying());

        pause->trigger();
        QVERIFY(!pause->isChecked());
        QCOMPARE(pause->text(), qsl("Pause"));
        QVERIFY(!mpHost->mTelnet.replayPaused());
        QVERIFY(replayTimeLabel() && !replayTimeLabel()->text().contains(qsl("(paused)")));

        QTRY_VERIFY(bufferContains(qsl("REPLAY_TWO")));
        // Resuming fires the held chunk, it does not also re-arm the timer over
        // it and play it again.
        QCOMPARE(linesContaining(qsl("REPLAY_TWO")).size(), 1);
        QTRY_VERIFY(bufferContains(qsl("REPLAY_THREE")));
    }

    // The readout gains "(paused)" while held, and a button that moved along
    // for it would leave a second click meant for Resume on the label
    void pausingLeavesTheButtonsWhereTheyAre()
    {
        const QString file = writeThreeChunkReplay(qsl("buttonsstay.dat"));
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));

        QAction* pause = replayAction(qsl("replay_pause_action"));
        QToolBar* toolBar = replayToolBar();
        QVERIFY(pause && toolBar);
        QWidget* pauseButton = toolBar->widgetForAction(pause);
        QWidget* stopButton = toolBar->widgetForAction(replayAction(qsl("replay_stop_action")));
        QVERIFY(pauseButton && stopButton);
        QTRY_VERIFY(pauseButton->isVisible() && pauseButton->x() > 0);
        const int pauseBefore = pauseButton->x();
        const int stopBefore = stopButton->x();

        pause->trigger();
        QVERIFY(replayTimeLabel() && replayTimeLabel()->text().contains(qsl("(paused)")));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QCoreApplication::processEvents();

        QCOMPARE(pauseButton->x(), pauseBefore);
        QCOMPARE(stopButton->x(), stopBefore);
    }

    // Icon-only buttons all measure the same, so a replay started like that and
    // then given text labels must widen Pause for its longer Resume text too
    void pausingAfterAnIconSizeChangeLeavesTheButtonsWhereTheyAre()
    {
        const auto restoreIconSize = qScopeGuard([originalIconSize = mudlet::self()->mToolbarIconSize]() {
            mudlet::self()->setToolBarIconSize(originalIconSize);
        });
        mudlet::self()->setToolBarIconSize(1);
        const QString file = writeThreeChunkReplay(qsl("iconsize.dat"));
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));
        mudlet::self()->setToolBarIconSize(4);

        QAction* pause = replayAction(qsl("replay_pause_action"));
        QToolBar* toolBar = replayToolBar();
        QVERIFY(pause && toolBar);
        QWidget* pauseButton = toolBar->widgetForAction(pause);
        QWidget* stopButton = toolBar->widgetForAction(replayAction(qsl("replay_stop_action")));
        QVERIFY(pauseButton && stopButton);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QTRY_VERIFY(pauseButton->isVisible() && pauseButton->x() > 0);
        const int stopBefore = stopButton->x();

        pause->trigger();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QCoreApplication::processEvents();
        QCOMPARE(stopButton->x(), stopBefore);
    }

    // Resuming waits out what was left of the interrupted gap, not the whole of
    // it again. Nothing else here can tell those apart: both end with the chunk
    // arriving, they just differ by seconds.
    void resumeWaitsOnlyTheRemainderOfTheHeldGap()
    {
        const QString file = writeReplay(qsl("remainder.dat"), {{20, QByteArrayLiteral("REPLAY_ONE\r\n")}, {scmLongGapMsec, QByteArrayLiteral("REPLAY_TWO\r\n")}});
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));

        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        // Time the wait rather than assume it: a stall before the pause eats
        // into what is still owed, and the assertion below has to move with it.
        QElapsedTimer sinceGapStarted;
        sinceGapStarted.start();
        QTest::qWait(scmPauseAfterMsec);
        const qint64 intoGap = sinceGapStarted.elapsed();

        QAction* pause = replayAction(qsl("replay_pause_action"));
        QVERIFY(pause);
        if (bufferContains(qsl("REPLAY_TWO"))) {
            // Stalled through the whole gap, so there was never a remainder to
            // bank and this run can say nothing either way.
            QSKIP("the machine stalled for the whole gap, so no wait was left to hold");
        }
        pause->trigger();

        QTest::qWait(scmChunkGapMsec);
        QVERIFY(!bufferContains(qsl("REPLAY_TWO")));

        // Banking the remainder takes what is left; restarting the wait takes
        // the whole gap however slow the machine is. Half way between the two
        // is the threshold, which leaves each of them a margin of an eighth of
        // the gap even before the stall above is accounted for.
        const qint64 owed = scmLongGapMsec - intoGap;
        const qint64 allowed = (owed + scmLongGapMsec) / 2;
        QElapsedTimer sinceResume;
        sinceResume.start();
        pause->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(bufferContains(qsl("REPLAY_TWO")), scmLongGapMsec * 2);
        QVERIFY2(sinceResume.elapsed() < allowed,
                 qPrintable(qsl("resuming waited %1ms with %2ms owed of a %3ms gap (allowed up to %4ms), so the remainder was not banked")
                                    .arg(sinceResume.elapsed())
                                    .arg(owed)
                                    .arg(scmLongGapMsec)
                                    .arg(allowed)));
    }

    // Stop ends the replay there and then - the rest of the file is not played,
    // and the toolbar it was driving goes away.
    // A replayed prompt counts as a live one does: the first ends the link's own output, the next hides it
    void replayedPromptsExpireAnOsc8Link()
    {
        const QByteArray ga("\xff\xf9", 2);
        const QByteArray link("\x1b]8;;send:look?config={\"visibility\":{\"action\":\"conceal\",\"expire\":{\"prompt\":true}}}\x1b\\Hint\x1b]8;;\x1b\\\r\n");
        const QString file = writeReplay(qsl("prompts.dat"), {{20, QByteArrayLiteral("REPLAY_ONE\r\n") + link + ga}, {scmChunkGapMsec, QByteArrayLiteral("REPLAY_TWO") + ga}});
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));

        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));
        QVERIFY2(bufferContains(qsl("Hint")), "the prompt ending the link's own output hid it");

        QTRY_VERIFY(bufferContains(qsl("REPLAY_TWO")));
        QTRY_VERIFY_WITH_TIMEOUT(!bufferContains(qsl("Hint")), 200);
    }

    void stopEndsTheReplayAndTakesTheToolbarDown()
    {
        const QString file = writeThreeChunkReplay(qsl("stop.dat"));
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));

        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        QAction* stop = replayAction(qsl("replay_stop_action"));
        QVERIFY(stop);
        stop->trigger();

        // The two chunks still in the file stay unplayed.
        QTest::qWait(scmChunkGapMsec * 2);
        QVERIFY2(!bufferContains(qsl("REPLAY_TWO")), qPrintable(qsl("the replay kept playing past Stop: %1").arg(linesContaining(qsl("REPLAY_")).join(qsl(" | ")))));
        QVERIFY(!bufferContains(qsl("REPLAY_THREE")));

        QVERIFY(!mpHost->mTelnet.isReplaying());
        QVERIFY(bufferContains(qsl("The replay has been stopped")));
        QTRY_VERIFY(!replayAction(qsl("replay_pause_action")));
        QTRY_VERIFY(!replayAction(qsl("replay_stop_action")));
    }

    // Stopping while paused has to unwind the pause too, and either way the
    // replay file and toolbar - both application-wide - must be free for the
    // next replay to claim.
    void stopLeavesTheReplaySystemFree()
    {
        const QString first = writeThreeChunkReplay(qsl("first.dat"));
        QVERIFY(!first.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, first));
        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        QAction* pause = replayAction(qsl("replay_pause_action"));
        QVERIFY(pause);
        pause->trigger();
        QVERIFY(mpHost->mTelnet.replayPaused());
        QAction* stop = replayAction(qsl("replay_stop_action"));
        QVERIFY(stop);
        stop->trigger();

        QVERIFY(!mpHost->mTelnet.isReplaying());
        QVERIFY(!mpHost->mTelnet.replayPaused());
        QTRY_VERIFY(!replayAction(qsl("replay_pause_action")));

        mpHost->mainConsoleView()->buffer.clear();
        const QString second = writeReplay(qsl("second.dat"), {{20, QByteArrayLiteral("REPLAY_AGAIN\r\n")}});
        QVERIFY(!second.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, second));
        QTRY_VERIFY(bufferContains(qsl("REPLAY_AGAIN")));
        // A one-chunk replay ends on its own, which reaches MudletReplay::over() from
        // loadReplayChunk() rather than from stopReplay() and has to leave the
        // same clean state behind.
        QTRY_VERIFY(!mpHost->mTelnet.isReplaying());
        QVERIFY(bufferContains(qsl("The replay has ended")));

        // Stopping a replay that already finished says nothing and breaks
        // nothing - cleanup() does this after every test.
        mpHost->mTelnet.stopReplay();
        QVERIFY2(!bufferContains(qsl("The replay has been stopped")), "stopping a finished replay posted a message anyway");
    }

    // A replay lua started still gets the toolbar, so Stop is a thing the user
    // can press on it - and unlike the end of the file, which stays quiet for
    // lua's sake, a button the user pressed has to report what it did.
    void stopReportsOnAReplayLuaStarted()
    {
        const QString file = writeThreeChunkReplay(qsl("lua.dat"));
        QVERIFY(!file.isEmpty());
        QString errMsg;
        // A non-null error string is what marks a replay as lua's, and it is
        // also what suppresses the loading notice - so its absence below is
        // what proves this really took the lua path.
        QVERIFY(MudletReplay::self()->load(mpHost, file, &errMsg));
        QVERIFY2(errMsg.isEmpty(), qPrintable(errMsg));
        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));
        QVERIFY(!bufferContains(qsl("Loading replay file")));

        QAction* stop = replayAction(qsl("replay_stop_action"));
        QVERIFY(stop);
        stop->trigger();

        QVERIFY(!mpHost->mTelnet.isReplaying());
        QVERIFY2(bufferContains(qsl("The replay has been stopped")), "a lua-started replay stopped by the user said nothing at all");
    }

    // The readout counts the recording's own gaps, including the one ahead of
    // the chunk already read and waiting to play
    void theTimeReadoutCountsTheRecordedGaps()
    {
        const QString file = writeReplay(qsl("elapsed.dat"), {{20, QByteArrayLiteral("REPLAY_ONE\r\n")}, {2500, QByteArrayLiteral("REPLAY_TWO\r\n")}});
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));
        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        QAction* pause = replayAction(qsl("replay_pause_action"));
        QVERIFY(pause);
        // Pausing refreshes the readout there and then, rather than on the next tick
        pause->trigger();

        QVERIFY(replayTimeLabel());
        QVERIFY2(replayTimeLabel()->text().contains(qsl("Time: 00:00:02")), qPrintable(qsl("the readout does not count the 2.5s gap: \"%1\"").arg(replayTimeLabel()->text())));
    }

    // Faster shortens the gaps still to come: one that would take twenty seconds
    // at normal speed takes a fraction of one at the top speed
    void fasterShortensTheGapsStillToCome()
    {
        const QString file =
                writeReplay(qsl("faster.dat"), {{20, QByteArrayLiteral("REPLAY_ONE\r\n")}, {scmChunkGapMsec, QByteArrayLiteral("REPLAY_TWO\r\n")}, {20000, QByteArrayLiteral("REPLAY_THREE\r\n")}});
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));
        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        QAction* faster = replayAction(qsl("replay_speed_up_action"));
        QVERIFY(faster);
        for (int click = 0; click < 10; ++click) {
            faster->trigger();
        }
        QCOMPARE(MudletReplay::self()->speed(), 1024);

        QTRY_VERIFY(bufferContains(qsl("REPLAY_TWO")));
        QTRY_VERIFY_WITH_TIMEOUT(bufferContains(qsl("REPLAY_THREE")), 5s);
    }

    // The chunk a pause holds was read at the old speed, and Faster has to
    // shorten the wait it still owes rather than only the gaps read after it
    void fasterShortensTheGapAPausedReplayHolds()
    {
        const QString file = writeReplay(qsl("pausedfaster.dat"), {{20, QByteArrayLiteral("REPLAY_ONE\r\n")}, {20000, QByteArrayLiteral("REPLAY_TWO\r\n")}});
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));
        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        QAction* pause = replayAction(qsl("replay_pause_action"));
        QAction* faster = replayAction(qsl("replay_speed_up_action"));
        QVERIFY(pause);
        QVERIFY(faster);
        pause->trigger();
        QVERIFY(mpHost->mTelnet.replayPaused());
        for (int click = 0; click < 10; ++click) {
            faster->trigger();
        }
        QCOMPARE(MudletReplay::self()->speed(), 1024);
        pause->trigger();

        QTRY_VERIFY2_WITH_TIMEOUT(bufferContains(qsl("REPLAY_TWO")), "resuming at the top speed still waited out a gap read at normal speed", 5s);
    }

    // ...and the same for the wait already running when Faster is pressed
    void fasterShortensTheGapAlreadyRunning()
    {
        const QString file = writeReplay(qsl("runningfaster.dat"), {{20, QByteArrayLiteral("REPLAY_ONE\r\n")}, {20000, QByteArrayLiteral("REPLAY_TWO\r\n")}});
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));
        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        QAction* faster = replayAction(qsl("replay_speed_up_action"));
        QVERIFY(faster);
        for (int click = 0; click < 10; ++click) {
            faster->trigger();
        }
        QCOMPARE(MudletReplay::self()->speed(), 1024);

        QTRY_VERIFY2_WITH_TIMEOUT(bufferContains(qsl("REPLAY_TWO")), "Faster left the gap already being waited out at normal speed", 5s);
    }

    // Slower lengthens the wait already running: read at 4x, the 1.6s gap is
    // owed in 400ms until Slower takes it back to normal speed
    void slowerLengthensTheGapAlreadyRunning()
    {
        const QString file = writeReplay(qsl("runningslower.dat"), {{20, QByteArrayLiteral("REPLAY_ONE\r\n")}, {1600, QByteArrayLiteral("REPLAY_TWO\r\n")}});
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));
        QAction* faster = replayAction(qsl("replay_speed_up_action"));
        QAction* slower = replayAction(qsl("replay_speed_down_action"));
        QVERIFY(faster);
        QVERIFY(slower);
        for (int click = 0; click < 2; ++click) {
            faster->trigger();
        }
        QCOMPARE(MudletReplay::self()->speed(), 4);
        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        for (int click = 0; click < 2; ++click) {
            slower->trigger();
        }
        QCOMPARE(MudletReplay::self()->speed(), 1);

        QTest::qWait(800ms);
        QVERIFY2(!bufferContains(qsl("REPLAY_TWO")), "Slower left the gap already being waited out at the faster speed");
        QTRY_VERIFY_WITH_TIMEOUT(bufferContains(qsl("REPLAY_TWO")), 5s);
    }

    // ...and the wait a pause holds
    void slowerLengthensTheGapAPausedReplayHolds()
    {
        const QString file = writeReplay(qsl("pausedslower.dat"), {{20, QByteArrayLiteral("REPLAY_ONE\r\n")}, {1600, QByteArrayLiteral("REPLAY_TWO\r\n")}});
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));
        QAction* pause = replayAction(qsl("replay_pause_action"));
        QAction* faster = replayAction(qsl("replay_speed_up_action"));
        QAction* slower = replayAction(qsl("replay_speed_down_action"));
        QVERIFY(pause);
        QVERIFY(faster);
        QVERIFY(slower);
        for (int click = 0; click < 2; ++click) {
            faster->trigger();
        }
        QCOMPARE(MudletReplay::self()->speed(), 4);
        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        pause->trigger();
        QVERIFY(mpHost->mTelnet.replayPaused());
        for (int click = 0; click < 2; ++click) {
            slower->trigger();
        }
        QCOMPARE(MudletReplay::self()->speed(), 1);
        pause->trigger();

        QTest::qWait(800ms);
        QVERIFY2(!bufferContains(qsl("REPLAY_TWO")), "resuming at normal speed still owed only the wait read at the faster speed");
        QTRY_VERIFY_WITH_TIMEOUT(bufferContains(qsl("REPLAY_TWO")), 5s);
    }

    // A speed change keeps a paused replay held, and going to the top speed and
    // back gives the wait back whole rather than what survived each halving
    void aPausedWaitSurvivesFasterThenSlower()
    {
        const QString file = writeReplay(qsl("pausedroundtrip.dat"), {{20, QByteArrayLiteral("REPLAY_ONE\r\n")}, {2000, QByteArrayLiteral("REPLAY_TWO\r\n")}});
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));
        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        QAction* pause = replayAction(qsl("replay_pause_action"));
        QAction* faster = replayAction(qsl("replay_speed_up_action"));
        QAction* slower = replayAction(qsl("replay_speed_down_action"));
        QVERIFY(pause);
        QVERIFY(faster);
        QVERIFY(slower);
        pause->trigger();
        QVERIFY(mpHost->mTelnet.replayPaused());
        for (int click = 0; click < 10; ++click) {
            faster->trigger();
        }
        QCOMPARE(MudletReplay::self()->speed(), 1024);
        QTest::qWait(300ms);
        QVERIFY2(!bufferContains(qsl("REPLAY_TWO")), "Faster played the chunk a pause was holding");
        QVERIFY(mpHost->mTelnet.replayPaused());

        for (int click = 0; click < 10; ++click) {
            slower->trigger();
        }
        QCOMPARE(MudletReplay::self()->speed(), 1);
        pause->trigger();

        // Rescaling the scaled wait itself, halved and doubled ten times, would keep at most 1024ms of it
        QTest::qWait(1500ms);
        QVERIFY2(!bufferContains(qsl("REPLAY_TWO")), "going to the top speed and back while paused lost the wait the pause was holding");
        QTRY_VERIFY_WITH_TIMEOUT(bufferContains(qsl("REPLAY_TWO")), 5s);
    }

    // The reason MudletReplay::start() takes a Host*: the buttons have to drive the
    // profile that started the replay, not whichever one happens to be in
    // front. With a single profile those are the same and nothing is proven.
    void theToolbarDrivesTheReplayingProfileNotTheActiveOne()
    {
        // A gap no profile start outlasts: on a slow runner loading the second profile took longer than the
        // three-chunk replay, which then ended by itself before the toolbar could be tried on it
        const QString file = writeReplay(qsl("twoprofiles.dat"), {{20, QByteArrayLiteral("REPLAY_ONE\r\n")}, {60000, QByteArrayLiteral("REPLAY_TWO\r\n")}});
        QVERIFY(!file.isEmpty());
        QVERIFY(MudletReplay::self()->load(mpHost, file));
        QTRY_VERIFY(bufferContains(qsl("REPLAY_ONE")));

        mpOtherHost = startProfile(mOtherHostname);
        QVERIFY(mpOtherHost);
        QVERIFY(mpOtherHost != mpHost);
        // The replay is still the first profile's, but the second is in front.
        QCOMPARE(mudlet::self()->getActiveHost(), mpOtherHost);
        QVERIFY(mpHost->mTelnet.isReplaying());
        QVERIFY(!mpOtherHost->mTelnet.isReplaying());

        QAction* pause = replayAction(qsl("replay_pause_action"));
        QVERIFY(pause);
        pause->trigger();
        QVERIFY2(mpHost->mTelnet.replayPaused(), "Pause went to the profile in front rather than the one replaying");

        pause->trigger();
        QVERIFY(!mpHost->mTelnet.replayPaused());

        QAction* stop = replayAction(qsl("replay_stop_action"));
        QVERIFY(stop);
        stop->trigger();
        QVERIFY2(!mpHost->mTelnet.isReplaying(), "Stop went to the profile in front, leaving the replay running and the toolbar stuck up");
        QTRY_VERIFY(!replayAction(qsl("replay_stop_action")));
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        mpOtherHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            for (const QString& name : {mHostname, mOtherHostname}) {
                QDir(MudletApp::getMudletPath(enums::profileHomePath, name)).removeRecursively();
            }
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }
};

#include "ReplayPlaybackControlTest.moc"
MUDLET_GROUPED_TEST_MAIN(ReplayPlaybackControlTest)

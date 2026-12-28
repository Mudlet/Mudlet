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
 * Tests for the off-by-one write in cTelnet::processSocketData() -
 * https://github.com/Mudlet/Mudlet/issues/1065
 *
 * processSocketData() used to terminate its input with
 * "in_buffer[amount + 1] = '\0'", one byte further along than the data it was
 * given. The socket path survived it because slot_socketReadyToBeRead() over-
 * allocates its stack buffer, but the same function is also reached from Lua's
 * feedTelnet() via cTelnet::loopbackTest(), which hands it a QByteArray sized
 * exactly to its contents - so the stray NUL landed one byte past the end of a
 * heap allocation.
 *
 * The discriminating tests are nulTerminatorLandsAtTheDataEnd(), its every-size
 * sibling, and emptyAndErroredReadsLeaveTheBufferAlone(): a sentinel is planted
 * at [amount + 1] and must still be there afterwards. Those fail on the unfixed
 * code without needing a sanitizer, which matters because Windows CI builds
 * without one. Note that the byte at [amount] is written by the later
 * "buffer[datalen] = '\0'" too, so asserting on it only proves the call ran -
 * the sentinel one byte further along is what catches the bug.
 *
 * Run with: ctest -R cTelnetBufferTest -V
 */

#include <QDataStream>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <QScopeGuard>

#include <chrono>
#include <cstring>
#include <memory>

#if defined(Q_OS_LINUX)
#include <sys/resource.h>
#endif

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "MudletInstanceCoordinator.h"
#include "TConsoleModel.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// The chunk buffer the replay path reads and the count of bytes in it.
// cTelnet::loadReplayChunk() fills both before its timer calls
// slot_processReplayChunk(); they are file-scope globals in ctelnet.cpp rather
// than members, so a test can stage a chunk in them without a replay file.
extern char loadBuffer[];
extern int loadedBytes;

class cTelnetBufferTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    // The first GA a test feeds switches the profile to GA-driven posting, which later tests must not inherit
    bool mSavedGaDriver = false;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("BufferTest-Host");
    QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
    const QString mLocalhost = qsl("localhost");

    // The byte processSocketData() is entitled to overwrite with its NUL, and
    // the one immediately after it that it must leave alone.
    static constexpr char scmTerminatorSlot = '\x7b';
    static constexpr char scmPastTheEnd = '\x7c';
    // Ordinary text as far as the replay state machine is concerned, so a run
    // that overran its chunk would append it rather than stop at it.
    static constexpr char scmReplayCanary = '\x7d';

    // True if any line in the main console buffer contains the given substring
    bool bufferContains(const QString& text) const
    {
        TMainConsole* console = mpHost->mainConsoleView();
        for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
            if (console->buffer.line(i).contains(text)) {
                return true;
            }
        }
        return false;
    }

#if defined(Q_OS_LINUX)
    // Bytes between the top of the main thread's stack mapping and this frame,
    // which is the distance the kernel holds against RLIMIT_STACK when the
    // stack grows. The frame address rather than a local's: under
    // AddressSanitizer a local can live on the fake stack, off in the heap.
    static qint64 mainThreadStackInUse()
    {
        QFile maps(qsl("/proc/self/maps"));
        if (!maps.open(QIODevice::ReadOnly)) {
            return -1;
        }
        const auto here = reinterpret_cast<quintptr>(__builtin_frame_address(0));
        for (const QByteArray& line : maps.readAll().split('\n')) {
            if (!line.endsWith("[stack]")) {
                continue;
            }
            const QByteArray range = line.left(line.indexOf(' '));
            const quintptr top = range.mid(range.indexOf('-') + 1).toULongLong(nullptr, 16);
            return static_cast<qint64>(top - here);
        }
        return -1;
    }
#endif

    // The lines of the main console that carry the given text, so that a
    // string which ought to have arrived whole shows up as one entry and a
    // string that got split shows up as several.
    QStringList linesContaining(const QString& text) const
    {
        QStringList lines;
        TMainConsole* console = mpHost->mainConsoleView();
        for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
            if (console->buffer.line(i).contains(text)) {
                lines << console->buffer.line(i);
            }
        }
        return lines;
    }

    // The main console's lines from the first one carrying the given text to
    // the end, so a blank line slipped in after it shows up as an empty entry.
    QStringList linesFrom(const QString& text) const
    {
        QStringList lines;
        TMainConsole* console = mpHost->mainConsoleView();
        for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
            if (!lines.isEmpty() || console->buffer.line(i).contains(text)) {
                lines << console->buffer.line(i);
            }
        }
        return lines;
    }

    // One read, handed over as the socket hands it over
    void feedRead(QByteArray read) { mpHost->mTelnet.processSocketData(read.data(), static_cast<int>(read.size()), true); }

    int lineIndexOf(const QString& text) const { return static_cast<int>(mpHost->mainConsoleView()->buffer.lineBuffer.indexOf(text)); }

    int luaInteger(const char* name) const
    {
        lua_State* L = mpHost->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, name);
        const int value = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        return value;
    }

    bool luaBoolean(const char* name) const
    {
        lua_State* L = mpHost->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, name);
        const bool value = lua_toboolean(L, -1);
        lua_pop(L, 1);
        return value;
    }

    // Stages a chunk in loadBuffer the way loadReplayChunk() does and runs the
    // replay state machine over it. The byte just past the chunk is a canary
    // that is not a run boundary, so a run allowed to walk past loadedBytes
    // would take it into the line: nothing in the replay path writes a
    // terminator there, unlike processSocketData() which NULs in_buffer[amount]
    // itself and so cannot be probed this way.
    void feedReplayChunk(const QByteArray& chunk)
    {
        // loadBuffer is BUFFER_SIZE (100000) + 1 bytes; the chunks here are tens
        QVERIFY(chunk.size() < 1024);
        std::memcpy(loadBuffer, chunk.constData(), chunk.size());
        loadBuffer[chunk.size()] = scmReplayCanary;
        loadedBytes = static_cast<int>(chunk.size());
        mpHost->mTelnet.slot_processReplayChunk();
    }

    struct RecordedChunk
    {
        qint32 delay = 0;
        QByteArray bytes;
    };

    // Records a replay while the reads arrive off the socket as one MCCP
    // stream, each after a pause, and returns the chunks written to it.
    enum class StreamStart { Compressed, PlainOfferingMccp1, PlainOfferingMccp2, PlainNotNegotiated };

    // Recording starts after the first unrecordedReads reads, or with startAtPrompt at the
    // first prompt after them, while that read is still being parsed.
    QList<RecordedChunk>
    recordCompressedReads(const QList<QByteArray>& reads, const int pauseMs, const StreamStart start = StreamStart::Compressed, const qsizetype unrecordedReads = 0, const bool startAtPrompt = false)
    {
        cTelnet& telnet = mpHost->mTelnet;
        QTemporaryDir dir;
        const QString fileName = dir.filePath(qsl("recording.dat"));
        const auto cleanUp = qScopeGuard([&telnet] {
            if (telnet.mRecordReplay) {
                telnet.stopReplayRecording();
            }
            if (telnet.mNeedDecompression) {
                inflateEnd(&telnet.mZstream);
                telnet.mNeedDecompression = false;
                telnet.initStreamDecompressor();
            }
            telnet.mMCCP_version_1 = false;
            telnet.mMCCP_version_2 = false;
            telnet.hisOptionState.reset(static_cast<size_t>(OPT_COMPRESS));
            telnet.hisOptionState.reset(static_cast<size_t>(OPT_COMPRESS2));
        });
        if (!dir.isValid()) {
            return {};
        }
        // the end of an earlier test's stream left a decompressor set up
        inflateEnd(&telnet.mZstream);
        if (start == StreamStart::Compressed) {
            telnet.mNeedDecompression = true;
            telnet.initStreamDecompressor();
        } else {
            // as if the game had been answered DO COMPRESS or DO COMPRESS2
            telnet.mMCCP_version_1 = start == StreamStart::PlainOfferingMccp1;
            telnet.mMCCP_version_2 = start == StreamStart::PlainOfferingMccp2;
        }
        const auto process = [&telnet, pauseMs](const QByteArray& read) {
            QTest::qSleep(pauseMs);
            QByteArray backing = read;
            backing.append(scmTerminatorSlot);
            telnet.processSocketData(backing.data(), static_cast<int>(read.size()), false);
        };
        for (const QByteArray& read : reads.first(unrecordedReads)) {
            process(read);
        }
        bool started = false;
        if (startAtPrompt) {
            const QMetaObject::Connection startOnPrompt = connect(
                    &telnet,
                    &cTelnet::signal_promptReceived,
                    &telnet,
                    [&telnet, &fileName, &started] {
                        started = telnet.startReplayRecording(fileName);
                    },
                    Qt::SingleShotConnection);
            for (const QByteArray& read : reads.sliced(unrecordedReads)) {
                process(read);
            }
            disconnect(startOnPrompt);
        } else {
            started = telnet.startReplayRecording(fileName);
            for (const QByteArray& read : reads.sliced(unrecordedReads)) {
                process(read);
            }
        }
        if (!started) {
            return {};
        }
        // a disconnect while the reads were processed has already saved it
        if (telnet.mRecordReplay && !telnet.stopReplayRecording()) {
            return {};
        }
        return readRecording(fileName);
    }

    QList<RecordedChunk> readRecording(const QString& fileName)
    {
        QFile file(fileName);
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        QDataStream stream(&file);
        stream.setVersion(QDataStream::Qt_5_12);
        QList<RecordedChunk> chunks;
        while (!stream.atEnd()) {
            RecordedChunk chunk;
            qint32 amount = 0;
            stream >> chunk.delay >> amount;
            if (stream.status() != QDataStream::Ok || amount < 0) {
                return {};
            }
            chunk.bytes.resize(amount);
            if (stream.readRawData(chunk.bytes.data(), amount) != amount) {
                return {};
            }
            chunks << chunk;
        }
        return chunks;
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

        const QString path = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
        QDir(path).removeRecursively();

        mpHost = TestProfile::create(mHostname, mLocalhost, mPort);
        if (!mpHost) {
            QFAIL("No active host available for the test.");
        }

        QSignalSpy spy2(&(mpHost->mTelnet), &cTelnet::signal_connected);
        if (mpHost->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState && !spy2.wait(8s)) {
            QFAIL("Could not connect with the host.");
        }
    }

    void init()
    {
        QVERIFY(mpHost);
        QVERIFY(mpHost->mainConsoleView());
        mpHost->mainConsoleView()->buffer.clear();
        mSavedGaDriver = mpHost->mTelnet.mGA_Driver;
        // A leaked recursion level is permanent for the profile and eventually
        // turns processSocketData() into a silent no-op, which would make the
        // "nothing was written" assertions below pass for the wrong reason.
        QCOMPARE(mpHost->mTelnet.mDecompressionRecursionDepth, 0);
    }

    void cleanup()
    {
        mpHost->mTelnet.mGA_Driver = mSavedGaDriver;
        QCOMPARE(mpHost->mTelnet.mDecompressionRecursionDepth, 0);
        QVERIFY(!mpHost->mTelnet.mNeedDecompression);
    }

    // The regression test for #1065. processSocketData() is handed `payloadSize`
    // bytes inside a buffer that has two spare bytes after them. It may write
    // its NUL over the first spare byte; the second must come back untouched.
    void nulTerminatorLandsAtTheDataEnd()
    {
        constexpr int payloadSize = 8;
        QByteArray backing(payloadSize + 2, '\0');
        std::memset(backing.data(), 'A', payloadSize);
        backing[payloadSize] = scmTerminatorSlot;
        backing[payloadSize + 1] = scmPastTheEnd;

        mpHost->mTelnet.processSocketData(backing.data(), payloadSize, true);

        QCOMPARE(backing.at(payloadSize), '\0');
        QVERIFY2(backing.at(payloadSize + 1) == scmPastTheEnd,
                 "processSocketData() wrote its NUL terminator one byte past the data it was given "
                 "- the off-by-one of issue #1065 is back.");
    }

    // The same off-by-one across the sizes a read can plausibly return, so a
    // future rewrite cannot reintroduce it for only some lengths.
    void nulTerminatorLandsAtTheDataEndAtEverySize()
    {
        for (const int payloadSize : {1, 2, 4, 8, 15, 16, 31, 32, 33, 63, 64, 1024}) {
            QByteArray backing(payloadSize + 2, '\0');
            std::memset(backing.data(), 'A', payloadSize);
            backing[payloadSize] = scmTerminatorSlot;
            backing[payloadSize + 1] = scmPastTheEnd;

            mpHost->mTelnet.processSocketData(backing.data(), payloadSize, true);

            // The terminator check proves the call actually ran, so the
            // past-the-end check below cannot pass by the function bailing out.
            QVERIFY2(backing.at(payloadSize) == '\0', qPrintable(qsl("processSocketData() did not terminate a %1 byte payload at all.").arg(payloadSize)));
            QVERIFY2(backing.at(payloadSize + 1) == scmPastTheEnd, qPrintable(qsl("processSocketData() wrote past the end of a %1 byte payload.").arg(payloadSize)));
        }
    }

    // With "Force telnet GA signal interpretation off" the GA branch appended a
    // newline without clearing recvdGA, so every remaining byte of the read
    // re-entered it and got its own newline. One buffer is fed here because that
    // guarantees the GA and the text after it share a read, which is the condition
    // - a socket write could in principle be split. mFORCE_GA_OFF is set directly
    // because that is what the preference does: cTelnet copies it from the Host at
    // connect time.
    void forcedGaOffKeepsTheRestOfTheReadOnOneLine()
    {
        const bool savedForceGaOff = mpHost->mTelnet.mFORCE_GA_OFF;
        const bool savedGaDriver = mpHost->mTelnet.mGA_Driver;
        auto restoreFlags = qScopeGuard([this, savedForceGaOff, savedGaDriver]() {
            mpHost->mTelnet.mFORCE_GA_OFF = savedForceGaOff;
            mpHost->mTelnet.mGA_Driver = savedGaDriver;
        });
        mpHost->mTelnet.mFORCE_GA_OFF = true;

        const QString trailing = qsl("AFTER-THE-GA this must stay on one line");
        // A leading newline commits any partial line an earlier test left behind,
        // so the prompt below cannot be glued onto residue.
        QByteArray data("\r\nHP:100 MP:50 > ");
        data += TN_IAC;
        data += TN_GA;
        data += trailing.toUtf8();
        data += "\r\n";

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        // Pre-fix every byte after the GA became its own line, so no single line
        // could hold the whole string: this assertion is the regression guard.
        QVERIFY2(bufferContains(trailing),
                 "the text following a GA was split up - recvdGA was not cleared in the "
                 "mFORCE_GA_OFF branch, so every byte after the GA got its own newline");
    }

    // Some games end every prompt with both IAC EOR and IAC GA. The second one
    // ends no new text, so it must neither add a blank line nor count as a
    // second prompt.
    void eorThenGaEndOnePrompt()
    {
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray data("\r\nPROMPT_A> ");
        data += TN_IAC;
        data += TN_EOR;
        data += TN_IAC;
        data += TN_GA;
        data += "AFTER_A\r\n";

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        QCOMPARE(linesFrom(qsl("PROMPT_A")), (QStringList{qsl("PROMPT_A> "), qsl("AFTER_A"), QString()}));
        QCOMPARE(prompts.count(), 1);
    }

    void eorAndGaInSeparateReadsEndOnePrompt()
    {
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray first("\r\nPROMPT_B> ");
        first += TN_IAC;
        first += TN_EOR;
        QByteArray second;
        second += TN_IAC;
        second += TN_GA;
        second += "AFTER_B\r\n";

        mpHost->mTelnet.processSocketData(first.data(), first.size(), true);
        mpHost->mTelnet.processSocketData(second.data(), second.size(), true);

        QCOMPARE(linesFrom(qsl("PROMPT_B")), (QStringList{qsl("PROMPT_B> "), qsl("AFTER_B"), QString()}));
        QCOMPARE(prompts.count(), 1);
    }

    void gaAloneEndsEachPrompt()
    {
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray data("\r\nPROMPT_C> ");
        data += TN_IAC;
        data += TN_GA;
        data += "PROMPT_D> ";
        data += TN_IAC;
        data += TN_GA;
        data += "AFTER_D\r\n";

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        QCOMPARE(linesFrom(qsl("PROMPT_C")), (QStringList{qsl("PROMPT_C> "), qsl("PROMPT_D> "), qsl("AFTER_D"), QString()}));
        QCOMPARE(prompts.count(), 2);
    }

    // A game sending only GA ends a prompt with each one, even an empty one, which adds no line
    void gaRepeatedEndsAPromptEachTime()
    {
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray data("\r\nPROMPT_E> ");
        data += TN_IAC;
        data += TN_GA;
        data += TN_IAC;
        data += TN_GA;
        data += "AFTER_E\r\n";

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        QCOMPARE(linesFrom(qsl("PROMPT_E")), (QStringList{qsl("PROMPT_E> "), qsl("AFTER_E"), QString()}));
        QCOMPARE(prompts.count(), 2);
    }

    // A pair with nothing before it is an empty prompt of its own, which adds no line
    void eorThenGaAfterAPromptEndAnEmptyPrompt()
    {
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray data("\r\nPROMPT_I> ");
        for (int i = 0; i < 2; ++i) {
            data += TN_IAC;
            data += TN_EOR;
            data += TN_IAC;
            data += TN_GA;
        }
        data += "AFTER_I\r\n";

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        QCOMPARE(linesFrom(qsl("PROMPT_I")), (QStringList{qsl("PROMPT_I> "), qsl("AFTER_I"), QString()}));
        QCOMPARE(prompts.count(), 2);
    }

    void textBetweenEorAndGaEndsTwoPrompts()
    {
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray data("\r\nPROMPT_J> ");
        data += TN_IAC;
        data += TN_EOR;
        data += "PROMPT_K> ";
        data += TN_IAC;
        data += TN_GA;
        data += "AFTER_K\r\n";

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        QCOMPARE(linesFrom(qsl("PROMPT_J")), (QStringList{qsl("PROMPT_J> "), qsl("PROMPT_K> "), qsl("AFTER_K"), QString()}));
        QCOMPARE(prompts.count(), 2);
    }

    void eorThenGaEndOnePromptWithGaForcedOff()
    {
        const bool savedForceGaOff = mpHost->mTelnet.mFORCE_GA_OFF;
        auto restoreFlag = qScopeGuard([this, savedForceGaOff]() {
            mpHost->mTelnet.mFORCE_GA_OFF = savedForceGaOff;
        });
        mpHost->mTelnet.mFORCE_GA_OFF = true;
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray data("\r\nPROMPT_G> ");
        data += TN_IAC;
        data += TN_EOR;
        data += TN_IAC;
        data += TN_GA;
        data += "AFTER_G\r\nPROMPT_H> ";
        data += TN_IAC;
        data += TN_EOR;
        QByteArray next;
        next += TN_IAC;
        next += TN_GA;
        next += "AFTER_H\r\n";

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);
        mpHost->mTelnet.processSocketData(next.data(), next.size(), true);

        QCOMPARE(linesFrom(qsl("PROMPT_G")), (QStringList{qsl("PROMPT_G> "), qsl("AFTER_G"), qsl("PROMPT_H> "), qsl("AFTER_H"), QString()}));
        QCOMPARE(prompts.count(), 2);
    }

    void replayedEorThenGaEndOnePrompt()
    {
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray chunk("\r\nPROMPT_F> ");
        chunk += TN_IAC;
        chunk += TN_EOR;
        chunk += TN_IAC;
        chunk += TN_GA;
        chunk += "AFTER_F\r\n";

        feedReplayChunk(chunk);

        QCOMPARE(linesFrom(qsl("PROMPT_F")), (QStringList{qsl("PROMPT_F> "), qsl("AFTER_F"), QString()}));
        QCOMPARE(prompts.count(), 1);
    }

    // isPrompt() and prompt triggers read promptBuffer, so a replayed prompt has to be marked there as a live one is
    void replayedPromptIsMarkedAsAPrompt()
    {
        TLuaInterpreter* lua = mpHost->getLuaInterpreter();
        QVERIFY(lua->compileAndExecuteScript(qsl("replayPromptHits = 0\nreplayPromptTrigger = tempPromptTrigger(function() replayPromptHits = replayPromptHits + 1 end)")));
        auto killTrigger = qScopeGuard([lua]() {
            lua->compileAndExecuteScript(qsl("killTrigger(replayPromptTrigger)"));
        });
        QByteArray chunk("\r\nPROMPT_R> ");
        chunk += TN_IAC;
        chunk += TN_GA;
        chunk += "PROMPT_EOR> ";
        chunk += TN_IAC;
        chunk += TN_EOR;
        chunk += "AFTER_R\r\n";

        feedReplayChunk(chunk);

        TMainConsole* console = mpHost->mainConsoleView();
        const int promptLine = console->buffer.getLastLineNumber() - 3;
        QCOMPARE(linesFrom(qsl("PROMPT_R")), (QStringList{qsl("PROMPT_R> "), qsl("PROMPT_EOR> "), qsl("AFTER_R"), QString()}));
        QVERIFY2(console->buffer.promptBuffer.at(promptLine), "a GA in a replay did not mark its line as a prompt");
        QVERIFY2(console->buffer.promptBuffer.at(promptLine + 1), "an EOR in a replay did not mark its line as a prompt");
        QVERIFY(!console->buffer.promptBuffer.at(promptLine + 2));
        lua_State* L = lua->getLuaGlobalState();
        lua_getglobal(L, "replayPromptHits");
        const int hits = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        QCOMPARE(hits, 2);
    }

    void replayedPromptIsNotMarkedWithGaForcedOff()
    {
        const bool savedForceGaOff = mpHost->mTelnet.mFORCE_GA_OFF;
        const bool savedGaDriver = mpHost->mTelnet.mGA_Driver;
        auto restoreFlags = qScopeGuard([this, savedForceGaOff, savedGaDriver]() {
            mpHost->mTelnet.mFORCE_GA_OFF = savedForceGaOff;
            mpHost->mTelnet.mGA_Driver = savedGaDriver;
        });
        mpHost->mTelnet.mFORCE_GA_OFF = true;
        mpHost->mTelnet.mGA_Driver = false;
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        // A link in the prompt's text must be registered before its own prompt counts, or it skips the next prompt instead and outlives it
        bool textPostedFirst = false;
        QObject promptProbe;
        connect(&mpHost->mTelnet, &cTelnet::signal_promptReceived, &promptProbe, [this, &textPostedFirst]() {
            textPostedFirst = bufferContains(qsl("PROMPT_S"));
        });
        QByteArray chunk("\r\nPROMPT_S> ");
        chunk += TN_IAC;
        chunk += TN_GA;
        chunk += "PROMPT_T> ";
        chunk += TN_IAC;
        chunk += TN_GA;
        chunk += "AFTER_S\r\n";

        feedReplayChunk(chunk);

        TMainConsole* console = mpHost->mainConsoleView();
        const int promptLine = console->buffer.getLastLineNumber() - 3;
        QCOMPARE(linesFrom(qsl("PROMPT_S")), (QStringList{qsl("PROMPT_S> "), qsl("PROMPT_T> "), qsl("AFTER_S"), QString()}));
        QVERIFY2(!console->buffer.promptBuffer.at(promptLine), "a GA forced off still marked a replayed line as a prompt");
        QVERIFY2(!console->buffer.promptBuffer.at(promptLine + 1), "a second GA forced off still marked a replayed line as a prompt");
        QCOMPARE(prompts.count(), 2);
        QVERIFY2(textPostedFirst, "a forced-off replayed prompt counted before its text was posted");
        QVERIFY2(!mpHost->mTelnet.mGA_Driver, "a forced-off GA in a replay made the game a GA driver");
    }

    void markerRightAfterALineEndingAddsNoLine_data()
    {
        QTest::addColumn<char>("marker");
        QTest::newRow("EOR") << TN_EOR;
        QTest::newRow("GA") << TN_GA;
    }

    // A game whose prompt is turned off still ends its output with GA or EOR, which with no text
    // since the line ending ends an empty prompt
    void markerRightAfterALineEndingAddsNoLine()
    {
        QFETCH(char, marker);
        feedRead("\r\n");
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray data("TEXT_L\r\n");
        data += TN_IAC;
        data += marker;
        data += "AFTER_L\r\n";

        feedRead(data);

        QCOMPARE(linesFrom(qsl("TEXT_L")), (QStringList{qsl("TEXT_L"), qsl("AFTER_L"), QString()}));
        QCOMPARE(prompts.count(), 1);
    }

    void bareEorsInARowAddNoLines()
    {
        feedRead("\r\n");
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray data("TEXT_M\r\n");
        for (int i = 0; i < 3; ++i) {
            data += TN_IAC;
            data += TN_EOR;
        }

        feedRead(data);
        QCOMPARE(linesFrom(qsl("TEXT_M")), (QStringList{qsl("TEXT_M"), QString()}));
        feedRead("AFTER_M\r\n");

        QCOMPARE(linesFrom(qsl("TEXT_M")), (QStringList{qsl("TEXT_M"), qsl("AFTER_M"), QString()}));
        QCOMPARE(prompts.count(), 3);
    }

    void blankLineTheGameSentBeforeAnEmptyPromptStays()
    {
        feedRead("\r\n");
        QByteArray data("TEXT_N\r\n\r\n");
        data += TN_IAC;
        data += TN_EOR;
        data += "AFTER_N\r\n";

        feedRead(data);

        QCOMPARE(linesFrom(qsl("TEXT_N")), (QStringList{qsl("TEXT_N"), QString(), qsl("AFTER_N"), QString()}));
    }

    // An escape sequence is no text, so the prompt it comes in is still empty, and what it set holds after it
    void colorResetBeforeAMarkerAddsNoLine()
    {
        feedRead("\r\n");
        QByteArray data("\x1b[31mTEXT_C\r\n\x1b[0m");
        data += TN_IAC;
        data += TN_EOR;
        data += "AFTER_C\r\n";

        feedRead(data);

        QCOMPARE(linesFrom(qsl("TEXT_C")), (QStringList{qsl("TEXT_C"), qsl("AFTER_C"), QString()}));
        const TBuffer& buffer = mpHost->mainConsoleView()->buffer;
        QVERIFY(buffer.buffer.at(lineIndexOf(qsl("TEXT_C"))).front().foreground() != mpHost->mFgColor);
        QCOMPARE(buffer.buffer.at(lineIndexOf(qsl("AFTER_C"))).front().foreground(), mpHost->mFgColor);
    }

    void triggersStillRunOnAnEmptyPrompt()
    {
        TLuaInterpreter* lua = mpHost->getLuaInterpreter();
        feedRead("\r\n");
        QVERIFY(lua->compileAndExecuteScript(qsl("emptyPromptHits, emptyLineHits, emptyPromptWasPrompt, emptyLineWasPrompt = 0, 0, false, false\n"
                                                 "emptyPromptTrigger = tempPromptTrigger(function() emptyPromptHits = emptyPromptHits + 1 emptyPromptWasPrompt = isPrompt() end)\n"
                                                 "emptyLineTrigger = tempRegexTrigger([[^$]], function() emptyLineHits = emptyLineHits + 1 emptyLineWasPrompt = isPrompt() end)")));
        auto killTriggers = qScopeGuard([lua]() {
            lua->compileAndExecuteScript(qsl("killTrigger(emptyPromptTrigger) killTrigger(emptyLineTrigger)"));
        });
        QByteArray data("TEXT_P\r\n");
        data += TN_IAC;
        data += TN_EOR;
        data += "AFTER_P\r\n";

        feedRead(data);

        QCOMPARE(luaInteger("emptyPromptHits"), 1);
        QCOMPARE(luaInteger("emptyLineHits"), 1);
        QVERIFY2(luaBoolean("emptyPromptWasPrompt"), "isPrompt() was false in a prompt trigger on an empty prompt");
        QVERIFY2(luaBoolean("emptyLineWasPrompt"), "isPrompt() was false in a regex trigger on an empty prompt");
        QCOMPARE(linesFrom(qsl("TEXT_P")), (QStringList{qsl("TEXT_P"), qsl("AFTER_P"), QString()}));
    }

    void emptyPromptATriggerEchoesIntoIsKeptAsAPrompt()
    {
        TLuaInterpreter* lua = mpHost->getLuaInterpreter();
        feedRead("\r\n");
        QVERIFY(lua->compileAndExecuteScript(qsl("echoingPromptTrigger = tempPromptTrigger(function() echo(\"ECHOED_Q\") end)")));
        auto killTrigger = qScopeGuard([lua]() {
            lua->compileAndExecuteScript(qsl("killTrigger(echoingPromptTrigger)"));
        });
        QByteArray data("TEXT_Q\r\n");
        data += TN_IAC;
        data += TN_EOR;
        data += "AFTER_Q\r\n";

        feedRead(data);

        QCOMPARE(linesFrom(qsl("TEXT_Q")), (QStringList{qsl("TEXT_Q"), qsl("ECHOED_Q"), qsl("AFTER_Q"), QString()}));
        QVERIFY2(mpHost->mainConsoleView()->buffer.promptBuffer.at(lineIndexOf(qsl("ECHOED_Q"))), "the empty prompt a trigger echoed into lost its prompt mark");
    }

    void emptyPromptBelowOpenScriptTextLeavesTheCursorsWhereTheyWere_data()
    {
        QTest::addColumn<char>("marker");
        QTest::newRow("EOR") << TN_EOR;
        QTest::newRow("GA") << TN_GA;
    }

    // The row an empty prompt adds below script text left open is removed again, so the trigger pass's
    // cursors on it go back to where they were and a script can still write at them
    void emptyPromptBelowOpenScriptTextLeavesTheCursorsWhereTheyWere()
    {
        QFETCH(char, marker);
        TLuaInterpreter* lua = mpHost->getLuaInterpreter();
        feedRead("\r\n");
        feedRead("TEXT_O\r\n");
        QVERIFY(lua->compileAndExecuteScript(qsl("echo(\"OPEN_O\") cursorBeforeMarker = getLineNumber()")));
        QByteArray data;
        data += TN_IAC;
        data += marker;

        feedRead(data);

        QCOMPARE(linesFrom(qsl("TEXT_O")), (QStringList{qsl("TEXT_O"), qsl("OPEN_O")}));
        QVERIFY(lua->compileAndExecuteScript(qsl("cursorAfterMarker, lastLineAfterMarker = getLineNumber(), getLastLineNumber()")));
        QCOMPARE(luaInteger("cursorAfterMarker"), luaInteger("cursorBeforeMarker"));
        QVERIFY(luaInteger("cursorAfterMarker") <= luaInteger("lastLineAfterMarker"));
        QVERIFY(mpHost->mainConsoleModel().mEngineCursor <= luaInteger("lastLineAfterMarker"));
        QVERIFY(lua->compileAndExecuteScript(qsl("insertLink(\"LINK_O\", \"\", \"\") echo(\"\\n\")")));
        QCOMPARE(linesFrom(qsl("TEXT_O")), (QStringList{qsl("LINK_OTEXT_O"), qsl("OPEN_O"), QString()}));
    }

    // An empty prompt a trigger feeds goes again from below the trigger's line, and the cursors stay where the
    // trigger had them: on its line, or past the end once it deleted that line, which isPrompt() goes by
    void emptyPromptATriggerFeedsLeavesTheTriggersCursorsAsTheyWere()
    {
        TLuaInterpreter* lua = mpHost->getLuaInterpreter();
        feedRead("\r\n");
        QVERIFY(lua->compileAndExecuteScript(qsl("feedingLineTrigger = tempRegexTrigger([[^TEXT_K$]], function() feedTriggers('\\255') feedingLineCursor = getLineNumber() end)\n"
                                                 "gaggingPromptTrigger = tempRegexTrigger([[^PROMPT_K> $]], function() deleteLine() feedTriggers('\\255') gaggedPromptWasPrompt = isPrompt() end)")));
        auto killTriggers = qScopeGuard([lua]() {
            lua->compileAndExecuteScript(qsl("killTrigger(feedingLineTrigger) killTrigger(gaggingPromptTrigger)"));
        });
        QSignalSpy committed(&mpHost->mainConsoleModel().mNotifier, &TConsoleModelNotifier::lineCommitted);
        QByteArray data("TEXT_K\r\nPROMPT_K> ");
        data += TN_IAC;
        data += TN_GA;
        data += "AFTER_K\r\n";

        feedRead(data);

        // The three lines sent and the two empty prompts fed
        QCOMPARE(committed.count(), 5);
        QCOMPARE(luaInteger("feedingLineCursor"), lineIndexOf(qsl("TEXT_K")));
        QVERIFY2(luaBoolean("gaggedPromptWasPrompt"), "isPrompt() was false in a trigger that gagged its prompt and then fed an empty one");
        QCOMPARE(linesFrom(qsl("TEXT_K")), (QStringList{qsl("TEXT_K"), qsl("AFTER_K"), QString()}));
    }

    void promptWithTextIsKept()
    {
        feedRead("\r\n");
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray data("PROMPT_U> ");
        data += TN_IAC;
        data += TN_EOR;
        data += "AFTER_U\r\n";

        feedRead(data);

        QCOMPARE(linesFrom(qsl("PROMPT_U")), (QStringList{qsl("PROMPT_U> "), qsl("AFTER_U"), QString()}));
        QVERIFY(mpHost->mainConsoleView()->buffer.promptBuffer.at(lineIndexOf(qsl("PROMPT_U> "))));
        QCOMPARE(prompts.count(), 1);
    }

    // The space stands in for a blank line the game sent, not for an empty prompt
    void emptyPromptAddsNoLineWhenBlankLinesAreReplacedWithASpace()
    {
        const Host::BlankLineBehaviour savedBehaviour = mpHost->mBlankLineBehaviour;
        auto restoreBehaviour = qScopeGuard([this, savedBehaviour]() {
            mpHost->mBlankLineBehaviour = savedBehaviour;
        });
        mpHost->mBlankLineBehaviour = Host::BlankLineBehaviour::ReplaceWithSpace;
        feedRead("\r\n");
        QByteArray data("TEXT_V\r\n");
        data += TN_IAC;
        data += TN_EOR;
        data += "\r\nAFTER_V\r\n";

        feedRead(data);

        QCOMPARE(linesFrom(qsl("TEXT_V")), (QStringList{qsl("TEXT_V"), qsl(" "), qsl("AFTER_V"), QString()}));
    }

    void emptyPromptAddsNoLineWhenBlankLinesAreHidden()
    {
        const Host::BlankLineBehaviour savedBehaviour = mpHost->mBlankLineBehaviour;
        auto restoreBehaviour = qScopeGuard([this, savedBehaviour]() {
            mpHost->mBlankLineBehaviour = savedBehaviour;
        });
        mpHost->mBlankLineBehaviour = Host::BlankLineBehaviour::Hide;
        feedRead("\r\n");
        QByteArray data("TEXT_W\r\n");
        data += TN_IAC;
        data += TN_EOR;
        data += "\r\nAFTER_W\r\n";

        feedRead(data);

        QCOMPARE(linesFrom(qsl("TEXT_W")), (QStringList{qsl("TEXT_W"), qsl("AFTER_W"), QString()}));
    }

    void markerInAReadOfItsOwnAddsNoLine()
    {
        feedRead("\r\n");
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray marker;
        marker += TN_IAC;
        marker += TN_EOR;

        feedRead("TEXT_X\r\n");
        feedRead(marker);
        feedRead("AFTER_X\r\n");

        QCOMPARE(linesFrom(qsl("TEXT_X")), (QStringList{qsl("TEXT_X"), qsl("AFTER_X"), QString()}));
        QCOMPARE(prompts.count(), 1);
    }

    void replayedEmptyPromptAddsNoLine()
    {
        QSignalSpy prompts(&mpHost->mTelnet, &cTelnet::signal_promptReceived);
        QByteArray chunk("\r\nTEXT_RR\r\n");
        chunk += TN_IAC;
        chunk += TN_GA;
        chunk += "AFTER_RR\r\n";

        feedReplayChunk(chunk);

        QCOMPARE(linesFrom(qsl("TEXT_RR")), (QStringList{qsl("TEXT_RR"), qsl("AFTER_RR"), QString()}));
        QCOMPARE(prompts.count(), 1);
    }

    // outputLine, which follows lineCommitted, has each prompt as the game sent it; lineShown, which follows
    // the console, names no line for an empty one
    void emptyPromptIsCommittedButShowsNoLine()
    {
        feedRead("\r\n");
        TConsoleModelNotifier& notifier = mpHost->mainConsoleModel().mNotifier;
        QSignalSpy committed(&notifier, &TConsoleModelNotifier::lineCommitted);
        QSignalSpy shown(&notifier, &TConsoleModelNotifier::lineShown);
        QByteArray data("TEXT_Y\r\n");
        data += TN_IAC;
        data += TN_EOR;
        data += "AFTER_Y\r\n";

        feedRead(data);

        const int text = lineIndexOf(qsl("TEXT_Y"));
        QCOMPARE(lineIndexOf(qsl("AFTER_Y")), text + 1);
        QCOMPARE(committed.count(), 3);
        QCOMPARE(committed.at(0).at(0).toInt(), text);
        QCOMPARE(committed.at(1).at(0).toInt(), text + 1);
        QCOMPARE(committed.at(2).at(0).toInt(), text + 1);
        QCOMPARE(shown.count(), 3);
        QCOMPARE(shown.at(0), (QVariantList{text, text}));
        QCOMPARE(shown.at(1), (QVariantList{-1, -1}));
        QCOMPARE(shown.at(2), (QVariantList{text + 1, text + 1}));
    }

    void emptyPromptAddsNoLineToTheLog()
    {
        TConsoleModel& model = mpHost->mainConsoleModel();
        QVERIFY(!model.mLogToLogFile);
        const bool savedHtml = mpHost->mIsNextLogFileInHtmlFormat;
        const bool savedTimestamps = mpHost->mIsLoggingTimestamps;
        QString logFileName;
        auto stopLogging = qScopeGuard([this, &model, &logFileName, savedHtml, savedTimestamps]() {
            if (model.mLogToLogFile) {
                model.toggleLogging(false);
            }
            mpHost->mIsNextLogFileInHtmlFormat = savedHtml;
            mpHost->mIsLoggingTimestamps = savedTimestamps;
            if (!logFileName.isEmpty()) {
                QFile::remove(logFileName);
            }
        });
        mpHost->mIsNextLogFileInHtmlFormat = false;
        mpHost->mIsLoggingTimestamps = false;
        feedRead("\r\n");
        model.toggleLogging(false);
        QVERIFY(model.mLogToLogFile);
        logFileName = model.mLogFileName;
        QByteArray data("TEXT_Z\r\n");
        data += TN_IAC;
        data += TN_EOR;
        data += "AFTER_Z\r\nLAST_Z\r\n";

        feedRead(data);
        model.toggleLogging(false);

        QFile log(logFileName);
        QVERIFY(log.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString contents = QString::fromUtf8(log.readAll());
        QVERIFY2(contents.contains(qsl("TEXT_Z\nAFTER_Z\nLAST_Z\n")), qPrintable(contents));
    }

    // The production route from Lua: feedTelnet() -> loopbackTest() ->
    // processSocketData(). loopbackTest() takes a non-const QByteArray and calls
    // data(), which detaches, so the allocation shape is Qt's choice rather than
    // ours - this is a "the pipeline still works" check, not a bounds check.
    void feedTelnetPathDisplaysItsDataIntact()
    {
        QByteArray payload = QByteArrayLiteral("BUFFER_TEST_MARKER\r\n");
        payload.squeeze();

        mpHost->mTelnet.loopbackTest(payload);
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return bufferContains(qsl("BUFFER_TEST_MARKER"));
                         },
                         QDeadlineTimer(5s)),
                 "Text fed through loopbackTest() did not reach the console.");
    }

    // A closed or errored socket reports -1 and an empty read reports 0. Neither
    // may touch the caller's buffer, which for amount == 0 can legitimately have
    // no writable byte at all. -2 stands in for the qsizetype narrowing in
    // loopbackTest(), which can produce a negative that is not -1.
    void emptyAndErroredReadsLeaveTheBufferAlone()
    {
        for (const int amount : {0, -1, -2}) {
            QByteArray backing(2, '\0');
            backing[0] = scmTerminatorSlot;
            backing[1] = scmPastTheEnd;

            mpHost->mTelnet.processSocketData(backing.data(), amount, true);

            QVERIFY2(backing.at(0) == scmTerminatorSlot, qPrintable(qsl("processSocketData() wrote into the buffer for a read of %1.").arg(amount)));
            QVERIFY2(backing.at(1) == scmPastTheEnd, qPrintable(qsl("processSocketData() wrote past the buffer for a read of %1.").arg(amount)));
        }
    }

    // Every exit from processSocketData() has to hand back the recursion level it
    // took, including the one that refuses the read outright. That refusal is the
    // only exit no other test here reaches, and a level leaked there would be
    // permanent for the profile: once enough have piled up the connection stops
    // accepting data altogether. Seeding the counter reaches the refusal, which
    // otherwise takes processing nested inside the deepest level of a drain.
    //
    // Whether the refusal happened is read off the caller's buffer rather than
    // the warning text: the refusal returns before the NUL terminator is written,
    // so an untouched sentinel means the read was dropped. That also pins the
    // threshold exactly, and unlike the posted message it does not depend on the
    // interface language.
    void recursionDepthIsHandedBackOnEveryExit()
    {
        constexpr int payloadSize = 12;
        const int seededDepthLimit = cTelnet::scmMaxDecompressionRecursion + 3;
        // A failed QVERIFY2 below aborts the slot mid-sweep, so put the counter
        // back from here rather than at the end - otherwise the seeded value
        // survives into cleanup() and the next slot's init(), and one real
        // failure reports as three with two of them pointing at the wrong place.
        const auto depthRestoreGuard = qScopeGuard([this] {
            mpHost->mTelnet.mDecompressionRecursionDepth = 0;
        });

        for (int seededDepth = 0; seededDepth <= seededDepthLimit; ++seededDepth) {
            // This read takes the level to seededDepth + 1, which is the value
            // the cap is tested against.
            const bool expectRefusal = (seededDepth + 1) > cTelnet::scmMaxDecompressionRecursion;

            // A full payload takes the ordinary fall-through exit, 0 and -1 the
            // nothing-to-read one; past the cap all three take the refusal.
            for (const int amount : {payloadSize, 0, -1}) {
                QByteArray backing(payloadSize + 1, 'A');
                backing[payloadSize] = scmTerminatorSlot;
                mpHost->mTelnet.mDecompressionRecursionDepth = seededDepth;

                mpHost->mTelnet.processSocketData(backing.data(), amount, true);

                QVERIFY2(mpHost->mTelnet.mDecompressionRecursionDepth == seededDepth,
                         qPrintable(qsl("processSocketData() came back from a %1 byte read at depth %2 with the depth at %3 - a recursion level was leaked.")
                                            .arg(amount)
                                            .arg(seededDepth)
                                            .arg(mpHost->mTelnet.mDecompressionRecursionDepth)));

                if (amount != payloadSize) {
                    continue; // a non-positive read never terminates the buffer either way
                }
                const bool wasRefused = backing.at(payloadSize) == scmTerminatorSlot;
                QVERIFY2(wasRefused == expectRefusal,
                         qPrintable(qsl("at depth %1 of %2 the read was %3 - the over-limit cap moved.")
                                            .arg(seededDepth + 1)
                                            .arg(cTelnet::scmMaxDecompressionRecursion)
                                            .arg(wasRefused ? qsl("dropped") : qsl("processed"))));
            }
        }
    }

    // The refusal at the cap with a compressed stream running: zlib cannot pick
    // a stream up past what was dropped, so the stream has to be refused, and
    // the game offering MCCP again has to bring compression back
    void aReadRefusedAtTheCapEndsTheCompressedStream()
    {
        cTelnet& telnet = mpHost->mTelnet;
        const auto depthRestoreGuard = qScopeGuard([&telnet] {
            telnet.mDecompressionRecursionDepth = 0;
        });
        QByteArray offer("\xFF\xFB\x56\xFF\xFA\x56\xFF\xF0", 8);
        telnet.loopbackTest(offer);
        QVERIFY(telnet.mNeedDecompression);

        QByteArray refused = qCompress(QByteArray("\r\nMCCPREFUSEDATTHECAP\r\n"), 9).mid(4);
        const int refusedSize = static_cast<int>(refused.size());
        refused.append(scmTerminatorSlot);
        telnet.mDecompressionRecursionDepth = cTelnet::scmMaxDecompressionRecursion;
        telnet.processSocketData(refused.data(), refusedSize, true);
        telnet.mDecompressionRecursionDepth = 0;

        QVERIFY2(!telnet.mNeedDecompression, "the compressed stream went on past a read of it that was dropped");
        QVERIFY(!telnet.mMCCP_version_2);
        QVERIFY(!telnet.hisOptionState.test(OPT_COMPRESS2));

        QByteArray offeredAgain = offer + qCompress(QByteArray("\r\nMCCPOFFEREDAGAIN\r\n"), 9).mid(4);
        telnet.loopbackTest(offeredAgain);
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return bufferContains(qsl("MCCPOFFEREDAGAIN"));
                         },
                         QDeadlineTimer(5s)),
                 "offering MCCP again did not bring compression back");
        QVERIFY(!bufferContains(qsl("MCCPREFUSEDATTHECAP")));
    }

    // Windows builds give the main thread 1 MB of stack, and a compressed read
    // that inflates past one output buffer drains the rest by re-entering
    // processSocketData(), so an eight-level drain must not cost a 100 KB frame
    // per level. Linux enforces RLIMIT_STACK as the main thread grows and
    // exposes the mapping in /proc, so here the drain gets 700 KB of growth and
    // a per-level frame overflows it. Elsewhere the drain runs against the real
    // limit, which eight levels fit in, so Linux is the arm that bites.
    void deepDecompressionDrainDoesNotGrowTheStack()
    {
#if defined(Q_OS_LINUX)
        rlimit original{};
        QCOMPARE(getrlimit(RLIMIT_STACK, &original), 0);
        const auto restoreLimit = qScopeGuard([original] {
            setrlimit(RLIMIT_STACK, &original);
        });
        const qint64 inUse = mainThreadStackInUse();
        QVERIFY2(inUse > 0, "could not read the main thread's stack mapping");
        rlimit ceiling = original;
        ceiling.rlim_cur = static_cast<rlim_t>(inUse) + 700 * 1024;
        if (original.rlim_max != RLIM_INFINITY && ceiling.rlim_cur > original.rlim_max) {
            QSKIP("the hard stack limit is below the ceiling this test needs");
        }
        QCOMPARE(setrlimit(RLIMIT_STACK, &ceiling), 0);
#endif
        // A drain that stops short leaves decompression switched on, and the
        // tests that follow would then be inflated as zlib data
        const auto resetDecompression = qScopeGuard([this] {
            if (mpHost->mTelnet.mNeedDecompression) {
                inflateEnd(&mpHost->mTelnet.mZstream);
                mpHost->mTelnet.mNeedDecompression = false;
                mpHost->mTelnet.initStreamDecompressor();
            }
        });
        // Eight output buffers' worth, stopping just short of filling the last
        // so the stream ends inside the eighth level and leaves decompression
        // switched off for the tests that follow.
        constexpr qsizetype outputBufferSize = 100000; // BUFFER_SIZE in ctelnet.cpp
        const QByteArray line = QByteArray("mccp drain ").append(87, 'x').append("\r\n");
        QByteArray text;
        text.reserve(8 * outputBufferSize);
        while (text.size() + line.size() <= 8 * outputBufferSize - 10) {
            text.append(line);
        }
        // qCompress() prefixes the zlib stream with the source length
        const QByteArray compressed = qCompress(text, 9).mid(4);
        // One socket read's worth, as readPendingSocketData() hands over
        QVERIFY(compressed.size() < outputBufferSize);
        QByteArray backing = compressed;
        backing.append(scmTerminatorSlot);

        mpHost->mTelnet.mNeedDecompression = true;
        mpHost->mTelnet.initStreamDecompressor();
        mpHost->mTelnet.processSocketData(backing.data(), static_cast<int>(compressed.size()), true);

        QVERIFY2(!mpHost->mTelnet.mNeedDecompression, "the compressed stream's end was not reached, so the drain stopped short");
        QVERIFY(bufferContains(qsl("mccp drain")));
    }

    // Plain text goes into the line a run at a time, and each run stops at the
    // bytes the parser handles on its own. The bytes checked here are the ones
    // that end a run: a bell (which rings once each and stays in the text), an
    // IAC (which starts a telnet command that is not text) and the carriage
    // return and NUL that are dropped. Lines commit on the newline, and a byte
    // that a run failed to stop at is either displayed or splits the line.
    void bellsInsideTextRingOnceEachAndStayInTheLine()
    {
        QSignalSpy bells(&mpHost->mTelnet, &cTelnet::signal_bell);
        QByteArray data = QByteArrayLiteral("\r\nRUN_A\aRUN_B\aRUN_C\r\n");

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        QCOMPARE(bells.count(), 2);
        QCOMPARE(linesContaining(qsl("RUN_")), QStringList{qsl("RUN_A\aRUN_B\aRUN_C")});
    }

    // A BEL also ends an ANSI string sequence (OSC, DCS, SOS, PM or APC), an
    // OSC 8 link's above all, and then it is that sequence's terminator rather
    // than a bell. The rows follow TBuffer's rules for where a sequence opens and
    // ends, and the lines shown are how TBuffer took each row. Every row is a
    // line of its own, and the newline ending it also ends a sequence it left
    // open, so none carries over into the next row.
    void bellsAroundStringSequences_data()
    {
        QTest::addColumn<QByteArray>("text");
        QTest::addColumn<int>("bells");
        QTest::addColumn<QStringList>("lines");

        const QByteArray esc = QByteArrayLiteral("\x1b");
        const QByteArray bel = QByteArrayLiteral("\a");
        const QByteArray st = esc + '\\';
        const QByteArray iacNop = QByteArray() + TN_IAC + TN_NOP;

        QTest::newRow("OSC 8 link ended by BEL") << "SEQ_A " + esc + "]8;;http://example.com" + bel + "SEQ_LINK" + esc + "]8;;" + bel + " SEQ_B" << 0 << QStringList{qsl("SEQ_A SEQ_LINK SEQ_B")};
        const QList<std::pair<const char*, char>> introducers{{"OSC", ']'}, {"DCS", 'P'}, {"SOS", 'X'}, {"PM", '^'}, {"APC", '_'}};
        for (const auto& [name, introducer] : introducers) {
            QTest::addRow("%s ended by BEL", name) << "SEQ_A" + esc + introducer + "0;payload" + bel + "SEQ_B" << 0 << QStringList{qsl("SEQ_ASEQ_B")};
            QTest::addRow("%s ended by ST, then a bell", name) << "SEQ_A" + esc + introducer + "0;payload" + st + "SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_ASEQ_B\aSEQ_C")};
        }
        QTest::newRow("OSC past the buffering cap ended by BEL") << "SEQ_A" + esc + "]0;" + QByteArray(5000, 'x') + bel + "SEQ_B" << 0 << QStringList{qsl("SEQ_ASEQ_B")};
        QTest::newRow("OSC after a doubled ESC ended by BEL") << "SEQ_A" + esc + esc + "]0;payload" + bel + "SEQ_B" << 0 << QStringList{qsl("SEQ_ASEQ_B")};
        QTest::newRow("bell right after a sequence ended by BEL") << "SEQ_A" + esc + "]0;payload" + bel + bel + "SEQ_B" << 1 << QStringList{qsl("SEQ_A\aSEQ_B")};
        QTest::newRow("introducer inside a sequence, BEL, then a bell") << "SEQ_A" + esc + "]0;pay" + esc + "]load" + bel + "SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_ASEQ_B\aSEQ_C")};
        QTest::newRow("ESC and BEL inside a sequence, then a bell") << "SEQ_A" + esc + "]0;payload" + esc + bel + "SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_ASEQ_B\aSEQ_C")};
        QTest::newRow("ESC and BEL ending a sequence, then ] and a bell") << "SEQ_A" + esc + "]0;payload" + esc + bel + "]SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_A]SEQ_B\aSEQ_C")};
        QTest::newRow("backslash inside a sequence, BEL, then a bell") << "SEQ_A" + esc + "]0;pay\\load" + bel + "SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_ASEQ_B\aSEQ_C")};
        QTest::newRow("ESC, a byte and a backslash inside a sequence, BEL, then a bell")
                << "SEQ_A" + esc + "]0;pay" + esc + "x\\load" + bel + "SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_ASEQ_B\aSEQ_C")};
        QTest::newRow("doubled ESC ahead of an ST, then a bell") << "SEQ_A" + esc + "]0;pay" + esc + esc + "\\SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_ASEQ_B\aSEQ_C")};
        QTest::newRow("CSI, then a bell") << "SEQ_A" + esc + "[1mSEQ_B" + bel + esc + "[0mSEQ_C" << 1 << QStringList{qsl("SEQ_ASEQ_B\aSEQ_C")};
        QTest::newRow("character set designation, then a bell") << "SEQ_A" + esc + "(B" + bel + "SEQ_B" << 1 << QStringList{qsl("SEQ_A\aSEQ_B")};
        QTest::newRow("character set designation naming ], then a bell") << "SEQ_A" + esc + "(]SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_ASEQ_B\aSEQ_C")};
        QTest::newRow("stray ESC, then a bell") << "SEQ_A" + esc + bel + "SEQ_B" << 1 << QStringList{qsl("SEQ_A\aSEQ_B")};
        QTest::newRow("bell between ESC and ], then a bell") << "SEQ_A" + esc + bel + "]0;payload" + bel + "SEQ_B" << 2 << QStringList{qsl("SEQ_A\a]0;payload\aSEQ_B")};
        QTest::newRow("carriage return between ESC and ]") << "SEQ_A" + esc + "\r]0;payload" + bel + "SEQ_B" << 0 << QStringList{qsl("SEQ_ASEQ_B")};
        QTest::newRow("NUL between ESC and ]") << "SEQ_A" + esc + '\0' + "]0;payload" + bel + "SEQ_B" << 0 << QStringList{qsl("SEQ_ASEQ_B")};
        QTest::newRow("telnet command between ESC and ]") << "SEQ_A" + esc + iacNop + "]0;payload" + bel + "SEQ_B" << 0 << QStringList{qsl("SEQ_ASEQ_B")};
        QTest::newRow("carriage return between ESC and \\, then a bell") << "SEQ_A" + esc + "]0;payload" + esc + "\r\\SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_ASEQ_B\aSEQ_C")};
        QTest::newRow("NUL between ESC and \\, then a bell") << "SEQ_A" + esc + "]0;payload" + esc + '\0' + "\\SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_ASEQ_B\aSEQ_C")};
        QTest::newRow("unterminated sequence ended by its line, then a bell")
                << "SEQ_A" + esc + "]8;;http://example.com\r\nSEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_A"), qsl("SEQ_B\aSEQ_C")};
        QTest::newRow("unterminated sequence ended by EOT, then a bell") << "SEQ_A" + esc + "]0;payload\x04SEQ_B" + bel + "SEQ_C" << 1 << QStringList{qsl("SEQ_A"), qsl("SEQ_B\aSEQ_C")};
    }

    void bellsAroundStringSequences()
    {
        QFETCH(QByteArray, text);
        QFETCH(int, bells);
        QFETCH(QStringList, lines);
        QSignalSpy bellSpy(&mpHost->mTelnet, &cTelnet::signal_bell);
        QByteArray data = "\r\n" + text + "\r\n";

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        QCOMPARE(bellSpy.count(), bells);
        QCOMPARE(linesFrom(qsl("SEQ_")), lines + QStringList{QString()});
    }

    // A prompt's GA or EOR ends its line, and with it a sequence left open in
    // that line, whether it marks a prompt or, forced off, ends the line with a
    // newline. So does the 0xff of an escaped IAC, which TBuffer takes for the
    // end of a prompt as well.
    void stringSequenceEndsWithItsPromptLine_data()
    {
        QTest::addColumn<QByteArray>("ending");
        QTest::addColumn<bool>("gaForcedOff");

        QTest::newRow("GA") << QByteArray() + TN_IAC + TN_GA << false;
        QTest::newRow("EOR") << QByteArray() + TN_IAC + TN_EOR << false;
        QTest::newRow("GA forced off") << QByteArray() + TN_IAC + TN_GA << true;
        QTest::newRow("EOR forced off") << QByteArray() + TN_IAC + TN_EOR << true;
        QTest::newRow("escaped IAC") << QByteArray() + TN_IAC + TN_IAC << false;
    }

    void stringSequenceEndsWithItsPromptLine()
    {
        QFETCH(QByteArray, ending);
        QFETCH(bool, gaForcedOff);
        const bool savedForceGaOff = mpHost->mTelnet.mFORCE_GA_OFF;
        auto restoreFlag = qScopeGuard([this, savedForceGaOff]() {
            mpHost->mTelnet.mFORCE_GA_OFF = savedForceGaOff;
        });
        mpHost->mTelnet.mFORCE_GA_OFF = gaForcedOff;
        QSignalSpy bells(&mpHost->mTelnet, &cTelnet::signal_bell);
        QByteArray data = QByteArrayLiteral("\r\nSEQ_P\x1b]8;;http://example.com") + ending + "SEQ_Q\aSEQ_R\r\n";

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        QCOMPARE(bells.count(), 1);
        QCOMPARE(linesFrom(qsl("SEQ_")), (QStringList{qsl("SEQ_P"), qsl("SEQ_Q\aSEQ_R"), QString()}));
    }

    // The same endings in a replay chunk, with the BEL left for the game's next
    // read, as a replay rings no bell of its own
    void replayedStringSequenceEndsWithItsPromptLine_data() { stringSequenceEndsWithItsPromptLine_data(); }

    void replayedStringSequenceEndsWithItsPromptLine()
    {
        QFETCH(QByteArray, ending);
        QFETCH(bool, gaForcedOff);
        cTelnet& telnet = mpHost->mTelnet;
        const bool savedForceGaOff = telnet.mFORCE_GA_OFF;
        auto restoreFlag = qScopeGuard([&telnet, savedForceGaOff]() {
            telnet.mFORCE_GA_OFF = savedForceGaOff;
        });
        telnet.mFORCE_GA_OFF = gaForcedOff;
        telnet.mGA_Driver = true;
        QSignalSpy bells(&telnet, &cTelnet::signal_bell);
        QByteArray bell = QByteArrayLiteral("\aSEQ_R\r\n");

        feedReplayChunk(QByteArrayLiteral("\r\nSEQ_P\x1b]8;;http://example.com") + ending + "SEQ_Q");
        telnet.processSocketData(bell.data(), bell.size(), true);

        QCOMPARE(bells.count(), 1);
        QCOMPARE(linesFrom(qsl("SEQ_")), (QStringList{qsl("SEQ_P"), qsl("SEQ_Q\aSEQ_R"), QString()}));
    }

    // A sequence split between reads at any byte, the one between the ESC and
    // the byte after it included, ends where it would in one read. The line has
    // a sequence ended by BEL, one ended by ST and a bell after them, which only
    // rings if the ST, split or not, was taken for the end of its sequence.
    void stringSequenceSplitBetweenReadsEndsAsInOneRead()
    {
        QSignalSpy bells(&mpHost->mTelnet, &cTelnet::signal_bell);
        const QByteArray line = QByteArrayLiteral("\r\nSPLIT_A\x1b]8;;http://example.com\aSPLIT_LINK\x1b]8;;\x1b\\SPLIT_B\aSPLIT_C\r\n");
        int lineCount = 0;

        for (qsizetype at = 1; at < line.size(); ++at) {
            QByteArray first = line.first(at);
            QByteArray second = line.sliced(at);
            mpHost->mTelnet.processSocketData(first.data(), first.size(), true);
            mpHost->mTelnet.processSocketData(second.data(), second.size(), true);
            ++lineCount;
            QCOMPARE(bells.count(), lineCount);
        }
        // and every byte a read of its own
        for (const char ch : line) {
            QByteArray read(1, ch);
            mpHost->mTelnet.processSocketData(read.data(), read.size(), true);
        }
        ++lineCount;

        QCOMPARE(bells.count(), lineCount);
        QCOMPARE(linesContaining(qsl("SPLIT_")), QStringList(lineCount, qsl("SPLIT_ASPLIT_LINKSPLIT_B\aSPLIT_C")));
    }

    // A connection boundary drops a sequence left open, in TBuffer and in
    // cTelnet alike, so the next connection's first BEL rings even with no line
    // end ahead of it. With mGA_Driver set the text is posted as it arrives, so
    // TBuffer has the sequence open too.
    void stringSequenceLeftOpenByTheLastConnectionDoesNotSwallowABell()
    {
        cTelnet& telnet = mpHost->mTelnet;
        telnet.mGA_Driver = true;
        QSignalSpy bells(&telnet, &cTelnet::signal_bell);
        QByteArray before = QByteArrayLiteral("\r\nSEQ_OLD\x1b]8;;http://example.com");
        QByteArray after = QByteArrayLiteral("SEQ_NEW\aSEQ_NEXT\r\n");

        telnet.processSocketData(before.data(), before.size(), true);
        telnet.reset();
        telnet.processSocketData(after.data(), after.size(), true);

        QCOMPARE(bells.count(), 1);
        QCOMPARE(linesContaining(qsl("SEQ_NEW")), QStringList{qsl("SEQ_OLDSEQ_NEW\aSEQ_NEXT")});
    }

    // A replay's text goes through the same TBuffer state as the game's, so a
    // replay chunk can end a sequence the game left open, and open one that the
    // game's next BEL ends.
    void stringSequenceIsTrackedThroughAReplayChunk()
    {
        cTelnet& telnet = mpHost->mTelnet;
        telnet.mGA_Driver = true;
        QSignalSpy bells(&telnet, &cTelnet::signal_bell);
        QByteArray opened = QByteArrayLiteral("\r\nRPL_A\x1b]8;;http://example.com");
        QByteArray bell = QByteArrayLiteral("RPL_C\aRPL_D\r\n");
        QByteArray terminator = QByteArrayLiteral("\aRPL_F\r\n");

        telnet.processSocketData(opened.data(), opened.size(), true);
        feedReplayChunk(QByteArrayLiteral("\aRPL_B\r\n"));
        telnet.processSocketData(bell.data(), bell.size(), true);
        QCOMPARE(bells.count(), 1);

        feedReplayChunk(QByteArrayLiteral("RPL_E\x1b]8;;http://example.com"));
        telnet.processSocketData(terminator.data(), terminator.size(), true);

        QCOMPARE(bells.count(), 1);
        QCOMPARE(linesFrom(qsl("RPL_A")), (QStringList{qsl("RPL_ARPL_B"), qsl("RPL_C\aRPL_D"), qsl("RPL_ERPL_F"), QString()}));
    }

    // A replayed BEL ends a sequence the game left open on its own, with no
    // line end after it in the chunk, so the game's next BEL rings.
    void stringSequenceEndedByAReplayedBelDoesNotSwallowABell()
    {
        cTelnet& telnet = mpHost->mTelnet;
        telnet.mGA_Driver = true;
        QSignalSpy bells(&telnet, &cTelnet::signal_bell);
        QByteArray opened = QByteArrayLiteral("\r\nRPL_G\x1b]8;;http://example.com");
        QByteArray bell = QByteArrayLiteral("RPL_I\aRPL_J\r\n");

        telnet.processSocketData(opened.data(), opened.size(), true);
        feedReplayChunk(QByteArrayLiteral("\aRPL_H"));
        telnet.processSocketData(bell.data(), bell.size(), true);

        QCOMPARE(bells.count(), 1);
        QCOMPARE(linesFrom(qsl("RPL_G")), (QStringList{qsl("RPL_GRPL_HRPL_I\aRPL_J"), QString()}));
    }

    // A replay shows what was received before, so a bell in it does not alert
    // the player again
    void replayedBellDoesNotRing()
    {
        QSignalSpy bells(&mpHost->mTelnet, &cTelnet::signal_bell);

        feedReplayChunk(QByteArrayLiteral("\r\nRPL_X\aRPL_Y\r\n"));

        QCOMPARE(bells.count(), 0);
        QCOMPARE(linesContaining(qsl("RPL_X")), QStringList{qsl("RPL_X\aRPL_Y")});
    }

    void telnetCommandInsideTextIsTakenOutOfIt()
    {
        QByteArray data = QByteArrayLiteral("\r\nRUN_D");
        data += TN_IAC;
        data += TN_NOP;
        data += "RUN_E\r\n";

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        QCOMPARE(linesContaining(qsl("RUN_")), QStringList{qsl("RUN_DRUN_E")});
    }

    void carriageReturnAndNulInsideTextAreDropped()
    {
        QByteArray data = QByteArrayLiteral("\r\nRUN_F\r\0RUN_G\0\rRUN_H\r\n");

        mpHost->mTelnet.processSocketData(data.data(), data.size(), true);

        QCOMPARE(linesContaining(qsl("RUN_")), QStringList{qsl("RUN_FRUN_GRUN_H")});
    }

    // A run that reaches the end of one read stops there and the next read
    // carries on the same line. This pins the carry-over, not the read bound
    // itself: processSocketData() writes its own NUL at in_buffer[amount], and
    // a NUL ends a run, so a run let past the end of the read would stop on
    // that terminator and append nothing either way. The replay case below,
    // where nothing writes a terminator, is the one that can plant a canary.
    void textRunEndingAtTheEndOfAReadContinuesInTheNext()
    {
        QByteArray first = QByteArrayLiteral("\r\nRUN_I");
        QByteArray second = QByteArrayLiteral("RUN_J\r\n");

        mpHost->mTelnet.processSocketData(first.data(), first.size(), true);
        mpHost->mTelnet.processSocketData(second.data(), second.size(), true);

        QCOMPARE(linesContaining(qsl("RUN_")), QStringList{qsl("RUN_IRUN_J")});
    }

    // slot_processReplayChunk() runs a second copy of the same state machine
    // over the chunk loadReplayChunk() leaves in loadBuffer, and it takes its
    // text in runs too. The bytes checked here are the ones that end a run: an
    // IAC starting a telnet command, a bell (which this path shows without
    // ringing, unlike the socket one), and the carriage return and NUL that are
    // dropped.
    void replayChunkTextArrivesARunAtATime()
    {
        QByteArray chunk = QByteArrayLiteral("\r\nREPLAY_A");
        chunk += TN_IAC;
        chunk += TN_NOP;
        chunk += QByteArrayLiteral("REPLAY_B\aREPLAY_C\r\0REPLAY_D\r\n");
        const QString expected = qsl("REPLAY_AREPLAY_B\aREPLAY_CREPLAY_D");

        feedReplayChunk(chunk);

        QCOMPARE(linesContaining(qsl("REPLAY_")), QStringList{expected});

        // the same bytes one chunk per byte, which is the byte-at-a-time walk
        // the loop did before: every run is then one byte long, so this is what
        // taking them a run at a time has to agree with
        for (const char ch : chunk) {
            feedReplayChunk(QByteArray(1, ch));
        }

        QCOMPARE(linesContaining(qsl("REPLAY_")), (QStringList{expected, expected}));
    }

    // A run that reaches the end of one chunk stops there and the next chunk
    // carries on the same line. The canary feedReplayChunk() plants right past
    // the chunk is ordinary text, so a run that read one byte too far would
    // show it up in the middle of the line.
    void replayRunEndingAtTheEndOfAChunkContinuesInTheNext()
    {
        feedReplayChunk(QByteArrayLiteral("\r\nREPLAY_E"));
        feedReplayChunk(QByteArrayLiteral("REPLAY_F\r\n"));

        QCOMPARE(linesContaining(qsl("REPLAY_E")), QStringList{qsl("REPLAY_EREPLAY_F")});
    }

    // A read can carry nothing but the start of a compressed block, which
    // inflates to no bytes at all. The wait before it still belongs in the
    // replay, ahead of the text that arrives next.
    void compressedReadThatInflatesToNothingIsNotRecorded()
    {
        constexpr int pauseMs = 200;
        const QByteArray text = QByteArrayLiteral("mccp recorded line\r\n");
        // qCompress() prefixes the zlib stream with the source length
        const QByteArray compressed = qCompress(text, 9).mid(4);

        const QList<RecordedChunk> chunks = recordCompressedReads({compressed.left(2), compressed.mid(2)}, pauseMs);

        for (const RecordedChunk& chunk : chunks) {
            QVERIFY2(!chunk.bytes.isEmpty(), "an empty chunk was recorded, which older Mudlets refuse to load");
        }
        QCOMPARE(chunks.size(), 1);
        QCOMPARE(chunks.first().bytes, text);
        QVERIFY2(chunks.first().delay > pauseMs * 3 / 2, qPrintable(qsl("the text waited %1 ms, so the pause before the empty read was lost").arg(chunks.first().delay)));
    }

    // One compressed read that inflates to more than an output buffer is
    // recorded a buffer at a time, and only the first of those waited for it.
    void compressedReadDrainedInPartsWaitsOnlyOnce()
    {
        constexpr int pauseMs = 200;
        constexpr qsizetype outputBufferSize = 100000; // BUFFER_SIZE in ctelnet.cpp
        const QByteArray line = QByteArray("mccp burst ").append(87, 'x').append("\r\n");
        QByteArray text;
        while (text.size() < outputBufferSize * 5 / 2) {
            text.append(line);
        }
        const QByteArray compressed = qCompress(text, 9).mid(4);

        const QList<RecordedChunk> chunks = recordCompressedReads({compressed}, pauseMs);

        QVERIFY2(chunks.size() >= 3, qPrintable(qsl("%1 chunks were recorded").arg(chunks.size())));
        QByteArray recorded;
        for (const RecordedChunk& chunk : chunks) {
            recorded.append(chunk.bytes);
        }
        QVERIFY(recorded == text);
        QVERIFY(chunks.first().delay >= pauseMs / 2);
        for (qsizetype i = 1; i < chunks.size(); ++i) {
            QVERIFY2(chunks.at(i).delay < pauseMs / 2, qPrintable(qsl("chunk %1 waited %2 ms, but it came from the same read as the first").arg(i).arg(chunks.at(i).delay)));
        }
    }

    // The end of a compressed stream can inflate to nothing and still bring
    // plain text in the same read, which waited as long as that read did.
    void textAfterTheEndOfACompressedStreamKeepsItsWait()
    {
        constexpr int pauseMs = 200;
        const QByteArray text = QByteArrayLiteral("mccp line before the end\r\n");
        const QByteArray after = QByteArrayLiteral("plain line after the end\r\n");
        const QByteArray compressed = qCompress(text, 9).mid(4);
        // the last four bytes are the checksum, which inflates to nothing
        const QList<RecordedChunk> chunks = recordCompressedReads({compressed.chopped(4), compressed.right(4) + after}, pauseMs);

        QCOMPARE(chunks.size(), 2);
        QCOMPARE(chunks.first().bytes, text);
        QCOMPARE(chunks.last().bytes, after);
        QVERIFY2(chunks.last().delay >= pauseMs / 2, qPrintable(qsl("the plain text waited %1 ms, so the pause before its read was lost").arg(chunks.last().delay)));
    }

    // Replays play back without a decompressor, so the read that turns MCCP on
    // has to be recorded as the plain text either side of the compressed part
    // and what that part inflates to, not the bytes the game sent - see #4922.
    void readThatStartsCompressionIsRecordedInflated_data()
    {
        QTest::addColumn<int>("version");
        QTest::addColumn<QByteArray>("startSequence");
        QTest::newRow("MCCP v1") << 1 << QByteArrayLiteral("\xFF\xFA\x55\xFB\xF0");
        QTest::newRow("MCCP v2") << 2 << QByteArrayLiteral("\xFF\xFA\x56\xFF\xF0");
    }

    void readThatStartsCompressionIsRecordedInflated()
    {
        QFETCH(int, version);
        QFETCH(QByteArray, startSequence);
        constexpr int pauseMs = 200;
        const QByteArray before = QByteArrayLiteral("plain line before mccp\r\n");
        const QByteArray text = QByteArrayLiteral("mccp line after the start\r\n");
        const QByteArray after = QByteArrayLiteral("plain line after the end\r\n");
        const QByteArray compressed = qCompress(text, 9).mid(4);

        const QList<RecordedChunk> chunks =
                recordCompressedReads({before + startSequence + compressed + after}, pauseMs, version == 1 ? StreamStart::PlainOfferingMccp1 : StreamStart::PlainOfferingMccp2);

        QByteArray recorded;
        for (const RecordedChunk& chunk : chunks) {
            QVERIFY2(!chunk.bytes.isEmpty(), "an empty chunk was recorded, which older Mudlets refuse to load");
            recorded.append(chunk.bytes);
        }
        QCOMPARE(recorded, before + text + after);
        QVERIFY2(chunks.first().delay >= pauseMs / 2, qPrintable(qsl("the read waited %1 ms, so its pause was lost").arg(chunks.first().delay)));
        for (qsizetype i = 1; i < chunks.size(); ++i) {
            QVERIFY2(chunks.at(i).delay < pauseMs / 2, qPrintable(qsl("chunk %1 waited %2 ms, but it came from the same read as the first").arg(i).arg(chunks.at(i).delay)));
        }

        mpHost->mainConsoleView()->buffer.clear();
        for (const RecordedChunk& chunk : chunks) {
            feedReplayChunk(chunk.bytes);
        }
        QCOMPARE(linesContaining(qsl("mccp line after the start")).size(), 1);
        QCOMPARE(linesContaining(qsl("plain line after the end")).size(), 1);
    }

    // The rest of the read can be no more than the start of the compressed
    // stream, which inflates to nothing; its wait still belongs to the replay.
    void readEndingInsideTheCompressionStartKeepsItsWait()
    {
        constexpr int pauseMs = 200;
        const QByteArray startSequence = QByteArrayLiteral("\xFF\xFA\x56\xFF\xF0");
        const QByteArray text = QByteArrayLiteral("mccp line after a split start\r\n");
        const QByteArray compressed = qCompress(text, 9).mid(4);

        const QList<RecordedChunk> chunks = recordCompressedReads({startSequence + compressed.left(2), compressed.mid(2)}, pauseMs, StreamStart::PlainOfferingMccp2);

        QCOMPARE(chunks.size(), 1);
        QCOMPARE(chunks.first().bytes, text);
        QVERIFY2(chunks.first().delay > pauseMs * 3 / 2, qPrintable(qsl("the text waited %1 ms, so the pause before the start was lost").arg(chunks.first().delay)));
    }

    // The game's WILL can arrive in the same read as the start of its stream
    void readThatNegotiatesAndStartsCompressionIsRecordedInflated()
    {
        const QByteArray will = QByteArrayLiteral("\xFF\xFB\x56");
        const QByteArray before = QByteArrayLiteral("plain line before mccp\r\n");
        const QByteArray startSequence = QByteArrayLiteral("\xFF\xFA\x56\xFF\xF0");
        const QByteArray text = QByteArrayLiteral("mccp line after the negotiation\r\n");
        const QByteArray compressed = qCompress(text, 9).mid(4);

        const QList<RecordedChunk> chunks = recordCompressedReads({will + before + startSequence + compressed}, 0, StreamStart::PlainNotNegotiated);

        QByteArray recorded;
        for (const RecordedChunk& chunk : chunks) {
            recorded.append(chunk.bytes);
        }
        QCOMPARE(recorded, will + before + text);
    }

    // A read holding what looks like the start of a subnegotiation for MCCP,
    // but not the whole start sequence, is recorded as it arrived.
    void readThatOnlyLooksLikeCompressionStartIsRecordedWhole()
    {
        const QByteArray read = QByteArrayLiteral("plain\xFF\xFA\x56\x01\xFF\xF0line\r\n");

        const QList<RecordedChunk> chunks = recordCompressedReads({read}, 0, StreamStart::PlainOfferingMccp2);

        QCOMPARE(chunks.size(), 1);
        QCOMPARE(chunks.first().bytes, read);
    }

    // A reconnect token is recorded as its name alone, as the parser sees it: after a BOM, in any case, ended by
    // any IAC but an escaped one, and after a negotiation whose option is an IAC. A name merely like it is kept.
    void replayRecordingLeavesOutTheLoginToken()
    {
        const QByteArray gmcp = QByteArrayLiteral("\xFF\xFA\xC9");
        const QByteArray end = QByteArrayLiteral("\xFF\xF0");
        const QByteArray ga = QByteArrayLiteral("\xFF\xF9");
        const QByteArray willIac = QByteArrayLiteral("\xFF\xFB\xFF");
        const QByteArray lookalike = gmcp + "Char.Login.TokenX {\"token\": \"kept\"}" + end;
        const QByteArray vitals = gmcp + "Char.Vitals {\"hp\": 1}" + end;
        const QList<QByteArray> reads{
                "before\r\n" + gmcp + "\xEF\xBB",
                "\xBF"
                "Char.Lo",
                "gin.Token {\"account\": \"acct:char\", \"tok",
                "en\": \"SECRET\xFF\xFFONE\"}" + end + lookalike,
                gmcp + "char.login.token {\"token\": \"SECRET-TWO\"}" + gmcp + "Char.Login.Token {\"token\": \"SECRET-THREE\"}" + ga + "between\r\n",
                gmcp + "Char.Login.Token" + end + gmcp + "Char.Login" + end + willIac + gmcp + "Char.Login.Token {\"token\": \"SECRET-FOUR\"}" + end + vitals + "after\r\n",
        };

        const QList<RecordedChunk> chunks = recordCompressedReads(reads, 0, StreamStart::PlainNotNegotiated);

        QByteArray recorded;
        for (const RecordedChunk& chunk : chunks) {
            recorded.append(chunk.bytes);
        }
        QCOMPARE(recorded,
                 "before\r\n" + gmcp
                         + "\xEF\xBB\xBF"
                           "Char.Login.Token"
                         + end + lookalike + gmcp + "char.login.token" + gmcp + "Char.Login.Token" + ga + "between\r\n" + gmcp + "Char.Login.Token" + end + gmcp + "Char.Login" + end + willIac + gmcp
                         + "Char.Login.Token" + end + vitals + "after\r\n");
    }

    // A read with nothing left to record once its token is left out writes no chunk, and its wait goes to the next
    void readWithOnlyALoginTokenInItKeepsItsWait()
    {
        constexpr int pauseMs = 200;
        const QByteArray gmcp = QByteArrayLiteral("\xFF\xFA\xC9");
        const QByteArray end = QByteArrayLiteral("\xFF\xF0");
        const QList<QByteArray> reads{
                "before\r\n" + gmcp,
                "Char.Lo",
                "gin.Token {\"token\": ",
                "\"SECRET\"",
                "}" + end + "after\r\n",
        };

        const QList<RecordedChunk> chunks = recordCompressedReads(reads, pauseMs, StreamStart::PlainNotNegotiated);

        QCOMPARE(chunks.size(), 3);
        QCOMPARE(chunks.at(0).bytes, "before\r\n" + gmcp);
        QCOMPARE(chunks.at(1).bytes, QByteArrayLiteral("Char.Login.Token"));
        QCOMPARE(chunks.at(2).bytes, end + "after\r\n");
        for (qsizetype i = 1; i < chunks.size(); ++i) {
            QVERIFY2(chunks.at(i).delay > pauseMs * 3 / 2, qPrintable(qsl("chunk %1 waited %2 ms, so the pause before a read with nothing to record was lost").arg(i).arg(chunks.at(i).delay)));
        }
    }

    // Most games compress, so the token usually arrives inside an MCCP stream
    void compressedLoginTokenIsLeftOutOfTheReplay()
    {
        const QByteArray gmcp = QByteArrayLiteral("\xFF\xFA\xC9");
        const QByteArray end = QByteArrayLiteral("\xFF\xF0");
        const QByteArray text = "before\r\n" + gmcp + "Char.Login.Token {\"token\": \"SECRET\"}" + end + "after\r\n";
        const QByteArray compressed = qCompress(text, 9).mid(4);

        const QList<RecordedChunk> chunks = recordCompressedReads({compressed.left(compressed.size() / 2), compressed.mid(compressed.size() / 2)}, 0);

        QByteArray recorded;
        for (const RecordedChunk& chunk : chunks) {
            recorded.append(chunk.bytes);
        }
        QCOMPARE(recorded, "before\r\n" + gmcp + "Char.Login.Token" + end + "after\r\n");
    }

    // Recording can start partway through a token the game is still sending, so the rest of it is left out too
    void recordingStartedInsideALoginTokenLeavesOutItsRest()
    {
        const QByteArray gmcp = QByteArrayLiteral("\xFF\xFA\xC9");
        const QByteArray end = QByteArrayLiteral("\xFF\xF0");
        const QList<QByteArray> reads{
                gmcp + "Char.Login.Token {\"account\": \"acct:char\", \"to",
                "ken\": \"SECRET\"}" + end + "after\r\n",
        };

        const QList<RecordedChunk> chunks = recordCompressedReads(reads, 0, StreamStart::PlainNotNegotiated, 1);

        QCOMPARE(chunks.size(), 1);
        QCOMPARE(chunks.first().bytes, end + "after\r\n");
    }

    // Recording can start from a nested event loop while a read is parsed, and the rest of that read can open a token
    void recordingStartedMidReadLeavesOutATokenOpenedLaterInIt()
    {
        const QByteArray gmcp = QByteArrayLiteral("\xFF\xFA\xC9");
        const QByteArray end = QByteArrayLiteral("\xFF\xF0");
        const QByteArray ga = QByteArrayLiteral("\xFF\xF9");
        const QList<QByteArray> reads{
                "prompt" + ga + gmcp + "Char.Login.Token {\"account\": \"acct:char\", \"to",
                "ken\": \"SECRET\"}" + end + "after\r\n",
        };

        const QList<RecordedChunk> chunks = recordCompressedReads(reads, 0, StreamStart::PlainNotNegotiated, 0, true);

        QCOMPARE(chunks.size(), 1);
        QCOMPARE(chunks.first().bytes, end + "after\r\n");
    }

    // Connecting resets the parser, so a recording started offline inside a subnegotiation does not stay inside it
    void recordingStartedBeforeConnectingKeepsWhatTheGameSends()
    {
        cTelnet& telnet = mpHost->mTelnet;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString fileName = dir.filePath(qsl("recording.dat"));
        QByteArray unfinished = QByteArrayLiteral("\xFF\xFA\xC9") + "Char.Vitals {";
        const auto unfinishedSize = static_cast<int>(unfinished.size());
        unfinished.append(scmTerminatorSlot);
        telnet.processSocketData(unfinished.data(), unfinishedSize, false);
        QVERIFY(telnet.startReplayRecording(fileName));
        telnet.reset();
        const QByteArray banner = QByteArrayLiteral("Welcome\r\n");
        QByteArray read = banner;
        read.append(scmTerminatorSlot);
        telnet.processSocketData(read.data(), static_cast<int>(banner.size()), false);
        QVERIFY(telnet.stopReplayRecording());

        const QList<RecordedChunk> chunks = readRecording(fileName);

        QCOMPARE(chunks.size(), 1);
        QCOMPARE(chunks.first().bytes, banner);
    }

    // Playback refuses a whole replay over one chunk longer than BUFFER_SIZE (100000), the most a read can be, and
    // what is held back while it could still be a token's name goes out with the next read
    void heldBackNameDoesNotTakeAChunkPastTheLongestARead()
    {
        constexpr qsizetype longestRead = 100000;
        const QByteArray end = QByteArrayLiteral("\xFF\xF0");
        QByteArray fullRead = "Vitals {}" + end;
        fullRead.append(longestRead - fullRead.size(), 'x');
        const QList<QByteArray> reads{QByteArrayLiteral("\xFF\xFA\xC9") + "Char.", fullRead};

        const QList<RecordedChunk> chunks = recordCompressedReads(reads, 0, StreamStart::PlainNotNegotiated);

        QVERIFY(!chunks.isEmpty());
        QByteArray recorded;
        for (const RecordedChunk& chunk : chunks) {
            QVERIFY2(chunk.bytes.size() <= longestRead, qPrintable(qsl("a chunk of %1 bytes would make the replay unplayable").arg(chunk.bytes.size())));
            recorded.append(chunk.bytes);
        }
        QCOMPARE(recorded, reads.first() + reads.last());
    }

    // The parser takes an MCCP start right after an escaped IAC, and the compressed stream starts clean
    void tokenRightAfterACompressionStartFollowingAnEscapedIacIsLeftOut()
    {
        const QByteArray gmcp = QByteArrayLiteral("\xFF\xFA\xC9");
        const QByteArray end = QByteArrayLiteral("\xFF\xF0");
        const QByteArray compressed = qCompress(gmcp + "Char.Login.Token {\"token\": \"SECRET\"}" + end + "after\r\n", 9).mid(4);
        const QByteArray read = gmcp + "Core.Foo {}" + QByteArrayLiteral("\xFF\xFF\xFA\x56\xFF\xF0") + compressed;

        const QList<RecordedChunk> chunks = recordCompressedReads({read}, 0, StreamStart::PlainOfferingMccp2);

        QVERIFY(!chunks.isEmpty());
        QByteArray recorded;
        for (const RecordedChunk& chunk : chunks) {
            recorded.append(chunk.bytes);
        }
        QVERIFY2(recorded.contains("after"), "the compressed stream was not recorded");
        QVERIFY2(!recorded.contains("SECRET"), "the reconnect token was recorded");
    }

    void unterminatedGmcpNameBeforeACompressionStartIsKept()
    {
        const QByteArray gmcp = QByteArrayLiteral("\xFF\xFA\xC9");
        const QByteArray read = gmcp + "Char.Lo" + QByteArrayLiteral("\xFF\xFA\x56\xFF\xF0") + qCompress("You see a room.\r\n", 9).mid(4);

        const QList<RecordedChunk> chunks = recordCompressedReads({read}, 0, StreamStart::PlainOfferingMccp2);

        QByteArray recorded;
        for (const RecordedChunk& chunk : chunks) {
            recorded.append(chunk.bytes);
        }
        QCOMPARE(recorded, gmcp + "Char.Lo" + "You see a room.\r\n");
    }

    // Declared last on purpose: on the unfixed code this trips AddressSanitizer,
    // which aborts the process, so anything after it would never report. The
    // sentinels give it teeth on Windows too, where CI builds without ASan.
    void exactlySizedHeapAllocationIsNotOverrun()
    {
        const QByteArray payload = QByteArrayLiteral("heap probe\r\n");
        const auto size = static_cast<int>(payload.size());
        // Exactly the shape QByteArray allocates: the data plus its terminator.
        auto buffer = std::make_unique<char[]>(size + 1);
        std::memcpy(buffer.get(), payload.constData(), size);
        buffer[size] = scmTerminatorSlot;

        mpHost->mTelnet.processSocketData(buffer.get(), size, true);

        QCOMPARE(buffer[size], '\0');
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            const QString path = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
            QDir(path).removeRecursively();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }
};

#include "cTelnetBufferTest.moc"
MUDLET_GROUPED_TEST_MAIN(cTelnetBufferTest)

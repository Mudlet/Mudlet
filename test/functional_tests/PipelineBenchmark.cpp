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
 * Report-only performance baseline for the text and trigger pipelines, for the
 * libmudlet refactor's "no more than 10% throughput loss" gate (issue #9011).
 *
 * Absolute numbers are meaningless across machines, so nothing is asserted on
 * timing and no baseline is committed: the gate is enforced by comparing an
 * older and a newer build of this binary on the SAME machine with
 * test/compare-perf-baseline.py. The benchmark feeds a fixed, deterministic
 * corpus through the production cTelnet::loopbackTest() path and prints one
 * `METRIC <name> <value>` line per measurement.
 *
 * `text_*`, `trigger_*`, `display_*` and `peak_rss_kb` come from a profile with
 * the default packages suppressed; `defaults_*` from one carrying them.
 *
 * Built with the functional tests but deliberately NOT registered with ctest by
 * default (report-only and slow); run it directly, or configure with
 * -DREGISTER_PERF_BENCHMARK=ON to also get it under ctest:
 *   QT_QPA_PLATFORM=offscreen ./PipelineBenchmark
 *
 * Two knobs for sweeping the trigger engine, both read from the environment
 * and both refused unless they parse as a positive integer:
 *   MUDLET_BENCH_TRIGGERS=<n>     install n triggers instead of one copy of
 *                                 the set in installTriggerSet() - the set is
 *                                 repeated or cut short, and it is interleaved
 *                                 by kind so any prefix keeps the same mix
 *   MUDLET_BENCH_CHUNK_LINES=<n>  feed the corpus n lines at a time instead of
 *                                 as one chunk, which is what decides whether
 *                                 TriggerUnit treats it as a flood
 * Either changes what is being measured, so compare-perf-baseline.py refuses a
 * comparison across two runs that set them differently. So does
 *   MUDLET_BENCH_WRAP_AT=<n>      wrap the main console at n columns instead
 *                                 of the profile's 100 in every slot, so that
 *                                 most lines go through TBuffer::wrapLine()
 *
 * Companion for the live-GUI display/echo path is the Stressinator display
 * package; see docs/libmudlet-perf-baseline.md.
 */

#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtTest/QtTest>

#include <algorithm>
#include <clocale>
#include <cstdio>
#include <limits>
#include <random>

// Whether this binary is AddressSanitizer-instrumented. Emitted as an invariant
// so the compare script refuses an ASan-vs-release comparison (their absolute
// numbers are incomparable). Clang reports it through __has_feature; GCC through
// __SANITIZE_ADDRESS__ (and any Qt __has_feature shim harmlessly returns 0, so
// the GCC path still catches it).
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define BENCH_BUILD_ASAN 1
#endif
#endif
#if !defined(BENCH_BUILD_ASAN) && defined(__SANITIZE_ADDRESS__)
#define BENCH_BUILD_ASAN 1
#endif
#ifndef BENCH_BUILD_ASAN
#define BENCH_BUILD_ASAN 0
#endif

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "TEncodingHelper.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TTextEdit.h"
#include "TTrigger.h"
#include "TelnetServerStub.h"
#include "TriggerMatchPool.h"
#include "TriggerUnit.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

using namespace std::chrono_literals;

extern int qInitResources_mudlet();
extern int qInitResources_qm();
extern int qInitResources_additional_splash_screens();
extern int qInitResources_mudlet_fonts_common();
extern int qInitResources_mudlet_fonts_posix();
static void initializeQRCResources();

class PipelineBenchmark : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mHostname = qsl("Perf-Baseline-Host");
    const QString mLocalhost = qsl("localhost");
    quint16 mPort = 0;

    // Both phases feed these identical bytes, so text and trigger numbers are
    // directly comparable.
    QByteArray mCorpus;
    QByteArrayList mFeedChunks;
    int mWantedTriggers = 0;
    int mWrapAt = 0;
    int mCorpusLines = 0;
    qint64 mCorpusBytes = 0;
    double mTextBestPassSeconds = 0.0;

    // Report the FASTEST pass, not the average: the least-disturbed pass isolates
    // intrinsic speed from transient CPU contention (this often runs on a shared/CI
    // box), which is what a before/after gate wants. More passes raise the chance
    // one lands in a clean window, at the cost of buffer memory: the console's
    // line limit sits far above what this corpus produces, so no pass is trimmed
    // away and every pass adds to the buffer.
    static constexpr int kCorpusLines = 25000;
    // A new profile's main console width: MUDLET_BENCH_WRAP_AT set to it is the
    // standard workload and has to compare as unset.
    static constexpr int kProfileWrapAt = 100;
    static constexpr int kFeedPasses = 6;
    static constexpr int kGmcpRounds = 3000;
    // Bump with any change to generateCorpus(). compare-perf-baseline.py reads
    // this as an invariant, so it refuses a cross-corpus comparison instead of
    // reporting the corpus difference as a code regression.
    static constexpr int kCorpusVersion = 2;
    // What kCorpusVersion 2 generates. Checked at startup, so editing the corpus
    // without bumping the version fails here instead of silently invalidating
    // every comparison against an earlier run - and so a shape accidentally left
    // without a switch case, which the functional tests build too permissively to
    // warn about, cannot quietly skew the mix either.
    static constexpr qint64 kCorpusBytesForVersion = 1467189;

    // A typical main-window size, and enough paints per pass to sit well clear
    // of timer noise.
    static constexpr int kDisplayWindowWidth = 1200;
    static constexpr int kDisplayWindowHeight = 800;
    static constexpr int kDisplayPaints = 200;
    static constexpr int kDisplayPasses = 5;

    // A cramped window and a roomy one, so that benchDisplayTail() can report
    // whether one paint's cost follows the pane's area or the single line that
    // actually changed. Both have to be sizes the main window will really adopt;
    // the pass asserts that the row counts came out far enough apart to compare.
    static constexpr int kDisplayTailSmallWidth = 640;
    static constexpr int kDisplayTailSmallHeight = 400;
    static constexpr int kDisplayTailLargeWidth = 1600;
    static constexpr int kDisplayTailLargeHeight = 1000;
    static constexpr int kDisplayTailPaints = 400;

    static constexpr int kDisplayOverlayBandRows = 3;
    static constexpr int kDisplayOverlayPaints = 400;

    // Several screens, so that measureFullRedraws() never paints one twice in a row
    static constexpr int kBlockCorpusLines = 600;
    static constexpr int kBlockSolidRunLength = 20;
    // Wider than the pane, so every cell on screen holds one, and short of the
    // wrap width benchDisplayBlocks() sets, so no line wraps onto a second one
    static constexpr int kBlockLineCells = 400;
    static constexpr int kBlockWrapAt = 500;
    // benchDisplayBlocks()'s letters rows, by shape, for its blocks rows to report against
    QHash<QString, double> mLetterPaintMs;

    enum class LineShape {
        Prompt,
        Damage,
        RoomTitle,
        Tell,
        Experience,
        Inventory,
        Utf8,
        Ember,
        Forest,
        MapArt,
        Ack,
        Afflictions,
        Narrative,
        RoomEvent,
        RoomDescription,
        LongParagraph,
    };

    struct ShapeWeight
    {
        LineShape shape;
        int weight;
    };

    // Mixed to the line-length distribution measured over 25 000 lines of real
    // Achaea logs: mean 55 characters, median 50, p90 82, ~3% of lines at 20
    // characters or fewer and ~2% at 100 or more. Weights are relative to their
    // own sum, so one can be retuned without rebalancing the others - but any
    // change to the mix or to a shape's text moves every absolute metric the
    // benchmark reports, so bump kCorpusVersion with it.
    static constexpr ShapeWeight kLineMix[] = {
            {LineShape::Prompt, 185},
            {LineShape::Damage, 120},
            {LineShape::RoomTitle, 10},
            {LineShape::Tell, 50},
            {LineShape::Experience, 65},
            {LineShape::Inventory, 40},
            {LineShape::Utf8, 25},
            {LineShape::Ember, 35},
            {LineShape::Forest, 35},
            {LineShape::MapArt, 32},
            {LineShape::Ack, 185},
            {LineShape::Afflictions, 75},
            {LineShape::Narrative, 95},
            {LineShape::RoomEvent, 105},
            {LineShape::RoomDescription, 22},
            {LineShape::LongParagraph, 5},
    };

    static LineShape shapeForRoll(int roll)
    {
        LineShape shape = kLineMix[0].shape;
        int cursor = 0;
        for (const ShapeWeight& entry : kLineMix) {
            shape = entry.shape;
            cursor += entry.weight;
            if (roll < cursor) {
                break;
            }
        }
        return shape;
    }

    // Seeded with a constant so the corpus bytes are identical on every run and
    // every machine; one line per '\n' keeps the processed-line count exact.
    static QByteArray generateCorpus(int lines, int& outLineCount)
    {
        std::mt19937 rng(0xC0FFEEu);
        auto pick = [&rng](int n) {
            return static_cast<int>(rng() % static_cast<unsigned>(n));
        };

        // Varied building blocks so substring/regex triggers have realistic text
        // to match (and mostly miss) against.
        static const char* const rooms[] = {"Village Square", "Dark Forest", "Ancient Tower", "Misty Harbour", "Goblin Warren"};
        static const char* const actors[] = {"Gandalf", "Aragorn", "Legolas", "Gimli", "Frodo"};
        static const char* const foes[] = {"orc", "goblin", "troll", "wraith", "spider"};
        static const char* const items[] = {"a rusty sword", "a wooden shield", "a healing potion", "a silver ring", "a torn map"};
        static const char* const ailments[] = {"asthma", "clumsiness", "paresis", "slickness", "anorexia", "haemophilia", "lethargy", "dementia"};
        static const char* const bearings[] = {"north", "southeast", "west", "northwest", "east"};
        static const char* const acks[] = {"You have recovered equilibrium.",
                                           "You may drink another elixir.",
                                           "Your muscles are too numb to do that.",
                                           "You must regain your balance first.",
                                           "Your bleeding slows to a trickle.",
                                           "There is nothing here to pick up.",
                                           "Balance Used: 0.89 seconds"};
        static const char* const tells[] = {"meet me at the tower", "are you coming to the raid tonight", "bring rope and a lantern", "the warren is clear, head north when you can"};
        static const char* const asides[] = {
                "a nervous fear on his face.", "watching the treeline for any movement.", "and vanishes into the crowd without a word.", "shouting something you cannot quite make out."};
        static const char* const events[] = {"sets the corpse of a fallen goblin alight upon a righteous pyre.",
                                             "steps through the gate and is gone before you can call out.",
                                             "drops a torn map underfoot and does not stop to pick it up.",
                                             "hauls a crate of salted fish up from the water steps."};
        static const char* const descriptions[] = {"A wide flagstone plaza opens out here, ringed by market stalls whose awnings snap and billow in the wind.",
                                                   "Shelves of dark timber lean inward overhead, so heavy with ledgers that the passage seems about to close over you.",
                                                   "The road widens into a muddy yard where cart tracks cross and re-cross beneath a swinging lantern."};

        QByteArray out;
        out.reserve(static_cast<qsizetype>(lines) * 72);
        int weightTotal = 0;
        for (const ShapeWeight& entry : kLineMix) {
            weightTotal += entry.weight;
        }
        int count = 0;
        for (int i = 0; i < lines; ++i) {
            switch (shapeForRoll(pick(weightTotal))) {
            case LineShape::Prompt:
                out += "\x1b[33mHP: ";
                out += QByteArray::number(pick(100) + 1);
                out += "/100 MP: ";
                out += QByteArray::number(pick(50) + 1);
                out += "/50 EX: ";
                out += QByteArray::number(pick(900000) + 100000);
                out += " [eb] [s] [Bld:";
                out += QByteArray::number(pick(80));
                out += "] [";
                out += actors[pick(5)];
                out += "]\x1b[0m";
                break;
            case LineShape::Damage:
                out += "\x1b[1;31mThe ";
                out += foes[pick(5)];
                out += " hits you for ";
                out += QByteArray::number(pick(40) + 1);
                out += " damage!\x1b[0m";
                break;
            case LineShape::RoomTitle:
                out += "\x1b[32mThe ";
                out += rooms[pick(5)];
                out += "\x1b[0m";
                break;
            case LineShape::Tell:
                out += "\x1b[36m";
                out += actors[pick(5)];
                out += " tells you '";
                out += tells[pick(4)];
                out += "'\x1b[0m";
                break;
            case LineShape::Experience:
                out += "You gain ";
                out += QByteArray::number(pick(500) + 1);
                out += " experience points.";
                break;
            case LineShape::Inventory:
                out += "You are carrying: ";
                out += items[pick(5)];
                out += ", ";
                out += items[pick(5)];
                out += ", and ";
                out += QByteArray::number(pick(100));
                out += " gold coins.";
                break;
            case LineShape::Utf8:
                out += "The caf\xc3\xa9 serves cr\xc3\xa8me br\xc3\xbbl\xc3\xa9"
                       "e. \xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e \xe2\x98\xba";
                break;
            case LineShape::Ember:
                out += "\x1b[38;5;208mA glowing ember drifts past the ";
                out += rooms[pick(5)];
                out += ".\x1b[0m";
                break;
            case LineShape::Forest:
                out += "You are standing in a dark forest. The trees tower above you.";
                break;
            case LineShape::MapArt: {
                // Rows of U+2588 FULL BLOCK, as a game's drawn map produces. The
                // only shape that puts a Block Elements glyph in front of the
                // renderer benchDisplay() times.
                const int indent = pick(6);
                for (int space = 0; space < indent; ++space) {
                    out += ' ';
                }
                const int runs = 1 + pick(2);
                for (int run = 0; run < runs; ++run) {
                    if (run) {
                        out += "  ";
                    }
                    const int width = 1 + pick(8);
                    for (int block = 0; block < width; ++block) {
                        out += "\xe2\x96\x88";
                    }
                }
                break;
            }
            case LineShape::Ack:
                out += acks[pick(7)];
                break;
            case LineShape::Afflictions: {
                out += "You are afflicted with: ";
                const int listed = 2 + pick(5);
                for (int entry = 0; entry < listed; ++entry) {
                    if (entry) {
                        out += ", ";
                    }
                    out += ailments[pick(8)];
                }
                out += ".";
                break;
            }
            case LineShape::Narrative:
                out += actors[pick(5)];
                out += " turns to the ";
                out += bearings[pick(5)];
                out += ", ";
                out += asides[pick(4)];
                break;
            case LineShape::RoomEvent:
                out += "(";
                out += rooms[pick(5)];
                out += ") ";
                out += actors[pick(5)];
                out += " ";
                out += events[pick(4)];
                break;
            case LineShape::RoomDescription:
                out += descriptions[pick(3)];
                break;
            case LineShape::LongParagraph:
                // One long single-line paragraph, to force word-wrap passes the
                // short shapes never exercise. Rare, matching the real logs'
                // handful of lines past 300 characters.
                out += "The ancient library stretches away in every direction, its towering shelves crammed with "
                       "mouldering tomes, cracked scrolls and curiosities gathered across a hundred forgotten ages; "
                       "dust drifts through the amber shafts of light that spill from the high stained-glass windows, "
                       "and somewhere far above the slow tick of a great clock marks out the patient centuries.";
                break;
            }
            out += "\r\n";
            ++count;
        }
        outLineCount = count;
        return out;
    }

    struct BenchTrigger
    {
        QStringList patterns;
        int kind = REGEX_SUBSTRING;
        bool multiline = false;
        // A colour trigger on this foreground when non-negative.
        int ansiFg = -1;
    };

    // A realistic ~four-dozen always-active trigger mix. Some patterns never
    // match, so the miss path is costed too. Lua-code matchers are excluded and
    // every trigger carries an empty script, so a match runs the full regex +
    // capture path (the cost we want) but TTrigger::execute() returns before any
    // Lua runs - keeping Lua execution and buffer pollution out of the timed path.
    // Prompt triggers are omitted: they need a GA signal a loopback feed cannot send.
    // The root list changing while text arrives is what a real profile does -
    // any script that arms or kills a temporary trigger - and it is what decides
    // whether the prescan index can be maintained rather than rebuilt. One
    // trigger that matches every line and churns one temporary trigger per line
    // is the worst case of that, so it is the arm to measure the index against.
    // MUDLET_BENCH_CHURN=stayOpen churns through setTriggerStayOpen() instead of
    // through arming and killing. Both move a trigger in and out of what the
    // index can filter, but they reach the index by different routes: arming
    // and killing add and empty a slot, while a stay-open window files an
    // existing one again.
    int installChurnTrigger(Host* host, bool& allOk)
    {
        const QByteArray churnMode = qgetenv("MUDLET_BENCH_CHURN");
        if (churnMode.isEmpty()) {
            return 0;
        }
        const bool churnByStayOpen = (churnMode == "stayOpen");
        if (churnByStayOpen) {
            // setTriggerStayOpen() reopens a standing trigger rather than making
            // one, so the arm needs something for it to reopen. Its pattern never
            // matches: every firing it gets is one the stay-open count bought it,
            // which is what takes it out of the index.
            auto* pStay = new TTrigger(qsl("bench_stayopen"), {qsl("__bench_never_matches__")}, {REGEX_SUBSTRING}, false, host);
            pStay->setIsFolder(false);
            pStay->setTemporary(false);
            pStay->setIsActive(true);
            allOk = pStay->registerTrigger() && allOk;
            // The constructor sets the name but only setName() enters it in the
            // lookup table setTriggerStayOpen() searches, so without this the
            // arm reopens nothing and times an empty Lua call.
            pStay->setName(qsl("bench_stayopen"));
            allOk = pStay->setScript(QString()) && allOk;
            allOk = pStay->state() && allOk;
            allOk = (host->getTriggerUnit()->findTrigger(qsl("bench_stayopen")) != nullptr) && allOk;
        }
        auto* pT = new TTrigger(qsl("bench_churn"), {qsl("e")}, {REGEX_SUBSTRING}, false, host);
        pT->setIsFolder(false);
        pT->setTemporary(false);
        pT->setIsActive(true);
        allOk = pT->registerTrigger() && allOk;
        QString churnScript;
        if (churnByStayOpen) {
            churnScript = qsl("__bench_churn_n = (__bench_churn_n or 0) + 1 "
                              "setTriggerStayOpen('bench_stayopen', 1)");
        } else {
            // The kill is held back a few lines so that the arming has been
            // applied to the index before the killing reaches it. Arming and
            // killing on the same line is the commoner shape, but the two
            // cancel out before the index sees either, so it measures nothing
            // about maintaining one.
            churnScript = qsl("__bench_churn_n = (__bench_churn_n or 0) + 1 "
                              "__bench_churn_q = __bench_churn_q or {} "
                              "__bench_churn_q[#__bench_churn_q + 1] = tempTrigger('__bench_churn__', '--') "
                              "if #__bench_churn_q > 8 then killTrigger(table.remove(__bench_churn_q, 1)) end");
        }
        allOk = pT->setScript(churnScript) && allOk;
        allOk = pT->state() && allOk;
        return churnByStayOpen ? 2 : 1;
    }

    int installTriggerSet(Host* host, bool& allOk)
    {
        int n = 0;

        // A plain-substring workload of arbitrary size, one pattern per line,
        // for measuring how matching scales with trigger count.
        const QByteArray substringFile = qgetenv("MUDLET_BENCH_SUBSTRINGS");
        if (!substringFile.isEmpty()) {
            QFile f(QString::fromLocal8Bit(substringFile));
            if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
                allOk = false;
                return 0;
            }
            QTextStream in(&f);
            while (!in.atEnd()) {
                const QString pattern = in.readLine();
                if (pattern.isEmpty()) {
                    continue;
                }
                auto* pT = new TTrigger(qsl("bench_%1").arg(n), {pattern}, {REGEX_SUBSTRING}, false, host);
                pT->setIsFolder(false);
                pT->setTemporary(false);
                pT->setIsActive(true);
                allOk = pT->registerTrigger() && allOk;
                allOk = pT->setScript(QString()) && allOk;
                allOk = pT->state() && allOk;
                ++n;
            }
            return n + installChurnTrigger(host, allOk);
        }

        QList<QList<BenchTrigger>> groups;
        QList<BenchTrigger> group;
        for (const QString& s :
             {qsl("forest"), qsl("orc"), qsl("gold"), qsl("experience"), qsl("sword"), qsl("tower"), qsl("damage"), qsl("coins"), qsl("café"), qsl("Square"), qsl("dragon"), qsl("teleport")}) {
            group << BenchTrigger{{s}, REGEX_SUBSTRING};
        }
        groups << group;
        group.clear();

        for (const QString& r : {qsl("^(\\w+) tells you '(.+)'$"),
                                 qsl("You gain (\\d+) experience"),
                                 qsl("hits you for (\\d+) damage"),
                                 qsl("HP: (\\d+)/(\\d+) MP: (\\d+)/(\\d+)"),
                                 qsl("carrying: (.+)$"),
                                 qsl("(\\d+) gold coins"),
                                 qsl("The (\\w+ \\w+)"),
                                 qsl("^A glowing (\\w+)"),
                                 qsl("whisper from (\\w+):"),
                                 qsl("^\\[(\\d{2}):(\\d{2})\\]"),
                                 qsl("reaches level (\\d+)"),
                                 qsl("(\\w+) arrives from the (\\w+)")}) {
            group << BenchTrigger{{r}, REGEX_PERL};
        }
        groups << group;
        group.clear();

        for (const QString& s : {qsl("You are"), qsl("The"), qsl("HP:"), qsl("You gain")}) {
            group << BenchTrigger{{s}, REGEX_BEGIN_OF_LINE_SUBSTRING};
        }
        groups << group;
        group.clear();

        // Exact-match patterns cost the whole line on every call, so they are
        // costed at the same count as the substring group.
        for (const QString& s : {qsl("You are hungry."),
                                 qsl("You are thirsty."),
                                 qsl("It is pitch black."),
                                 qsl("The door is closed."),
                                 qsl("You have no keys."),
                                 qsl("Nothing happens."),
                                 qsl("You feel better."),
                                 qsl("Your wounds close."),
                                 qsl("The orc dies."),
                                 qsl("You are hidden."),
                                 qsl("A cool breeze blows."),
                                 qsl("You cannot go that way.")}) {
            group << BenchTrigger{{s}, REGEX_EXACT_MATCH};
        }
        groups << group;
        group.clear();

        for (const int fg : {1, 2, 3, 6}) {
            group << BenchTrigger{{}, REGEX_SUBSTRING, false, fg};
        }
        groups << group;
        group.clear();

        group << BenchTrigger{{qsl("The (\\w+) hits you"), qsl("damage")}, REGEX_PERL, true};
        group << BenchTrigger{{qsl("(\\w+) tells you"), qsl("tower")}, REGEX_PERL, true};
        groups << group;

        // Round-robin over the kinds, so a MUDLET_BENCH_TRIGGERS cut anywhere
        // keeps the mix instead of turning into all substrings.
        QList<BenchTrigger> order;
        for (int i = 0;; ++i) {
            bool more = false;
            for (const QList<BenchTrigger>& kind : groups) {
                if (i < kind.size()) {
                    order << kind.at(i);
                    more = true;
                }
            }
            if (!more) {
                break;
            }
        }

        const bool capped = mWantedTriggers > 0;
        do {
            for (const BenchTrigger& spec : order) {
                if (capped && n >= mWantedTriggers) {
                    break;
                }
                TTrigger* pT = nullptr;
                if (spec.ansiFg >= 0) {
                    pT = new TTrigger(nullptr, host);
                    pT->setIsFolder(false);
                    pT->setTemporary(false);
                    allOk = pT->setupTmpColorTrigger(spec.ansiFg, TTrigger::scmIgnored) && allOk;
                    pT->setName(qsl("bench_%1").arg(n));
                } else {
                    QList<int> kinds;
                    kinds.reserve(spec.patterns.size());
                    for (int i = 0; i < spec.patterns.size(); ++i) {
                        kinds << spec.kind;
                    }
                    pT = new TTrigger(qsl("bench_%1").arg(n), spec.patterns, kinds, spec.multiline, host);
                    pT->setIsFolder(false);
                    pT->setTemporary(false);
                    pT->setConditionLineDelta(5);
                }
                pT->setIsActive(true);
                allOk = pT->registerTrigger() && allOk;
                allOk = pT->setScript(QString()) && allOk;
                allOk = pT->state() && allOk;
                ++n;
            }
        } while (capped && n < mWantedTriggers);

        return n + installChurnTrigger(host, allOk);
    }

    double feedCorpusBestPass(Host* host, int passes)
    {
        double best = std::numeric_limits<double>::max();
        for (int i = 0; i < passes; ++i) {
            QElapsedTimer timer;
            timer.start();
            for (QByteArray& chunk : mFeedChunks) {
                host->mTelnet.loopbackTest(chunk);
            }
            best = std::min(best, timer.nsecsElapsed() / 1.0e9);
        }
        return best;
    }

    static QByteArray gmcpFrame(const QByteArray& package, const QByteArray& json)
    {
        QByteArray frame;
        frame.reserve(package.size() + json.size() + 6);
        frame.append(TN_IAC).append(TN_SB).append(static_cast<char>(OPT_GMCP));
        frame.append(package).append(' ').append(json);
        frame.append(TN_IAC).append(TN_SE);
        return frame;
    }

    // One read per prompt, IRE-shaped: vitals and room every prompt, a channel
    // line every third, and a ~4KB inventory every tenth. Values change every
    // round so nothing downstream can short-circuit on a repeat.
    static QByteArrayList generateGmcpCorpus(int rounds, int& outMessages, qint64& outBytes)
    {
        static const char* const rooms[] = {"Village Square", "Dark Forest", "Ancient Tower", "Misty Harbour", "Goblin Warren"};
        static const char* const items[] = {"a rusty sword", "a wooden shield", "a healing potion", "a silver ring", "a torn map", "a café au lait"};
        QByteArrayList reads;
        reads.reserve(rounds);
        outMessages = 0;
        outBytes = 0;
        for (int round = 0; round < rounds; ++round) {
            QByteArray read;
            read += gmcpFrame("Char.Vitals",
                              qsl("{\"hp\":\"%1\",\"maxhp\":\"4210\",\"mp\":\"%2\",\"maxmp\":\"3980\",\"ep\":\"16120\",\"maxep\":\"16200\",\"wp\":\"14000\",\"maxwp\":\"14100\",\"nl\":\"%3\",\"bal\":"
                                  "\"1\",\"eq\":\"%4\",\"string\":\"H:%1/4210 M:%2/3980 E:16120/16200 W:14000/14100 NL:%3/100 \",\"charstats\":[\"Bleed: 0\",\"Rage: %5\"]}")
                                      .arg(4210 - round % 900)
                                      .arg(3980 - round % 700)
                                      .arg(round % 100)
                                      .arg(round % 2)
                                      .arg(round % 37)
                                      .toUtf8());
            ++outMessages;
            read += gmcpFrame("Room.Info",
                              qsl("{\"num\":%1,\"name\":\"%2\",\"area\":\"the Township of "
                                  "%2\",\"environment\":\"Urban\",\"coords\":\"45,%3,%4,0\",\"map\":\"www.example.com/irex/maps/clientmap.php?map=45&level=0 %3 "
                                  "%4\",\"exits\":{\"n\":%5,\"e\":%6,\"s\":%7,\"w\":%8},\"details\":[\"shop\",\"bank\"],\"background\":\"#204060\"}")
                                      .arg(10000 + round % 5000)
                                      .arg(QLatin1String(rooms[round % 5]))
                                      .arg(round % 40)
                                      .arg(round % 30)
                                      .arg(10001 + round % 5000)
                                      .arg(10002 + round % 5000)
                                      .arg(10003 + round % 5000)
                                      .arg(10004 + round % 5000)
                                      .toUtf8());
            ++outMessages;
            if (round % 3 == 0) {
                read += gmcpFrame("Comm.Channel.Text",
                                  qsl("{\"channel\":\"ct\",\"talker\":\"Gandalf\",\"text\":\"\\u001b[0;1;36m(The Township): Gandalf says, \\\"Meet me at the tower, round %1.\\\"\\u001b[0;37m\"}")
                                          .arg(round)
                                          .toUtf8());
                ++outMessages;
            }
            if (round % 10 == 0) {
                QStringList entries;
                for (int i = 0; i < 60; ++i) {
                    entries << qsl("{\"id\":\"%1\",\"name\":\"%2\",\"attrib\":\"%3\"}").arg(200000 + round * 61 + i).arg(QString::fromUtf8(items[(round + i) % 6])).arg(i % 4 ? qsl("t") : qsl("wW"));
                }
                read += gmcpFrame("Char.Items.List", qsl("{\"location\":\"inv\",\"items\":[%1]}").arg(entries.join(QLatin1Char(','))).toUtf8());
                ++outMessages;
            }
            // The prompt that closes the read, so the text side runs as it does live.
            read += qsl("H:%1 M:%2 ex-\n").arg(4210 - round % 900).arg(3980 - round % 700).toUtf8();
            outBytes += read.size();
            reads << read;
        }
        return reads;
    }

    // Breaks only at line ends, so no line straddles two chunks. A non-positive
    // count is the default: the whole corpus as one piece.
    static QByteArrayList splitCorpus(const QByteArray& corpus, int linesPerChunk)
    {
        if (linesPerChunk <= 0) {
            return {corpus};
        }
        QByteArrayList chunks;
        qsizetype start = 0;
        while (start < corpus.size()) {
            qsizetype end = start;
            for (int line = 0; line < linesPerChunk && end < corpus.size(); ++line) {
                const qsizetype newline = corpus.indexOf('\n', end);
                end = newline < 0 ? corpus.size() : newline + 1;
            }
            chunks << corpus.mid(start, end - start);
            start = end;
        }
        return chunks;
    }

    // A knob that is set but not a positive whole number fails the run rather
    // than being ignored, as ignoring it would stamp the run as a standard one.
    static int positiveKnob(const char* name)
    {
        if (!qEnvironmentVariableIsSet(name)) {
            return 0;
        }
        bool ok = false;
        const int value = qEnvironmentVariable(name).toInt(&ok);
        if (!ok || value <= 0) {
            QTest::qFail(qPrintable(qsl("%1=\"%2\" is not a positive whole number").arg(QString::fromLatin1(name), qEnvironmentVariable(name))), __FILE__, __LINE__);
            return 0;
        }
        return value;
    }

    static void emitMetric(const char* name, double value)
    {
        std::printf("METRIC %s %.2f\n", name, value);
        std::fflush(stdout);
    }

    static void emitMetric(const char* name, qint64 value)
    {
        std::printf("METRIC %s %lld\n", name, value);
        std::fflush(stdout);
    }

    // A pane that drew nothing still yields a pixmap, just a uniform one - so
    // more than one colour is the proof that benchDisplay timed real drawing
    // rather than an empty widget.
    static bool frameHasContent(const QImage& frame)
    {
        if (frame.isNull()) {
            return false;
        }
        const QRgb first = frame.pixel(0, 0);
        for (int y = 0; y < frame.height(); ++y) {
            for (int x = 0; x < frame.width(); ++x) {
                if (frame.pixel(x, y) != first) {
                    return true;
                }
            }
        }
        return false;
    }

    // Process-wide peak RSS in kB (VmHWM never decreases). /proc pseudo-files
    // report a size of 0, so QFile::atEnd() is immediately true and readLine()
    // loops never start - read it all in one go.
    static qint64 readPeakRssKb()
    {
#if defined(Q_OS_LINUX)
        QFile status(qsl("/proc/self/status"));
        if (!status.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return -1;
        }
        const QList<QByteArray> lines = status.readAll().split('\n');
        for (const QByteArray& line : lines) {
            if (line.startsWith("VmHWM:")) {
                const QList<QByteArray> parts = line.simplified().split(' ');
                if (parts.size() >= 2) {
                    return parts.at(1).toLongLong();
                }
            }
        }
        return -1;
#else
        return -1;
#endif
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

        // QApplication's construction adopts the environment locale, which on some
        // machines makes printf("%f") emit comma decimals the compare script cannot
        // parse. Force C numeric formatting for every METRIC line, independent of
        // whatever the environment or Lua startup leaves LC_NUMERIC at.
        std::setlocale(LC_NUMERIC, "C");
        initializeQRCResources();
        // MUDLET_BENCH_LINES feeds a corpus of that many lines instead of the
        // fixed one and MUDLET_BENCH_CHUNK_BYTES feeds it in reads of that size
        // rather than one burst. Either makes a different workload from the
        // standard one, so corpus_version is reported as 0 and the compare
        // script refuses to set such a run against a standard run.
        const int requestedLines = positiveKnob("MUDLET_BENCH_LINES");
        const int chunkBytes = positiveKnob("MUDLET_BENCH_CHUNK_BYTES");
        const int chunkLines = positiveKnob("MUDLET_BENCH_CHUNK_LINES");
        mWantedTriggers = positiveKnob("MUDLET_BENCH_TRIGGERS");
        mWrapAt = positiveKnob("MUDLET_BENCH_WRAP_AT");
        if (mWrapAt == kProfileWrapAt) {
            mWrapAt = 0;
        }
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(chunkBytes == 0 || chunkLines == 0, "MUDLET_BENCH_CHUNK_BYTES and MUDLET_BENCH_CHUNK_LINES are both set - they cut the corpus two different ways, so set one");
        const bool linesOverridden = requestedLines > 0;
        const bool chunked = chunkBytes > 0;

        mCorpus = generateCorpus(linesOverridden ? requestedLines : kCorpusLines, mCorpusLines);
        mCorpusBytes = mCorpus.size();
        if (linesOverridden) {
            QCOMPARE(mCorpusLines, requestedLines);
        } else {
            QCOMPARE(mCorpusLines, kCorpusLines);
            QCOMPARE(mCorpusBytes, kCorpusBytesForVersion);
        }
        if (chunked) {
            for (qsizetype offset = 0; offset < mCorpus.size(); offset += chunkBytes) {
                mFeedChunks.append(mCorpus.mid(offset, chunkBytes));
            }
            qInfo().nospace() << "Feeding in " << mFeedChunks.size() << " reads of up to " << chunkBytes << " bytes";
        } else {
            mFeedChunks = splitCorpus(mCorpus, chunkLines);
        }
        qint64 fedBytes = 0;
        for (const QByteArray& chunk : mFeedChunks) {
            fedBytes += chunk.size();
        }
        QCOMPARE(fedBytes, mCorpusBytes);
        // The value that took effect: a chunk size past the corpus is one chunk,
        // the same workload as unset, and has to compare as such.
        emitMetric("feed_chunk_lines", static_cast<qint64>(mFeedChunks.size() == 1 ? 0 : chunkLines));
        emitMetric("bench_wrap_at", static_cast<qint64>(mWrapAt));
        // Invariants, emitted here so they are present regardless of which bench
        // slots run: the compare script rejects an ASan-vs-release comparison,
        // and a comparison across two different corpora or workloads.
        emitMetric("build_asan", static_cast<qint64>(BENCH_BUILD_ASAN));
        emitMetric("corpus_version", static_cast<qint64>((linesOverridden || chunked) ? 0 : kCorpusVersion));
        if (chunked) {
            emitMetric("bench_chunk_bytes", static_cast<qint64>(chunkBytes));
        }
        qInfo().nospace() << "Corpus: " << mCorpusLines << " lines, " << mCorpusBytes << " bytes";
    }

    void cleanupTestCase()
    {
        // A QTEST_MAIN binary, so nothing else joins the helpers before the
        // QApplication goes.
        TriggerMatchPool::shutdown();
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        // Ephemeral port (0) so parallel worktree runs never collide; read the
        // actual port back afterwards.
        mpServer->start(mLocalhost, 0);
        mPort = mpServer->serverPort();
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mHostname);
    }

    void cleanup()
    {
        delete mpServer;
        mpServer = nullptr;
        delete mudlet::self();
        deleteProfileDirectory(mHostname);
    }

    void benchTextPipeline()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));

        const double seconds = feedCorpusBestPass(host, kFeedPasses);
        mTextBestPassSeconds = seconds;
        // A silently-disconnected pipeline would report absurdly good numbers, so
        // prove data flowed: the console must hold thousands of lines rather than
        // just a login banner.
        const int bufferedLines = host->mainConsoleView()->buffer.getLastLineNumber();
        QVERIFY2(bufferedLines > 1000, qPrintable(qsl("console buffer only holds %1 lines - the pipeline did not process the corpus").arg(bufferedLines)));

        emitMetric("text_corpus_lines", static_cast<qint64>(mCorpusLines));
        emitMetric("text_corpus_bytes", mCorpusBytes);
        emitMetric("text_lines_per_sec", mCorpusLines / seconds);
        emitMetric("text_mb_per_sec", (mCorpusBytes / 1.0e6) / seconds);
        emitMetric("text_best_pass_ms", seconds * 1000.0);
    }

    // ISO 8859-1 has no lookup table, so every received byte takes the single-byte
    // branch of the decoder - unlike the default encoding, which never enters it.
    // Decoding the UTF-8 corpus as Latin-1 yields mojibake, which is irrelevant:
    // the byte count through that branch is what is being timed.
    void benchLatin1Decode()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));

        const auto result = host->mTelnet.setEncoding("ISO 8859-1", false);
        QVERIFY2(result.first, qPrintable(result.second));

        const double seconds = feedCorpusBestPass(host, kFeedPasses);
        const int bufferedLines = host->mainConsoleView()->buffer.getLastLineNumber();
        QVERIFY2(bufferedLines > 1000, qPrintable(qsl("console buffer only holds %1 lines - the pipeline did not process the corpus").arg(bufferedLines)));

        emitMetric("latin1_lines_per_sec", mCorpusLines / seconds);
        emitMetric("latin1_mb_per_sec", (mCorpusBytes / 1.0e6) / seconds);
        emitMetric("latin1_best_pass_ms", seconds * 1000.0);
    }

    // GMCP from the bytes to the gmcp table and its events, with no handler and
    // then with one gmcp.Char handler: the per-message cost the text pipeline
    // numbers never see.
    void benchGmcp_data()
    {
        QTest::addColumn<bool>("withHandler");
        QTest::newRow("bare") << false;
        QTest::newRow("handler") << true;
    }

    void benchGmcp()
    {
        QFETCH(bool, withHandler);
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));

        int messages = 0;
        qint64 bytes = 0;
        QByteArrayList reads = generateGmcpCorpus(kGmcpRounds, messages, bytes);
        TLuaInterpreter* lua = host->getLuaInterpreter();
        QVERIFY(lua->compileAndExecuteScript(qsl("benchGmcpEvents = 0")));
        if (withHandler) {
            QVERIFY(lua->compileAndExecuteScript(qsl("registerAnonymousEventHandler('gmcp.Char', function() benchGmcpEvents = benchGmcpEvents + 1 end)")));
        }

        double best = std::numeric_limits<double>::max();
        for (int pass = 0; pass < kFeedPasses; ++pass) {
            QElapsedTimer timer;
            timer.start();
            for (QByteArray& read : reads) {
                host->mTelnet.loopbackTest(read);
            }
            best = std::min(best, timer.nsecsElapsed() / 1.0e9);
        }

        // Proves the frames reached Lua whole: the last round's values, and the
        // UTF-8 inside the inventory, must be what the tables hold. The last
        // inventory is round 2990's, whose 4th item is the cafe.
        const int lastRound = kGmcpRounds - 1;
        QVERIFY(lua->compileAndExecuteScript(qsl("benchGmcpOk = (gmcp.Char.Vitals.hp == '%1' and gmcp.Room.Info.num == %2 and gmcp.Char.Items.List.items[60].name == 'a wooden shield' and "
                                                 "gmcp.Char.Items.List.items[4].name == 'a caf\\195\\169 au lait' and "
                                                 "gmcp.Comm.Channel.Text.text:find('round %3', 1, true) ~= nil) and 1 or 0")
                                                     .arg(4210 - lastRound % 900)
                                                     .arg(10000 + lastRound % 5000)
                                                     .arg(lastRound - lastRound % 3)));
        lua_State* L = lua->getLuaGlobalState();
        lua_getglobal(L, "benchGmcpOk");
        const int ok = static_cast<int>(lua_tointeger(L, -1));
        lua_getglobal(L, "benchGmcpEvents");
        const int events = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 2);
        QCOMPARE(ok, 1);
        if (withHandler) {
            const int charMessagesPerPass = kGmcpRounds + (kGmcpRounds + 9) / 10;
            QCOMPARE(events, charMessagesPerPass * kFeedPasses);
        }

        const char* prefix = withHandler ? "gmcp_handler" : "gmcp";
        emitMetric(qPrintable(qsl("%1_messages").arg(QLatin1String(prefix))), static_cast<qint64>(messages));
        emitMetric(qPrintable(qsl("%1_bytes").arg(QLatin1String(prefix))), bytes);
        emitMetric(qPrintable(qsl("%1_msgs_per_sec").arg(QLatin1String(prefix))), messages / best);
        emitMetric(qPrintable(qsl("%1_best_pass_ms").arg(QLatin1String(prefix))), best * 1000.0);
    }

    void benchCjkDecode_data()
    {
        QTest::addColumn<QByteArray>("encoding");
        QTest::addColumn<QString>("metric");
        QTest::addColumn<QStringList>("phrases");
        QTest::newRow("GBK") << QByteArray("GBK") << qsl("gbk")
                             << QStringList{qsl("你看到一只凶猛的老虎向你扑来"), qsl("店小二笑眯眯地递给你一碗热腾腾的面条"), qsl("北边是一条幽静的小路"), qsl("你的内力恢复了一些")};
        QTest::newRow("BIG5") << QByteArray("BIG5") << qsl("big5")
                              << QStringList{qsl("你看到一隻兇猛的老虎向你撲來"), qsl("店小二笑瞇瞇地遞給你一碗熱騰騰的麵條"), qsl("北邊是一條幽靜的小路"), qsl("你的內力恢復了一些")};
        QTest::newRow("EUC-KR") << QByteArray("EUC-KR") << qsl("euckr")
                                << QStringList{qsl("사나운 호랑이가 당신에게 달려듭니다"),
                                               qsl("주막 주인이 뜨거운 국수 한 그릇을 건넵니다"),
                                               qsl("북쪽으로 조용한 오솔길이 있습니다"),
                                               qsl("내공이 조금 회복되었습니다")};
        QTest::newRow("SHIFT_JIS") << QByteArray("SHIFT_JIS") << qsl("sjis")
                                   << QStringList{qsl("獰猛な虎があなたに飛びかかってきた"), qsl("宿屋の主人が熱いうどんを差し出した"), qsl("北には静かな小道が続いている"), qsl("気力が少し回復した")};
    }

    // Every CJK character goes through decodeMultibyteSequence(), which the
    // single-byte and UTF-8 benchmarks never reach.
    void benchCjkDecode()
    {
        QFETCH(QByteArray, encoding);
        QFETCH(QString, metric);
        QFETCH(QStringList, phrases);

        // TEncodingHelper falls back to Qt5Compat when Qt has no ICU, the decoder fallback this also times
        if (!TEncodingHelper::isEncodingAvailable(encoding)) {
            QSKIP(qPrintable(qsl("this Qt cannot encode %1 to build the corpus").arg(QString::fromLatin1(encoding))));
        }
        QVERIFY2(TEncodingHelper::canEncode(phrases.join(qsl("，")) + qsl("。[HP 0123456789/1000]"), encoding), "a corpus phrase is not representable in this encoding");
        std::mt19937 rng(0xC0FFEEu);
        auto pick = [&rng](int n) {
            return static_cast<int>(rng() % static_cast<unsigned>(n));
        };
        static constexpr int kCjkLines = 10000;
        QByteArray corpus;
        QString lastLine;
        for (int i = 0; i < kCjkLines; ++i) {
            // One pick per statement: the order arguments are evaluated in differs between compilers
            const QString& first = phrases.at(pick(phrases.size()));
            const QString& second = phrases.at(pick(phrases.size()));
            const int hp = pick(900) + 100;
            lastLine = qsl("%1，%2。[HP %3/1000]").arg(first, second).arg(hp);
            corpus += "\x1b[3";
            corpus += QByteArray::number(pick(7) + 1);
            corpus += 'm';
            corpus += TEncodingHelper::encode(lastLine, encoding);
            corpus += "\x1b[0m\r\n";
        }

        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));
        const auto result = host->mTelnet.setEncoding(encoding, false);
        QVERIFY2(result.first, qPrintable(result.second));

        double best = std::numeric_limits<double>::max();
        for (int i = 0; i < kFeedPasses; ++i) {
            QElapsedTimer timer;
            timer.start();
            host->mTelnet.loopbackTest(corpus);
            best = std::min(best, timer.nsecsElapsed() / 1.0e9);
        }
        TBuffer& buffer = host->mainConsoleView()->buffer;
        QCOMPARE(buffer.line(buffer.getLastLineNumber() - 1), lastLine);

        emitMetric(qPrintable(qsl("cjk_%1_lines_per_sec").arg(metric)), kCjkLines / best);
        emitMetric(qPrintable(qsl("cjk_%1_best_pass_ms").arg(metric)), best * 1000.0);
    }

    void benchUtf8Text_data()
    {
        QTest::addColumn<QString>("metric");
        QTest::addColumn<QStringList>("phrases");
        QTest::newRow("latin") << qsl("latin")
                               << QStringList{qsl("Le forgeron lève son marteau — « Revenez demain »"),
                                              qsl("Ein kühler Wind weht über den Marktplatz"),
                                              qsl("El niño señala la torre en ruinas"),
                                              qsl("You see a “café” sign hanging crookedly")};
        QTest::newRow("cyrillic") << qsl("cyrillic")
                                  << QStringList{qsl("Свирепый тигр бросается на вас"),
                                                 qsl("Трактирщик протягивает вам миску горячей лапши"),
                                                 qsl("На севере тихая тропинка"),
                                                 qsl("Ваша внутренняя сила немного восстановилась")};
        QTest::newRow("cjk") << qsl("cjk") << QStringList{qsl("你看到一只凶猛的老虎向你扑来"), qsl("店小二笑眯眯地递给你一碗热腾腾的面条"), qsl("北边是一条幽静的小路"), qsl("你的内力恢复了一些")};
    }

    // Lines a UTF-8 game sends in languages other than English. The latin and
    // cyrillic lines are past half the wrap width in QChars, so only their column
    // count tells whether they wrap; nearly every cjk line is under half, which
    // its QChar count alone settles.
    void benchUtf8Text()
    {
        QFETCH(QString, metric);
        QFETCH(QStringList, phrases);
        std::mt19937 rng(0xC0FFEEu);
        auto pick = [&rng](int n) {
            return static_cast<int>(rng() % static_cast<unsigned>(n));
        };
        static constexpr int kUtf8Lines = 10000;
        QByteArray corpus;
        for (int i = 0; i < kUtf8Lines; ++i) {
            // One pick per statement: the order arguments are evaluated in differs between compilers
            const QString& first = phrases.at(pick(phrases.size()));
            const QString& second = phrases.at(pick(phrases.size()));
            const int hp = pick(900) + 100;
            corpus += "\x1b[3";
            corpus += QByteArray::number(pick(7) + 1);
            corpus += 'm';
            corpus += qsl("%1, %2. [HP %3/1000]").arg(first, second).arg(hp).toUtf8();
            corpus += "\x1b[0m\r\n";
        }

        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));

        double best = std::numeric_limits<double>::max();
        for (int i = 0; i < kFeedPasses; ++i) {
            QElapsedTimer timer;
            timer.start();
            host->mTelnet.loopbackTest(corpus);
            best = std::min(best, timer.nsecsElapsed() / 1.0e9);
        }
        TBuffer& buffer = host->mainConsoleView()->buffer;
        QVERIFY2(buffer.getLastLineNumber() > kUtf8Lines, "the console buffer did not take the corpus");

        emitMetric(qPrintable(qsl("utf8_%1_lines_per_sec").arg(metric)), kUtf8Lines / best);
        emitMetric(qPrintable(qsl("utf8_%1_best_pass_ms").arg(metric)), best * 1000.0);
    }

    void benchTriggerEngine()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));

        bool triggersOk = true;
        const int triggerCount = installTriggerSet(host, triggersOk);
        QVERIFY2(triggerCount > 0, "no triggers were installed");
        QVERIFY2(triggersOk, "a trigger failed to compile, register or take its script");
        // trigger_overhead_ms subtracts the text pass, so the count reported has
        // to be the count actually running.
        const int rootTriggers = static_cast<int>(host->getTriggerUnit()->getTriggerRootNodeList().size());
        QVERIFY2(rootTriggers == triggerCount,
                 qPrintable(qsl("installed %1 root triggers but %2 are running - something else registered triggers on this profile").arg(triggerCount).arg(rootTriggers)));

        const quint64 prescansBefore = TriggerMatchPool::instance().prescanCount();
        const double seconds = feedCorpusBestPass(host, kFeedPasses);
        const quint64 prescans = TriggerMatchPool::instance().prescanCount() - prescansBefore;
        const int bufferedLines = host->mainConsoleView()->buffer.getLastLineNumber();
        QVERIFY2(bufferedLines > 1000, qPrintable(qsl("console buffer only holds %1 lines - the pipeline did not process the corpus").arg(bufferedLines)));

        // Untimed sentinel proving TriggerUnit consumes what the loopback path
        // feeds - a disconnected trigger engine would just flatter the timed numbers.
        auto* sentinel = new TTrigger(qsl("bench_sentinel"), {qsl("__bench_sentinel__")}, {REGEX_SUBSTRING}, false, host);
        sentinel->setIsFolder(false);
        sentinel->setTemporary(false);
        sentinel->setIsActive(true);
        QVERIFY(sentinel->registerTrigger());
        QVERIFY(sentinel->setScript(qsl("benchSentinelFired = true")));
        QVERIFY(sentinel->state());
        QByteArray probe{"__bench_sentinel__\r\n"};
        host->mTelnet.loopbackTest(probe);
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(benchSentinelFired)")), "sentinel trigger did not fire - the trigger engine is not seeing pipeline data");

        // Both arms of a churn measurement have to have churned the same amount,
        // or a cheaper number only means the root list stopped moving.
        if (!qgetenv("MUDLET_BENCH_CHURN").isEmpty()) {
            lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
            lua_getglobal(L, "__bench_churn_n");
            const qint64 churnFires = static_cast<qint64>(lua_tonumber(L, -1));
            lua_pop(L, 1);
            QVERIFY2(churnFires > 1000, "the churn trigger did not arm and kill anything - the measurement would compare two static indexes");
            emitMetric("churn_fires", churnFires);
        }

        emitMetric("trigger_count", static_cast<qint64>(triggerCount));
        // Whether the parallel prescan took part, so a sweep across its gates
        // can be read off the dump rather than inferred from the timings.
        emitMetric("prescan_workers", static_cast<qint64>(TriggerMatchPool::instance().workerCount()));
        emitMetric("trigger_prescans", static_cast<qint64>(prescans));
        emitMetric("trigger_lines_per_sec", mCorpusLines / seconds);
        emitMetric("trigger_mb_per_sec", (mCorpusBytes / 1.0e6) / seconds);
        emitMetric("trigger_best_pass_ms", seconds * 1000.0);
        if (mTextBestPassSeconds > 0.0) {
            // Trigger throughput includes the text-pipeline cost, which dilutes a
            // matcher-only regression ~4x; subtracting isolates it (valid because
            // both phases feed identical bytes).
            emitMetric("trigger_overhead_ms", (seconds - mTextBestPassSeconds) * 1000.0);
        }
    }

    void benchTriggerScript_data()
    {
        QTest::addColumn<QString>("metric");
        QTest::addColumn<QString>("script");
        QTest::addColumn<bool>("redLines");
        QTest::newRow("none") << qsl("none") << qsl("local _ = line") << false;
        QTest::newRow("highlight_line") << qsl("highlight_line") << qsl("selectString(line, 1) fg('red') resetFormat()") << true;
        QTest::newRow("restyle_line") << qsl("restyle_line") << qsl("selectCurrentLine() setFgColor(255, 0, 0) setBgColor(0, 0, 80) setBold(true) resetFormat()") << true;
        QTest::newRow("highlight_word") << qsl("highlight_word") << qsl("if selectString('you', 1) > -1 then fg('red') end resetFormat()") << false;
    }

    // One trigger that fires on every line and runs a script styling it, as
    // highlighting triggers do; "none" is the cost of firing it at all.
    void benchTriggerScript()
    {
        QFETCH(QString, metric);
        QFETCH(QString, script);
        QFETCH(bool, redLines);
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));
        auto* pT = new TTrigger(qsl("bench_script"), {qsl("^")}, {REGEX_PERL}, false, host);
        pT->setIsFolder(false);
        pT->setTemporary(false);
        pT->setIsActive(true);
        QVERIFY(pT->registerTrigger());
        QVERIFY(pT->setScript(script));
        QVERIFY(pT->state());
        const double seconds = feedCorpusBestPass(host, kFeedPasses);
        TBuffer& buffer = host->mainConsoleView()->buffer;
        const int bufferedLines = buffer.getLastLineNumber();
        QVERIFY2(bufferedLines > 1000, qPrintable(qsl("console buffer only holds %1 lines - the pipeline did not process the corpus").arg(bufferedLines)));
        // A script failing on every line would time only its error
        if (redLines) {
            const TLineFormat& lastLine = buffer.buffer.at(bufferedLines - 1);
            QVERIFY(!lastLine.empty());
            QCOMPARE(lastLine.back().foreground(), QColor(255, 0, 0));
        }
        emitMetric(qPrintable(qsl("script_%1_best_pass_ms").arg(metric)), seconds * 1000.0);
    }

    // VmHWM is process-wide and monotonic, so reading it after the feed phases
    // captures the true peak for the whole run.
    void benchPeakMemory()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));
        // Feed one pass so the peak still reflects pipeline work when this slot
        // runs on its own.
        feedCorpusBestPass(host, 1);
        // Skip the metric entirely when the read fails (non-Linux, or /proc
        // unavailable) rather than emitting a bogus -1 the compare script would
        // read as a real value.
        const qint64 peakRssKb = readPeakRssKb();
        if (peakRssKb >= 0) {
            emitMetric("peak_rss_kb", peakRssKb);
        }
    }

    // Must run after benchPeakMemory: VmHWM is process-wide and monotonic, so
    // the bare peak_rss_kb has to be read before any packaged profile exists.
    // defaults_peak_rss_kb is then the high-water mark including this pass, and
    // its excess over peak_rss_kb is what the packages cost.
    void benchDefaultPackages()
    {
        Host* host = startProfile(DefaultPackages::Install);
        QVERIFY(host);
        const int rootTriggers = static_cast<int>(host->getTriggerUnit()->getTriggerRootNodeList().size());
        // A trigger count would not catch a missing starter UI: the other default
        // packages register root folders of their own.
        QVERIFY2(host->mInstalledPackages.contains(qsl("mudlet-base-ui")),
                 "the starter UI is not installed, so this profile is not the one a new user gets and defaults_* "
                 "would describe something else entirely.");

        const double seconds = feedCorpusBestPass(host, kFeedPasses);
        const int bufferedLines = host->mainConsoleView()->buffer.getLastLineNumber();
        QVERIFY2(bufferedLines > 1000, qPrintable(qsl("console buffer only holds %1 lines - the pipeline did not process the corpus").arg(bufferedLines)));

        emitMetric("defaults_root_triggers", static_cast<qint64>(rootTriggers));
        emitMetric("defaults_text_lines_per_sec", mCorpusLines / seconds);
        emitMetric("defaults_text_best_pass_ms", seconds * 1000.0);
        const qint64 peakRssKb = readPeakRssKb();
        if (peakRssKb >= 0) {
            emitMetric("defaults_peak_rss_kb", peakRssKb);
        }
    }

    // Everything above measures how fast text gets INTO the buffer; this measures
    // how fast it gets back OUT onto the screen. render() runs paintEvent
    // synchronously, so the timing is the drawing code rather than a race with
    // Qt's paint coalescing.
    //
    // Declared last on purpose: its render target and the paint path's cached
    // screen buffers would otherwise land between peak_rss_kb and
    // defaults_peak_rss_kb, whose difference is what the default packages cost.
    void benchDisplay()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));

        // Real coloured, wide-glyph text to draw rather than blank rows.
        host->mTelnet.loopbackTest(mCorpus);
        const int bufferedLines = host->mainConsoleView()->buffer.getLastLineNumber();
        QVERIFY2(bufferedLines > 1000, qPrintable(qsl("console buffer only holds %1 lines - the pipeline did not process the corpus").arg(bufferedLines)));

        TTextEdit* pane = host->mainConsoleView()->mUpperPane;
        QVERIFY(pane);
        FullRedrawResult result;
        measureFullRedraws(pane, bufferedLines, result);
        QVERIFY2(!QTest::currentTestFailed(), "the full-redraw pass did not produce a usable measurement");
        const int rows = result.rows;
        const double best = result.bestPassSeconds;

        const double paintsPerSec = kDisplayPaints / best;
        emitMetric("display_paints_per_sec", paintsPerSec);
        emitMetric("display_paint_ms", (best / kDisplayPaints) * 1000.0);
        // The size of the drawn area, and so of the workload: both are invariants
        // the compare script refuses to look past, because a font or layout
        // difference between two builds means they did not draw the same thing.
        emitMetric("display_rows_per_paint", static_cast<qint64>(rows));
        emitMetric("display_cols_per_paint", static_cast<qint64>(result.columns));
        // Not the workload but the surface under it, and an invariant for the
        // same reason: every display timing below is paid per device pixel,
        // while every other invariant here is logical and so identical at any
        // scale factor. Without this a run at 1.0 and a run at 2.0 agree on
        // everything the script checks and disagree on every paint timing.
        emitMetric("display_device_pixel_ratio", pane->devicePixelRatioF());
        // Lines/s the display can sustain, directly comparable to text_lines_per_sec.
        emitMetric("display_lines_per_sec", paintsPerSec * rows);
    }

    void benchDisplayBlocks_data()
    {
        QTest::addColumn<QString>("shape");
        QTest::addColumn<int>("runLength");
        QTest::addColumn<bool>("blocks");
        // Each shape's letters row first: the blocks row reports its cost against it.
        // A color change on every cell is a picture drawn a cell at a time, such
        // as a logo in half blocks; long runs are walls and filled areas on a map.
        QTest::newRow("art letters") << qsl("art") << 1 << false;
        QTest::newRow("art blocks") << qsl("art") << 1 << true;
        QTest::newRow("solid letters") << qsl("solid") << kBlockSolidRunLength << false;
        QTest::newRow("solid blocks") << qsl("solid") << kBlockSolidRunLength << true;
    }

    // Block elements are filled as rectangles rather than drawn from the font,
    // which takes them out of the glyph cache's one-call-per-color batching.
    // Full redraws of a screen packed with them, against the same screen and
    // colors with letters in their place, show what that costs where it is
    // paid most.
    void benchDisplayBlocks()
    {
        QFETCH(QString, shape);
        QFETCH(int, runLength);
        QFETCH(bool, blocks);

        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));
        host->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap(\"main\", %1)").arg(kBlockWrapAt));
        QCOMPARE(host->mainConsoleView()->buffer.mWrapAt, kBlockWrapAt);

        QByteArray corpus = generateBlockCorpus(blocks, runLength);
        host->mTelnet.loopbackTest(corpus);
        TBuffer& buffer = host->mainConsoleView()->buffer;
        const int bufferedLines = buffer.getLastLineNumber();
        QVERIFY2(bufferedLines >= kBlockCorpusLines,
                 qPrintable(qsl("console buffer only holds %1 lines of the %2 fed").arg(bufferedLines).arg(kBlockCorpusLines)));
        // Decoded as UTF-8, or the screen holds replacement characters and the
        // block path is never taken
        const QString sample = buffer.line(bufferedLines / 2);
        QVERIFY2(!sample.isEmpty() && (!blocks || std::all_of(sample.cbegin(), sample.cend(), [](const QChar ch) { return ch.unicode() >= 0x2580 && ch.unicode() <= 0x259F; })),
                 qPrintable(qsl("a buffered line is not the %1 cells fed: \"%2\"").arg(blocks ? qsl("block") : qsl("letter"), sample.left(40))));

        TTextEdit* pane = host->mainConsoleView()->mUpperPane;
        QVERIFY(pane);
        FullRedrawResult result;
        measureFullRedraws(pane, bufferedLines, result);
        QVERIFY2(!QTest::currentTestFailed(), "the full-redraw pass did not produce a usable measurement");
        QVERIFY2(result.columns < kBlockLineCells, qPrintable(qsl("the pane is %1 columns wide, so its lines of %2 cells leave part of the screen empty").arg(result.columns).arg(kBlockLineCells)));

        const double paintMs = (result.bestPassSeconds / kDisplayPaints) * 1000.0;
        const QString kind = blocks ? qsl("blocks") : qsl("letters");
        emitMetric(qPrintable(qsl("display_%1_%2_paint_ms").arg(kind, shape)), paintMs);
        // Cells per paint: an invariant, as two builds that drew differently sized
        // screens did not do the same work.
        emitMetric(qPrintable(qsl("display_%1_%2_cells").arg(kind, shape)), static_cast<qint64>(result.rows) * result.columns);
        if (!blocks) {
            mLetterPaintMs.insert(shape, paintMs);
            return;
        }
        QVERIFY2(mLetterPaintMs.contains(shape), qPrintable(qsl("the %1 letters row has to run before its blocks row").arg(shape)));
        // Above 1.0 when a screen of blocks costs more to draw than the same screen of letters
        emitMetric(qPrintable(qsl("display_blocks_%1_cost_ratio").arg(shape)), paintMs / mLetterPaintMs.value(shape));
    }

    // benchDisplay() above measures the worst case, a full redraw every paint. A
    // console following a game does the opposite: one line arrives and the rest
    // of the screen is already drawn, which is what drawForeground()'s scroll
    // shortcut exists for. What this measures is how much per-paint cost SURVIVES
    // that shortcut - and specifically whether it scales with the pane's area
    // rather than with the one line that changed, which is what makes a game feel
    // slower in a maximised window than in a small one.
    void benchDisplayTail()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));

        host->mTelnet.loopbackTest(mCorpus);
        const int bufferedLines = host->mainConsoleView()->buffer.getLastLineNumber();
        QVERIFY2(bufferedLines > 1000, qPrintable(qsl("console buffer only holds %1 lines - the pipeline did not process the corpus").arg(bufferedLines)));

        TTextEdit* pane = host->mainConsoleView()->mUpperPane;
        QVERIFY(pane);

        TailResult small;
        measureTailPaints(pane, bufferedLines, kDisplayTailSmallWidth, kDisplayTailSmallHeight, small);
        QVERIFY2(!QTest::currentTestFailed(), "the small-window pass did not produce a usable measurement");

        TailResult large;
        measureTailPaints(pane, bufferedLines, kDisplayTailLargeWidth, kDisplayTailLargeHeight, large);
        QVERIFY2(!QTest::currentTestFailed(), "the large-window pass did not produce a usable measurement");

        // Without a real size difference between the two passes there is no ratio
        // worth reporting - the window refused to resize, and every number below
        // would read as a flat 1.0 whatever the paint path does.
        QVERIFY2(large.cells > small.cells * 2.0,
                 qPrintable(qsl("the large pane draws %1 cells against the small pane's %2, which is too close to compare - the main window did not take one of the two sizes")
                                    .arg(large.cells)
                                    .arg(small.cells)));

        emitMetric("display_tail_small_paint_ms", small.paintMs);
        emitMetric("display_tail_large_paint_ms", large.paintMs);
        emitMetric("display_tail_small_window_paint_ms", small.windowPaintMs);
        emitMetric("display_tail_large_window_paint_ms", large.windowPaintMs);
        // Cells drawn at each size: invariants, because two builds that drew
        // differently sized screens did not do the same work.
        emitMetric("display_tail_small_cells", static_cast<qint64>(small.cells));
        emitMetric("display_tail_large_cells", static_cast<qint64>(large.cells));
        // The headline pair. area_ratio is how much bigger the surface got;
        // cost_ratio is how much dearer one paint got with it. A paint path that
        // really only redraws the line that changed holds cost_ratio near 1.0
        // while area_ratio climbs.
        emitMetric("display_tail_area_ratio", large.cells / small.cells);
        emitMetric("display_tail_cost_ratio", large.paintMs / small.paintMs);
    }

    // The third way into drawForeground(), and the one nothing else here covers:
    // a partial repaint with no new text and no scroll, which is what a window
    // or a Geyser label dragged over the console leaves behind.
    //
    // Its guard on the cached screen is separate from the scroll shortcut's, and
    // when it rejects the cache the repaint falls through to that shortcut, which
    // reuses the cache and redraws only below the band - so the band is never
    // drawn and the paint gets FASTER. Issue #10341 was exactly that, and both benchmarks above
    // stayed flat through it - which is why this one exists. Reproducing it now
    // means reverting #10343 and running at a fractional QT_SCALE_FACTOR.
    void benchDisplayOverlay()
    {
        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));

        host->mTelnet.loopbackTest(mCorpus);
        const int bufferedLines = host->mainConsoleView()->buffer.getLastLineNumber();
        QVERIFY2(bufferedLines > 1000, qPrintable(qsl("console buffer only holds %1 lines - the pipeline did not process the corpus").arg(bufferedLines)));

        TTextEdit* pane = host->mainConsoleView()->mUpperPane;
        QVERIFY(pane);

        OverlayResult small;
        measureOverlayPaints(pane, bufferedLines, kDisplayTailSmallWidth, kDisplayTailSmallHeight, small);
        QVERIFY2(!QTest::currentTestFailed(), "the small-window pass did not produce a usable measurement");

        OverlayResult large;
        measureOverlayPaints(pane, bufferedLines, kDisplayTailLargeWidth, kDisplayTailLargeHeight, large);
        QVERIFY2(!QTest::currentTestFailed(), "the large-window pass did not produce a usable measurement");

        QVERIFY2(large.cells > small.cells * 2.0,
                 qPrintable(qsl("the large pane draws %1 cells against the small pane's %2, which is too close to compare - the main window did not take one of the two sizes")
                                    .arg(large.cells)
                                    .arg(small.cells)));

        emitMetric("display_overlay_small_paint_ms", small.paintMs);
        emitMetric("display_overlay_large_paint_ms", large.paintMs);
        emitMetric("display_overlay_small_cells", static_cast<qint64>(small.cells));
        emitMetric("display_overlay_large_cells", static_cast<qint64>(large.cells));
        emitMetric("display_overlay_area_ratio", large.cells / small.cells);
        emitMetric("display_overlay_cost_ratio", large.paintMs / small.paintMs);
        // 1 only when both windows really took the cached-screen blit, without
        // which the timings above are not merely noisy but inverted: the build
        // that lost the path is the faster-looking one.
        emitMetric("display_overlay_cache_reused", static_cast<qint64>((small.cacheReused && large.cacheReused) ? 1 : 0));
    }

    // A real package's triggers - both those in its XML and the temporary ones its
    // scripts make at load - against a corpus written for it, so the trigger
    // engine is timed on a system players run rather than on a synthetic set.
    // Opt-in: MUDLET_BENCH_PACKAGE names the package and
    // MUDLET_BENCH_PACKAGE_CORPUS the bytes to feed, split into one read per
    // IAC GA the way a game sends a prompt-terminated packet.
    void benchPackage()
    {
        const QString packagePath = qEnvironmentVariable("MUDLET_BENCH_PACKAGE");
        const QString corpusPath = qEnvironmentVariable("MUDLET_BENCH_PACKAGE_CORPUS");
        if (packagePath.isEmpty() || corpusPath.isEmpty()) {
            QSKIP("set MUDLET_BENCH_PACKAGE and MUDLET_BENCH_PACKAGE_CORPUS to time a package's triggers");
        }
        QFile corpusFile(corpusPath);
        QVERIFY2(corpusFile.open(QIODevice::ReadOnly), qPrintable(qsl("cannot read %1").arg(corpusPath)));
        const QByteArray corpus = corpusFile.readAll();
        QVERIFY2(!corpus.isEmpty(), qPrintable(qsl("%1 is empty").arg(corpusPath)));
        QByteArrayList packets;
        const QByteArray goAhead("\xff\xf9");
        qsizetype start = 0;
        while (start < corpus.size()) {
            const qsizetype ga = corpus.indexOf(goAhead, start);
            const qsizetype end = ga < 0 ? corpus.size() : ga + goAhead.size();
            packets << corpus.mid(start, end - start);
            start = end;
        }
        // One packet would be the flood path, the opposite of what a prompt-driven game sends
        QVERIFY2(packets.size() > 1, "the corpus has no IAC GA to split it into packets at");
        const int corpusLines = static_cast<int>(corpus.count('\n'));

        Host* host = startProfile();
        QVERIFY(host);
        QVERIFY(noTriggersAreRunningYet(host));

        auto feedBestPass = [&](int passes) {
            double best = std::numeric_limits<double>::max();
            for (int i = 0; i < passes; ++i) {
                QElapsedTimer timer;
                timer.start();
                for (QByteArray packet : packets) {
                    host->mTelnet.loopbackTest(packet);
                }
                best = std::min(best, timer.nsecsElapsed() / 1.0e9);
            }
            return best;
        };

        const double textSeconds = feedBestPass(kFeedPasses);

        const auto [installed, message] = host->installPackage(packagePath, enums::PackageModuleType::Package, true);
        QVERIFY2(installed, qPrintable(message));
        // sysInstall and sysInstallPackage are queued for a later turn of the event loop, and the
        // package's handlers for them may make triggers of their own; zero timers run in queue order
        bool installEventsRaised = false;
        QTimer::singleShot(0ms, host, [&installEventsRaised] {
            installEventsRaised = true;
        });
        QTRY_VERIFY(installEventsRaised);
        // The install also queues a profile save, which would otherwise write through the timed passes
        host->waitForProfileSave();
        const auto [report, total, patterns, temporary, active, activePatterns] = host->getTriggerUnit()->assembleReport();
        Q_UNUSED(report)
        QVERIFY2(temporary > 0, "the package made no temporary triggers - its scripts did not run, so only half of it would be timed");
        QVERIFY2(activePatterns > 0, "none of the package's triggers is active, so nothing would be matched");

        const double triggerSeconds = feedBestPass(kFeedPasses);
        TBuffer& buffer = host->mainConsoleView()->buffer;
        const int bufferedLines = buffer.getLastLineNumber();
        // A full scrollback drops a batch of its oldest lines, so a longer capture cannot all stay in it
        const int expectedLines = std::min(corpusLines, buffer.mLinesLimit - buffer.mBatchDeleteSize);
        QVERIFY2(bufferedLines >= expectedLines, qPrintable(qsl("console buffer only holds %1 lines - the pipeline did not process the corpus").arg(bufferedLines)));

        emitMetric("pkg_corpus_lines", static_cast<qint64>(corpusLines));
        emitMetric("pkg_corpus_packets", static_cast<qint64>(packets.size()));
        emitMetric("pkg_triggers_total", static_cast<qint64>(total));
        emitMetric("pkg_triggers_temporary", static_cast<qint64>(temporary));
        emitMetric("pkg_triggers_active", static_cast<qint64>(active));
        emitMetric("pkg_patterns_total", static_cast<qint64>(patterns));
        emitMetric("pkg_text_best_pass_ms", textSeconds * 1000.0);
        emitMetric("pkg_trigger_best_pass_ms", triggerSeconds * 1000.0);
        emitMetric("pkg_trigger_overhead_ms", (triggerSeconds - textSeconds) * 1000.0);
    }

private:
    enum class DefaultPackages { Skip, Install };

    struct OverlayResult
    {
        double paintMs = 0.0;
        double cells = 0.0;
        int rows = 0;
        bool cacheReused = false;
    };

    // Whether a partial repaint really took drawForeground()'s cached-screen
    // blit, observed rather than recomputed: a copy of the guard would go on
    // agreeing with itself long after the guard it was copied from started
    // rejecting the cache.
    //
    // Reusing the cache is not on its own the answer, because the scroll
    // shortcut below it reuses the same cached screen and is what a build with
    // a broken guard falls through to. Only the wanted path paints into
    // mRenderBuffer, so it alone leaves the mark in the band redrawn there,
    // while the cache keeps both of its marks.
    bool overlayPaintReusedCache(TTextEdit* pane, QPixmap& target, const QRect& band)
    {
        const QColor outsideMark(0, 255, 0);
        const QColor insideMark(0, 0, 255);
        const int insideRow = band.top() / pane->mFontHeight;
        markCacheRow(pane, 0, outsideMark);
        markCacheRow(pane, insideRow, insideMark);
        // Otherwise a path that never touches it would leave an earlier probe's
        // answer there to be read back.
        pane->mRenderBuffer = QImage();
        pane->render(&target, QPoint(), QRegion(band));

        const QImage painted = pane->mRenderBuffer.copy();
        const QImage cached = pane->cachedScreen().copy();
        const int insideTop = qRound(insideRow * pane->mFontHeight * pane->devicePixelRatioF());
        const double insideMarkLeft = markedFraction(painted, insideTop, insideMark);
        const bool cacheLeftAlone = markedFraction(cached, 0, outsideMark) > 0.9 && markedFraction(cached, insideTop, insideMark) > 0.9;
        const bool bandWasRedrawn = insideMarkLeft >= 0.0 && insideMarkLeft < 0.1;
        return cacheLeftAlone && bandWasRedrawn;
    }

    static void markCacheRow(TTextEdit* pane, const int row, const QColor& colour)
    {
        QImage screen = pane->cachedScreen();
        QPainter mark(&screen);
        mark.setCompositionMode(QPainter::CompositionMode_Source);
        mark.fillRect(QRect(0, row * pane->mFontHeight, pane->width(), pane->mFontHeight), colour);
    }

    // Share of a marked row still carrying its colour, or -1.0 if the row could
    // not be read - which the caller has to treat as a failure, since "no mark
    // found" is one of the two answers it is asking for. Sampled a few device
    // rows below the top edge, which keeps the reading clear of the neighbouring
    // row whatever the device pixel ratio rounded the boundary to.
    static double markedFraction(const QImage& image, const int deviceTop, const QColor& colour)
    {
        if (image.isNull() || deviceTop < 0 || deviceTop + 6 >= image.height() || image.width() < 8) {
            return -1.0;
        }
        const QRgb wanted = colour.rgb() | 0xff000000u;
        int hits = 0;
        int seen = 0;
        for (int y = deviceTop + 2; y < deviceTop + 6; ++y) {
            for (int x = 0; x < image.width(); x += 8) {
                ++seen;
                if ((image.pixel(x, y) | 0xff000000u) == wanted) {
                    ++hits;
                }
            }
        }
        return seen ? static_cast<double>(hits) / seen : -1.0;
    }

    struct FullRedrawResult
    {
        double bestPassSeconds = 0.0;
        int rows = 0;
        int columns = 0;
    };

    // The fastest of kDisplayPasses passes of kDisplayPaints full redraws of the
    // pane, each scrolled more than a screenful from the last.
    void measureFullRedraws(TTextEdit* pane, const int bufferedLines, FullRedrawResult& result)
    {
        // Sized through the main window rather than the pane: TTextEdit takes its
        // row count from its VISIBLE region, so a pane resized on its own stays
        // clipped by its unchanged parents and quietly redraws a fraction of
        // itself at a flattering speed.
        mudlet::self()->resize(kDisplayWindowWidth, kDisplayWindowHeight);

        QVERIFY2(pane->visibleRegion().boundingRect().height() >= pane->height(),
                 qPrintable(qsl("the display pane is %1px tall but only %2px of it are unclipped, so this would time a partial redraw")
                                    .arg(pane->height())
                                    .arg(pane->visibleRegion().boundingRect().height())));
        const int rows = pane->getScreenHeight();
        QVERIFY2(rows > 1, qPrintable(qsl("the display pane draws %1 rows, which is too few to describe a console").arg(rows)));

        // scrollTo(line) draws the rows ending just ABOVE line, so `rows` is the
        // first argument that fills the pane. Advancing by more than one screenful
        // per paint keeps drawForeground()'s scroll shortcut from serving any
        // part of a frame from the previous one, so every paint is a full redraw.
        const int stride = rows + 1;
        const int span = std::max(1, bufferedLines - rows);

        QPixmap target(pane->size());
        target.fill(Qt::magenta);
        // Rendered at the position the timed loop starts from, so what is proven
        // here is a frame the loop actually draws.
        pane->scrollTo(rows);
        pane->render(&target);
        // Proves text really reaches the pixmap, and keeps first-paint costs -
        // glyph caches, the pane's own cached screen - out of the timed passes.
        QVERIFY2(frameHasContent(target.toImage()), "the rendered frame is a single flat colour - nothing was drawn, so the timings below would describe an empty widget");

        // drawForeground() only skips its scroll shortcut while the scroll
        // between two paints exceeds the rows on screen, and imageTopLine() is the
        // very offset it differences to decide that. Prove the stride clears it:
        // otherwise most of each frame is served from the previous one and the
        // timings describe a partial redraw, several times too fast, with every
        // other assertion here still passing.
        const int firstTop = pane->imageTopLine();
        pane->scrollTo(rows + stride);
        const int steppedTop = pane->imageTopLine();
        QVERIFY2(qAbs(steppedTop - firstTop) > rows,
                 qPrintable(qsl("a %1-line stride moves the top line by %2 on a %3-row screen, so consecutive paints would share cached rows").arg(stride).arg(qAbs(steppedTop - firstTop)).arg(rows)));

        double best = std::numeric_limits<double>::max();
        for (int pass = 0; pass < kDisplayPasses; ++pass) {
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < kDisplayPaints; ++i) {
                pane->scrollTo(rows + (i * stride) % span);
                pane->render(&target);
            }
            best = std::min(best, timer.nsecsElapsed() / 1.0e9);
        }
        result.bestPassSeconds = best;
        result.rows = rows;
        result.columns = pane->getColumnCount();
    }

    // kBlockCorpusLines lines of kBlockLineCells cells, each a block element or, for
    // the control, a letter, in 256-color pairs that change every runLength
    // cells. Both kinds come from one random sequence, so they share every color.
    static QByteArray generateBlockCorpus(const bool blocks, const int runLength)
    {
        // U+2580, 2584, 2588, 258C, 2590, 2596, 2599, 259A, 259D, 259E and 259F in UTF-8
        static const char* const blockElements[] = {"\xe2\x96\x80",
                                                    "\xe2\x96\x84",
                                                    "\xe2\x96\x88",
                                                    "\xe2\x96\x8c",
                                                    "\xe2\x96\x90",
                                                    "\xe2\x96\x96",
                                                    "\xe2\x96\x99",
                                                    "\xe2\x96\x9a",
                                                    "\xe2\x96\x9d",
                                                    "\xe2\x96\x9e",
                                                    "\xe2\x96\x9f"};
        constexpr int kinds = static_cast<int>(std::size(blockElements));
        std::mt19937 rng(0xB10C5u);
        auto pick = [&rng](int n) {
            return static_cast<int>(rng() % static_cast<unsigned>(n));
        };
        QByteArray out;
        for (int line = 0; line < kBlockCorpusLines; ++line) {
            for (int cell = 0; cell < kBlockLineCells; ++cell) {
                if (cell % runLength == 0) {
                    const int foreground = pick(256);
                    // Never the foreground's own color, or half of every block would vanish
                    const int background = (foreground + 1 + pick(255)) % 256;
                    out += "\x1b[38;5;" + QByteArray::number(foreground) + "m\x1b[48;5;" + QByteArray::number(background) + 'm';
                }
                const int kind = pick(kinds);
                out += blocks ? QByteArray(blockElements[kind]) : QByteArray(1, static_cast<char>('A' + kind));
            }
            out += "\x1b[0m\r\n";
        }
        return out;
    }

    struct TailResult
    {
        double paintMs = 0.0;
        double windowPaintMs = 0.0;
        // Character cells on screen. Proportional to the painted pixel area, and
        // unlike a pixel count it does not move with the platform's font metrics.
        double cells = 0.0;
        int rows = 0;
    };

    // One line of new text per paint at a given window size, which is the shape
    // of a console following a game rather than one being scrolled through.
    // Fills `result` rather than returning it so that the QVERIFY macros - which
    // expand to a bare `return` - can be used here at all; the caller checks
    // QTest::currentTestFailed() afterwards.
    void measureTailPaints(TTextEdit* pane, const int bufferedLines, const int windowWidth, const int windowHeight, TailResult& result)
    {
        // Sized through the main window for the reason benchDisplay() gives: a
        // pane resized on its own stays clipped by its unchanged parents.
        mudlet::self()->resize(windowWidth, windowHeight);
        // Outside every timed region below. It has to run for the resize to reach
        // the pane at all, and it is also the only thing that can fire the
        // scroll-stopped timer, whose slot forces a full redraw.
        qApp->processEvents();

        result.rows = pane->getScreenHeight();
        QVERIFY2(result.rows > 1, qPrintable(qsl("the display pane draws %1 rows, which is too few to describe a console").arg(result.rows)));
        result.cells = static_cast<double>(result.rows) * pane->getColumnCount();

        // Far enough into the buffer that imageTopLine() clears the threshold
        // below which drawForeground() gives up on the scroll shortcut, and with
        // room for every paint of every pass to land on real text.
        const int firstLine = result.rows + 16;
        QVERIFY2(bufferedLines > firstLine + kDisplayTailPaints,
                 qPrintable(qsl("%1 buffered lines cannot feed %2 single-line paints below a %3-row screen").arg(bufferedLines).arg(kDisplayTailPaints).arg(result.rows)));

        QPixmap target(pane->size());
        target.fill(Qt::magenta);

        // Two warm-up paints, not one: the first leaves tail mode and is drawn
        // under the forced full redraw that transition asks for, and only the
        // second establishes the last-rendered offset that the scroll shortcut
        // differences against.
        pane->scrollTo(firstLine);
        pane->render(&target);
        pane->scrollTo(firstLine + 1);
        pane->render(&target);
        QVERIFY2(frameHasContent(target.toImage()), "the rendered frame is a single flat colour - nothing was drawn, so the timings below would describe an empty widget");

        // The shortcut only runs while consecutive paints scroll by less than a
        // screenful, and imageTopLine() is the offset it differences to decide
        // that. Prove a one-line step really moves it by one line: if it did not,
        // this would quietly time full redraws and measure benchDisplay() again.
        const int beforeTop = pane->imageTopLine();
        pane->scrollTo(firstLine + 2);
        const int afterTop = pane->imageTopLine();
        QVERIFY2(afterTop - beforeTop == 1, qPrintable(qsl("a one-line scroll moved the top line by %1, so these paints would not be the incremental ones this measures").arg(afterTop - beforeTop)));
        QVERIFY2(beforeTop > 10, qPrintable(qsl("the top line is %1, close enough to the start of the buffer that drawForeground() forces full redraws").arg(beforeTop)));

        double best = std::numeric_limits<double>::max();
        for (int pass = 0; pass < kDisplayPasses; ++pass) {
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < kDisplayTailPaints; ++i) {
                pane->scrollTo(firstLine + i);
                pane->render(&target);
            }
            best = std::min(best, timer.nsecsElapsed() / 1.0e9);
        }
        result.paintMs = (best / kDisplayTailPaints) * 1000.0;

        // The same paints made the way the application makes them, through the
        // window, where Qt also repaints whatever lies beneath the pane that the
        // pane does not cover itself. render() only ever draws the pane.
        QVERIFY2(pane->isVisible(), "the display pane is not on screen, so repainting it through the window would draw nothing");
        best = std::numeric_limits<double>::max();
        for (int pass = 0; pass < kDisplayPasses; ++pass) {
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < kDisplayTailPaints; ++i) {
                pane->scrollTo(firstLine + i);
                pane->repaint();
            }
            best = std::min(best, timer.nsecsElapsed() / 1.0e9);
        }
        result.windowPaintMs = (best / kDisplayTailPaints) * 1000.0;
    }

    // Fills `result` for the reason measureTailPaints() gives.
    void measureOverlayPaints(TTextEdit* pane, const int bufferedLines, const int windowWidth, const int windowHeight, OverlayResult& result)
    {
        mudlet::self()->resize(windowWidth, windowHeight);
        qApp->processEvents();

        result.rows = pane->getScreenHeight();
        QVERIFY2(result.rows > kDisplayOverlayBandRows * 3,
                 qPrintable(qsl("the display pane draws %1 rows, too few to hold a %2-row band with screen either side of it").arg(result.rows).arg(kDisplayOverlayBandRows)));
        result.cells = static_cast<double>(result.rows) * pane->getColumnCount();

        const int firstLine = result.rows + 16;
        QVERIFY2(bufferedLines > firstLine + result.rows, qPrintable(qsl("%1 buffered lines cannot fill a %2-row screen that far into the buffer").arg(bufferedLines).arg(result.rows)));

        QPixmap target(pane->size());
        target.fill(Qt::magenta);

        // A full paint first: it is what leaves a complete screen in the cache
        // for the partial paints below to have something to reuse.
        pane->scrollTo(firstLine);
        pane->render(&target);
        QVERIFY2(frameHasContent(target.toImage()), "the rendered frame is a single flat colour - nothing was drawn, so the timings below would describe an empty widget");
        QVERIFY2(pane->imageTopLine() > 0, "the screen is at the very start of the buffer, where drawForeground() refuses the cached-screen blit outright");

        const QRect band(0, (result.rows / 3) * pane->mFontHeight, pane->width(), kDisplayOverlayBandRows * pane->mFontHeight);
        QVERIFY2(band.height() < pane->rect().height(), "the band covers the whole pane, so these would be full repaints rather than the partial ones this measures");
        QVERIFY2(band.top() >= pane->mFontHeight, "the band starts at the top row, leaving no row above it for the probe below to mark");
        // Any of these makes drawForeground() paint the cache itself instead of
        // the scratch buffer, leaving the probe reading whatever the scratch
        // held rather than what was just painted - reporting 0 for a
        // reason that has nothing to do with the paint path. The first two also
        // widen the redraw to the whole screen below the band, so the timings
        // would stop describing a band at all.
        QVERIFY2(!pane->mMouseTracking && !pane->mForceUpdate && pane->mDirtyFirstLine < 0,
                 "a drag, a forced redraw or a pending dirty line is in progress, so this would measure a wider repaint than the band and read the wrong buffer back");
        // The probe marks the cache and reads the band back out of the buffer, so
        // a cache too small to carry the marks would report them missing - the
        // same answer as a rejected cache, arrived at for an unrelated reason.
        QVERIFY2(pane->cachedScreen().height() >= qRound(band.bottom() * pane->devicePixelRatioF()),
                 "the cached screen is too small to mark, so the probe could not tell a rejected cache from an unreadable one");

        double best = std::numeric_limits<double>::max();
        for (int pass = 0; pass < kDisplayPasses; ++pass) {
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < kDisplayOverlayPaints; ++i) {
                pane->render(&target, QPoint(), QRegion(band));
            }
            best = std::min(best, timer.nsecsElapsed() / 1.0e9);
        }
        result.paintMs = (best / kDisplayOverlayPaints) * 1000.0;

        // Last, because it leaves marks in the cache: nothing is timed after it.
        result.cacheReused = overlayPaintReusedCache(pane, target, band);
        if (!result.cacheReused) {
            qWarning("%s",
                     qPrintable(qsl("the %1x%2 window's repaints did not reuse the cached screen, so the overlay timings from it describe a paint that skipped the band rather than one that drew it")
                                        .arg(windowWidth)
                                        .arg(windowHeight)));
        }
    }

    // Called before the benchmark installs any of its own, so anything running
    // came from elsewhere and would be timed as pipeline cost.
    bool noTriggersAreRunningYet(Host* host)
    {
        const size_t rootTriggers = host->getTriggerUnit()->getTriggerRootNodeList().size();
        if (rootTriggers == 0) {
            return true;
        }
        qWarning("%s",
                 qPrintable(qsl("%1 root triggers are running on a profile that should have none - a package or a "
                                "leftover profile is being measured as pipeline cost")
                                    .arg(rootTriggers)));
        return false;
    }

    // Mirrors the profile-creation helper the other functional tests use.
    Host* startProfile(DefaultPackages defaultPackages = DefaultPackages::Skip)
    {
        mudlet::self()->mSkipDefaultPackageInstall = (defaultPackages == DefaultPackages::Skip);
        const QString port = QString::number(mPort);
        Host* host = TestProfile::create(mHostname, mLocalhost, port);
        if (!host) {
            qWarning("No active host");
            return nullptr;
        }
        if (!TestProfile::waitForConnection(host)) {
            qWarning("Could not connect to the stub");
            return nullptr;
        }
        if (mWrapAt > 0) {
            host->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap(\"main\", %1)").arg(mWrapAt));
            if (host->mainConsoleView()->buffer.mWrapAt != mWrapAt) {
                qWarning("MUDLET_BENCH_WRAP_AT did not take effect");
                return nullptr;
            }
        } else if (host->mainConsoleView()->buffer.mWrapAt != kProfileWrapAt) {
            qWarning("The main console does not wrap at kProfileWrapAt, which MUDLET_BENCH_WRAP_AT relies on");
            return nullptr;
        }
        return host;
    }

    void deleteProfileDirectory(const QString& profileName) { TestProfile::removeProfileDirectory(profileName); }
};

static void initializeQRCResources()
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

#include "PipelineBenchmark.moc"
QTEST_MAIN(PipelineBenchmark)

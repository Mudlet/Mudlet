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

#include <QAccessible>
#include <QAccessibleAnnouncementEvent>
#include <QFileInfo>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "TAccessibleTextEdit.h"
#include "TBuffer.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// TBuffer::wrapLine() rebuilds every line from its start line to the end of the
// buffer, and its callers rely on more than the text coming back out intact:
// the count it returns positions the user cursor and the repaint range, and the
// timestamps and prompt flags it carries over decide what the timestamp column
// and TConsole::printCommand() do next. These lock all of that down, along with
// the one thing about the server-wrap flush that a spec cannot sample in time:
// that the line it commits is painted rather than appended, and that
// deleteLines() keeps those per-line lists and wrap markers in step.
class WrapLineRewrapTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mHostname = qsl("Test-WrapLineRewrap");
    QString mPort; // assigned the stub's actual loopback port in init()
    const QString mLocalhost = qsl("localhost");
    const QString mMiniConsole = qsl("rewrapTest");
    // U+6F22 U+5B57 - East Asian Wide, so two columns are needed per glyph
    const QString mWideText = QString(QChar(0x6F22)) + QChar(0x5B57);

    class AnnouncementRecorder
    {
    public:
        AnnouncementRecorder()
        : mWasActive(QAccessible::isActive())
        , mpPrevious(QAccessible::installUpdateHandler(record))
        {
            QAccessible::setActive(true);
            heard().clear();
        }
        ~AnnouncementRecorder()
        {
            QAccessible::installUpdateHandler(mpPrevious);
            QAccessible::setActive(mWasActive);
        }
        static QStringList& heard()
        {
            static QStringList messages;
            return messages;
        }

    private:
        static void record(QAccessibleEvent* event)
        {
            if (event->type() == QAccessible::Announcement && event->object() == mudlet::self()) {
                heard().append(static_cast<QAccessibleAnnouncementEvent*>(event)->message());
            }
        }
        const bool mWasActive;
        const QAccessible::UpdateHandler mpPrevious;
    };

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

    void cleanup()
    {
        const QString profilePath = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        deleteDirectory(profilePath);
    }

    // The count is not "lines added": it is every line in the rewrapped range
    // bar one, whether that line was split or not. TConsoleModel::insertLink() moves
    // the user cursor down by it, so a line that needed no wrapping still has
    // to be counted.
    void test_rewrapCountsEveryLineInItsRange()
    {
        auto* console = consoleWithWrapWidth(200);
        QVERIFY(console);
        echo(qsl("first line\\n"));
        echo(qsl("second line\\n"));
        echo(qsl("third line\\n"));

        // three lines of text plus the empty one the buffer keeps ready
        QCOMPARE(console->buffer.lineBuffer.size(), 4);
        QVERIFY(console->buffer.lineBuffer.constLast().isEmpty());
        QCOMPARE(console->buffer.wrapLine(0, 200, 0, 0), 3);
        QCOMPARE(joinedText(console), qsl("first linesecond linethird line"));

        // and again with text in that last line, so the range ends on a line
        // that needs no wrapping either
        echo(qsl("fourth line"));
        QVERIFY(!console->buffer.lineBuffer.constLast().isEmpty());
        QCOMPARE(console->buffer.wrapLine(0, 200, 0, 0), 3);
        QCOMPARE(joinedText(console), qsl("first linesecond linethird linefourth line"));
    }

    void test_silentEchoPreservesMarksAndFollowingEcho_data()
    {
        QTest::addColumn<bool>("inTrigger");
        QTest::addColumn<QString>("silentOutput");
        QTest::newRow("ordinary") << false << qsl("silentEcho('hidden text')");
        QTest::newRow("trigger") << true << qsl("silentEcho('hidden text')");
        QTest::newRow("colour-ordinary") << false << qsl("silentCecho('<red:blue><b>hidden</b><green> text<reset>')");
        QTest::newRow("colour-trigger") << true << qsl("silentCecho('<red:blue><b>hidden</b><green> text<reset>')");
        QTest::newRow("decimal-ordinary") << false << qsl("silentDecho('<255,0,0:0,0,255><b>hidden</b><0,255,0> text<r>')");
        QTest::newRow("decimal-trigger") << true << qsl("silentDecho('<255,0,0:0,0,255><b>hidden</b><0,255,0> text<r>')");
        QTest::newRow("hex-ordinary") << false << qsl("silentHecho('#ff0000,0000ff#bhidden#/b#00ff00 text#r')");
        QTest::newRow("hex-trigger") << true << qsl("silentHecho('#ff0000,0000ff#bhidden#/b#00ff00 text#r')");
        QTest::newRow("set-silenced") << false << qsl("setSilenced(true); echo('hidden'); cecho('<green> text'); setSilenced(false)");
        QTest::newRow("set-silenced-trigger") << true << qsl("setSilenced(true); echo('hidden'); cecho('<green> text'); setSilenced(false)");
    }

    void test_silentEchoPreservesMarksAndFollowingEcho()
    {
        QFETCH(bool, inTrigger);
        QFETCH(QString, silentOutput);
        auto* host = startOfflineProfile();
        QVERIFY(host);
        auto& buffer = host->mainConsoleModel().buffer;
        buffer.clear();
        QString printedSilenced;
        QString printedAudible;
        QObject receiver;
        connect(&host->mainConsoleModel().mNotifier, &TConsoleModelNotifier::textPrinted, &receiver, [&](const QString& text, const TLineFormat& format, bool) {
            QCOMPARE(format.size(), static_cast<TLineFormat::size_type>(text.size()));
            for (qsizetype i = 0; i < text.size(); ++i) {
                if (text.at(i) != QChar::LineFeed) {
                    (format.at(i).isSilenced() ? printedSilenced : printedAudible).append(text.at(i));
                }
            }
        });
        const QString output = qsl("setFgColor(170, 0, 0); %1; echo('audible text\\n')").arg(silentOutput);
        const QString script = inTrigger ? qsl("tempExactMatchTrigger('source', function() %1 end); feedTriggers('source\\n')").arg(output) : output;
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(script));
        QCOMPARE(printedSilenced, qsl("hidden text"));
        QCOMPARE(printedAudible, qsl("audible text"));
        compareSilencedText(buffer, qsl("hidden text"), inTrigger ? qsl("sourceaudible text") : qsl("audible text"), true);
        buffer.wrapLine(0, 5, 0, 0);
        compareSilencedText(buffer, qsl("hiddentext"), inTrigger ? qsl("sourceaudibletext") : qsl("audibletext"));
        QVERIFY(!host->mainConsoleModel().mFormatCurrent.isSilenced());
    }

    void test_mudletsOwnMessagesStayAudibleWhileSilenced()
    {
        auto* host = startOfflineProfile();
        QVERIFY(host);
        auto& buffer = host->mainConsoleModel().buffer;
        buffer.clear();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setSilenced(true)")));
        auto restore = qScopeGuard([host]() {
            host->getLuaInterpreter()->compileAndExecuteScript(qsl("setSilenced(false)"));
        });
        host->printToMainConsole(qsl("caption\n"));
        host->printToMainConsole(qsl("error\n"), Qt::red, Qt::black);
        compareSilencedText(buffer, QString(), qsl("captionerror"));
    }

    void test_silentOutputIsNotAnnounced_data()
    {
        QTest::addColumn<bool>("inTrigger");
        QTest::addColumn<QString>("action");
        QTest::addColumn<QStringList>("expected");
        const QString longText = qsl("w01 w02 w03 w04 w05 w06 w07 w08 w09 w10 w11 w12 w13 w14 w15 w16 w17 w18 w19 w20 w21 w22 w23 w24 w25\\n");
        const QStringList nothing;
        const QStringList triggerLine{qsl("the orc attacks you")};
        QTest::newRow("cmd-echo") << false << qsl("echo('alpha beta\\n')") << QStringList{qsl("alpha beta")};
        QTest::newRow("trig-echo") << true << qsl("echo(' orc attacks')") << QStringList{qsl("the orc attacks you orc attacks")};
        const QList<std::pair<QString, QString>> writers{{qsl("silentEcho"), qsl("silentEcho('%1')")},
                                                         {qsl("silentCecho"), qsl("silentCecho('<red>%1<reset>')")},
                                                         {qsl("silentDecho"), qsl("silentDecho('<255,0,0>%1<r>')")},
                                                         {qsl("silentHecho"), qsl("silentHecho('#ff0000%1#r')")},
                                                         {qsl("setSilenced"), qsl("setSilenced(true); cecho('<red>%1'); setSilenced(false)")}};
        for (const auto& [name, writer] : writers) {
            for (const bool trig : {false, true}) {
                const char* context = trig ? "trig" : "cmd";
                const QStringList silent = trig ? triggerLine : nothing;
                QTest::newRow(qPrintable(qsl("%1-%2-no-newline").arg(context, name))) << trig << writer.arg(qsl("alpha beta")) << silent;
                QTest::newRow(qPrintable(qsl("%1-%2-newline").arg(context, name))) << trig << writer.arg(qsl("alpha beta\\n")) << silent;
                QTest::newRow(qPrintable(qsl("%1-%2-multi-line").arg(context, name))) << trig << writer.arg(qsl("line one\\nline two\\nline three\\n")) << silent;
                QTest::newRow(qPrintable(qsl("%1-%2-wrapped").arg(context, name))) << trig << writer.arg(longText) << silent;
                QTest::newRow(qPrintable(qsl("%1-%2-shares-words").arg(context, name))) << trig << writer.arg(qsl(" orc attacks\\n")) << silent;
                QTest::newRow(qPrintable(qsl("%1-%2-after-echo").arg(context, name)))
                        << trig << qsl("echo('audible part '); %1").arg(writer.arg(qsl("silent part\\n"))) << QStringList{trig ? qsl("the orc attacks youaudible part") : qsl("audible part")};
                QTest::newRow(qPrintable(qsl("%1-%2-before-echo").arg(context, name)))
                        << trig << qsl("%1; echo(' audible tail\\n')").arg(writer.arg(qsl("silent head"))) << QStringList{trig ? qsl("the orc attacks you audible \ntail") : qsl("audible tail")};
            }
        }
        QTest::newRow("trig-setSilenced-echoLink") << true << qsl("setSilenced(true); echoLink(' quiet', '', 'hint'); setSilenced(false)") << triggerLine;
        QTest::newRow("trig-setSilenced-insertText") << true << qsl("moveCursorEnd(); setSilenced(true); insertText(' quiet'); setSilenced(false)") << triggerLine;
        QTest::newRow("trig-setSilenced-insertLink") << true << qsl("moveCursorEnd(); setSilenced(true); insertLink(' quiet', '', 'hint'); setSilenced(false)") << triggerLine;
        QTest::newRow("trig-selection") << true << qsl("selectString('orc ', 1); setSilenced(true); resetFormat(); echo(' then echo')") << QStringList{qsl("the attacks you then echo")};
        QTest::newRow("trig-selection-of-echo") << true << qsl("echo(' quiet loud'); selectString(' quiet', 1); setSilenced(true); resetFormat()") << QStringList{qsl("the orc attacks you loud")};
    }

    void test_silentOutputIsNotAnnounced()
    {
        QFETCH(bool, inTrigger);
        QFETCH(QString, action);
        QFETCH(QStringList, expected);
        auto* host = startOfflineProfile();
        QVERIFY(host);
        auto* console = host->mainConsoleView();
        QVERIFY(console);
        const bool wasAnnouncing = host->mAnnounceIncomingText;
        auto restore = qScopeGuard([host, wasAnnouncing]() {
            host->mAnnounceIncomingText = wasAnnouncing;
        });
        host->mAnnounceIncomingText = false;
        console->buffer.clear();
        console->showNewLines();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 40); setWindowWrapIndent('main', 0); setWindowWrapHangingIndent('main', 0)")));
        if (inTrigger) {
            QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("tempExactMatchTrigger('the orc attacks you', function() %1 end)").arg(action)));
        }

        AnnouncementRecorder recorder;
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
        if (!QAccessible::isActive()) {
            QSKIP("before Qt 6.10, setActive(true) cannot activate accessibility without a screen reader");
        }
#endif
        QVERIFY(QAccessible::isActive());
        host->mAnnounceIncomingText = true;
        auto& heard = AnnouncementRecorder::heard();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(inTrigger ? qsl("feedTriggers('the orc attacks you\\n')") : action));
        QCOMPARE(heard, expected);
        heard.clear();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("feedTriggers('game line after\\n')")));
        QCOMPARE(heard, QStringList{qsl("game line after")});
    }

    void test_silencingFiltersAnnouncementsButPreservesAccessibleText()
    {
        auto* host = startOfflineProfile();
        QVERIFY(host);
        auto* console = host->mainConsoleView();
        QVERIFY(console);
        QCOMPARE(mudlet::self()->getActiveHost(), host);
        const bool wasAnnouncing = host->mAnnounceIncomingText;
        auto restore = qScopeGuard([host, wasAnnouncing]() {
            host->mAnnounceIncomingText = wasAnnouncing;
        });
        host->mAnnounceIncomingText = false;
        console->buffer.clear();
        console->showNewLines();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 200)\n"
                                                                       "tempExactMatchTrigger('Status: health is full; mana is low', function() silenceText('health is full; ') end)\n"
                                                                       "tempExactMatchTrigger('Hidden line', function() silenceLine() end)")));

        AnnouncementRecorder recorder;
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
        if (!QAccessible::isActive()) {
            QSKIP("before Qt 6.10, setActive(true) cannot activate accessibility without a screen reader");
        }
#endif
        QVERIFY(QAccessible::isActive());
        host->mAnnounceIncomingText = true;
        auto& heard = AnnouncementRecorder::heard();

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("feedTriggers('Control line\\n')")));
        QCOMPARE(heard, QStringList{qsl("Control line")});
        heard.clear();

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("feedTriggers('first\\n\\nsecond\\n')")));
        QCOMPARE(heard, QStringList{qsl("first\n\nsecond")});
        heard.clear();

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("feedTriggers('Status: health is full; mana is low\\n')")));
        QCOMPARE(heard, QStringList{qsl("Status: mana is low")});
        heard.clear();

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("feedTriggers('Hidden line\\n')")));
        QVERIFY(heard.isEmpty());

        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("feedTriggers('Next audible line\\n')")));
        QCOMPARE(heard, QStringList{qsl("Next audible line")});

        TAccessibleTextEdit accessible(console->mUpperPane);
        QCOMPARE(accessible.text(0, accessible.characterCount()), qsl("Control line\nfirst\n\nsecond\nStatus: health is full; mana is low\nHidden line\nNext audible line\n"));

        heard.clear();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(
                QString::fromUtf8("tempExactMatchTrigger('!ñ😀!!alpha!tail!', function() silenceText('!') end); feedTriggers('!ñ😀!!alpha!tail!\\n')")));
        QCOMPARE(heard, QStringList{QString::fromUtf8("ñ😀alphatail")});
        QVERIFY(accessible.text(0, accessible.characterCount()).endsWith(QString::fromUtf8("!ñ😀!!alpha!tail!\n")));

        heard.clear();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("feedTriggers('first\\nHidden line\\nsecond\\n')")));
        QCOMPARE(heard, QStringList{qsl("first\nsecond")});
        QVERIFY(accessible.text(0, accessible.characterCount()).endsWith(qsl("first\nHidden line\nsecond\n")));

        const QStringList silentOutputs{qsl("silentEcho('Silent Lua output\\n'); echo('Audible Lua output\\n')"),
                                        qsl("silentCecho('<red>Silent <green>Lua output<reset>\\n'); cecho('<blue>Audible Lua output<reset>\\n')"),
                                        qsl("silentDecho('<255,0,0>Silent <0,255,0>Lua output<r>\\n'); decho('<0,0,255>Audible Lua output<r>\\n')"),
                                        qsl("silentHecho('#ff0000Silent #00ff00Lua output#r\\n'); hecho('#0000ffAudible Lua output#r\\n')")};
        for (const auto& output : silentOutputs) {
            heard.clear();
            QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(output));
            QCOMPARE(heard, QStringList{qsl("Audible Lua output")});
            QVERIFY(accessible.text(0, accessible.characterCount()).endsWith(qsl("Silent Lua output\nAudible Lua output\n")));
        }
    }

    void test_silenceLineUsesTheTriggerContext_data()
    {
        QTest::addColumn<QString>("setup");
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("silenced");
        QTest::addColumn<QString>("audible");

        QTest::newRow("moved-cursor") << QString() << qsl("moveCursor(0, 0); silenceLine()") << qsl("alphabetagamma") << qsl("keep");
        QTest::newRow("earlier-trigger-moved-cursor") << qsl("tempExactMatchTrigger('alpha beta gamma', function() moveCursor(0, 0) end)") << qsl("silenceLine()") << qsl("alphabetagamma")
                                                      << qsl("keep");
        QTest::newRow("deleted-line-above") << QString() << qsl("moveCursor(0, 0); deleteLine(); silenceLine()") << qsl("alphabetagamma") << QString();
        QTest::newRow("deleted-trigger-line") << QString() << qsl("deleteLine(); moveCursor(0, 0); silenceLine()") << QString() << qsl("keep");
        QTest::newRow("already-wrapped") << QString() << qsl("setWindowWrap('main', 6); wrapLine('main', getLineNumber()); moveCursor(0, 0); silenceLine()") << qsl("alphabetagamma") << qsl("keep");
        QTest::newRow("deleted-first-wrap") << QString() << qsl("setWindowWrap('main', 6); wrapLine('main', getLineNumber()); moveCursor(0, 1); deleteLine(); moveCursor(0, 0); silenceLine()")
                                            << qsl("betagamma") << qsl("keep");
        QTest::newRow("nested-trigger") << qsl("tempExactMatchTrigger('inner', function() moveCursor(0, 0); silenceLine() end)") << qsl("feedTriggers('inner\\n'); moveCursor(0, 0); silenceLine()")
                                        << qsl("alphabetagammainner") << qsl("keep");
        QTest::newRow("nested-line-stays-audible") << QString() << qsl("feedTriggers('inner\\n'); silenceLine()") << qsl("alphabetagamma") << qsl("keepinner");
        QTest::newRow("nested-line-took-empty-target") << QString() << qsl("selectCurrentLine(); replace(''); feedTriggers('inner\\n'); silenceLine()") << QString() << qsl("keepinner");
        QTest::newRow("appended-text-stays-audible") << QString() << qsl("silenceLine(); echo('added')") << qsl("alphabetagamma") << qsl("keepadded");
    }

    void test_silenceLineUsesTheTriggerContext()
    {
        QFETCH(QString, setup);
        QFETCH(QString, action);
        QFETCH(QString, silenced);
        QFETCH(QString, audible);

        auto* host = startOfflineProfile();
        QVERIFY(host);
        auto& buffer = host->mainConsoleModel().buffer;
        buffer.clear();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 200); setWindowWrapIndent('main', 0); setWindowWrapHangingIndent('main', 0)\n"
                                                                       "echo('keep\\n')\n%1\n"
                                                                       "tempExactMatchTrigger('alpha beta gamma', function() %2 end)\n"
                                                                       "feedTriggers('alpha beta gamma\\n')")
                                                                           .arg(setup, action)));

        compareSilencedText(buffer, silenced, audible);
    }

    void test_silenceText_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("silenced");
        QTest::addColumn<QString>("audible");

        QTest::newRow("contiguous") << qsl("vengo a decir: hola feos que tal?") << qsl("silenceText('hola feos')") << qsl("hola feos") << qsl("keepvengo a decir:  que tal?");
        QTest::newRow("not-contiguous") << qsl("vengo a decir hola a los feos") << qsl("silenceText('hola feos')") << QString() << qsl("keepvengo a decir hola a los feos");
        QTest::newRow("single-character") << qsl("a!b!c") << qsl("silenceText('!')") << qsl("!!") << qsl("keepabc");
        QTest::newRow("spaces") << qsl("a  b c") << qsl("silenceText(' ')") << qsl("   ") << qsl("keepabc");
        QTest::newRow("literal-punctuation") << qsl("a.*[x]?b") << qsl("silenceText('.*[x]?')") << qsl(".*[x]?") << qsl("keepab");
        QTest::newRow("repeated") << qsl("hola-hola hola") << qsl("silenceText('hola')") << qsl("holaholahola") << qsl("keep- ");
        QTest::newRow("overlapping") << qsl("ababa") << qsl("silenceText('aba')") << qsl("ababa") << qsl("keep");
        QTest::newRow("case-sensitive") << qsl("Hola hola HOLA") << qsl("silenceText('hola')") << qsl("hola") << qsl("keepHola  HOLA");
        QTest::newRow("whole-line") << qsl("hola feos") << qsl("silenceText('hola feos')") << qsl("hola feos") << qsl("keep");
        QTest::newRow("empty-pattern") << qsl("hola") << qsl("silenceText('')") << QString() << qsl("keephola");
        QTest::newRow("longer-pattern") << qsl("hola") << qsl("silenceText('hola feos')") << QString() << qsl("keephola");
        QTest::newRow("empty-line") << QString() << qsl("silenceText('hola')") << QString() << qsl("keep");
        QTest::newRow("unicode") << QString::fromUtf8("a ñá😀 b") << QString::fromUtf8("silenceText('ñá😀')") << QString::fromUtf8("ñá😀") << qsl("keepa  b");
        QTest::newRow("moved-cursor") << qsl("hola feos") << qsl("moveCursor(0, 0); silenceText('hola')") << qsl("hola") << qsl("keep feos");
        QTest::newRow("deleted-line-above") << qsl("hola feos") << qsl("moveCursor(0, 0); deleteLine(); silenceText('hola')") << qsl("hola") << qsl(" feos");
        QTest::newRow("deleted-target") << qsl("hola feos") << qsl("deleteLine(); moveCursor(0, 0); silenceText('keep')") << QString() << qsl("keep");
        QTest::newRow("accumulated") << qsl("hola feos hola") << qsl("silenceText('hola'); silenceText('feos'); silenceText('hola')") << qsl("holafeoshola") << qsl("keep  ");
        QTest::newRow("nested-trigger") << qsl("hola feos") << qsl("feedTriggers('inner\\n'); silenceText('hola')") << qsl("hola") << qsl("keep feosinner");
    }

    void test_silenceText()
    {
        QFETCH(QString, input);
        QFETCH(QString, action);
        QFETCH(QString, silenced);
        QFETCH(QString, audible);

        auto* host = startOfflineProfile();
        QVERIFY(host);
        auto& buffer = host->mainConsoleModel().buffer;
        buffer.clear();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 200); setWindowWrapIndent('main', 0); setWindowWrapHangingIndent('main', 0)\n"
                                                                       "echo('keep\\n')\n"
                                                                       "tempExactMatchTrigger([=[%1]=], function() %2 end)\n"
                                                                       "feedTriggers([=[%1]=] .. '\\n')")
                                                                           .arg(input, action)));
        compareSilencedText(buffer, silenced, audible, true);
    }

    void test_silenceTextOutsideTriggers()
    {
        auto* host = startOfflineProfile();
        QVERIFY(host);
        auto& buffer = host->mainConsoleModel().buffer;
        buffer.clear();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 200); echo('hola feos\\nhola feos\\n')")));
        compareSilencedText(buffer, QString(), qsl("hola feoshola feos"), true);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("moveCursor(0, 0); silenceText('hola')")));
        compareSilencedText(buffer, qsl("hola"), qsl(" feoshola feos"), true);
    }

    void test_silenceTextSurvivesWrapping()
    {
        auto* host = startOfflineProfile();
        QVERIFY(host);
        auto& model = host->mainConsoleModel();
        auto& buffer = model.buffer;
        buffer.clear();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 200); setWindowWrapIndent('main', 0); setWindowWrapHangingIndent('main', 0); echo('keep\\n')")));
        host->mWrapAt = 6;
        model.setWrapAt(6);
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(
                qsl("tempExactMatchTrigger('alpha hola feos omega', function() silenceText('hola feos') end); feedTriggers('alpha hola feos omega\\n')")));
        QVERIFY2(buffer.wrapsFromPreviousLine(2), "The incoming line was not wrapped, so this did not exercise preservation across wrapping");
        compareSilencedText(buffer, qsl("holafeos"), qsl("keepalphaomega"));
    }

    void test_silenceTextAfterWrapping_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("silenced");
        QTest::addColumn<QString>("audible");

        QTest::newRow("later-segment") << qsl("alpha beta gamma") << qsl("silenceText('gamma')") << qsl("gamma") << qsl("keepalphabeta");
        QTest::newRow("all-segments") << qsl("hola hola hola") << qsl("silenceText('hola')") << qsl("holaholahola") << qsl("keep");
        QTest::newRow("split-phrase-ignored") << qsl("alpha beta gamma") << qsl("silenceText('beta gamma')") << QString() << qsl("keepalphabetagamma");
        QTest::newRow("split-word-ignored") << qsl("abcdefghijkl") << qsl("silenceText('efgh')") << QString() << qsl("keepabcdefghijkl");
        QTest::newRow("deleted-first-segment") << qsl("alpha beta gamma") << qsl("moveCursor(0, 1); deleteLine(); moveCursor(0, 0); silenceText('gamma')") << qsl("gamma") << qsl("keepbeta");
        QTest::newRow("nested-line-stays-audible") << qsl("alpha beta gamma") << qsl("feedTriggers('gamma\\n'); moveCursor(0, 0); silenceText('gamma')") << qsl("gamma") << qsl("keepalphabetagamma");
    }

    void test_silenceTextAfterWrapping()
    {
        QFETCH(QString, input);
        QFETCH(QString, action);
        QFETCH(QString, silenced);
        QFETCH(QString, audible);

        auto* host = startOfflineProfile();
        QVERIFY(host);
        auto& buffer = host->mainConsoleModel().buffer;
        buffer.clear();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 200); setWindowWrapIndent('main', 0); setWindowWrapHangingIndent('main', 0)\n"
                                                                       "echo('keep\\n')\n"
                                                                       "tempExactMatchTrigger([=[%1]=], function() setWindowWrap('main', 6); wrapLine('main', getLineNumber()); %2 end)\n"
                                                                       "feedTriggers([=[%1]=] .. '\\n')")
                                                                           .arg(input, action)));
        compareSilencedText(buffer, silenced, audible);
    }

    void test_lineSilencingState_data()
    {
        QTest::addColumn<QString>("action");
        QTest::addColumn<bool>("expected");

        QTest::newRow("off") << qsl("silenceLine('off')") << false;
        QTest::newRow("single-line") << qsl("silenceLine()") << true;
        QTest::newRow("clear-main") << qsl("clearWindow()") << true;
        QTest::newRow("clear-main-by-name") << qsl("clearWindow('main')") << true;
        QTest::newRow("clear-from-trigger") << qsl("tempExactMatchTrigger('clear', function() clearWindow() end); feedTriggers('clear\\n')") << true;
        QTest::newRow("clear-other-window") << qsl("createBuffer('other'); clearWindow('other')") << true;
        QTest::newRow("reset-profile") << qsl("resetProfile()") << false;
    }

    void test_lineSilencingState()
    {
        QFETCH(QString, action);
        QFETCH(bool, expected);

        auto* host = startOfflineProfile();
        QVERIFY(host);
        host->mainConsoleModel().buffer.clear();
        auto* lua = host->getLuaInterpreter();
        QVERIFY(lua->compileAndExecuteScript(qsl("assert(select('#', getLineSilencing()) == 1); assert(getLineSilencing() == false); "
                                                 "assert(not pcall(getLineSilencing, nil)); assert(not pcall(getLineSilencing, 'on')); "
                                                 "silenceLine(); assert(getLineSilencing() == false); "
                                                 "silenceLine('on'); assert(getLineSilencing() == true); assert(getLineSilencing() == true)")));
        QVERIFY(lua->compileAndExecuteScript(action));
        QTRY_VERIFY(!host->mResetProfile);
        QVERIFY(lua->compileAndExecuteScript(qsl("assert(getLineSilencing() == %1); feedTriggers('after\\n')").arg(expected ? qsl("true") : qsl("false"))));
        QCOMPARE(host->mainConsoleModel().buffer.getLineSilencing(), expected);
        compareSilencedText(host->mainConsoleModel().buffer, expected ? qsl("after") : QString(), expected ? QString() : qsl("after"));
    }

    void test_silenceLineContinuous_data()
    {
        QTest::addColumn<QString>("setup");
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("silenced");
        QTest::addColumn<QString>("audible");

        QTest::newRow("batch") << QString() << qsl("feedTriggers('before\\nstart\\nalpha beta gamma\\nstop\\nafter\\n')") << qsl("startalphabetagamma") << qsl("beforestopafter");
        QTest::newRow("wrapped-and-moved") << qsl("tempExactMatchTrigger('alpha beta gamma', function() setWindowWrap('main', 6); wrapLine('main', getLineNumber()); moveCursor(0, 0) end)")
                                           << qsl("feedTriggers('before\\nstart\\nalpha beta gamma\\nstop\\nafter\\n')") << qsl("startalphabetagamma") << qsl("beforestopafter");
        QTest::newRow("nested") << qsl("tempExactMatchTrigger('alpha beta gamma', function() feedTriggers('inner\\n') end)") << qsl("feedTriggers('start\\nalpha beta gamma\\nstop\\nafter\\n')")
                                << qsl("startalphabetagammainner") << qsl("stopafter");
        QTest::newRow("outside-triggers") << QString() << qsl("echo('current\\n'); moveCursor(0, 0); silenceLine('on'); feedTriggers('hidden\\n'); silenceLine('off'); feedTriggers('after\\n')")
                                          << qsl("currenthidden") << qsl("after");
        QTest::newRow("single-does-not-enable") << qsl("tempExactMatchTrigger('once', function() silenceLine() end)") << qsl("feedTriggers('once\\nafter\\n')") << qsl("once") << qsl("after");
        QTest::newRow("single-does-not-disable") << qsl("tempExactMatchTrigger('once', function() silenceLine() end)") << qsl("feedTriggers('start\\nonce\\nstill hidden\\nstop\\nafter\\n')")
                                                 << qsl("startoncestillhidden") << qsl("stopafter");
        QTest::newRow("nil-does-not-enable") << qsl("tempExactMatchTrigger('once', function() silenceLine(nil) end)") << qsl("feedTriggers('once\\nafter\\n')") << qsl("once") << qsl("after");
        QTest::newRow("nil-does-not-disable") << qsl("tempExactMatchTrigger('once', function() silenceLine(nil) end)") << qsl("feedTriggers('start\\nonce\\nstill hidden\\nstop\\nafter\\n')")
                                              << qsl("startoncestillhidden") << qsl("stopafter");
        QTest::newRow("invalid-mode-keeps-line-audible") << qsl(
                "tempExactMatchTrigger('once', function() local result, message = silenceLine('invalid'); assert(result == nil and type(message) == 'string') end)")
                                                         << qsl("feedTriggers('once\\nafter\\n')") << QString() << qsl("onceafter");
        QTest::newRow("deleted-target") << qsl("tempExactMatchTrigger('removed', function() deleteLine() end)") << qsl("feedTriggers('before\\nstart\\nremoved\\nstop\\nafter\\n')") << qsl("start")
                                        << qsl("beforestopafter");
        QTest::newRow("repeated-on-and-off") << QString() << qsl("feedTriggers('stop\\nstart\\nstart\\nhidden\\nstop\\nstop\\nafter\\n')") << qsl("startstarthidden") << qsl("stopstopstopafter");
    }

    void test_silenceLineContinuous()
    {
        QFETCH(QString, setup);
        QFETCH(QString, action);
        QFETCH(QString, silenced);
        QFETCH(QString, audible);

        auto* host = startOfflineProfile();
        QVERIFY(host);
        auto& buffer = host->mainConsoleModel().buffer;
        buffer.clear();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setWindowWrap('main', 200); setWindowWrapIndent('main', 0); setWindowWrapHangingIndent('main', 0)\n"
                                                                       "tempExactMatchTrigger('start', function() silenceLine('on') end)\n"
                                                                       "tempExactMatchTrigger('stop', function() silenceLine('off') end)\n%1\n%2")
                                                                           .arg(setup, action)));
        compareSilencedText(buffer, silenced, audible);
    }

    // A line that fits has to come back with its own timestamp and prompt flag,
    // not a freshly stamped and unflagged replacement.
    void test_aLineThatFitsKeepsItsTimestampAndPromptFlag()
    {
        auto* console = consoleWithWrapWidth(200);
        QVERIFY(console);
        echo(qsl("a line that fits\\n"));
        QCOMPARE(console->buffer.lineBuffer.size(), 2);

        console->buffer.timeBuffer[0] = 1234567890123;
        console->buffer.promptBuffer[0] = true;

        console->buffer.wrapLine(0, 200, 0, 0);

        QCOMPARE(console->buffer.line(0), qsl("a line that fits"));
        QCOMPARE(console->buffer.timeBuffer.at(0), 1234567890123);
        QVERIFY(console->buffer.promptBuffer.at(0));
    }

    // Continuation lines are marked csmWrappedLineTimeStamp, which is what tells
    // a later rewrap not to indent them as though they started a line.
    void test_aWrappedLineIsSplitAndItsContinuationsAreBlankStamped()
    {
        auto* console = consoleWithWrapWidth(10);
        QVERIFY(console);
        echo(qsl("abcdefghijklmnopqrstuvwxyz\\n"));

        QCOMPARE(joinedText(console), qsl("abcdefghijklmnopqrstuvwxyz"));
        QCOMPARE(nonEmptyLineCount(console), 3);
        QCOMPARE(console->buffer.line(0), qsl("abcdefghij"));
        QVERIFY2(console->buffer.timeBuffer.at(0) != TBuffer::csmWrappedLineTimeStamp, "the line that starts the paragraph lost its timestamp");
        QCOMPARE(console->buffer.timeBuffer.at(1), TBuffer::csmWrappedLineTimeStamp);
        QCOMPARE(console->buffer.timeBuffer.at(2), TBuffer::csmWrappedLineTimeStamp);
    }

    // The shortcut stops at a blank line rather than keeping it: the rewrap
    // replaces that one through appendEmptyLine(), so it comes back with a
    // fresh timestamp and no prompt flag while its neighbours stay put.
    void test_blankLinesBetweenTextSurviveARewrap()
    {
        auto* console = consoleWithWrapWidth(200);
        QVERIFY(console);
        echo(qsl("above\\n\\nbelow\\n"));

        QCOMPARE(console->buffer.line(0), qsl("above"));
        QVERIFY(console->buffer.line(1).isEmpty());
        QCOMPARE(console->buffer.line(2), qsl("below"));

        console->buffer.promptBuffer[1] = true;
        console->buffer.timeBuffer[1] = 42;

        QCOMPARE(console->buffer.wrapLine(0, 200, 0, 0), 3);

        QCOMPARE(console->buffer.line(0), qsl("above"));
        QVERIFY(console->buffer.line(1).isEmpty());
        QCOMPARE(console->buffer.line(2), qsl("below"));
        QVERIFY2(!console->buffer.promptBuffer.at(1), "the replacement blank line kept the old one's prompt flag");
        QVERIFY2(console->buffer.timeBuffer.at(1) != 42, "the replacement blank line kept the old one's timestamp");
    }

    // A line whose text has gone but whose formatting has not is replaced by an
    // empty one, orphaned TChars and all. It is built by hand here because no
    // caller was found that produces it, but the shortcut for lines that need
    // no wrapping has to agree with the rewrapping loop about it either way.
    void test_aLineWithFormattingButNoTextIsReplaced()
    {
        auto* console = consoleWithWrapWidth(200);
        QVERIFY(console);
        echo(qsl("keep me\\n"));
        echo(qsl("second line\\n"));

        console->buffer.lineBuffer[1] = QString();
        QVERIFY(!console->buffer.buffer.at(1).empty());
        console->buffer.promptBuffer[1] = true;

        console->buffer.wrapLine(0, 200, 0, 0);

        QCOMPARE(console->buffer.line(0), qsl("keep me"));
        QVERIFY2(console->buffer.buffer.at(1).empty(), "the orphaned formatting was left behind on a line with no text");
        QVERIFY2(!console->buffer.promptBuffer.at(1), "the replacement line kept the old one's prompt flag");
    }

    // The indent goes on the line that starts a paragraph and the hanging
    // indent on every continuation of it, so the two have to be told apart -
    // including on the second pass, over lines that are already wrapped.
    void test_indentAndHangingIndentAreAppliedToTheRightLines()
    {
        auto* console = consoleWithWrapWidth(12);
        QVERIFY(console);
        runLua(qsl("setWindowWrapIndent('%1', 2)").arg(mMiniConsole));
        runLua(qsl("setWindowWrapHangingIndent('%1', 4)").arg(mMiniConsole));
        echo(qsl("abcdefghijklmnopqrstuvwxyz\\n"));

        QCOMPARE(textIgnoringIndentation(console), qsl("abcdefghijklmnopqrstuvwxyz"));
        const QString firstLine = console->buffer.line(0);
        const QString secondLine = console->buffer.line(1);
        QVERIFY2(firstLine.startsWith(qsl("  a")), qPrintable(qsl("the first line was not indented by two: '%1'").arg(firstLine)));
        QVERIFY2(secondLine.startsWith(qsl("    ")), qPrintable(qsl("the second line did not get the hanging indent: '%1'").arg(secondLine)));

        // A second pass sees the indentation it already added as part of the
        // text and lays more on top, so the split points move. That is how it
        // has always behaved; what must not change is that no text is lost.
        console->buffer.wrapLine(0, 12, 2, 4);

        QCOMPARE(textIgnoringIndentation(console), qsl("abcdefghijklmnopqrstuvwxyz"));
    }

    // The spaces the wrapping pads a line out with take the colour of the
    // character they precede. That is only distinguishable from any other
    // character of the line being rewrapped when the line changes colour part
    // way through, so this one does.
    void test_indentationTakesTheColourOfTheCharacterItPrecedes()
    {
        auto* console = consoleWithWrapWidth(12);
        QVERIFY(console);
        runLua(qsl("setWindowWrapIndent('%1', 2)").arg(mMiniConsole));
        runLua(qsl("setWindowWrapHangingIndent('%1', 4)").arg(mMiniConsole));
        const QColor firstHalf(170, 0, 0);
        const QColor secondHalf(0, 0, 170);
        runLua(qsl("decho('%1', '<255,255,255:170,0,0>abcdefghij<255,255,255:0,0,170>klmnopqrstuvwxyz\\n')").arg(mMiniConsole));

        QCOMPARE(textIgnoringIndentation(console), qsl("abcdefghijklmnopqrstuvwxyz"));

        bool sawFirstHalf = false;
        bool sawSecondHalf = false;
        for (int i = 0, total = console->buffer.getLastLineNumber(); i <= total; ++i) {
            const QString line = console->buffer.line(i);
            int firstTextChar = 0;
            while (firstTextChar < line.size() && line.at(firstTextChar) == QChar::Space) {
                ++firstTextChar;
            }
            if (!firstTextChar || firstTextChar >= line.size()) {
                continue;
            }

            const TLineFormat& chars = console->buffer.buffer.at(i);
            QCOMPARE(static_cast<int>(chars.size()), line.size());
            const QColor& textColour = chars.at(firstTextChar).background();
            sawFirstHalf = sawFirstHalf || textColour == firstHalf;
            sawSecondHalf = sawSecondHalf || textColour == secondHalf;
            for (int j = 0; j < firstTextChar; ++j) {
                QVERIFY2(chars.at(j).background() == textColour,
                         qPrintable(qsl("space %1 of line %2's indentation is %3, but the character it precedes is %4")
                                            .arg(QString::number(j), QString::number(i), chars.at(j).background().name(), textColour.name())));
            }
        }

        // without indentation on both sides of the colour change a wrong colour
        // would still be the right one somewhere
        QVERIFY2(sawFirstHalf && sawSecondHalf, "the indented lines did not span the colour change, so a mismatched indent could not have been told from a matching one");
    }

    // Wrapping at a space leaves the space out of both lines, so the TChars of
    // the wrapped part start further along the source line than the text they
    // follow ended. Getting that step wrong slides the rest of the line's
    // TChars one place against their own characters, which a fixture with no
    // spaces in it cannot show because it never breaks at one.
    void test_wrappingAtSpacesKeepsCharactersAlignedWithTheirStyling()
    {
        auto* console = consoleWithWrapWidth(12);
        QVERIFY(console);

        // one background per word, so a TChar that has slid along the line
        // carries a colour the character underneath it never had
        const QList<QPair<QChar, QColor>> words{
                {QLatin1Char('a'), QColor(170, 0, 0)}, {QLatin1Char('b'), QColor(0, 170, 0)}, {QLatin1Char('c'), QColor(0, 0, 170)}, {QLatin1Char('d'), QColor(170, 170, 0)}};
        QHash<QChar, QColor> colourOf;
        QString styled;
        QString plain;
        // each word is exactly the wrap width, so the space after it falls on
        // the wrap column and the wrapping drops it - which is the only way a
        // segment starts further along than the one before it ended
        for (const auto& [letter, colour] : words) {
            const QString word(12, letter);
            colourOf.insert(letter, colour);
            if (!plain.isEmpty()) {
                styled.append(QChar::Space);
            }
            styled.append(qsl("<255,255,255:%1,%2,%3>%4").arg(QString::number(colour.red()), QString::number(colour.green()), QString::number(colour.blue()), word));
            plain.append(word);
        }
        runLua(qsl("decho('%1', '%2\\n')").arg(mMiniConsole, styled));

        QCOMPARE(textIgnoringIndentation(console), plain);
        QVERIFY2(nonEmptyLineCount(console) > 1, "the text did not wrap, so no line was ever restarted part way along the source");

        for (int i = 0, total = console->buffer.getLastLineNumber(); i <= total; ++i) {
            const QString line = console->buffer.line(i);
            if (line.isEmpty()) {
                continue;
            }
            const TLineFormat& chars = console->buffer.buffer.at(i);
            QCOMPARE(static_cast<int>(chars.size()), line.size());
            for (int j = 0; j < line.size(); ++j) {
                const QChar letter = line.at(j);
                if (letter == QChar::Space) {
                    continue;
                }
                QVERIFY2(chars.at(j).background() == colourOf.value(letter),
                         qPrintable(qsl("'%1' at column %2 of line %3 is coloured %4, but its word is %5")
                                            .arg(QString(letter), QString::number(j), QString::number(i), chars.at(j).background().name(), colourOf.value(letter).name())));
            }
        }
    }

    // Narrowing the width rewraps a scrollback that is already wrapped, so no
    // line in the range is skipped by the shortcut.
    void test_narrowingTheWidthRewrapsTheWholeScrollback()
    {
        auto* console = consoleWithWrapWidth(30);
        QVERIFY(console);
        echo(qsl("abcdefghijklmnopqrstuvwxyz0123456789\\n"));
        echo(qsl("ABCDEFGHIJKLMNOPQRSTUVWXYZ9876543210\\n"));
        const int linesAt30 = nonEmptyLineCount(console);

        console->setWrapAt(8);
        // wrapLine() is the only production path that rewraps a
        // scrollback at a new width - resizing the window does not
        runLua(qsl("wrapLine('%1', 0)").arg(mMiniConsole));

        QCOMPARE(joinedText(console), qsl("abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ9876543210"));
        QVERIFY2(nonEmptyLineCount(console) > linesAt30, "narrowing the wrap width did not produce more lines");
        for (int i = 0, total = console->buffer.getLastLineNumber(); i <= total; ++i) {
            QVERIFY2(console->buffer.line(i).size() <= 8, qPrintable(qsl("line %1 is wider than the wrap width: '%2'").arg(QString::number(i), console->buffer.line(i))));
        }
    }

    // The main console's wrap settings are the profile's. Loading a profile and
    // applying the preferences both hand them over through changeColors()
    // rather than setWindowWrap(), and wrapLine('main') has to honour them
    // just the same.
    void test_wrapLineOnMainUsesTheProfilesWrapSettings()
    {
        startProfile();
        auto* host = mudlet::self()->getActiveHost();
        QVERIFY(host);
        TMainConsole* console = host->mainConsoleView();
        QVERIFY(console);

        const QString token = qsl("abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ");
        QVERIFY2(host->mWrapAt > token.size(), "the profile already wraps narrower than the test line");
        runLua(qsl("echo('main', '\\n%1\\n')").arg(token));
        int tokenLine = -1;
        for (int i = 0, total = console->buffer.getLastLineNumber(); i <= total; ++i) {
            if (console->buffer.line(i) == token) {
                tokenLine = i;
            }
        }
        QVERIFY2(tokenLine >= 0, "the test line was not echoed whole onto the main console");

        host->mWrapAt = 20;
        host->mWrapIndentCount = 2;
        host->mWrapHangingIndentCount = 4;
        console->changeColors();
        QCOMPARE(console->getWrapAt(), 20);

        runLua(qsl("wrapLine('main', %1)").arg(tokenLine));

        const QString firstLine = console->buffer.line(tokenLine);
        const QString secondLine = console->buffer.line(tokenLine + 1);
        QVERIFY2(firstLine.size() <= 20, qPrintable(qsl("the line was not rewrapped to the profile's width: '%1'").arg(firstLine)));
        QVERIFY2(firstLine.startsWith(qsl("  a")), qPrintable(qsl("the first line did not get the profile's indent: '%1'").arg(firstLine)));
        QVERIFY2(secondLine.startsWith(qsl("    ")), qPrintable(qsl("the second line did not get the profile's hanging indent: '%1'").arg(secondLine)));
    }

    // East Asian Wide glyphs take two columns each, so the split points come
    // from the column count rather than the character count.
    void test_wideGlyphsWrapOnTheirColumnWidth()
    {
        auto* console = consoleWithWrapWidth(4);
        QVERIFY(console);
        echo(qsl("%1%1%1\\n").arg(mWideText));

        QCOMPARE(joinedText(console), mWideText.repeated(3));
        QCOMPARE(nonEmptyLineCount(console), 3);
    }

    // A newline inserted into a line before the last one splits it in two, so
    // the lines under it move down and are rewrapped along with it.
    void test_anEmbeddedNewlineSplitsALineOtherThanTheLast()
    {
        auto* console = consoleWithWrapWidth(200);
        QVERIFY(console);
        echo(qsl("alpha\\n"));
        echo(qsl("beta\\n"));
        echo(qsl("gamma\\n"));

        QPoint target(2, 0);
        QVERIFY(console->buffer.insertInLine(target, qsl("XX\nYY"), TChar()));
        QCOMPARE(console->buffer.wrapLine(0, 200, 0, 0), 4);

        QCOMPARE(console->buffer.line(0), qsl("alXX"));
        QCOMPARE(console->buffer.line(1), qsl("YYpha"));
        QCOMPARE(console->buffer.line(2), qsl("beta"));
        QCOMPARE(console->buffer.line(3), qsl("gamma"));
    }

    // The arithmetic that adds the lines left in place to the lines the loop
    // rewrapped only has anything to prove when both are non-zero, which needs
    // a short line ahead of one that splits.
    void test_linesLeftInPlaceAndLinesSplitAreCountedTogether()
    {
        auto* console = consoleWithWrapWidth(30);
        QVERIFY(console);
        echo(qsl("abc\\n"));
        echo(qsl("abcdefghijklmnopqrstuvwxyz0123456789\\n"));

        console->setWrapAt(8);
        const int reported = console->buffer.wrapLine(0, 8, 0, 0);

        QCOMPARE(reported, static_cast<int>(console->buffer.buffer.size()) - 1);
        QCOMPARE(console->buffer.line(0), qsl("abc"));
        QCOMPARE(joinedText(console), qsl("abcabcdefghijklmnopqrstuvwxyz0123456789"));
        for (int i = 0, total = console->buffer.getLastLineNumber(); i <= total; ++i) {
            QVERIFY2(console->buffer.line(i).size() <= 8, qPrintable(qsl("line %1 is wider than the wrap width: '%2'").arg(QString::number(i), console->buffer.line(i))));
        }
    }

    // Logging is the one side effect wrapLine() has, and it only ever logs all
    // but the last line of what it produced - commitLineData() logs that one.
    // Only the main console logs, so this cannot use a miniconsole.
    void test_aWrappedLineReachesTheLogWhole()
    {
        auto* host = startLoggingProfile();
        QVERIFY(host);
        host->mainConsoleView()->setWrapAt(20);

        // one unbroken token, so no wrap point can swallow a space, and long
        // enough to be split into more than two lines
        const QString token = qsl("abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ");
        runLua(qsl("feedTelnet('%1\\n')").arg(token));
        runLua(qsl("feedTelnet('and a short one\\n')"));

        QString log = stopLoggingAndReadLog(host);
        log.remove(QChar::LineFeed);
        QCOMPARE(log.count(token), 1);
        QVERIFY2(log.contains(qsl("and a short one")), "the line after the wrapped one is missing from the log");
    }

    // A line the server-wrap undoing held back for a continuation is committed
    // by a flush timer once the game goes quiet, and that commit has to go
    // through the painted path rather than appending: only showNewLines()
    // advances buffer.mCursorY, so it having caught up with the buffer is what
    // tells the two apart. It has to be read the moment the flush returns
    // rather than polled for - cTelnet's posting timer calls finalize() as well
    // and repaints within a tick, so any wait long enough to see the line
    // appear is also long enough to lose the evidence.
    void test_aHeldLineIsPaintedWhenTheFlushTimerCommitsIt()
    {
        auto* host = startOfflineProfile();
        QVERIFY(host);
        host->mUndoServerWrap = true;
        host->mUndoServerWrapWidth = 80;
        TMainConsole* console = host->mainConsoleView();
        // keep Mudlet's own display wrap out of the way, so the held line is
        // one buffer line to look for
        console->setWrapAt(500);

        // 70 characters, inside the join band for a wrap column of 80, and
        // nothing follows it - so it is held back for a continuation that never
        // comes and only the flush timer can commit it
        const QString heldLine = QString(64, QChar('x')) + qsl(" alpha");
        runLua(qsl("feedTelnet('%1\\n')").arg(heldLine));

        QTimer* flushTimer = &host->mServerWrapFlushTimer;
        QVERIFY2(flushTimer->isActive(), "the full-width line was not held back for a continuation");

        int sizeAtFlush = -1;
        int cursorAtFlush = -1;
        connect(flushTimer, &QTimer::timeout, this, [&]() {
            sizeAtFlush = console->buffer.size();
            cursorAtFlush = console->buffer.mCursorY;
        });

        QVERIFY2(QTest::qWaitFor(
                         [&]() {
                             return bufferHasLine(console, heldLine);
                         },
                         5s),
                 "held full-width line was not flushed after the game went quiet");
        QVERIFY2(sizeAtFlush > 0, "the flush timer never fired, so the line was committed by some other path");
        QCOMPARE(cursorAtFlush, sizeAtFlush);
    }

    // The bounds check lets startLine == buffer.size() through, so the empty
    // range has to answer 0 and leave the buffer alone.
    void test_anEmptyRangeChangesNothing()
    {
        auto* console = consoleWithWrapWidth(200);
        QVERIFY(console);
        echo(qsl("only line\\n"));
        const int lines = static_cast<int>(console->buffer.buffer.size());

        QCOMPARE(console->buffer.wrapLine(lines, 200, 0, 0), 0);

        QCOMPARE(static_cast<int>(console->buffer.buffer.size()), lines);
        QCOMPARE(console->buffer.line(0), qsl("only line"));
    }

    // TConsole::printCommand() echoes what was typed onto the prompt line and
    // rewraps from there, so its range is the prompt line plus the empty line
    // the buffer keeps ready - a mix of one line to leave alone and one to
    // replace.
    void test_aCommandEchoedOntoThePromptRewrapsFromThePromptLine()
    {
        auto* console = consoleWithWrapWidth(200);
        QVERIFY(console);
        echo(qsl("You say, \\\"hello\\\"\\n"));
        QCOMPARE(console->buffer.lineBuffer.size(), 2);
        console->buffer.promptBuffer[0] = true;

        QString command = qsl(" and wave");
        console->printCommand(command);

        QCOMPARE(console->buffer.line(0), qsl("You say, \"hello\" and wave"));
        QVERIFY2(!console->buffer.promptBuffer.at(0), "the prompt flag was not cleared once the command was echoed onto it");
        QCOMPARE(console->buffer.lineBuffer.size(), 2);
        QVERIFY(console->buffer.lineBuffer.constLast().isEmpty());
    }

    // deleteLines() has to drop the same rows from every per-line list and line
    // marker as from the TChar grid, or what is below lands on other lines.
    void test_deletingARangeOfLinesKeepsEveryLineListInStep()
    {
        auto* console = consoleWithWrapWidth(200);
        QVERIFY(console);
        echo(qsl("line one\\nline two\\nline three\\nline four\\nline five\\n"));
        TBuffer& buffer = console->buffer;
        QCOMPARE(buffer.lineBuffer.size(), 6);
        buffer.timeBuffer[3] = 424242;
        buffer.promptBuffer[3] = true;
        buffer.wrapGapBuffer[3] = 7;
        QVERIFY(buffer.applyAttribute(QPoint(0, 3), QPoint(buffer.line(4).size(), 4), TChar::Found, true));

        QVERIFY(buffer.deleteLines(0, 2));

        QCOMPARE(buffer.lineBuffer.size(), 3);
        QCOMPARE(static_cast<qsizetype>(buffer.buffer.size()), buffer.lineBuffer.size());
        QCOMPARE(buffer.timeBuffer.size(), buffer.lineBuffer.size());
        QCOMPARE(buffer.promptBuffer.size(), buffer.lineBuffer.size());
        QCOMPARE(buffer.wrapGapBuffer.size(), buffer.lineBuffer.size());
        QCOMPARE(buffer.line(0), qsl("line four"));
        QCOMPARE(buffer.line(1), qsl("line five"));
        QCOMPARE(static_cast<qsizetype>(buffer.buffer.at(0).size()), buffer.line(0).size());
        QCOMPARE(buffer.timeBuffer.at(0), qint64(424242));
        QVERIFY(buffer.promptBuffer.at(0));
        QVERIFY(!buffer.promptBuffer.at(1));
        QCOMPARE(buffer.wrapGapBuffer.at(0), 7);
        buffer.clearSearchHighlights();
        for (int y = 0; y < buffer.lineBuffer.size(); ++y) {
            for (const auto& character : buffer.buffer.at(y)) {
                QVERIFY2(!character.isFound(), qPrintable(qsl("line %1 kept its search highlight").arg(y)));
            }
        }
    }

    // A line wrapped off one in a deleted range takes the timestamp of the start
    // of its logical line; with no start in the range it still continues the line above.
    void test_deletingARangeOfWrappedLinesKeepsTheLogicalLinesApart()
    {
        auto* console = consoleWithWrapWidth(200);
        QVERIFY(console);
        echo(qsl("X\\nY\\nZ\\nW\\nV\\nU\\n"));
        TBuffer& buffer = console->buffer;
        QCOMPARE(buffer.lineBuffer.size(), 7);
        const QList<qint64> stamps{1000, TBuffer::csmWrappedLineTimeStamp, 3000, TBuffer::csmWrappedLineTimeStamp, TBuffer::csmWrappedLineTimeStamp, TBuffer::csmWrappedLineTimeStamp};
        for (int i = 0; i < stamps.size(); ++i) {
            buffer.timeBuffer[i] = stamps.at(i);
        }

        QVERIFY(buffer.deleteLines(4, 4));
        QCOMPARE(buffer.line(4), qsl("U"));
        QCOMPARE(buffer.timeBuffer.at(4), TBuffer::csmWrappedLineTimeStamp);

        QVERIFY(buffer.deleteLines(1, 2));
        QCOMPARE(buffer.line(1), qsl("W"));
        QCOMPARE(buffer.timeBuffer.at(1), qint64(3000));
        QCOMPARE(buffer.timeBuffer.at(2), TBuffer::csmWrappedLineTimeStamp);
    }

    // Only the last start in the range counts, wherever it sits in it, and a range
    // of continuation lines alone gives the line below no timestamp of its own.
    void test_deletingARangeOfWrappedLinesTakesTheLastStartInIt()
    {
        auto* console = consoleWithWrapWidth(200);
        QVERIFY(console);
        TBuffer& buffer = console->buffer;
        const QList<qint64> stamps{1000, TBuffer::csmWrappedLineTimeStamp, 3000, TBuffer::csmWrappedLineTimeStamp, TBuffer::csmWrappedLineTimeStamp, TBuffer::csmWrappedLineTimeStamp};
        const auto echoStampedLines = [&]() {
            const int first = buffer.lineBuffer.size() - 1;
            echo(qsl("X\\nY\\nZ\\nW\\nV\\nU\\n"));
            for (int i = 0; i < stamps.size(); ++i) {
                buffer.timeBuffer[first + i] = stamps.at(i);
            }
            return first;
        };

        int first = echoStampedLines();
        QCOMPARE(first, 0);
        QVERIFY(buffer.deleteLines(0, 3));
        QCOMPARE(buffer.line(0), qsl("V"));
        QCOMPARE(buffer.timeBuffer.at(0), qint64(3000));
        QCOMPARE(buffer.timeBuffer.at(1), TBuffer::csmWrappedLineTimeStamp);

        first = echoStampedLines();
        QVERIFY(buffer.deleteLines(first + 2, first + 3));
        QCOMPARE(buffer.line(first + 2), qsl("V"));
        QCOMPARE(buffer.timeBuffer.at(first + 2), qint64(3000));

        first = echoStampedLines();
        QVERIFY(buffer.deleteLines(first + 3, first + 4));
        QCOMPARE(buffer.line(first + 3), qsl("U"));
        QCOMPARE(buffer.timeBuffer.at(first + 3), TBuffer::csmWrappedLineTimeStamp);
    }

    // Declared last: without the clamp this aborts, taking the rest of the run
    // with it. The Lua setter refuses a negative now, so the indent is written
    // from C++ to reach wrapLine()'s clamp at all.
    void test_aNegativeIndentIndentsByNothing()
    {
        auto* console = consoleWithWrapWidth(4);
        QVERIFY(console);
        console->setIndentCount(-2);
        console->setHangingIndentCount(-3);

        echo(qsl("abcdefghijklmnopqrstuvwxyz\\n"));

        QCOMPARE(textIgnoringIndentation(console), qsl("abcdefghijklmnopqrstuvwxyz"));
        const QString firstLine = console->buffer.line(0);
        QVERIFY2(!firstLine.startsWith(qsl(" ")), qPrintable(qsl("a negative indent padded the line: '%1'").arg(firstLine)));
    }

private:
    static void compareSilencedText(TBuffer& buffer, const QString& silenced, const QString& audible, const bool includeSpaces = false)
    {
        QString actualSilenced;
        QString actualAudible;
        for (int line = 0; line <= buffer.getLastLineNumber(); ++line) {
            const QString& text = buffer.line(line);
            for (int column = 0; column < text.size(); ++column) {
                if (includeSpaces || !text.at(column).isSpace()) {
                    (buffer.isCharacterSilenced(line, column) ? actualSilenced : actualAudible).append(text.at(column));
                }
            }
        }
        QCOMPARE(actualSilenced, silenced);
        QCOMPARE(actualAudible, audible);
    }

    void runLua(const QString& script)
    {
        auto host = mudlet::self()->getActiveHost();
        QVERIFY(host);
        host->getLuaInterpreter()->compileAndExecuteScript(script);
    }

    void echo(const QString& text) { runLua(qsl("echo('%1', '%2')").arg(mMiniConsole, text)); }

    // a miniconsole keeps the assertions free of the main console's connection
    // messages, and wraps its text through exactly the same code
    TConsole* consoleWithWrapWidth(int width)
    {
        startProfile();
        runLua(qsl("createMiniConsole('%1', 0, 0, 600, 600)").arg(mMiniConsole));
        auto* console = mudlet::self()->getActiveHost()->mainConsoleView()->subConsoleWidget(mMiniConsole);
        if (console) {
            console->setWrapAt(width);
        }
        return console;
    }

    void startProfile()
    {
        auto host = TestProfile::create(mHostname, mLocalhost, mPort);
        if (!host) {
            QFAIL("No active host available for the test.");
        }

        if (!TestProfile::waitForConnection(host)) {
            QFAIL("Could not connect with the host.");
        }
    }

    // the buffer carries empty lines of its own (one is always kept ready for
    // the next text), so only the lines with something in them are counted
    static int nonEmptyLineCount(TConsole* console)
    {
        int count = 0;
        for (int i = 0, total = console->buffer.getLastLineNumber(); i <= total; ++i) {
            if (!console->buffer.line(i).isEmpty()) {
                ++count;
            }
        }
        return count;
    }

    // every line of the console joined back together - with no indentation
    // configured the wrapping only breaks lines, so this has to come back out
    // exactly as it went in
    static QString joinedText(TConsole* console)
    {
        QString text;
        for (int i = 0, total = console->buffer.getLastLineNumber(); i <= total; ++i) {
            text.append(console->buffer.line(i));
        }
        return text;
    }

    // as joinedText(), but with every space dropped, for the cases where the
    // wrapping pads lines out with indentation
    static QString textIgnoringIndentation(TConsole* console) { return joinedText(console).remove(QChar::Space); }

    static bool bufferHasLine(TConsole* console, const QString& text)
    {
        for (int i = 0, total = console->buffer.getLastLineNumber(); i <= total; ++i) {
            if (console->buffer.line(i) == text) {
                return true;
            }
        }
        return false;
    }

    // feedTelnet() only injects while the telnet socket is unconnected
    Host* startOfflineProfile()
    {
        startProfile();
        auto* host = mudlet::self()->getActiveHost();
        if (!host) {
            return nullptr;
        }
        host->mTelnet.disconnectIt();
        if (!QTest::qWaitFor(
                    [host]() {
                        return host->mTelnet.getConnectionState() == QAbstractSocket::UnconnectedState;
                    },
                    5s)) {
            qWarning() << "Profile did not go offline in time; feedTelnet() calls will fail";
        }
        return host;
    }

    // Turns on plain-text logging to a known file name, without timestamps so
    // the log holds nothing but the wrapped text.
    Host* startLoggingProfile()
    {
        auto* host = startOfflineProfile();
        if (!host) {
            return nullptr;
        }

        host->mLogDir.clear();
        host->mLogFileNameFormat.clear();
        host->mLogFileName = qsl("wrapline-rewrap-test");
        host->mIsNextLogFileInHtmlFormat = false;
        host->mIsLoggingTimestamps = false;
        host->mainConsoleView()->toggleLogging(false);
        return host;
    }

    QString stopLoggingAndReadLog(Host* host)
    {
        const QString logFileName = host->mainConsoleView()->mLogFileName;
        host->mainConsoleView()->toggleLogging(false);

        QFile logFile(logFileName);
        if (!logFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return QString();
        }
        return QString::fromUtf8(logFile.readAll());
    }

    void deleteProfileDirectory(const QString& profileName) { deleteDirectory(MudletApp::getMudletPath(enums::profileHomePath, profileName)); }

    void deleteDirectory(const QString& path)
    {
        QDir dir(path);
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }
};

#include "WrapLineRewrapTest.moc"
MUDLET_GROUPED_TEST_MAIN(WrapLineRewrapTest)

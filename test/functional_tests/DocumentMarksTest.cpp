/***************************************************************************
 *   Copyright (C) 2026 by Mike Conley - mike.conley@stickmud.com          *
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

#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TDocumentMarks.h"
#include "TDocumentPanes.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TMarkdown.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

class DocumentMarksTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentMarks");
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentPanes* mpDocument = nullptr;

    static QString marked(const QString& parameters, const QString& text)
    {
        const QString on = parameters.isEmpty() ? qsl("\x1b]67;1\x1b\\") : qsl("\x1b]67;1;%1\x1b\\").arg(parameters);
        return on + text + qsl("\x1b]67;0\x1b\\");
    }

    static QString change(const QString& id, const QString& mark) { return qsl("\x1b]67;2;id=%1:mark=%2\x1b\\").arg(id, mark); }

    static void settle()
    {
        for (int pass = 0; pass < 3; ++pass) {
            QCoreApplication::processEvents();
        }
    }

    void send(const QString& text)
    {
        QByteArray data = text.toUtf8();
        mpHost->mTelnet.loopbackTest(data);
        // What follows the last line break waits for the game to go quiet, 300ms with no GA
        if (!text.endsWith(QChar::LineFeed)) {
            QTest::qWait(600);
        }
        settle();
    }

    TBuffer& buffer() const { return mpConsole->buffer; }

    // The last row holding this text, -1 for none
    int rowOf(const QString& text) const
    {
        for (int row = static_cast<int>(buffer().lineBuffer.size()) - 1; row >= 0; --row) {
            if (buffer().lineBuffer.at(row).contains(text)) {
                return row;
            }
        }
        return -1;
    }

    TMarkGutter gutterOf(const QString& text) const
    {
        const int row = rowOf(text);
        return documentMarks::gutterFor(buffer(), buffer().paragraphHead(row), buffer().paragraphLast(row));
    }

    bool connected() const
    {
        return QTest::qWaitFor(
                [&]() {
                    return buffer().lineBuffer.join(QChar::LineFeed).contains(qsl("Open connection made"));
                },
                5000);
    }

    bool runLua(const QString& code) const { return mpHost->getLuaInterpreter()->compileAndExecuteScript(code); }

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
        qputenv("MUDLET_DOCUMENT_VIEW", "1");
    }

    void cleanupTestCase()
    {
        qunsetenv("MUDLET_DOCUMENT_VIEW");
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        mpServer->setSendsWelcome(false);
        mpServer->start(mpLocalhost, 0);
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        TestProfile::removeProfileDirectory(mpHostname);
        mpHost = TestProfile::create(mpHostname, mpLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY(mpHost);
        mpConsole = mpHost->mainConsoleView();
        mudlet::self()->resize(1200, 800);
        QCoreApplication::processEvents();
        mpDocument = mpConsole->mpDocument;
        QVERIFY(mpDocument && mpDocument->shown());
        QVERIFY(connected());
    }

    void cleanup()
    {
        mpDocument = nullptr;
        mpHost = nullptr;
        mpConsole = nullptr;
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mpHostname);
    }

    void test_aMarkedMessageShowsADotOnItsFirstLine()
    {
        send(marked(qsl("mark=ok"), qsl("first\nsecond\n")));
        const TMarkGutter first = gutterOf(qsl("first"));
        QCOMPARE(first.mark.kind, TMarkdownMark::Kind::Ok);
        QVERIFY(first.dot);
        QVERIFY(!first.lineAbove);
        QVERIFY(!first.lineBelow);
        const TMarkGutter second = gutterOf(qsl("second"));
        QCOMPARE(second.mark.kind, TMarkdownMark::Kind::Ok);
        QVERIFY(!second.dot);
        QVERIFY(!second.lineAbove);
        QVERIFY(!second.lineBelow);
    }

    void test_twoMarkedMessagesInARowAreJoined()
    {
        send(marked(qsl("mark=ok"), qsl("a1\na2\n")) + marked(qsl("mark=warn"), qsl("b1\n")));
        const TMarkGutter a1 = gutterOf(qsl("a1"));
        QVERIFY(a1.dot);
        QVERIFY(!a1.lineAbove);
        QVERIFY(a1.lineBelow);
        const TMarkGutter a2 = gutterOf(qsl("a2"));
        QVERIFY(!a2.dot);
        QVERIFY(a2.lineAbove);
        QVERIFY(a2.lineBelow);
        const TMarkGutter b1 = gutterOf(qsl("b1"));
        QVERIFY(b1.dot);
        QCOMPARE(b1.mark.kind, TMarkdownMark::Kind::Warn);
        QVERIFY(b1.lineAbove);
        QVERIFY(!b1.lineBelow);
    }

    void test_plainTextBetweenBreaksTheLine()
    {
        send(marked(qsl("mark=ok"), qsl("a1\na2\n")) + qsl("plain\n") + marked(qsl("mark=warn"), qsl("b1\n")));
        QVERIFY(gutterOf(qsl("a1")).dot);
        QVERIFY(!gutterOf(qsl("a1")).lineBelow);
        QVERIFY(!gutterOf(qsl("a2")).lineAbove);
        QVERIFY(!gutterOf(qsl("a2")).lineBelow);
        QCOMPARE(gutterOf(qsl("plain")).mark.kind, TMarkdownMark::Kind::None);
        QVERIFY(gutterOf(qsl("b1")).dot);
        QVERIFY(!gutterOf(qsl("b1")).lineAbove);
    }

    void test_anUnmarkedMessageBetweenBreaksTheLine()
    {
        send(marked(qsl("mark=ok"), qsl("a1\n")) + marked(QString(), qsl("quiet\n")) + marked(qsl("mark=warn"), qsl("b1\n")));
        QVERIFY(!gutterOf(qsl("a1")).lineBelow);
        const TMarkGutter quiet = gutterOf(qsl("quiet"));
        QCOMPARE(quiet.mark.kind, TMarkdownMark::Kind::None);
        QVERIFY(!quiet.dot);
        QVERIFY(!quiet.lineAbove);
        QVERIFY(!quiet.lineBelow);
        QVERIFY(!gutterOf(qsl("b1")).lineAbove);
    }

    void test_aGaggedFirstLineMovesTheDot()
    {
        send(marked(qsl("mark=ok"), qsl("a1\na2\n")));
        const int first = rowOf(qsl("a1"));
        QVERIFY(first >= 0);
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(first)));
        settle();
        QCOMPARE(rowOf(qsl("a1")), -1);
        QVERIFY(gutterOf(qsl("a2")).dot);
    }

    void test_aChangedMarkIsReadFromTheMessage()
    {
        send(marked(qsl("id=job:mark=busy"), qsl("working\n")));
        QCOMPARE(gutterOf(qsl("working")).mark.kind, TMarkdownMark::Kind::Busy);
        send(change(qsl("job"), qsl("ok")));
        QCOMPARE(gutterOf(qsl("working")).mark.kind, TMarkdownMark::Kind::Ok);
        send(change(qsl("job"), qsl("none")));
        const TMarkGutter gone = gutterOf(qsl("working"));
        QCOMPARE(gone.mark.kind, TMarkdownMark::Kind::None);
        QVERIFY(!gone.dot);
    }

    void test_aForcedColourIsKept()
    {
        send(marked(qsl("mark=ff8800"), qsl("orange\n")));
        const TMarkGutter orange = gutterOf(qsl("orange"));
        QCOMPARE(orange.mark.kind, TMarkdownMark::Kind::Color);
        QCOMPARE(orange.mark.color, qRgb(0xff, 0x88, 0x00));
    }

    void test_anyMarkFindsOne()
    {
        send(qsl("plain one\n") + marked(QString(), qsl("quiet\n")));
        const int plain = rowOf(qsl("plain one"));
        QVERIFY(!documentMarks::anyMark(buffer(), plain, rowOf(qsl("quiet"))));
        send(marked(qsl("mark=info"), qsl("noted\n")));
        QVERIFY(documentMarks::anyMark(buffer(), plain, rowOf(qsl("noted"))));
        QVERIFY(!documentMarks::anyMark(buffer(), plain, rowOf(qsl("quiet"))));
    }

    void test_eachMarkHasWords()
    {
        using Kind = TMarkdownMark::Kind;
        QVERIFY(documentMarks::spokenName(TMarkdownMark()).isEmpty());
        QSet<QString> words;
        for (const Kind kind : {Kind::Neutral, Kind::Ok, Kind::Info, Kind::Warn, Kind::Error, Kind::Busy, Kind::Color}) {
            TMarkdownMark mark;
            mark.kind = kind;
            const QString word = documentMarks::spokenName(mark);
            QVERIFY(!word.isEmpty());
            words.insert(word);
        }
        QCOMPARE(words.size(), 7);
    }
};

#include "DocumentMarksTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentMarksTest)

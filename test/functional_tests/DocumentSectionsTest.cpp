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

#include <QAccessible>
#include <QPainter>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <cmath>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TCaretNavigation.h"
#include "TConsoleModel.h"
#include "TDocumentMarks.h"
#include "TDocumentPanes.h"
#include "TDocumentSections.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TMarkdown.h"
#include "TParagraphLayout.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

class DocumentSectionsTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentSections");
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentPanes* mpDocument = nullptr;
    TDocumentSections mSections;

    static QString marked(const QString& parameters, const QString& text)
    {
        const QString on = parameters.isEmpty() ? qsl("\x1b]67;1\x1b\\") : qsl("\x1b]67;1;%1\x1b\\").arg(parameters);
        return on + text + qsl("\x1b]67;0\x1b\\");
    }

    static QString change(const QString& id, const QString& mark) { return qsl("\x1b]67;2;id=%1:mark=%2\x1b\\").arg(id, mark); }

    static QString details(const QString& summary, const QString& body, const bool open = false)
    {
        return (open ? qsl("<details open>\n") : qsl("<details>\n")) + qsl("<summary>%1</summary>\n").arg(summary) + body + qsl("</details>\n");
    }

    static QString section(const QString& summary, const QString& body, const bool open = false) { return marked(QString(), details(summary, body, open)); }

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
        // What follows the last line break waits for the game to go quiet: the posting timeout, 300ms by default, with no GA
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

    // What the test's own record of the folds has read of the buffer
    void note() { mSections.noteUpTo(buffer(), static_cast<int>(buffer().lineBuffer.size()) - 1); }

    bool hidden(const QString& text) const { return mSections.hidden(buffer(), rowOf(text)); }

    TDocumentView* upper() const { return mpDocument->upper(); }
    TDocumentView* lower() const { return mpDocument->lower(); }

    void paintSettled(TDocumentView* view) const
    {
        settle();
        view->repaint();
        settle();
        view->repaint();
    }

    qreal rowTop(TDocumentView* view, const int head) const { return view->mIndex.top(head) - view->mOffset; }

    // The pixel column the dot is centred on and the joining line drawn in
    qreal gutterX(TDocumentView* view) const
    {
        const TDocumentStyle& style = view->style();
        return style.sideMargin + (mpConsole->showTimeStamps() ? style.timeStampWidth : 0) + style.markColumn;
    }

    qreal firstLineMiddle(TDocumentView* view, const QString& text) const
    {
        const int head = buffer().paragraphHead(rowOf(text));
        view->repaint();
        const TParagraphLayout* layout = view->cachedLayout(head);
        return layout ? rowTop(view, head) + layout->cellRect(0, 0).center().y() : -1;
    }

    qreal textLeft(TDocumentView* view, const QString& text) const
    {
        const int head = buffer().paragraphHead(rowOf(text));
        view->repaint();
        const TParagraphLayout* layout = view->cachedLayout(head);
        return layout ? layout->cellRect(0, 0).left() : -1;
    }

    static QRgb pixelAt(const QImage& image, const qreal x, const qreal y)
    {
        const qreal ratio = image.devicePixelRatio();
        return QColor(image.pixel(qRound(x * ratio), qRound(y * ratio))).rgb();
    }

    inline static QStringList smAnnouncements;

    static void record(QAccessibleEvent* event)
    {
        if (event->type() == QAccessible::Announcement) {
            smAnnouncements.append(static_cast<QAccessibleAnnouncementEvent*>(event)->message());
        }
    }

    // Qt only hands events to the handler while accessibility is active, and with no screen reader here only
    // setActive() makes it so, from Qt 6.10
    static bool startRecording()
    {
        smAnnouncements.clear();
        QAccessible::installUpdateHandler(record);
        QAccessible::setActive(true);
        return QAccessible::isActive();
    }

    static void stopRecording()
    {
        QAccessible::setActive(false);
        QAccessible::installUpdateHandler(nullptr);
    }

    static int announced(const QString& words) { return static_cast<int>(smAnnouncements.count(words)); }

    void moveCaretTo(const QString& text)
    {
        upper()->mpCaret->setPosition(rowOf(text), 0);
        upper()->updateCaret();
        settle();
    }

    static QColor colourOf(const TDocumentStyle& style, const TMarkdownMark::Kind kind)
    {
        TMarkdownMark mark;
        mark.kind = kind;
        return style.markColor(mark);
    }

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
        mSections.clear();
    }

    void cleanup()
    {
        stopRecording();
        if (mpHost && mpHost->caretEnabled()) {
            mpHost->setCaretEnabled(false);
        }
        mpDocument = nullptr;
        mpHost = nullptr;
        mpConsole = nullptr;
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mpHostname);
    }

    void test_aSectionStartsFolded()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")) + qsl("after it\n"));
        note();
        const int summary = rowOf(qsl("Loot"));
        QVERIFY(summary >= 0);
        QVERIFY(mSections.summary(buffer(), summary));
        QVERIFY(mSections.folded(buffer(), summary));
        QVERIFY(!hidden(qsl("Loot")));
        QVERIFY(hidden(qsl("a sword")));
        QVERIFY(hidden(qsl("a shield")));
        QVERIFY(!hidden(qsl("after it")));
        QCOMPARE(mSections.lastRowOf(buffer(), summary), rowOf(qsl("a shield")));
    }

    void test_anOpenSectionStartsUnfolded()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n"), true) + qsl("after it\n"));
        note();
        const int summary = rowOf(qsl("Loot"));
        QVERIFY(mSections.summary(buffer(), summary));
        QVERIFY(!mSections.folded(buffer(), summary));
        QVERIFY(!hidden(qsl("a sword")));
        QVERIFY(!hidden(qsl("a shield")));
    }

    void test_unfoldingShowsItsLines()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")));
        note();
        const int summary = rowOf(qsl("Loot"));
        QSignalSpy changes(&mSections, &TDocumentSections::foldChanged);
        mSections.setFolded(buffer(), summary, false);
        QCOMPARE(changes.count(), 1);
        QCOMPARE(changes.constFirst().constFirst().toLongLong(), summary + buffer().linesTrimmedTotal());
        QVERIFY(!mSections.folded(buffer(), summary));
        QVERIFY(!hidden(qsl("a sword")));
        QVERIFY(!hidden(qsl("a shield")));
        mSections.setFolded(buffer(), summary, false);
        QCOMPARE(changes.count(), 1);
    }

    void test_aSectionInsideAFoldedOneIsHidden()
    {
        send(marked(QString(), qsl("<details>\n<summary>Outer</summary>\nouter line\n<details open>\n<summary>Inner</summary>\ninner line\n</details>\nouter tail\n</details>\n")));
        note();
        QVERIFY(!hidden(qsl("Outer")));
        QVERIFY(hidden(qsl("outer line")));
        QVERIFY(hidden(qsl("Inner")));
        QVERIFY(hidden(qsl("inner line")));
        QVERIFY(hidden(qsl("outer tail")));

        mSections.setFolded(buffer(), rowOf(qsl("Outer")), false);
        QVERIFY(!hidden(qsl("outer line")));
        QVERIFY(!hidden(qsl("Inner")));
        QVERIFY(!hidden(qsl("inner line")));
        QVERIFY(!hidden(qsl("outer tail")));

        mSections.setFolded(buffer(), rowOf(qsl("Inner")), true);
        QVERIFY(!hidden(qsl("outer line")));
        QVERIFY(!hidden(qsl("Inner")));
        QVERIFY(hidden(qsl("inner line")));
        QVERIFY(!hidden(qsl("outer tail")));

        mSections.setFolded(buffer(), rowOf(qsl("Outer")), true);
        QVERIFY(hidden(qsl("Inner")));
        mSections.setFolded(buffer(), rowOf(qsl("Outer")), false);
        QVERIFY(!hidden(qsl("Inner")));
        QVERIFY(hidden(qsl("inner line")));
    }

    void test_aSectionWithoutItsSummaryIsNotFolded()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")));
        note();
        QVERIFY(hidden(qsl("a sword")));
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("Loot")))));
        settle();
        QCOMPARE(rowOf(qsl("Loot")), -1);
        // Even before it is told the rows moved: the line its summary was on is no summary now
        QVERIFY(!hidden(qsl("a shield")));
        mSections.rowsRenumbered();
        note();
        QVERIFY(!hidden(qsl("a sword")));
        QVERIFY(!hidden(qsl("a shield")));
    }

    void test_aSummaryATriggerRewroteIsNotASummary()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")));
        note();
        QVERIFY(runLua(qsl("moveCursor(0, %1) selectCurrentLine() replace('changed')").arg(rowOf(qsl("Loot")))));
        settle();
        mSections.rowsRenumbered();
        note();
        const int row = rowOf(qsl("changed"));
        QVERIFY(row >= 0);
        const TMarkdownBlock* block = buffer().markdownBlock(row);
        const bool stillASummary = block && block->kind == TMarkdownBlock::Kind::Summary;
        QCOMPARE(mSections.summary(buffer(), row), stillASummary);
        QCOMPARE(hidden(qsl("a sword")), stillASummary);
    }

    void test_revealUnfoldsEveryLevel()
    {
        send(marked(QString(), qsl("<details>\n<summary>Outer</summary>\nouter line\n<details>\n<summary>Inner</summary>\ninner line\n</details>\nouter tail\n</details>\n")));
        note();
        QVERIFY(hidden(qsl("inner line")));
        QSignalSpy changes(&mSections, &TDocumentSections::foldChanged);
        QVERIFY(mSections.reveal(buffer(), rowOf(qsl("inner line"))));
        QCOMPARE(changes.count(), 2);
        QVERIFY(!hidden(qsl("outer line")));
        QVERIFY(!hidden(qsl("Inner")));
        QVERIFY(!hidden(qsl("inner line")));
        QVERIFY(!hidden(qsl("outer tail")));
        QVERIFY(!mSections.reveal(buffer(), rowOf(qsl("inner line"))));
        QCOMPARE(changes.count(), 2);
    }

    void test_aChoiceSurvivesRenumbering()
    {
        send(qsl("an early line\n") + section(qsl("Loot"), qsl("a sword\na shield\n")));
        note();
        mSections.setFolded(buffer(), rowOf(qsl("Loot")), false);
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("an early line")))));
        settle();
        mSections.rowsRenumbered();
        note();
        QVERIFY(mSections.summary(buffer(), rowOf(qsl("Loot"))));
        QVERIFY(!mSections.folded(buffer(), rowOf(qsl("Loot"))));
        QVERIFY(!hidden(qsl("a sword")));
    }

    void test_trimmedSectionsAreForgotten()
    {
        buffer().setBufferSize(300, 50);
        QString body;
        for (int line = 0; line < 120; ++line) {
            body += qsl("loot line %1#\n").arg(line);
        }
        send(section(qsl("Loot"), body));
        note();
        QVERIFY(hidden(qsl("loot line 119#")));
        const qint64 trimmed = buffer().linesTrimmedTotal();
        for (int batch = 0; batch < 40 && buffer().linesTrimmedTotal() == trimmed; ++batch) {
            send(qsl("plain one\nplain two\nplain three\nplain four\nplain five\nplain six\nplain seven\nplain eight\nplain nine\nplain ten\n"));
        }
        QVERIFY2(buffer().linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        QCOMPARE(rowOf(qsl("Loot")), -1);
        QVERIFY2(rowOf(qsl("loot line 119#")) >= 0, "the whole section was trimmed, so nothing here was tested");
        // Even before it is told of the trim
        QVERIFY(!hidden(qsl("loot line 119#")));
        mSections.trimmed(buffer());
        note();
        QVERIFY(!hidden(qsl("loot line 119#")));
        mSections.rowsRenumbered();
        note();
        QVERIFY(!hidden(qsl("loot line 119#")));
    }

    void test_aTableInsideIsHidden()
    {
        send(section(qsl("Loot"), qsl("| item | worth |\n| - | - |\n| a sword | ten |\n")) + qsl("after it\n"));
        note();
        const int summary = rowOf(qsl("Loot"));
        for (int row = summary + 1; row <= rowOf(qsl("a sword")); ++row) {
            QVERIFY2(mSections.hidden(buffer(), row), qPrintable(buffer().lineBuffer.at(row)));
        }
        QVERIFY(!hidden(qsl("after it")));
        QCOMPARE(mSections.lastRowOf(buffer(), summary), rowOf(qsl("a sword")));
    }

    void test_twoSectionsInARowKeepTheirOwnLines()
    {
        send(marked(QString(), details(qsl("Loot"), qsl("a sword\n")) + details(qsl("Roads"), qsl("a lane\n"))));
        note();
        QCOMPARE(mSections.lastRowOf(buffer(), rowOf(qsl("Loot"))), rowOf(qsl("a sword")));
        QCOMPARE(mSections.lastRowOf(buffer(), rowOf(qsl("Roads"))), rowOf(qsl("a lane")));
        mSections.setFolded(buffer(), rowOf(qsl("Loot")), false);
        QVERIFY(!hidden(qsl("a sword")));
        QVERIFY(!hidden(qsl("Roads")));
        QVERIFY(hidden(qsl("a lane")));
    }

    void test_plainRowsAreNeverHidden()
    {
        send(qsl("plain before\n"));
        send(qsl("\x1b]67;1\x1b\\<details>\n<summary>Loot</summary>\na sword\n"));
        QVERIFY(runLua(qsl("echo('a script line\\n')")));
        send(qsl("a shield\n</details>\n\x1b]67;0\x1b\\"));
        note();
        QVERIFY(rowOf(qsl("a script line")) > rowOf(qsl("a sword")));
        QVERIFY(rowOf(qsl("a script line")) < rowOf(qsl("a shield")));
        QVERIFY(!hidden(qsl("plain before")));
        QVERIFY(!hidden(qsl("a script line")));
        QVERIFY(hidden(qsl("a sword")));
        QVERIFY(hidden(qsl("a shield")));
        QCOMPARE(mSections.lastRowOf(buffer(), rowOf(qsl("Loot"))), rowOf(qsl("a shield")));
    }
};

#include "DocumentSectionsTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentSectionsTest)

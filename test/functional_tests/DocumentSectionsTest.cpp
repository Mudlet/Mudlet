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
#include <QClipboard>
#include <QGuiApplication>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <functional>

#include <cmath>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TCaretNavigation.h"
#include "TCaretPane.h"
#include "TCommandLine.h"
#include "TConsoleModel.h"
#include "TDocumentMarks.h"
#include "TDocumentPanes.h"
#include "TDocumentSections.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TMarkdown.h"
#include "TParagraphLayout.h"
#include "TTextEdit.h"
#include "TTextSelection.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "TAccessibleTextEdit.h"

#include "GroupedTest.h"

// Counts the paints a widget is sent while a condition holds, which tells a redraw the code asked for from the one a
// test's grab() makes, and from the redraw a packet gets on arriving, before a sequence at its end is read
class PaintCounter : public QObject
{
public:
    PaintCounter(QWidget* pWatched, std::function<bool()> counted)
    : QObject(pWatched)
    , mCounted(std::move(counted))
    {
        pWatched->installEventFilter(this);
    }

    int count = 0;

protected:
    bool eventFilter(QObject*, QEvent* pEvent) override
    {
        count += pEvent->type() == QEvent::Paint && mCounted() ? 1 : 0;
        return false;
    }

private:
    std::function<bool()> mCounted;
};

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

    bool connected() const
    {
        return QTest::qWaitFor(
                [&]() {
                    return buffer().lineBuffer.join(QChar::LineFeed).contains(qsl("Open connection made"));
                },
                5000);
    }

    bool runLua(const QString& code) const { return mpHost->getLuaInterpreter()->compileAndExecuteScript(code); }

    // By the test's own record of the folds
    bool hidden(const QString& text)
    {
        const int row = rowOf(text);
        Q_ASSERT_X(row >= 0, "DocumentSectionsTest::hidden()", "no row holds the text asked about");
        return mSections.hidden(buffer(), row);
    }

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

    // Where the text itself starts, not the paragraph's first cell: on a summary that is the grid's marker
    qreal textLeft(TDocumentView* view, const QString& text) const
    {
        const int row = rowOf(text);
        const int head = buffer().paragraphHead(row);
        view->repaint();
        const TParagraphLayout* layout = view->cachedLayout(head);
        return layout ? layout->cellRect(row - head, static_cast<int>(buffer().lineBuffer.at(row).indexOf(text))).left() : -1;
    }

    static QRgb pixelAt(const QImage& image, const qreal x, const qreal y)
    {
        const qreal ratio = image.devicePixelRatio();
        return QColor(image.pixel(qRound(x * ratio), qRound(y * ratio))).rgb();
    }

    int heightOf(TDocumentView* view, const QString& text) const { return view->mIndex.height(buffer().paragraphHead(rowOf(text))); }
    qint64 topOf(TDocumentView* view, const QString& text) const { return view->mIndex.top(buffer().paragraphHead(rowOf(text))); }

    void setFolded(const QString& summary, const bool folded)
    {
        upper()->sections().setFolded(buffer(), rowOf(summary), folded);
        settle();
    }

    bool folded(const QString& summary) const { return upper()->sections().folded(buffer(), rowOf(summary)); }

    // The middle of the first cell of the text in its row, in the upper pane
    QPoint pointOn(const QString& text)
    {
        const int row = rowOf(text);
        upper()->repaint();
        return upper()->cellRectInView(row, static_cast<int>(buffer().lineBuffer.at(row).indexOf(text))).center();
    }

    void click(const QPoint& point, const Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QTest::mouseClick(upper(), Qt::LeftButton, modifiers, point);
        settle();
    }

    // A line, a folded section of two lines with a link in the second, and a line
    void feedLoot(const bool open = false)
    {
        send(qsl("before it\n") + section(qsl("Loot"), qsl("a sword\na [look](send:look) here\n"), open) + qsl("after it\n"));
        paintSettled(upper());
    }

    void caretOn(const QString& text, const int column = 0)
    {
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(rowOf(text), column);
        settle();
    }

    void press(const Qt::Key key, const Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QTest::keyClick(upper(), key, modifiers);
        settle();
    }

    int caretLine() const { return upper()->mpCaret->mCaretLine; }
    int caretColumn() const { return upper()->mpCaret->mCaretColumn; }

    static QString filler(const int lines)
    {
        QString text;
        for (int line = 1; line <= lines; ++line) {
            text += qsl("filler %1#\n").arg(line);
        }
        return text;
    }

    // The box a summary's triangle is drawn in
    QRectF triangleBox(TDocumentView* view, const QString& summary) const
    {
        const TDocumentStyle& style = view->style();
        const qreal middle = std::round(firstLineMiddle(view, summary));
        return QRectF(std::round(textLeft(view, summary) - style.disclosureWidth), middle - style.disclosureSize / 2.0, style.disclosureSize, style.disclosureSize);
    }

    static bool inked(const QImage& image, const TDocumentStyle& style, const qreal x, const qreal y) { return uiDesign::contrastRatio(QColor::fromRgb(pixelAt(image, x, y)), style.background) > 1.5; }

    // What the upper pane draws beside the paragraph, which knows the rows it gives no height
    TMarkGutter drawnGutterOf(const QString& text) const
    {
        const int row = rowOf(text);
        return documentMarks::gutterFor(buffer(), buffer().paragraphHead(row), buffer().paragraphLast(row), &upper()->mIndex);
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

    // The pixels of a task's box that are not the background, in the upper pane as a grab draws it; -1 with no box
    int taskBoxInk(const QString& text) const
    {
        const int head = buffer().paragraphHead(rowOf(text));
        upper()->repaint();
        const TParagraphLayout* layout = upper()->cachedLayout(head);
        if (!layout || layout->taskBoxRect().isEmpty()) {
            return -1;
        }
        const TDocumentStyle& style = upper()->style();
        const QRectF box = layout->taskBoxRect().translated(0, rowTop(upper(), head));
        const QImage image = upper()->grab().toImage();
        int count = 0;
        for (qreal y = box.top(); y < box.bottom(); y += 0.5) {
            for (qreal x = box.left(); x < box.right(); x += 0.5) {
                count += inked(image, style, x, y) ? 1 : 0;
            }
        }
        return count;
    }

    bool done(const QString& text) const
    {
        const TMarkdownBlock* block = buffer().markdownBlock(rowOf(text));
        return block && block->task == TMarkdownBlock::Task::Done;
    }

    static QString change(const QString& parameters) { return qsl("\x1b]67;2;%1\x1b\\").arg(parameters); }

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
        // Each test has a new buffer, whose count of trimmed lines starts again, where one record serves one buffer
        mSections.mTrimmedSeen = 0;
        mSections.mSummariesTrimmed = 0;
    }

    void cleanup()
    {
        stopRecording();
        // Static, so it would outlive this case's mudlet and silence every case after it
        if (TLuaInterpreter::speechSilenced()) {
            mudlet::self()->slot_toggleSpeechSilenced();
        }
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
        const int summary = rowOf(qsl("Loot"));
        QVERIFY(mSections.summary(buffer(), summary));
        QVERIFY(!mSections.folded(buffer(), summary));
        QVERIFY(!hidden(qsl("a sword")));
        QVERIFY(!hidden(qsl("a shield")));
    }

    void test_unfoldingShowsItsLines()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")));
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

    // A section between two others that has no lines but its summary is gone with it, and must not open a gap in the fold
    void test_deletingAMiddleSummaryKeepsTheOuterFold()
    {
        send(marked(QString(),
                    qsl("<details>\n<summary>Outer</summary>\n<details open>\n<summary>Middle</summary>\n<details open>\n<summary>Inner</summary>\ninner line\n</details>\n</details>\nouter tail\n</"
                        "details>\n")));
        QVERIFY(hidden(qsl("Inner")));
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("Middle")))));
        settle();
        QCOMPARE(rowOf(qsl("Middle")), -1);
        mSections.rowsRenumbered();
        QVERIFY(hidden(qsl("Inner")));
        QVERIFY(hidden(qsl("inner line")));
        QSignalSpy changes(&mSections, &TDocumentSections::foldChanged);
        QVERIFY(mSections.reveal(buffer(), rowOf(qsl("inner line"))));
        QCOMPARE(changes.count(), 1);
        QCOMPARE(changes.constFirst().constFirst().toLongLong(), rowOf(qsl("Outer")) + buffer().linesTrimmedTotal());
        QVERIFY(!hidden(qsl("inner line")));
    }

    void test_aSectionWithoutItsSummaryIsNotFolded()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")));
        QVERIFY(hidden(qsl("a sword")));
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("Loot")))));
        settle();
        QCOMPARE(rowOf(qsl("Loot")), -1);
        // Even before it is told the rows moved: the line its summary was on is no summary now
        QVERIFY(!hidden(qsl("a shield")));
        mSections.rowsRenumbered();
        QVERIFY(!hidden(qsl("a sword")));
        QVERIFY(!hidden(qsl("a shield")));
    }

    void test_aSummaryATriggerRewroteIsNotASummary()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")));
        QVERIFY(runLua(qsl("moveCursor(0, %1) selectCurrentLine() replace('changed')").arg(rowOf(qsl("Loot")))));
        settle();
        mSections.rowsRenumbered();
        const int row = rowOf(qsl("changed"));
        QVERIFY(row >= 0);
        const TMarkdownBlock* block = buffer().markdownBlock(row);
        QVERIFY2(!block || block->kind != TMarkdownBlock::Kind::Summary, "the line is still a summary, so nothing here was tested");
        QVERIFY(!mSections.summary(buffer(), row));
        QVERIFY(!hidden(qsl("a sword")));
    }

    void test_revealUnfoldsEveryLevel()
    {
        send(marked(QString(), qsl("<details>\n<summary>Outer</summary>\nouter line\n<details>\n<summary>Inner</summary>\ninner line\n</details>\nouter tail\n</details>\n")));
        QVERIFY(hidden(qsl("inner line")));
        QSignalSpy changes(&mSections, &TDocumentSections::foldChanged);
        QVERIFY(mSections.reveal(buffer(), rowOf(qsl("inner line"))));
        QCOMPARE(changes.count(), 2);
        // Outermost first
        QCOMPARE(changes.constFirst().constFirst().toLongLong(), rowOf(qsl("Outer")) + buffer().linesTrimmedTotal());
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
        mSections.setFolded(buffer(), rowOf(qsl("Loot")), false);
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("an early line")))));
        settle();
        mSections.rowsRenumbered();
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
        QVERIFY(hidden(qsl("loot line 119#")));
        mSections.setFolded(buffer(), rowOf(qsl("Loot")), false);
        mSections.setFolded(buffer(), rowOf(qsl("Loot")), true);
        QVERIFY(!mSections.mChoices.isEmpty());
        const qint64 trimmed = buffer().linesTrimmedTotal();
        for (int batch = 0; batch < 40 && buffer().linesTrimmedTotal() == trimmed; ++batch) {
            send(qsl("plain one\nplain two\nplain three\nplain four\nplain five\nplain six\nplain seven\nplain eight\nplain nine\nplain ten\n"));
        }
        QVERIFY2(buffer().linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        QCOMPARE(rowOf(qsl("Loot")), -1);
        QVERIFY2(rowOf(qsl("loot line 119#")) >= 0, "the whole section was trimmed, so nothing here was tested");
        QVERIFY(!hidden(qsl("loot line 119#")));
        QCOMPARE(mSections.summariesTrimmed(buffer()), 1);
        QCOMPARE(mSections.shownByTrimTo(), rowOf(qsl("loot line 119#")) + buffer().linesTrimmedTotal());
        QVERIFY(!mSections.any(buffer()));
        QVERIFY2(mSections.mChoices.isEmpty(), "what the player chose for a section that is gone was kept");
        mSections.rowsRenumbered();
        QVERIFY(!hidden(qsl("loot line 119#")));
    }

    // Its record is needed while its lines may be inside a folded section around it, and not once they are gone
    void test_aRewrittenSummarysRecordGoesWithItsLines()
    {
        buffer().setBufferSize(300, 50);
        send(section(qsl("Loot"), qsl("a sword\n")));
        QVERIFY(hidden(qsl("a sword")));
        const int summary = rowOf(qsl("Loot"));
        QVERIFY(runLua(qsl("moveCursor(0, %1) selectCurrentLine() replace('changed')").arg(summary)));
        settle();
        mSections.rowsChanged(buffer(), summary, summary);
        QVERIFY2(mSections.mSections.size() == 1 && mSections.mSections.cbegin()->summaryLine < 0, "the summary was not lost, so nothing here was tested");
        const qint64 trimmed = buffer().linesTrimmedTotal();
        for (int batch = 0; batch < 40 && buffer().linesTrimmedTotal() == trimmed; ++batch) {
            send(qsl("plain one\nplain two\nplain three\nplain four\nplain five\nplain six\nplain seven\nplain eight\nplain nine\nplain ten\n"));
        }
        QVERIFY2(buffer().linesTrimmedTotal() > trimmed && rowOf(qsl("a sword")) == -1, "the buffer never trimmed the section, so nothing here was tested");
        QVERIFY(!mSections.any(buffer()));
        QVERIFY2(mSections.mSections.isEmpty(), "the record of a section whose summary was rewritten outlived its lines");
    }

    // A section still being sent when the scrollback trims its summary is read again with each of its new lines
    void test_aSectionReadAgainAfterItsSummaryWasTrimmedIsForgottenWithItsLines()
    {
        buffer().setBufferSize(300, 50);
        QString body;
        for (int line = 0; line < 340; ++line) {
            body += qsl("loot line %1#\n").arg(line);
        }
        send(qsl("\x1b]67;1\x1b\\<details>\n<summary>Loot</summary>\n") + body);
        QVERIFY2(rowOf(qsl("Loot")) == -1 && rowOf(qsl("loot line 339#")) >= 0, "the summary was not trimmed alone, so nothing here was tested");
        QVERIFY(!mSections.any(buffer()));
        send(qsl("one more#\n</details>\n\x1b]67;0\x1b\\"));
        QVERIFY(!hidden(qsl("one more#")));
        QVERIFY2(!mSections.mSections.isEmpty(), "the section was not read again, so nothing here was tested");
        const qint64 trimmed = buffer().linesTrimmedTotal();
        for (int batch = 0; batch < 80 && rowOf(qsl("one more#")) >= 0; ++batch) {
            send(qsl("plain one\nplain two\nplain three\nplain four\nplain five\nplain six\nplain seven\nplain eight\nplain nine\nplain ten\n"));
        }
        QVERIFY2(buffer().linesTrimmedTotal() > trimmed && rowOf(qsl("one more#")) == -1, "the buffer never trimmed the section, so nothing here was tested");
        QVERIFY(!mSections.any(buffer()));
        QVERIFY2(mSections.mSections.isEmpty(), "the record of a section with no summary outlived its lines");
    }

    // A hanging indent the new first row keeps can leave what is left starting as far in as the summary's text did
    void test_whatIsLeftOfASummaryDoesNotFoldWithAHangingIndent()
    {
        mpConsole->setWrapAt(20);
        mpConsole->setHangingIndentCount(10);
        send(section(qsl("abcdefghijklmnopqrstu extra"), qsl("a sword\n")));
        const int head = buffer().paragraphHead(rowOf(qsl("extra")));
        QVERIFY2(!buffer().lineBuffer.at(head).contains(QLatin1Char('a')), qPrintable(qsl("the marker's row holds text too, so nothing here was tested: '%1'").arg(buffer().lineBuffer.at(head))));
        QVERIFY(hidden(qsl("a sword")));
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(head)));
        settle();
        const TMarkdownBlock* rest = buffer().markdownBlock(head);
        QVERIFY2(rest && rest->kind == TMarkdownBlock::Kind::Summary, "the rest of the summary lost its tag");
        QVERIFY2(rest->contentStart >= rest->textColumn, qPrintable(qsl("the text starts at %1, short of column %2, so nothing here was tested").arg(rest->contentStart).arg(rest->textColumn)));
        mSections.rowsRenumbered();
        QVERIFY2(!mSections.summary(buffer(), head), "what is left of a summary whose first row is gone folds its section");
        QVERIFY(!hidden(qsl("a sword")));
        const TParagraphLayout left(buffer(), head, upper()->style(), 800, false);
        QVERIFY2(!left.displayText().startsWith(QChar::Space), qPrintable(qsl("'%1'").arg(left.displayText())));
    }

    // A paint steps over what is folded, however long it is
    void test_aPaintDoesNotVisitEveryFoldedLine()
    {
        QString body;
        for (int line = 0; line < 2000; ++line) {
            body += qsl("loot line %1#\n").arg(line);
        }
        send(qsl("before it\n") + section(qsl("Loot"), body) + qsl("| | |\n| - | - |\n| a sword | ten |\nafter it\n"));
        paintSettled(upper());
        QVERIFY(upper()->lineHidden(rowOf(qsl("loot line 1999#"))));
        QVERIFY2(heightOf(upper(), qsl("after it")) > 0 && rowTop(upper(), rowOf(qsl("after it"))) < upper()->height(), "the line after the section is off the screen, so nothing here was tested");
        const int visited = upper()->mVisitedCount;
        upper()->repaint();
        QVERIFY2(upper()->mVisitedCount - visited < 100, qPrintable(qsl("one paint looked at %1 paragraphs").arg(upper()->mVisitedCount - visited)));
        // The table's delimiter, of no height until it is laid out, is still reached past the folded lines
        const int delimiter = rowOf(qsl("a sword")) - 1;
        QVERIFY2(upper()->cachedLayout(delimiter) != nullptr, "the row after the folded lines was stepped over with them");
        // Scrolled so the folded lines are just above the top
        upper()->scrollToRow(rowOf(qsl("after it")));
        paintSettled(upper());
        const int visitedBelow = upper()->mVisitedCount;
        upper()->repaint();
        QVERIFY2(upper()->mVisitedCount - visitedBelow < 100, qPrintable(qsl("one paint below the section looked at %1 paragraphs").arg(upper()->mVisitedCount - visitedBelow)));
    }

    void test_aTableInsideIsHidden()
    {
        send(section(qsl("Loot"), qsl("| item | worth |\n| - | - |\n| a sword | ten |\n")) + qsl("after it\n"));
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
        QVERIFY(rowOf(qsl("a script line")) > rowOf(qsl("a sword")));
        QVERIFY(rowOf(qsl("a script line")) < rowOf(qsl("a shield")));
        QVERIFY(!hidden(qsl("plain before")));
        QVERIFY(!hidden(qsl("a script line")));
        QVERIFY(hidden(qsl("a sword")));
        QVERIFY(hidden(qsl("a shield")));
        QCOMPARE(mSections.lastRowOf(buffer(), rowOf(qsl("Loot"))), rowOf(qsl("a shield")));
    }

    void test_aFoldedSectionsLinesTakeNoHeight()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")) + qsl("after it\n"));
        paintSettled(upper());
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QCOMPARE(heightOf(upper(), qsl("a shield")), 0);
        QVERIFY(heightOf(upper(), qsl("Loot")) > 0);
        QVERIFY(heightOf(upper(), qsl("after it")) > 0);
        QCOMPARE(topOf(upper(), qsl("after it")), topOf(upper(), qsl("Loot")) + heightOf(upper(), qsl("Loot")));
    }

    void test_unfoldingGivesThemTheirHeight()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")) + qsl("after it\n"));
        paintSettled(upper());
        const qint64 before = topOf(upper(), qsl("after it"));
        setFolded(qsl("Loot"), false);
        paintSettled(upper());
        QVERIFY(heightOf(upper(), qsl("a sword")) > 0);
        QVERIFY(heightOf(upper(), qsl("a shield")) > 0);
        QCOMPARE(topOf(upper(), qsl("after it")), before + heightOf(upper(), qsl("a sword")) + heightOf(upper(), qsl("a shield")));
        setFolded(qsl("Loot"), true);
        paintSettled(upper());
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QCOMPARE(topOf(upper(), qsl("after it")), before);
    }

    void test_theSummaryShowsATriangleAndNoMarker()
    {
        send(section(qsl("Loot"), qsl("a sword\n")) + marked(QString(), qsl("<details>\na bare line\n</details>\n")));
        paintSettled(upper());
        const TParagraphLayout* summary = upper()->cachedLayout(rowOf(qsl("Loot")));
        QVERIFY(summary);
        QCOMPARE(summary->displayText(), qsl("Loot"));
        const TParagraphLayout* unnamed = upper()->cachedLayout(rowOf(qsl("Details")));
        QVERIFY(unnamed);
        QCOMPARE(unnamed->displayText(), qsl("Details"));

        const TDocumentStyle& style = upper()->style();
        const QRectF box = triangleBox(upper(), qsl("Loot"));
        const auto inkedPixels = [&](const QImage& image) {
            QList<QPoint> pixels;
            for (int y = 0; y < box.height(); ++y) {
                for (int x = 0; x < box.width(); ++x) {
                    if (inked(image, style, box.left() + x, box.top() + y)) {
                        pixels.append(QPoint(x, y));
                    }
                }
            }
            return pixels;
        };
        const QList<QPoint> folded = inkedPixels(upper()->grab().toImage());
        QVERIFY2(!folded.isEmpty(), "nothing was drawn where the triangle goes");
        setFolded(qsl("Loot"), false);
        paintSettled(upper());
        const QList<QPoint> open = inkedPixels(upper()->grab().toImage());
        QVERIFY2(!open.isEmpty(), "nothing was drawn where the triangle goes");
        QVERIFY2(folded != open, "folded and open are drawn alike");
    }

    // Its slanted sides are what tell it from a block: the corners beside its point are left clear
    void test_theFoldControlIsAFilledTriangle()
    {
        send(section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const QRectF box = triangleBox(upper(), qsl("Loot"));
        const qreal quarter = style.disclosureSize / 4.0;
        const QPointF middle = box.center();
        QImage image = upper()->grab().toImage();
        QVERIFY2(inked(image, style, middle.x() - quarter, middle.y()), "a folded section's triangle is not filled");
        QVERIFY2(inked(image, style, middle.x() + quarter - 1, middle.y()), "a folded section's triangle has no point on its right");
        QVERIFY2(!inked(image, style, box.right() - 1, box.top() + 1), "a folded section's triangle fills the corner above its point");
        QVERIFY2(!inked(image, style, box.right() - 1, box.bottom() - 1), "a folded section's triangle fills the corner below its point");
        setFolded(qsl("Loot"), false);
        paintSettled(upper());
        image = upper()->grab().toImage();
        QVERIFY2(inked(image, style, middle.x(), middle.y() - quarter), "an open section's triangle is not filled");
        QVERIFY2(inked(image, style, middle.x(), middle.y() + quarter - 1), "an open section's triangle has no point at its foot");
        QVERIFY2(!inked(image, style, box.left() + 1, box.bottom() - 1), "an open section's triangle fills the corner left of its point");
        QVERIFY2(!inked(image, style, box.right() - 1, box.bottom() - 1), "an open section's triangle fills the corner right of its point");
    }

    void test_theTriangleTakesTheColourOfTheSummarysFirstLetter()
    {
        send(section(qsl("\x1b[31mLoot\x1b[0m"), qsl("a sword\n")) + section(qsl("Plain"), qsl("a shield\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const int row = rowOf(qsl("Loot"));
        const QColor sent = buffer().buffer.at(row).at(buffer().lineBuffer.at(row).indexOf(qsl("Loot"))).foreground();
        QVERIFY2(sent.rgb() != style.foreground.rgb(), "the summary was not coloured, so nothing here was tested");
        const QImage image = upper()->grab().toImage();
        const QPointF coloured = triangleBox(upper(), qsl("Loot")).center();
        QCOMPARE(pixelAt(image, coloured.x(), coloured.y()), sent.rgb());
        const QPointF plain = triangleBox(upper(), qsl("Plain")).center();
        QCOMPARE(pixelAt(image, plain.x(), plain.y()), style.foreground.rgb());
    }

    void test_aTaskTheGameTicksIsRedrawnWhereItStands()
    {
        send(marked(qsl("id=t1"), qsl("- [ ] first task\n- [ ] second task\n")));
        paintSettled(upper());
        const int firstOpen = taskBoxInk(qsl("first task"));
        const int secondOpen = taskBoxInk(qsl("second task"));
        QVERIFY(firstOpen > 0);
        settle();
        PaintCounter paints(upper(), [this]() {
            return done(qsl("first task"));
        });
        send(change(qsl("id=t1:check=1")));
        QTRY_VERIFY2_WITH_TIMEOUT(paints.count > 0, "nothing asked the page to draw the ticked task", 2000);
        QVERIFY2(taskBoxInk(qsl("first task")) > firstOpen, "the ticked task's box has no tick in it");
        QCOMPARE(taskBoxInk(qsl("second task")), secondOpen);
    }

    // Scrolled back, the upper pane is not drawn again for text that arrives: only for a row of its own that changed
    void test_aTaskTickedWhileScrolledBackIsRedrawn()
    {
        send(marked(qsl("id=t4"), qsl("- [ ] scrolled task\n")) + filler(200));
        QVERIFY(mpConsole->scrollUp(100));
        mpDocument->scrollTo(rowOf(qsl("scrolled task")) + 5);
        paintSettled(upper());
        QVERIFY2(taskBoxInk(qsl("scrolled task")) > 0, "the task is not on screen, so nothing here was tested");
        const int open = taskBoxInk(qsl("scrolled task"));
        settle();
        PaintCounter paints(upper(), [this]() {
            return done(qsl("scrolled task"));
        });
        send(change(qsl("id=t4:check=1")));
        QTRY_VERIFY2_WITH_TIMEOUT(paints.count > 0, "nothing asked the scrolled-back page to draw the ticked task", 2000);
        QVERIFY(taskBoxInk(qsl("scrolled task")) > open);
    }

    void test_aTaskTickedInAFoldedSectionStaysFolded()
    {
        send(marked(qsl("id=t2"), details(qsl("Chores"), qsl("- [ ] hidden task\n")) + qsl("- [ ] shown task\n")));
        paintSettled(upper());
        QVERIFY(folded(qsl("Chores")));
        QCOMPARE(heightOf(upper(), qsl("hidden task")), 0);
        send(change(qsl("id=t2:check=1")));
        paintSettled(upper());
        QVERIFY2(folded(qsl("Chores")), "ticking a task unfolded its section");
        QCOMPARE(heightOf(upper(), qsl("hidden task")), 0);
        QVERIFY(done(qsl("hidden task")));
        setFolded(qsl("Chores"), false);
        paintSettled(upper());
        QVERIFY(heightOf(upper(), qsl("hidden task")) > 0);
        const int ticked = taskBoxInk(qsl("hidden task"));
        send(change(qsl("id=t2:uncheck=1")));
        paintSettled(upper());
        QVERIFY2(ticked > taskBoxInk(qsl("hidden task")), "the task ticked while folded was drawn open");
    }

    // With more lines than the pane shows, the grid draws a new screen from the last one it drew and the rows that
    // changed, so a ticked task that is not named as changed keeps its empty box
    void test_aTaskTickedInALongGridIsRedrawn()
    {
        mpConsole->setDocumentShown(false);
        const auto restore = qScopeGuard([this]() {
            mpConsole->setDocumentShown(true);
        });
        settle();
        QVERIFY(!mpConsole->documentShown());
        send(filler(200) + marked(qsl("id=t3"), qsl("- [ ] grid task\n")) + filler(12));
        mpConsole->mUpperPane->repaint();
        settle();
        QVERIFY2(mpConsole->mUpperPane->imageTopLine() >= 10, "the grid is not long enough to draw from its last screen");
        const QImage open = mpConsole->mUpperPane->grab().toImage();
        send(change(qsl("id=t3:check=1")));
        QVERIFY(done(qsl("grid task")));
        settle();
        const QImage ticked = mpConsole->mUpperPane->grab().toImage();
        QVERIFY2(ticked != open, "the grid still draws the task with an empty box");
    }

    // The box is replaced where it stands, so the task's link is where it was and its box still reaches it
    void test_aTickedTasksBoxStillRunsItsLink()
    {
        send(marked(qsl("id=t5"), qsl("- [ ] [feed the cat](send:feed)\n")));
        paintSettled(upper());
        const int row = rowOf(qsl("feed the cat"));
        const int link = buffer().getLinkIndexAt(row, static_cast<int>(buffer().lineBuffer.at(row).indexOf(qsl("feed"))));
        QVERIFY(link > 0);
        send(change(qsl("id=t5:check=1")));
        paintSettled(upper());
        QVERIFY(done(qsl("feed the cat")));
        QCOMPARE(buffer().getLinkIndexAt(row, static_cast<int>(buffer().lineBuffer.at(row).indexOf(qsl("feed")))), link);
        const TParagraphLayout* layout = upper()->cachedLayout(buffer().paragraphHead(row));
        QVERIFY(layout);
        const QPointF box = layout->taskBoxRect().center() + QPointF(0, rowTop(upper(), buffer().paragraphHead(row)));
        QCOMPARE(upper()->linkUnder(upper()->cellUnder(box)), link);
        QVERIFY(!buffer().isLinkVisited(link));
        click(box.toPoint());
        QVERIFY(buffer().isLinkVisited(link));
    }

    void test_aTaskIsReadWithItsState()
    {
        send(marked(QString(), qsl("- [ ] feed the cat\n- [x] sweep the hearth\n1. [x] bank the fire\n  - [ ] nested one\n- plain bullet\n")));
        QCOMPARE(buffer().spokenLine(rowOf(qsl("feed the cat"))), qsl("not checked, feed the cat"));
        QCOMPARE(buffer().spokenLine(rowOf(qsl("sweep the hearth"))), qsl("checked, sweep the hearth"));
        QCOMPARE(buffer().spokenLine(rowOf(qsl("bank the fire"))), qsl("1. checked, bank the fire"));
        QCOMPARE(buffer().spokenLine(rowOf(qsl("nested one"))).trimmed(), qsl("not checked, nested one"));
        const int bullet = rowOf(qsl("plain bullet"));
        QCOMPARE(buffer().spokenLine(bullet), buffer().lineBuffer.at(bullet));
    }

    void test_aTickedTaskIsAnnounced()
    {
        mpHost->mAnnounceIncomingText = true;
        send(marked(qsl("id=a1"), qsl("- [ ] feed the cat\n")));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(change(qsl("id=a1:check=1")));
        QCOMPARE(smAnnouncements, QStringList({qsl("checked, feed the cat")}));
        // To the state it already has: nothing changed, so nothing is said
        smAnnouncements.clear();
        send(change(qsl("id=a1:check=1")));
        QVERIFY2(smAnnouncements.isEmpty(), qPrintable(smAnnouncements.join(QChar('|'))));
        send(change(qsl("id=a1:uncheck=1")));
        QCOMPARE(smAnnouncements, QStringList({qsl("not checked, feed the cat")}));
    }

    // A player who has arriving text read by something else has turned that off, and a task's change is arriving text
    void test_aTickedTaskIsNotAnnouncedWhenArrivingTextIsNotRead()
    {
        mpHost->mAnnounceIncomingText = false;
        send(marked(qsl("id=a3"), qsl("- [ ] feed the cat\n")));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(change(qsl("id=a3:check=1")));
        QVERIFY(done(qsl("feed the cat")));
        QVERIFY2(smAnnouncements.isEmpty(), qPrintable(smAnnouncements.join(QChar('|'))));
    }

    void test_aTickedTaskIsAnnouncedInTheGrid()
    {
        mpHost->mAnnounceIncomingText = true;
        mpConsole->setDocumentShown(false);
        const auto restore = qScopeGuard([this]() {
            mpConsole->setDocumentShown(true);
        });
        settle();
        send(marked(qsl("id=a4"), qsl("- [ ] feed the cat\n")));
        settle();
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(change(qsl("id=a4:check=1")));
        QCOMPARE(smAnnouncements, QStringList({qsl("checked, feed the cat")}));
    }

    // Scrolled back, the upper pane is frozen and the lower pane reads what arrives
    void test_aTaskThatArrivedWhileScrolledBackInTheGridIsAnnouncedWhenTicked()
    {
        mpHost->mAnnounceIncomingText = true;
        mpConsole->setDocumentShown(false);
        const auto restore = qScopeGuard([this]() {
            mpConsole->setDocumentShown(true);
        });
        send(filler(200));
        settle();
        QVERIFY(mpConsole->scrollUp(100));
        settle();
        send(marked(qsl("id=a7"), qsl("- [ ] feed the cat\n")));
        settle();
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(change(qsl("id=a7:check=1")));
        QCOMPARE(smAnnouncements, QStringList({qsl("checked, feed the cat")}));
    }

    void test_aWrappedTaskIsAnnouncedWhole()
    {
        mpHost->mAnnounceIncomingText = true;
        mpConsole->setWrapAt(30);
        send(marked(qsl("id=a5"), qsl("- [ ] water the plants in the garden behind the inn\n")));
        paintSettled(upper());
        const int head = rowOf(qsl("water the plants"));
        QVERIFY2(buffer().paragraphLast(head) > head, "the buffer did not wrap the task");
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(change(qsl("id=a5:check=1")));
        QCOMPARE(smAnnouncements, QStringList({qsl("checked, water the plants in the garden behind the inn")}));
    }

    // Read once, as the new line it is, in the state the change left it
    void test_aTaskTickedInThePacketItArrivedInIsReadOnce()
    {
        mpHost->mAnnounceIncomingText = true;
        send(qsl("something first\n"));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(marked(qsl("id=a6"), qsl("- [ ] feed the cat\n")) + change(qsl("id=a6:check=1")) + qsl("the cat purrs\n"));
        QVERIFY(done(qsl("feed the cat")));
        QCOMPARE(smAnnouncements.join(QChar::LineFeed).count(qsl("feed the cat")), 1);
        QVERIFY2(smAnnouncements.join(QChar::LineFeed).contains(qsl("checked, feed the cat")), qPrintable(smAnnouncements.join(QChar('|'))));
    }

    // A line the player cannot see: they hear it, with its state, when they unfold the section
    void test_aTaskTickedInAFoldedSectionIsNotAnnounced()
    {
        mpHost->mAnnounceIncomingText = true;
        send(marked(qsl("id=a2"), details(qsl("Chores"), qsl("- [ ] hidden task\n")) + qsl("- [ ] shown task\n")));
        paintSettled(upper());
        QVERIFY(folded(qsl("Chores")));
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(change(qsl("id=a2:check=1")));
        QVERIFY(done(qsl("hidden task")));
        QVERIFY2(smAnnouncements.isEmpty(), qPrintable(smAnnouncements.join(QChar('|'))));
        send(change(qsl("id=a2:check=2")));
        QCOMPARE(smAnnouncements, QStringList({qsl("checked, shown task")}));
        smAnnouncements.clear();
        setFolded(qsl("Chores"), false);
        QVERIFY2(smAnnouncements.join(QChar::LineFeed).contains(qsl("checked, hidden task")), qPrintable(smAnnouncements.join(QChar('|'))));
    }

    void test_aSectionsLinesStandInFromItsSummary()
    {
        send(marked(QString(), qsl("a plain paragraph\n") + details(qsl("Loot"), qsl("a sword\n"), true) + qsl("the line after\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const qreal edge = textLeft(upper(), qsl("a plain paragraph"));
        QCOMPARE(textLeft(upper(), qsl("Loot")), edge + style.disclosureWidth);
        // Under the summary's own first letter
        QCOMPARE(textLeft(upper(), qsl("a sword")), textLeft(upper(), qsl("Loot")));
        QCOMPARE(textLeft(upper(), qsl("a sword")), edge + style.sectionIndent);
        QCOMPARE(textLeft(upper(), qsl("the line after")), edge);
    }

    void test_aSectionInsideAnotherStandsInAgain()
    {
        send(marked(QString(),
                    qsl("a plain paragraph\n<details open>\n<summary>Outer</summary>\nouter line\n<details open>\n<summary>Inner</summary>\ninner line\n</details>\nouter tail\n</details>\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const qreal edge = textLeft(upper(), qsl("a plain paragraph"));
        QCOMPARE(textLeft(upper(), qsl("Outer")), edge + style.disclosureWidth);
        QCOMPARE(textLeft(upper(), qsl("outer line")), edge + style.sectionIndent);
        QCOMPARE(textLeft(upper(), qsl("Inner")), edge + style.sectionIndent + style.disclosureWidth);
        QCOMPARE(triangleBox(upper(), qsl("Inner")).left(), std::round(textLeft(upper(), qsl("outer line"))));
        QCOMPARE(textLeft(upper(), qsl("inner line")), textLeft(upper(), qsl("Inner")));
        QCOMPARE(textLeft(upper(), qsl("inner line")), edge + 2 * style.sectionIndent);
        QCOMPARE(textLeft(upper(), qsl("outer tail")), edge + style.sectionIndent);
    }

    void test_whateverASectionHoldsStandsIn()
    {
        const QString body = qsl("- item %1\n\n> quote %1\n\n```\ncode %1\n```\n\n## Heading %1\n\n| Name %1 | Worth |\n|---|---|\n| sword %1 | 5 |\n\n");
        send(marked(QString(), body.arg(qsl("one")) + details(qsl("Loot"), body.arg(qsl("two")), true)));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        for (const QString& text : {qsl("item %1"), qsl("quote %1"), qsl("code %1"), qsl("Heading %1"), qsl("Name %1"), qsl("sword %1")}) {
            const qreal apart = textLeft(upper(), text.arg(qsl("two"))) - textLeft(upper(), text.arg(qsl("one")));
            QVERIFY2(qAbs(apart - style.sectionIndent) < 0.01, qPrintable(qsl("%1: %2").arg(text.arg(qsl("two"))).arg(apart)));
        }
        const QImage image = upper()->grab().toImage();
        const qreal y = std::round(firstLineMiddle(upper(), qsl("quote two")));
        QVERIFY2(pixelAt(image, style.sideMargin + style.sectionIndent + 1, y) != style.background.rgb(), "the quote's bar did not move in with its text");
        QCOMPARE(pixelAt(image, style.sideMargin + 1, y), style.background.rgb());
    }

    void test_aWideTableInASectionEndsAtTheMargin()
    {
        const QString wide = QString(60, QChar('x')).split(QString(), Qt::SkipEmptyParts).join(QChar::Space);
        send(section(qsl("Loot"), qsl("| Name | Worth |\n|---|---|\n| %1 | %1 end |\n").arg(wide), true));
        paintSettled(upper());
        const int row = rowOf(qsl("end"));
        const int head = buffer().paragraphHead(row);
        const TParagraphLayout* layout = upper()->cachedLayout(head);
        QVERIFY(layout);
        qreal right = 0;
        for (int at = head, last = buffer().paragraphLast(head); at <= last; ++at) {
            for (int column = 0; column < buffer().lineBuffer.at(at).size(); ++column) {
                right = std::max(right, layout->cellRect(at - head, column).right());
            }
        }
        const qreal margin = upper()->layoutWidth() - upper()->style().sideMargin;
        QVERIFY2(right > margin - 4 * upper()->style().sectionIndent, "the table was not wide enough to reach the margin, so nothing here was tested");
        QVERIFY2(right <= margin, qPrintable(qsl("the table ends %1 pixels past the margin").arg(right - margin)));
    }

    void test_aSummaryStartsWhereTheGridStartsIt()
    {
        send(marked(QString(), qsl("a plain paragraph\n")) + section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        QCOMPARE(style.disclosureWidth, TMarkdownParser::csmSummaryMarkerLength * style.columnWidth);
        QVERIFY(style.disclosureWidth > 0);
        const qreal apart = textLeft(upper(), qsl("Loot")) - textLeft(upper(), qsl("a plain paragraph"));
        QVERIFY2(qAbs(apart - style.disclosureWidth) < 0.01, qPrintable(QString::number(apart)));
    }

    void test_aMarkedSummaryShowsItsMarkAndItsTriangle()
    {
        send(marked(qsl("mark=warn"), details(qsl("Loot"), qsl("a sword\n"))));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const QImage image = upper()->grab().toImage();
        const qreal y = std::round(firstLineMiddle(upper(), qsl("Loot")));
        QCOMPARE(pixelAt(image, gutterX(upper()), y), colourOf(style, TMarkdownMark::Kind::Warn).rgb());
        const QRectF box = triangleBox(upper(), qsl("Loot"));
        QVERIFY2(box.left() >= gutterX(upper()) - style.markColumn + style.markGutterWidth, "the triangle is in the mark's room");
        QVERIFY2(gutterX(upper()) + style.markDotSize / 2.0 < box.left(), "the mark and the triangle share a pixel column");
        QVERIFY2(inked(image, style, box.center().x() + style.disclosureSize / 4.0 - 1, box.center().y()), "no triangle beside a marked summary");
    }

    void test_aFoldedSectionShowsNothingOfItsMark()
    {
        send(marked(qsl("mark=ok"), qsl("intro line\n") + details(qsl("Loot"), qsl("a sword\na shield\n")) + qsl("tail line\n")) + marked(qsl("mark=warn"), qsl("next message\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const auto checkOneDotAndAWholeLine = [&]() {
            for (const QString& text : {qsl("Loot"), qsl("a sword"), qsl("a shield"), qsl("tail line")}) {
                QVERIFY2(!drawnGutterOf(text).dot, qPrintable(text));
            }
            QVERIFY(drawnGutterOf(qsl("intro line")).dot);
            const QImage image = upper()->grab().toImage();
            const int from = static_cast<int>(std::round(firstLineMiddle(upper(), qsl("intro line")))) + style.markDotSize / 2 + 1;
            const int to = static_cast<int>(std::round(firstLineMiddle(upper(), qsl("next message")))) - style.markDotSize / 2 - 1;
            QVERIFY(to > from);
            for (int y = from; y < to; ++y) {
                QVERIFY2(pixelAt(image, gutterX(upper()), y) == style.markLine.rgb(), qPrintable(qsl("a gap in the joining line at %1").arg(y)));
            }
        };
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QCOMPARE(heightOf(upper(), qsl("a shield")), 0);
        checkOneDotAndAWholeLine();
        if (QTest::currentTestFailed()) {
            return;
        }
        const qint64 folded = topOf(upper(), qsl("next message"));
        setFolded(qsl("Loot"), false);
        paintSettled(upper());
        QVERIFY(topOf(upper(), qsl("next message")) > folded);
        checkOneDotAndAWholeLine();
    }

    void test_aMessageThatIsAllOneSectionKeepsItsDot()
    {
        send(marked(qsl("mark=ok"), details(qsl("Loot"), qsl("a sword\n"))));
        paintSettled(upper());
        QVERIFY(drawnGutterOf(qsl("Loot")).dot);
        setFolded(qsl("Loot"), false);
        paintSettled(upper());
        QVERIFY(drawnGutterOf(qsl("Loot")).dot);
        QVERIFY(!drawnGutterOf(qsl("a sword")).dot);
    }

    void test_bothPanesFoldTogether()
    {
        QVERIFY(&upper()->sections() == &lower()->sections());
        send(section(qsl("Loot"), qsl("a sword\na shield\n")) + filler(120));
        QVERIFY(mpConsole->scrollUp(100));
        paintSettled(upper());
        paintSettled(lower());
        QVERIFY(lower()->isVisible());
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QCOMPARE(heightOf(lower(), qsl("a sword")), 0);
        setFolded(qsl("Loot"), false);
        paintSettled(upper());
        paintSettled(lower());
        QVERIFY(heightOf(upper(), qsl("a sword")) > 0);
        QVERIFY(heightOf(lower(), qsl("a sword")) > 0);
    }

    void test_linesArrivingInAFoldedSectionStayHidden()
    {
        send(qsl("\x1b]67;1\x1b\\<details>\n<summary>Loot</summary>\nline one#\n"));
        paintSettled(upper());
        send(qsl("line two#\nline three#\n"));
        paintSettled(upper());
        send(qsl("</details>\nafter it\n\x1b]67;0\x1b\\"));
        paintSettled(upper());
        for (const QString& text : {qsl("line one#"), qsl("line two#"), qsl("line three#")}) {
            QVERIFY2(heightOf(upper(), text) == 0, qPrintable(text));
        }
        QVERIFY(upper()->atTail());
        QVERIFY(heightOf(upper(), qsl("after it")) > 0);
        QCOMPARE(topOf(upper(), qsl("after it")), topOf(upper(), qsl("Loot")) + heightOf(upper(), qsl("Loot")));
    }

    // The game going quiet half way through the summary line has the half shown as it is; the section still folds,
    // under the label a section with no summary gets
    void test_aSummaryCutByAPauseStillFoldsWhatFollows()
    {
        send(qsl("\x1b]67;1\x1b\\<details>\n<summary>Lo"));
        paintSettled(upper());
        send(qsl("ot</summary>\na sword\n</details>\n\x1b]67;0\x1b\\after it\n"));
        paintSettled(upper());
        QVERIFY(upper()->sections().folded(buffer(), rowOf(qsl("Details"))));
        QVERIFY(heightOf(upper(), qsl("<summary>Lo")) > 0);
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QVERIFY(heightOf(upper(), qsl("after it")) > 0);
    }

    void test_linesArrivingInAFoldedSectionLeaveAScrolledBackViewAlone()
    {
        send(filler(160));
        QVERIFY(mpConsole->scrollUp(100));
        paintSettled(upper());
        paintSettled(lower());
        QVERIFY(lower()->isVisible());
        const qint64 offset = upper()->scrollOffset();
        send(qsl("\x1b]67;1\x1b\\<details>\n<summary>Loot</summary>\nline one#\n"));
        send(qsl("line two#\nline three#\n"));
        send(qsl("</details>\nafter it\n\x1b]67;0\x1b\\"));
        paintSettled(upper());
        paintSettled(lower());
        QCOMPARE(upper()->scrollOffset(), offset);
        for (const QString& text : {qsl("line one#"), qsl("line two#"), qsl("line three#")}) {
            QVERIFY2(heightOf(lower(), text) == 0, qPrintable(text));
        }
        QVERIFY(lower()->atTail());
        QVERIFY(heightOf(lower(), qsl("after it")) > 0);
    }

    void test_foldingAboveTheScreenKeepsTheTextInPlace()
    {
        QString body;
        for (int line = 1; line <= 60; ++line) {
            body += qsl("body %1#\n").arg(line);
        }
        send(section(qsl("Loot"), body, true) + filler(200));
        QVERIFY(mpConsole->scrollUp(100));
        paintSettled(upper());
        const int first = upper()->firstVisibleRow();
        QVERIFY2(first > rowOf(qsl("body 60#")), "the view starts inside the section, so nothing here was tested");
        const QString text = buffer().lineBuffer.at(first);
        const qreal top = rowTop(upper(), first);
        setFolded(qsl("Loot"), true);
        paintSettled(upper());
        QCOMPARE(heightOf(upper(), qsl("body 30#")), 0);
        QCOMPARE(buffer().lineBuffer.at(upper()->firstVisibleRow()), text);
        QCOMPARE(rowTop(upper(), upper()->firstVisibleRow()), top);
    }

    void test_foldingWhatTheScreenStartsInShowsTheSummary()
    {
        QString body;
        for (int line = 1; line <= 300; ++line) {
            body += qsl("body %1#\n").arg(line);
        }
        send(filler(100) + section(qsl("Loot"), body, true) + filler(80));
        QVERIFY(mpConsole->scrollUp(150));
        paintSettled(upper());
        const int first = upper()->firstVisibleRow();
        QVERIFY2(first > rowOf(qsl("Loot")) && first <= rowOf(qsl("body 300#")), "the view does not start inside the section, so nothing here was tested");
        setFolded(qsl("Loot"), true);
        paintSettled(upper());
        QCOMPARE(upper()->firstVisibleRow(), rowOf(qsl("Loot")));
        QVERIFY(!upper()->atTail());
    }

    void test_gaggingASummaryShowsItsLines()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")) + qsl("after it\n"));
        paintSettled(upper());
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("Loot")))));
        paintSettled(upper());
        QVERIFY(heightOf(upper(), qsl("a sword")) > 0);
        QVERIFY(heightOf(upper(), qsl("a shield")) > 0);
    }

    // An edit that takes in the grid's marker leaves the line no summary, where it stands and with no row moved
    void test_rewritingASummaryShowsItsLines()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")) + filler(120));
        paintSettled(upper());
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QVERIFY(runLua(qsl("moveCursor(0, %1) selectCurrentLine() replace('changed')").arg(rowOf(qsl("Loot")))));
        const TMarkdownBlock* block = buffer().markdownBlock(rowOf(qsl("changed")));
        QVERIFY2(!block || block->kind != TMarkdownBlock::Kind::Summary, "the line is still a summary, so nothing here was tested");
        paintSettled(upper());
        QVERIFY(heightOf(upper(), qsl("a sword")) > 0);
        QVERIFY(heightOf(upper(), qsl("a shield")) > 0);
    }

    void test_trimmingAFoldedSectionsSummaryShowsItsLines()
    {
        buffer().setBufferSize(300, 50);
        QString body;
        for (int line = 0; line < 120; ++line) {
            body += qsl("loot line %1#\n").arg(line);
        }
        send(section(qsl("Loot"), body));
        paintSettled(upper());
        QCOMPARE(heightOf(upper(), qsl("loot line 119#")), 0);
        const int rebuilds = upper()->mRebuildCount;
        const qint64 trimmed = buffer().linesTrimmedTotal();
        for (int batch = 0; batch < 40 && buffer().linesTrimmedTotal() == trimmed; ++batch) {
            send(filler(10));
            paintSettled(upper());
        }
        QVERIFY2(buffer().linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        QCOMPARE(rowOf(qsl("Loot")), -1);
        QVERIFY2(rowOf(qsl("loot line 119#")) >= 0, "the whole section was trimmed, so nothing here was tested");
        paintSettled(upper());
        for (int row = 0; row <= rowOf(qsl("loot line 119#")); ++row) {
            if (buffer().paragraphHead(row) == row) {
                QVERIFY2(upper()->mIndex.height(row) > 0, qPrintable(buffer().lineBuffer.at(row)));
            }
        }
        QCOMPARE(upper()->mRebuildCount, rebuilds);
    }

    void test_trimsCostNoRebuild()
    {
        buffer().setBufferSize(300, 50);
        send(filler(150) + section(qsl("Loot"), qsl("a sword\na shield\n")));
        paintSettled(upper());
        const int rebuilds = upper()->mRebuildCount;
        const qint64 trimmed = buffer().linesTrimmedTotal();
        for (int batch = 0; batch < 40 && buffer().linesTrimmedTotal() == trimmed; ++batch) {
            send(filler(10));
            paintSettled(upper());
        }
        QVERIFY2(buffer().linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        QVERIFY2(rowOf(qsl("Loot")) >= 0, "the summary was trimmed, so nothing here was tested");
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QCOMPARE(heightOf(upper(), qsl("a shield")), 0);
        QVERIFY(upper()->sections().folded(buffer(), rowOf(qsl("Loot"))));
        QCOMPARE(upper()->mRebuildCount, rebuilds);
    }

    void test_aTableAndCodeInsideTakeNoHeight()
    {
        send(section(qsl("Loot"), qsl("| item | worth |\n| - | - |\n| a sword | ten |\n\n```\ncode line\n```\n")) + qsl("after it\n"));
        paintSettled(upper());
        const int summary = rowOf(qsl("Loot"));
        const int last = upper()->sections().lastRowOf(buffer(), summary);
        QVERIFY(last >= rowOf(qsl("code line")));
        for (int row = summary + 1; row <= last; ++row) {
            QVERIFY2(upper()->mIndex.height(row) == 0, qPrintable(buffer().lineBuffer.at(row)));
        }
        QCOMPARE(topOf(upper(), qsl("after it")), topOf(upper(), qsl("Loot")) + heightOf(upper(), qsl("Loot")));
        setFolded(qsl("Loot"), false);
        paintSettled(upper());
        QVERIFY(heightOf(upper(), qsl("a sword")) > 0);
        QVERIFY(heightOf(upper(), qsl("code line")) > 0);
    }

    void test_nestedSectionsOpenOneLevelAtATime()
    {
        send(marked(QString(), qsl("<details>\n<summary>Outer</summary>\nouter line\n<details>\n<summary>Inner</summary>\ninner line\n</details>\nouter tail\n</details>\n")));
        paintSettled(upper());
        for (const QString& text : {qsl("outer line"), qsl("Inner"), qsl("inner line"), qsl("outer tail")}) {
            QVERIFY2(heightOf(upper(), text) == 0, qPrintable(text));
        }
        setFolded(qsl("Outer"), false);
        paintSettled(upper());
        QVERIFY(heightOf(upper(), qsl("outer line")) > 0);
        QVERIFY(heightOf(upper(), qsl("Inner")) > 0);
        QCOMPARE(heightOf(upper(), qsl("inner line")), 0);
        QVERIFY(heightOf(upper(), qsl("outer tail")) > 0);
        setFolded(qsl("Inner"), false);
        paintSettled(upper());
        QVERIFY(heightOf(upper(), qsl("inner line")) > 0);
    }

    void test_clearingTheWindowForgetsTheFolds()
    {
        send(section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        setFolded(qsl("Loot"), false);
        QVERIFY(!upper()->sections().mSections.isEmpty());
        QVERIFY(!upper()->sections().mChoices.isEmpty());
        QVERIFY(runLua(qsl("clearWindow()")));
        paintSettled(upper());
        QVERIFY(upper()->sections().mSections.isEmpty());
        QVERIFY(upper()->sections().mChoices.isEmpty());
    }

    // As a log has them: what is folded is still the game's text
    void test_copyTakesAFoldedSectionsLines()
    {
        send(section(qsl("Loot"), qsl("a sword\na shield\n")) + qsl("after it\n"));
        paintSettled(upper());
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QGuiApplication::clipboard()->clear();
        upper()->selectAll();
        QVERIFY(upper()->copySelection());
        const QString copied = QGuiApplication::clipboard()->text();
        QVERIFY2(copied.contains(qsl("a sword")) && copied.contains(qsl("a shield")) && copied.contains(qsl("after it")), qPrintable(copied));
    }

    void test_aClickOnTheSummaryUnfoldsAndFoldsIt()
    {
        send(section(qsl("Loot"), qsl("a sword\n")) + qsl("after it\n"));
        paintSettled(upper());
        click(pointOn(qsl("Loot")));
        QVERIFY(!folded(qsl("Loot")));
        QVERIFY(!upper()->hasSelectedText());
        // Sooner, it would be the second click of a double click
        QTest::qWait(350);
        click(pointOn(qsl("Loot")));
        QVERIFY(folded(qsl("Loot")));
    }

    void test_aClickOnTheTriangleDoesTheSame()
    {
        send(section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        click(triangleBox(upper(), qsl("Loot")).center().toPoint());
        QVERIFY(!folded(qsl("Loot")));
    }

    void test_aClickOnAnotherLineFoldsNothing()
    {
        send(section(qsl("Loot"), qsl("a sword\n"), true) + qsl("after it\n"));
        paintSettled(upper());
        click(pointOn(qsl("a sword")));
        QTest::qWait(350);
        click(pointOn(qsl("after it")));
        QVERIFY(!folded(qsl("Loot")));
    }

    void test_aDragAcrossTheSummarySelectsAndDoesNotFold()
    {
        send(section(qsl("A longer summary"), qsl("a sword\n")));
        paintSettled(upper());
        const int row = rowOf(qsl("A longer summary"));
        const int column = static_cast<int>(buffer().lineBuffer.at(row).indexOf(qsl("A longer")));
        const QPoint from = upper()->cellRectInView(row, column).center();
        const QPoint to = upper()->cellRectInView(row, column + 8).center();
        QTest::mousePress(upper(), Qt::LeftButton, Qt::NoModifier, from);
        QTest::mouseMove(upper(), to);
        QTest::mouseRelease(upper(), Qt::LeftButton, Qt::NoModifier, to);
        settle();
        QVERIFY(upper()->hasSelectedText());
        QVERIFY(folded(qsl("A longer summary")));
    }

    void test_aPressThatEndsOnAnotherLineDoesNotFold()
    {
        send(qsl("before it\n") + section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        QTest::mousePress(upper(), Qt::LeftButton, Qt::NoModifier, pointOn(qsl("Loot")));
        QTest::mouseRelease(upper(), Qt::LeftButton, Qt::NoModifier, pointOn(qsl("before it")));
        settle();
        QVERIFY(folded(qsl("Loot")));
    }

    void test_aDoubleClickSelectsAndLeavesTheFoldAsOneClickMadeIt()
    {
        send(section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        // As the window system sends one: a press, a release, the double click's press and its release. QTest's
        // mouseDClick() on a widget is the third of those alone
        const QPoint point = pointOn(qsl("Loot"));
        QTest::mouseClick(upper(), Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseDClick(upper(), Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseRelease(upper(), Qt::LeftButton, Qt::NoModifier, point);
        settle();
        QVERIFY(!folded(qsl("Loot")));
        QVERIFY(upper()->hasSelectedText());
    }

    // Left of the text too, the second click takes the nearest word, and a click that selects does not fold
    void test_aDoubleClickOnTheTriangleFoldsOnce()
    {
        send(section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        const QPoint point = triangleBox(upper(), qsl("Loot")).center().toPoint();
        QTest::mouseClick(upper(), Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseDClick(upper(), Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseRelease(upper(), Qt::LeftButton, Qt::NoModifier, point);
        settle();
        QVERIFY(!folded(qsl("Loot")));
    }

    void test_aLinkInTheSummaryIsFollowedNotFolded()
    {
        send(section(qsl("Go and [look](send:look) around"), qsl("a sword\n")));
        paintSettled(upper());
        const int row = rowOf(qsl("Go and look"));
        QVERIFY(row >= 0);
        const int column = static_cast<int>(buffer().lineBuffer.at(row).indexOf(qsl("look"))) + 1;
        const int link = buffer().getLinkIndexAt(row, column);
        QVERIFY(link != 0);
        click(upper()->cellRectInView(row, column).center());
        QVERIFY(buffer().isLinkVisited(link));
        QVERIFY(folded(qsl("Go and look")));
        // Off the link, the same line folds
        QTest::qWait(350);
        click(pointOn(qsl("Go and")));
        QVERIFY(!folded(qsl("Go and look")));
    }

    void test_thePointerIsAHandOverASummary()
    {
        send(section(qsl("Loot"), qsl("a sword\n"), true) + qsl("after it\n"));
        paintSettled(upper());
        QTest::mouseMove(upper(), pointOn(qsl("Loot")));
        settle();
        QCOMPARE(upper()->cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseMove(upper(), pointOn(qsl("a sword")));
        settle();
        QCOMPARE(upper()->cursor().shape(), Qt::IBeamCursor);
    }

    void test_aRightClickOpensTheMenuAndDoesNotFold()
    {
        send(section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        QTest::mouseClick(upper(), Qt::RightButton, Qt::NoModifier, pointOn(qsl("Loot")));
        settle();
        QMenu* menu = upper()->findChild<QMenu*>();
        QVERIFY(menu);
        menu->close();
        delete menu;
        QVERIFY(folded(qsl("Loot")));
    }

    void test_aCtrlClickTakesTheLineAndDoesNotFold()
    {
        send(section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        click(pointOn(qsl("Loot")), Qt::ControlModifier);
        QVERIFY(upper()->hasSelectedText());
        QVERIFY(folded(qsl("Loot")));
    }

    void test_aShiftClickDoesNotFold()
    {
        send(section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        click(pointOn(qsl("Loot")), Qt::ShiftModifier);
        QVERIFY(folded(qsl("Loot")));
    }

    void test_aClickOnTheTimestampTakesTheLineAndDoesNotFold()
    {
        mpConsole->slot_toggleTimeStamps(true);
        send(section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        const QPoint onTheTime(upper()->style().sideMargin + 2, pointOn(qsl("Loot")).y());
        click(onTheTime);
        const bool selected = upper()->hasSelectedText();
        const bool stillFolded = folded(qsl("Loot"));
        mpConsole->slot_toggleTimeStamps(false);
        QVERIFY(selected);
        QVERIFY(stillFolded);
    }

    void test_downAndUpStepOverAFoldedSection()
    {
        feedLoot();
        caretOn(qsl("Loot"), 2);
        press(Qt::Key_Down);
        QCOMPARE(caretLine(), rowOf(qsl("after it")));
        press(Qt::Key_Up);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QVERIFY(folded(qsl("Loot")));

        setFolded(qsl("Loot"), false);
        press(Qt::Key_Down);
        QCOMPARE(caretLine(), rowOf(qsl("a sword")));
        press(Qt::Key_Down);
        QCOMPARE(caretLine(), rowOf(qsl("look here")));
    }

    void test_shiftDownSelectsAcrossIt()
    {
        feedLoot();
        caretOn(qsl("Loot"), 2);
        press(Qt::Key_Down, Qt::ShiftModifier);
        const int line = caretLine();
        const bool selected = upper()->hasSelectedText();
        const QPoint from = upper()->mpSelection->mPA;
        const QPoint to = upper()->mpSelection->mPB;
        // Ends the shift selection before an assertion can return early
        press(Qt::Key_Right);
        QCOMPARE(line, rowOf(qsl("after it")));
        QVERIFY(selected);
        QCOMPARE(from.y(), rowOf(qsl("Loot")));
        QCOMPARE(to.y(), rowOf(qsl("after it")));
        QVERIFY(folded(qsl("Loot")));
    }

    void test_leftAndRightStepOverIt()
    {
        feedLoot();
        const int summary = rowOf(qsl("Loot"));
        const int last = static_cast<int>(buffer().lineBuffer.at(summary).size()) - 1;
        caretOn(qsl("Loot"), last);
        press(Qt::Key_Right);
        QCOMPARE(caretLine(), rowOf(qsl("after it")));
        QCOMPARE(caretColumn(), 0);
        press(Qt::Key_Left);
        QCOMPARE(caretLine(), summary);
        QCOMPARE(caretColumn(), last);
        QVERIFY(folded(qsl("Loot")));
    }

    void test_pageKeysNeverLandInside()
    {
        QString body;
        for (int line = 1; line <= 200; ++line) {
            body += qsl("body %1#\n").arg(line);
        }
        send(qsl("before it\n") + section(qsl("Loot"), body) + qsl("after it\n") + filler(100));
        paintSettled(upper());
        caretOn(qsl("before it"));
        QVERIFY2(upper()->pageRows() < 150, "a page is longer than the section, so nothing here was tested");
        press(Qt::Key_PageDown);
        QCOMPARE(caretLine(), rowOf(qsl("after it")));
        press(Qt::Key_PageUp);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QVERIFY(folded(qsl("Loot")));
    }

    void test_aPageDownIntoAFoldedEndStopsOnItsSummary()
    {
        QString body;
        for (int line = 1; line <= 200; ++line) {
            body += qsl("body %1#\n").arg(line);
        }
        send(qsl("before it\n") + section(qsl("Loot"), body));
        paintSettled(upper());
        caretOn(qsl("before it"));
        press(Qt::Key_PageDown);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        press(Qt::Key_Down);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QVERIFY(folded(qsl("Loot")));
    }

    void test_ctrlEndStopsOnTheLastLineThatShows()
    {
        send(qsl("before it\n") + section(qsl("Loot"), qsl("a sword\na shield\n")));
        paintSettled(upper());
        caretOn(qsl("before it"));
        press(Qt::Key_End, Qt::ControlModifier);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QVERIFY(folded(qsl("Loot")));
    }

    void test_caretModeStartsOnTheLastLineThatShows()
    {
        send(qsl("before it\n") + section(qsl("Loot"), qsl("a sword\na shield\n")));
        paintSettled(upper());
        mpHost->setCaretEnabled(true);
        settle();
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QVERIFY(folded(qsl("Loot")));
    }

    void test_enterAndSpaceToggleTheSummary()
    {
        feedLoot();
        caretOn(qsl("Loot"), 2);
        press(Qt::Key_Return);
        QVERIFY(!folded(qsl("Loot")));
        press(Qt::Key_Space);
        QVERIFY(folded(qsl("Loot")));
        press(Qt::Key_Enter);
        QVERIFY(!folded(qsl("Loot")));
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QVERIFY2(mpHost->caretEnabled(), "the key was typed into the command line");
        QVERIFY(mpConsole->mpCommandLine->toPlainText().isEmpty());
    }

    void test_tabStopsOnASummary()
    {
        send(qsl("before it\n") + section(qsl("Loot"), qsl("a sword\na [look](send:look) here\n")) + marked(QString(), qsl("after it [go](send:go) on\n")));
        paintSettled(upper());
        caretOn(qsl("before it"));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QCOMPARE(caretColumn(), 0);
        QCOMPARE(buffer().getFocusedLink(), 0);
        // Past the link in the folded section
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("after it")));
        QVERIFY(buffer().getFocusedLink() != 0);
        QVERIFY(folded(qsl("Loot")));
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QCOMPARE(buffer().getFocusedLink(), 0);

        press(Qt::Key_Return);
        QVERIFY(!folded(qsl("Loot")));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("look here")));
        QVERIFY(buffer().getFocusedLink() != 0);
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
    }

    void test_aLinkInTheSummaryComesAfterTheSummaryItself()
    {
        send(qsl("before it\n") + section(qsl("Go and [look](send:look) around"), qsl("a sword\n")));
        paintSettled(upper());
        const int summary = rowOf(qsl("Go and look"));
        const int linkColumn = static_cast<int>(buffer().lineBuffer.at(summary).indexOf(qsl("look")));
        caretOn(qsl("before it"));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), summary);
        QCOMPARE(caretColumn(), 0);
        QCOMPARE(buffer().getFocusedLink(), 0);
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), summary);
        QCOMPARE(caretColumn(), linkColumn);
        QVERIFY(buffer().getFocusedLink() != 0);
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(caretLine(), summary);
        QCOMPARE(caretColumn(), 0);
        QCOMPARE(buffer().getFocusedLink(), 0);
        QVERIFY(folded(qsl("Go and look")));
    }

    void test_aCaretPutOnAHiddenLineUnfoldsIt()
    {
        feedLoot();
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(rowOf(qsl("a sword")), 0);
        paintSettled(upper());
        QVERIFY(!folded(qsl("Loot")));
        QVERIFY(heightOf(upper(), qsl("a sword")) > 0);
        QVERIFY(upper()->lineVisible(rowOf(qsl("a sword"))));
    }

    void test_aSearchHitInsideUnfoldsIt()
    {
        feedLoot();
        mpConsole->mpBufferSearchBox->setText(qsl("sword"));
        mpConsole->slot_searchBufferUp();
        paintSettled(upper());
        QVERIFY(!folded(qsl("Loot")));
        QVERIFY(heightOf(upper(), qsl("a sword")) > 0);
    }

    void test_aSearchDownwardsUnfoldsItsHitToo()
    {
        send(section(qsl("Loot"), qsl("a sword\n")) + section(qsl("Roads"), qsl("a sword on a lane\n")) + qsl("after it\n"));
        paintSettled(upper());
        mpConsole->mpBufferSearchBox->setText(qsl("sword"));
        mpConsole->slot_searchBufferUp();
        mpConsole->slot_searchBufferUp();
        paintSettled(upper());
        QVERIFY(!folded(qsl("Loot")));
        setFolded(qsl("Roads"), true);
        mpConsole->slot_searchBufferDown();
        paintSettled(upper());
        QVERIFY(!folded(qsl("Roads")));
    }

    // Left where it was, the caret's next report would have unfolded the section again
    void test_foldingOverTheCaretMovesItToTheSummary()
    {
        feedLoot(true);
        caretOn(qsl("a sword"));
        setFolded(qsl("Loot"), true);
        paintSettled(upper());
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QCOMPARE(caretColumn(), 0);
        QVERIFY(folded(qsl("Loot")));
    }

    void test_theGridsCaretKeysAreUnchanged()
    {
        feedLoot();
        mpConsole->setDocumentShown(false);
        settle();
        mpHost->setCaretEnabled(true);
        TCaretPane* pane = mpConsole->caretPane();
        QVERIFY(pane->widget() != upper());
        pane->caret().setPosition(rowOf(qsl("Loot")), 0);
        QTest::keyClick(pane->widget(), Qt::Key_Down);
        settle();
        const int line = pane->caret().mCaretLine;
        mpHost->setCaretEnabled(false);
        mpConsole->setDocumentShown(true);
        QCOMPARE(line, rowOf(qsl("a sword")));
    }

    void test_aFoldedSectionIsReadAsItsSummaryCollapsed()
    {
        mpHost->mAnnounceIncomingText = true;
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(section(qsl("Loot"), qsl("a sword\na shield\n")) + qsl("after it\n"));
        QCOMPARE(smAnnouncements.size(), 1);
        const QString said = smAnnouncements.constFirst();
        QVERIFY2(said.contains(TDocumentSections::spokenFoldedSummary(qsl("Loot"))), qPrintable(said));
        QVERIFY2(said.contains(qsl("after it")), qPrintable(said));
        QVERIFY2(!said.contains(qsl("a sword")) && !said.contains(qsl("a shield")), qPrintable(said));
    }

    void test_anOpenSectionIsReadWhole()
    {
        mpHost->mAnnounceIncomingText = true;
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(section(qsl("Loot"), qsl("a sword\na shield\n"), true) + qsl("after it\n"));
        QCOMPARE(smAnnouncements.size(), 1);
        const QString said = smAnnouncements.constFirst();
        QVERIFY2(said.contains(qsl("Loot")) && said.contains(qsl("a sword")) && said.contains(qsl("a shield")) && said.contains(qsl("after it")), qPrintable(said));
        QVERIFY2(!said.contains(TDocumentSections::spokenFoldedSummary(qsl("Loot"))), qPrintable(said));
    }

    void test_unfoldingReadsTheSection()
    {
        mpHost->mAnnounceIncomingText = true;
        feedLoot();
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        caretOn(qsl("Loot"), 2);
        smAnnouncements.clear();
        press(Qt::Key_Return);
        QCOMPARE(smAnnouncements.size(), 1);
        const QString said = smAnnouncements.constFirst();
        QVERIFY2(said.startsWith(TDocumentSections::spokenState(false)), qPrintable(said));
        QVERIFY2(said.contains(qsl("a sword")) && said.contains(qsl("look here")), qPrintable(said));
        QVERIFY2(!said.contains(qsl("after it")), qPrintable(said));
        smAnnouncements.clear();
        press(Qt::Key_Space);
        QCOMPARE(smAnnouncements, QStringList({TDocumentSections::spokenState(true)}));
    }

    // The state is the answer to the key just pressed; the lines are arriving text, read only when that is
    void test_unfoldingSaysOnlyItsStateWhenArrivingTextIsNotRead()
    {
        mpHost->mAnnounceIncomingText = false;
        feedLoot();
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        caretOn(qsl("Loot"), 2);
        smAnnouncements.clear();
        press(Qt::Key_Return);
        const QStringList said = smAnnouncements;
        mpHost->mAnnounceIncomingText = true;
        QCOMPARE(said, QStringList({TDocumentSections::spokenState(false)}));
    }

    void test_aSectionArrivingWhileSpeechIsSilencedIsNotRead()
    {
        mpHost->mAnnounceIncomingText = true;
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        mudlet::self()->slot_toggleSpeechSilenced();
        smAnnouncements.clear();
        send(section(qsl("Loot"), qsl("a sword\n")) + qsl("while silenced\n"));
        const QStringList saidWhileSilenced = smAnnouncements;
        mudlet::self()->slot_toggleSpeechSilenced();
        smAnnouncements.clear();
        send(section(qsl("Gear"), qsl("a helm\n")) + qsl("after silence\n"));
        QVERIFY2(saidWhileSilenced.isEmpty(), qPrintable(saidWhileSilenced.join(qsl(" | "))));
        QCOMPARE(smAnnouncements.size(), 1);
        QVERIFY2(smAnnouncements.constFirst().contains(qsl("after silence")), qPrintable(smAnnouncements.constFirst()));
    }

    void test_unfoldingWhileSpeechIsSilencedSaysOnlyItsState()
    {
        mpHost->mAnnounceIncomingText = true;
        feedLoot();
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        mudlet::self()->slot_toggleSpeechSilenced();
        caretOn(qsl("Loot"), 2);
        smAnnouncements.clear();
        press(Qt::Key_Return);
        QCOMPARE(smAnnouncements, QStringList({TDocumentSections::spokenState(false)}));
    }

    void test_aNestedFoldedSectionIsNotReadWhenItsParentOpens()
    {
        mpHost->mAnnounceIncomingText = true;
        send(marked(QString(), qsl("<details>\n<summary>Outer</summary>\nouter line\n<details>\n<summary>Inner</summary>\ninner line\n</details>\nouter tail\n</details>\n")));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        setFolded(qsl("Outer"), false);
        QCOMPARE(smAnnouncements.size(), 1);
        const QString said = smAnnouncements.constFirst();
        QVERIFY2(said.contains(qsl("outer line")) && said.contains(qsl("outer tail")), qPrintable(said));
        QVERIFY2(said.contains(TDocumentSections::spokenFoldedSummary(qsl("Inner"))), qPrintable(said));
        QVERIFY2(!said.contains(qsl("inner line")), qPrintable(said));
    }

    void test_reachingASummarySaysItIsAButton()
    {
        feedLoot();
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        caretOn(qsl("before it"));
        smAnnouncements.clear();
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QCOMPARE(announced(TDocumentSections::spokenControl(true)), 1);
        press(Qt::Key_Return);
        QVERIFY(!folded(qsl("Loot")));
        // The key's own answer, not the line said again
        QCOMPARE(announced(TDocumentSections::spokenControl(false)), 0);
        press(Qt::Key_Up);
        press(Qt::Key_Down);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QCOMPARE(announced(TDocumentSections::spokenControl(false)), 1);
        QCOMPARE(announced(TDocumentSections::spokenControl(true)), 1);
    }

    void test_aMarkedSummaryIsSaidInOneAnnouncement()
    {
        send(marked(qsl("mark=warn"), details(qsl("Loot"), qsl("a sword\n"))) + qsl("after it\n"));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        TMarkdownMark warn;
        warn.kind = TMarkdownMark::Kind::Warn;
        const QString name = documentMarks::spokenName(warn);
        caretOn(qsl("after it"));
        smAnnouncements.clear();
        moveCaretTo(qsl("Loot"));
        QCOMPARE(smAnnouncements, QStringList({qsl("%1, %2").arg(name, TDocumentSections::spokenControl(true))}));
    }

    // Its offsets must not move when a section folds, so it keeps what the buffer has
    void test_theTextInterfaceKeepsEveryLine()
    {
        feedLoot();
        QAccessible::installFactory(TAccessibleTextEdit::textEditFactory);
        QAccessibleInterface* pInterface = QAccessible::queryAccessibleInterface(upper());
        QVERIFY(pInterface);
        QAccessibleTextInterface* pText = pInterface->textInterface();
        QVERIFY(pText);
        const int folded = pText->characterCount();
        QVERIFY(pText->text(0, folded).contains(qsl("a sword")));
        setFolded(qsl("Loot"), false);
        paintSettled(upper());
        QCOMPARE(pText->characterCount(), folded);
    }

    void test_withoutSectionsAnnouncementsAreAsBefore()
    {
        mpHost->mAnnounceIncomingText = true;
        send(section(qsl("Loot"), qsl("a sword\n")));
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(qsl("first new\nsecond new\nthird new\n"));
        QCOMPARE(smAnnouncements, QStringList({qsl("first new\nsecond new\nthird new")}));
    }

    // The search scrolls to a line three below its hit, which must open nothing
    void test_aSearchHitBesideAFoldedSectionLeavesItFolded()
    {
        feedLoot();
        mpConsole->mpBufferSearchBox->setText(qsl("before it"));
        mpConsole->slot_searchBufferUp();
        paintSettled(upper());
        QVERIFY(folded(qsl("Loot")));
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        mpConsole->mpBufferSearchBox->setText(qsl("Loot"));
        mpConsole->slot_searchBufferUp();
        paintSettled(upper());
        QVERIFY(folded(qsl("Loot")));
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
    }

    // A script's scrollUp() and a switch of views scroll by line number, through what is folded
    void test_scrollingToAHiddenLineLeavesItFolded()
    {
        QString body;
        for (int line = 1; line <= 20; ++line) {
            body += qsl("body %1#\n").arg(line);
        }
        send(section(qsl("Loot"), body) + filler(200));
        paintSettled(upper());
        mpDocument->scrollTo(rowOf(qsl("body 10#")));
        paintSettled(upper());
        QVERIFY(folded(qsl("Loot")));
        QCOMPARE(heightOf(upper(), qsl("body 10#")), 0);
    }

    void test_rowsAScriptPutsInAboveLeaveSectionsFoldable()
    {
        send(qsl("an early line\n") + filler(5) + section(qsl("Loot"), qsl("a sword\n")) + qsl("after it\n"));
        paintSettled(upper());
        const int rows = static_cast<int>(buffer().lineBuffer.size());
        QVERIFY(runLua(qsl("moveCursor(3, %1) insertText('one\\ntwo')").arg(rowOf(qsl("an early line")))));
        paintSettled(upper());
        QVERIFY2(buffer().lineBuffer.size() > rows, "the script added no row, so nothing here was tested");
        QVERIFY(folded(qsl("Loot")));
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        click(pointOn(qsl("Loot")));
        QVERIFY(!folded(qsl("Loot")));
    }

    // On a space the second click selects nothing, so only its being the second stops it folding again
    void test_aDoubleClickOnASpaceFoldsOnce()
    {
        send(section(qsl("A longer summary"), qsl("a sword\n")));
        paintSettled(upper());
        const int row = rowOf(qsl("A longer summary"));
        const int space = static_cast<int>(buffer().lineBuffer.at(row).indexOf(qsl(" longer")));
        const QPoint point = upper()->cellRectInView(row, space).center();
        QTest::mouseClick(upper(), Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseDClick(upper(), Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseRelease(upper(), Qt::LeftButton, Qt::NoModifier, point);
        settle();
        QVERIFY(!folded(qsl("A longer summary")));
    }

    void test_aSummaryThatStartsWithALinkIsItsOwnStop()
    {
        send(qsl("before it\n") + section(qsl("[Board](send:board): three new"), qsl("a sword\n")));
        paintSettled(upper());
        const int summary = rowOf(qsl("Board: three new"));
        QVERIFY(summary >= 0);
        const int linkColumn = static_cast<int>(buffer().lineBuffer.at(summary).indexOf(qsl("Board")));
        const int link = buffer().getLinkIndexAt(summary, linkColumn);
        QVERIFY(link != 0);
        caretOn(qsl("before it"));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), summary);
        QCOMPARE(buffer().getFocusedLink(), 0);
        press(Qt::Key_Return);
        QVERIFY(!folded(qsl("Board: three new")));
        QVERIFY2(!buffer().isLinkVisited(link), "Enter on the summary ran its link");
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), summary);
        QCOMPARE(caretColumn(), linkColumn);
        QCOMPARE(buffer().getFocusedLink(), link);
    }

    // The first Tab from where the arrow keys leave the caret goes on, as it does from a link
    void test_tabFromASummaryGoesOn()
    {
        send(section(qsl("Loot"), qsl("a sword\n")) + marked(QString(), qsl("after it [go](send:go) on\n")));
        paintSettled(upper());
        caretOn(qsl("Loot"), 0);
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("after it")));
    }

    void test_unfoldingALongSectionAtTheEndKeepsItsSummaryInView()
    {
        QString body;
        for (int line = 1; line <= 200; ++line) {
            body += qsl("body %1#\n").arg(line);
        }
        send(filler(100) + section(qsl("Loot"), body));
        paintSettled(upper());
        QVERIFY(upper()->atTail());
        click(pointOn(qsl("Loot")));
        paintSettled(upper());
        QVERIFY(!folded(qsl("Loot")));
        const int summary = rowOf(qsl("Loot"));
        QVERIFY2(upper()->firstVisibleRow() <= summary && summary <= upper()->lastVisibleRow(),
                 qPrintable(qsl("the summary is row %1, showing %2 to %3").arg(summary).arg(upper()->firstVisibleRow()).arg(upper()->lastVisibleRow())));
    }

    void test_unfoldingAShortSectionAtTheEndStaysAtTheEnd()
    {
        send(filler(100) + section(qsl("Loot"), qsl("a sword\na shield\n")));
        paintSettled(upper());
        click(pointOn(qsl("Loot")));
        paintSettled(upper());
        QVERIFY(!folded(qsl("Loot")));
        QVERIFY(upper()->atTail());
        QVERIFY(!lower()->isVisible());
    }

    // As Shift+Tab from the first script button does
    void test_comingBackFromTheButtonsSkipsWhatIsFolded()
    {
        send(marked(QString(), qsl("before it [go](send:go) on\n")) + section(qsl("Loot"), qsl("a sword\na [look](send:look) here\n")));
        paintSettled(upper());
        mpHost->setCaretEnabled(true);
        settle();
        upper()->mpCaret->moveToLink(false);
        settle();
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QVERIFY(folded(qsl("Loot")));
        upper()->mpCaret->moveToLink(true);
        settle();
        QCOMPARE(caretLine(), rowOf(qsl("before it")));
        QVERIFY(buffer().getFocusedLink() != 0);
    }

    void test_aCaretPutInsideTwoFoldedLevelsStaysOnItsLine()
    {
        send(marked(QString(), qsl("<details>\n<summary>Outer</summary>\nouter line\n<details>\n<summary>Inner</summary>\ninner line\n</details>\nouter tail\n</details>\n")));
        paintSettled(upper());
        mpHost->setCaretEnabled(true);
        upper()->mpCaret->setPosition(rowOf(qsl("inner line")), 0);
        paintSettled(upper());
        QCOMPARE(caretLine(), rowOf(qsl("inner line")));
        QVERIFY(!folded(qsl("Outer")));
        QVERIFY(!folded(qsl("Inner")));
        QVERIFY(heightOf(upper(), qsl("inner line")) > 0);
    }

    // The outer summary goes in one trim and the inner in a later one
    void test_aNestedSectionsLinesShowOnceItsOwnSummaryIsTrimmed()
    {
        buffer().setBufferSize(300, 50);
        QString text = qsl("<details>\n<summary>Outer</summary>\n");
        for (int line = 1; line <= 60; ++line) {
            text += qsl("outer %1#\n").arg(line);
        }
        text += qsl("<details>\n<summary>Inner</summary>\n");
        for (int line = 1; line <= 120; ++line) {
            text += qsl("inner %1#\n").arg(line);
        }
        text += qsl("</details>\n</details>\n");
        send(marked(QString(), text));
        paintSettled(upper());
        QCOMPARE(heightOf(upper(), qsl("inner 120#")), 0);
        const qint64 innerSummary = rowOf(qsl("Inner")) + buffer().linesTrimmedTotal();
        qint64 trims = 0;
        qint64 trimmed = buffer().linesTrimmedTotal();
        for (int batch = 0; batch < 80 && buffer().linesTrimmedTotal() <= innerSummary; ++batch) {
            send(filler(10));
            paintSettled(upper());
            if (buffer().linesTrimmedTotal() != trimmed) {
                trimmed = buffer().linesTrimmedTotal();
                ++trims;
                if (trimmed <= innerSummary) {
                    QVERIFY2(rowOf(qsl("Outer")) < 0 && rowOf(qsl("Inner")) >= 0, "the first trim did not part the two summaries, so nothing here was tested");
                    QCOMPARE(heightOf(upper(), qsl("inner 120#")), 0);
                }
            }
        }
        QVERIFY2(trims >= 2, "one trim took both summaries, so nothing here was tested");
        QVERIFY2(rowOf(qsl("Inner")) < 0 && rowOf(qsl("inner 120#")) >= 0, "the trims did not leave the inner section without its summary");
        paintSettled(upper());
        for (int row = 0; row <= rowOf(qsl("inner 120#")); ++row) {
            if (buffer().paragraphHead(row) == row) {
                QVERIFY2(upper()->mIndex.height(row) > 0, qPrintable(buffer().lineBuffer.at(row)));
            }
        }
    }

    // With its own summary gone, the section inside must not be taken for part of the one before
    void test_aNestedSectionUnderAGaggedSummaryIsNotAdopted()
    {
        send(marked(QString(),
                    details(qsl("First"), qsl("first line\n")) + qsl("<details>\n<summary>Outer</summary>\n<details>\n<summary>Inner</summary>\ninner line\n</details>\nouter tail\n</details>\n")));
        paintSettled(upper());
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("Outer")))));
        paintSettled(upper());
        QVERIFY(folded(qsl("First")));
        QVERIFY2(heightOf(upper(), qsl("Inner")) > 0, "the inner summary is hidden under the section before it");
        QVERIFY(folded(qsl("Inner")));
        QCOMPARE(heightOf(upper(), qsl("inner line")), 0);
        QVERIFY(heightOf(upper(), qsl("outer tail")) > 0);
    }

    // A screen reader asks before it scrolls to a line; a folded one must not answer that it is on screen
    void test_aFoldedLineIsNotInView()
    {
        feedLoot();
        QVERIFY(upper()->lineVisible(rowOf(qsl("Loot"))));
        QVERIFY(!upper()->lineVisible(rowOf(qsl("a sword"))));
    }

    void test_tabWrapsAmongLinksAndSummaries()
    {
        send(marked(QString(), qsl("a [go](send:go) link\n")) + qsl("the middle\n") + section(qsl("Loot"), qsl("a sword\n")) + section(qsl("Roads"), qsl("a lane\n")) + qsl("the end\n"));
        paintSettled(upper());
        // A link above and a summary below: the summary is next, not the link the search went round to
        caretOn(qsl("the middle"));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("Roads")));
        // Past the last of both, round to the first of both
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("a go link")));
        QVERIFY(buffer().getFocusedLink() != 0);
        // And back round the other way, to the last
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(caretLine(), rowOf(qsl("Roads")));
        QCOMPARE(buffer().getFocusedLink(), 0);
    }

    void test_tabWithOnlyASummaryStaysOnIt()
    {
        send(qsl("before it\n") + section(qsl("Loot"), qsl("a sword\n")) + qsl("after it\n"));
        paintSettled(upper());
        caretOn(qsl("before it"));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        press(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        QVERIFY(folded(qsl("Loot")));
    }

    void test_tabPassesASummaryThatIsFoldedAway()
    {
        send(qsl("before it\n") + marked(QString(), qsl("<details>\n<summary>Outer</summary>\nouter line\n<details>\n<summary>Inner</summary>\ninner line\n</details>\n</details>\n"))
             + marked(QString(), qsl("after it [go](send:go) on\n")));
        paintSettled(upper());
        caretOn(qsl("before it"));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("Outer")));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("after it")));
        QVERIFY(folded(qsl("Outer")));
    }

    void test_revealingAHiddenSummaryOpensOnlyWhatHidesIt()
    {
        send(marked(QString(), qsl("<details>\n<summary>Outer</summary>\nouter line\n<details>\n<summary>Inner</summary>\ninner line\n</details>\n</details>\n")));
        paintSettled(upper());
        QSignalSpy changes(&upper()->sections(), &TDocumentSections::foldChanged);
        QVERIFY(upper()->sections().reveal(buffer(), rowOf(qsl("Inner"))));
        paintSettled(upper());
        QCOMPARE(changes.count(), 1);
        QVERIFY(!folded(qsl("Outer")));
        QVERIFY(folded(qsl("Inner")));
        QVERIFY(heightOf(upper(), qsl("Inner")) > 0);
        QCOMPARE(heightOf(upper(), qsl("inner line")), 0);
    }

    // A trigger that only colours a summary leaves it a summary, and what the player chose for it
    void test_recolouringASummaryKeepsItsFold()
    {
        send(section(qsl("Loot"), qsl("a sword\n")) + section(qsl("Roads"), qsl("a lane\n")));
        paintSettled(upper());
        setFolded(qsl("Roads"), false);
        QSignalSpy lost(&upper()->sections(), &TDocumentSections::summaryLost);
        for (const QString& summary : {qsl("Loot"), qsl("Roads")}) {
            QVERIFY(runLua(qsl("moveCursor(0, %1) selectString('%2', 1) setFgColor(255, 0, 0) deselect() resetFormat()").arg(rowOf(summary)).arg(summary)));
        }
        paintSettled(upper());
        QCOMPARE(lost.count(), 0);
        QVERIFY(folded(qsl("Loot")));
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QVERIFY(!folded(qsl("Roads")));
        QVERIFY(heightOf(upper(), qsl("a lane")) > 0);
    }

    void test_aNewSectionAfterAClearFoldsAndUnfolds()
    {
        send(section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        setFolded(qsl("Loot"), false);
        QVERIFY(runLua(qsl("clearWindow()")));
        paintSettled(upper());
        send(section(qsl("Roads"), qsl("a lane\n")));
        paintSettled(upper());
        QVERIFY(folded(qsl("Roads")));
        QCOMPARE(heightOf(upper(), qsl("a lane")), 0);
        click(pointOn(qsl("Roads")));
        paintSettled(upper());
        QVERIFY(!folded(qsl("Roads")));
        QVERIFY(heightOf(upper(), qsl("a lane")) > 0);
    }

    void test_gaggingALineInsideLeavesTheRestFolded()
    {
        send(section(qsl("Loot"), qsl("a sword\na dagger\na shield\n")) + qsl("after it\n"));
        paintSettled(upper());
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("a dagger")))));
        paintSettled(upper());
        QCOMPARE(rowOf(qsl("a dagger")), -1);
        QVERIFY(folded(qsl("Loot")));
        QCOMPARE(heightOf(upper(), qsl("a sword")), 0);
        QCOMPARE(heightOf(upper(), qsl("a shield")), 0);
        QVERIFY(heightOf(upper(), qsl("after it")) > 0);
        QCOMPARE(upper()->sections().lastRowOf(buffer(), rowOf(qsl("Loot"))), rowOf(qsl("a shield")));
    }

    void test_aFoldedSectionArrivingInPiecesIsReadOnce()
    {
        mpHost->mAnnounceIncomingText = true;
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(qsl("\x1b]67;1\x1b\\<details>\n<summary>Loot</summary>\nline one#\n"));
        send(qsl("line two#\nline three#\n"));
        send(qsl("</details>\nafter it\n\x1b]67;0\x1b\\"));
        QCOMPARE(smAnnouncements.size(), 2);
        QVERIFY2(smAnnouncements.constFirst().contains(TDocumentSections::spokenFoldedSummary(qsl("Loot"))), qPrintable(smAnnouncements.constFirst()));
        QVERIFY2(!smAnnouncements.constFirst().contains(qsl("line one#")), qPrintable(smAnnouncements.constFirst()));
        QCOMPARE(smAnnouncements.constLast(), qsl("after it"));
    }

    // A gag has the record read again; a key that comes before the next paint must still find the section folded
    void test_aGagLeavesNoMomentWhenNothingIsFolded()
    {
        send(qsl("an early line\n") + section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        QVERIFY(upper()->lineHidden(rowOf(qsl("a sword"))));
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("an early line")))));
        QVERIFY(upper()->lineHidden(rowOf(qsl("a sword"))));
        QVERIFY(upper()->sections().summary(buffer(), rowOf(qsl("Loot"))));
    }

    void test_theCaretOnASummaryIsDrawnOnItsTriangle()
    {
        send(qsl("before it\n") + section(qsl("Loot"), qsl("a sword\n")));
        paintSettled(upper());
        caretOn(qsl("before it"));
        press(Qt::Key_Tab);
        QCOMPARE(caretLine(), rowOf(qsl("Loot")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const QRectF box = triangleBox(upper(), qsl("Loot"));
        const QImage image = upper()->grab().toImage();
        // The box's lower right corner, which a folded section's triangle does not reach: its strokes end on the left
        QCOMPARE(pixelAt(image, box.right() - 1, box.bottom() - 1), style.caret.rgb());
        QVERIFY2(pixelAt(image, box.center().x() + style.disclosureSize / 4.0 - 1, box.center().y()) != style.caret.rgb(), "the caret's block covers the triangle");
        QVERIFY2(pixelAt(image, textLeft(upper(), qsl("Loot")) + 1, box.bottom() - 1) != style.caret.rgb(), "the caret is drawn on the summary's first letter");
    }
};

#include "DocumentSectionsTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentSectionsTest)

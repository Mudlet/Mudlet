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

    void test_aRowKnowsWhetherItsMessageIsMarked()
    {
        send(qsl("plain one\n") + marked(QString(), qsl("quiet\n")) + marked(qsl("mark=info"), qsl("noted\n")));
        QVERIFY(!documentMarks::rowMarked(buffer(), rowOf(qsl("plain one"))));
        QVERIFY(!documentMarks::rowMarked(buffer(), rowOf(qsl("quiet"))));
        QVERIFY(documentMarks::rowMarked(buffer(), rowOf(qsl("noted"))));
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

    void test_withNoMarkNothingMoves()
    {
        send(qsl("plain words\n") + marked(QString(), qsl("quiet words\n")));
        paintSettled(upper());
        const int rebuilds = upper()->mRebuildCount;
        send(qsl("more plain\n") + marked(qsl("mark=none"), qsl("still quiet\n")));
        paintSettled(upper());
        QCOMPARE(upper()->mRebuildCount, rebuilds);
        QCOMPARE(textLeft(upper(), qsl("still quiet")), qreal(upper()->style().sideMargin));
    }

    void test_onlyAMarkedMessageMovesOver()
    {
        send(qsl("before\n"));
        paintSettled(upper());
        const qreal left = textLeft(upper(), qsl("before"));
        const int rebuilds = upper()->mRebuildCount;
        send(marked(qsl("mark=ok"), qsl("hello\n")) + qsl("after\n"));
        paintSettled(upper());
        QCOMPARE(textLeft(upper(), qsl("before")), left);
        QCOMPARE(textLeft(upper(), qsl("after")), left);
        QCOMPARE(textLeft(upper(), qsl("hello")), left + upper()->style().markGutterWidth);
        QCOMPARE(upper()->mRebuildCount, rebuilds);
    }

    void test_plainTextBetweenMarksStaysAtTheEdge()
    {
        send(marked(qsl("mark=ok"), qsl("marked first\n")) + qsl("plain between\n") + marked(qsl("mark=warn"), qsl("marked second\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        QCOMPARE(textLeft(upper(), qsl("plain between")), qreal(style.sideMargin));
        QCOMPARE(textLeft(upper(), qsl("marked first")), qreal(style.sideMargin + style.markGutterWidth));
        QCOMPARE(textLeft(upper(), qsl("marked second")), qreal(style.sideMargin + style.markGutterWidth));
    }

    // Ordinary play beside marks: whatever completes a prompt, every line not of a marked message starts in one column
    void test_promptsStatusLinesAndYourInputStayAtTheEdge()
    {
        send(marked(qsl("mark=ok"), qsl("a marked message\n")) + qsl("[ HP 235/235 | SP 90/90 ]\n"));
        QString first = qsl("first command");
        mpConsole->printCommand(first);
        send(qsl("Your score report.\n"));
        // A prompt as a game ends it, with telnet's Go Ahead, which the next command completes
        QByteArray prompt = QByteArray("prompt> ") + QByteArray("\xff\xf9", 2);
        mpHost->mTelnet.loopbackTest(prompt);
        QTest::qWait(600);
        settle();
        QString second = qsl("second command");
        mpConsole->printCommand(second);
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const qreal edge = style.sideMargin;
        QCOMPARE(textLeft(upper(), qsl("a marked message")), edge + style.markGutterWidth);
        QCOMPARE(textLeft(upper(), qsl("[ HP 235/235")), edge);
        QCOMPARE(textLeft(upper(), qsl("first command")), edge);
        QCOMPARE(textLeft(upper(), qsl("Your score report.")), edge);
        QVERIFY2(buffer().lineBuffer.at(rowOf(qsl("second command"))).startsWith(qsl("prompt> ")), "the command did not complete the prompt, so that case was not tested");
        QCOMPARE(textLeft(upper(), qsl("second command")), edge);
    }

    void test_aClearGapSeparatesTheMarkFromTheText()
    {
        send(marked(qsl("mark=ok"), qsl("given room\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const qreal dotRight = gutterX(upper()) + 0.5 + style.markDotSize / 2.0;
        const qreal gap = textLeft(upper(), qsl("given room")) - dotRight;
        QVERIFY2(gap >= style.monoCellWidth - 1, qPrintable(qsl("a gap of %1 after the dot, with cells %2 wide").arg(gap).arg(style.monoCellWidth)));
    }

    void test_theDotIsDrawnInTheMarksColour()
    {
        send(marked(qsl("mark=ok"), qsl("first of two\nsecond of two\n")));
        paintSettled(upper());
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        QCOMPARE(pixelAt(image, gutterX(upper()), firstLineMiddle(upper(), qsl("first of two"))), colourOf(style, TMarkdownMark::Kind::Ok).rgb());
        QCOMPARE(pixelAt(image, gutterX(upper()), firstLineMiddle(upper(), qsl("second of two"))), style.background.rgb());
    }

    // So that error, warn and neutral do not rest on colour alone
    void test_eachMarkHasItsOwnShape()
    {
        send(marked(qsl("mark=ok"), qsl("shape ok\n")) + qsl("break\n") + marked(qsl("mark=warn"), qsl("shape warn\n")) + qsl("break\n") + marked(qsl("mark=error"), qsl("shape error\n"))
             + qsl("break\n") + marked(qsl("mark=neutral"), qsl("shape neutral\n")));
        paintSettled(upper());
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        // Inked or not at four pixels: up and left of the dot's middle, down and left, straight above, and the middle
        auto signature = [&](const QString& text) {
            const qreal x = gutterX(upper());
            const qreal y = std::round(firstLineMiddle(upper(), text));
            auto inked = [&](const qreal px, const qreal py) {
                return uiDesign::contrastRatio(QColor::fromRgb(pixelAt(image, px, py)), style.background) > 1.5 ? qsl("1") : qsl("0");
            };
            return inked(x - 3, y - 3) + inked(x - 3, y + 2) + inked(x, y - 3) + inked(x, y);
        };
        QCOMPARE(signature(qsl("shape ok")), qsl("1111"));
        QCOMPARE(signature(qsl("shape warn")), qsl("0111"));
        QCOMPARE(signature(qsl("shape error")), qsl("0011"));
        QCOMPARE(signature(qsl("shape neutral")), qsl("0001"));
    }

    void test_busyIsARing()
    {
        send(marked(qsl("mark=busy"), qsl("forging\n")));
        paintSettled(upper());
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        const qreal y = firstLineMiddle(upper(), qsl("forging"));
        // Antialiasing may tint it a shade, but the middle of a ring is not inked as a dot's is
        const QColor middle = QColor::fromRgb(pixelAt(image, gutterX(upper()), y));
        QVERIFY2(uiDesign::contrastRatio(middle, style.background) < 1.5, qPrintable(middle.name()));
        bool inked = false;
        for (qreal dx = 1; dx <= style.markDotSize / 2.0 + 1; dx += 0.5) {
            inked = inked || pixelAt(image, gutterX(upper()) + dx, y) == style.foreground.rgb();
        }
        QVERIFY2(inked, "no pixel of the ring was drawn in the text colour");
    }

    void test_aBusyMarkPulsesOnlyWithBlinkingTextOn()
    {
        send(marked(qsl("mark=ok"), qsl("a settled job\n")));
        mpHost->setEnableBlinkText(true);
        paintSettled(upper());
        QVERIFY2(!upper()->mBlinkRegistered, "a settled mark asked for the blink timer");
        send(marked(qsl("id=job:mark=busy"), qsl("a job under way\n")));
        paintSettled(upper());
        QVERIFY2(upper()->mBlinkRegistered, "a busy mark did not ask for the blink timer with blinking text on");
        send(change(qsl("job"), qsl("ok")));
        paintSettled(upper());
        QVERIFY2(!upper()->mBlinkRegistered, "a busy mark that turned ok kept the blink timer");
        send(change(qsl("job"), qsl("busy")));
        paintSettled(upper());
        QVERIFY(upper()->mBlinkRegistered);
        mpHost->setEnableBlinkText(false);
        paintSettled(upper());
        QVERIFY2(!upper()->mBlinkRegistered, "a busy mark kept the blink timer with blinking text off");
    }

    void test_aBusyRingFadesWithThePulse()
    {
        send(marked(qsl("mark=busy"), qsl("pulsing\n")));
        paintSettled(upper());
        const int head = buffer().paragraphHead(rowOf(qsl("pulsing")));
        const TParagraphLayout* layout = upper()->cachedLayout(head);
        QVERIFY(layout);
        const TDocumentStyle& style = upper()->style();
        const TParagraphDecor decor{documentMarks::gutterFor(buffer(), head, buffer().paragraphLast(head))};
        auto drawnAt = [&](const qreal opacity) {
            QImage image(upper()->width(), layout->height(), QImage::Format_ARGB32);
            image.fill(style.background);
            QPainter painter(&image);
            layout->draw(painter, QPointF(0, 0), buffer(), head, opacity, opacity, QPoint(-1, -1), decor);
            painter.end();
            return image;
        };
        const QImage full = drawnAt(1.0);
        const QImage faded = drawnAt(0.25);
        // The ring's left edge, on the dot's row
        const int y = qRound(layout->cellRect(0, 0).center().y());
        int x = static_cast<int>(gutterX(upper())) - style.markDotSize / 2;
        for (; x < gutterX(upper()) && QColor(full.pixel(x, y)) == style.background; ++x) {
        }
        QVERIFY2(x < gutterX(upper()), "no ring was drawn at full strength");
        const qreal strong = uiDesign::contrastRatio(QColor(full.pixel(x, y)), style.background);
        const qreal weak = uiDesign::contrastRatio(QColor(faded.pixel(x, y)), style.background);
        QVERIFY2(weak < strong, qPrintable(qsl("faded ring %1 against full %2").arg(weak).arg(strong)));
    }

    void test_joinedMessagesHaveALineBetween()
    {
        send(marked(qsl("mark=ok"), qsl("joined one\n")) + marked(qsl("mark=warn"), qsl("joined two\n")));
        send(marked(qsl("mark=ok"), qsl("apart one\n")) + qsl("between them\n") + marked(qsl("mark=warn"), qsl("apart two\n")));
        paintSettled(upper());
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        const qreal joined = (firstLineMiddle(upper(), qsl("joined one")) + firstLineMiddle(upper(), qsl("joined two"))) / 2;
        // Two pixels wide, either side of the dot's middle
        QCOMPARE(pixelAt(image, gutterX(upper()), joined), style.markLine.rgb());
        QCOMPARE(pixelAt(image, gutterX(upper()) - 1, joined), style.markLine.rgb());
        // From the first dot down, which its own paragraph draws
        QCOMPARE(pixelAt(image, gutterX(upper()), std::round(firstLineMiddle(upper(), qsl("joined one"))) + style.markDotSize / 2 + 2), style.markLine.rgb());
        const qreal apart = firstLineMiddle(upper(), qsl("between them"));
        QCOMPARE(pixelAt(image, gutterX(upper()), apart), style.background.rgb());
    }

    void test_aChangeRepaintsTheDot()
    {
        send(marked(qsl("id=job:mark=busy"), qsl("the job\n")));
        paintSettled(upper());
        const int rebuilds = upper()->mRebuildCount;
        const int remade = upper()->mRemadeCount;
        send(change(qsl("job"), qsl("ok")));
        paintSettled(upper());
        const QImage image = upper()->grab().toImage();
        QCOMPARE(pixelAt(image, gutterX(upper()), firstLineMiddle(upper(), qsl("the job"))), colourOf(upper()->style(), TMarkdownMark::Kind::Ok).rgb());
        QCOMPARE(upper()->mRebuildCount, rebuilds);
        QCOMPARE(upper()->mRemadeCount, remade);
    }

    // A change arrives with no line, so nothing else may ask the view to paint
    void test_aChangeAloneAsksForAPaint()
    {
        send(marked(qsl("id=job:mark=busy"), qsl("waiting job\n")));
        paintSettled(upper());
        TMarkdownMark ok;
        ok.kind = TMarkdownMark::Kind::Ok;
        const quint32 message = const_cast<TMarkdown*>(buffer().markdown())->mMessages.change(qsl("job"), ok);
        QVERIFY(message);
        QSignalSpy painted(upper(), &TDocumentView::scrolled);
        emit mpConsole->model().mNotifier.markdownMarkChanged(message);
        settle();
        QVERIFY2(!painted.isEmpty(), "the view was not repainted for a changed mark");
    }

    void test_aChangeFromNoMarkMovesTheMessageOver()
    {
        send(marked(qsl("id=job"), qsl("quiet job\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        QCOMPARE(textLeft(upper(), qsl("quiet job")), qreal(style.sideMargin));
        send(change(qsl("job"), qsl("warn")));
        paintSettled(upper());
        QCOMPARE(textLeft(upper(), qsl("quiet job")), qreal(style.sideMargin + style.markGutterWidth));
        const QImage image = upper()->grab().toImage();
        QCOMPARE(pixelAt(image, gutterX(upper()), firstLineMiddle(upper(), qsl("quiet job"))), colourOf(style, TMarkdownMark::Kind::Warn).rgb());
        send(change(qsl("job"), qsl("none")));
        paintSettled(upper());
        QCOMPARE(textLeft(upper(), qsl("quiet job")), qreal(style.sideMargin));
    }

    // With no packet, nothing else throws the message's layout away
    void test_aChangeAloneLaysTheMessageOutAgain()
    {
        send(marked(qsl("id=job"), qsl("laid out once\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        QCOMPARE(textLeft(upper(), qsl("laid out once")), qreal(style.sideMargin));
        TMarkdownMark ok;
        ok.kind = TMarkdownMark::Kind::Ok;
        const quint32 message = const_cast<TMarkdown*>(buffer().markdown())->mMessages.change(qsl("job"), ok);
        QVERIFY(message);
        emit mpConsole->model().mNotifier.markdownMarkChanged(message);
        paintSettled(upper());
        QCOMPARE(textLeft(upper(), qsl("laid out once")), qreal(style.sideMargin + style.markGutterWidth));
    }

    void test_aChangeForAMessageThatIsGoneDoesNothing()
    {
        send(marked(qsl("id=job"), qsl("soon gone\n")));
        QVERIFY(runLua(qsl("clearWindow()")));
        send(marked(QString(), qsl("after the clear\n")) + change(qsl("job"), qsl("ok")));
        paintSettled(upper());
        QCOMPARE(rowOf(qsl("soon gone")), -1);
        QCOMPARE(gutterOf(qsl("after the clear")).mark.kind, TMarkdownMark::Kind::None);
        QCOMPARE(textLeft(upper(), qsl("after the clear")), qreal(upper()->style().sideMargin));
    }

    void test_theGutterIsRightOfTheTimestamps()
    {
        mpConsole->slot_toggleTimeStamps(true);
        send(marked(qsl("mark=error"), qsl("stamped\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const qreal x = style.sideMargin + style.timeStampWidth + style.markColumn;
        const QImage image = upper()->grab().toImage();
        QCOMPARE(pixelAt(image, x, firstLineMiddle(upper(), qsl("stamped"))), colourOf(style, TMarkdownMark::Kind::Error).rgb());
        mpConsole->slot_toggleTimeStamps(false);
    }

    void test_aTableInAMarkedMessageStillFits()
    {
        const QString wide = QString(qsl("a shield with a long name ")).repeated(12);
        send(marked(qsl("mark=info"), qsl("| Item | Qty |\n|---|--:|\n| sword | 1 |\n| %1 | 2 |\n").arg(wide)));
        paintSettled(upper());
        const int row = buffer().paragraphHead(rowOf(qsl("a shield with a long name")));
        const TParagraphLayout* layout = upper()->cachedLayout(row);
        QVERIFY(layout);
        // The buffer wraps so long a row, so the right-aligned cell ends on the paragraph's last row
        const int end = buffer().paragraphLast(row);
        const int column = static_cast<int>(buffer().lineBuffer.at(end).lastIndexOf(QChar('2')));
        QVERIFY(column >= 0);
        const QRectF last = layout->cellRect(end - row, column);
        // The cell's padding is inside the table, whose edge must stop at the side margin
        const qreal edge = last.right() + upper()->style().tableCellPadding;
        const qreal right = upper()->width() - upper()->style().sideMargin;
        QVERIFY2(edge <= right + 0.5, qPrintable(qsl("%1 past %2").arg(edge).arg(right)));
    }

    void test_bothPanesShowTheMark()
    {
        QStringList lines;
        for (int index = 1; index <= 120; ++index) {
            lines << qsl("filler %1").arg(index);
        }
        send(marked(qsl("mark=ok"), qsl("seen twice\n")) + lines.join(QChar::LineFeed) + QChar::LineFeed + marked(qsl("mark=ok"), qsl("newest\n")));
        QVERIFY(mpConsole->scrollUp(100));
        paintSettled(upper());
        paintSettled(lower());
        QVERIFY(lower()->isVisible());
        const QColor ok = colourOf(upper()->style(), TMarkdownMark::Kind::Ok);
        const QImage top = upper()->grab().toImage();
        const qreal y = firstLineMiddle(upper(), qsl("seen twice"));
        QVERIFY2(y >= 0 && y < upper()->height(), "the first marked message is not in the upper pane");
        QCOMPARE(pixelAt(top, gutterX(upper()), y), ok.rgb());
        const QImage bottom = lower()->grab().toImage();
        const qreal newest = firstLineMiddle(lower(), qsl("newest"));
        QVERIFY2(newest >= 0 && newest < lower()->height(), "the newest message is not in the lower pane");
        QCOMPARE(pixelAt(bottom, gutterX(lower()), newest), ok.rgb());
    }

    void test_theCaretReachingAMarkedMessageSaysItsName()
    {
        send(marked(qsl("mark=warn"), qsl("careful now\nmore of it\n")));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        TMarkdownMark warn;
        warn.kind = TMarkdownMark::Kind::Warn;
        const QString name = documentMarks::spokenName(warn);
        mpHost->setCaretEnabled(true);
        settle();
        moveCaretTo(qsl("careful now"));
        QCOMPARE(announced(name), 1);
        upper()->mpCaret->setPosition(rowOf(qsl("careful now")), 3);
        upper()->updateCaret();
        settle();
        QCOMPARE(announced(name), 1);
        moveCaretTo(qsl("more of it"));
        QCOMPARE(announced(name), 1);
        moveCaretTo(qsl("careful now"));
        QCOMPARE(announced(name), 1);
    }

    void test_theCaretComingIntoAMarkedMessageFromBelowSaysItsName()
    {
        send(marked(qsl("mark=warn"), qsl("careful now\nmore of it\n")) + qsl("plain after\n"));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        TMarkdownMark warn;
        warn.kind = TMarkdownMark::Kind::Warn;
        const QString name = documentMarks::spokenName(warn);
        mpHost->setCaretEnabled(true);
        settle();
        moveCaretTo(qsl("plain after"));
        QCOMPARE(announced(name), 0);
        moveCaretTo(qsl("more of it"));
        QCOMPARE(announced(name), 1);
        moveCaretTo(qsl("careful now"));
        QCOMPARE(announced(name), 1);
        moveCaretTo(qsl("plain after"));
        moveCaretTo(qsl("careful now"));
        QCOMPARE(announced(name), 2);
    }

    void test_arrivingTextSaysNoMarkName()
    {
        mpHost->mAnnounceIncomingText = true;
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        send(marked(qsl("mark=error"), qsl("ouch\n")));
        QCOMPARE(smAnnouncements, QStringList({qsl("ouch")}));
    }

    // A clear part way through a message leaves the rest of it still to come, with the same message id
    void test_aClearForgetsWhichMessageWasAnnounced()
    {
        send(qsl("\x1b]67;1;mark=warn\x1b\\before the clear\n"));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        mpHost->setCaretEnabled(true);
        settle();
        moveCaretTo(qsl("before the clear"));
        TMarkdownMark warn;
        warn.kind = TMarkdownMark::Kind::Warn;
        const QString name = documentMarks::spokenName(warn);
        QCOMPARE(announced(name), 1);
        QVERIFY(runLua(qsl("clearWindow()")));
        settle();
        send(qsl("after the clear\n\x1b]67;0\x1b\\"));
        paintSettled(upper());
        QCOMPARE(gutterOf(qsl("after the clear")).mark.kind, TMarkdownMark::Kind::Warn);
        moveCaretTo(qsl("after the clear"));
        QCOMPARE(announced(name), 2);
    }

    void test_aChangedMarkUnderTheCaretIsSaid()
    {
        send(marked(qsl("id=job:mark=busy"), qsl("compiling\n")) + marked(qsl("id=other:mark=info"), qsl("another job\n")));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        mpHost->setCaretEnabled(true);
        settle();
        moveCaretTo(qsl("compiling"));
        send(change(qsl("job"), qsl("ok")));
        TMarkdownMark ok;
        ok.kind = TMarkdownMark::Kind::Ok;
        QCOMPARE(announced(documentMarks::spokenName(ok)), 1);
        send(change(qsl("other"), qsl("error")));
        TMarkdownMark error;
        error.kind = TMarkdownMark::Kind::Error;
        QCOMPARE(announced(documentMarks::spokenName(error)), 0);
    }

    // Changed while caret mode was off, a mark is said when caret mode comes back to its message
    void test_aMarkChangedWhileCaretModeWasOffIsSaidOnReturning()
    {
        send(marked(qsl("id=job:mark=busy"), qsl("compiling\n")));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        mpHost->setCaretEnabled(true);
        settle();
        moveCaretTo(qsl("compiling"));
        mpHost->setCaretEnabled(false);
        settle();
        send(change(qsl("job"), qsl("ok")));
        TMarkdownMark ok;
        ok.kind = TMarkdownMark::Kind::Ok;
        QCOMPARE(announced(documentMarks::spokenName(ok)), 0);
        mpHost->setCaretEnabled(true);
        settle();
        QVERIFY2(upper()->mpCaret->mCaretLine == rowOf(qsl("compiling")), "caret mode came back on another line, so this proves nothing");
        QCOMPARE(announced(documentMarks::spokenName(ok)), 1);
    }

    void test_aMarkChangedWhileSpeechIsSilencedIsNotSaid()
    {
        send(marked(qsl("id=job:mark=busy"), qsl("compiling\n")) + qsl("a plain line\n"));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        mpHost->setCaretEnabled(true);
        settle();
        moveCaretTo(qsl("compiling"));
        mudlet::self()->slot_toggleSpeechSilenced();
        send(change(qsl("job"), qsl("ok")));
        TMarkdownMark ok;
        ok.kind = TMarkdownMark::Kind::Ok;
        QCOMPARE(announced(documentMarks::spokenName(ok)), 0);
        mudlet::self()->slot_toggleSpeechSilenced();
        moveCaretTo(qsl("a plain line"));
        moveCaretTo(qsl("compiling"));
        QCOMPARE(announced(documentMarks::spokenName(ok)), 1);
    }

    void test_aChangedMarkIsSaidWithTheCaretOnALaterLine()
    {
        send(marked(qsl("id=job:mark=busy"), qsl("line one of the job\nline two of the job\n")));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        mpHost->setCaretEnabled(true);
        settle();
        moveCaretTo(qsl("line two of the job"));
        send(change(qsl("job"), qsl("ok")));
        TMarkdownMark ok;
        ok.kind = TMarkdownMark::Kind::Ok;
        QCOMPARE(announced(documentMarks::spokenName(ok)), 1);
        // Taken away, the player hears that it went
        send(change(qsl("job"), qsl("none")));
        QCOMPARE(announced(documentMarks::spokenRemoval()), 1);
    }

    void test_aHiddenViewSaysNothingOfAChange()
    {
        send(marked(qsl("id=job:mark=busy"), qsl("a job behind the grid\n")));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        mpHost->setCaretEnabled(true);
        settle();
        moveCaretTo(qsl("a job behind the grid"));
        mpHost->setCaretEnabled(false);
        mpConsole->setDocumentShown(false);
        mpHost->setCaretEnabled(true);
        settle();
        upper()->mpCaret->setPosition(rowOf(qsl("a job behind the grid")), 0);
        smAnnouncements.clear();
        send(change(qsl("job"), qsl("ok")));
        TMarkdownMark ok;
        ok.kind = TMarkdownMark::Kind::Ok;
        QCOMPARE(announced(documentMarks::spokenName(ok)), 0);
    }

    void test_aHeaderlessTableSaysItsMarkOnce()
    {
        // A plain line after it, so caret mode starts there rather than on the table
        send(marked(qsl("mark=ok"), qsl("| | |\n|---|---|\n| sword | 1 |\n")) + qsl("after the table\n"));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        TMarkdownMark ok;
        ok.kind = TMarkdownMark::Kind::Ok;
        const int sword = rowOf(qsl("sword"));
        mpHost->setCaretEnabled(true);
        settle();
        for (const int row : {sword - 2, sword - 1, sword}) {
            upper()->mpCaret->setPosition(row, 0);
            upper()->updateCaret();
            settle();
        }
        QCOMPARE(announced(documentMarks::spokenName(ok)), 1);
    }

    // A table too wide to fit is drawn as sent, which gives its header and delimiter rows a height of their own
    void test_aWideHeaderlessTableHasOneDot()
    {
        const QString empty = QString(qsl("| ")).repeated(40) + qsl("|");
        const QString delimiter = QString(qsl("|---")).repeated(40) + qsl("|");
        QStringList cells;
        for (int index = 1; index <= 40; ++index) {
            cells << qsl("cell%1").arg(index);
        }
        const QString row = qsl("| ") + cells.join(qsl(" | ")) + qsl(" |");
        send(marked(qsl("mark=ok"), empty + QChar::LineFeed + delimiter + QChar::LineFeed + row + QChar::LineFeed));
        paintSettled(upper());
        // The buffer holds the delimiter as the grid draws it, so the rows are found from the first body row up
        const int first = buffer().paragraphHead(rowOf(qsl("cell40")));
        const int delimiterRow = buffer().paragraphHead(first - 1);
        const int header = buffer().paragraphHead(delimiterRow - 1);
        QVERIFY2(upper()->mIndex.height(header) > 0, "the table fitted, so nothing here was tested");
        int dots = 0;
        for (int head = header; head <= first; head = buffer().paragraphLast(head) + 1) {
            dots += documentMarks::gutterFor(buffer(), head, buffer().paragraphLast(head), &upper()->mIndex).dot ? 1 : 0;
        }
        QCOMPARE(dots, 1);
    }

    void test_aGagAboveTheCaretDoesNotRepeatTheName()
    {
        send(qsl("a line to gag\n") + marked(qsl("mark=warn"), qsl("careful now\n")));
        paintSettled(upper());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        TMarkdownMark warn;
        warn.kind = TMarkdownMark::Kind::Warn;
        mpHost->setCaretEnabled(true);
        settle();
        moveCaretTo(qsl("careful now"));
        QCOMPARE(announced(documentMarks::spokenName(warn)), 1);
        QVERIFY(runLua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("a line to gag")))));
        paintSettled(upper());
        upper()->mpCaret->setPosition(rowOf(qsl("careful now")), 3);
        upper()->updateCaret();
        settle();
        QCOMPARE(announced(documentMarks::spokenName(warn)), 1);
    }

    void test_aWrappedMessageHasItsDotOnItsFirstLine()
    {
        const QString words = QString(qsl("a long marked message that wraps ")).repeated(12);
        send(marked(qsl("mark=ok"), words + QChar::LineFeed));
        paintSettled(upper());
        const int head = buffer().paragraphHead(rowOf(qsl("a long marked message")));
        const TParagraphLayout* layout = upper()->cachedLayout(head);
        QVERIFY(layout);
        QVERIFY2(layout->height() > 3 * layout->cellRect(0, 0).height(), "the message did not wrap, so nothing here was tested");
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        QCOMPARE(pixelAt(image, gutterX(upper()), std::round(firstLineMiddle(upper(), qsl("a long marked message")))), colourOf(style, TMarkdownMark::Kind::Ok).rgb());
        QCOMPARE(pixelAt(image, gutterX(upper()), rowTop(upper(), head) + layout->height() / 2.0), style.background.rgb());
    }

    // A mark's dot is drawn with a filled brush just before the item's box is
    void test_anOpenTaskBoxInAMarkedMessageIsHollow()
    {
        send(marked(qsl("mark=ok"), qsl("- [ ] still to do\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const QImage image = upper()->grab().toImage();
        const qreal left = textLeft(upper(), qsl("still to do")) - 2 * style.columnWidth;
        const qreal y = std::round(firstLineMiddle(upper(), qsl("still to do")));
        QVERIFY2(pixelAt(image, std::round(left) + 0.5, y) != style.background.rgb(), "no box where the task's column starts");
        QCOMPARE(pixelAt(image, std::round(left) + style.taskBoxSize / 2.0, y), style.background.rgb());
    }

    void test_aQuoteBarInAMarkedMessageIsRightOfTheMark()
    {
        send(marked(qsl("mark=ok"), qsl("> quoted words\n")));
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const QImage image = upper()->grab().toImage();
        const qreal y = std::round(firstLineMiddle(upper(), qsl("quoted words")));
        QCOMPARE(pixelAt(image, style.sideMargin + style.markGutterWidth + 1, y), style.quoteBar.rgb());
        QVERIFY(pixelAt(image, style.sideMargin + 1, y) != style.quoteBar.rgb());
    }

    void test_aCodeBlockDoesNotCoverTheDot()
    {
        send(marked(qsl("mark=ok"), qsl("```\ncode line one\ncode line two\n```\n")) + marked(qsl("mark=ok"), qsl("after the code\n")));
        paintSettled(upper());
        const QImage image = upper()->grab().toImage();
        const TDocumentStyle& style = upper()->style();
        // The dot's right side, the part nearest the code panel
        const qreal right = gutterX(upper()) + style.markDotSize / 2 - 2;
        QCOMPARE(pixelAt(image, right, std::round(firstLineMiddle(upper(), qsl("code line one")))), colourOf(style, TMarkdownMark::Kind::Ok).rgb());
        const int second = buffer().paragraphHead(rowOf(qsl("code line two")));
        QCOMPARE(pixelAt(image, gutterX(upper()), rowTop(upper(), second) + 1), style.markLine.rgb());
    }

    void test_aHeaderlessTableGetsItsDot()
    {
        send(marked(qsl("mark=ok"), qsl("| | |\n|---|---|\n| sword | 1 |\n| shield | 2 |\n")));
        paintSettled(upper());
        const TMarkGutter sword = gutterOf(qsl("sword"));
        QCOMPARE(sword.mark.kind, TMarkdownMark::Kind::Ok);
        QVERIFY(sword.dot);
        QVERIFY(!gutterOf(qsl("shield")).dot);
        const QImage image = upper()->grab().toImage();
        const int row = buffer().paragraphHead(rowOf(qsl("sword")));
        QCOMPARE(pixelAt(image, gutterX(upper()), rowTop(upper(), row) + upper()->mIndex.height(row) / 2.0), colourOf(upper()->style(), TMarkdownMark::Kind::Ok).rgb());
    }

    // Painting asks this of every paragraph on screen, with the view's heights, where a wrapped paragraph's rows take none
    void test_theGutterBelowALongWrappedParagraphIsQuick()
    {
        mpConsole->buffer.setBufferSize(100000, 100);
        send(marked(qsl("mark=ok"), QString(qsl("many words wrapping ")).repeated(40000) + qsl("\n- the item after it\n")));
        paintSettled(upper());
        const int item = buffer().paragraphHead(rowOf(qsl("the item after it")));
        const int wrapped = item - buffer().paragraphHead(item - 1);
        QVERIFY2(wrapped > 2000, qPrintable(qsl("the paragraph wrapped to only %1 rows").arg(wrapped)));
        QElapsedTimer timer;
        timer.start();
        TMarkGutter gutter;
        for (int pass = 0; pass < 10; ++pass) {
            gutter = documentMarks::gutterFor(buffer(), item, buffer().paragraphLast(item), &upper()->mIndex);
        }
        const qint64 elapsed = timer.elapsed();
        QCOMPARE(gutter.mark.kind, TMarkdownMark::Kind::Ok);
        QVERIFY(!gutter.dot);
        QVERIFY2(elapsed < 1000, qPrintable(qsl("%1 ms for ten gutters").arg(elapsed)));
    }

    void test_aLongMarkedMessageIsJoinedAllAlongOrNotAtAll()
    {
        QStringList lines;
        for (int index = 1; index <= documentMarks::scmJoinWalkLimit + 50; ++index) {
            lines << qsl("long line #%1#").arg(index);
        }
        mpConsole->buffer.setBufferSize(documentMarks::scmJoinWalkLimit * 4, 100);
        send(marked(qsl("mark=warn"), qsl("the one before\n")) + marked(qsl("mark=info"), lines.join(QChar::LineFeed) + QChar::LineFeed) + marked(qsl("mark=ok"), qsl("the next one\n")));
        const TMarkGutter first = gutterOf(qsl("long line #1#"));
        const TMarkGutter last = gutterOf(qsl("long line #%1#").arg(documentMarks::scmJoinWalkLimit + 50));
        QVERIFY(first.dot);
        // Too long to walk, so joined to neither neighbour, from either end
        QVERIFY(!first.lineAbove);
        QVERIFY(!first.lineBelow);
        QVERIFY(!last.lineBelow);
        QVERIFY(!gutterOf(qsl("the one before")).lineBelow);
        QVERIFY(!gutterOf(qsl("the next one")).lineAbove);
    }

    void test_theGutterStaysOpenThroughARestyle()
    {
        send(marked(qsl("mark=ok"), qsl("restyled\n")));
        paintSettled(upper());
        mpConsole->slot_toggleTimeStamps(true);
        paintSettled(upper());
        mpConsole->slot_toggleTimeStamps(false);
        QFont display = mpHost->getDisplayFont();
        display.setPointSize(display.pointSize() + 3);
        QVERIFY(mpHost->setDisplayFont(display, Host::DisplayFontChange::UserChoice).first);
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        QCOMPARE(textLeft(upper(), qsl("restyled")), qreal(style.sideMargin + style.markGutterWidth));
        const QImage image = upper()->grab().toImage();
        QCOMPARE(pixelAt(image, gutterX(upper()), firstLineMiddle(upper(), qsl("restyled"))), colourOf(style, TMarkdownMark::Kind::Ok).rgb());
    }

    void test_aHiddenConsoleShowsItsFirstMarkWhenShown()
    {
        mpConsole->hide();
        // So the view has a rebuild waiting when the mark arrives
        mpConsole->slot_toggleTimeStamps(true);
        send(marked(qsl("mark=warn"), qsl("while hidden\n")));
        mpConsole->show();
        paintSettled(upper());
        const TDocumentStyle& style = upper()->style();
        const QImage image = upper()->grab().toImage();
        const qreal x = style.sideMargin + style.timeStampWidth + style.markColumn;
        QCOMPARE(pixelAt(image, x, firstLineMiddle(upper(), qsl("while hidden"))), colourOf(style, TMarkdownMark::Kind::Warn).rgb());
        mpConsole->slot_toggleTimeStamps(false);
    }

    void test_aTrimKeepsTheMarkOnWhatIsLeft()
    {
        TBuffer& rows = buffer();
        rows.setBufferSize(300, 50);
        QStringList lines;
        for (int index = 1; index <= 150; ++index) {
            lines << qsl("marked line #%1#").arg(index);
        }
        send(marked(qsl("mark=ok"), lines.join(QChar::LineFeed) + QChar::LineFeed));
        paintSettled(upper());
        const int rebuilds = upper()->mRebuildCount;
        const qint64 trimmed = rows.linesTrimmedTotal();
        QStringList filler;
        for (int index = 1; index <= 200; ++index) {
            filler << qsl("filler %1").arg(index);
        }
        send(filler.join(QChar::LineFeed) + QChar::LineFeed);
        QVERIFY2(rows.linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        QCOMPARE(rowOf(qsl("marked line #1#")), -1);
        int first = -1;
        for (int index = 1; index <= 150 && first < 0; ++index) {
            first = rowOf(qsl("marked line #%1#").arg(index)) >= 0 ? index : -1;
        }
        QVERIFY2(first > 0, "the trim took the whole message, so nothing here was tested");
        const TMarkGutter left = gutterOf(qsl("marked line #%1#").arg(first));
        QCOMPARE(left.mark.kind, TMarkdownMark::Kind::Ok);
        QVERIFY(left.dot);
        paintSettled(upper());
        QCOMPARE(upper()->mRebuildCount, rebuilds);
    }

    void test_theFirstMarkKeepsTheSplitWhereItWas()
    {
        QStringList lines;
        for (int index = 1; index <= 200; ++index) {
            lines << qsl("plain line %1").arg(index);
        }
        send(marked(qsl("id=early"), qsl("an early message\n")) + lines.join(QChar::LineFeed) + QChar::LineFeed);
        QVERIFY(mpConsole->scrollUp(50));
        paintSettled(upper());
        QVERIFY(lower()->isVisible());
        const int firstVisible = upper()->firstVisibleRow();
        send(marked(qsl("mark=ok"), qsl("the first mark\n")));
        paintSettled(upper());
        paintSettled(lower());
        QCOMPARE(upper()->firstVisibleRow(), firstVisible);
        send(change(qsl("early"), qsl("warn")));
        paintSettled(upper());
        QCOMPARE(upper()->firstVisibleRow(), firstVisible);
    }
};

#include "DocumentMarksTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentMarksTest)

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

#include <QApplication>
#include <QFontDatabase>
#include <QFontInfo>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TParagraphLayout.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

#include <algorithm>
#include <memory>

class DocumentViewTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentView");
    QString mpPort;
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    std::unique_ptr<TDocumentView> mpView;

    // Sends lines as the game would, inside OSC 67, waits for the last of them and tells the view
    void feed(const QStringList& lines)
    {
        TBuffer& buffer = mpConsole->buffer;
        const int before = static_cast<int>(buffer.lineBuffer.size());
        QByteArray data = (qsl("\x1b]67;1\x1b\\") + lines.join(QChar::LineFeed) + qsl("\n\x1b]67;0\x1b\\")).toUtf8();
        mpHost->mTelnet.loopbackTest(data);
        QTest::qWaitFor(
                [&]() {
                    return buffer.lineBuffer.size() >= before + lines.size();
                },
                5000);
        mpView->showNewLines();
    }

    static QStringList numbered(const int count, const QString& stem = qsl("Line"))
    {
        QStringList lines;
        for (int index = 1; index <= count; ++index) {
            lines << qsl("%1 %2 of some words").arg(stem).arg(index);
        }
        return lines;
    }

    // The console tells its view of each line that lands, the profile's own messages too; here the test does
    void paint()
    {
        QCoreApplication::processEvents();
        mpView->showNewLines();
        mpView->repaint();
    }

    int lastRowWithText() const
    {
        const TBuffer& buffer = mpConsole->buffer;
        int row = static_cast<int>(buffer.lineBuffer.size()) - 1;
        while (row > 0 && buffer.lineBuffer.at(row).isEmpty()) {
            --row;
        }
        return row;
    }

    // Each paragraph the view drew is the one the buffer has there now
    void verifyDrawnParagraphsMatchTheBuffer()
    {
        const TBuffer& buffer = mpConsole->buffer;
        for (int head = mpView->firstVisibleRow(); head >= 0 && head <= mpView->lastVisibleRow(); head = buffer.paragraphLast(head) + 1) {
            const TParagraphLayout* drawn = mpView->cachedLayout(head);
            QVERIFY2(drawn, qPrintable(qsl("nothing laid out for row %1").arg(head)));
            const TParagraphLayout fresh(buffer, head, mpView->style(), mpView->width(), false);
            QCOMPARE(drawn->displayText(), fresh.displayText());
        }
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
#ifdef INCLUDE_FONTS
        // No test binary runs src/main.cpp, which puts the bundled fonts where FontManager finds them
        QVERIFY(QFontDatabase::addApplicationFont(qsl(":/fonts/ttf-bitstream-vera-1.10/VeraMono.ttf")) != -1);
#endif
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        // Its empty welcome line, landing after a test's own lines, would be a row with no text below them
        mpServer->setSendsWelcome(false);
        mpServer->start(mpLocalhost, 0);
        mpPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        TestProfile::removeProfileDirectory(mpHostname);
        mpHost = TestProfile::create(mpHostname, mpLocalhost, mpPort);
        QVERIFY(mpHost);
        mpConsole = mpHost->mainConsoleView();
        // The connection notice lands when the connection is made, which can be after a test has fed its lines
        QVERIFY(QTest::qWaitFor(
                [this]() {
                    return mpConsole->buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("Open connection made"));
                },
                5000));
        mpView = std::make_unique<TDocumentView>(mpConsole, nullptr, false);
        mpView->resize(800, 400);
        mpView->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpView.get()));
    }

    void cleanup()
    {
        mpView.reset();
        mpHost = nullptr;
        mpConsole = nullptr;
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mpHostname);
    }

    // The demo is fed as Markdown from the game, which a profile with Markdown turned off shows as typed
    void test_theMarkdownDemoSaysWhenMarkdownIsTurnedOff()
    {
        mpHost->mEnableMarkdown = false;
        mpHost->send(qsl("!markdown-demo"));
        const QString shown = mpConsole->buffer.lineBuffer.join(QChar::LineFeed);
        QVERIFY2(shown.contains(qsl("The Markdown demo needs")), qPrintable(shown.right(400)));
        QVERIFY(!shown.contains(qsl("Markdown Text Examples")));
        QVERIFY(!shown.contains(qsl("!markdown-demo")));
    }

    // In the view's own style, made from the console's colours: the heading's loudest pixel is no louder than the
    // quiet colour, where a fifth level heading reaches the text's
    void test_aSixthLevelHeadingIsDrawnQuietly()
    {
        feed({qsl("##### fifth"), qsl("###### sixth")});
        paint();
        const int sixth = lastRowWithText();
        const int fifth = sixth - 1;
        QCOMPARE(static_cast<int>(mpConsole->buffer.markdownBlock(sixth)->level), 6);
        const TDocumentStyle& style = mpView->style();
        const QImage image = mpView->grab().toImage();
        const qreal ratio = image.devicePixelRatio();
        const auto loudest = [&](const int head) {
            const TParagraphLayout* layout = mpView->cachedLayout(head);
            qreal most = 1;
            if (!layout) {
                return most;
            }
            const int top = qRound((mpView->mIndex.top(head) - mpView->scrollOffset()) * ratio);
            const int bottom = std::min(image.height(), qRound(top + layout->height() * ratio));
            for (int y = std::max(0, top); y < bottom; ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    most = std::max(most, uiDesign::contrastRatio(QColor(image.pixel(x, y)), style.background));
                }
            }
            return most;
        };
        const qreal quiet = uiDesign::contrastRatio(style.headingMuted, style.background);
        QVERIFY2(loudest(sixth) > 2, "nothing was drawn for the sixth level heading");
        QVERIFY2(loudest(sixth) <= quiet + 0.3, qPrintable(qsl("the sixth level reaches %1:1, the quiet colour is %2:1").arg(loudest(sixth)).arg(quiet)));
        QVERIFY2(loudest(fifth) > quiet + 1, qPrintable(qsl("the fifth level reaches only %1:1").arg(loudest(fifth))));
    }

    void test_theProseFontIsTheMainWindowFont()
    {
        const QFont console = mpConsole->font();
        QCOMPARE(mpView->style().prose.family(), console.family());
        QCOMPARE(mpView->style().prose.pointSizeF(), console.pointSizeF());
        QCOMPARE(mpView->style().mono.family(), console.family());
        QCOMPARE(mpView->style().mono.pointSizeF(), console.pointSizeF());
    }

    void test_aNewMainWindowFontRestylesTheView()
    {
        QFont display = mpHost->getDisplayFont();
        display.setPointSize(display.pointSize() + 3);
        QVERIFY(mpHost->setDisplayFont(display, Host::DisplayFontChange::UserChoice).first);
        mpView->restyle();
        QCOMPARE(mpView->style().prose.family(), mpConsole->font().family());
        QCOMPARE(mpView->style().prose.pointSizeF(), mpConsole->font().pointSizeF());
    }

    void test_itFollowsNewLines()
    {
        feed(numbered(200));
        paint();
        QVERIFY(mpView->atTail());
        QCOMPARE(mpView->lastVisibleRow(), lastRowWithText());
        const qint64 offset = mpView->scrollOffset();
        feed(numbered(10, qsl("More")));
        paint();
        QVERIFY(mpView->atTail());
        QVERIFY(mpView->scrollOffset() > offset);
        QCOMPARE(mpView->lastVisibleRow(), lastRowWithText());
    }

    void test_onlyWhatIsOnScreenIsLaidOut()
    {
        feed(numbered(5000));
        paint();
        QVERIFY2(mpView->mLaidOutCount < 200, qPrintable(qsl("%1 paragraphs laid out").arg(mpView->mLaidOutCount)));
        feed({QString(10000, QChar('w'))});
        paint();
        QVERIFY2(mpView->mLaidOutCount < 210, qPrintable(qsl("%1 paragraphs laid out").arg(mpView->mLaidOutCount)));
        QVERIFY(mpView->atTail());
    }

    void test_scrolledBackItStaysPut()
    {
        feed(numbered(200));
        paint();
        mpView->scrollByPixels(-600);
        paint();
        QVERIFY(!mpView->atTail());
        const int first = mpView->firstVisibleRow();
        const TDocumentView::Hit before = mpView->paragraphAt(QPoint(10, 0));
        feed(numbered(50, qsl("Later")));
        paint();
        QVERIFY(!mpView->atTail());
        QCOMPARE(mpView->firstVisibleRow(), first);
        const TDocumentView::Hit after = mpView->paragraphAt(QPoint(10, 0));
        QCOMPARE(after.head, before.head);
        QCOMPARE(after.inParagraph, before.inParagraph);
    }

    // The buffer trims while the player is scrolled back, as a full buffer does in a flood
    void test_aTrimLeavesTheScrolledBackTextInPlace()
    {
        TBuffer& buffer = mpConsole->buffer;
        buffer.setBufferSize(300, 50);
        feed(numbered(290));
        paint();
        mpView->scrollByPixels(-600);
        paint();
        const QString shown = buffer.lineBuffer.at(mpView->firstVisibleRow());
        const QPointF where = mpView->paragraphAt(QPoint(10, 0)).inParagraph;
        const int remade = mpView->mRemadeCount;
        // Followed row for row, a trim leaves what is on screen laid out
        const int laidOut = mpView->mLaidOutCount;
        const qint64 trimmed = buffer.linesTrimmedTotal();
        feed(numbered(100, qsl("Flood")));
        QVERIFY2(buffer.linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        paint();
        QCOMPARE(buffer.lineBuffer.at(mpView->firstVisibleRow()), shown);
        QCOMPARE(mpView->paragraphAt(QPoint(10, 0)).inParagraph, where);
        QCOMPARE(mpView->mRemadeCount, remade);
        QCOMPARE(mpView->mLaidOutCount, laidOut);
        verifyDrawnParagraphsMatchTheBuffer();
    }

    void test_editedRowsAreLaidOutAgain()
    {
        feed(numbered(30));
        paint();
        TLuaInterpreter* lua = mpHost->getLuaInterpreter();
        const int deleted = mpView->lastVisibleRow() - 3;
        const int rowsBefore = static_cast<int>(mpConsole->buffer.lineBuffer.size());
        QVERIFY(lua->compileAndExecuteScript(qsl("moveCursor(0, %1) deleteLine()").arg(deleted)));
        QCOMPARE(mpConsole->buffer.lineBuffer.size(), rowsBefore - 1);
        paint();
        verifyDrawnParagraphsMatchTheBuffer();
        mpConsole->setWrapAt(10);
        const int rowsBeforeWrap = static_cast<int>(mpConsole->buffer.lineBuffer.size());
        QVERIFY(lua->compileAndExecuteScript(qsl("wrapLine('main', %1)").arg(mpView->lastVisibleRow() - 2)));
        QVERIFY2(mpConsole->buffer.lineBuffer.size() > rowsBeforeWrap, "wrapLine() split nothing, so nothing here was tested");
        paint();
        verifyDrawnParagraphsMatchTheBuffer();
        QCOMPARE(mpView->lastVisibleRow(), lastRowWithText());
    }

    void test_aResizeKeepsThePlace()
    {
        feed(numbered(300, qsl("A longer line that the narrower view has to wrap onto a second line, number")));
        paint();
        mpView->scrollByPixels(-900);
        paint();
        const int first = mpView->firstVisibleRow();
        mpView->resize(400, 400);
        QCoreApplication::processEvents();
        paint();
        QCOMPARE(mpView->firstVisibleRow(), first);
        mpView->scrollToTail();
        mpView->resize(800, 400);
        QCoreApplication::processEvents();
        paint();
        QVERIFY(mpView->atTail());
        QCOMPARE(mpView->lastVisibleRow(), lastRowWithText());
    }

    void test_scrollToRowPutsItAtTheBottom()
    {
        feed(numbered(300));
        paint();
        mpView->scrollToRow(100);
        paint();
        QCOMPARE(mpView->lastVisibleRow(), mpConsole->buffer.paragraphLast(100));
        QVERIFY(!mpView->atTail());
        mpView->scrollToRow(lastRowWithText());
        paint();
        QVERIFY(mpView->atTail());
    }

    // In a paragraph taller than the view, the row asked for is what comes into view, not the paragraph's tail
    void test_scrollToRowShowsTheRowOfATallParagraph()
    {
        feed(numbered(50));
        QStringList words;
        for (int index = 1; index <= 800; ++index) {
            words << qsl("word%1").arg(index);
        }
        feed({words.join(QChar::Space)});
        feed(numbered(50, qsl("After")));
        paint();
        const TBuffer& buffer = mpConsole->buffer;
        int head = -1;
        for (int row = 0; row < static_cast<int>(buffer.lineBuffer.size()); ++row) {
            if (buffer.lineBuffer.at(row).contains(qsl("word1 "))) {
                head = row;
                break;
            }
        }
        QVERIFY(head >= 0);
        QVERIFY2(buffer.paragraphLast(head) > head + 2, "the long line did not wrap");
        mpView->scrollToRow(head);
        paint();
        QVERIFY2(mpView->mIndex.height(head) > mpView->height(), "the paragraph fits the view, so this proves nothing");
        const TParagraphLayout* layout = mpView->cachedLayout(head);
        QVERIFY(layout);
        const qreal rowTop = mpView->mIndex.top(head) + layout->cellRect(0, 0).top();
        QVERIFY2(rowTop >= mpView->scrollOffset() && rowTop < mpView->scrollOffset() + mpView->height(),
                 qPrintable(qsl("the row's top %1 is not in the view from %2").arg(rowTop).arg(mpView->scrollOffset())));
    }

    // The game is told this many columns and sizes its rules to them. A whole-pixel average falls short of the real
    // advance of Bitstream Vera Sans Mono at 14 points, so the view would claim columns that no line has room for.
    void test_aLineAsWideAsTheNominalGridFitsOnOneLine()
    {
        const QFont vera(qsl("Bitstream Vera Sans Mono"), 14);
        if (QFontInfo(vera).family() != vera.family()) {
            QSKIP("Bitstream Vera Sans Mono is not bundled in this build");
        }
        QVERIFY(mpHost->setDisplayFont(vera).first);
        mpView->restyle();
        paint();
        const TDocumentStyle& style = mpView->style();
        const int columns = mpView->nominalGridSize().width();
        QVERIFY(columns > 0);
        QCOMPARE(mpView->nominalGridSize().height(), mpView->height() / style.monoCellHeight);
        mpConsole->setWrapAt(1000);
        const QString full(columns, QLatin1Char('x'));
        QByteArray data = (qsl("x\n") + full + qsl("\n") + full + qsl("x\n")).toUtf8();
        mpHost->mTelnet.loopbackTest(data);
        TBuffer& buffer = mpConsole->buffer;
        QVERIFY(QTest::qWaitFor(
                [&]() {
                    return buffer.lineBuffer.contains(full + qsl("x"));
                },
                5000));
        const int over = static_cast<int>(buffer.lineBuffer.lastIndexOf(full + qsl("x")));
        const int exact = static_cast<int>(buffer.lineBuffer.lastIndexOf(full));
        const int single = exact - 1;
        QCOMPARE(buffer.lineBuffer.at(single), qsl("x"));
        const auto heightOf = [&](const int head) {
            return TParagraphLayout(buffer, head, style, mpView->width(), false).height();
        };
        QCOMPARE(heightOf(exact), heightOf(single));
        QVERIFY2(heightOf(over) > heightOf(single), "one more character than the grid still fits, so the grid is too narrow");
    }

    void test_aClearedBufferEmptiesTheView()
    {
        feed(numbered(50));
        paint();
        QVERIFY(mpView->documentHeight() > 0);
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()")));
        paint();
        QCOMPARE(mpView->documentHeight(), 0);
        feed(numbered(3));
        paint();
        QCOMPARE(mpView->lastVisibleRow(), lastRowWithText());
    }

    void test_theTimestampGutterAppears()
    {
        feed(numbered(5));
        paint();
        const int head = mpView->firstVisibleRow();
        QVERIFY(mpView->cachedLayout(head));
        const qreal without = mpView->cachedLayout(head)->cellRect(0, 0).left();
        mpConsole->model().mShowTimeStamps = true;
        mpView->restyle();
        paint();
        QVERIFY(mpView->cachedLayout(head));
        QCOMPARE(mpView->cachedLayout(head)->cellRect(0, 0).left(), without + mpView->style().timeStampWidth);
    }
};

#include "DocumentViewTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentViewTest)

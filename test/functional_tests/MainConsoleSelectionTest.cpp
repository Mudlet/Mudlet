/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Makers                                   *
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
#include <QAction>
#include <QClipboard>
#include <QFileInfo>
#include <QMenu>
#include <QPointer>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <algorithm>
#include <chrono>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "TAccessibleTextEdit.h"
#include "TBuffer.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TTextEdit.h"
#include "TelnetServerStub.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// Regression test for #3922: left-clicking into the main console to give it
// focus must not leave a one-character selection behind. Such a stray
// selection hijacks Ctrl+C away from the command line (TCommandLine prioritises
// any console selection over the input box).
class MainConsoleSelectionTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = "Test-Selection";
    QString mpPort; // assigned the stub's actual ephemeral port in init()
    const QString mpLocalhost = "localhost";

    // Send a screenful of text so a click in the middle of the upper pane lands
    // on a real, filled line rather than empty space.
    QString fillerText() const
    {
        const QString line = QString(100, QLatin1Char('X'));
        QString message;
        for (int i = 0; i < 80; ++i) {
            message.append(line);
            message.append(QStringLiteral("\r\n"));
        }
        return message;
    }

    TTextEdit* upperPane() const
    {
        auto host = mudlet::self()->getActiveHost();
        if (!host || !host->mainConsoleView()) {
            return nullptr;
        }
        return host->mainConsoleView()->mUpperPane;
    }

    void sendMouse(QWidget* w, QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons buttons, const QPointF& localPos, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        const QPointF globalPos = w->mapToGlobal(localPos.toPoint());
        QMouseEvent event(type, localPos, globalPos, button, buttons, modifiers);
        QApplication::sendEvent(w, &event);
    }

    // Prose rather than fillerText(), so a copy that stops at the pointer's
    // column or at a word boundary shows up in the text, and numbered so a copy
    // of the wrong line does too. Two digits throughout, so the columns the
    // tests name hold on every line.
    static constexpr int scmProseFirstNumber = 10;
    static constexpr int scmProseLastNumber = 89;
    QString proseLine(int number) const { return qsl("%1 way off in the distance you faintly hear a grandfather clock strike eleven").arg(number); }

    // The release lands in another window of this application, as when a popup takes it
    void releaseElsewhere()
    {
        QWidget other;
        other.resize(100, 100);
        other.show();
        QVERIFY(QTest::qWaitForWindowExposed(&other));
        QTest::mouseRelease(&other, Qt::LeftButton, Qt::NoModifier, QPoint(50, 50));
        QVERIFY(!(QGuiApplication::mouseButtons() & Qt::LeftButton));
    }

    TTextEdit* paneShowingProse()
    {
        QString message;
        for (int number = scmProseFirstNumber; number <= scmProseLastNumber; ++number) {
            message.append(proseLine(number));
            message.append(qsl("\r\n"));
        }
        mpServer->setWelcomeMessage(message);
        startProfile(mpHostname, mpLocalhost, mpPort);
        // startProfile() can only fail the test, not stop it, from in here
        if (QTest::currentTestFailed() || !waitForTextInBuffer(proseLine(scmProseLastNumber))) {
            return nullptr;
        }
        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);
        return upperPane();
    }

    // What "Analyse characters" reports is built from the selection's first
    // line alone, so these print one of their own rather than using the prose.
    // Every code point takes a different branch: one needing HTML escaping,
    // whitespace and invisible formatting shown by name, two- and three-byte
    // UTF-8, a surrogate pair, a surrogate pair shown by name, and a
    // noncharacter - then enough plain letters to spill onto a second table.
    static QString analysedLine() { return qsl("<\t  ‍é€") + QString::fromUcs4(U"\U0001F600\U0001F3FB") + qsl("﷐abcdefghij"); }

    QString analysisOf(TTextEdit* pane, const QPoint& from, const QPoint& to)
    {
        pane->mPA = from;
        pane->mPB = to;
        pane->mpContextMenuAnalyser = new QAction(pane);
        pane->slot_analyseSelection();
        return pane->mpContextMenuAnalyser->toolTip();
    }

    // A profile whose main console wraps at the given width, with a line
    // "before" above wherever the text under test goes
    TConsole* consoleWrappingAt(int wrapAt, int hangingIndent)
    {
        mpServer->setWelcomeMessage(qsl("ready\r\n"));
        startProfile(mpHostname, mpLocalhost, mpPort);
        if (QTest::currentTestFailed() || !waitForTextInBuffer(qsl("ready"))) {
            return nullptr;
        }
        auto console = mudlet::self()->getActiveHost()->mainConsoleView();
        console->print(qsl("before\n"));
        console->setWrapAt(wrapAt);
        console->setHangingIndentCount(hangingIndent);
        return console;
    }

    // Prints text, which has to wrap, and selects all of it
    TTextEdit* paneWithWrappedText(TConsole* console, const QString& text)
    {
        const TBuffer& buffer = console->buffer;
        const int firstLine = static_cast<int>(buffer.lineBuffer.size()) - 1;
        if (!buffer.lineBuffer.at(firstLine).isEmpty()) {
            qWarning() << "the text would be appended to a line already there";
            return nullptr;
        }
        console->print(text);
        TTextEdit* pane = upperPane();
        pane->mPA = QPoint(0, firstLine);
        selectToTheEnd(pane);
        pane->mSelectedRegion = QRegion(0, 0, 1, 1);
        for (int y = firstLine + 1; y <= pane->mPB.y(); ++y) {
            if (buffer.wrapsFromPreviousLine(y)) {
                return pane;
            }
        }
        qWarning() << "the text did not wrap, so there is no wrapped line to rejoin";
        return nullptr;
    }

    TTextEdit* paneWithWrappedText(const QString& text, int wrapAt, int hangingIndent)
    {
        TConsole* console = consoleWrappingAt(wrapAt, hangingIndent);
        return console ? paneWithWrappedText(console, text) : nullptr;
    }

    int lineNumberOf(const QString& text)
    {
        const TBuffer& buffer = mudlet::self()->getActiveHost()->mainConsoleView()->buffer;
        return static_cast<int>(buffer.lineBuffer.lastIndexOf(text));
    }

    void runLua(const QString& script) { QVERIFY2(mudlet::self()->getActiveHost()->getLuaInterpreter()->compileAndExecuteScript(script), qPrintable(script)); }

    // Moves the end of the selection to the last character in the buffer
    void selectToTheEnd(TTextEdit* pane)
    {
        const TBuffer& buffer = mudlet::self()->getActiveHost()->mainConsoleView()->buffer;
        int lastLine = static_cast<int>(buffer.lineBuffer.size()) - 1;
        while (lastLine > 0 && buffer.lineBuffer.at(lastLine).isEmpty()) {
            --lastLine;
        }
        pane->mPB = QPoint(static_cast<int>(buffer.lineBuffer.at(lastLine).size()) - 1, lastLine);
    }

    int printedLineNumber(const QString& text)
    {
        QPointer<TMainConsole> console = mudlet::self()->getActiveHost()->mainConsoleView();
        console->print(text + QChar::LineFeed);
        for (int i = console->buffer.getLastLineNumber(); i >= 0; --i) {
            if (console->buffer.line(i) == text) {
                return i;
            }
        }
        return -1;
    }

    QPointF cellInMiddleRow(TTextEdit* pane, int column) const
    {
        const int row = (pane->height() / 2) / pane->mFontHeight;
        return QPointF(column * pane->mFontWidth + pane->mFontWidth / 2.0, row * pane->mFontHeight + pane->mFontHeight / 2.0);
    }

    QString lineUnder(TTextEdit* pane, const QPointF& pos) const
    {
        return mudlet::self()->getActiveHost()->mainConsoleView()->buffer.line(static_cast<int>(pos.y()) / pane->mFontHeight + pane->imageTopLine());
    }

    // Leaves the button held on the last press, which is where a word (2) or
    // line (3) selection can still be dragged.
    void pressLeftButton(TTextEdit* pane, const QPointF& pos, int count)
    {
        for (int i = 1; i < count; ++i) {
            sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, pos);
            sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pos);
        }
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, pos);
    }

    void moveAndReleaseLeftButton(TTextEdit* pane, const QPointF& pos, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, pos, modifiers);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pos, modifiers);
    }

    // What is on screen as highlighted, read from the per-character flags so it
    // does not depend on the selection endpoints that a copy works from.
    QString highlightedText() const
    {
        TBuffer& buffer = mudlet::self()->getActiveHost()->mainConsoleView()->buffer;
        QStringList lines;
        for (int y = 0; y <= buffer.getLastLineNumber(); ++y) {
            QString selected;
            const QString text = buffer.line(y);
            for (int x = 0; x < static_cast<int>(text.size()); ++x) {
                if (buffer.buffer.at(y).at(x).isSelected()) {
                    selected.append(text.at(x));
                }
            }
            if (!selected.isEmpty()) {
                lines.append(selected);
            }
        }
        return lines.join(QChar::LineFeed);
    }

    int proseLinesHeldPerCharacter()
    {
        const TBuffer& buffer = mudlet::self()->getActiveHost()->mainConsoleView()->buffer;
        const auto first = buffer.buffer.cbegin() + lineNumberOf(proseLine(scmProseFirstNumber));
        const auto last = buffer.buffer.cbegin() + lineNumberOf(proseLine(scmProseLastNumber)) + 1;
        return static_cast<int>(std::count_if(first, last, [](const TLineFormat& line) {
            return line.heapData() != nullptr;
        }));
    }

    // Each copy starts from a marker, so a slot that returns early cannot pass
    // on what an earlier copy left on the clipboard.
    const QString mNothingCopied = qsl("nothing was copied");

    // Wraps at 16 columns straight after "late.", dropping all three spaces
    const QString mSeveralSpaces = qsl("It is very late.   The clock strikes eleven.");

    QString copiedText(TTextEdit* pane) const
    {
        QApplication::clipboard()->setText(mNothingCopied);
        pane->slot_copySelectionToClipboard();
        return QApplication::clipboard()->text();
    }

    QString copiedHtml(TTextEdit* pane) const
    {
        QApplication::clipboard()->setText(mNothingCopied);
        pane->slot_copySelectionToClipboardHTML();
        return QApplication::clipboard()->text();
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
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mpLocalhost, 0); // ephemeral OS-assigned port avoids collisions across concurrent test runs
        mpPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mpHostname);
    }

    // A plain click (press + a move that stays in the same character cell +
    // release) must not create a selection.
    void test_clickWithoutDragLeavesNoSelection()
    {
        mpServer->setWelcomeMessage(fillerText());
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(QString(100, QLatin1Char('X'))), "Filler text never reached the buffer");

        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);

        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");
        QVERIFY2(pane->width() > 400 && pane->height() > 100, qPrintable(QStringLiteral("Upper pane too small: %1x%2").arg(pane->width()).arg(pane->height())));

        pane->unHighlight();
        pane->mSelectedRegion = QRegion();
        QVERIFY(pane->mSelectedRegion.isEmpty());

        // Click in the middle of the pane (well past the timestamp gutter), then
        // a move event at the very same pixel - i.e. no movement to a different
        // character cell - then release.
        const QPointF clickPos = QRectF(pane->rect()).center();
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, clickPos);
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, clickPos);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, clickPos);

        QVERIFY2(pane->mSelectedRegion.isEmpty(), "A click with no drag left a stray selection in the console (regression of #3922)");
    }

    void test_aPressAndReleaseRaiseTheirButtonPlaceAndWindow()
    {
        mpServer->setWelcomeMessage(qsl("ready\r\n"));
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(qsl("ready")), "The welcome text never reached the buffer");
        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");
        runLua(qsl("mouseEvents = {}\n"
                   "local function note(event, button, x, y, window) mouseEvents[#mouseEvents + 1] = string.format('%s %d %d %d %s', event, button, x, y, window) end\n"
                   "registerAnonymousEventHandler('sysWindowMousePressEvent', note)\n"
                   "registerAnonymousEventHandler('sysWindowMouseReleaseEvent', note)"));

        const QPointF at(40, 30);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, at);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::ExtraButton24, Qt::NoButton, at);

        const QPoint inParent = mudlet::self()->getActiveHost()->mainConsoleView()->parentWidget()->mapFromGlobal(pane->mapToGlobal(at.toPoint()));
        runLua(qsl("mouseEventsSeen = table.concat(mouseEvents, ';')"));
        lua_State* L = mudlet::self()->getActiveHost()->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "mouseEventsSeen");
        const QString seen = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        QCOMPARE(seen, qsl("sysWindowMousePressEvent 1 %1 %2 main;sysWindowMouseReleaseEvent 27 %1 %2 main").arg(inParent.x()).arg(inParent.y()));
    }

    void test_aRightButtonReleaseOnTheTextOpensItsMenuAndRaisesNothing()
    {
        mpServer->setWelcomeMessage(qsl("ready\r\n"));
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(qsl("ready")), "The welcome text never reached the buffer");
        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");
        runLua(qsl("mouseEvents = {}\n"
                   "local function note(event, button, x, y, window) mouseEvents[#mouseEvents + 1] = string.format('%s %d %d %d %s', event, button, x, y, window) end\n"
                   "registerAnonymousEventHandler('sysWindowMousePressEvent', note)\n"
                   "registerAnonymousEventHandler('sysWindowMouseReleaseEvent', note)"));

        const QPointF at(40, 30);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::RightButton, Qt::RightButton, at);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::RightButton, Qt::NoButton, at);
        QPointer<QMenu> menu = pane->findChildren<QMenu*>().value(0);
        QVERIFY2(menu, "the right click put up no menu");
        menu->close();

        const QPoint inParent = mudlet::self()->getActiveHost()->mainConsoleView()->parentWidget()->mapFromGlobal(pane->mapToGlobal(at.toPoint()));
        runLua(qsl("mouseEventsSeen = table.concat(mouseEvents, ';')"));
        lua_State* L = mudlet::self()->getActiveHost()->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "mouseEventsSeen");
        const QString seen = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        // QWidget::mousePressEvent() leaves a right press for the console around the text, which raises it again
        QVERIFY2(seen.startsWith(qsl("sysWindowMousePressEvent 2 %1 %2 main").arg(inParent.x()).arg(inParent.y())), qPrintable(seen));
        QVERIFY2(!seen.contains(qsl("sysWindowMouseReleaseEvent")), qPrintable(seen));
    }

    // Control case: a genuine drag across cells must still produce a selection,
    // so the fix above does not over-correct.
    void test_dragStillSelects()
    {
        mpServer->setWelcomeMessage(fillerText());
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(QString(100, QLatin1Char('X'))), "Filler text never reached the buffer");

        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);

        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");

        pane->unHighlight();
        pane->mSelectedRegion = QRegion();

        const QPointF startPos = QRectF(pane->rect()).center();
        const QPointF endPos = startPos + QPointF(60, 0); // several character cells to the right
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, startPos);
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, endPos);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, endPos);

        QVERIFY2(!pane->mSelectedRegion.isEmpty(), "A real drag failed to create a selection");
    }

    // A drag held still at the top edge keeps scrolling and extending the
    // selection, and stops once the button is released
    void test_dragHeldAtTheTopEdgeKeepsScrolling()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");
        const int topBefore = pane->imageTopLine();
        QVERIFY2(topBefore > 20, "Too little scrollback to scroll through");

        // The repeat checks QGuiApplication::mouseButtons(), which QTest's mouse functions update and sendMouse() does not
        const QPoint startPos = pane->rect().center();
        const QPoint edgePos(startPos.x(), 2);
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, startPos);
        QTest::mouseMove(pane, edgePos);
        // A single move scrolls 3 lines; only a repeat while held goes further
        QTRY_VERIFY2_WITH_TIMEOUT(pane->imageTopLine() < topBefore - 10, "Holding the pointer at the top edge did not keep scrolling", 2000);
        QVERIFY2(pane->mPA.y() < topBefore - 6, "The selection did not follow the scroll");

        QTest::mouseRelease(pane, Qt::LeftButton, Qt::NoModifier, edgePos);
        QTest::qWait(150ms);
        const int topAfterRelease = pane->imageTopLine();
        QTest::qWait(300ms);
        QCOMPARE(pane->imageTopLine(), topAfterRelease);
    }

    // The repeat must replay the pointer's own spot: from (0, 0) a hold at the bottom would scroll up
    void test_dragHeldAtTheBottomEdgeKeepsScrollingDown()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");
        TConsole* console = mudlet::self()->getActiveHost()->mainConsoleView();
        // Short, and from the top, so a few moves' lines cannot come near enough to the end to jump there and close the split
        mudlet::self()->resize(1200, 400);
        console->scrollUp(1000);
        QTRY_VERIFY2_WITH_TIMEOUT(console->mLowerPane->isVisible() && pane->imageTopLine() < 10, "Scrolling back to the top did not open the split", 2000);
        QTest::qWait(100ms);
        const int topBefore = pane->imageTopLine();

        const QPoint startPos = pane->rect().center();
        const QPoint edgePos(startPos.x(), pane->height() - 2);
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, startPos);
        QTest::mouseMove(pane, edgePos);
        QTRY_VERIFY2_WITH_TIMEOUT(pane->imageTopLine() > topBefore + 6 || !console->mLowerPane->isVisible(), "Holding the pointer at the bottom edge did not keep scrolling down", 2000);
        QTest::mouseRelease(pane, Qt::LeftButton, Qt::NoModifier, edgePos);
    }

    void test_pressStraightAfterAnEdgeDragDoesNotScroll()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");
        const int topBefore = pane->imageTopLine();
        QVERIFY2(topBefore > 20, "Too little scrollback to scroll through");

        const QPoint middle = pane->rect().center();
        const QPoint edgePos(middle.x(), 2);
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(pane, edgePos);
        QTRY_VERIFY2_WITH_TIMEOUT(pane->imageTopLine() < topBefore - 6, "Holding the pointer at the top edge did not keep scrolling", 2000);

        // A release the pane never sees, then a press before the repeat's next tick notices it
        releaseElsewhere();
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, middle);
        const int topAtPress = pane->imageTopLine();
        QTest::qWait(300ms);
        const int topAfterWait = pane->imageTopLine();
        QTest::mouseRelease(pane, Qt::LeftButton, Qt::NoModifier, middle);
        QCOMPARE(topAfterWait, topAtPress);
    }

    void test_pressInTheOtherPaneAfterALostReleaseDoesNotScroll()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");
        TConsole* console = mudlet::self()->getActiveHost()->mainConsoleView();
        TTextEdit* lowerPane = console->mLowerPane;

        const QPoint middle = pane->rect().center();
        const int topBefore = pane->imageTopLine();
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(pane, QPoint(middle.x(), 2));
        QTRY_VERIFY2_WITH_TIMEOUT(pane->imageTopLine() < topBefore - 6 && lowerPane->height() > 40, "Holding at the top edge did not scroll back", 2000);
        releaseElsewhere();
        if (QTest::currentTestFailed()) {
            return;
        }

        // Unless the press stops it, the upper pane's timer would take this press for its own button still held
        const QPoint lowerMiddle = lowerPane->rect().center();
        QTest::mousePress(lowerPane, Qt::LeftButton, Qt::NoModifier, lowerMiddle);
        const int topAfterPress = pane->imageTopLine();
        QTest::qWait(300ms);
        const int topAfterWait = pane->imageTopLine();
        QTest::mouseRelease(lowerPane, Qt::LeftButton, Qt::NoModifier, lowerMiddle);
        QCOMPARE(topAfterWait, topAfterPress);
    }

    void test_edgeScrollStopsWhenTheReleaseGoesElsewhere()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");
        const int topBefore = pane->imageTopLine();

        const QPoint middle = pane->rect().center();
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(pane, QPoint(middle.x(), 2));
        QTRY_VERIFY2_WITH_TIMEOUT(pane->imageTopLine() < topBefore - 6, "Holding the pointer at the top edge did not keep scrolling", 2000);

        releaseElsewhere();
        QTest::qWait(150ms);
        const int topAfterRelease = pane->imageTopLine();
        QTest::qWait(300ms);
        QCOMPARE(pane->imageTopLine(), topAfterRelease);
        QVERIFY(!pane->mMouseTracking);
    }

    void test_edgeScrollStopsWhenThePointerLeavesTheEdge()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");
        const int topBefore = pane->imageTopLine();

        const QPoint middle = pane->rect().center();
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(pane, QPoint(middle.x(), 2));
        QTRY_VERIFY2_WITH_TIMEOUT(pane->imageTopLine() < topBefore - 6, "Holding the pointer at the top edge did not keep scrolling", 2000);

        QTest::mouseMove(pane, middle);
        const int topAwayFromEdge = pane->imageTopLine();
        QTest::qWait(300ms);
        const int topAfterWait = pane->imageTopLine();
        QTest::mouseRelease(pane, Qt::LeftButton, Qt::NoModifier, middle);
        QCOMPARE(topAfterWait, topAwayFromEdge);
    }

    void test_edgeScrollStopsWhenThePaneHides()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");

        const QPoint middle = pane->rect().center();
        const int topBefore = pane->imageTopLine();
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(pane, QPoint(middle.x(), 2));
        QTRY_VERIFY2_WITH_TIMEOUT(pane->imageTopLine() < topBefore - 6, "Holding at the top edge did not scroll back", 2000);

        // The button stays held, so only the hidden check can stop the repeat
        pane->hide();
        QTest::qWait(100ms);
        const int topWhileHidden = pane->imageTopLine();
        QTest::qWait(300ms);
        const int topLater = pane->imageTopLine();
        pane->show();
        QTest::mouseRelease(pane, Qt::LeftButton, Qt::NoModifier, middle);
        QCOMPARE(topLater, topWhileHidden);
    }

    void test_holdAtTheLowerPaneBottomEdgeKeepsTheSplitOpen()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");
        TConsole* console = mudlet::self()->getActiveHost()->mainConsoleView();
        TTextEdit* lowerPane = console->mLowerPane;
        console->scrollUp(10);
        QTRY_VERIFY2_WITH_TIMEOUT(lowerPane->isVisible() && lowerPane->height() > 40, "Scrolling back did not open the split", 2000);

        const QPoint middle = lowerPane->rect().center();
        const QPoint bottomEdgePos(middle.x(), lowerPane->height() - 2);
        QTest::mousePress(lowerPane, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(lowerPane, bottomEdgePos);
        const int topAfterMove = pane->imageTopLine();
        QTest::qWait(300ms);
        const bool stillOpen = lowerPane->isVisible();
        const int topAfterHold = pane->imageTopLine();
        QTest::mouseRelease(lowerPane, Qt::LeftButton, Qt::NoModifier, bottomEdgePos);
        QVERIFY2(stillOpen, "Holding at the lower pane's bottom edge closed the split");
        QCOMPARE(topAfterHold, topAfterMove);
    }

    void test_otherButtonPressDuringADragKeepsItScrolling()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");

        const QPoint middle = pane->rect().center();
        const QPoint aboveMiddle(middle.x(), middle.y() - 20);
        const QPoint edgePos(middle.x(), 2);
        const int topBefore = pane->imageTopLine();
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(pane, aboveMiddle);
        QTest::mousePress(pane, Qt::BackButton, Qt::NoModifier, aboveMiddle);
        QTest::mouseRelease(pane, Qt::BackButton, Qt::NoModifier, aboveMiddle);
        QTest::mouseMove(pane, edgePos);
        const bool kept = QTest::qWaitFor(
                [&] {
                    return pane->imageTopLine() < topBefore - 6;
                },
                1000);
        QTest::mouseRelease(pane, Qt::LeftButton, Qt::NoModifier, edgePos);
        QVERIFY2(kept, "Pressing another button ended the drag's edge scrolling");
    }

    void test_holdAtTheLowerPaneTopEdgeDoesNotKeepScrollingTheUpperPane()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");
        TConsole* console = mudlet::self()->getActiveHost()->mainConsoleView();
        TTextEdit* lowerPane = console->mLowerPane;
        console->scrollUp(10);
        QTRY_VERIFY2_WITH_TIMEOUT(lowerPane->isVisible() && lowerPane->height() > 40, "Scrolling back did not open the split", 2000);

        // The lower pane cannot scroll, so repeating there would only drag the upper pane away from the selection
        const QPoint middle = lowerPane->rect().center();
        const QPoint edgePos(middle.x(), 2);
        QTest::mousePress(lowerPane, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(lowerPane, edgePos);
        const int topAfterMove = pane->imageTopLine();
        QTest::qWait(300ms);
        const int topAfterHold = pane->imageTopLine();
        QTest::mouseRelease(lowerPane, Qt::LeftButton, Qt::NoModifier, edgePos);
        QCOMPARE(topAfterHold, topAfterMove);
    }

    void test_plainPressAfterALostCtrlDragReleaseSelectsFromThePointer()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane available");

        const QPoint middle = pane->rect().center();
        QTest::mousePress(pane, Qt::LeftButton, Qt::ControlModifier, middle);
        QTest::mouseMove(pane, QPoint(middle.x(), 2));
        releaseElsewhere();
        QTest::qWait(150ms);

        const QPoint rightOfMiddle = middle + QPoint(60, 0);
        QTest::mousePress(pane, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(pane, rightOfMiddle);
        QTest::mouseRelease(pane, Qt::LeftButton, Qt::NoModifier, rightOfMiddle);
        QVERIFY2(pane->mPA.x() > 0, "A plain press after a Ctrl-drag whose release was lost still selected whole lines");
    }

    // Regression case for the review fix: once a drag has genuinely selected
    // text, dragging back to the original press cell must collapse the extent
    // instead of leaving the previous selection frozen.
    void test_dragBackToOriginCollapsesSelectionExtent()
    {
        mpServer->setWelcomeMessage(fillerText());
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(QString(100, QLatin1Char('X'))), "Filler text never reached the buffer");

        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);

        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");

        pane->unHighlight();
        pane->mSelectedRegion = QRegion();

        const QPointF startPos = QRectF(pane->rect()).center();
        const QPointF endPos = startPos + QPointF(60, 0); // several character cells to the right
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, startPos);
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, endPos);

        QVERIFY2(!pane->mSelectedRegion.isEmpty(), "The initial drag failed to create a selection");
        const QRect expandedSelection = pane->mSelectedRegion.boundingRect();

        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, startPos);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, startPos);

        const QRect collapsedSelection = pane->mSelectedRegion.boundingRect();
        QVERIFY2(collapsedSelection.width() < expandedSelection.width(), "Dragging back to the press cell left the earlier selection extent frozen");
    }

    // #10606: any pointer move while the last press of a triple-click is held,
    // even within one cell, must not narrow a copy below the highlighted line.
    void test_tripleClickThatMovesThePointerCopiesTheWholeLine()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        const QPointF pressPos = cellInMiddleRow(pane, 33);
        const QString line = lineUnder(pane, pressPos);
        QVERIFY2(line.endsWith(qsl("eleven")), qPrintable(qsl("the press is not over a line of prose but over \"%1\"").arg(line)));

        pressLeftButton(pane, pressPos, 3);
        QVERIFY2(pane->mMouseTrackLevel == 3, "the three presses were too far apart to count as a triple-click");
        moveAndReleaseLeftButton(pane, pressPos + QPointF(1, 0));

        QCOMPARE(highlightedText(), line);
        QCOMPARE(copiedText(pane), line);

        const QString html = copiedHtml(pane);
        QVERIFY2(html.startsWith(qsl("<!DOCTYPE")), "nothing was copied as HTML");
        QVERIFY2(html.contains(line), "the copy as HTML lost part of the line");

        // the image copy re-highlights from the endpoints it copied with, so a
        // narrowed copy shows as a narrowed highlight
        pane->slot_copySelectionToClipboardImage();
        QCOMPARE(highlightedText(), line);

        // slot_analyseSelection() reports through this action's tooltip and
        // does nothing without one
        pane->mpContextMenuAnalyser = new QAction(pane);
        pane->slot_analyseSelection();
        const QString lastCharacterHeading = qsl("<center>%1</center></th>").arg(line.size());
        QVERIFY2(pane->mpContextMenuAnalyser->toolTip().contains(lastCharacterHeading), "the character analysis lost the end of the line");
    }

    void test_ctrlClickThatMovesThePointerCopiesTheWholeLine()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        const QPointF pressPos = cellInMiddleRow(pane, 33);
        const QString line = lineUnder(pane, pressPos);
        QVERIFY2(line.endsWith(qsl("eleven")), qPrintable(qsl("the press is not over a line of prose but over \"%1\"").arg(line)));

        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, pressPos, Qt::ControlModifier);
        moveAndReleaseLeftButton(pane, pressPos + QPointF(2, 0), Qt::ControlModifier);

        QCOMPARE(highlightedText(), line);
        QCOMPARE(copiedText(pane), line);
    }

    // A script deleting lines while a line drag is held can take the line the
    // drag started on, which the next move then read past the end of the buffer
    void test_lineDragAcrossDeletedLinesLeavesNoSelection()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        Host* host = mudlet::self()->getActiveHost();

        const QPointF pressPos = cellInMiddleRow(pane, 33);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, pressPos, Qt::ControlModifier);
        QVERIFY2(pane->mDragStart.y() > 0, "the press did not start the drag below the first line");
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(qsl("for i = 1, 25 do moveCursor(0, 0) deleteLine() end")), "the deleteLine() calls failed");
        QVERIFY(host->mainConsoleView()->buffer.getLastLineNumber() < pane->mDragStart.y());
        const QString highlightedByThePress = highlightedText();

        moveAndReleaseLeftButton(pane, QPointF(pressPos.x(), pane->mFontHeight / 2.0), Qt::ControlModifier);

        QCOMPARE(highlightedText(), highlightedByThePress);
    }

    // Output after a clearWindow() reuses the line numbers a held drag started
    // from, and the drag must not carry on into text the user never pressed on
    void test_lineDragAcrossAClearedAndRefilledWindowLeavesNoSelection()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        Host* host = mudlet::self()->getActiveHost();

        const QPointF pressPos = cellInMiddleRow(pane, 33);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, pressPos, Qt::ControlModifier);
        QVERIFY2(pane->mDragStart.y() > 0, "the press did not start the drag below the first line");
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()\nfor i = 1, 200 do echo('refill ' .. i .. '\\n') end")), "the clearWindow() and echo calls failed");
        QVERIFY(host->mainConsoleView()->buffer.getLastLineNumber() > pane->mDragStart.y());

        moveAndReleaseLeftButton(pane, QPointF(pressPos.x(), pane->mFontHeight / 2.0), Qt::ControlModifier);

        QCOMPARE(highlightedText(), QString());
        QCOMPARE(copiedText(pane), mNothingCopied);
    }

    void test_characterAnalysisDescribesEveryCodePoint()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        const int line = printedLineNumber(analysedLine());
        QVERIFY2(line >= 0, "the line to analyse never reached the buffer");

        const QString analysis = analysisOf(pane, QPoint(0, line), QPoint(analysedLine().size() - 1, line));

        // '<' would otherwise open an HTML tag in the tooltip, both where it is
        // drawn and where it is given as a Lua character
        QVERIFY2(analysis.contains(qsl("<td colspan=\"1\"><center>&lt;</center></td>")), "'<' was not escaped where it is drawn");
        QVERIFY2(analysis.contains(qsl("<td><center>&lt;</center></td>")), "'<' was not escaped where it is given as a Lua character");
        for (const QString& name : {qsl("{tab}"), qsl("{space}"), qsl("{non-breaking space}"), qsl("{zero width joiner}"), qsl("{FitzPatrick modifier 1 or 2}"), qsl("{noncharacter}")}) {
            QVERIFY2(analysis.contains(name), qPrintable(qsl("%1 is missing from the analysis").arg(name)));
        }
        QVERIFY2(analysis.contains(qsl("<td><center>\\009</center></td>")), "the tab is not given as the decimal escape Lua would use");

        // U+20AC is three bytes of UTF-8, which is what a Lua string holds
        QVERIFY2(analysis.contains(qsl("<td><center>0xe2</center></td><td><center>0x82</center></td><td><center>0xac</center></td>")), "the euro sign's UTF-8 bytes are wrong");
        QVERIFY2(analysis.contains(qsl("<td><center>\\226</center></td><td><center>\\130</center></td><td><center>\\172</center></td>")), "the euro sign's Lua escapes are wrong");

        // U+1F600 is a surrogate pair: two UTF-16 indexes, one code point, four bytes
        QVERIFY2(analysis.contains(qsl("<center>8 & 9</center>")), "the surrogate pair was not given both of its UTF-16 indexes");
        QVERIFY2(analysis.contains(qsl("<center>1F600</center>&#8232;<center>(0xd83d:0xde00)</center>")), "the surrogate pair was not reported as a single code point");
        QVERIFY2(analysis.contains(qsl("<td><center>\\240</center></td><td><center>\\159</center></td><td><center>\\152</center></td><td><center>\\128</center></td>")),
                 "the emoji's Lua escapes are wrong");

        // UTF-8 indexes count bytes, so everything before the 'a' adds up to 24:
        // 1 + 1 + 1 + 2 + 3 + 2 + 3 + 4 + 4 + 3
        QVERIFY2(analysis.contains(qsl("<th><center>25</center></th>")), qPrintable(qsl("the UTF-8 index of the first letter does not count the bytes before it:\n%1").arg(analysis)));
        // and the ten letters that follow end on 34, which pins the count from
        // both sides - an undercount shifts some other letter onto 25
        QVERIFY2(analysis.contains(qsl("<th><center>34</center></th>")), "the UTF-8 index of the last letter undercounts the bytes before it");
        QVERIFY2(!analysis.contains(qsl("<th><center>35</center></th>")), "the UTF-8 index of the last letter overcounts the bytes before it");
        QVERIFY2(analysis.contains(qsl("<td colspan=\"1\"><center>j</center></td>")), "the analysis lost the end of the line");
        QVERIFY2(analysis.count(qsl("<table")) > 1, "a line of over 16 code points was not split into more than one table");
    }

    // Past the first line only the first line's tail counts, and indexes are
    // still counted from the start of the line rather than of the selection.
    void test_characterAnalysisOfAMultiLineSelectionCoversTheRestOfTheFirstLine()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        const int line = printedLineNumber(analysedLine());
        QVERIFY2(line >= 0, "the line to analyse never reached the buffer");
        QVERIFY2(printedLineNumber(qsl("QQQ")) == line + 1, "the second line did not land straight after the first");

        const int euroColumn = static_cast<int>(analysedLine().indexOf(QChar(0x20AC)));
        const QString analysis = analysisOf(pane, QPoint(euroColumn, line), QPoint(1, line + 1));

        QVERIFY2(analysis.contains(qsl("<th colspan=\"3\"><center>7</center></th>")), "the euro sign's UTF-16 index is not counted from the start of the line");
        QVERIFY2(analysis.contains(qsl("<th><center>11</center></th>")), "the euro sign's UTF-8 index is not counted from the start of the line");
        QVERIFY2(!analysis.contains(qsl("{tab}")), "a character before the selection was analysed");
        QVERIFY2(analysis.contains(qsl("<td colspan=\"1\"><center>j</center></td>")), "the analysis stopped short of the end of the first line");
        QVERIFY2(!analysis.contains(qsl("<center>Q</center>")), "the second line of the selection was analysed");
    }

    // Upwards as well as downwards: above the anchor line the pointer is the
    // top-left end of the selection rather than the bottom-right.
    void test_draggingALineSelectionCopiesWholeLines_data()
    {
        QTest::addColumn<int>("rowsDragged");
        QTest::newRow("upwards") << -2;
        QTest::newRow("downwards") << 2;
    }

    void test_draggingALineSelectionCopiesWholeLines()
    {
        QFETCH(int, rowsDragged);

        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        const QPointF pressPos = cellInMiddleRow(pane, 33);
        const QPointF releasePos = pressPos + QPointF(0, rowsDragged * pane->mFontHeight);
        QStringList lines;
        for (int row = std::min(0, rowsDragged); row <= std::max(0, rowsDragged); ++row) {
            lines.append(lineUnder(pane, pressPos + QPointF(0, row * pane->mFontHeight)));
            QVERIFY2(lines.constLast().endsWith(qsl("eleven")), qPrintable(qsl("the drag crosses \"%1\", which is not a line of prose").arg(lines.constLast())));
        }
        const QString expected = lines.join(QChar::LineFeed);

        pressLeftButton(pane, pressPos, 3);
        QVERIFY2(pane->mMouseTrackLevel == 3, "the three presses were too far apart to count as a triple-click");
        moveAndReleaseLeftButton(pane, releasePos);

        QCOMPARE(highlightedText(), expected);
        QCOMPARE(copiedText(pane), expected);

        const QString html = copiedHtml(pane);
        for (const QString& line : lines) {
            QVERIFY2(html.contains(line), qPrintable(qsl("the copy as HTML lost part of \"%1\"").arg(line)));
        }
    }

    // Dragged leftwards, the pointer's word is only the first of those
    // highlighted.
    void test_doubleClickDraggedLeftCopiesEveryHighlightedWord()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        // columns 31-37 are "faintly" and 18-25 are "distance"
        const QPointF pressPos = cellInMiddleRow(pane, 33);
        const QString line = lineUnder(pane, pressPos);
        QCOMPARE(line.mid(18, 20), qsl("distance you faintly"));

        pressLeftButton(pane, pressPos, 2);
        QVERIFY2(pane->mMouseTrackLevel == 2, "the two presses were too far apart to count as a double-click");
        QCOMPARE(highlightedText(), qsl("faintly"));
        QCOMPARE(copiedText(pane), qsl("faintly"));
        moveAndReleaseLeftButton(pane, cellInMiddleRow(pane, 20));

        QCOMPARE(highlightedText(), qsl("distance you faintly"));
        QCOMPARE(copiedText(pane), qsl("distance you faintly"));
    }

    // Each move keeps the double-clicked word selected, in either direction,
    // and a double-click on a space anchors the drag to the space alone.
    void test_doubleClickDraggedOverSeveralWordsKeepsTheClickedWord_data()
    {
        QTest::addColumn<int>("clickedColumn");
        QTest::addColumn<QString>("clickedWord");
        QTest::addColumn<QList<int>>("columns");
        QTest::addColumn<QStringList>("expected");
        // columns 14-16 "the", 18-25 "distance", 27-29 "you", 31-37 "faintly",
        // 39-42 "hear", 44 "a", 46-56 "grandfather"
        QTest::newRow("leftwards") << 33 << qsl("faintly") << QList<int>{28, 29, 27, 24, 19, 15}
                                   << QStringList{
                                              qsl("you faintly"), qsl("you faintly"), qsl("you faintly"), qsl("distance you faintly"), qsl("distance you faintly"), qsl("the distance you faintly")};
        QTest::newRow("rightwards") << 33 << qsl("faintly") << QList<int>{40, 42, 44, 50}
                                    << QStringList{qsl("faintly hear"), qsl("faintly hear"), qsl("faintly hear a"), qsl("faintly hear a grandfather")};
        QTest::newRow("left then back right") << 33 << qsl("faintly") << QList<int>{28, 20, 29, 33, 31, 40}
                                              << QStringList{qsl("you faintly"), qsl("distance you faintly"), qsl("you faintly"), qsl("faintly"), qsl("faintly"), qsl("faintly hear")};
        QTest::newRow("right then back left") << 33 << qsl("faintly") << QList<int>{40, 34, 28} << QStringList{qsl("faintly hear"), qsl("faintly"), qsl("you faintly")};
        QTest::newRow("from a space leftwards") << 30 << QString() << QList<int>{28, 20} << QStringList{qsl("you"), qsl("distance you")};
        QTest::newRow("from a space rightwards") << 30 << QString() << QList<int>{33, 40} << QStringList{qsl("faintly"), qsl("faintly hear")};
    }

    void test_doubleClickDraggedOverSeveralWordsKeepsTheClickedWord()
    {
        QFETCH(int, clickedColumn);
        QFETCH(QString, clickedWord);
        QFETCH(QList<int>, columns);
        QFETCH(QStringList, expected);
        QCOMPARE(columns.size(), expected.size());

        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        const QPointF pressPos = cellInMiddleRow(pane, clickedColumn);
        QCOMPARE(lineUnder(pane, pressPos).mid(14, 43), qsl("the distance you faintly hear a grandfather"));

        pressLeftButton(pane, pressPos, 2);
        QVERIFY2(pane->mMouseTrackLevel == 2, "the two presses were too far apart to count as a double-click");
        QCOMPARE(highlightedText(), clickedWord);

        for (int i = 0; i < columns.size(); ++i) {
            sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, cellInMiddleRow(pane, columns.at(i)));
            QVERIFY2(highlightedText() == expected.at(i),
                     qPrintable(qsl("with the pointer at column %1 \"%2\" is highlighted, not \"%3\"").arg(QString::number(columns.at(i)), highlightedText(), expected.at(i))));
        }
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, cellInMiddleRow(pane, columns.constLast()));

        QCOMPARE(highlightedText(), expected.constLast());
        QCOMPARE(copiedText(pane), expected.constLast());
    }

    // A word drag across lines keeps the double-clicked word on its own line
    // while the pointer moves within a word on another.
    void test_doubleClickDraggedAcrossLinesKeepsTheClickedWord()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        const QPointF pressPos = cellInMiddleRow(pane, 33);
        const QPointF lineUp(0, -pane->mFontHeight);
        const QPointF lineDown(0, pane->mFontHeight);
        const QString clickedLine = lineUnder(pane, pressPos);
        const QString lineAbove = lineUnder(pane, pressPos + lineUp);
        const QString lineBelow = lineUnder(pane, pressPos + lineDown);
        QCOMPARE(lineAbove.mid(18, 8), qsl("distance"));
        QCOMPARE(lineBelow.mid(3, 3), qsl("way"));

        pressLeftButton(pane, pressPos, 2);
        QVERIFY2(pane->mMouseTrackLevel == 2, "the two presses were too far apart to count as a double-click");

        // columns 18-25 "distance" on the line above, 31-37 "faintly" on the clicked one
        const QString upwards = lineAbove.mid(18) + QChar::LineFeed + clickedLine.left(38);
        for (const int column : {20, 21}) {
            sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, cellInMiddleRow(pane, column) + lineUp);
            QVERIFY2(highlightedText() == upwards, qPrintable(qsl("with the pointer at column %1 of the line above \"%2\" is highlighted").arg(QString::number(column), highlightedText())));
            // a highlight left over from the previous move can hide a wrong end, which the copy shows
            QVERIFY2(copiedText(pane) == upwards, qPrintable(qsl("with the pointer at column %1 of the line above \"%2\" is copied").arg(QString::number(column), copiedText(pane))));
        }
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, cellInMiddleRow(pane, 28));
        QCOMPARE(highlightedText(), qsl("you faintly"));

        // columns 3-5 "way" on the line below
        const QString downwards = clickedLine.mid(31) + QChar::LineFeed + lineBelow.left(6);
        moveAndReleaseLeftButton(pane, cellInMiddleRow(pane, 4) + lineDown);
        QCOMPARE(highlightedText(), downwards);
        QCOMPARE(copiedText(pane), downwards);
    }

    // A word drag that stops with the pointer partway into a word on the next
    // line highlights all of it, and a click elsewhere has to clear all of it.
    void test_clickAfterAWordDragStoppingMidWordClearsTheWholeHighlight()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        const QPointF pressPos = cellInMiddleRow(pane, 33);
        const QPointF lineDown(0, pane->mFontHeight);
        // partway into "grandfather" (columns 46-56) on the line below
        const QString expected = lineUnder(pane, pressPos).mid(31) + QChar::LineFeed + lineUnder(pane, pressPos + lineDown).left(57);
        pressLeftButton(pane, pressPos, 2);
        QVERIFY2(pane->mMouseTrackLevel == 2, "the two presses were too far apart to count as a double-click");
        moveAndReleaseLeftButton(pane, cellInMiddleRow(pane, 47) + lineDown);
        QCOMPARE(highlightedText(), expected);
        QCOMPARE(copiedText(pane), expected);

        // the next click must not join the double-click into a triple
        QTest::qWait(400ms);
        const QPointF elsewhere = cellInMiddleRow(pane, 5);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, elsewhere);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, elsewhere);

        QCOMPARE(highlightedText(), QString());
        QCOMPARE(copiedText(pane), mNothingCopied);
    }

    // Dragged from a separator that sits next to another one, the selection
    // starts or ends at the nearest word, leaving out the clicked separator and
    // those beside it; a pointer on separators keeps those it has passed over.
    void test_doubleClickOnASeparatorRunDragsFromTheNearestWord_data()
    {
        QTest::addColumn<int>("clickedColumn");
        QTest::addColumn<QString>("clickedWord");
        QTest::addColumn<int>("releaseColumn");
        QTest::addColumn<QString>("expected");
        // columns 0-3 "end.", 4-5 two spaces, 6-9 "Next", 11-13 "say", 15 and 21 quotes, 22 a space, 23-27 "there"
        QTest::newRow("closing quote rightwards") << 21 << QString() << 25 << qsl("there");
        QTest::newRow("opening quote leftwards") << 15 << QString() << 12 << qsl("say");
        QTest::newRow("closing quote leftwards") << 21 << QString() << 12 << qsl("say \"hello");
        QTest::newRow("space after a quote leftwards") << 22 << QString() << 12 << qsl("say \"hello");
        QTest::newRow("first of two spaces rightwards") << 4 << QString() << 8 << qsl("Next");
        QTest::newRow("second of two spaces leftwards") << 5 << QString() << 1 << qsl("end.");
        QTest::newRow("word rightwards onto the space after a quote") << 12 << qsl("say") << 22 << qsl("say \"hello\"");
        QTest::newRow("word leftwards onto the space before a quote") << 25 << qsl("there") << 14 << qsl("\"hello\" there");
    }

    void test_doubleClickOnASeparatorRunDragsFromTheNearestWord()
    {
        QFETCH(int, clickedColumn);
        QFETCH(QString, clickedWord);
        QFETCH(int, releaseColumn);
        QFETCH(QString, expected);

        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        const QString text = qsl("end.  Next say \"hello\" there");
        const int line = printedLineNumber(text);
        QVERIFY2(line >= 0, "the line to select was not printed");
        // keeps the line clear of the bottom edge, where a drag scrolls the pane
        mudlet::self()->getActiveHost()->mainConsoleView()->print(qsl("\n\n\n"));
        const int y = (line - pane->imageTopLine()) * pane->mFontHeight + pane->mFontHeight / 2;
        QVERIFY2(y > 10 && y < pane->height() - 10, "the line to select is not on screen");
        auto cell = [pane, y](int column) {
            return QPointF(column * pane->mFontWidth + pane->mFontWidth / 2.0, y);
        };

        pressLeftButton(pane, cell(clickedColumn), 2);
        QVERIFY2(pane->mMouseTrackLevel == 2, "the two presses were too far apart to count as a double-click");
        QCOMPARE(highlightedText(), clickedWord);
        moveAndReleaseLeftButton(pane, cell(releaseColumn));

        QCOMPARE(highlightedText(), expected);
        QCOMPARE(copiedText(pane), expected);
    }

    // "Analyse characters" is offered for a double-clicked word, but not after
    // a double-click on a space, which selects nothing.
    void test_analyseCharactersFollowsADoubleClick_data()
    {
        QTest::addColumn<int>("clickedColumn");
        QTest::addColumn<bool>("offered");
        QTest::newRow("on a word") << 33 << true;
        QTest::newRow("on a space") << 30 << false;
    }

    void test_analyseCharactersFollowsADoubleClick()
    {
        QFETCH(int, clickedColumn);
        QFETCH(bool, offered);

        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        mudlet::self()->getActiveHost()->mEnableTextAnalyzer = true;

        const QPointF pos = cellInMiddleRow(pane, clickedColumn);
        pressLeftButton(pane, pos, 2);
        QVERIFY2(pane->mMouseTrackLevel == 2, "the two presses were too far apart to count as a double-click");
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pos);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::RightButton, Qt::RightButton, pos);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::RightButton, Qt::NoButton, pos);

        QPointer<QMenu> menu = pane->findChildren<QMenu*>().value(0);
        QVERIFY2(menu, "the right click put up no menu");
        bool found = false;
        for (const QAction* action : menu->actions()) {
            found = found || action->text() == pane->tr("Analyse characters");
        }
        menu->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(found, offered);
    }

    // A double-click on a space has no word to highlight, and leaves the
    // selection's start one cell past its end.
    void test_doubleClickOnASpaceCopiesNothing()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        const QPointF pressPos = cellInMiddleRow(pane, 30);
        QCOMPARE(lineUnder(pane, pressPos).at(30), QChar(QChar::Space));

        pressLeftButton(pane, pressPos, 2);
        QVERIFY2(pane->mMouseTrackLevel == 2, "the two presses were too far apart to count as a double-click");
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pressPos);

        QCOMPARE(highlightedText(), QString());
        QCOMPARE(copiedText(pane), mNothingCopied);
        QCOMPARE(copiedHtml(pane), mNothingCopied);
    }

    // Below the last line there is no line for a Ctrl+click to select, so it
    // must not highlight from wherever the selection's endpoints were left.
    void test_ctrlClickBelowTheTextSelectsNothing()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()\necho('one two\\nthree four\\nfive six\\n')\n")), "the echo() call failed");
        QTest::qWait(100ms);

        const QPointF secondRow(pane->mFontWidth * 2.5, pane->mFontHeight * 1.5);
        QCOMPARE(lineUnder(pane, secondRow), qsl("three four"));
        pressLeftButton(pane, secondRow, 3);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, secondRow);
        QCOMPARE(highlightedText(), qsl("three four"));

        // long enough after the triple-click not to count as part of it
        QTest::qWait(350ms);
        const QPointF firstRow(pane->mFontWidth * 2.5, pane->mFontHeight * 0.5);
        pressLeftButton(pane, firstRow, 1);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, firstRow);
        QCOMPARE(highlightedText(), QString());

        const QPointF belowTheText = cellInMiddleRow(pane, 2);
        const int lineBelowTheText = static_cast<int>(belowTheText.y()) / pane->mFontHeight + pane->imageTopLine();
        QVERIFY2(lineBelowTheText >= static_cast<int>(host->mainConsoleView()->buffer.lineBuffer.size()), "the middle of the pane is not below the text");
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, belowTheText, Qt::ControlModifier);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, belowTheText, Qt::ControlModifier);

        QCOMPARE(highlightedText(), QString());
        QCOMPARE(copiedText(pane), mNothingCopied);
    }

    // #13093: with timestamps on, the press is in their column. Without a
    // closing newline the last line holds text, as it does under a prompt,
    // and the press is left of that text's end.
    void test_dragUpFromBelowTheTextStartsAtTheText_data()
    {
        QTest::addColumn<bool>("timestamps");
        QTest::addColumn<bool>("lastLineEnded");
        QTest::newRow("plain") << false << true;
        QTest::newRow("timestamps") << true << true;
        QTest::newRow("text on the last line") << false << false;
        QTest::newRow("text on the last line, timestamps") << true << false;
    }

    void test_dragUpFromBelowTheTextStartsAtTheText()
    {
        QFETCH(bool, timestamps);
        QFETCH(bool, lastLineEnded);

        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        TMainConsole* console = mudlet::self()->getActiveHost()->mainConsoleView();
        runLua(qsl("clearWindow()\necho('one two\\nthree four\\nfive six%1')\n").arg(lastLineEnded ? qsl("\\n") : QString()));
        console->slot_toggleTimeStamps(timestamps);
        QCOMPARE(console->showTimeStamps(), timestamps);
        QTest::qWait(100ms);
        const int gutter = timestamps ? static_cast<int>(TBuffer::smTimeStampFormat.size()) : 0;

        const QPointF startOfFour((gutter + 6.5) * pane->mFontWidth, pane->mFontHeight * 1.5);
        const QPointF endOfFour((gutter + 9.5) * pane->mFontWidth, pane->mFontHeight * 1.5);
        QCOMPARE(lineUnder(pane, startOfFour), qsl("three four"));
        pressLeftButton(pane, startOfFour, 1);
        moveAndReleaseLeftButton(pane, endOfFour);
        QCOMPARE(highlightedText(), qsl("four"));

        // long enough after the last click not to make the next press a double-click
        QTest::qWait(350ms);
        const QPointF belowTheText = cellInMiddleRow(pane, 2);
        const int lineBelowTheText = static_cast<int>(belowTheText.y()) / pane->mFontHeight + pane->imageTopLine();
        QVERIFY2(lineBelowTheText >= static_cast<int>(console->buffer.lineBuffer.size()), "the middle of the pane is not below the text");
        const QPointF eOfOne((gutter + 2.5) * pane->mFontWidth, pane->mFontHeight * 0.5);
        QCOMPARE(lineUnder(pane, eOfOne), qsl("one two"));
        pressLeftButton(pane, belowTheText, 1);
        moveAndReleaseLeftButton(pane, eOfOne);

        QCOMPARE(highlightedText(), qsl("e two\nthree four\nfive six"));
        QCOMPARE(copiedText(pane), lastLineEnded ? qsl("e two\nthree four\nfive six\n") : qsl("e two\nthree four\nfive six"));
    }

    // Straight after a click the press counts as a double-click's second half,
    // which drags word by word from the empty last line
    void test_dragUpFromBelowTheTextSoonAfterAClickStartsAtTheText()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        TMainConsole* console = mudlet::self()->getActiveHost()->mainConsoleView();
        runLua(qsl("clearWindow()\necho('one two\\nthree four\\nfive six\\n')\n"));
        QTest::qWait(100ms);

        const QPointF startOfFour(6.5 * pane->mFontWidth, pane->mFontHeight * 1.5);
        const QPointF endOfFour(9.5 * pane->mFontWidth, pane->mFontHeight * 1.5);
        QCOMPARE(lineUnder(pane, startOfFour), qsl("three four"));
        pressLeftButton(pane, startOfFour, 1);
        moveAndReleaseLeftButton(pane, endOfFour);
        QCOMPARE(highlightedText(), qsl("four"));

        const QPointF belowTheText = cellInMiddleRow(pane, 2);
        const int lineBelowTheText = static_cast<int>(belowTheText.y()) / pane->mFontHeight + pane->imageTopLine();
        QVERIFY2(lineBelowTheText >= static_cast<int>(console->buffer.lineBuffer.size()), "the middle of the pane is not below the text");
        QVERIFY2(console->buffer.lineBuffer.last().isEmpty(), "the last line holds text, so the press is not on an empty line");
        const QPointF eOfOne(2.5 * pane->mFontWidth, pane->mFontHeight * 0.5);
        pressLeftButton(pane, belowTheText, 1);
        QVERIFY2(pane->mMouseTrackLevel == 2, "the press came too long after the drag to count as a double-click");
        moveAndReleaseLeftButton(pane, eOfOne);

        QCOMPARE(highlightedText(), qsl("one two\nthree four\nfive six"));
    }

    // The emoji is a surrogate pair and the accented letter is three code units, so
    // whichever end of the drag is later in the line has to take the whole character
    void test_aDragEndingOnACharacterOfSeveralCodeUnitsCopiesAllOfIt_data()
    {
        QTest::addColumn<QString>("line");
        QTest::addColumn<int>("pressColumn");
        QTest::addColumn<int>("releaseColumn");
        QTest::addColumn<QString>("expected");
        QTest::newRow("released on an emoji") << qsl("ab\U0001F642cd") << 0 << 2 << qsl("ab\U0001F642");
        QTest::newRow("pressed on an emoji") << qsl("ab\U0001F642cd") << 2 << 0 << qsl("ab\U0001F642");
        QTest::newRow("released on a letter with two combining accents") << qsl("xe\u0323\u0302yz") << 0 << 1 << qsl("xe\u0323\u0302");
    }

    void test_aDragEndingOnACharacterOfSeveralCodeUnitsCopiesAllOfIt()
    {
        QFETCH(QString, line);
        QFETCH(int, pressColumn);
        QFETCH(int, releaseColumn);
        QFETCH(QString, expected);

        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        QVERIFY2(mudlet::self()->getActiveHost()->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()\necho('%1\\n')\n").arg(line)), "the echo() call failed");
        QTest::qWait(100ms);
        const QPointF pressPos(pane->mFontWidth * (pressColumn + 0.5), pane->mFontHeight * 0.5);
        const QPointF releasePos(pane->mFontWidth * (releaseColumn + 0.5), pane->mFontHeight * 0.5);
        QCOMPARE(lineUnder(pane, pressPos), line);

        pressLeftButton(pane, pressPos, 1);
        moveAndReleaseLeftButton(pane, releasePos);

        QCOMPARE(highlightedText(), expected);
        QCOMPARE(copiedText(pane), expected);
    }

    // A combining accent does not join a separator to the word after it, so a
    // word drag onto the separator still stops at the double-clicked word
    void test_aWordDragOntoASeparatorCarryingAnAccentStopsAtTheClickedWord_data()
    {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("expected");
        QTest::newRow("a space") << qsl("ab ́cd ef") << qsl("ab");
        QTest::newRow("a quote") << qsl("ab\"́cd ef") << qsl("ab");
        QTest::newRow("a word ending on an emoji") << qsl("ab\U0001F642 cd") << qsl("ab\U0001F642");
    }

    void test_aWordDragOntoASeparatorCarryingAnAccentStopsAtTheClickedWord()
    {
        QFETCH(QString, line);
        QFETCH(QString, expected);

        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        QVERIFY2(mudlet::self()->getActiveHost()->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()\necho('%1\\n')\n").arg(line)), "the echo() call failed");
        QTest::qWait(100ms);
        const QPointF pressPos(pane->mFontWidth * 0.5, pane->mFontHeight * 0.5);
        const QPointF releasePos(pane->mFontWidth * 2.5, pane->mFontHeight * 0.5);
        QCOMPARE(lineUnder(pane, pressPos), line);

        pressLeftButton(pane, pressPos, 2);
        QVERIFY2(pane->mMouseTrackLevel == 2, "the two presses were too far apart to count as a double-click");
        moveAndReleaseLeftButton(pane, releasePos);

        QCOMPARE(highlightedText(), expected);
        QCOMPARE(copiedText(pane), expected);
    }

    // A plain drag has to order its two ends itself whichever way it runs, as
    // the copy does not reorder them.
    void test_plainDragCopiesWhatIsHighlighted_data()
    {
        QTest::addColumn<int>("pressColumn");
        QTest::addColumn<int>("releaseColumn");
        QTest::addColumn<int>("rowsDragged");
        QTest::newRow("left to right") << 18 << 25 << 0;
        QTest::newRow("right to left") << 37 << 31 << 0;
        QTest::newRow("top to bottom") << 31 << 25 << 1;
        QTest::newRow("bottom to top") << 25 << 31 << -1;
    }

    void test_plainDragCopiesWhatIsHighlighted()
    {
        QFETCH(int, pressColumn);
        QFETCH(int, releaseColumn);
        QFETCH(int, rowsDragged);

        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        const QPointF pressPos = cellInMiddleRow(pane, pressColumn);
        const QPointF releasePos = cellInMiddleRow(pane, releaseColumn) + QPointF(0, rowsDragged * pane->mFontHeight);
        const bool forwards = rowsDragged > 0 || (rowsDragged == 0 && pressColumn < releaseColumn);
        const QString firstLine = lineUnder(pane, forwards ? pressPos : releasePos);
        const QString lastLine = lineUnder(pane, forwards ? releasePos : pressPos);
        const int firstColumn = forwards ? pressColumn : releaseColumn;
        const int lastColumn = forwards ? releaseColumn : pressColumn;
        QVERIFY2(firstLine.endsWith(qsl("eleven")) && lastLine.endsWith(qsl("eleven")), "the drag is not over lines of prose");
        const QString expected = rowsDragged == 0 ? firstLine.mid(firstColumn, lastColumn - firstColumn + 1) : firstLine.mid(firstColumn) + QChar::LineFeed + lastLine.left(lastColumn + 1);

        pressLeftButton(pane, pressPos, 1);
        moveAndReleaseLeftButton(pane, releasePos);

        QCOMPARE(highlightedText(), expected);
        QCOMPARE(copiedText(pane), expected);
    }

    // Word wrapping only breaks a line to fit the console, so a copy has to put
    // the pieces back together as they were printed: the spaces a break at a
    // space dropped go back in, the hanging indent stays out, and a break with
    // no space at it - part way through a word, or after a hyphen - joins with
    // nothing between. Lines that were ended stay apart.
    void test_copyRejoinsLinesSplitByWordWrapping_data()
    {
        QTest::addColumn<QString>("sent");
        QTest::addColumn<int>("hangingIndent");
        QTest::newRow("break at a space") << qsl("a quick brownish fox jumps over it") << 0;
        QTest::newRow("break before a word") << qsl("the quick brown fox jumps over the lazy dog") << 0;
        QTest::newRow("several spaces at a break") << mSeveralSpaces << 0;
        QTest::newRow("no break opportunity") << qsl("abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJ") << 0;
        QTest::newRow("hyphenated") << qsl("they will co-operate if asked") << 0;
        QTest::newRow("hanging indent") << qsl("the quick brown fox jumps over the lazy dog") << 4;
        QTest::newRow("several spaces and a hanging indent") << mSeveralSpaces << 4;
        QTest::newRow("two lines sent") << qsl("the quick brown fox jumps\nover the lazy dog and away it goes") << 3;
    }

    void test_copyRejoinsLinesSplitByWordWrapping()
    {
        QFETCH(QString, sent);
        QFETCH(int, hangingIndent);

        TTextEdit* pane = paneWithWrappedText(sent + QChar::LineFeed, 16, hangingIndent);
        QVERIFY2(pane, "the wrapped text never reached the upper pane");

        QCOMPARE(copiedText(pane), sent);
    }

    // Selecting from inside a wrapped line's hanging indent must not copy the
    // indent, which was never printed.
    void test_copyFromInsideAHangingIndentLeavesTheIndentOut()
    {
        TTextEdit* pane = paneWithWrappedText(mSeveralSpaces + QChar::LineFeed, 16, 4);
        QVERIFY2(pane, "the wrapped text never reached the upper pane");
        auto& buffer = mudlet::self()->getActiveHost()->mainConsoleView()->buffer;
        const int continuation = pane->mPA.y() + 1;
        QVERIFY2(buffer.line(continuation).startsWith(qsl("    ")), qPrintable(qsl("the second line was not indented: '%1'").arg(buffer.line(continuation))));

        pane->mPA = QPoint(2, continuation);
        const QString continuationText = buffer.line(continuation).trimmed();

        QCOMPARE(copiedText(pane), mSeveralSpaces.mid(mSeveralSpaces.indexOf(continuationText)));
    }

    // Part of a wrapped paragraph, and a single word inside one of its wrapped
    // lines, come out as just what was selected.
    void test_copyPartOfAWrappedLine()
    {
        TTextEdit* pane = paneWithWrappedText(mSeveralSpaces + QChar::LineFeed, 16, 4);
        QVERIFY2(pane, "the wrapped text never reached the upper pane");
        auto& buffer = mudlet::self()->getActiveHost()->mainConsoleView()->buffer;
        const int firstLine = pane->mPA.y();
        const int clockColumn = static_cast<int>(buffer.line(firstLine + 1).indexOf(qsl("clock")));
        QVERIFY2(clockColumn > 4, qPrintable(buffer.line(firstLine + 1)));

        pane->mPA = QPoint(3, firstLine);
        pane->mPB = QPoint(clockColumn + 4, firstLine + 1);
        QCOMPARE(copiedText(pane), qsl("is very late.   The clock"));

        pane->mPA = QPoint(clockColumn, firstLine + 1);
        QCOMPARE(copiedText(pane), qsl("clock"));
    }

    // Echoing onto a line that has already wrapped rewraps the last part of
    // it, which has to keep the spaces its own break dropped.
    void test_copyRejoinsTextEchoedOntoAWrappedLine()
    {
        TConsole* console = consoleWrappingAt(16, 0);
        QVERIFY(console);
        TTextEdit* pane = paneWithWrappedText(console, qsl("It is very late.   The clock"));
        QVERIFY2(pane, "the wrapped text never reached the upper pane");

        console->print(qsl(" strikes eleven.\n"));
        selectToTheEnd(pane);

        QCOMPARE(copiedText(pane), mSeveralSpaces);
    }

    // A space that one echo ends on, right where the line wraps, still stands
    // between it and what the next echo carries on with.
    void test_copyRejoinsEchoesSplitAtTheWrapColumn()
    {
        TConsole* console = consoleWrappingAt(16, 0);
        QVERIFY(console);
        TTextEdit* pane = paneWithWrappedText(console, qsl("xxxxxxxxxxxx yyyyyyyyyyyyyyyy "));
        QVERIFY2(pane, "the wrapped text never reached the upper pane");

        console->print(qsl("zzz\n"));
        selectToTheEnd(pane);

        QCOMPARE(copiedText(pane), qsl("xxxxxxxxxxxx yyyyyyyyyyyyyyyy zzz"));
    }

    // The spaces the next echo starts with fall at that same break, so they
    // are dropped from the line and kept for the copy just as the one space is.
    void test_copyKeepsTheSpacesAnEchoAfterTheWrapColumnStartsWith()
    {
        TConsole* console = consoleWrappingAt(16, 0);
        QVERIFY(console);
        TTextEdit* pane = paneWithWrappedText(console, qsl("xxxxxxxxxxxx yyyyyyyyyyyyyyyy "));
        QVERIFY2(pane, "the wrapped text never reached the upper pane");

        console->print(qsl("  zzz\n"));
        selectToTheEnd(pane);

        QCOMPARE(copiedText(pane), qsl("xxxxxxxxxxxx yyyyyyyyyyyyyyyy   zzz"));
    }

    // A game line is over once its line feed arrives, even one that wrapped
    // in the spaces it ended on, so what is printed next starts a new line.
    void test_copyDoesNotJoinWhatFollowsAGameLineThatWrappedInItsLastSpaces()
    {
        TConsole* console = consoleWrappingAt(16, 0);
        QVERIFY(console);
        const int firstLine = static_cast<int>(console->buffer.lineBuffer.size()) - 1;
        runLua(qsl("feedTriggers('xxxxxxxxxxxx yyyyyyyyyyyyyyyy \\n')"));
        console->print(qsl("zzz\n"));
        TTextEdit* pane = upperPane();
        pane->mPA = QPoint(0, firstLine);
        selectToTheEnd(pane);
        pane->mSelectedRegion = QRegion(0, 0, 1, 1);

        QCOMPARE(copiedText(pane), qsl("xxxxxxxxxxxx yyyyyyyyyyyyyyyy\nzzz"));
    }

    // MXP's <DEST EOL> discards the last line to print a new one in its place,
    // which is no part of the line above even when the discarded one was.
    void test_copyDoesNotJoinWhatReplacesADiscardedWrappedLine()
    {
        TConsole* console = consoleWrappingAt(16, 0);
        QVERIFY(console);
        TTextEdit* pane = paneWithWrappedText(console, qsl("the quick brown fox jumps"));
        QVERIFY2(pane, "the wrapped text never reached the upper pane");

        console->discardLastLine();
        console->print(qsl("zzz\n"));
        selectToTheEnd(pane);

        QCOMPARE(copiedText(pane), qsl("the quick brown \nzzz"));
    }

    // The spaces each wrapped line dropped are kept line by line, so they have
    // to stay with their lines when other lines come and go around them.
    void test_copyRejoinsWrappedLinesAfterAnEarlierLineIsDeleted()
    {
        TConsole* console = consoleWrappingAt(16, 0);
        QVERIFY(console);
        runLua(qsl("moveCursor(0, %1) deleteLine()").arg(lineNumberOf(qsl("ready"))));
        TTextEdit* pane = paneWithWrappedText(console, mSeveralSpaces + QChar::LineFeed);
        QVERIFY2(pane, "the wrapped text never reached the upper pane");

        QCOMPARE(copiedText(pane), mSeveralSpaces);
    }

    void test_copyRejoinsWrappedLinesAfterTheOldestLinesAreTrimmed()
    {
        TConsole* console = consoleWrappingAt(16, 0);
        QVERIFY(console);
        // an odd batch, so wrapped lines out of step with their dropped spaces
        // do not happen to line up with another break's
        console->buffer.setBufferSize(100, 7);
        for (int previousSize = 0; console->buffer.size() > previousSize;) {
            previousSize = console->buffer.size();
            console->print(qsl("filler\n"));
        }
        TTextEdit* pane = paneWithWrappedText(console, mSeveralSpaces + QChar::LineFeed);
        QVERIFY2(pane, "the wrapped text never reached the upper pane");

        QCOMPARE(copiedText(pane), mSeveralSpaces);
    }

    void test_copyRejoinsWrappedLinesAfterALineFeedIsInsertedAboveThem()
    {
        TConsole* console = consoleWrappingAt(16, 0);
        QVERIFY(console);
        TTextEdit* pane = paneWithWrappedText(console, mSeveralSpaces + QChar::LineFeed);
        QVERIFY2(pane, "the wrapped text never reached the upper pane");

        runLua(qsl("moveCursor(2, %1) insertText('X\\n')").arg(lineNumberOf(qsl("before"))));
        QCOMPARE(lineNumberOf(qsl("fore")), pane->mPA.y());
        pane->mPA.ry() += 1;
        selectToTheEnd(pane);

        QCOMPARE(copiedText(pane), mSeveralSpaces);
    }

    // A line feed a script inserts into a wrapped line starts a line of its
    // own, so what follows it is neither joined back on nor stripped of its
    // leading spaces as though they were a hanging indent.
    void test_copyKeepsALineFeedInsertedIntoAWrappedLine()
    {
        TTextEdit* pane = paneWithWrappedText(qsl("the quick brown fox jumps over the lazy dog\n"), 16, 0);
        QVERIFY2(pane, "the wrapped text never reached the upper pane");
        auto& buffer = mudlet::self()->getActiveHost()->mainConsoleView()->buffer;
        const int continuation = pane->mPA.y() + 1;
        QVERIFY2(buffer.line(continuation).startsWith(qsl("fox ")), qPrintable(buffer.line(continuation)));

        runLua(qsl("moveCursor(3, %1) insertText('\\n  ')").arg(continuation));
        selectToTheEnd(pane);

        QCOMPARE(copiedText(pane), qsl("the quick brown fox\n   jumps over the lazy dog"));
    }

    // Once the line a wrapped one was split off is deleted, the rest of it
    // follows whatever line is left above, which it must not be joined onto.
    void test_copyDoesNotJoinWhatWasWrappedOffADeletedLine()
    {
        TTextEdit* pane = paneWithWrappedText(qsl("the quick brown fox jumps over the lazy dog\n"), 16, 0);
        QVERIFY2(pane, "the wrapped text never reached the upper pane");
        const int firstLine = pane->mPA.y();

        runLua(qsl("moveCursor(0, %1) deleteLine()").arg(firstLine));
        pane->mPA = QPoint(0, firstLine - 1);
        selectToTheEnd(pane);

        QCOMPARE(copiedText(pane), qsl("before\nfox jumps over the lazy dog"));
    }

    // A double-click leaves mMouseTrackLevel at 2, which must not widen a
    // selection a screen reader makes afterwards.
    void test_screenReaderSelectionAfterADoubleClickIsNotWidenedToWords()
    {
        QAccessible::installFactory(TAccessibleTextEdit::textEditFactory);
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");

        const QPointF pressPos = cellInMiddleRow(pane, 33);
        pressLeftButton(pane, pressPos, 2);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pressPos);
        QCOMPARE(highlightedText(), qsl("faintly"));
        QCOMPARE(copiedText(pane), qsl("faintly"));

        QAccessibleInterface* pInterface = QAccessible::queryAccessibleInterface(pane);
        QVERIFY2(pInterface && pInterface->textInterface(), "no QAccessibleTextInterface for the console");

        // columns 20-33 start inside "distance" and end inside "faintly"
        const int y = static_cast<int>(pressPos.y()) / pane->mFontHeight + pane->imageTopLine();
        pInterface->textInterface()->removeSelection(0);
        pInterface->textInterface()->addSelection(pane->offsetForPosition(y, 20), pane->offsetForPosition(y, 34));

        QCOMPARE(highlightedText(), qsl("stance you fai"));
        QCOMPARE(copiedText(pane), qsl("stance you fai"));
    }

    // The mouse selection is a flag on each TChar, so whatever the line's
    // characters are held in has to keep them where they are once a selection
    // has been made over them. Text arriving on the line that is already under
    // selection - a prompt, an echo - is how that gets tested in practice.
    void test_appendingToASelectedLineKeepsItHighlighted()
    {
        mpServer->setWelcomeMessage(fillerText());
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(QString(100, QLatin1Char('X'))), "Filler text never reached the buffer");

        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);

        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");

        TMainConsole* console = mudlet::self()->getActiveHost()->mainConsoleView();
        console->print(qsl("\nselected"));
        const int y = console->buffer.getLastLineNumber();
        QCOMPARE(console->buffer.line(y), qsl("selected"));

        pane->slot_selectAll();
        QVERIFY2(console->buffer.buffer.at(y).at(0).isSelected(), "selecting all did not mark the last line, so a dropped flag below could not be told from one that was never set");

        // enough for the line to outgrow whatever it is held in, but short
        // enough that it cannot wrap and move to a line of its own
        console->print(QString(20, QLatin1Char('z')));
        QCOMPARE(console->buffer.getLastLineNumber(), y);

        QVERIFY2(console->buffer.buffer.at(y).at(0).isSelected(), "text arriving on a selected line deselected the characters that were already on it");

        pane->unHighlight();
        QVERIFY2(console->buffer.buffer.at(y).uniform(), "deselecting did not store the line as one TChar");
        QCOMPARE(highlightedText(), QString());
    }

    // Each line held as one TChar per character costs 16 bytes a character, which
    // a line in one format otherwise does without
    void test_selectingAllKeepsLinesInOneFormatStoredAsOne()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        const TBuffer& buffer = mudlet::self()->getActiveHost()->mainConsoleView()->buffer;
        const int y = lineNumberOf(proseLine(scmProseFirstNumber));
        QVERIFY2(buffer.buffer.at(y).uniform(), "the prose is not stored as one TChar a line, so selecting it has nothing to expand");
        const int heldBefore = proseLinesHeldPerCharacter();

        pane->slot_selectAll();
        QVERIFY(highlightedText().contains(proseLine(scmProseLastNumber)));
        QCOMPARE(proseLinesHeldPerCharacter(), heldBefore);

        pane->unHighlight();
        QCOMPARE(highlightedText(), QString());
        QCOMPARE(proseLinesHeldPerCharacter(), heldBefore);
    }

    void test_deselectingStoresPartlySelectedLinesAsOneAgain()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        const int heldBefore = proseLinesHeldPerCharacter();

        // down three lines, then back up two, so two lines leave the selection while the button is held
        const QPointF pressPos = cellInMiddleRow(pane, 5);
        const QPointF lineDown(0, pane->mFontHeight);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, pressPos);
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, cellInMiddleRow(pane, 10) + 3 * lineDown);
        moveAndReleaseLeftButton(pane, cellInMiddleRow(pane, 10) + lineDown);
        QCOMPARE(highlightedText(), lineUnder(pane, pressPos).mid(5) + QChar::LineFeed + lineUnder(pane, pressPos + lineDown).left(11));
        QCOMPARE(proseLinesHeldPerCharacter(), heldBefore + 2);

        // the next click must not join the drag's press into a double-click
        QTest::qWait(400ms);
        const QPointF elsewhere = cellInMiddleRow(pane, 20);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, elsewhere);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, elsewhere);
        QCOMPARE(highlightedText(), QString());
        QCOMPARE(proseLinesHeldPerCharacter(), heldBefore);
    }

    void test_recolouringPartOfAHighlightedLineKeepsAllOfItHighlighted()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "the prose never reached the upper pane");
        const TBuffer& buffer = mudlet::self()->getActiveHost()->mainConsoleView()->buffer;
        const QString text = proseLine(scmProseFirstNumber);
        const int y = lineNumberOf(text);
        QVERIFY2(buffer.buffer.at(y).uniform(), "the prose is not stored as one TChar a line, so recolouring it has nothing to expand");

        pane->slot_selectAll();
        runLua(qsl("moveCursor('main', 0, %1) selectSection(3, 3) setFgColor(255, 0, 0) deselect()").arg(y));
        QVERIFY2(!buffer.buffer.at(y).uniform(), "recolouring part of the line left it stored as one TChar");
        int highlighted = 0;
        for (const TChar& character : buffer.buffer.at(y)) {
            highlighted += character.isSelected() ? 1 : 0;
        }
        QCOMPARE(highlighted, static_cast<int>(text.size()));

        pane->unHighlight();
        QCOMPARE(highlightedText(), QString());
        QVERIFY2(!buffer.buffer.at(y).uniform(), "deselecting stored a line in two colours as one TChar");
        QCOMPARE(buffer.buffer.at(y).at(3).foreground(), QColor(255, 0, 0));
        QVERIFY(buffer.buffer.at(y).at(2).foreground() != QColor(255, 0, 0));
    }

    // Selected text takes its background as the pen, and a transparent cell
    // borrows the console's for that - whose alpha a script may have set to 0
    void test_selectedTransparentTextStaysVisibleOnATransparentConsole()
    {
        mpServer->setWelcomeMessage(qsl("selection test\r\n"));
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(qsl("selection test")), "the welcome text never reached the buffer");
        Host* host = mudlet::self()->getActiveHost();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("setBackgroundColor('main', 10, 20, 30, 0)")));

        TMainConsole* console = host->mainConsoleView();
        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");
        // a system message, then game text on a background barely there
        for (const QColor& background : {QColor(QColorConstants::Transparent), QColor(10, 20, 30, 1)}) {
            const QString text = qsl("system\n");
            console->buffer.append(text, 0, text.size(), QColorConstants::White, background, TChar::None, 0);
            const int y = console->buffer.getLastLineNumber() - 1;
            QCOMPARE(console->buffer.line(y), qsl("system"));
            for (auto& character : console->buffer.buffer[y].expand()) {
                character.select();
            }

            TTextEdit::LineLayout layout;
            pane->layoutLine(y, 0, pane->timeStampCharStyle(), layout);
            int glyphs = 0;
            for (const auto& run : layout) {
                if (run.style && !run.grapheme.isEmpty()) {
                    ++glyphs;
                    QCOMPARE(run.fgColor, QColor(10, 20, 30));
                }
            }
            QCOMPARE(glyphs, 6);
        }
    }

    // #6363: the mouse cursor becomes a hand over a link, and the reset back to
    // the I-beam lives inside two bounds checks in updateTextCursor(). Leaving
    // the link sideways lands on a character that answers those checks, so the
    // reset runs; leaving it downwards lands past the last line of the buffer,
    // where neither check is satisfied and the hand is left on screen.
    void test_theCursorStopsBeingAHandAfterTheMouseLeavesALinkDownwards()
    {
        mpServer->setWelcomeMessage(qsl("cursor test\r\n"));
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(qsl("cursor test")), "the welcome text never reached the buffer");

        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);

        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");

        auto host = mudlet::self()->getActiveHost();
        // the profile's own startup output otherwise fills the pane, leaving no
        // blank rows under the link for the mouse to move down into
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()\nechoLink('LinkForCursorTest', [[ ]], '', true)\n")), "the echoLink() call failed");
        QVERIFY2(waitForTextInBuffer(qsl("LinkForCursorTest")), "the link text never reached the buffer");
        QTest::qWait(100ms);

        // the link's own pixel is found rather than calculated, so a timestamp
        // gutter or a font of another size cannot put this on the wrong cell
        QPoint overTheLink;
        for (int y = pane->mFontHeight / 2; y < pane->height() && overTheLink.isNull(); y += pane->mFontHeight) {
            for (int x = pane->mFontWidth / 2; x < pane->width(); x += pane->mFontWidth) {
                sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, QPointF(x, y));
                if (pane->cursor().shape() == Qt::PointingHandCursor) {
                    overTheLink = QPoint(x, y);
                    break;
                }
            }
        }
        QVERIFY2(!overTheLink.isNull(), "no pixel of the pane produced the hand cursor, so the move below proves nothing");
        QCOMPARE(pane->cursor().shape(), Qt::PointingHandCursor);

        // straight down from the link, into the empty part of the pane below
        // every line the buffer holds
        const int emptyRowY = pane->height() - (pane->mFontHeight / 2);
        QVERIFY2((emptyRowY / pane->mFontHeight) + pane->imageTopLine() >= static_cast<int>(pane->mpBuffer->buffer.size()),
                 "the chosen row still holds text, so it does not exercise the reported case");
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, QPointF(overTheLink.x(), emptyRowY));

        QCOMPARE(pane->cursor().shape(), Qt::IBeamCursor);
    }

    // The same reset, reached by the other bounds check: an empty line inside
    // the buffer answers the line check but has no character to look a link up
    // on, so convertMouseXToBufferX() falls out of its loop and the reset has to
    // come from the character check instead. That check also stands between the
    // condition and its own at(tCharIndex) call, so losing it on this arm throws
    // rather than merely stranding the hand.
    void test_theCursorStopsBeingAHandOverAnEmptyLineInsideTheBuffer()
    {
        mpServer->setWelcomeMessage(qsl("cursor test\r\n"));
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(qsl("cursor test")), "the welcome text never reached the buffer");

        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);

        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");

        auto host = mudlet::self()->getActiveHost();
        // Hide would keep the blank line out of the buffer and ReplaceWithSpace
        // would give it a character to find, either of which leaves this
        // exercising the same arm as the test above
        host->mBlankLineBehaviour = Host::BlankLineBehaviour::Show;
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()\nechoLink('LinkAboveEmptyRow', [[ ]], '', true)\necho('\\n\\nrowBelowTheBlankOne\\n')\n")),
                 "the echoLink() call failed");
        QVERIFY2(waitForTextInBuffer(qsl("rowBelowTheBlankOne")), "the text under the blank line never reached the buffer");
        QTest::qWait(100ms);

        QPoint overTheLink;
        for (int y = pane->mFontHeight / 2; y < pane->height() && overTheLink.isNull(); y += pane->mFontHeight) {
            for (int x = pane->mFontWidth / 2; x < pane->width(); x += pane->mFontWidth) {
                sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, QPointF(x, y));
                if (pane->cursor().shape() == Qt::PointingHandCursor) {
                    overTheLink = QPoint(x, y);
                    break;
                }
            }
        }
        QVERIFY2(!overTheLink.isNull(), "no pixel of the pane produced the hand cursor, so the move below proves nothing");
        QCOMPARE(pane->cursor().shape(), Qt::PointingHandCursor);

        // straight down onto the blank line, which the row under it keeps inside
        // the buffer
        const int blankRowY = overTheLink.y() + pane->mFontHeight;
        const int blankRowLine = (blankRowY / pane->mFontHeight) + pane->imageTopLine();
        QVERIFY2(blankRowLine < static_cast<int>(pane->mpBuffer->buffer.size()), "the row below the link is past the buffer, which is the case the test above covers rather than this one");
        QVERIFY2(pane->mpBuffer->buffer.at(blankRowLine).empty(),
                 qPrintable(
                         qsl("the row below the link holds %1 characters rather than none, so the character check is not what has to reject it").arg(pane->mpBuffer->buffer.at(blankRowLine).size())));
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, QPointF(overTheLink.x(), blankRowY));

        QCOMPARE(pane->cursor().shape(), Qt::IBeamCursor);
    }

    // Leaving for the command line or another window sends the pane no move
    // event, only a Leave
    void test_aLinkStopsBeingHoveredWhenTheMouseLeavesThePane()
    {
        mpServer->setWelcomeMessage(qsl("hover test\r\n"));
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(qsl("hover test")), "the welcome text never reached the buffer");

        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);

        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");
        TBuffer* buffer = pane->mpBuffer;

        runLua(qsl("clearWindow()\nechoLink('LinkForHoverTest', [[ ]], '', true)\n"));
        QVERIFY2(waitForTextInBuffer(qsl("LinkForHoverTest")), "the link text never reached the buffer");
        // A link without a hover style of its own never takes the hover state
        TLinkStore& links = buffer->mLinkStore;
        Mudlet::HyperlinkStyling styling;
        styling.hasCustomStyling = true;
        styling.hoverStyle.hasCustomStyling = true;
        styling.hoverStyle.isBold = true;
        links.setStyling(links.getCurrentLinkID(), styling);
        QTest::qWait(100ms);

        int hoveredLink = 0;
        QPointF overTheLink;
        for (int y = pane->mFontHeight / 2; y < pane->height() && !hoveredLink; y += pane->mFontHeight) {
            for (int x = pane->mFontWidth / 2; x < pane->width() && !hoveredLink; x += pane->mFontWidth) {
                overTheLink = QPointF(x, y);
                sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, overTheLink);
                hoveredLink = buffer->getHoveredLink();
            }
        }
        QVERIFY2(hoveredLink > 0, "no pixel of the pane hovered the link, so the leave below proves nothing");
        QCOMPARE(buffer->getLinkState(hoveredLink), Mudlet::HyperlinkStyling::StateHover);

        // The partial repaint that update() alone gives may reuse the cached
        // screen and leave the hover ink showing
        pane->mForceUpdate = false;
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(pane, &leave);

        QCOMPARE(buffer->getHoveredLink(), 0);
        QVERIFY2(pane->mForceUpdate, "the leave dropped the hover state without asking for the whole pane to be redrawn");
        QVERIFY2(buffer->getLinkState(hoveredLink) != Mudlet::HyperlinkStyling::StateHover, "the link kept its hover style after the mouse left the pane");

        // A click holds the hover style off the link until the pointer has left
        // it, and leaving the pane counts as leaving the link
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, overTheLink);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, overTheLink);
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, overTheLink);
        QVERIFY2(buffer->getLinkState(hoveredLink) != Mudlet::HyperlinkStyling::StateHover, "the link took its hover style straight after the click, so the move below proves nothing");

        QApplication::sendEvent(pane, &leave);
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, overTheLink);
        QVERIFY2(buffer->getLinkState(hoveredLink) == Mudlet::HyperlinkStyling::StateHover, "a clicked link stayed without its hover style after the mouse left the pane and came back");

        // Both panes draw from one buffer, so leaving the lower pane must redraw
        // the upper one as well or it keeps showing the link as hovered
        TTextEdit* lowerPane = pane->mpConsole->mLowerPane;
        QVERIFY2(lowerPane, "No lower pane available");
        pane->mForceUpdate = false;
        QApplication::sendEvent(lowerPane, &leave);
        QCOMPARE(buffer->getHoveredLink(), 0);
        QVERIFY2(pane->mForceUpdate, "leaving the lower pane cleared the shared hover without redrawing the upper pane that also shows it");

        // Scrolled back, the lower pane shows the end of the buffer and can be
        // drawing the link as well
        buffer->setHoveredLink(hoveredLink);
        pane->mIsTailMode = false;
        lowerPane->mForceUpdate = false;
        QApplication::sendEvent(pane, &leave);
        pane->mIsTailMode = true;
        QCOMPARE(buffer->getHoveredLink(), 0);
        QVERIFY2(lowerPane->mForceUpdate, "leaving the scrolled-back upper pane cleared the shared hover without redrawing the lower pane that also shows it");
    }

    // #3031: the timestamp sits in a gutter to the left of the line's own text,
    // so a click there is taken to mean the line as a whole and selects all of
    // it the way a Ctrl+click does. Without that, the click lands on the line's
    // first character and a press and release in one place select nothing.
    void test_clickingOnATimestampSelectsTheWholeLine()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane showing the prose");
        TMainConsole* console = mudlet::self()->getActiveHost()->mainConsoleView();
        console->slot_toggleTimeStamps(true);
        QVERIFY2(console->showTimeStamps(), "the timestamp gutter never came on, so the click has nothing to land in");

        // The gutter is as wide as the timestamp format, so the first column of
        // the row is inside it
        const QPointF gutter = cellInMiddleRow(pane, 0);
        const QString line = lineUnder(pane, gutter);
        QVERIFY2(line.endsWith(qsl("eleven")), qPrintable(qsl("the row clicked on holds \"%1\" rather than one of the prose lines").arg(line)));

        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, gutter);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, gutter);

        QCOMPARE(highlightedText(), line);
        QCOMPARE(copiedText(pane), line);
    }

    // #6476: a right-click builds a menu of its own every time, so the one the
    // click before put up has to be gone - otherwise each right-click of the
    // session leaves another menu parented on the pane.
    void test_theRightClickMenuIsDestroyedWhenItCloses()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane showing the prose");

        const QPointF pos = cellInMiddleRow(pane, 5);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::RightButton, Qt::RightButton, pos);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::RightButton, Qt::NoButton, pos);

        QPointer<QMenu> menu = pane->findChildren<QMenu*>().value(0);
        QVERIFY2(menu, "the right click put up no menu");
        QVERIFY2(menu->findChild<QAction*>(qsl("consoleCopy")), "the menu is not the console's own");

        menu->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        QVERIFY2(menu.isNull(), "the menu did not delete itself on closing");
    }

    // A link for which opensMenu() is false (one command and no extra hint)
    // has no menu of its own, so a right click on it has to give the console's
    // menu, while a popup link or one with a one-item menu still gives its own,
    // and a disabled link or an unrevealed spoiler gives none
    void test_aRightClickOnALinkWithoutAMenuGivesTheConsolesMenu()
    {
        mpServer->setWelcomeMessage(qsl("menu test\r\n"));
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(qsl("menu test")), "the welcome text never reached the buffer");

        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);

        TTextEdit* pane = upperPane();
        QVERIFY2(pane, "No upper pane available");

        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(
                         qsl("clearWindow()\nechoLink('PlainLink', [[ ]], '', true)\necho('\\n')\nechoPopup('PopupLink', {[[ ]], [[ ]]}, {'first', 'second'}, true)\necho('\\n')\n")),
                 "the echoLink()/echoPopup() calls failed");
        const bool osc8WasEnabled = host->mEnableOSC8Hyperlinks;
        host->mEnableOSC8Hyperlinks = true;
        const QString esc = QString(QChar(0x1B));
        const QString st = esc + QLatin1Char('\\');
        const QString osc8Links = qsl("%1]8;;send:x?config={\"disabled\":true}%2DisabledLink%1]8;;%2\n%1]8;;send:x?config={\"spoiler\":true}%2SpoilerLink%1]8;;%2\n%1]8;;send:x?config={\"menu\":[{"
                                      "\"Item\":\"send:y\"}]}%2OneItemMenuLink%1]8;;%2\n")
                                          .arg(esc, st);
        const bool fed = host->getLuaInterpreter()->compileAndExecuteScript(qsl("feedTriggers([==[%1]==])").arg(osc8Links)) && waitForTextInBuffer(qsl("OneItemMenuLink"));
        host->mEnableOSC8Hyperlinks = osc8WasEnabled;
        QVERIFY2(fed, "the OSC 8 links never reached the buffer");
        QTest::qWait(100ms);

        QList<QPoint> overALink;
        for (int y = pane->mFontHeight / 2; y < pane->height() && overALink.size() < 5; y += pane->mFontHeight) {
            for (int x = pane->mFontWidth / 2; x < pane->width(); x += pane->mFontWidth) {
                sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, QPointF(x, y));
                if (pane->cursor().shape() == Qt::PointingHandCursor) {
                    overALink.append(QPoint(x, y));
                    break;
                }
            }
        }
        QVERIFY2(overALink.size() == 5, "the five links were not all found, so the clicks below prove nothing");

        auto menuFromRightClickAt = [&](const QPoint& pos) -> QPointer<QMenu> {
            for (auto* stale : pane->findChildren<QMenu*>()) {
                delete stale;
            }
            sendMouse(pane, QEvent::MouseButtonPress, Qt::RightButton, Qt::RightButton, pos);
            sendMouse(pane, QEvent::MouseButtonRelease, Qt::RightButton, Qt::NoButton, pos);
            const auto menus = pane->findChildren<QMenu*>();
            return menus.size() == 1 ? menus.first() : nullptr;
        };

        QPointer<QMenu> plainMenu = menuFromRightClickAt(overALink.at(0));
        QVERIFY2(plainMenu, "a right click on a link with one command did not put up exactly one menu");
        QVERIFY2(plainMenu->findChild<QAction*>(qsl("consoleCopy")), "the menu over a link with one command is not the console's own");
        plainMenu->close();

        QPointer<QMenu> popupMenu = menuFromRightClickAt(overALink.at(1));
        QVERIFY2(popupMenu, "a right click on a popup link did not put up exactly one menu");
        QVERIFY2(!popupMenu->findChild<QAction*>(qsl("consoleCopy")), "a popup link gave the console's menu instead of its own");
        popupMenu->close();

        for (int i : {2, 3}) {
            menuFromRightClickAt(overALink.at(i));
            QVERIFY2(pane->findChildren<QMenu*>().isEmpty(), qPrintable(qsl("a right click on the %1 link put up a menu").arg(i == 2 ? qsl("disabled") : qsl("unrevealed spoiler"))));
        }
        QVERIFY2(waitForTextInBuffer(qsl("SpoilerLink"), 1000), "the right click never revealed the spoiler, so it proves nothing about its menu");
        QPointer<QMenu> revealedSpoilerMenu = menuFromRightClickAt(overALink.at(3));
        QVERIFY2(revealedSpoilerMenu, "a right click on a revealed spoiler link did not put up exactly one menu");
        QVERIFY2(revealedSpoilerMenu->findChild<QAction*>(qsl("consoleCopy")), "a revealed spoiler link did not give the console's menu");
        revealedSpoilerMenu->close();

        // One command, but the menu's tooltip hint makes it a menu of its own
        QPointer<QMenu> oneItemMenu = menuFromRightClickAt(overALink.at(4));
        QVERIFY2(oneItemMenu, "a right click on a link with a one-item menu did not put up exactly one menu");
        QVERIFY2(!oneItemMenu->findChild<QAction*>(qsl("consoleCopy")), "a link with a one-item menu gave the console's menu instead of its own");
        oneItemMenu->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // #6351: the console actions are keyed on the unique name while the menu
    // entry is labelled with the display name. An entry that handed its label
    // back missed the map, indexed the empty list that left behind and took the
    // client down with it, so it has to carry the unique name through instead.
    // A regression here therefore aborts the run rather than failing this case.
    void test_aMouseEventEntryRaisesItsEventUnderTheUniqueName()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane showing the prose");

        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(qsl("mouseEventRanFor = ''\n"
                                                                        "function mouseEventTestHandler(_, uniqueName) mouseEventRanFor = uniqueName end\n"
                                                                        "registerAnonymousEventHandler('testMouseEventName', 'mouseEventTestHandler')\n"
                                                                        "addMouseEvent('testMouseUniqueName', 'testMouseEventName', 'A display name of its own', 'tooltip')\n")),
                 "the addMouseEvent() call failed");

        const QPointF pos = cellInMiddleRow(pane, 5);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::RightButton, Qt::RightButton, pos);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::RightButton, Qt::NoButton, pos);
        QPointer<QMenu> menu = pane->findChildren<QMenu*>().value(0);
        QVERIFY2(menu, "the right click put up no menu");

        QAction* entry = nullptr;
        for (QAction* pAction : menu->actions()) {
            if (pAction->text() == qsl("A display name of its own")) {
                entry = pAction;
                break;
            }
        }
        QVERIFY2(entry, "the mouse event got no entry in the console's right-click menu");
        entry->trigger();

        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "mouseEventRanFor");
        const QString ranFor = lua_isstring(L, -1) ? QString::fromUtf8(lua_tostring(L, -1)) : QString();
        lua_pop(L, 1);
        QCOMPARE(ranFor, qsl("testMouseUniqueName"));

        menu->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // #11401: a dropped selection leaves mPA and mPB behind, so an action picked
    // without one must not hand them on as though they were still selected.
    void test_aMouseEventPickedWithoutASelectionGetsNoCoordinates()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane showing the prose");

        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(
                         qsl("mouseSelectionSeen = ''\n"
                             "function mouseSelectionTestHandler(_, _, _, startCol, startLine, endCol, endLine)\n"
                             "  mouseSelectionSeen = string.format('%s %s %s %s', tostring(startCol), tostring(startLine), tostring(endCol), tostring(endLine))\n"
                             "end\n"
                             "registerAnonymousEventHandler('testMouseSelection', 'mouseSelectionTestHandler')\n"
                             "addMouseEvent('testMouseSelectionUnique', 'testMouseSelection', 'Show the selection')\n")),
                 "the addMouseEvent() call failed");

        auto selectionTheActionSees = [&]() -> QString {
            const QPointF pos = cellInMiddleRow(pane, 8);
            sendMouse(pane, QEvent::MouseButtonPress, Qt::RightButton, Qt::RightButton, pos);
            sendMouse(pane, QEvent::MouseButtonRelease, Qt::RightButton, Qt::NoButton, pos);
            QPointer<QMenu> menu = pane->findChildren<QMenu*>().value(0);
            if (!menu) {
                return qsl("no menu");
            }
            const QList<QAction*> actions = menu->actions();
            const auto entry = std::find_if(actions.cbegin(), actions.cend(), [](QAction* pAction) {
                return pAction->text() == qsl("Show the selection");
            });
            if (entry == actions.cend()) {
                return qsl("no entry");
            }
            (*entry)->trigger();
            menu->close();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

            lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
            lua_getglobal(L, "mouseSelectionSeen");
            const QString seen = QString::fromUtf8(lua_tostring(L, -1));
            lua_pop(L, 1);
            return seen;
        };

        QCOMPARE(selectionTheActionSees(), qsl("nil nil nil nil"));

        const QPointF dragStart = cellInMiddleRow(pane, 5);
        const QPointF dragEnd = cellInMiddleRow(pane, 15);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, dragStart);
        sendMouse(pane, QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, dragEnd);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, dragEnd);
        QVERIFY2(pane->hasSelectedText(), "the drag selected nothing");
        const QString selected = qsl("%1 %2 %3 %4").arg(pane->mPA.x()).arg(pane->mPA.y()).arg(pane->mPB.x()).arg(pane->mPB.y());
        QCOMPARE(selectionTheActionSees(), selected);

        QTest::qWait(350ms); // long enough after the drag's press not to count as a double-click
        const QPointF elsewhere = cellInMiddleRow(pane, 40);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, elsewhere);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, elsewhere);
        QVERIFY2(!pane->hasSelectedText(), "the click elsewhere left the selection in place");
        QCOMPARE(selectionTheActionSees(), qsl("nil nil nil nil"));
    }

    // The menu is non-modal, so a script can remove a mouse event while its
    // entry is still showing. Picking it then indexed an empty list, so a
    // regression aborts the run rather than failing this case.
    void test_aMouseEventRemovedWhileItsMenuIsOpenDoesNothing()
    {
        TTextEdit* pane = paneShowingProse();
        QVERIFY2(pane, "No upper pane showing the prose");

        auto host = mudlet::self()->getActiveHost();
        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(qsl("removedMouseEventRan = false\n"
                                                                        "function removedMouseEventHandler() removedMouseEventRan = true end\n"
                                                                        "registerAnonymousEventHandler('testRemovedMouseEvent', 'removedMouseEventHandler')\n"
                                                                        "addMouseEvent('testRemovedMouseUnique', 'testRemovedMouseEvent', 'Removed while open')\n")),
                 "the addMouseEvent() call failed");

        const QPointF pos = cellInMiddleRow(pane, 5);
        sendMouse(pane, QEvent::MouseButtonPress, Qt::RightButton, Qt::RightButton, pos);
        sendMouse(pane, QEvent::MouseButtonRelease, Qt::RightButton, Qt::NoButton, pos);
        QPointer<QMenu> menu = pane->findChildren<QMenu*>().value(0);
        QVERIFY2(menu, "the right click put up no menu");

        QAction* entry = nullptr;
        for (QAction* pAction : menu->actions()) {
            if (pAction->text() == qsl("Removed while open")) {
                entry = pAction;
                break;
            }
        }
        QVERIFY2(entry, "the mouse event got no entry in the console's right-click menu");

        QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(qsl("removeMouseEvent('testRemovedMouseUnique')\n")), "the removeMouseEvent() call failed");
        entry->trigger();

        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "removedMouseEventRan");
        const bool ran = lua_toboolean(L, -1);
        lua_pop(L, 1);
        QVERIFY2(!ran, "a removed mouse event still raised its event");
        QVERIFY2(!host->mConsoleActions.contains(qsl("testRemovedMouseUnique")), "picking a removed mouse event left an empty entry behind");

        menu->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // TConsoleModel::selectSection() refuses a length that would put a selection's
    // end before its start, but TBuffer::replaceInLine() takes the two points
    // as it is given them, and its own bounds checks only ask that each column
    // is on the line. A reversed pair walked erase() over a range of negative
    // length, which moves memory backwards out of the vector's allocation - so
    // the guard inside replaceInLine() is what stands behind the Lua one, and
    // no spec can reach it once selectSection() refuses first.
    //
    // Declared last of the slots: without the guard this corrupts the heap, and
    // the abort that follows lands wherever the next allocation happens to be,
    // taking the rest of the run with it.
    void test_replaceInLineRefusesARangeThatRunsBackwards()
    {
        mpServer->setWelcomeMessage(qsl("selection test\r\n"));
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(qsl("selection test")), "the welcome text never reached the buffer");

        TMainConsole* console = mudlet::self()->getActiveHost()->mainConsoleView();
        console->print(qsl("\nbackwards selection"));
        const int y = console->buffer.getLastLineNumber();
        QCOMPARE(console->buffer.line(y), qsl("backwards selection"));

        // both columns are on the line, so only their order can reject this
        QPoint begin(12, y);
        QPoint end(4, y);
        TChar format;
        QVERIFY2(!console->buffer.replaceInLine(begin, end, qsl("XXXX"), format), "a range whose start is past its end was accepted");
        QCOMPARE(console->buffer.line(y), qsl("backwards selection"));
    }

    // The same reversal, one line at a time rather than over the range as a
    // whole: a range that starts at the very end of its first line leaves that
    // line's start past the end the loop computes for it, and an empty line
    // inside a multi-line range has an end of -1 with a start of 0. Nothing in
    // the codebase builds a P_begin/P_end pair spanning two lines today, so
    // this drives the buffer directly.
    void test_replaceInLineSkipsALineWhoseStartIsPastItsOwnEnd()
    {
        mpServer->setWelcomeMessage(qsl("selection test\r\n"));
        startProfile(mpHostname, mpLocalhost, mpPort);
        QVERIFY2(waitForTextInBuffer(qsl("selection test")), "the welcome text never reached the buffer");

        TMainConsole* console = mudlet::self()->getActiveHost()->mainConsoleView();
        console->print(qsl("\nfirst\nsecond"));
        const int lastLine = console->buffer.getLastLineNumber();
        const int firstLine = lastLine - 1;
        QCOMPARE(console->buffer.line(firstLine), qsl("first"));
        QCOMPARE(console->buffer.line(lastLine), qsl("second"));

        // starting at the column after the last character of "first" - which
        // the bounds check above permits - leaves nothing of that line in range
        QPoint begin(static_cast<int>(console->buffer.line(firstLine).size()), firstLine);
        QPoint end(3, lastLine);
        TChar format;
        // an empty replacement, the way TBuffer::cut() calls this, so what the
        // lines lose is only what the range covered
        QVERIFY(console->buffer.replaceInLine(begin, end, QString(), format));

        QCOMPARE(console->buffer.line(firstLine), qsl("first"));
        QCOMPARE(console->buffer.line(lastLine), qsl("ond"));

        // the text and the TChar that carries each character's formatting are
        // held apart, and a reversed erase() grows the vector rather than
        // shortening it - which the text above cannot show, since it comes from
        // the QString side alone
        QCOMPARE(static_cast<int>(console->buffer.buffer.at(firstLine).size()), static_cast<int>(console->buffer.line(firstLine).size()));
        QCOMPARE(static_cast<int>(console->buffer.buffer.at(lastLine).size()), static_cast<int>(console->buffer.line(lastLine).size()));
    }

    void cleanup()
    {
        const QString profilePath = MudletApp::getMudletPath(enums::profileHomePath, mpHostname);

        // Tear down Mudlet (and with it the live cTelnet connection) before the
        // stub server it is talking to, so the socket is closed from the client
        // side rather than being yanked out from under an active connection when
        // the server is destroyed - the latter ordering can flake or crash.
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        deleteDirectory(profilePath);
    }

private:
    void startProfile(const QString& hostname, const QString& address, const QString& port)
    {
        auto host = TestProfile::create(hostname, address, port);
        if (!host) {
            QFAIL("No active host available for the test.");
        }

        if (!TestProfile::waitForConnection(host)) {
            QFAIL("Could not connect with the host.");
        }
    }

    bool waitForTextInBuffer(const QString& text, int timeoutMs = 5000)
    {
        QPointer<TMainConsole> console = mudlet::self()->getActiveHost()->mainConsoleView();
        return QTest::qWaitFor(
                [&]() {
                    for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
                        if (console->buffer.line(i) == text) {
                            return true;
                        }
                    }
                    return false;
                },
                timeoutMs);
    }

    void deleteProfileDirectory(const QString& profileName)
    {
        const QString path = MudletApp::getMudletPath(enums::profileHomePath, profileName);
        deleteDirectory(path);
    }

    void deleteDirectory(const QString& path)
    {
        QDir dir(path);
        if (!dir.exists()) {
            return;
        }
        dir.removeRecursively();
    }
};

#include "MainConsoleSelectionTest.moc"
MUDLET_GROUPED_TEST_MAIN(MainConsoleSelectionTest)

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
#include <QClipboard>
#include <QMenu>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TAccessibleTextEdit.h"
#include "TBuffer.h"
#include "TCommandLine.h"
#include "TDocumentPanes.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TParagraphLayout.h"
#include "TTextSelection.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

class DocumentSelectionTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentSelection");
    QString mpPort;
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentPanes* mpDocument = nullptr;

    // Returns the row the first line went on
    int feed(const QStringList& lines)
    {
        TBuffer& buffer = mpConsole->buffer;
        const int first = static_cast<int>(buffer.lineBuffer.size()) - 1;
        const int before = static_cast<int>(buffer.lineBuffer.size());
        QByteArray data = (qsl("\x1b]67;1\x1b\\") + lines.join(QChar::LineFeed) + qsl("\n\x1b]67;0\x1b\\")).toUtf8();
        mpHost->mTelnet.loopbackTest(data);
        QTest::qWaitFor(
                [&]() {
                    return buffer.lineBuffer.size() >= before + lines.size();
                },
                5000);
        settle();
        return first;
    }

    static QStringList numbered(const int count, const QString& stem = qsl("Line"))
    {
        QStringList lines;
        for (int index = 1; index <= count; ++index) {
            lines << qsl("%1 %2 of some words").arg(stem).arg(index);
        }
        return lines;
    }

    static void settle()
    {
        for (int pass = 0; pass < 3; ++pass) {
            QCoreApplication::processEvents();
        }
    }

    TDocumentView* upper() const { return mpDocument->upper(); }
    TDocumentView* lower() const { return mpDocument->lower(); }

    // Where a buffer cell is drawn in a view, the paragraph laid out first
    QPoint pointOf(TDocumentView* view, const int row, const int column) const
    {
        view->repaint();
        const int head = mpConsole->buffer.paragraphHead(row);
        const TParagraphLayout* layout = view->cachedLayout(head);
        if (!layout) {
            return QPoint(-1, -1);
        }
        const QRectF cell = layout->cellRect(row - head, column);
        return QPointF(cell.center().x(), cell.center().y() + view->mIndex.top(head) - view->mOffset).toPoint();
    }

    void drag(TDocumentView* view, const QPoint& from, const QPoint& to)
    {
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, from);
        QTest::mouseMove(view, to);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, to);
        settle();
    }

    static void send(TDocumentView* view, const QEvent::Type type, const Qt::MouseButton button, const Qt::MouseButtons buttons, const QPoint& pos)
    {
        QMouseEvent event(type, QPointF(pos), view->mapToGlobal(QPointF(pos)), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(view, &event);
    }

    // As a platform delivers one: the second press arrives as a double-click event
    static void doubleClick(TDocumentView* view, const QPoint& pos)
    {
        send(view, QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, pos);
        send(view, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pos);
        send(view, QEvent::MouseButtonDblClick, Qt::LeftButton, Qt::LeftButton, pos);
        send(view, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pos);
    }

    QString copied(TDocumentView* view)
    {
        QApplication::clipboard()->clear();
        view->copySelection();
        return QApplication::clipboard()->text();
    }

    // The stub server's connection notice comes in after a test's first lines unless waited for
    bool connected() const
    {
        return QTest::qWaitFor(
                [&]() {
                    return mpConsole->buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("Open connection made"));
                },
                5000);
    }

    struct PaintCounter : QObject
    {
        int count = 0;
        bool eventFilter(QObject*, QEvent* event) override
        {
            if (event->type() == QEvent::Paint) {
                ++count;
            }
            return false;
        }
    };

    int rowOf(const QString& text) const { return static_cast<int>(mpConsole->buffer.lineBuffer.lastIndexOf(text)); }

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
        mudlet::self()->resize(1200, 800);
        QCoreApplication::processEvents();
        mpDocument = mpConsole->mpDocument;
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
        TestProfile::removeProfileDirectory(mpHostname);
    }

    void test_aDragSelectsAndCopiesWhatItCovers()
    {
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        QVERIFY(row >= 0);
        drag(upper(), pointOf(upper(), row, 4), pointOf(upper(), row, 14));
        QVERIFY(upper()->hasSelectedText());
        QCOMPARE(copied(upper()), qsl("quick brown"));
    }

    // The emoji is a surrogate pair, so whichever end of the drag is later in the line has to take the whole of it
    void test_aDragEndingOnAnEmojiCopiesAllOfIt()
    {
        const QString line = qsl("ab\U0001F642cd");
        feed({line});
        const int row = rowOf(line);
        QVERIFY(row >= 0);
        drag(upper(), pointOf(upper(), row, 0), pointOf(upper(), row, 2));
        QCOMPARE(copied(upper()), qsl("ab\U0001F642"));
        // A press within 300ms of the last is a double-click wherever it lands
        QTest::qWait(350);
        drag(upper(), pointOf(upper(), row, 2), pointOf(upper(), row, 0));
        QCOMPARE(copied(upper()), qsl("ab\U0001F642"));
    }

    void test_aDragAcrossTheBuffersWrapCopiesOneLine()
    {
        mpConsole->setWrapAt(20);
        const QString paragraph = qsl("The quick brown fox jumps over the lazy dog and then sits down");
        feed({paragraph});
        TBuffer& buffer = mpConsole->buffer;
        int head = static_cast<int>(buffer.lineBuffer.size()) - 1;
        while (head > 0 && !buffer.lineBuffer.at(head).startsWith(qsl("The quick"))) {
            --head;
        }
        const int last = buffer.paragraphLast(head);
        QVERIFY2(last > head, "the buffer did not wrap the paragraph");
        drag(upper(), pointOf(upper(), head, 0), pointOf(upper(), last, static_cast<int>(buffer.lineBuffer.at(last).size()) - 1));
        QCOMPARE(copied(upper()), paragraph);
    }

    void test_aDoubleClickSelectsAWordAndATripleTheParagraph()
    {
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        const QPoint brown = pointOf(upper(), row, 11);
        doubleClick(upper(), brown);
        settle();
        QCOMPARE(copied(upper()), qsl("brown"));
        send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, brown);
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, brown);
        settle();
        QVERIFY(copied(upper()).startsWith(qsl("The quick brown fox")));
    }

    void test_aClickOnTheTimestampSelectsTheParagraph()
    {
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("enableTimeStamps()")));
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        const QPoint text = pointOf(upper(), row, 4);
        QTest::mousePress(upper(), Qt::LeftButton, Qt::NoModifier, QPoint(upper()->style().sideMargin + 2, text.y()));
        QTest::mouseRelease(upper(), Qt::LeftButton, Qt::NoModifier, QPoint(upper()->style().sideMargin + 2, text.y()));
        settle();
        QVERIFY(copied(upper()).startsWith(qsl("The quick brown fox")));
    }

    void test_aSelectionFollowsATrim()
    {
        TBuffer& buffer = mpConsole->buffer;
        buffer.setBufferSize(300, 50);
        feed(numbered(280));
        const int row = rowOf(qsl("Line 270 of some words"));
        drag(upper(), pointOf(upper(), row, 0), pointOf(upper(), row, 7));
        QCOMPARE(copied(upper()), qsl("Line 270"));
        const qint64 trimmed = buffer.linesTrimmedTotal();
        feed(numbered(60, qsl("Flood")));
        QVERIFY2(buffer.linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        QCOMPARE(copied(upper()), qsl("Line 270"));
    }

    void test_bothViewsDrawTheSelection()
    {
        feed(numbered(300));
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(lower()->isVisible());
        const int row = upper()->firstVisibleRow();
        // The press clears the lower view's selection, which repaints it whatever the drag does after
        send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, pointOf(upper(), row, 0));
        settle();
        PaintCounter lowerPaints;
        lower()->installEventFilter(&lowerPaints);
        send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, pointOf(upper(), row, 6));
        settle();
        lower()->removeEventFilter(&lowerPaints);
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pointOf(upper(), row, 6));
        QVERIFY(upper()->hasSelectedText());
        QVERIFY2(lowerPaints.count > 0, "the lower view was not asked to repaint as the upper one's selection changed");
    }

    void test_theCommandLinesCopyTakesTheDocumentsSelection()
    {
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        drag(upper(), pointOf(upper(), row, 4), pointOf(upper(), row, 8));
        QApplication::clipboard()->clear();
        TCommandLine* commandLine = mpConsole->mpCommandLine;
        commandLine->setFocus();
        QVERIFY(commandLine->copyConsoleSelection());
        QCOMPARE(QApplication::clipboard()->text(), qsl("quick"));
        commandLine->setPlainText(qsl("typed"));
        commandLine->selectAll();
        settle();
        QVERIFY(!upper()->hasSelectedText());
    }

    void test_findFromTheCommandLineTakesTheDocumentsSelection()
    {
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        drag(upper(), pointOf(upper(), row, 4), pointOf(upper(), row, 8));
        mpConsole->mpBufferSearchBox->clear();
        TCommandLine* commandLine = mpConsole->mpCommandLine;
        commandLine->setFocus();
        QTest::keyClick(commandLine, Qt::Key_F, Qt::ControlModifier);
        settle();
        QCOMPARE(mpConsole->mpBufferSearchBox->text(), qsl("quick"));
    }

    // An entry a package added with addMouseEvent() is on the menu, and its handler gets the selection as on the grid
    void test_theMenuOffersAPackagesMouseEvent()
    {
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(
                qsl("function documentMouseHandler(_, _, window, startCol, startLine, endCol, endLine)\n"
                    "  setClipboardText(string.format('%s %s %s %s %s', window, tostring(startCol), tostring(startLine), tostring(endCol), tostring(endLine)))\n"
                    "end\n"
                    "registerAnonymousEventHandler('documentMouseEvent', 'documentMouseHandler')\n"
                    "addMouseEvent('documentMouseUnique', 'documentMouseEvent', 'Show the selection', 'Its tooltip')\n")));
        drag(upper(), pointOf(upper(), row, 4), pointOf(upper(), row, 8));
        QTest::mouseClick(upper(), Qt::RightButton, Qt::NoModifier, pointOf(upper(), row, 4));
        settle();
        QMenu* menu = upper()->findChild<QMenu*>();
        QVERIFY(menu);
        const QList<QAction*> actions = menu->actions();
        const auto entry = std::find_if(actions.cbegin(), actions.cend(), [](QAction* pAction) {
            return pAction->text() == qsl("Show the selection");
        });
        QVERIFY2(entry != actions.cend(), "the package's entry is not on the menu");
        QCOMPARE((*entry)->toolTip(), qsl("Its tooltip"));
        QApplication::clipboard()->clear();
        (*entry)->trigger();
        menu->close();
        delete menu;
        QCOMPARE(QApplication::clipboard()->text(), qsl("main 4 %1 8 %1").arg(row));
    }

    void test_theMenuOffersCopyOnlyWithASelection()
    {
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        const QPoint word = pointOf(upper(), row, 4);
        QTest::mouseClick(upper(), Qt::RightButton, Qt::NoModifier, word);
        settle();
        QMenu* menu = upper()->findChild<QMenu*>();
        QVERIFY(menu);
        QAction* copy = menu->findChild<QAction*>(qsl("consoleCopy"));
        QVERIFY(copy);
        QVERIFY(!copy->isEnabled());
        menu->close();
        delete menu;
        drag(upper(), pointOf(upper(), row, 4), pointOf(upper(), row, 8));
        QTest::mouseClick(upper(), Qt::RightButton, Qt::NoModifier, word);
        settle();
        menu = upper()->findChild<QMenu*>();
        QVERIFY(menu);
        copy = menu->findChild<QAction*>(qsl("consoleCopy"));
        QVERIFY(copy && copy->isEnabled());
        QApplication::clipboard()->clear();
        copy->trigger();
        QCOMPARE(QApplication::clipboard()->text(), qsl("quick"));
        QAction* copyHtml = menu->findChild<QAction*>(qsl("consoleCopyHtml"));
        QVERIFY(copyHtml && copyHtml->isEnabled());
        QApplication::clipboard()->clear();
        copyHtml->trigger();
        const QString html = QApplication::clipboard()->text();
        QVERIFY2(html.startsWith(qsl("<!DOCTYPE HTML")) && html.contains(qsl("quick")) && !html.contains(qsl("brown")), qPrintable(html));
        menu->close();
    }

    // A triple click takes the paragraph, which a twitch of the mouse before release must not shrink to one row
    void test_aTripleClickHeldOnAWrappedParagraphKeepsItAll()
    {
        mpConsole->setWrapAt(20);
        const QString paragraph = qsl("The quick brown fox jumps over the lazy dog and then sits down");
        feed({paragraph});
        TBuffer& buffer = mpConsole->buffer;
        int head = static_cast<int>(buffer.lineBuffer.size()) - 1;
        while (head > 0 && !buffer.lineBuffer.at(head).startsWith(qsl("The quick"))) {
            --head;
        }
        QVERIFY2(buffer.paragraphLast(head) > head, "the buffer did not wrap the paragraph");
        const QPoint at = pointOf(upper(), head, 2);
        for (int press = 0; press < 2; ++press) {
            send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, at);
            send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, at);
        }
        send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, at);
        send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, at + QPoint(1, 0));
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, at + QPoint(1, 0));
        settle();
        QCOMPARE(copied(upper()), paragraph);
    }

    bool anyRowMarked(const int firstRow, const int lastRow) const
    {
        const TBuffer& buffer = mpConsole->buffer;
        for (int row = std::max(0, firstRow); row <= lastRow && row < static_cast<int>(buffer.buffer.size()); ++row) {
            for (const TChar& character : buffer.buffer.at(row)) {
                if (character.isSelected()) {
                    return true;
                }
            }
        }
        return false;
    }

    // A paragraph-wise drag that shrinks back must take its marks off the paragraphs it leaves
    void test_aParagraphDragThatShrinksUnmarksWhatItLeft()
    {
        mpConsole->setWrapAt(20);
        const QString paragraph = qsl("The quick brown fox jumps over the lazy dog and then sits down");
        feed({qsl("First ") + paragraph, qsl("Second ") + paragraph, qsl("Third ") + paragraph});
        TBuffer& buffer = mpConsole->buffer;
        int third = static_cast<int>(buffer.lineBuffer.size()) - 1;
        while (third > 0 && !buffer.lineBuffer.at(third).startsWith(qsl("Third"))) {
            --third;
        }
        int first = third;
        while (first > 0 && !buffer.lineBuffer.at(first).startsWith(qsl("First"))) {
            --first;
        }
        QVERIFY(first >= 0 && third > first);
        const int thirdMiddle = std::min(third + 1, buffer.paragraphLast(third));
        const QPoint start = pointOf(upper(), first, 1);
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(start), upper()->mapToGlobal(QPointF(start)), Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
        QApplication::sendEvent(upper(), &press);
        send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, pointOf(upper(), thirdMiddle, 1));
        QVERIFY2(anyRowMarked(third, buffer.paragraphLast(third)), "the drag never reached the third paragraph, so nothing here was tested");
        send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, start);
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, start);
        settle();
        QVERIFY2(!anyRowMarked(buffer.paragraphLast(first) + 1, buffer.paragraphLast(third)), "rows the drag shrank away from are still marked selected");
        QVERIFY(copied(upper()).startsWith(qsl("First The quick")));
    }

    // A selection belongs to the view it was made in, and goes when the console switches view
    void test_switchingViewsDropsTheSelection()
    {
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        drag(upper(), pointOf(upper(), row, 4), pointOf(upper(), row, 8));
        QVERIFY(upper()->hasSelectedText());
        mpConsole->setDocumentShown(false);
        settle();
        QVERIFY(!anyRowMarked(0, static_cast<int>(mpConsole->buffer.buffer.size()) - 1));
        QVERIFY(!mpConsole->mpCommandLine->copyConsoleSelection());
        mpConsole->setDocumentShown(true);
    }

    // Rows a script deletes off the end take the selection's end with them, and no trim says where it went
    void test_aSelectionWhoseEndRowsWereDeletedIsDropped()
    {
        QVERIFY(connected());
        feed({qsl("Alpha line"), qsl("Beta line"), qsl("Gamma line")});
        const int alpha = rowOf(qsl("Alpha line"));
        const int beta = rowOf(qsl("Beta line"));
        const int gamma = rowOf(qsl("Gamma line"));
        drag(upper(), pointOf(upper(), alpha, 2), pointOf(upper(), gamma, 3));
        QVERIFY(upper()->hasSelectedText());
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("moveCursor(0, %1) deleteLine() moveCursor(0, %1) deleteLine()").arg(beta)));
        settle();
        QCOMPARE(rowOf(qsl("Gamma line")), -1);
        QApplication::clipboard()->clear();
        QVERIFY(!upper()->copySelection());
        QVERIFY(QApplication::clipboard()->text().isEmpty());
        QVERIFY(!anyRowMarked(0, static_cast<int>(mpConsole->buffer.buffer.size()) - 1));
    }

    // As on the grid, a Ctrl click below the text selects nothing
    void test_aCtrlClickBelowTheTextSelectsNothing()
    {
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        const QPoint below(pointOf(upper(), row, 2).x(), upper()->height() - 2);
        QVERIFY(upper()->paragraphAt(below).head < 0);
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(below), upper()->mapToGlobal(QPointF(below)), Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
        QApplication::sendEvent(upper(), &press);
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, below);
        settle();
        QVERIFY(!upper()->hasSelectedText());
        QVERIFY(!anyRowMarked(0, static_cast<int>(mpConsole->buffer.buffer.size()) - 1));
    }

    // A drag that runs off the bottom of the text takes it to the end
    void test_aDragBelowTheTextCopiesToTheEnd()
    {
        QVERIFY(connected());
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        drag(upper(), pointOf(upper(), row, 4), QPoint(pointOf(upper(), row, 2).x(), upper()->height() - 2));
        QCOMPARE(copied(upper()), qsl("quick brown fox"));
    }

    // Once the button is up, the pointer passing over text leaves the selection as it was
    void test_aReleaseEndsTheDrag()
    {
        feed({qsl("The quick brown fox")});
        const int row = rowOf(qsl("The quick brown fox"));
        drag(upper(), pointOf(upper(), row, 4), pointOf(upper(), row, 8));
        send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::NoButton, pointOf(upper(), row, 15));
        settle();
        QCOMPARE(copied(upper()), qsl("quick"));
    }

    // The command line's copy takes the selection from whichever view it was made in
    void test_theCommandLineCopiesALowerPaneSelection()
    {
        feed(numbered(200));
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(lower()->isVisible());
        const int row = rowOf(qsl("Line 200 of some words"));
        drag(lower(), pointOf(lower(), row, 0), pointOf(lower(), row, 7));
        QVERIFY(lower()->hasSelectedText());
        QApplication::clipboard()->clear();
        QVERIFY(mpConsole->mpCommandLine->copyConsoleSelection());
        QCOMPARE(QApplication::clipboard()->text(), qsl("Line 200"));
        mpConsole->scrollDown(100000);
        settle();
    }

    // A selection made through the screen reader's text interface is the newest, so it is the one copied
    void test_aScreenReaderSelectionIsTheOneCopied()
    {
        feed(numbered(200));
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(lower()->isVisible());
        const TBuffer& buffer = mpConsole->buffer;
        const int lowerRow = rowOf(qsl("Line 200 of some words"));
        drag(lower(), pointOf(lower(), lowerRow, 0), pointOf(lower(), lowerRow, 7));
        QVERIFY(lower()->hasSelectedText());
        const int upperRow = rowOf(qsl("Line 100 of some words"));
        int offset = 0;
        for (int row = 0; row < upperRow; ++row) {
            offset += static_cast<int>(buffer.lineBuffer.at(row).size()) + 1;
        }
        TAccessibleTextEdit accessible(upper());
        accessible.addSelection(offset, offset + 4);
        QVERIFY(upper()->hasSelectedText());
        QVERIFY2(!lower()->hasSelectedText(), "the lower pane kept its selection");
        QApplication::clipboard()->clear();
        QVERIFY(mpConsole->mpCommandLine->copyConsoleSelection());
        QCOMPARE(QApplication::clipboard()->text(), qsl("Line"));
        mpConsole->scrollDown(100000);
        settle();
    }

    // The lower pane hides with its selection, and trims go on: clearing it must clear the rows it is on now
    void test_aSelectionLeftInTheHiddenPaneIsCleared()
    {
        TBuffer& buffer = mpConsole->buffer;
        feed(numbered(300));
        buffer.setBufferSize(320, 30);
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(lower()->isVisible());
        const int row = rowOf(qsl("Line 300 of some words"));
        drag(lower(), pointOf(lower(), row, 0), pointOf(lower(), row, 3));
        QVERIFY(lower()->hasSelectedText());
        mpConsole->scrollDown(100000);
        settle();
        QVERIFY(lower()->isHidden());
        // A restyle leaves the hidden pane a rebuild to do when it shows, so it stops following the trims below
        mpConsole->refreshView();
        QVERIFY(lower()->mRebuildPending);
        const qint64 trimmed = buffer.linesTrimmedTotal();
        feed(numbered(60, qsl("Flood")));
        QVERIFY2(buffer.linesTrimmedTotal() > trimmed, "the buffer never trimmed, so nothing here was tested");
        mpConsole->clearSelection();
        settle();
        for (int r = 0; r < static_cast<int>(buffer.buffer.size()); ++r) {
            for (const TChar& character : buffer.buffer.at(r)) {
                QVERIFY2(!character.isSelected(), qPrintable(qsl("row %1 (%2) is still marked selected").arg(r).arg(buffer.lineBuffer.at(r))));
            }
        }
        QVERIFY(!mpDocument->copySelection());
    }

    void test_scriptsHearThePressAndRelease()
    {
        feed({qsl("The quick brown fox")});
        TLuaInterpreter* lua = mpHost->getLuaInterpreter();
        QVERIFY(lua->compileAndExecuteScript(qsl("documentPresses = 0 documentReleases = 0 "
                                                 "registerAnonymousEventHandler('sysWindowMousePressEvent', function() documentPresses = documentPresses + 1 end) "
                                                 "registerAnonymousEventHandler('sysWindowMouseReleaseEvent', function() documentReleases = documentReleases + 1 end)")));
        const int row = rowOf(qsl("The quick brown fox"));
        const QPoint word = pointOf(upper(), row, 4);
        send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, word);
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, word);
        settle();
        QVERIFY2(lua->compileAndExecuteScript(qsl("assert(documentPresses == 1 and documentReleases == 1, documentPresses .. ' ' .. documentReleases)")), "a left click was not heard once each way");
        send(upper(), QEvent::MouseButtonPress, Qt::RightButton, Qt::RightButton, word);
        settle();
        QVERIFY2(lua->compileAndExecuteScript(qsl("assert(documentPresses == 2, documentPresses)")), "a right press was not heard");
        if (QMenu* menu = upper()->findChild<QMenu*>()) {
            menu->close();
        }
    }

    // With everything on screen there is nothing to scroll back to, so a split would only show it twice
    void test_aDragAtTheTopOfAShortDocumentDoesNotSplit()
    {
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()")));
        feed(numbered(3));
        const int row = rowOf(qsl("Line 1 of some words"));
        const QPoint from = pointOf(upper(), row, 0);
        send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, from);
        for (int move = 0; move < 5; ++move) {
            send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, QPoint(from.x() + move, 2));
        }
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, QPoint(from.x(), 2));
        settle();
        QVERIFY(lower()->isHidden());
    }

    // Both views mark the same buffer, so a selection started in one drops the other's
    void test_aPressInOneViewClearsTheOther()
    {
        feed(numbered(300));
        const int row = rowOf(qsl("Line 299 of some words"));
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(lower()->isVisible());
        drag(lower(), pointOf(lower(), row, 0), pointOf(lower(), row, 3));
        QVERIFY(lower()->hasSelectedText());
        const int earlier = upper()->firstVisibleRow() + 1;
        drag(upper(), pointOf(upper(), earlier, 0), pointOf(upper(), earlier, 3));
        QVERIFY(upper()->hasSelectedText());
        QVERIFY(!lower()->hasSelectedText());
        QCOMPARE(copied(upper()), mpConsole->buffer.lineBuffer.at(earlier).left(4));
        QVERIFY(mpDocument->copySelection());
        QCOMPARE(QApplication::clipboard()->text(), mpConsole->buffer.lineBuffer.at(earlier).left(4));
    }

    // A drag held at the top of the view scrolls back, through the pair's rules for the split
    void test_aDragAtTheTopEdgeScrollsBack()
    {
        feed(numbered(300));
        const int row = rowOf(qsl("Line 295 of some words"));
        const QPoint from = pointOf(upper(), row, 0);
        QTest::mousePress(upper(), Qt::LeftButton, Qt::NoModifier, from);
        for (int move = 0; move < 5; ++move) {
            QTest::mouseMove(upper(), QPoint(from.x(), 2 + move % 2));
        }
        QTest::mouseRelease(upper(), Qt::LeftButton, Qt::NoModifier, QPoint(from.x(), 2));
        settle();
        QVERIFY(lower()->isVisible());
        QVERIFY(!upper()->atTail());
        QVERIFY(upper()->hasSelectedText());
    }

    // One move at the edge scrolls a line; only a repeat while the button is held goes further
    void test_aDragHeldAtTheTopEdgeKeepsScrolling()
    {
        feed(numbered(300));
        const int row = rowOf(qsl("Line 295 of some words"));
        const QPoint from = pointOf(upper(), row, 0);
        // The repeat checks QGuiApplication::mouseButtons(), which QTest's mouse functions keep up to date
        QTest::mousePress(upper(), Qt::LeftButton, Qt::NoModifier, from);
        QTest::mouseMove(upper(), QPoint(from.x(), 2));
        settle();
        const int firstAfterTheMove = upper()->firstVisibleRow();
        QTRY_VERIFY2_WITH_TIMEOUT(upper()->firstVisibleRow() < firstAfterTheMove - 5, "holding the pointer at the top edge did not keep scrolling", 2000);
        QTest::mouseRelease(upper(), Qt::LeftButton, Qt::NoModifier, QPoint(from.x(), 2));
        QTest::qWait(150);
        const int firstAfterRelease = upper()->firstVisibleRow();
        QTest::qWait(300);
        QCOMPARE(upper()->firstVisibleRow(), firstAfterRelease);
        QVERIFY(upper()->hasSelectedText());
    }
};

#include "DocumentSelectionTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentSelectionTest)

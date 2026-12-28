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
#include <QMenuBar>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TDocumentPanes.h"
#include "TDocumentView.h"
#include "TMainConsole.h"
#include "TParagraphLayout.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

class DocumentLinksTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentLinks");
    QString mpPort;
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentPanes* mpDocument = nullptr;

    // Sends lines as the game would, inside OSC 67 unless asMarkdown is false; returns the row the first went on
    int feed(const QStringList& lines, const bool asMarkdown = true)
    {
        TBuffer& buffer = mpConsole->buffer;
        const int first = static_cast<int>(buffer.lineBuffer.size()) - 1;
        const int before = static_cast<int>(buffer.lineBuffer.size());
        const QString on = asMarkdown ? qsl("\x1b]67;1\x1b\\") : QString();
        const QString off = asMarkdown ? qsl("\x1b]67;0\x1b\\") : QString();
        QByteArray data = (on + lines.join(QChar::LineFeed) + QChar::LineFeed + off).toUtf8();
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

    static QString osc8(const QString& uri, const QString& text) { return qsl("\x1b]8;;%1\x1b\\%2\x1b]8;;\x1b\\").arg(uri, text); }

    // The row and column of the first cell of the last link in the buffer
    std::pair<int, int> lastLink() const
    {
        const TBuffer& buffer = mpConsole->buffer;
        for (int row = static_cast<int>(buffer.lineBuffer.size()) - 1; row >= 0; --row) {
            for (int column = 0; column < buffer.lineBuffer.at(row).size(); ++column) {
                if (buffer.getLinkIndexAt(row, column)) {
                    return {row, column};
                }
            }
        }
        return {-1, -1};
    }

    int linkAt(const std::pair<int, int>& cell) const { return mpConsole->buffer.getLinkIndexAt(cell.first, cell.second); }

    // The middle of the box of the task on this row, (-1, -1) when it has none
    QPoint boxOf(TDocumentView* view, const int row) const
    {
        view->repaint();
        const int head = mpConsole->buffer.paragraphHead(row);
        const TParagraphLayout* layout = view->cachedLayout(head);
        if (!layout || layout->taskBoxRect().isEmpty()) {
            return QPoint(-1, -1);
        }
        const QPointF middle = layout->taskBoxRect().center();
        return QPointF(middle.x(), middle.y() + view->mIndex.top(head) - view->mOffset).toPoint();
    }

    void click(TDocumentView* view, const QPoint& pos, const Qt::MouseButton button = Qt::LeftButton)
    {
        send(view, QEvent::MouseButtonPress, button, button, pos);
        send(view, QEvent::MouseButtonRelease, button, Qt::NoButton, pos);
        settle();
    }

    void move(TDocumentView* view, const QPoint& pos)
    {
        send(view, QEvent::MouseMove, Qt::NoButton, Qt::NoButton, pos);
        settle();
    }

    QMenu* openMenu() const
    {
        const QList<QMenu*> menus = upper()->findChildren<QMenu*>();
        return menus.isEmpty() ? nullptr : menus.last();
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

    void test_aClickOnALinkRunsIt()
    {
        feed({qsl("Go and [look](send:look) around")});
        const auto cell = lastLink();
        QVERIFY(cell.first >= 0);
        const int link = linkAt(cell);
        QVERIFY(!mpConsole->buffer.isLinkVisited(link));
        click(upper(), pointOf(upper(), cell.first, cell.second + 1));
        QVERIFY(mpConsole->buffer.isLinkVisited(link));
        // A press on a link is the link's, so dragging on from it selects nothing
        const QPoint onLink = pointOf(upper(), cell.first, cell.second + 1);
        const QPoint past = pointOf(upper(), cell.first, cell.second + 8);
        send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, onLink);
        send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, past);
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, past);
        settle();
        QVERIFY(!upper()->hasSelectedText());
    }

    void test_aClickOnATasksBoxRunsItsLink()
    {
        feed({qsl("- [ ] [Feed the cat](send:feed)")});
        const auto cell = lastLink();
        QVERIFY(cell.first >= 0);
        const int link = linkAt(cell);
        const QPoint box = boxOf(upper(), cell.first);
        QVERIFY2(box.x() >= 0, "the task has no box to click");
        QVERIFY(!mpConsole->buffer.isLinkVisited(link));
        click(upper(), box);
        QVERIFY2(mpConsole->buffer.isLinkVisited(link), "a click on the box did not run the task's link");
        // Only the game ticks a box
        QCOMPARE(mpConsole->buffer.markdownBlock(cell.first)->task, TMarkdownBlock::Task::Open);
        // As a press on the link's own text is the link's, a drag on from the box selects nothing
        send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, box);
        send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, pointOf(upper(), cell.first, cell.second + 6));
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, pointOf(upper(), cell.first, cell.second + 6));
        settle();
        QVERIFY(!upper()->hasSelectedText());
    }

    void test_aTasksBoxRunsTheFirstOfItsLinks()
    {
        feed({qsl("- [x] Say [one](send:one) or [two](send:two)")});
        const TBuffer& buffer = mpConsole->buffer;
        const int row = lastLink().first;
        const int first = buffer.getLinkIndexAt(row, static_cast<int>(buffer.lineBuffer.at(row).indexOf(qsl("one"))));
        const int second = buffer.getLinkIndexAt(row, static_cast<int>(buffer.lineBuffer.at(row).indexOf(qsl("two"))));
        QVERIFY(first > 0 && second > 0 && first != second);
        click(upper(), boxOf(upper(), row));
        QVERIFY(buffer.isLinkVisited(first));
        QVERIFY(!buffer.isLinkVisited(second));
    }

    void test_aTasksBoxWithNoLinkDoesNothing()
    {
        feed({qsl("- [ ] sweep the hearth")});
        const TBuffer& buffer = mpConsole->buffer;
        int row = static_cast<int>(buffer.lineBuffer.size()) - 1;
        while (row > 0 && !buffer.lineBuffer.at(row).contains(qsl("sweep the hearth"))) {
            --row;
        }
        const QPoint box = boxOf(upper(), row);
        QVERIFY2(box.x() >= 0, "the task has no box to click");
        QCOMPARE(upper()->linkUnder(upper()->cellUnder(QPointF(box))), 0);
        move(upper(), box);
        QCOMPARE(upper()->cursor().shape(), Qt::IBeamCursor);
        // With no link to be the press's, a drag from the box selects as it does from any text
        const QPoint past = pointOf(upper(), row, static_cast<int>(buffer.lineBuffer.at(row).indexOf(qsl("hearth"))));
        send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, box);
        send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, past);
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, past);
        settle();
        QVERIFY(upper()->hasSelectedText());
    }

    void test_hoverOverATasksBoxIsItsLinks()
    {
        feed({qsl("- [ ] [Feed the cat](send:feed)")});
        const auto cell = lastLink();
        const int link = linkAt(cell);
        move(upper(), boxOf(upper(), cell.first));
        QCOMPARE(mpConsole->buffer.getHoveredLink(), link);
        QCOMPARE(upper()->cursor().shape(), Qt::PointingHandCursor);
    }

    // A note has nothing for a click to do, so a press on it selects as it would on any text
    void test_aClickOnANoteSelectsText()
    {
        feed({qsl("A ") + osc8(qsl("local:?config={\"tooltip\":\"It needs a silver key\"}"), qsl("locked door")) + qsl(" here")}, false);
        const auto cell = lastLink();
        QVERIFY(cell.first >= 0);
        const QPoint from = pointOf(upper(), cell.first, cell.second);
        const QPoint to = pointOf(upper(), cell.first, cell.second + 5);
        send(upper(), QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, from);
        send(upper(), QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, to);
        send(upper(), QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, to);
        settle();
        QVERIFY(upper()->hasSelectedText());
        QCOMPARE(copied(upper()), qsl("locked"));
    }

    void test_hoverSetsTheCursorAndTheBuffersHover()
    {
        feed({qsl("Go and [look](send:look) around")});
        const auto cell = lastLink();
        const int link = linkAt(cell);
        move(upper(), pointOf(upper(), cell.first, cell.second + 1));
        QCOMPARE(mpConsole->buffer.getHoveredLink(), link);
        QCOMPARE(upper()->cursor().shape(), Qt::PointingHandCursor);
        move(upper(), pointOf(upper(), cell.first, 0));
        QCOMPARE(mpConsole->buffer.getHoveredLink(), 0);
        QCOMPARE(upper()->cursor().shape(), Qt::IBeamCursor);
        move(upper(), pointOf(upper(), cell.first, cell.second + 1));
        QCOMPARE(mpConsole->buffer.getHoveredLink(), link);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(upper(), &leave);
        settle();
        QCOMPARE(mpConsole->buffer.getHoveredLink(), 0);
    }

    void test_aRightClickOpensTheLinksMenu()
    {
        feed({qsl("Try ") + osc8(qsl("send:look?config={\"menu\":[{\"Attack\":\"send:attack\"},{\"Flee\":\"send:flee\"}]}"), qsl("the orc")) + qsl(" now")}, false);
        const auto cell = lastLink();
        click(upper(), pointOf(upper(), cell.first, cell.second + 1), Qt::RightButton);
        QMenu* menu = openMenu();
        QVERIFY(menu);
        QStringList labels;
        for (QAction* action : menu->actions()) {
            labels << action->text();
        }
        QVERIFY2(labels.contains(qsl("Attack")) && labels.contains(qsl("Flee")), qPrintable(labels.join(qsl(", "))));
        menu->close();
        delete menu;

        click(upper(), pointOf(upper(), cell.first, 0), Qt::RightButton);
        menu = openMenu();
        QVERIFY(menu);
        QVERIFY(menu->findChild<QAction*>(qsl("consoleCopy")));
        menu->close();
    }

    void test_withTheControlsHiddenTheMenuRestoresThem()
    {
        const int row = feed({qsl("Nothing to click here")});
        mudlet::self()->setMenuBarVisibility(enums::visibleNever);
        mudlet::self()->setToolBarVisibility(enums::visibleNever);
        settle();
        QVERIFY(!mudlet::self()->isControlsVisible());
        for (QMenu* stale : upper()->findChildren<QMenu*>()) {
            delete stale;
        }
        click(upper(), pointOf(upper(), row, 0), Qt::RightButton);
        QPointer<QMenu> menu = openMenu();
        QVERIFY(menu);
        QVERIFY(menu->findChild<QAction*>(qsl("consoleRestoreMainToolBar")));
        QAction* restoreMenu = menu->findChild<QAction*>(qsl("consoleRestoreMainMenu"));
        QVERIFY(restoreMenu);
        restoreMenu->trigger();
        menu->close();
        settle();
        QVERIFY(mudlet::self()->menuBar()->isVisible());
        mudlet::self()->setToolBarVisibility(enums::visibleAlways);
        delete menu.data();

        click(upper(), pointOf(upper(), row, 0), Qt::RightButton);
        menu = openMenu();
        QVERIFY(menu);
        QVERIFY(!menu->findChild<QAction*>(qsl("consoleRestoreMainMenu")));
        menu->close();
    }

    // As on the grid, Ctrl selects the whole paragraph rather than following the link
    void test_aCtrlClickOnALinkSelects()
    {
        feed({qsl("Go and [look](send:look) around")});
        const auto cell = lastLink();
        const int link = linkAt(cell);
        QVERIFY(link > 0);
        const QPoint onLink = pointOf(upper(), cell.first, cell.second + 1);
        QCOMPARE(upper()->linkUnder(upper()->cellUnder(QPointF(onLink))), link);
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(onLink), upper()->mapToGlobal(QPointF(onLink)), Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
        QApplication::sendEvent(upper(), &press);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(onLink), upper()->mapToGlobal(QPointF(onLink)), Qt::LeftButton, Qt::NoButton, Qt::ControlModifier);
        QApplication::sendEvent(upper(), &release);
        settle();
        QVERIFY(!mpConsole->buffer.isLinkVisited(link));
        QVERIFY(upper()->hasSelectedText());
    }

    void test_aDisabledLinkDoesNothing()
    {
        feed({qsl("A ") + osc8(qsl("send:vote?config={\"disabled\":true}"), qsl("vote")) + qsl(" button")}, false);
        const auto cell = lastLink();
        const int link = linkAt(cell);
        click(upper(), pointOf(upper(), cell.first, cell.second + 1));
        QVERIFY(!mpConsole->buffer.isLinkVisited(link));
        click(upper(), pointOf(upper(), cell.first, cell.second + 1), Qt::RightButton);
        QVERIFY(!openMenu());
    }

    void test_aLinkOnAWrappedLineIsHitOnItsSecondLine()
    {
        upper()->parentWidget()->window()->resize(500, 600);
        settle();
        feed({qsl("This paragraph runs on long enough that the view has to wrap it before it reaches the [last link](send:look) at its end")});
        const auto cell = lastLink();
        const int link = linkAt(cell);
        const QPoint start = pointOf(upper(), mpConsole->buffer.paragraphHead(cell.first), 0);
        const QPoint onLink = pointOf(upper(), cell.first, cell.second + 1);
        QVERIFY2(onLink.y() > start.y(), "the link did not land on a later visual line, so nothing here was tested");
        click(upper(), onLink);
        QVERIFY(mpConsole->buffer.isLinkVisited(link));
    }
};

#include "DocumentLinksTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentLinksTest)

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
#include <QApplication>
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
#include "TCaretNavigation.h"
#include "TDocumentPanes.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TParagraphLayout.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

class DocumentAnnouncementsTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentAnnouncements");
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

    void paintSettled() const
    {
        for (TDocumentView* pView : {upper(), lower()}) {
            settle();
            pView->repaint();
            settle();
            pView->repaint();
        }
    }

    bool connected() const
    {
        return QTest::qWaitFor(
                [&]() {
                    return mpConsole->buffer.lineBuffer.join(QChar::LineFeed).contains(qsl("Open connection made"));
                },
                5000);
    }

    int rowOf(const QString& text) const
    {
        const QStringList& lines = mpConsole->buffer.lineBuffer;
        for (int row = static_cast<int>(lines.size()) - 1; row >= 0; --row) {
            if (lines.at(row).contains(text)) {
                return row;
            }
        }
        return -1;
    }

    // Where a buffer cell is drawn in the view, its paragraph laid out first
    QRect cellInView(TDocumentView* view, const int row, const int column) const
    {
        view->repaint();
        const int head = mpConsole->buffer.paragraphHead(row);
        const TParagraphLayout* layout = view->cachedLayout(head);
        if (!layout) {
            return QRect();
        }
        return layout->cellRect(row - head, column).translated(0, view->mIndex.top(head) - view->mOffset).toAlignedRect();
    }

    bool lua(const QString& script) { return mpHost->getLuaInterpreter()->compileAndExecuteScript(script); }

    // Handing the focus to the command line runs on single-shot timers up to 50 ms long
    static void drainDeferredFocusChange() { QTest::qWait(80); }

    static void press(TDocumentView* view, const Qt::Key key, const Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QTest::keyClick(view, key, modifiers);
        settle();
    }

    inline static QStringList smAnnouncements;
    inline static QList<QObject*> smRemovedFrom;

    static void record(QAccessibleEvent* event)
    {
        if (event->type() == QAccessible::Announcement) {
            smAnnouncements.append(static_cast<QAccessibleAnnouncementEvent*>(event)->message());
        } else if (event->type() == QAccessible::TextRemoved) {
            smRemovedFrom.append(event->object());
        }
    }

    // Qt only hands events to the handler while accessibility is active, and with no screen reader here only
    // setActive() makes it so, from Qt 6.10
    static bool startRecording()
    {
        smAnnouncements.clear();
        smRemovedFrom.clear();
        QAccessible::installUpdateHandler(record);
        QAccessible::setActive(true);
        return QAccessible::isActive();
    }

    static void stopRecording()
    {
        QAccessible::setActive(false);
        QAccessible::installUpdateHandler(nullptr);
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
        // main() installs it in the app
        QAccessible::installFactory(TAccessibleTextEdit::textEditFactory);
    }

    void cleanupTestCase()
    {
        QAccessible::removeFactory(TAccessibleTextEdit::textEditFactory);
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
        mpHost->mAnnounceIncomingText = true;
        settle();
    }

    void cleanup()
    {
        stopRecording();
        if (mpHost && mpHost->caretEnabled()) {
            mpHost->setCaretEnabled(false);
        }
        drainDeferredFocusChange();
        mpDocument = nullptr;
        mpHost = nullptr;
        mpConsole = nullptr;
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mpHostname);
    }

    void test_newLinesAreAnnouncedOnce()
    {
        feed(numbered(200));
        QVERIFY(mpDocument->scrollUp(40));
        paintSettled();
        QVERIFY(!lower()->isHidden());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        feed({qsl("first new"), qsl("second new"), qsl("third new")});
        QCOMPARE(smAnnouncements, QStringList({qsl("first new\nsecond new\nthird new")}));
    }

    void test_nothingIsAnnouncedUnlessTheProfileAsksForIt()
    {
        mpHost->mAnnounceIncomingText = false;
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        feed({qsl("quiet line")});
        QVERIFY(smAnnouncements.isEmpty());
        mpHost->mAnnounceIncomingText = true;
        feed({qsl("loud line")});
        QCOMPARE(smAnnouncements, QStringList({qsl("loud line")}));
    }

    void test_aTableRowIsAnnouncedWithItsHeaders()
    {
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        feed({qsl("| Item | Qty |"), qsl("|------|----:|"), qsl("| sword | 1 |"), qsl("| shield | 12 |")});
        QTest::qWaitFor(
                []() {
                    return !smAnnouncements.isEmpty();
                },
                3000);
        const QString spoken = smAnnouncements.join(QChar::LineFeed);
        QVERIFY2(spoken.contains(qsl("Item: sword, Qty: 1")), qPrintable(spoken));
        QVERIFY2(spoken.contains(qsl("Item: shield, Qty: 12")), qPrintable(spoken));
        QVERIFY2(!spoken.contains(qsl("Item │")) && !spoken.contains(qsl("─")), qPrintable(spoken));
    }

    void test_linesTrimmedOffTheTopAreNotAnnouncedAgain()
    {
        mpConsole->buffer.setBufferSize(200, 100);
        feed(numbered(150));
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        feed(numbered(120, qsl("Fresh")));
        const QString spoken = smAnnouncements.join(QChar::LineFeed);
        QVERIFY2(!spoken.contains(qsl("Line ")), "lines announced before the trim were read out again");
        QVERIFY(spoken.contains(qsl("Fresh 1 of some words")));
        QVERIFY(spoken.contains(qsl("Fresh 120 of some words")));
    }

    void test_aLineTakenAwayRaisesARemoval()
    {
        feed(numbered(5));
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        const int last = rowOf(qsl("Line 5 of some words"));
        QVERIFY(lua(qsl("moveCursor(0, %1) deleteLine()").arg(last)));
        // As on the grid, the removal is raised when the console next shows its new lines
        mpConsole->showNewLines();
        settle();
        QVERIFY(smRemovedFrom.contains(upper()));
    }

    void test_textAfterAClearIsAnnounced()
    {
        feed(numbered(5));
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        QVERIFY(lua(qsl("clearWindow()")));
        feed({qsl("after the clear")});
        QCOMPARE(smAnnouncements, QStringList({qsl("after the clear")}));
    }

    void test_aRemovalWhileSplitLeavesTheUpperCaretAlone()
    {
        feed(numbered(200));
        paintSettled();
        mpHost->setCaretEnabled(true);
        const int row = rowOf(qsl("Line 50 of some words"));
        upper()->mpCaret->setPosition(row, 2);
        paintSettled();
        QVERIFY(!lower()->isHidden());
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        QVERIFY(lua(qsl("moveCursor(0, %1) deleteLine()").arg(rowOf(qsl("Line 200 of some words")))));
        mpConsole->showNewLines();
        paintSettled();
        QVERIFY(smRemovedFrom.contains(lower()));
        QCOMPARE(upper()->mpCaret->mCaretLine, row);
        QVERIFY(!lower()->isHidden());
    }

    void test_showingTheViewAnnouncesNothingOld()
    {
        mpDocument->setShown(false);
        feed(numbered(5, qsl("Grid")));
        if (!startRecording()) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        mpDocument->setShown(true);
        feed({qsl("after the switch")});
        const QString spoken = smAnnouncements.join(QChar::LineFeed);
        QVERIFY2(!spoken.contains(qsl("Grid ")), qPrintable(spoken));
        QVERIFY(spoken.contains(qsl("after the switch")));
    }

    void test_thePanesAreNamedPastAndLiveContentWhileSplit()
    {
        feed(numbered(200));
        paintSettled();
        QCOMPARE(upper()->accessibleName(), qsl("Profile main window."));
        QCOMPARE(lower()->accessibleName(), QString());
        QVERIFY(mpDocument->scrollUp(40));
        paintSettled();
        QCOMPARE(upper()->accessibleName(), qsl("Profile main window past content."));
        QCOMPARE(lower()->accessibleName(), qsl("Profile main window live content."));
        mpDocument->clearSplit();
        paintSettled();
        QCOMPARE(upper()->accessibleName(), qsl("Profile main window."));
        QCOMPARE(lower()->accessibleName(), QString());
    }
};

#include "DocumentAnnouncementsTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentAnnouncementsTest)

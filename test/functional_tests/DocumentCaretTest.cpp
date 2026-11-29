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
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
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

class DocumentCaretTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentCaret");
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

    // The view as painted now, with caret mode as asked
    QImage grabWith(TDocumentView* view, const bool caretMode) const
    {
        const bool was = mpHost->mCaretEnabled;
        mpHost->mCaretEnabled = caretMode;
        paintSettled();
        const QImage image = view->grab().toImage();
        mpHost->mCaretEnabled = was;
        return image;
    }

    // The pixels that differ between two grabs, inside and outside an area of the view
    static std::pair<int, int> differences(const QImage& before, const QImage& after, const QRect& area)
    {
        const qreal ratio = before.devicePixelRatio();
        const QRect scaled(area.topLeft() * ratio, area.size() * ratio);
        int inside = 0;
        int outside = 0;
        for (int y = 0; y < std::min(before.height(), after.height()); ++y) {
            for (int x = 0; x < std::min(before.width(), after.width()); ++x) {
                if (before.pixel(x, y) != after.pixel(x, y)) {
                    (scaled.contains(x, y) ? inside : outside) += 1;
                }
            }
        }
        return {inside, outside};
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
        if (mpHost) {
            mpHost->mCaretEnabled = false;
        }
        mpDocument = nullptr;
        mpHost = nullptr;
        mpConsole = nullptr;
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mpHostname);
    }

    void test_setPositionDrawsTheCaretInTheUpperPane()
    {
        feed(numbered(5));
        paintSettled();
        const int row = rowOf(qsl("Line 3 of some words"));
        QVERIFY(row >= 0);
        mpHost->mCaretEnabled = true;
        upper()->mpCaret->setPosition(row, 2);
        const QImage without = grabWith(upper(), false);
        const QImage with = grabWith(upper(), true);
        const auto [inside, outside] = differences(without, with, cellInView(upper(), row, 2).adjusted(-1, -1, 1, 1));
        QVERIFY2(inside > 0, "no caret at its cell");
        QCOMPARE(outside, 0);
    }

    void test_theLowerPaneDrawsNoCaret()
    {
        feed(numbered(200));
        paintSettled();
        QVERIFY(mpDocument->scrollUp(40));
        paintSettled();
        QVERIFY(!lower()->isHidden());
        const int last = rowOf(qsl("Line 200 of some words"));
        mpHost->mCaretEnabled = true;
        // Each pane has a caret piece of its own; only the upper one's is ever drawn
        for (TDocumentView* pView : {upper(), lower()}) {
            pView->mpCaret->mCaretLine = last;
            pView->mpCaret->mCaretColumn = 1;
        }
        QVERIFY(grabWith(lower(), false) == grabWith(lower(), true));
    }

    void test_aCaretAboveTheViewScrollsIntoIt()
    {
        feed(numbered(200));
        paintSettled();
        QVERIFY(upper()->atTail());
        const int row = rowOf(qsl("Line 3 of some words"));
        mpHost->mCaretEnabled = true;
        upper()->mpCaret->setPosition(row, 0);
        paintSettled();
        QVERIFY2(upper()->firstVisibleRow() <= row && upper()->lastVisibleRow() >= row, qPrintable(qsl("%1 to %2").arg(upper()->firstVisibleRow()).arg(upper()->lastVisibleRow())));
        QVERIFY(!lower()->isHidden());
        QVERIFY(!upper()->atTail());
    }

    void test_aCaretOnTheLastRowReturnsToTheTail()
    {
        feed(numbered(200));
        paintSettled();
        mpHost->mCaretEnabled = true;
        upper()->mpCaret->setPosition(rowOf(qsl("Line 3 of some words")), 0);
        paintSettled();
        QVERIFY(!upper()->atTail());
        upper()->mpCaret->setPosition(rowOf(qsl("Line 200 of some words")), 0);
        paintSettled();
        QVERIFY(upper()->atTail());
        QVERIFY(lower()->isHidden());
    }

    void test_theCaretOnARowOfNoHeightIsNotDrawn()
    {
        feed({qsl("| Item | Qty |"), qsl("|------|----:|"), qsl("| sword | 1 |")});
        paintSettled();
        const int delimiter = rowOf(qsl("sword")) - 1;
        QVERIFY(mpConsole->buffer.markdownBlock(delimiter) && mpConsole->buffer.markdownBlock(delimiter)->kind == TMarkdownBlock::Kind::TableDelimiter);
        mpHost->mCaretEnabled = true;
        upper()->mpCaret->setPosition(delimiter, 0);
        QVERIFY(grabWith(upper(), false) == grabWith(upper(), true));
    }

    void test_aCaretPastTheBufferIsNotDrawn()
    {
        feed(numbered(5));
        paintSettled();
        mpHost->mCaretEnabled = true;
        upper()->mpCaret->setPosition(rowOf(qsl("Line 5 of some words")), 3);
        QVERIFY(lua(qsl("clearWindow()")));
        QVERIFY(grabWith(upper(), false) == grabWith(upper(), true));
    }
};

#include "DocumentCaretTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentCaretTest)

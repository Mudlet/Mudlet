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
#include <QScrollBar>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TCommandLine.h"
#include "TDocumentPanes.h"
#include "TDocumentView.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TTextEdit.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

class DocumentPanesTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-DocumentPanes");
    const QString mpGridHostname = qsl("Test-DocumentPanes-Grid");
    QString mpPort;
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentPanes* mpDocument = nullptr;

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
        settle();
    }

    static QStringList numbered(const int count, const QString& stem = qsl("Line"))
    {
        QStringList lines;
        for (int index = 1; index <= count; ++index) {
            lines << qsl("%1 %2 of some words").arg(stem).arg(index);
        }
        return lines;
    }

    // Lets queued scrolls, layouts and paints run
    static void settle()
    {
        for (int pass = 0; pass < 3; ++pass) {
            QCoreApplication::processEvents();
        }
    }

    bool split() const { return mpDocument->lower()->isVisible(); }

    void wheel(const QPoint& pixels)
    {
        QWheelEvent event(QPointF(20, 20), mpDocument->upper()->mapToGlobal(QPointF(20, 20)), pixels, QPoint(0, 0), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        mWheelAccepted = QApplication::sendEvent(mpDocument->upper(), &event) && event.isAccepted();
        settle();
    }
    bool mWheelAccepted = false;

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
        TestProfile::removeProfileDirectory(mpGridHostname);
    }

    void test_theSwitchShowsTheDocument()
    {
        QVERIFY(mpDocument);
        QVERIFY(mpConsole->documentShown());
        QVERIFY(mpDocument->upper()->isVisible());
        QVERIFY(mpDocument->lower()->isHidden());
        QVERIFY(mpConsole->mUpperPane->isHidden());
        QVERIFY(mpConsole->mLowerPane->isHidden());

        qunsetenv("MUDLET_DOCUMENT_VIEW");
        Host* pGrid = TestProfile::create(mpGridHostname, mpLocalhost, mpPort);
        qputenv("MUDLET_DOCUMENT_VIEW", "1");
        QVERIFY(pGrid);
        QVERIFY(!pGrid->mainConsoleView()->mpDocument);
        QVERIFY(!pGrid->mainConsoleView()->documentShown());
    }

    void test_theConsolesScrollCallsReachTheDocument()
    {
        TBuffer& buffer = mpConsole->buffer;
        feed(numbered(300));
        QVERIFY(mpDocument->upper()->atTail());
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(split());
        QVERIFY(!mpDocument->upper()->atTail());
        QVERIFY(buffer.mCursorY < buffer.size());
        QVERIFY(!mpConsole->windowFollowsNewLines(qsl("main")));

        mpConsole->scrollDown(100000);
        settle();
        QVERIFY(!split());
        QVERIFY(mpDocument->upper()->atTail());
        QCOMPARE(buffer.mCursorY, buffer.size());
        QVERIFY(mpConsole->windowFollowsNewLines(qsl("main")));

        mpConsole->scrollTo(50);
        settle();
        QVERIFY(split());
        QCOMPARE(mpDocument->upper()->lastVisibleRow(), buffer.paragraphLast(50));
        mpConsole->clearSplit();
        settle();
        QVERIFY(!split());
        QVERIFY(mpDocument->upper()->atTail());

        mpConsole->scrollTo(50);
        settle();
        QVERIFY(mpConsole->scrollWindowTo(qsl("main"), 0, true));
        settle();
        QVERIFY(!split());
        QVERIFY(mpDocument->upper()->atTail());
    }

    void test_aShortDocumentDoesNotSplit()
    {
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()")));
        feed(numbered(3));
        QVERIFY(!mpConsole->scrollUp(3));
        settle();
        QVERIFY(!split());
    }

    void test_theScrollBarIsInPixels()
    {
        feed(numbered(300));
        QScrollBar* bar = mpConsole->mpScrollBar;
        TDocumentView* upper = mpDocument->upper();
        // New lines move the bar once a frame
        QTRY_COMPARE_WITH_TIMEOUT(bar->maximum(), upper->maximumScrollOffset(), 1000);
        QCOMPARE(bar->value(), bar->maximum());
        bar->setValue(bar->maximum() / 2);
        settle();
        QVERIFY(split());
        QCOMPARE(upper->scrollOffset(), bar->value());
        QCOMPARE(bar->maximum(), upper->maximumScrollOffset());
        bar->setValue(bar->maximum());
        settle();
        QVERIFY(!split());
        QVERIFY(upper->atTail());
    }

    void test_theWheelScrollsByPixels()
    {
        feed(numbered(300));
        TDocumentView* upper = mpDocument->upper();
        wheel(QPoint(0, 40));
        QVERIFY(mWheelAccepted);
        QVERIFY(split());
        const qint64 offset = upper->scrollOffset();
        wheel(QPoint(0, 40));
        QVERIFY(mWheelAccepted);
        QCOMPARE(upper->scrollOffset(), offset - 40);

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("clearWindow()")));
        feed(numbered(3));
        wheel(QPoint(0, 40));
        QVERIFY(!mWheelAccepted);
    }

    void test_switchingViewsClosesTheSplit()
    {
        TBuffer& buffer = mpConsole->buffer;
        feed(numbered(300));
        QVERIFY(mpConsole->scrollUp(20));
        settle();
        QVERIFY(split());
        mpConsole->setDocumentShown(false);
        settle();
        QVERIFY(!mpConsole->documentShown());
        QVERIFY(mpDocument->upper()->isHidden());
        QVERIFY(mpDocument->lower()->isHidden());
        QVERIFY(mpConsole->mUpperPane->isVisible());
        QVERIFY(mpConsole->mUpperPane->mIsTailMode);
        QVERIFY(mpConsole->mLowerPane->isHidden());
        QCOMPARE(mpConsole->mpScrollBar->maximum(), buffer.getLastLineNumber() + 1);
        // The bar drives the grid again
        mpConsole->mpScrollBar->setValue(mpConsole->mpScrollBar->maximum() / 2);
        settle();
        QVERIFY(!mpConsole->mUpperPane->mIsTailMode);
        mpConsole->clearSplit();
        settle();
        QVERIFY(mpConsole->scrollUp(5));
        settle();
        QVERIFY(mpConsole->mLowerPane->isVisible());

        mpConsole->setDocumentShown(true);
        settle();
        QVERIFY(mpConsole->mUpperPane->isHidden());
        QVERIFY(mpConsole->mLowerPane->isHidden());
        QVERIFY(mpDocument->upper()->atTail());
        QVERIFY(!split());
    }

    void test_theGameIsToldTheNominalSize()
    {
        QCOMPARE(mpConsole->model().mGridSize, mpDocument->upper()->nominalGridSize());
        TLuaInterpreter* lua = mpHost->getLuaInterpreter();
        QVERIFY(lua->compileAndExecuteScript(
                qsl("documentColumns = nil registerAnonymousEventHandler('sysConsoleSizeChanged', function(_, name, columns) if name == 'main' then documentColumns = columns end end)")));
        mudlet::self()->resize(700, 600);
        settle();
        QTest::qWait(50);
        settle();
        const int columns = mpDocument->upper()->nominalGridSize().width();
        QCOMPARE(mpConsole->model().mGridSize, mpDocument->upper()->nominalGridSize());
        QVERIFY2(lua->compileAndExecuteScript(qsl("assert(documentColumns == %1, tostring(documentColumns))").arg(columns)), "sysConsoleSizeChanged did not report the document's columns");
    }

    void test_aSearchHitScrollsTheDocument()
    {
        TBuffer& buffer = mpConsole->buffer;
        QStringList lines = numbered(300);
        lines[20] = qsl("A unique needle in the text");
        feed(lines);
        const int row = static_cast<int>(buffer.lineBuffer.indexOf(qsl("A unique needle in the text")));
        QVERIFY(row >= 0);
        mpConsole->mpBufferSearchBox->setText(qsl("needle"));
        mpConsole->slot_searchBufferUp();
        settle();
        QVERIFY2(mpDocument->upper()->firstVisibleRow() <= row && row <= mpDocument->upper()->lastVisibleRow(),
                 qPrintable(qsl("row %1, showing %2 to %3").arg(row).arg(mpDocument->upper()->firstVisibleRow()).arg(mpDocument->upper()->lastVisibleRow())));
        QVERIFY(buffer.buffer.at(row).at(9).isFound());
    }

    void test_pageKeysMoveByAPage()
    {
        feed(numbered(300));
        QTest::keyClick(mpConsole->mpCommandLine.data(), Qt::Key_PageUp);
        settle();
        QVERIFY(split());
        QVERIFY(!mpDocument->upper()->atTail());
        QCOMPARE(mpConsole->pageRows(), mpDocument->upper()->height() / mpDocument->upper()->style().bodyLineHeight);
    }
};

#include "DocumentPanesTest.moc"
MUDLET_GROUPED_TEST_MAIN(DocumentPanesTest)

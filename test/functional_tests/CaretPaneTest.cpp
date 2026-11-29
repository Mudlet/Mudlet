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
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TCaretNavigation.h"
#include "TCaretPane.h"
#include "TLinkInteraction.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TTextSelection.h"
#include "TelnetServerStub.h"
#include "mudlet.h"

#include "GroupedTest.h"

#include <memory>

// A pane that answers the caret's questions over a console's buffer and writes down what it was asked to do
class FakePane : public QWidget, public TCaretPane
{
public:
    explicit FakePane(TConsole* pConsole)
    : mpConsole(pConsole)
    , mpSelection(std::make_unique<TTextSelection>(pConsole->buffer, pConsole->mpHost))
    , mpLinks(new TLinkInteraction(pConsole->buffer, pConsole->model(), this))
    , mpCaret(std::make_unique<TCaretNavigation>(*this, pConsole->mpHost))
    {
    }

    QWidget* widget() override { return this; }
    TBuffer& textBuffer() const override { return mpConsole->buffer; }
    TConsole* console() const override { return mpConsole; }
    TTextSelection& selection() const override { return *mpSelection; }
    TLinkInteraction& links() const override { return *mpLinks; }
    TCaretNavigation& caret() const override { return *mpCaret; }
    int pageRows() const override { return 3; }
    void updateCaret() override { mCalls << qsl("updateCaret"); }
    void highlightSelection() override { mCalls << qsl("highlight"); }
    void unHighlight() override { mCalls << qsl("unHighlight"); }
    void forceUpdate() override { mCalls << qsl("forceUpdate"); }
    void paneCopySelection(const bool asHtml) override { mCalls << (asHtml ? qsl("copyHtml") : qsl("copy")); }
    void showContextMenu(const QPoint& globalPosition) override { mCalls << qsl("contextMenu %1,%2").arg(globalPosition.x()).arg(globalPosition.y()); }
    void showLinkMenuAt(const int linkIndex, const QPoint&, const bool) override { mCalls << qsl("linkMenu %1").arg(linkIndex); }
    QPoint caretGlobalPosition() override { return QPoint(7, 9); }
    QRect cellRectOnScreen(int, int) override { return QRect(); }
    QPoint cellAtScreenPoint(const QPoint&) override { return QPoint(); }
    bool lineVisible(int) override { return true; }
    void scrollToLine(const int line) override { mCalls << qsl("scroll %1").arg(line); }
    QFont fontAt(int) const override { return font(); }

    QStringList mCalls;

private:
    TConsole* mpConsole;
    std::unique_ptr<TTextSelection> mpSelection;
    TLinkInteraction* mpLinks;
    std::unique_ptr<TCaretNavigation> mpCaret;
};

class CaretPaneTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mHostname = qsl("Test-CaretPane");
    const QString mLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    std::unique_ptr<FakePane> mpPane;
    int mLinkLine = -1;

    bool lua(const QString& script) { return mpHost->getLuaInterpreter()->compileAndExecuteScript(script); }
    TBuffer& buffer() const { return mpConsole->buffer; }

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
        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        TestProfile::removeProfileDirectory(mHostname);
        mpHost = TestProfile::create(mHostname, mLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY(mpHost);
        mpConsole = mpHost->mainConsoleView();
        mpPane = std::make_unique<FakePane>(mpConsole);
        mpPane->show();
    }

    void cleanupTestCase()
    {
        mpPane.reset();
        mpHost = nullptr;
        mpConsole = nullptr;
        if (mudlet::self()) {
            delete mudlet::self();
        }
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mHostname);
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        QVERIFY(lua(qsl("clearWindow()\n"
                        "echo('alpha bravo charlie\\nshort\\n')\n"
                        "echoLink('LINKONE', [[caretPaneOne = 'ran']], 'the first link')\n"
                        "echo(' ')\n"
                        "echoLink('LINKTWO', [[caretPaneTwo = 'ran']], 'the second link')\n"
                        "echo('\\ndelta echo foxtrot golf\\n')")));
        mLinkLine = static_cast<int>(buffer().lineBuffer.indexOf(qsl("LINKONE LINKTWO")));
        QVERIFY(mLinkLine > 0);
        mpHost->setCaretEnabled(true);
        mpPane->caret().mOldCaretColumn = 0;
        buffer().setFocusedLink(0);
        mpPane->mCalls.clear();
    }

    void cleanup()
    {
        if (mpHost->caretEnabled()) {
            mpHost->setCaretEnabled(false);
        }
        QTest::qWait(80);
    }

    void test_setPositionMovesTheCaretAndTellsThePane()
    {
        mpPane->caret().setPosition(1, 3);
        QCOMPARE(mpPane->caret().mCaretLine, 1);
        QCOMPARE(mpPane->caret().mCaretColumn, 3);
        QCOMPARE(mpPane->mCalls, QStringList({qsl("updateCaret")}));
    }

    void test_setPositionWithCaretModeOffOnlyRecords()
    {
        mpHost->setCaretEnabled(false);
        mpPane->mCalls.clear();
        mpPane->caret().setPosition(1, 2);
        QCOMPARE(mpPane->caret().mCaretLine, 1);
        QCOMPARE(mpPane->caret().mCaretColumn, 2);
        QVERIFY(mpPane->mCalls.isEmpty());
    }

    void test_initializePutsTheCaretOnTheLastLineWithText()
    {
        mpPane->caret().initialize();
        QCOMPARE(mpPane->caret().mCaretLine, static_cast<int>(buffer().lineBuffer.size()) - 2);
        QCOMPARE(mpPane->caret().mCaretColumn, 0);
        QVERIFY(lua(qsl("clearWindow()")));
        mpPane->caret().initialize();
        QCOMPARE(mpPane->caret().mCaretLine, 0);
    }

    void test_aCaretOnALinkFocusesIt()
    {
        const int link = buffer().getLinkIndexAt(mLinkLine, 0);
        QVERIFY(link > 0);
        mpPane->caret().setPosition(mLinkLine, 2);
        QCOMPARE(buffer().getFocusedLink(), link);
        mpPane->caret().setPosition(mLinkLine + 1, 0);
        QCOMPARE(buffer().getFocusedLink(), 0);
    }

    void test_moveToLinkFindsTheFirstAndTheLast()
    {
        mpPane->caret().moveToLink(true);
        QCOMPARE(mpPane->caret().mCaretLine, mLinkLine);
        QCOMPARE(mpPane->caret().mCaretColumn, 0);
        mpPane->caret().moveToLink(false);
        QCOMPARE(mpPane->caret().mCaretLine, mLinkLine);
        QCOMPARE(mpPane->caret().mCaretColumn, static_cast<int>(qsl("LINKONE ").size()));
    }
};

#include "CaretPaneTest.moc"
MUDLET_GROUPED_TEST_MAIN(CaretPaneTest)

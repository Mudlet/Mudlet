/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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

#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TMainConsole.h"
#include "TTextEdit.h"
#include "TelnetServerStub.h"
#include "mudlet.h"

#include "GroupedTest.h"

// Unnamed namespace: other tests in the same grouped binary have a PaintCounter of their own
namespace {
class PaintCounter : public QObject
{
public:
    int count = 0;

protected:
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::Paint) {
            ++count;
        }
        return false;
    }
};
} // namespace

// Moving a console, or growing its window, re-measures nothing, so the columns
// guessed while only a sliver of it showed must cover every column it later shows.
class SliverConsoleRepaintTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mHostname = qsl("Test-SliverRepaint");
    QString mPort;
    const QString mLocalhost = qsl("localhost");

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
    }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        QVERIFY2(mpServer->isListening(), "TelnetServerStub failed to bind a loopback port");
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        TestProfile::removeProfileDirectory(mHostname);
    }

    void test_aConsolePaintedAsASliverDrawsEveryColumnOnceMovedIntoView()
    {
        Host* host = startProfile();
        QVERIFY(host);
        mudlet::self()->resize(1000, 700);
        QApplication::processEvents();

        TConsole* mini = placeSliver(host);
        QVERIFY(mini);
        const int cell = cellWidth(mini);
        const int columns = 40;
        runLua(host, qsl("resizeWindow('sliver', %1, 200)").arg(columns * cell));
        QVERIFY(paintLine(host, mini, columns));
        QCOMPARE(mini->mUpperPane->width(), columns * cell);
        QVERIFY(mini->mUpperPane->visibleRegion().boundingRect().width() < cell);

        runLua(host, qsl("moveWindow('sliver', 0, 0)"));
        QApplication::processEvents();
        const int reach = rightmostInk(mini);
        QVERIFY2(reach >= (columns - 1) * cell, qPrintable(qsl("the line of %1 columns drew no further than pixel %2 of %3 once moved into view").arg(columns).arg(reach).arg(columns * cell)));
    }

    void test_aConsolePaintedAsASliverDrawsEveryColumnOnceItsWindowGrows()
    {
        Host* host = startProfile();
        QVERIFY(host);
        mudlet::self()->resize(100, 700);
        QApplication::processEvents();
        const int narrowest = mudlet::self()->width();
        const int desktop = mudlet::self()->screen()->virtualSize().width();

        TConsole* mini = placeSliver(host);
        QVERIFY(mini);
        const int cell = cellWidth(mini);
        // More columns than the window it is first painted in shows, but no more than a
        // window as wide as the desktop shows, nor than the 100 the guess is capped at
        const int columns = std::min(desktop / cell - 1, 100);
        if (columns <= narrowest / cell + 1) {
            QSKIP("the desktop is barely wider than the narrowest main window, so a window that grows shows no more columns");
        }
        runLua(host, qsl("resizeWindow('sliver', %1, 200)").arg(columns * cell));
        QVERIFY(paintLine(host, mini, columns));
        QCOMPARE(mini->mUpperPane->width(), columns * cell);
        QVERIFY(mini->mUpperPane->visibleRegion().boundingRect().width() < cell);

        mudlet::self()->resize(desktop, 700);
        QApplication::processEvents();
        runLua(host, qsl("moveWindow('sliver', 0, 0)"));
        QApplication::processEvents();
        const int reach = rightmostInk(mini);
        QVERIFY2(reach >= (columns - 1) * cell,
                 qPrintable(qsl("first painted in a %1px window, the line of %2 columns drew no further than pixel %3 of %4 once the window grew to %5px")
                                    .arg(narrowest)
                                    .arg(columns)
                                    .arg(reach)
                                    .arg(columns * cell)
                                    .arg(desktop)));
    }

    void cleanup()
    {
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mHostname);
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

private:
    void runLua(Host* host, const QString& script) { QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(script), qPrintable(qsl("Lua script failed: %1").arg(script))); }

    Host* startProfile()
    {
        if (!TestProfile::create(mHostname, mLocalhost, mPort)) {
            return nullptr;
        }
        return mudlet::self()->getActiveHost();
    }

    static int cellWidth(TConsole* console) { return QFontMetrics(console->mUpperPane->font()).averageCharWidth(); }

    // Less than a column of it showing at the right of the main window, or nullptr if a cell is no wider than the 3px shown
    TConsole* placeSliver(Host* host)
    {
        runLua(host, qsl("local mainWidth = getMainWindowSize() createMiniConsole('sliver', mainWidth - 3, 0, 100, 200)"));
        TConsole* mini = host->mainConsoleView()->subConsoleWidget(qsl("sliver"));
        return mini && cellWidth(mini) > 3 ? mini : nullptr;
    }

    bool paintLine(Host* host, TConsole* console, int columns)
    {
        PaintCounter paints;
        console->mUpperPane->installEventFilter(&paints);
        runLua(host, qsl("echo('sliver', string.rep('W', %1) .. '\\n')").arg(columns));
        const bool painted = QTest::qWaitFor(
                [&paints]() {
                    return paints.count > 0;
                },
                5000);
        console->mUpperPane->removeEventFilter(&paints);
        return painted;
    }

    // The furthest pixel along the first line of text that the pane paints something other than its background, or -1 if none
    static int rightmostInk(TConsole* console)
    {
        TTextEdit* pane = console->mUpperPane;
        const QColor background = console->getConsoleBgColor();
        QImage rendered(pane->size(), QImage::Format_ARGB32_Premultiplied);
        rendered.fill(background);
        pane->render(&rendered, QPoint(), QRegion(), QWidget::DrawChildren);
        const int cellHeight = QFontMetrics(pane->font()).height();
        int rightmost = -1;
        for (int y = 0; y < cellHeight && y < rendered.height(); ++y) {
            for (int x = rendered.width() - 1; x > rightmost; --x) {
                if (rendered.pixelColor(x, y) != background) {
                    rightmost = x;
                    break;
                }
            }
        }
        return rightmost;
    }
};

#include "SliverConsoleRepaintTest.moc"
MUDLET_GROUPED_TEST_MAIN(SliverConsoleRepaintTest)

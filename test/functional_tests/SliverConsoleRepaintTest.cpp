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

using namespace std::chrono_literals;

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

// A console laid out with less than a column of it showing has its columns
// counted again when it is painted, and nothing counts them again when it is
// only moved, so that count has to cover the columns it shows once moved.
class SliverConsoleRepaintTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mHostname = "Test-SliverRepaint";
    QString mPort;
    const QString mLocalhost = "localhost";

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
        deleteDirectory(MudletApp::getMudletPath(enums::profileHomePath, mHostname));
    }

    void test_aConsolePaintedAsASliverDrawsEveryColumnOnceMovedIntoView()
    {
        if (!TestProfile::create(mHostname, mLocalhost, mPort)) {
            QFAIL("No active host available for the test.");
        }
        Host* host = mudlet::self()->getActiveHost();
        QVERIFY(host);
        mudlet::self()->resize(1000, 700);
        QApplication::processEvents();

        const int columns = 40;
        runLua(host, qsl("local width = getMainWindowSize() createMiniConsole('sliver', width - 3, 0, 400, 200)"));
        TConsole* mini = host->mainConsoleView()->subConsoleWidget(qsl("sliver"));
        QVERIFY(mini);
        TTextEdit* pane = mini->mUpperPane;
        const int cellWidth = QFontMetrics(pane->font()).averageCharWidth();
        const int cellHeight = QFontMetrics(pane->font()).height();
        QVERIFY2(cellWidth > 3, "a cell this narrow leaves no sliver less than a column wide");
        QVERIFY2(400 / cellWidth >= columns, "the console is too narrow for the line this checks");

        PaintCounter paints;
        pane->installEventFilter(&paints);
        runLua(host, qsl("echo('sliver', string.rep('W', %1) .. '\\n')").arg(columns));
        QTRY_VERIFY_WITH_TIMEOUT(paints.count > 0, 5000);

        runLua(host, qsl("moveWindow('sliver', 0, 0)"));
        QApplication::processEvents();

        QImage rendered(pane->size(), QImage::Format_ARGB32_Premultiplied);
        const QColor background = mini->getConsoleBgColor();
        rendered.fill(background);
        pane->render(&rendered, QPoint(), QRegion(), QWidget::DrawChildren);
        int rightmostInk = -1;
        for (int y = 0; y < cellHeight && y < rendered.height(); ++y) {
            for (int x = rendered.width() - 1; x > rightmostInk; --x) {
                if (rendered.pixelColor(x, y) != background) {
                    rightmostInk = x;
                    break;
                }
            }
        }
        QVERIFY2(rightmostInk >= (columns - 1) * cellWidth,
                 qPrintable(qsl("the line of %1 columns drew no further than pixel %2 of %3 once moved into view").arg(columns).arg(rightmostInk).arg(columns * cellWidth)));
    }

    void cleanup()
    {
        const QString profilePath = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        deleteDirectory(profilePath);
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

private:
    void runLua(Host* host, const QString& script) { QVERIFY2(host->getLuaInterpreter()->compileAndExecuteScript(script), qPrintable(qsl("Lua script failed: %1").arg(script))); }

    static void deleteDirectory(const QString& path)
    {
        QDir dir(path);
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }
};

#include "SliverConsoleRepaintTest.moc"
MUDLET_GROUPED_TEST_MAIN(SliverConsoleRepaintTest)

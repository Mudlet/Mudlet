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

#include <QTemporaryDir>
#include <QToolTip>
#include <QWheelEvent>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "SettingsTestHelper.h"
#include "TCommandLine.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TTextEdit.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// Ctrl+wheel over the game text and Ctrl+= / Ctrl+- / Ctrl+0 resize it, as in a browser
class TextZoomTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-TextZoom");
    const QString mpLocalhost = qsl("localhost");
    QString mpPort;
    Host* mpHost = nullptr;

    TMainConsole* startProfile()
    {
        mpServer->setSendsWelcome(false);
        auto host = TestProfile::create(mpHostname, mpLocalhost, mpPort);
        if (!host) {
            return nullptr;
        }
        mpHost = host;
        QSignalSpy spy(&(host->mTelnet), &cTelnet::signal_connected);
        if (!spy.wait(2s)) {
            return nullptr;
        }
        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        if (!QTest::qWaitForWindowExposed(mudlet::self())) {
            return nullptr;
        }
        mpHost->setDisplayFontSize(14);
        return host->mainConsoleView();
    }

    int displaySize() const { return mpHost->getDisplayFont().pointSize(); }

    bool runLua(const QString& code) const { return mpHost->getLuaInterpreter()->compileAndExecuteScript(code); }

    static bool wheel(TTextEdit* pane, const int angle, const Qt::KeyboardModifiers modifiers)
    {
        const QPointF position(pane->width() / 2.0, pane->height() / 2.0);
        QWheelEvent event(position, pane->mapToGlobal(position), QPoint(), QPoint(0, angle), Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
        QApplication::sendEvent(pane, &event);
        return event.isAccepted();
    }

    static void printLines(TConsole* console)
    {
        for (int line = 1; line <= 300; ++line) {
            console->print(qsl("line %1\n").arg(line));
        }
        qApp->processEvents();
    }

    // The first scroll up splits the console, and the split's scroll runs on a 0ms timer
    static void scrollUpOnce(TConsole* console)
    {
        wheel(console->mUpperPane, 120, Qt::NoModifier);
        QTest::qWait(50ms);
    }

    TConsole* scrolledUpMiniconsole(TMainConsole* console) const
    {
        if (!runLua(qsl("createMiniConsole('zoomMini', 10, 10, 400, 300) for i = 1, 300 do echo('zoomMini', 'line ' .. i .. '\\n') end"))) {
            return nullptr;
        }
        TConsole* mini = console->subConsoleWidget(qsl("zoomMini"));
        if (!mini) {
            return nullptr;
        }
        qApp->processEvents();
        scrollUpOnce(mini);
        return mini;
    }

    static void press(TCommandLine* commandLine, const Qt::Key key, const Qt::KeyboardModifiers modifiers = Qt::ControlModifier)
    {
        QTest::keyClick(commandLine, key, modifiers);
        qApp->processEvents();
    }

    // Read while the key is down, as on macOS Qt hides a tooltip on any key release
    static QString noticeWhilePressing(TCommandLine* commandLine, const Qt::Key key)
    {
        QTest::keyPress(commandLine, key, Qt::ControlModifier);
        QTest::qWaitFor(&QToolTip::isVisible, 2s);
        const QString notice = QToolTip::isVisible() ? QToolTip::text() : QString();
        QTest::keyRelease(commandLine, key, Qt::ControlModifier);
        qApp->processEvents();
        return notice;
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
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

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
        TestSettings::deleteProfileDirectory(mpHostname);
    }

    void cleanup()
    {
        QToolTip::hideText();
        const QString profilePath = MudletApp::getMudletPath(enums::profileHomePath, mpHostname);
        delete mudlet::self();
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        QDir(profilePath).removeRecursively();
    }

    void test_ctrlWheelOverTheGameTextStepsTheDisplayFont()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        printLines(console);

        QVERIFY2(wheel(console->mUpperPane, 120, Qt::ControlModifier), "Ctrl+wheel was left for something else to use");
        QCOMPARE(displaySize(), 15);
        QVERIFY2(console->mLowerPane->isHidden(), "Ctrl+wheel scrolled the text as well as resizing it");
        QTRY_VERIFY2(QToolTip::isVisible() && QToolTip::text().contains(qsl("15")), qPrintable(qsl("no notice of the new size, only \"%1\"").arg(QToolTip::text())));

        wheel(console->mUpperPane, -240, Qt::ControlModifier);
        QCOMPARE(displaySize(), 13);
    }

    // A touchpad's small deltas add up to whole steps, as for scrolling
    void test_smallCtrlWheelDeltasAddUpToOneStep()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        for (int i = 0; i < 3; ++i) {
            wheel(console->mUpperPane, 30, Qt::ControlModifier);
        }
        QCOMPARE(displaySize(), 14);
        wheel(console->mUpperPane, 30, Qt::ControlModifier);
        QCOMPARE(displaySize(), 15);
    }

    void test_ctrlShiftWheelStillScrollsFast()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        printLines(console);
        scrollUpOnce(console);
        const int before = console->buffer.mCursorY;

        wheel(console->mUpperPane, 120, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY2(before - console->buffer.mCursorY > 3, "Ctrl+Shift+wheel scrolled no faster than the plain wheel");
        QCOMPARE(displaySize(), 14);
    }

    void test_ctrlWheelOverAMiniconsoleKeepsScrollingFast()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        TConsole* mini = scrolledUpMiniconsole(console);
        QVERIFY2(mini, "the miniconsole was not made");
        const int before = mini->buffer.mCursorY;

        wheel(mini->mUpperPane, 120, Qt::ControlModifier);
        QVERIFY2(before - mini->buffer.mCursorY > 3, "Ctrl+wheel over a miniconsole stopped scrolling fast");
        QCOMPARE(displaySize(), 14);
    }

    void test_ctrlWheelOverAUserWindowResizesThatWindowOnly()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        QVERIFY(runLua(qsl("openUserWindow('zoomWindow') setFontSize('zoomWindow', 12)")));
        TConsole* window = console->subConsoleWidget(qsl("zoomWindow"));
        QVERIFY(window);

        wheel(window->mUpperPane, 120, Qt::ControlModifier);
        QVERIFY2(runLua(qsl("assert(getFontSize('zoomWindow') == 13)")), "Ctrl+wheel over a user window did not resize its text");
        QCOMPARE(displaySize(), 14);
    }

    void test_ctrlKeysStepAndResetTheDisplayFont()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        TCommandLine* commandLine = console->mpCommandLine;

        press(commandLine, Qt::Key_Equal);
        QCOMPARE(displaySize(), 15);
        // Ctrl++ as typed with Shift on a US keyboard, and the keypad's
        press(commandLine, Qt::Key_Plus, Qt::ControlModifier | Qt::ShiftModifier);
        press(commandLine, Qt::Key_Plus, Qt::ControlModifier | Qt::KeypadModifier);
        QCOMPARE(displaySize(), 17);
        const QString notice = noticeWhilePressing(commandLine, Qt::Key_Minus);
        QCOMPARE(displaySize(), 16);
        QVERIFY2(notice.contains(qsl("16")), qPrintable(qsl("no notice of the new size, only \"%1\"").arg(notice)));
        press(commandLine, Qt::Key_0);
        QCOMPARE(displaySize(), 14);
        QVERIFY2(commandLine->toPlainText().isEmpty(), qPrintable(qsl("the keys typed \"%1\" into the input line").arg(commandLine->toPlainText())));
    }

    void test_sizeStaysWithinWhatTheSettingsOffer()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        TCommandLine* commandLine = console->mpCommandLine;

        mpHost->setDisplayFontSize(Host::scmMaxDisplayFontSizeChoice);
        press(commandLine, Qt::Key_Equal);
        QCOMPARE(displaySize(), Host::scmMaxDisplayFontSizeChoice);

        mpHost->setDisplayFontSize(1);
        press(commandLine, Qt::Key_Minus);
        QCOMPARE(displaySize(), 1);

        // Larger than the Settings offer, from a script, is left alone until stepped down
        mpHost->setDisplayFontSize(60);
        press(commandLine, Qt::Key_Equal);
        QCOMPARE(displaySize(), 60);
        press(commandLine, Qt::Key_Minus);
        QCOMPARE(displaySize(), 59);
    }

    void test_aKeyBindingOnTheZoomKeysWins_data()
    {
        QTest::addColumn<int>("key");
        QTest::addColumn<QString>("luaKey");
        QTest::newRow("Ctrl+=") << static_cast<int>(Qt::Key_Equal) << qsl("Equal");
        QTest::newRow("Ctrl+-") << static_cast<int>(Qt::Key_Minus) << qsl("Minus");
        QTest::newRow("Ctrl+0") << static_cast<int>(Qt::Key_0) << qsl("0");
    }

    void test_aKeyBindingOnTheZoomKeysWins()
    {
        QFETCH(int, key);
        QFETCH(QString, luaKey);
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        mpHost->setDisplayFontSize(20);
        QVERIFY(runLua(qsl("zoomKeyRan = false tempKey(mudlet.keymodifier.Control, mudlet.key['%1'], [[zoomKeyRan = true]])").arg(luaKey)));

        press(console->mpCommandLine, static_cast<Qt::Key>(key));
        QVERIFY2(runLua(qsl("assert(zoomKeyRan)")), "the player's key binding did not run");
        QCOMPARE(displaySize(), 20);
    }

    void test_theKeysWithoutCtrlAreStillTyped()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        TCommandLine* commandLine = console->mpCommandLine;
        QTest::keyClick(commandLine, Qt::Key_Minus, Qt::NoModifier, '-');
        QTest::keyClick(commandLine, Qt::Key_Equal, Qt::NoModifier, '=');
        QTest::keyClick(commandLine, Qt::Key_Plus, Qt::ShiftModifier, '+');
        QTest::keyClick(commandLine, Qt::Key_Plus, Qt::KeypadModifier, '+');
        QTest::keyClick(commandLine, Qt::Key_Minus, Qt::KeypadModifier, '-');
        QTest::keyClick(commandLine, Qt::Key_0, Qt::NoModifier, '0');
        QCOMPARE(commandLine->toPlainText(), qsl("-=++-0"));
        QCOMPARE(displaySize(), 14);
    }

    // Only where Ctrl alone resizes the text does Ctrl+Shift become the fast scroll
    void test_ctrlShiftWheelOverAMiniconsoleStillScrollsOneLine()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        TConsole* mini = scrolledUpMiniconsole(console);
        QVERIFY2(mini, "the miniconsole was not made");
        const int before = mini->buffer.mCursorY;

        wheel(mini->mUpperPane, 120, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(before - mini->buffer.mCursorY, 1);
    }

    void test_ctrlKeysInAUserWindowsInputLineResizeThatWindow()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        QVERIFY(runLua(qsl("openUserWindow('zoomWindow') setFontSize('zoomWindow', 12) enableCommandLine('zoomWindow')")));
        TConsole* window = console->subConsoleWidget(qsl("zoomWindow"));
        QVERIFY(window);
        QVERIFY(window->mpCommandLine);

        press(window->mpCommandLine, Qt::Key_Equal);
        QVERIFY2(runLua(qsl("assert(getFontSize('zoomWindow') == 13)")), "Ctrl+= in a user window's input line did not resize that window");
        press(window->mpCommandLine, Qt::Key_0);
        QVERIFY2(runLua(qsl("assert(getFontSize('zoomWindow') == 14)")), "Ctrl+0 in a user window's input line did not reset that window");
        QCOMPARE(displaySize(), 14);
        mpHost->setDisplayFontSize(20);
        press(window->mpCommandLine, Qt::Key_0);
        QCOMPARE(displaySize(), 20);
    }

    // Like the wheel, the keys leave a miniconsole's text alone, and the game window's too
    void test_ctrlKeysInAMiniconsolesInputLineLeaveTheGameTextAlone()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        QVERIFY(runLua(qsl("createMiniConsole('zoomMini', 10, 10, 400, 300) enableCommandLine('zoomMini')")));
        TConsole* mini = console->subConsoleWidget(qsl("zoomMini"));
        QVERIFY(mini);
        QVERIFY(mini->mpCommandLine);

        press(mini->mpCommandLine, Qt::Key_Equal);
        QCOMPARE(displaySize(), 14);
    }

    // A font given in pixels has no point size to step from
    void test_aFontGivenInPixelsStepsFromTheSizeItShowsAt()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        QFont font = mpHost->getDisplayFont();
        font.setPixelSize(30);
        QVERIFY(mpHost->setDisplayFont(font).first);
        const int shownAt = QFontInfo(mpHost->getDisplayFont()).pointSize();
        QVERIFY(shownAt > 2);

        press(console->mpCommandLine, Qt::Key_Minus);
        QCOMPARE(displaySize(), shownAt - 1);
    }

    // Some fonts have no width at all at the smallest sizes, which the console cannot lay out
    void test_stepsDownStopAtTheSmallestUsableSize()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        QFont font(qsl("Nimbus Sans Narrow"), 4);
        font.setPointSize(1);
        if (!QFontInfo(font).family().startsWith(qsl("Nimbus Sans Narrow")) || QFontMetrics(font).averageCharWidth() != 0) {
            QSKIP("needs Nimbus Sans Narrow, which has no width at 1pt");
        }
        font.setPointSize(4);
        QVERIFY(mpHost->setDisplayFont(font).first);

        for (int i = 0; i < 4; ++i) {
            press(console->mpCommandLine, Qt::Key_Minus);
        }
        const QString notice = noticeWhilePressing(console->mpCommandLine, Qt::Key_Minus);
        QVERIFY2(displaySize() > 1, "stepped down to a size with no width");
        QVERIFY(QFontMetrics(mpHost->getDisplayFont()).averageCharWidth() > 0);
        QVERIFY2(notice.contains(qsl("smallest")), qPrintable(notice));
    }

    // The Settings size box and setFontSize() can still pick such a size
    void test_aFontWithNoWidthDoesNotCrashTheConsole()
    {
        TMainConsole* console = startProfile();
        QVERIFY2(console, "the profile did not start");
        QFont font(qsl("Nimbus Sans Narrow"), 1);
        if (!QFontInfo(font).family().startsWith(qsl("Nimbus Sans Narrow")) || QFontMetrics(font).averageCharWidth() != 0) {
            QSKIP("needs Nimbus Sans Narrow, which has no width at 1pt");
        }
        font.setPointSize(4);
        QVERIFY(mpHost->setDisplayFont(font).first);
        mpHost->setDisplayFontSize(1);
        printLines(console);
        console->mUpperPane->repaint();
        QCOMPARE(displaySize(), 1);
    }
};

#include "TextZoomTest.moc"
MUDLET_GROUPED_TEST_MAIN(TextZoomTest)

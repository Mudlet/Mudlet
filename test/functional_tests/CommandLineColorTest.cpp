/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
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
#include <chrono>

#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "TCommandLine.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TPasswordEntry.h"
#include "TTextBox.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// Lua cannot see the command line's pixels, so the colours from the preferences
// are checked here rather than in a spec.
class CommandLineColorTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = "CommandLineColor-Test-Host";
    QString mPort;
    const QString mLocalhost = "localhost";

    void runLua(const QString& script) { QVERIFY2(mpHost->getLuaInterpreter()->compileAndExecuteScript(script), qPrintable(script)); }

    TCommandLine* commandLine() const { return mpHost->mainConsoleView()->mpCommandLine; }

    QColor paintedBackground() const
    {
        const QImage shot = commandLine()->grab().toImage();
        return shot.pixelColor(shot.width() / 2, shot.height() / 2);
    }

    void applyColors(const QColor& foreground, const QColor& background)
    {
        mpHost->mCommandLineFgColor = foreground;
        mpHost->mCommandLineBgColor = background;
        mpHost->mainConsoleView()->changeColors();
        QTest::qWait(50ms);
    }

    // The default pair, black on white, and white on a mid blue
    static QList<QPair<QColor, QColor>> hintPairs() { return {{QColor(Qt::darkGray), QColor(Qt::black)}, {QColor(Qt::black), QColor(Qt::white)}, {QColor(Qt::white), QColor(0, 128, 255)}}; }

    TPasswordEntry* passwordBox() const { return mpHost->mainConsoleView()->findChild<TPasswordEntry*>(); }

    void serverSaysEcho(const char command)
    {
        QByteArray data;
        data.append(TN_IAC).append(command).append(OPT_ECHO);
        mpHost->mTelnet.loopbackTest(data);
    }

    void closePasswordBox()
    {
        if (passwordBox()) {
            serverSaysEcho(TN_WONT);
        }
    }

    static QString appearanceName(const enums::Appearance appearance) { return appearance == enums::Appearance::light ? qsl("light") : qsl("dark"); }

    // Empty when pPainted is drawn on background and the hint pWidget shows reaches 3:1 on it, as its palette says and
    // as painted left of paintedWidth. Pixels in the text colour are skipped, as the caret is drawn in it.
    static QString unreadableHint(QWidget* pWidget, QWidget* pPainted, const QColor& background, const int paintedWidth)
    {
        const QColor hint = pWidget->palette().color(QPalette::PlaceholderText);
        const QColor shownHint = uiDesign::blend(background, QColor(hint.red(), hint.green(), hint.blue()), hint.alphaF());
        const qreal hintRatio = uiDesign::contrastRatio(shownHint, background);
        if (hintRatio < uiDesign::scmQuietMinimumRatio) {
            return qsl("the hint is %1 on %2, %3:1").arg(shownHint.name(), background.name()).arg(hintRatio, 0, 'f', 2);
        }
        const QRgb caret = pWidget->palette().color(QPalette::Text).rgb();
        const QImage shot = pPainted->grab().toImage();
        // Below the hint and short of anything at the trailing edge
        const QColor surface = shot.pixelColor(shot.width() * 3 / 4, shot.height() - 3);
        if (surface.rgb() != background.rgb()) {
            return qsl("it is drawn on %1, not on %2").arg(surface.name(), background.name());
        }
        const int scannedWidth = std::min(paintedWidth, shot.width());
        qreal best = 0.0;
        for (int y = 0; y < shot.height(); ++y) {
            for (int x = 0; x < scannedWidth; ++x) {
                const QColor pixel = shot.pixelColor(x, y);
                if (pixel.rgb() != caret) {
                    best = std::max(best, uiDesign::contrastRatio(pixel, background));
                }
            }
        }
        if (best < uiDesign::scmQuietMinimumRatio) {
            return qsl("nothing drawn on %1 reaches 3:1, the best is %2:1").arg(background.name()).arg(best, 0, 'f', 2);
        }
        return {};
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

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        QDir(MudletApp::getMudletPath(enums::profileHomePath, mHostname)).removeRecursively();

        mpHost = TestProfile::create(mHostname, mLocalhost, mPort);
        if (!mpHost) {
            QFAIL("No active host available for the test.");
        }

        if (!TestProfile::waitForConnection(mpHost)) {
            QFAIL("Could not connect with the host.");
        }

        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);
        QVERIFY(mpHost->mainConsoleView());
        QVERIFY(commandLine());
        QVERIFY(!commandLine()->size().isEmpty());
    }

    void cleanupTestCase()
    {
        delete mpServer;
        mpServer = nullptr;
        mpHost = nullptr;
        if (mudlet::self()) {
            const QString path = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
            delete mudlet::self();
            QDir(path).removeRecursively();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void cleanup()
    {
        runLua(qsl("setAppStyleSheet('')"));
        QTest::qWait(50ms);
    }

    void test_backgroundChangesWithoutAnAppStyleSheet()
    {
        applyColors(Qt::white, QColor(0, 128, 255));
        QCOMPARE(paintedBackground(), QColor(0, 128, 255));
    }

    void test_backgroundChangesUnderAnAppStyleSheet()
    {
        runLua(qsl("setAppStyleSheet([[QScrollBar:vertical { background: green; width: 15px; }]])"));
        QTest::qWait(50ms);

        applyColors(Qt::white, QColor(200, 40, 40));
        QCOMPARE(paintedBackground(), QColor(200, 40, 40));
        applyColors(Qt::white, QColor(40, 200, 40));
        QCOMPARE(paintedBackground(), QColor(40, 200, 40));
    }

    void test_colorsSurviveTheNextAppStyleSheet()
    {
        runLua(qsl("setAppStyleSheet([[QScrollBar:vertical { background: green; width: 15px; }]])"));
        QTest::qWait(50ms);
        applyColors(QColor(255, 255, 0), QColor(40, 40, 200));

        runLua(qsl("setAppStyleSheet([[QScrollBar:vertical { background: red; width: 15px; }]])"));
        QTest::qWait(50ms);
        QCOMPARE(paintedBackground(), QColor(40, 40, 200));
        QCOMPARE(commandLine()->palette().color(QPalette::Text), QColor(255, 255, 0));
        QCOMPARE(mpHost->mainConsoleView()->mpButtonMainLayer->palette().color(QPalette::Window), QColor(40, 40, 200));

        runLua(qsl("setAppStyleSheet('')"));
        QTest::qWait(50ms);
        QCOMPARE(paintedBackground(), QColor(40, 40, 200));
        applyColors(QColor(255, 255, 0), QColor(90, 30, 120));
        QCOMPARE(paintedBackground(), QColor(90, 30, 120));
    }

    void test_aCommandLineStyleSheetStillWins()
    {
        runLua(qsl("setAppStyleSheet([[QScrollBar:vertical { background: green; width: 15px; }]])"));
        runLua(qsl("setCmdLineStyleSheet([[QPlainTextEdit { background-color: rgb(10, 20, 30); }]])"));
        QTest::qWait(50ms);

        applyColors(Qt::white, QColor(200, 100, 0));
        QCOMPARE(paintedBackground(), QColor(10, 20, 30));

        runLua(qsl("setCmdLineStyleSheet('')"));
        QTest::qWait(50ms);
        QCOMPARE(paintedBackground(), QColor(200, 100, 0));
    }

    // A script's hint is drawn on the line in a colour that reads on the line's own background, which the profile picks
    void test_aScriptsHintIsShownOnTheLineAndReads()
    {
        const QString hintBefore = commandLine()->placeholderText();
        const QColor foregroundBefore = mpHost->mCommandLineFgColor;
        const QColor backgroundBefore = mpHost->mCommandLineBgColor;
        const auto restore = qScopeGuard([this, foregroundBefore, backgroundBefore]() {
            runLua(qsl("resetCmdLinePlaceholder()"));
            applyColors(foregroundBefore, backgroundBefore);
        });
        commandLine()->clear();
        runLua(qsl("setCmdLinePlaceholder([[type a command here]])"));
        QCOMPARE(commandLine()->placeholderText(), qsl("type a command here"));

        const QList<QPair<QColor, QColor>> pairs{{QColor(Qt::darkGray), QColor(Qt::black)}, {QColor(Qt::black), QColor(Qt::white)}, {QColor(Qt::white), QColor(0, 128, 255)}};
        for (const auto& [foreground, background] : pairs) {
            applyColors(foreground, background);
            const QColor hint = commandLine()->palette().color(QPalette::PlaceholderText);
            const QColor shownHint = uiDesign::blend(background, QColor(hint.red(), hint.green(), hint.blue()), hint.alphaF());
            QVERIFY2(uiDesign::contrastRatio(shownHint, background) >= uiDesign::scmQuietMinimumRatio,
                     qPrintable(qsl("the hint is %1 on %2, %3:1").arg(shownHint.name(), background.name()).arg(uiDesign::contrastRatio(shownHint, background), 0, 'f', 2)));
            const QImage shot = commandLine()->grab().toImage();
            qreal best = 0.0;
            for (int y = 0; y < shot.height(); ++y) {
                for (int x = 0; x < shot.width(); ++x) {
                    best = std::max(best, uiDesign::contrastRatio(shot.pixelColor(x, y), background));
                }
            }
            QVERIFY2(best >= uiDesign::scmQuietMinimumRatio, qPrintable(qsl("nothing drawn on %1 reaches 3:1, the best is %2:1").arg(background.name()).arg(best, 0, 'f', 2)));
        }

        runLua(qsl("resetCmdLinePlaceholder()"));
        QCOMPARE(commandLine()->placeholderText(), hintBefore);
    }

    // The password box over the line shows its hint in the line's readable colour in both appearances, as it opens
    // and as the colours change under it
    void test_thePasswordBoxsHintReads()
    {
        const QColor foregroundBefore = mpHost->mCommandLineFgColor;
        const QColor backgroundBefore = mpHost->mCommandLineBgColor;
        const auto restore = qScopeGuard([this, foregroundBefore, backgroundBefore]() {
            closePasswordBox();
            mudlet::self()->setAppearance(enums::Appearance::systemSetting);
            applyColors(foregroundBefore, backgroundBefore);
        });
        commandLine()->clear();

        for (const auto appearance : {enums::Appearance::light, enums::Appearance::dark}) {
            mudlet::self()->setAppearance(appearance);
            applyColors(Qt::darkGray, Qt::black);
            serverSaysEcho(TN_WILL);
            QTRY_VERIFY2(passwordBox(), "WILL ECHO opened no password box");
            TPasswordEntry* pBox = passwordBox();
            QVERIFY(pBox->text().isEmpty());
            QVERIFY(!pBox->placeholderText().isEmpty());
            QString failure = unreadableHint(pBox, pBox, Qt::black, pBox->width() / 2);
            QVERIFY2(failure.isEmpty(), qPrintable(qsl("as the box opens, %1 appearance: %2").arg(appearanceName(appearance), failure)));

            for (const auto& [foreground, background] : hintPairs()) {
                applyColors(foreground, background);
                failure = unreadableHint(pBox, pBox, background, pBox->width() / 2);
                QVERIFY2(failure.isEmpty(), qPrintable(qsl("after a colour change, %1 appearance: %2").arg(appearanceName(appearance), failure)));
            }

            serverSaysEcho(TN_WONT);
            QTRY_VERIFY2(!passwordBox(), "WONT ECHO left the password box up");
        }
    }

    // The box's own sheet would outrank a script's, so a script's sheet naming QLineEdit is left to style it
    void test_aScriptSheetNamingLineEditsKeepsThePasswordBox()
    {
        const QString appSheetBefore = qApp->styleSheet();
        const auto restore = qScopeGuard([this, appSheetBefore]() {
            closePasswordBox();
            qApp->setStyleSheet(appSheetBefore);
        });
        commandLine()->clear();

        qApp->setStyleSheet(qsl("QLineEdit { background-color: rgb(1, 2, 3); }"));
        serverSaysEcho(TN_WILL);
        QTRY_VERIFY2(passwordBox(), "WILL ECHO opened no password box");
        QVERIFY2(passwordBox()->styleSheet().isEmpty(), "the password box set a sheet of its own over a script's sheet naming QLineEdit");
        serverSaysEcho(TN_WONT);
        QTRY_VERIFY2(!passwordBox(), "WONT ECHO left the password box up");

        qApp->setStyleSheet(appSheetBefore);
        serverSaysEcho(TN_WILL);
        QTRY_VERIFY2(passwordBox(), "WILL ECHO opened no password box");
        QVERIFY2(!passwordBox()->styleSheet().isEmpty(), "without a script's sheet the password box did not take the command line's colours");
    }

    void test_aSheetSetWhileThePasswordBoxIsOpenTakesIt()
    {
        const QString appSheetBefore = qApp->styleSheet();
        const auto restore = qScopeGuard([this, appSheetBefore]() {
            closePasswordBox();
            mudlet::self()->setAppStyleSheet(appSheetBefore);
        });
        commandLine()->clear();

        serverSaysEcho(TN_WILL);
        QTRY_VERIFY2(passwordBox(), "WILL ECHO opened no password box");
        QVERIFY2(!passwordBox()->styleSheet().isEmpty(), "without a script's sheet the password box did not take the command line's colours");
        mudlet::self()->setAppStyleSheet(qsl("QLineEdit { background-color: rgb(1, 2, 3); }"));
        QVERIFY2(passwordBox()->styleSheet().isEmpty(), "the open password box kept a sheet of its own over a script's sheet set after it opened");
        mudlet::self()->setAppStyleSheet(appSheetBefore);
        QVERIFY2(!passwordBox()->styleSheet().isEmpty(), "the open password box did not take the command line's colours back once the script's sheet went");
    }

    void test_aProfileSheetNamingLineEditsTakesThePasswordBox()
    {
        const auto restore = qScopeGuard([this]() {
            closePasswordBox();
            runLua(qsl("setProfileStyleSheet('')"));
        });
        commandLine()->clear();

        runLua(qsl("setProfileStyleSheet([[QLineEdit { background-color: rgb(1, 2, 3); }]])"));
        serverSaysEcho(TN_WILL);
        QTRY_VERIFY2(passwordBox(), "WILL ECHO opened no password box");
        QVERIFY2(passwordBox()->styleSheet().isEmpty(), "the password box set a sheet of its own over a profile sheet naming QLineEdit");
        runLua(qsl("setProfileStyleSheet('')"));
        QVERIFY2(!passwordBox()->styleSheet().isEmpty(), "the open password box did not take the command line's colours once the profile sheet went");
        runLua(qsl("setProfileStyleSheet([[QLineEdit { background-color: rgb(1, 2, 3); }]])"));
        QVERIFY2(passwordBox()->styleSheet().isEmpty(), "the open password box kept a sheet of its own over a profile sheet set after it opened");
    }

    // As when a script moves the command line, the box with it, into a user window it has styled
    void test_aPasswordBoxMovedUnderASheetNamingLineEditsTakesIt()
    {
        commandLine()->clear();
        serverSaysEcho(TN_WILL);
        QTRY_VERIFY2(passwordBox(), "WILL ECHO opened no password box");
        QPointer<TPasswordEntry> pBox = passwordBox();
        QPointer<QWidget> pHomeParent = pBox->parentWidget();
        auto* pStyledWindow = new QWidget(mpHost->mainConsoleView());
        pStyledWindow->setStyleSheet(qsl("QLineEdit { background-color: rgb(1, 2, 3); }"));
        const auto restore = qScopeGuard([this, pBox, pHomeParent, pStyledWindow]() {
            if (pBox && pHomeParent) {
                pBox->setParent(pHomeParent);
                pBox->show();
            }
            delete pStyledWindow;
            closePasswordBox();
        });

        pBox->setParent(pStyledWindow);
        QVERIFY2(pBox->styleSheet().isEmpty(), "the password box set a sheet of its own over the sheet of the window it was moved into");
        pBox->setParent(pHomeParent);
        QVERIFY2(!pBox->styleSheet().isEmpty(), "the password box did not take the command line's colours back on returning to the foot");
    }

    // A script's text box takes the line's colours, and its hint is readable on them in both appearances, including
    // after the appearance changes under a box already made
    void test_aTextBoxsHintReads()
    {
        const QColor foregroundBefore = mpHost->mCommandLineFgColor;
        const QColor backgroundBefore = mpHost->mCommandLineBgColor;
        QStringList made;
        const auto restore = qScopeGuard([this, &made, foregroundBefore, backgroundBefore]() {
            for (const QString& name : made) {
                runLua(qsl("deleteTextEdit([[%1]])").arg(name));
            }
            mudlet::self()->setAppearance(enums::Appearance::systemSetting);
            applyColors(foregroundBefore, backgroundBefore);
        });
        const auto makeTextBox = [this, &made]() -> TTextBox* {
            const QString name = qsl("hintProbeTextEdit%1").arg(made.size());
            made.append(name);
            runLua(qsl("createTextEdit([[%1]], 10, 10, 300, 80)\nsetTextEditPlaceholder([[%1]], [[type a note here]])").arg(name));
            QTest::qWait(50ms);
            return mpHost->mainConsoleView()->textBoxWidget(name);
        };

        mudlet::self()->setAppearance(enums::Appearance::light);
        applyColors(Qt::darkGray, Qt::black);
        TTextBox* pKept = makeTextBox();
        QVERIFY(pKept);

        for (const auto appearance : {enums::Appearance::light, enums::Appearance::dark}) {
            mudlet::self()->setAppearance(appearance);
            QTest::qWait(50ms);
            QString failure = unreadableHint(pKept, pKept->viewport(), Qt::black, pKept->viewport()->width());
            QVERIFY2(failure.isEmpty(), qPrintable(qsl("a box made before the change, %1 appearance: %2").arg(appearanceName(appearance), failure)));

            for (const auto& [foreground, background] : hintPairs()) {
                applyColors(foreground, background);
                TTextBox* pBox = makeTextBox();
                QVERIFY(pBox);
                failure = unreadableHint(pBox, pBox->viewport(), background, pBox->viewport()->width());
                QVERIFY2(failure.isEmpty(), qPrintable(qsl("%1 appearance: %2").arg(appearanceName(appearance), failure)));
            }
        }
    }

    void test_aliasTintFollowsNewColors()
    {
        mpHost->mHighlightAliasesInInput = true;
        runLua(qsl("tintProbeAlias = tempAlias([[^look]], [[]])"));
        applyColors(Qt::white, QColor(20, 20, 20));
        commandLine()->setPlainText(qsl("look"));
        QTest::qWait(50ms);
        QCOMPARE(commandLine()->extraSelections().size(), 1);
        const QColor darkTint = commandLine()->extraSelections().first().format.background().color();

        applyColors(Qt::black, QColor(240, 240, 240));
        QFocusEvent focusIn(QEvent::FocusIn);
        QApplication::sendEvent(commandLine(), &focusIn);
        QTest::qWait(50ms);
        QCOMPARE(commandLine()->extraSelections().size(), 1);
        QVERIFY(commandLine()->extraSelections().first().format.background().color() != darkTint);

        commandLine()->clear();
        runLua(qsl("killAlias(tintProbeAlias)"));
    }
};

#include "CommandLineColorTest.moc"
MUDLET_GROUPED_TEST_MAIN(CommandLineColorTest)

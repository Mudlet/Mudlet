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

/*
 * Tests for OSC (Operating System Command) escape sequence handling.
 *
 * Uses loopbackTest() to inject data directly into the telnet processing
 * pipeline, avoiding per-test TCP connections and profile creation.
 * Mudlet is started once in initTestCase and reused across all tests.
 *
 * Run with: ctest -R TOscTest -V
 */

#include <QFileInfo>
#include <QKeyEvent>
#include <QMenu>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <chrono>

#include "LuaLiteral.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TAccessibleTextEdit.h"
#include "TCommandLine.h"
#include "THyperlinkSelectionManager.h"
#include "THyperlinkStyling.h"
#include "THyperlinkVisibilityManager.h"
#include "TLinkStore.h"
#include "TConsoleModel.h"
#include "TMainConsole.h"
#include "TMarkdown.h"
#include "TCaretNavigation.h"
#include "TTextEdit.h"
#include "TUiTour.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class TOscTest : public QObject {
  Q_OBJECT

private:
  QTemporaryDir mConfigDir;
  QByteArray mSavedXdg;
  TelnetServerStub *mpServer = nullptr;
  Host *mpHost = nullptr;
  const QString mHostname = "OSC-Test-Host";
  QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
  const QString mLocalhost = "localhost";

  // Injects raw telnet data into the processing pipeline via loopback and
  // waits for the buffer to process it.
  void injectData(const QString &message) {
    QByteArray data = (message + qsl("\r\n")).toUtf8();
    mpHost->mTelnet.loopbackTest(data);
    QTest::qWait(50ms);
  }

  static QString connects(const QString &address) {
    return qsl("connectFromGameLink(%1)").arg(LuaLiteral::quote(address));
  }

  // Scans backward through the buffer to find the first hyperlink and returns
  // its command list from the link store.
  QStringList findFirstLinkCommands() {
    if (!mpHost || !mpHost->mainConsoleView()) {
      return {};
    }
    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    if (linkId <= 0) {
      return {};
    }
    return console->getLinkStore().getLinksConst(linkId);
  }

  // Scans backward through the buffer to find the first hyperlink and returns
  // its HyperlinkStyling from the link store.
  Mudlet::HyperlinkStyling findFirstLinkStyling() {
    if (!mpHost || !mpHost->mainConsoleView()) {
      return {};
    }
    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    if (linkId <= 0) {
      return {};
    }
    return console->getLinkStore().getStyling(linkId);
  }

  // Builds an OSC 8 hyperlink message with optional JSON config in the URL.
  // The config is appended as a ?config= query parameter.
  QString buildOsc8WithConfig(const QString &baseUrl, const QString &linkText,
                              const QString &jsonConfig) {
    QString url = baseUrl;
    if (!jsonConfig.isEmpty()) {
      url += qsl("?config=") + jsonConfig;
    }
    return qsl("\x1b]8;;") + url + qsl("\x1b\\") + linkText +
           qsl("\x1b]8;;\x1b\\");
  }

  // Scans forward through the buffer to find the first hyperlink and returns
  // its (line, column) position, or std::nullopt if none found.
  std::optional<std::pair<int, int>> findFirstLinkPosition() {
    if (!mpHost || !mpHost->mainConsoleView()) {
      return std::nullopt;
    }
    TMainConsole *console = mpHost->mainConsoleView();
    for (int line = 0; line <= console->buffer.getLastLineNumber(); ++line) {
      for (int col = 0; col < console->buffer.line(line).length(); ++col) {
        if (console->buffer.getLinkIndexAt(line, col) > 0) {
          return std::pair{line, col};
        }
      }
    }
    return std::nullopt;
  }

  // Scans forward through the buffer to find the first hyperlink and returns
  // its (line, column, linkId), or std::nullopt if none found.
  std::optional<std::tuple<int, int, int>> findFirstLinkPositionWithId() {
    if (!mpHost || !mpHost->mainConsoleView()) {
      return std::nullopt;
    }
    TMainConsole *console = mpHost->mainConsoleView();
    for (int line = 0; line <= console->buffer.getLastLineNumber(); ++line) {
      for (int col = 0; col < console->buffer.line(line).length(); ++col) {
        int lid = console->buffer.getLinkIndexAt(line, col);
        if (lid > 0) {
          return std::tuple{line, col, lid};
        }
      }
    }
    return std::nullopt;
  }

  // Scans forward through the buffer to find the nth distinct hyperlink
  // (1-based) and returns its (line, column, linkId), or std::nullopt.
  std::optional<std::tuple<int, int, int>> findNthDistinctLinkPosition(int n) {
    if (!mpHost || !mpHost->mainConsoleView()) {
      return std::nullopt;
    }
    TMainConsole *console = mpHost->mainConsoleView();
    QSet<int> seenIds;
    for (int line = 0; line <= console->buffer.getLastLineNumber(); ++line) {
      for (int col = 0; col < console->buffer.line(line).length(); ++col) {
        int lid = console->buffer.getLinkIndexAt(line, col);
        if (lid > 0 && !seenIds.contains(lid)) {
          seenIds.insert(lid);
          if (seenIds.size() == n) {
            return std::tuple{line, col, lid};
          }
        }
      }
    }
    return std::nullopt;
  }

  // Joins all buffer lines into one string.
  QString allBufferText() {
    TMainConsole *console = mpHost->mainConsoleView();
    QString allText;
    for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
      allText += console->buffer.line(i);
    }
    return allText;
  }

  int lineStartingWith(const QString &start) {
    TMainConsole *console = mpHost->mainConsoleView();
    for (int i = console->buffer.getLastLineNumber(); i >= 0; --i) {
      if (console->buffer.line(i).startsWith(start)) {
        return i;
      }
    }
    return -1;
  }

  void feedFromServer(const QString &data) {
    std::string bytes{data.toStdString()};
    mpHost->printOnDisplay(bytes, true);
  }

  // Holds the next line back for joining, as a game that wraps its own output
  // at 80 columns would have it: prose that ends within reach of the column.
  void undoServerWrap() {
    mpHost->mUndoServerWrap = true;
    mpHost->mUndoServerWrapWidth = 80;
  }

  // As specialForceMXPProcessorOn has it once connected; cleanup() undoes it
  void forceMxpOn() {
    mpHost->setForceMXPProcessorOn(true);
    mpHost->mMxpProcessor.enable();
    mpHost->mMxpProcessor.setMode(MXP_MODE_CODE_LOCK_SECURE);
  }

private slots:
  // Start mudlet and create a profile once for all tests.
  void initTestCase() {
    if (portableMarkerPresent()) {
      QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, "
            "so the config dir cannot be redirected");
    }

    // A config root of this process's own. Sharing the developer's
    // ~/.config/mudlet means sharing a profile list, so a second copy of this
    // test running at the same time is told the name it types is already in
    // use and never gets an enabled Connect button. Since #9712 the opt-in
    // that makes setupConfig() adopt a directory is
    // $XDG_CONFIG_HOME/mudlet/profiles, not the mudlet directory alone.
    QVERIFY(mConfigDir.isValid());
    QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
    mSavedXdg = qgetenv("XDG_CONFIG_HOME");
    qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

    mpServer = new TelnetServerStub(qApp);
    mpServer->start(mLocalhost, 0); // ephemeral OS-assigned port avoids collisions across concurrent test runs
    QVERIFY2(mpServer->isListening(),
             "TelnetServerStub failed to bind a loopback port");
    mPort = QString::number(mpServer->serverPort());
    mudlet::start();
    mudlet::self()->setupConfig();
    QCOMPARE(MudletApp::getMudletPath(enums::mainPath),
             qsl("%1/mudlet").arg(mConfigDir.path()));
    // A config dir of this test's own reads as a brand new installation, so the
    // first-run interface tour would open over the profile a second after it
    // loads and take the window's keyboard with it - the link navigation keys
    // below would reach the tour rather than the console. Written before
    // init(), which is what stamps an untouched config as a first launch: a
    // settings file that already holds something is how mudletUsedBefore()
    // recognises an existing player, which keeps the rest of the first-run
    // interface away as well.
    TUiTour::rememberShown();
    mudlet::self()->takeOwnershipOfInstanceCoordinator(
        std::make_unique<MudletInstanceCoordinator>(
            "MudletInstanceCoordinator"));
    mudlet::self()->init();
    mudlet::self()->setStorePasswordsSecurely(false);
    QVERIFY2(mudlet::self()->experiencedMudletPlayer(),
             "the first-run UI would open over these tests and take the "
             "window's keyboard");

    const QString path =
        MudletApp::getMudletPath(enums::profileHomePath, mHostname);
    QDir(path).removeRecursively();

    mpHost = TestProfile::create(mHostname, mLocalhost, mPort);
    QVERIFY2(mpHost, "Could not create the test profile - see the warning above "
                     "for the step that timed out.");

    QSignalSpy spy2(&(mpHost->mTelnet), &cTelnet::signal_connected);
    if (!spy2.wait(5s)) {
      QFAIL("Could not connect with the host.");
    }
  }

  // Clear buffer and link state before each test for isolation.
  void init() {
    QVERIFY(mpHost);
    QVERIFY(mpHost->mainConsoleView());
    mpHost->mainConsoleView()->buffer.clear();
  }

  void cleanup() {
    if (mpHost && mpHost->mUndoServerWrap) {
      // A blank line is never a continuation, so it commits anything still
      // held back rather than leaving it to be joined onto the next test's text
      feedFromServer(qsl("\n"));
      mpHost->mUndoServerWrap = false;
    }
    if (mpHost && mpHost->getForceMXPProcessorOn()) {
      mpHost->setForceMXPProcessorOn(false);
      mpHost->mMxpProcessor.disable();
    }
  }

  // Data-driven test: verifies text after various OSC sequences is displayed
  // correctly (not swallowed by the parser).
  void test_OscTextDisplay_data() {
    QTest::addColumn<QString>("message");
    QTest::addColumn<QString>("expectedText");
    // BEL-terminated OSC 8 splits link text across buffer lines in loopback
    // mode, so exact match on the joined text isn't possible - use contains.
    QTest::addColumn<bool>("exactMatch");

    QTest::newRow("BEL-terminated OSC 2 (window title)")
        << QString("\x1b]2;Window Title\x07Hello World") << qsl("Hello World")
        << true;
    QTest::newRow("ST-terminated OSC P (color redefine)")
        << QString("\x1b]P0FF0000\x1b\\Hello") << qsl("Hello") << true;
    QTest::newRow("BEL-terminated OSC 8 (hyperlink)")
        << QString(
               "\x1b]8;;http://example.com\x07Link Text\x1b]8;;\x07 After Link")
        << qsl("Link Text After Link") << false;
    QTest::newRow("BEL-terminated OSC P")
        << QString("\x1b]P0FF0000\x07Hello") << qsl("Hello") << true;
    QTest::newRow("empty OSC sequence")
        << QString("\x1b]\x07Normal text") << qsl("Normal text") << true;
    QTest::newRow("stray ESC c then literal bracket text")
        << QString("\x1b"
                   "c[literal] text")
        << qsl("[literal] text") << true;
    QTest::newRow("OSC exceeds length limit")
        << QString("\x1b]2;") + QString(5000, 'A') + QString("\x07Normal text")
        << qsl("Normal text") << true;
  }

  void test_OscTextDisplay() {
    QFETCH(QString, message);
    QFETCH(QString, expectedText);
    QFETCH(bool, exactMatch);

    injectData(message);

    // Join all buffer lines since cursor position varies with loopback.
    TMainConsole *console = mpHost->mainConsoleView();
    QString allText;
    for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
      allText += console->buffer.line(i);
    }
    if (exactMatch) {
      QCOMPARE(allText.trimmed(), expectedText);
    } else {
      QVERIFY2(allText.contains(expectedText),
               qPrintable(qsl("Expected buffer to contain '%1' but got '%2'")
                              .arg(expectedText, allText)));
    }
  }

  // =====================================================================
  // Split sequence / interleaved local feed tests
  // =====================================================================

  // A CSI/OSC sequence split across two server packets must still parse when
  // locally generated text (a feedTriggers() call, an MMCP chat message)
  // arrives in between: the local feed runs through the same parser and must
  // not consume or clear the pending ESC latch of the server stream.
  void test_SplitSequenceSurvivesInterleavedLocalFeed_data() {
    QTest::addColumn<QString>("secondPacket");
    QTest::addColumn<QString>("mustNotContain");

    QTest::newRow("split CSI") << qsl("[32mAfter\n") << qsl("[32mAfter");
    QTest::newRow("split OSC")
        << qsl("]2;Window Title\x07"
               "After\n")
        << qsl("]2;Window Title");
  }

  void test_SplitSequenceSurvivesInterleavedLocalFeed() {
    QFETCH(QString, secondPacket);
    QFETCH(QString, mustNotContain);

    // First server packet ends in a bare ESC...
    std::string part1{"Before\n\x1b"};
    mpHost->printOnDisplay(part1, true);
    // ...then locally generated text arrives in between...
    std::string localText{"local tick\n"};
    mpHost->printOnDisplay(localText, false);
    // ...then the server packet with the rest of the sequence:
    std::string part2{secondPacket.toStdString()};
    mpHost->printOnDisplay(part2, true);

    const QString allText = allBufferText();
    QVERIFY2(!allText.contains(mustNotContain),
             qPrintable(qsl("Sequence fragment '%1' leaked into display: '%2'")
                            .arg(mustNotContain, allText)));
    QVERIFY2(allText.contains(qsl("After")),
             qPrintable(
                 qsl("Text after the split sequence went missing from: '%1'")
                     .arg(allText)));
    QVERIFY2(allText.contains(qsl("local tick")),
             qPrintable(qsl("Locally fed text went missing from: '%1'")
                            .arg(allText)));
  }

  // A private/reserved CSI ("CSI ?25l" and friends) split across two server
  // packets must survive the boundary. The branch that discards such a sequence
  // has to sit BELOW the incomplete-packet check: above it, the first packet's
  // "?25" is consumed on its own and the trailing "l" is left to print as text.
  // CSISPLIT1 in TBufferOSC_spec.lua covers the same split between two local
  // feeds; this covers the Game Server channel.
  void test_SplitPrivateCsiSurvivesThePacketBoundary() {
    std::string part1{"PRIVSPLIT(\x1b[?25"};
    mpHost->printOnDisplay(part1, true);
    std::string part2{"l)PRIVSPLIT\n"};
    mpHost->printOnDisplay(part2, true);

    const QString allText = allBufferText();
    QVERIFY2(allText.contains(qsl("PRIVSPLIT()PRIVSPLIT")),
             qPrintable(qsl("A private CSI split across two packets did not survive the boundary: '%1'")
                            .arg(allText)));
  }

  // The don't-decode-this-payload flag set by a DCS/SOS/PM/APC introducer
  // (mGotString) is carry-over parser state just like mGotOSC and must swap
  // with the rest of it around a local feed. If it leaks: a complete OSC in
  // the local feed is consumed but silently not decoded, and the server's DCS
  // payload is wrongly decoded as an OSC when its terminator arrives.
  void test_SplitDcsStringStateDoesNotLeakAcrossChannels() {
    const bool savedMayRedefine = mpHost->getMayRedefineColors();
    mpHost->setMayRedefineColors(true);
    const QColor savedRed = mpHost->mRed;
    const QColor savedGreen = mpHost->mGreen;

    // First server packet ends inside a DCS (ESC P) with no terminator; its
    // payload is shaped like an OSC colour redefinition for ANSI colour 2 so
    // that wrongly feeding it to the OSC decoder is observable:
    std::string part1{"Before\n\x1bPP2665544"};
    mpHost->printOnDisplay(part1, true);

    // Interleaved local feed carrying a complete OSC colour redefinition for
    // ANSI colour 1 that must be decoded:
    std::string localText{"\x1b]P1223344\x07local tick\n"};
    mpHost->printOnDisplay(localText, false);

    // The server DCS terminator arrives; the payload must be consumed
    // without being decoded:
    std::string part2{"\x07"
                      "After\n"};
    mpHost->printOnDisplay(part2, true);

    const QColor redAfter = mpHost->mRed;
    const QColor greenAfter = mpHost->mGreen;
    const QString allText = allBufferText();

    // Restore profile colour state before asserting so a failure does not
    // poison later tests:
    mpHost->mRed = savedRed;
    mpHost->mGreen = savedGreen;
    mpHost->setMayRedefineColors(savedMayRedefine);

    QVERIFY2(allText.contains(qsl("After")),
             qPrintable(
                 qsl("Text after the split sequence went missing from: '%1'")
                     .arg(allText)));
    QVERIFY2(allText.contains(qsl("local tick")),
             qPrintable(qsl("Locally fed text went missing from: '%1'")
                            .arg(allText)));
    QVERIFY2(!allText.contains(qsl("P2665544")),
             qPrintable(qsl("DCS payload leaked into display: '%1'")
                            .arg(allText)));
    QVERIFY2(redAfter == QColor(0x22, 0x33, 0x44),
             qPrintable(qsl("Complete OSC inside the local feed was not "
                            "decoded: expected colour 1 to become #223344 "
                            "but it is %1")
                            .arg(redAfter.name())));
    QVERIFY2(greenAfter == savedGreen,
             qPrintable(qsl("Server DCS payload was wrongly fed to the OSC "
                            "decoder: colour 2 changed to %1")
                            .arg(greenAfter.name())));
  }

  // =====================================================================
  // OSC 8 Hyperlink URL Parameter Tests
  // =====================================================================

  // Data-driven test: verifies OSC 8 URL query parameter handling - reserved
  // params (config, preset) are stripped while user params are preserved.
  void test_Osc8UrlParams_data() {
    QTest::addColumn<QString>("message");
    QTest::addColumn<QStringList>("mustContain");
    QTest::addColumn<QStringList>("mustNotContain");

    QTest::newRow("preserves web URL query params")
        << qsl("\x1b]8;;https://example.com/"
               "?id=42&lang=en\x1b\\Link\x1b]8;;\x1b\\")
        << QStringList{"id=42&lang=en"} << QStringList{};
    QTest::newRow("strips config param")
        << qsl("\x1b]8;;https://example.com/"
               "?config=%7B%22style%22%3A%7B%22color%22%3A%22red%22%7D%"
               "7D\x1b\\Styled\x1b]8;;\x1b\\")
        << QStringList{} << QStringList{"config="};
    QTest::newRow("strips preset, preserves other params")
        << qsl("\x1b]8;;https://example.com/"
               "?page=1&preset=danger\x1b\\Link\x1b]8;;\x1b\\")
        << QStringList{"page=1"} << QStringList{"preset="};
    QTest::newRow("strips preset with encoded equals")
        << qsl("\x1b]8;;https://example.com/"
               "?preset%3Ddefault&page=1\x1b\\Link\x1b]8;;\x1b\\")
        << QStringList{"page=1"} << QStringList{"preset%3D"};
    QTest::newRow("strips config with encoded equals (lowercase)")
        << qsl("\x1b]8;;https://example.com/"
               "?config%3dvalue&foo=bar\x1b\\Link\x1b]8;;\x1b\\")
        << QStringList{"foo=bar"} << QStringList{"config%3d"};
    QTest::newRow("preserves percent-encoded reserved names")
        << qsl("\x1b]8;;https://example.com/"
               "?%63%6F%6E%66%69%67=value\x1b\\Link\x1b]8;;\x1b\\")
        << QStringList{"%63%6F%6E%66%69%67=value"} << QStringList{};
    QTest::newRow("keeps a valueless config name")
        << qsl("\x1b]8;;https://example.com/"
               "?config&id=42\x1b\\Link\x1b]8;;\x1b\\")
        << QStringList{"?config&id=42"} << QStringList{};
    QTest::newRow("keeps a valueless preset name")
        << qsl("\x1b]8;;https://example.com/"
               "?preset&page=1\x1b\\Link\x1b]8;;\x1b\\")
        << QStringList{"?preset&page=1"} << QStringList{};
    QTest::newRow("unterminated config keeps later params")
        << qsl("\x1b]8;;https://example.com/"
               "?config={\"a\":\"x&id=42\x1b\\Link\x1b]8;;\x1b\\")
        << QStringList{"id=42"} << QStringList{"config="};
    QTest::newRow("send URL strips all query params")
        << qsl("\x1b]8;;send:attack?config=%7B%22style%22%3A%7B%22color%22%3A%"
               "22red%22%7D%7D\x1b\\Attack\x1b]8;;\x1b\\")
        << QStringList{"attack"} << QStringList{"config="};
  }

  void test_Osc8UrlParams() {
    QFETCH(QString, message);
    QFETCH(QStringList, mustContain);
    QFETCH(QStringList, mustNotContain);

    injectData(message);

    QStringList commands = findFirstLinkCommands();
    QVERIFY2(!commands.isEmpty(), "No hyperlink found in buffer");
    for (const auto &expected : mustContain) {
      QVERIFY2(
          commands.first().contains(expected),
          qPrintable(
              qsl("Expected '%1' in: %2").arg(expected, commands.first())));
    }
    for (const auto &forbidden : mustNotContain) {
      QVERIFY2(!commands.first().contains(forbidden),
               qPrintable(qsl("Did not expect '%1' in: %2")
                              .arg(forbidden, commands.first())));
    }
  }

  // A percent-encoded reserved parameter name is ordinary URL data, not OSC 8
  // styling - that is the escape servers are told to use to put a literal
  // "config" or "preset" parameter in a web URL. The styling parser has to agree
  // with the URL-stripping path above, which already keeps the encoded name.
  void test_Osc8UrlParams_EncodedReservedNameIsNotStyling() {
    const QString encodedConfigName = qsl("%63%6F%6E%66%69%67");
    injectData(qsl("\x1b]8;;https://example.com/?") + encodedConfigName +
               qsl("=%7B%22tooltip%22%3A%22URL-DATA%22%2C%22style%22%3A%7B%"
                   "22color%22%3A%22red%22%7D%7D\x1b\\Encoded\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    // Had the encoded name been consumed as styling, the hint would be the
    // config's tooltip ("URL-DATA") instead of the URL Mudlet is about to open
    const QString tooltip = console->buffer.getLinkTooltip(linkId);
    QCOMPARE(tooltip, qsl("Open browser to: https://example.com/?") +
                          encodedConfigName +
                          qsl("=%7B%22tooltip%22%3A%22URL-DATA%22%2C%22style%"
                              "22%3A%7B%22color%22%3A%22red%22%7D%7D"));
    QVERIFY2(!console->getLinkStore().getStyling(linkId).hasCustomStyling,
             "Encoded 'config' must not apply custom link styling");

    const QStringList commands = console->getLinkStore().getLinksConst(linkId);
    QVERIFY2(!commands.isEmpty(), "Expected a command for the link");
    QVERIFY2(commands.first().contains(encodedConfigName),
             qPrintable(qsl("Expected the encoded parameter to survive into the "
                            "opened URL: %1")
                            .arg(commands.first())));
  }

  // Each row drives the split down a different path: a percent-encoded value
  // bounded by the next '&', a reserved key that is not the first parameter, a
  // raw-JSON value, one carrying an unencoded '&' inside a string, and the
  // '%3D' separator.
  void test_Osc8ReservedParamShapes_data() {
    QTest::addColumn<QString>("query");
    QTest::addColumn<QString>("expectedTooltip");
    QTest::addColumn<QString>("mustRemainInUrl");

    QTest::newRow("encoded config bounded by a later param")
        << qsl("?config=%7B%22tooltip%22%3A%22Encoded%20config%22%7D&page=1")
        << qsl("Encoded config") << qsl("page=1");
    QTest::newRow("encoded config after another param")
        << qsl("?page=1&config=%7B%22tooltip%22%3A%22Later%20config%22%7D")
        << qsl("Later config") << qsl("page=1");
    QTest::newRow("raw JSON config after another param")
        << qsl("?page=1&config={\"tooltip\":\"Raw later\"}")
        << qsl("Raw later") << qsl("page=1");
    QTest::newRow("raw JSON config with an unencoded ampersand inside a string")
        << qsl("?config={\"tooltip\":\"Tea & Cake\"}") << qsl("Tea & Cake")
        << QString();
    QTest::newRow("encoded separator")
        << qsl("?config%3D%7B%22tooltip%22%3A%22Encoded%20separator%22%7D")
        << qsl("Encoded separator") << QString();
  }

  void test_Osc8ReservedParamShapes() {
    QFETCH(QString, query);
    QFETCH(QString, expectedTooltip);
    QFETCH(QString, mustRemainInUrl);

    injectData(qsl("\x1b]8;;https://example.com/") + query +
               qsl("\x1b\\Link\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    QCOMPARE(console->buffer.getLinkTooltip(linkId), expectedTooltip);

    if (!mustRemainInUrl.isEmpty()) {
      const QStringList commands = console->getLinkStore().getLinksConst(linkId);
      QVERIFY2(!commands.isEmpty(), "Expected a command for the link");
      QVERIFY2(commands.first().contains(mustRemainInUrl),
               qPrintable(qsl("Expected '%1' to survive into the opened URL: %2")
                              .arg(mustRemainInUrl, commands.first())));
    }
  }

  // A config value sent as unencoded JSON can carry '&' inside its strings, so
  // the whole parameter has to be stripped out of the URL Mudlet opens - not
  // just the part before the first '&', which leaves a JSON fragment behind.
  void test_Osc8UnencodedAmpersandInConfigLeavesUrlIntact_data() {
    QTest::addColumn<QString>("query");
    QTest::addColumn<QString>("expectedUrl");
    QTest::addColumn<QString>("expectedTooltip");

    QTest::newRow("config with a raw ampersand, trailing param")
        << qsl("?config={\"tooltip\":\"A & B\"}&id=42")
        << qsl("https://example.com/?id=42") << qsl("A & B");
    QTest::newRow("config with a raw ampersand, no other param")
        << qsl("?config={\"tooltip\":\"A & B\"}") << qsl("https://example.com/")
        << qsl("A & B");
    QTest::newRow("config with a raw ampersand, preceding param")
        << qsl("?id=42&config={\"tooltip\":\"A & B\"}")
        << qsl("https://example.com/?id=42") << qsl("A & B");
    QTest::newRow("config with two raw ampersands")
        << qsl("?config={\"tooltip\":\"A & B & C\"}&id=42")
        << qsl("https://example.com/?id=42") << qsl("A & B & C");
    // A server may encode part of the object and leave the rest raw, so the
    // braces bounding it can arrive as %7B/%7D while an '&' inside stays literal
    QTest::newRow("half-encoded config with a raw ampersand")
        << qsl("?config=%7B%22tooltip%22%3A%22A & B%22%7D&id=42")
        << qsl("https://example.com/?id=42") << qsl("A & B");
    QTest::newRow("half-encoded config, no other param")
        << qsl("?config=%7B%22tooltip%22%3A%22A & B%22%7D")
        << qsl("https://example.com/") << qsl("A & B");
    // JSON allows whitespace before the object, and the parser accepts it, so
    // a value that opens with it is still a config - and since decodeOSC()
    // strips a reserved parameter on its key alone, refusing it here would
    // take the styling out of the link and the parameter off the URL both
    QTest::newRow("config with a leading space")
        << qsl("?config= {\"tooltip\":\"A & B\"}&id=42")
        << qsl("https://example.com/?id=42") << qsl("A & B");
    QTest::newRow("config with a percent-encoded leading space")
        << qsl("?config=%20%7B%22tooltip%22%3A%22A & B%22%7D&id=42")
        << qsl("https://example.com/?id=42") << qsl("A & B");
  }

  void test_Osc8UnencodedAmpersandInConfigLeavesUrlIntact() {
    QFETCH(QString, query);
    QFETCH(QString, expectedUrl);
    QFETCH(QString, expectedTooltip);

    injectData(qsl("\x1b]8;;https://example.com/") + query +
               qsl("\x1b\\Link\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    const QStringList commands = console->getLinkStore().getLinksConst(linkId);
    QVERIFY2(!commands.isEmpty(), "Expected a command for the link");
    // Compared in full rather than with contains(): the leak this guards against
    // appends to the URL, so for the row that expects no query at all the
    // corrupted URL still starts with the expected one. Quoting the expectation
    // through LuaLiteral means the assertion tracks the command's Lua wrapper
    // instead of hard-coding it.
    QCOMPARE(commands.first(),
             qsl("openUrl(%1)").arg(LuaLiteral::quote(expectedUrl)));
    // the config itself must still have been consumed as styling
    QCOMPARE(console->buffer.getLinkTooltip(linkId), expectedTooltip);
  }

  // Items without send: or prompt: that are not web or mail links go to the
  // game verbatim, since games may use bare commands that parse as URIs.
  void test_Osc8MenuItemCommand_data() {
    QTest::addColumn<QString>("item");
    QTest::addColumn<QString>("expectedCommand");

    const auto opens = [](const QString &url) {
      return qsl("openUrl(%1)").arg(LuaLiteral::quote(url));
    };
    const auto sends = [](const QString &command) {
      return qsl("send(%1, false)").arg(LuaLiteral::quote(command));
    };

    QTest::newRow("a mailto with a field hidden in its address")
        << qsl("mailto:x%253Fattachment=/etc/hostname%2526@b.com")
        << sends(qsl("mailto:x%3Fattachment=/etc/hostname%26@b.com"));
    QTest::newRow("https") << qsl("https://wiki.mudlet.org/w/Main_Page")
                           << opens(qsl("https://wiki.mudlet.org/w/Main_Page"));
    QTest::newRow("http") << qsl("http://example.com/")
                          << opens(qsl("http://example.com/"));
    QTest::newRow("ftp") << qsl("ftp://files.example.com/pub/")
                         << opens(qsl("ftp://files.example.com/pub/"));
    QTest::newRow("scheme in capitals")
        << qsl("HTTPS://example.com/") << opens(qsl("HTTPS://example.com/"));
    QTest::newRow("query kept as sent")
        << qsl("https://example.com/search?q=dragons")
        << opens(qsl("https://example.com/search?q=dragons"));
    QTest::newRow("send") << qsl("send:look") << sends(qsl("look"));
    QTest::newRow("bare command") << qsl("flee") << sends(qsl("flee"));
    QTest::newRow("file is not opened")
        << qsl("file:///etc/passwd") << sends(qsl("file:///etc/passwd"));
    QTest::newRow("mailto")
        << qsl("mailto:someone@example.com?subject=Hello")
        << opens(qsl("mailto:someone@example.com?subject=Hello"));
    QTest::newRow("mailto keeps only its message fields")
        << qsl("mailto:someone@example.com?subject=Hello&attach=/etc/hostname")
        << opens(qsl("mailto:someone@example.com?subject=Hello"));
    QTest::newRow("other scheme sent verbatim")
        << qsl("steam://run/1") << sends(qsl("steam://run/1"));
  }

  void test_Osc8MenuItemCommand() {
    QFETCH(QString, item);
    QFETCH(QString, expectedCommand);

    injectData(qsl("\x1b]8;;send:look?config={\"menu\":[{\"Item\":\"") + item +
               qsl("\"}]}\x1b\\Link\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    const QStringList commands = console->getLinkStore().getLinksConst(linkId);
    QCOMPARE(commands.size(), 1);
    QCOMPARE(commands.first(), expectedCommand);
    // the menu reads its labels after the tooltip, so a missing one shifts
    // every label onto the wrong command
    const QStringList hints = console->getLinkStore().getHintsConst(linkId);
    QCOMPARE(hints.size(), 2);
    QCOMPARE(hints.last(), qsl("Item"));
  }

  // Activating a link in a selection group runs the menu item the player
  // picked; only a link without a menu has its own command rebuilt to carry
  // the new selected state.
  void test_Osc8SelectionGroupActivationCommand_data() {
    QTest::addColumn<QString>("url");
    QTest::addColumn<QString>("expectedCommand");

    const QString selection =
        qsl("\"selection\":{\"group\":\"%1\",\"value\":\"v\"}");
    const auto sends = [](const QString &command) {
      return qsl("send(%1, false)").arg(LuaLiteral::quote(command));
    };

    QTest::newRow("no menu")
        << qsl("send:look?config={%1}").arg(selection.arg(qsl("noMenu")))
        << sends(qsl("look?selected=true"));
    QTest::newRow("one-item menu")
        << qsl("send:look?config={\"menu\":[{\"Attack\":\"send:attack\"}],%1}")
               .arg(selection.arg(qsl("oneItem")))
        << sends(qsl("attack"));
    QTest::newRow("one-item menu with a web link")
        << qsl("send:look?config={\"menu\":[{\"Wiki\":\"https://wiki.mudlet.org/\"}],%1}")
               .arg(selection.arg(qsl("oneWebItem")))
        << qsl("openUrl(%1)").arg(LuaLiteral::quote(qsl("https://wiki.mudlet.org/")));
    QTest::newRow("two-item menu")
        << qsl("send:look?config={\"menu\":[{\"Attack\":\"send:attack\"},{\"Flee\":\"send:flee\"}],%1}")
               .arg(selection.arg(qsl("twoItems")))
        << sends(qsl("attack"));
  }

  void test_Osc8SelectionGroupActivationCommand() {
    QFETCH(QString, url);
    QFETCH(QString, expectedCommand);

    injectData(qsl("\x1b]8;;") + url + qsl("\x1b\\Link\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    const Mudlet::HyperlinkStyling styling =
        console->getLinkStore().getStyling(linkId);
    QVERIFY(styling.selection.hasSelectionSettings);

    const QStringList commands = console->getLinkStore().getLinksConst(linkId);
    QVERIFY(!commands.isEmpty());
    QString command = commands.first();
    console->model().applyLinkSelection(linkId, command, styling.selection);
    QCOMPARE(command, expectedCommand);
  }

  // A | belongs to the label or command it is in; the menu must not be split on it
  void test_Osc8MenuKeepsPipesInItsItems() {
    injectData(qsl("\x1b]8;;send:look?config={\"menu\":[{\"A|B\":\"send:one\"},\"-\",{\"Two\":\"send:two|x\"}]}\x1b\\Link\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    const auto sends = [](const QString &command) {
      return qsl("send(%1, false)").arg(LuaLiteral::quote(command));
    };
    QCOMPARE(console->getLinkStore().getLinksConst(linkId),
             QStringList({sends(qsl("one")), QString(), sends(qsl("two|x"))}));
    // hint 0 is the hover tooltip; the menu labels follow it
    QCOMPARE(console->getLinkStore().getHintsConst(linkId).mid(1),
             QStringList({qsl("A|B"), QString(), qsl("Two")}));
  }

  // An empty label keeps its item, and an item with no command is left out,
  // without moving any other item onto the wrong command
  void test_Osc8MenuKeepsEmptyLabelsAndDropsEmptyCommands() {
    injectData(qsl("\x1b]8;;send:look?config={\"menu\":[{\"\":\"send:a\"},{\"Nothing\":\"\"},{\"B\":\"send:b\"}]}\x1b\\Link\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    const auto sends = [](const QString &command) {
      return qsl("send(%1, false)").arg(LuaLiteral::quote(command));
    };
    QCOMPARE(console->getLinkStore().getLinksConst(linkId),
             QStringList({sends(qsl("a")), sends(qsl("b"))}));
    QCOMPARE(console->getLinkStore().getHintsConst(linkId).mid(1),
             QStringList({QString(), qsl("B")}));
  }

  // Toggle defaults to true, so it shows that a value that is not a boolean
  // leaves the default alone, where bold cannot tell that from false.
  void test_Osc8BooleanForms_data() {
    QTest::addColumn<QString>("value");
    QTest::addColumn<bool>("expectedBold");
    QTest::addColumn<bool>("expectedToggle");

    QTest::newRow("true") << qsl("true") << true << true;
    QTest::newRow("false") << qsl("false") << false << false;
    QTest::newRow("string true") << qsl("\"true\"") << true << true;
    QTest::newRow("string false") << qsl("\"false\"") << false << false;
    QTest::newRow("string in capitals") << qsl("\"TRUE\"") << true << true;
    QTest::newRow("string false in capitals") << qsl("\"False\"") << false << false;
    QTest::newRow("one") << qsl("1") << true << true;
    QTest::newRow("zero") << qsl("0") << false << false;
    QTest::newRow("string one") << qsl("\"1\"") << true << true;
    QTest::newRow("string zero") << qsl("\"0\"") << false << false;
    QTest::newRow("string with spaces") << qsl("\" true \"") << true << true;
    QTest::newRow("another number") << qsl("2") << false << true;
    QTest::newRow("another string") << qsl("\"yes\"") << false << true;
    QTest::newRow("empty string") << qsl("\"\"") << false << true;
    QTest::newRow("null") << qsl("null") << false << true;
  }

  void test_Osc8BooleanForms() {
    QFETCH(QString, value);
    QFETCH(bool, expectedBold);
    QFETCH(bool, expectedToggle);

    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"bold\":%1},\"selection\":{\"group\":\"booleans\",\"value\":\"x\",\"toggle\":%1}}\x1b\\Link\x1b]8;;\x1b\\").arg(value));

    QVERIFY2(findFirstLinkPositionWithId().has_value(), "the whole link was refused");
    const Mudlet::HyperlinkStyling styling = findFirstLinkStyling();
    QCOMPARE(styling.isBold, expectedBold);
    QCOMPARE(styling.selection.toggle, expectedToggle);
  }

  void test_Osc8LineStyleStringsAndBooleans_data() {
    QTest::addColumn<QString>("value");
    QTest::addColumn<bool>("expectedUnderlined");
    QTest::addColumn<int>("expectedStyle");

    QTest::newRow("string true") << qsl("\"true\"") << true << static_cast<int>(Mudlet::HyperlinkStyling::UnderlineSolid);
    QTest::newRow("string false") << qsl("\"false\"") << false << static_cast<int>(Mudlet::HyperlinkStyling::UnderlineSolid);
    QTest::newRow("one") << qsl("1") << true << static_cast<int>(Mudlet::HyperlinkStyling::UnderlineSolid);
    QTest::newRow("string zero") << qsl("\"0\"") << false << static_cast<int>(Mudlet::HyperlinkStyling::UnderlineSolid);
    QTest::newRow("another number") << qsl("2") << false << static_cast<int>(Mudlet::HyperlinkStyling::UnderlineSolid);
    QTest::newRow("a style") << qsl("\"wavy\"") << true << static_cast<int>(Mudlet::HyperlinkStyling::UnderlineWavy);
    QTest::newRow("another string") << qsl("\"thick\"") << true << static_cast<int>(Mudlet::HyperlinkStyling::UnderlineSolid);
  }

  void test_Osc8LineStyleStringsAndBooleans() {
    QFETCH(QString, value);
    QFETCH(bool, expectedUnderlined);
    QFETCH(int, expectedStyle);

    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"underline\":%1}}\x1b\\Link\x1b]8;;\x1b\\").arg(value));

    QVERIFY2(findFirstLinkPositionWithId().has_value(), "the whole link was refused");
    const Mudlet::HyperlinkStyling styling = findFirstLinkStyling();
    QCOMPARE(styling.isUnderlined, expectedUnderlined);
    QCOMPARE(static_cast<int>(styling.underlineStyle), expectedStyle);
  }

  void test_Osc8OverlineAndStrikethroughBooleanForms_data() {
    QTest::addColumn<QString>("value");
    QTest::addColumn<bool>("expectedOn");

    QTest::newRow("string true") << qsl("\"true\"") << true;
    QTest::newRow("string false") << qsl("\"false\"") << false;
    QTest::newRow("string zero") << qsl("\"0\"") << false;
    QTest::newRow("zero") << qsl("0") << false;
    QTest::newRow("a style") << qsl("\"dotted\"") << true;
  }

  void test_Osc8OverlineAndStrikethroughBooleanForms() {
    QFETCH(QString, value);
    QFETCH(bool, expectedOn);

    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"overline\":%1,\"strikethrough\":%1}}\x1b\\Link\x1b]8;;\x1b\\").arg(value));

    QVERIFY2(findFirstLinkPositionWithId().has_value(), "the whole link was refused");
    const Mudlet::HyperlinkStyling styling = findFirstLinkStyling();
    QCOMPARE(styling.isOverlined, expectedOn);
    QCOMPARE(styling.isStrikeOut, expectedOn);
  }

  void test_Osc8SelectionDisabled_data() {
    QTest::addColumn<QString>("config");
    QTest::addColumn<bool>("expectedDisabled");

    QTest::newRow("inside selection") << qsl("{\"selection\":{\"group\":\"poll\",\"value\":\"a\",\"disabled\":true}}") << true;
    QTest::newRow("at the top level") << qsl("{\"disabled\":true,\"selection\":{\"group\":\"poll\",\"value\":\"b\"}}") << true;
    QTest::newRow("either one is enough") << qsl("{\"disabled\":false,\"selection\":{\"group\":\"poll\",\"value\":\"c\",\"disabled\":true}}") << true;
    QTest::newRow("the other one is enough") << qsl("{\"disabled\":true,\"selection\":{\"group\":\"poll\",\"value\":\"e\",\"disabled\":false}}") << true;
    QTest::newRow("neither") << qsl("{\"selection\":{\"group\":\"poll\",\"value\":\"d\",\"disabled\":false}}") << false;
  }

  void test_Osc8SelectionDisabled() {
    QFETCH(QString, config);
    QFETCH(bool, expectedDisabled);

    injectData(qsl("\x1b]8;;send:vote?config=%1\x1b\\Option\x1b]8;;\x1b\\").arg(config));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");
    QCOMPARE(console->getLinkStore().getStyling(linkId).selection.disabled, expectedDisabled);
    QCOMPARE(console->buffer.getLinkState(linkId) == Mudlet::HyperlinkStyling::StateDisabled, expectedDisabled);

    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(std::get<0>(*pos), std::get<1>(*pos));
    QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(console->mUpperPane, &activate);
    QCOMPARE(console->buffer.isLinkSelected(linkId), !expectedDisabled);
  }

  void test_Osc8TelnetLinkAsksBeforeConnecting() {
    injectData(qsl("\x1b]8;;telnet://games.example:4000\x1b\\Visit\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");
    QCOMPARE(console->getLinkStore().getLinksConst(linkId),
             QStringList(connects(qsl("telnet://games.example:4000"))));
    QCOMPARE(console->buffer.getLinkTooltip(linkId),
             qsl("Connect to: telnet://games.example:4000"));

    QString asked;
    mudlet::self()->mConfirmGameLink = [&asked](const QString &question) {
      asked = question;
      return false;
    };
    const auto unhook = qScopeGuard([] { mudlet::self()->mConfirmGameLink = nullptr; });
    mpHost->mLuaInterpreter.compileAndExecuteScript(
        console->getLinkStore().getLinksConst(linkId).at(0));
    QTRY_COMPARE(asked, qsl("Connect to games.example:4000?"));
    QVERIFY2(!mudlet::self()->profileExists(qsl("Games")),
             "declining still made a profile");
  }

  void test_Osc8TelnetMenuItemAsksBeforeConnecting() {
    injectData(qsl("\x1b]8;;send:look?config={\"menu\":[{\"Look\":\"send:look\"},{\"Visit\":\"telnet://games.example:4000\"}]}\x1b\\Menu\x1b]8;;\x1b\\"));

    const QStringList commands = findFirstLinkCommands();
    QCOMPARE(commands.size(), 2);
    QCOMPARE(commands.at(1), connects(qsl("telnet://games.example:4000")));

    QString asked;
    mudlet::self()->mConfirmGameLink = [&asked](const QString &question) {
      asked = question;
      return false;
    };
    const auto unhook = qScopeGuard([] { mudlet::self()->mConfirmGameLink = nullptr; });
    mpHost->mLuaInterpreter.compileAndExecuteScript(commands.at(1));
    QTRY_COMPARE(asked, qsl("Connect to games.example:4000?"));
  }

  // Typed at the game, an address it could never connect to would be sent as a
  // command, so the item has nothing to run and shows greyed out
  void test_Osc8TelnetMenuItemWithoutAHostDoesNothing() {
    injectData(qsl("\x1b]8;;send:look?config={\"menu\":[{\"Look\":\"send:look\"},{\"Visit\":\"telnet://:4000\"}]}\x1b\\Menu\x1b]8;;\x1b\\"));

    const QStringList commands = findFirstLinkCommands();
    QCOMPARE(commands.size(), 2);
    QCOMPARE(commands.at(1), QString());
  }

  void test_AGameLinkQuestionShowsTheAddressItDials_data() {
    QTest::addColumn<QString>("uri");
    QTest::addColumn<QString>("expected");

    QTest::newRow("IPv6 with a zone") << qsl("telnet://[fe80::1%252]:4000") << qsl("Connect to [fe80::1%2]:4000?");
    QTest::newRow("IPv6") << qsl("telnet://[2001:db8::1]:4000") << qsl("Connect to [2001:db8::1]:4000?");
    QTest::newRow("a lookalike Unicode host") << qsl("telnet://xn--pple-43d.com:4000") << qsl("Connect to аpple.com:4000 (xn--pple-43d.com)?");
    QTest::newRow("an ASCII host") << qsl("telnet://games.example:4000") << qsl("Connect to games.example:4000?");
  }

  void test_AGameLinkQuestionShowsTheAddressItDials() {
    QFETCH(QString, uri);
    QFETCH(QString, expected);

    QString asked;
    mudlet::self()->mConfirmGameLink = [&asked](const QString &question) {
      asked = question;
      return false;
    };
    const auto unhook = qScopeGuard([] { mudlet::self()->mConfirmGameLink = nullptr; });
    mudlet::self()->connectFromGameLink(uri);
    QCOMPARE(asked, expected);
  }

  // One that could never connect would otherwise say "Connect to" and then do
  // nothing when clicked
  void test_Osc8TelnetLinkWithoutAHostIsNotMade() {
    TMainConsole *console = mpHost->mainConsoleView();
    const int linksBefore = console->getLinkStore().getCurrentLinkID();
    injectData(qsl("\x1b]8;;telnet://:4000\x1b\\Visit\x1b]8;;\x1b\\"));
    QCOMPARE(console->getLinkStore().getCurrentLinkID(), linksBefore);
  }

  void test_Osc8TelnetsLinkToARawAddressIsNotMade_data() {
    QTest::addColumn<QString>("uri");
    QTest::newRow("IPv4") << qsl("telnets://127.0.0.1:4000");
    QTest::newRow("IPv6") << qsl("telnets://[::1]:4000");
  }

  void test_Osc8TelnetsLinkToARawAddressIsNotMade() {
    QFETCH(QString, uri);
    TMainConsole *console = mpHost->mainConsoleView();
    const int linksBefore = console->getLinkStore().getCurrentLinkID();
    injectData(qsl("\x1b]8;;") + uri + qsl("\x1b\\Visit\x1b]8;;\x1b\\"));
    QCOMPARE(console->getLinkStore().getCurrentLinkID(), linksBefore);
  }

  // A profile already connected is only brought forward, so the link cannot
  // set TLS for some later reconnection the player never asked for
  void test_AGameLinkToAConnectedProfileLeavesItsTlsAlone() {
    QVERIFY(mpHost->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState);
    QString asked;
    mudlet::self()->mConfirmGameLink = [&asked](const QString &question) {
      asked = question;
      return true;
    };
    const auto unhook = qScopeGuard([] { mudlet::self()->mConfirmGameLink = nullptr; });
    mudlet::self()->connectFromGameLink(qsl("telnets://%1:%2").arg(mLocalhost, mPort));

    QCOMPARE(asked, qsl("Connect to %1:%2 with your profile %3? It will log in with your saved details.").arg(mLocalhost, mPort, mHostname));
    QVERIFY(!mpHost->mUseTlsThisSession);
    QVERIFY(!mpHost->mSslTsl);
    QVERIFY2(MudletApp::readProfileData(mHostname, qsl("ssl_tsl")).isEmpty(),
             "the link changed the profile's saved TLS setting");
  }

  // The question runs an event loop, which carries on running clicks
  void test_AGameLinkClickedWhileAskingIsNotAskedAgain() {
    int questions = 0;
    mudlet::self()->mConfirmGameLink = [&questions](const QString &) {
      if (++questions == 1) {
        mudlet::self()->connectFromGameLink(qsl("telnet://games.example:4000"));
      }
      return false;
    };
    const auto unhook = qScopeGuard([] { mudlet::self()->mConfirmGameLink = nullptr; });
    mudlet::self()->connectFromGameLink(qsl("telnet://games.example:4000"));
    QCOMPARE(questions, 1);
  }

  // A mailto: link keeps its own query, whatever case its scheme is in, losing
  // only Mudlet's config; its default tooltip says it writes an email
  void test_Osc8MailtoLink_data() {
    QTest::addColumn<QString>("uri");
    QTest::addColumn<QString>("expectedUrl");
    QTest::addColumn<QString>("expectedTooltip");

    QTest::newRow("with a config")
        << qsl("mailto:admin@example.com?subject=Hello&config={\"tooltip\":\"Write to us\"}")
        << qsl("mailto:admin@example.com?subject=Hello") << qsl("Write to us");
    QTest::newRow("scheme in capitals")
        << qsl("MAILTO:admin@example.com?subject=Hello")
        << qsl("mailto:admin@example.com?subject=Hello")
        << qsl("Write an email to: mailto:admin@example.com?subject=Hello");
    QTest::newRow("scheme in capitals with a body and a config")
        << qsl("MAILTO:admin@example.com?subject=Hello&body=Hi&config={\"tooltip\":\"Write to us\"}")
        << qsl("mailto:admin@example.com?subject=Hello&body=Hi") << qsl("Write to us");
    QTest::newRow("default tooltip")
        << qsl("mailto:admin@example.com?subject=Hello")
        << qsl("mailto:admin@example.com?subject=Hello")
        << qsl("Write an email to: mailto:admin@example.com?subject=Hello");
    QTest::newRow("only the recipients and message fields survive")
        << qsl("mailto:admin@example.com?to=b@example.com&cc=c@example.com&bcc=d@example.com&subject=Hi&body=Text&attach=/etc/hostname&attachment=/etc/passwd&X-Other=1")
        << qsl("mailto:admin@example.com?to=b@example.com&cc=c@example.com&bcc=d@example.com&subject=Hi&body=Text")
        << qsl("Write an email to: mailto:admin@example.com?to=b@example.com&cc=c@example.com&bcc=d@example.com&subject=Hi&body=Text");
    QTest::newRow("recipients only in the query")
        << qsl("mailto:?to=c@example.com")
        << qsl("mailto:?to=c@example.com")
        << qsl("Write an email to: mailto:?to=c@example.com");
    QTest::newRow("field names in capitals")
        << qsl("MAILTO:admin@example.com?SUBJECT=Hi&ATTACH=/etc/hostname")
        << qsl("mailto:admin@example.com?SUBJECT=Hi")
        << qsl("Write an email to: mailto:admin@example.com?SUBJECT=Hi");
    QTest::newRow("an encoded field name")
        << qsl("mailto:admin@example.com?subject=Hi&%61ttach=/etc/hostname")
        << qsl("mailto:admin@example.com?subject=Hi")
        << qsl("Write an email to: mailto:admin@example.com?subject=Hi");
    QTest::newRow("a field hidden behind another separator")
        << qsl("mailto:admin@example.com?subject=Hi;attach=/etc/hostname")
        << qsl("mailto:admin@example.com?subject=Hi%3Battach=/etc/hostname")
        << qsl("Write an email to: mailto:admin@example.com?subject=Hi%3Battach=/etc/hostname");
    QTest::newRow("nothing left of the query")
        << qsl("mailto:admin@example.com?attach=/etc/hostname")
        << qsl("mailto:admin@example.com")
        << qsl("Write an email to: mailto:admin@example.com");
    QTest::newRow("a fragment")
        << qsl("mailto:admin@example.com?subject=Hi#&attach=/etc/hostname")
        << qsl("mailto:admin@example.com?subject=Hi")
        << qsl("Write an email to: mailto:admin@example.com?subject=Hi");
  }

  void test_Osc8MailtoLink() {
    QFETCH(QString, uri);
    QFETCH(QString, expectedUrl);
    QFETCH(QString, expectedTooltip);

    injectData(qsl("\x1b]8;;") + uri + qsl("\x1b\\Email\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    QCOMPARE(console->getLinkStore().getLinksConst(linkId),
             QStringList(qsl("openUrl(%1)").arg(LuaLiteral::quote(expectedUrl))));
    QCOMPARE(console->buffer.getLinkTooltip(linkId), expectedTooltip);
  }

  void test_Osc8MailtoWithAFieldHiddenInARecipientIsRefused_data() {
    QTest::addColumn<QString>("uri");
    QTest::newRow("in the address") << qsl("mailto:x%3Fattachment=/etc/hostname%26@b.com");
    QTest::newRow("a fragment in the address") << qsl("mailto:x%23y@b.com");
    QTest::newRow("in a to field") << qsl("mailto:?to=x%3Fattachment=/etc/hostname%26@b.com");
    QTest::newRow("in a bcc field") << qsl("mailto:a@b.com?bcc=x%26attachment=/etc/hostname@b.com");
  }

  void test_Osc8MailtoWithAFieldHiddenInARecipientIsRefused() {
    QFETCH(QString, uri);

    injectData(qsl("\x1b]8;;") + uri + qsl("\x1b\\Email\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int line = console->buffer.getLastLineNumber();
    while (line >= 0 && !console->buffer.lineBuffer.at(line).contains(qsl("Email"))) {
      --line;
    }
    QVERIFY2(line >= 0, "the link's text was not printed");
    QCOMPARE(console->buffer.getLinkIndexAt(line, 0), 0);
  }

  // The message is checked when the link arrives, and what was checked is what a click sends
  void test_Osc8GmcpLink_data() {
    QTest::addColumn<QString>("uri");
    QTest::addColumn<QString>("expectedMessage");

    QTest::newRow("name only") << qsl("gmcp:Game.UI.Close") << qsl("Game.UI.Close");
    QTest::newRow("string") << qsl("gmcp:IRE.Target.Set%20%22rat%22") << qsl("IRE.Target.Set \"rat\"");
    QTest::newRow("number") << qsl("gmcp:Char.Items.Contents%2012345") << qsl("Char.Items.Contents 12345");
    QTest::newRow("object") << qsl("gmcp:Char.Skills.Get%20%7B%22group%22%3A%22Perception%22%7D") << qsl("Char.Skills.Get {\"group\":\"Perception\"}");
    QTest::newRow("array") << qsl("gmcp:Game.List%20%5B1%2C2%5D") << qsl("Game.List [1,2]");
    QTest::newRow("true") << qsl("gmcp:Game.Flag%20true") << qsl("Game.Flag true");
    QTest::newRow("null") << qsl("gmcp:Game.Flag%20null") << qsl("Game.Flag null");
    QTest::newRow("empty string") << qsl("gmcp:Char.Items.Inv%20%22%22") << qsl("Char.Items.Inv \"\"");
    QTest::newRow("spaces around the JSON") << qsl("gmcp:Game.Flag%20%20true%20") << qsl("Game.Flag true");
    QTest::newRow("config is not part of it") << qsl("gmcp:Game.Flag%20true?config={\"tooltip\":\"Flag it\"}") << qsl("Game.Flag true");
    QTest::newRow("raw JSON") << qsl("gmcp:Game.Pref {\"a\":1}") << qsl("Game.Pref {\"a\":1}");
    QTest::newRow("a name a package only starts like") << qsl("gmcp:Char.Loginish.Get") << qsl("Char.Loginish.Get");
    QTest::newRow("Core as a later part") << qsl("gmcp:Game.Core.Set") << qsl("Game.Core.Set");
    QTest::newRow("longest name") << qsl("gmcp:A.") + QString(126, QLatin1Char('b')) << qsl("A.") + QString(126, QLatin1Char('b'));
  }

  void test_Osc8GmcpLink() {
    QFETCH(QString, uri);
    QFETCH(QString, expectedMessage);

    injectData(qsl("\x1b]8;;") + uri + qsl("\x1b\\Text\x1b]8;;\x1b\\"));

    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "the link was refused");
    QCOMPARE(findFirstLinkCommands(), QStringList(qsl("sendGMCP(%1)").arg(LuaLiteral::quote(expectedMessage))));
  }

  void test_Osc8GmcpDefaultTooltipNamesTheMessage() {
    injectData(qsl("\x1b]8;;gmcp:IRE.Target.Set%20%22rat%22\x1b\\a rat\x1b]8;;\x1b\\"));
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    QCOMPARE(mpHost->mainConsoleView()->buffer.getLinkTooltip(std::get<2>(*pos)), qsl("Send GMCP: IRE.Target.Set \"rat\""));
  }

  void test_Osc8GmcpLinkThatIsNotValidIsPlainText_data() {
    QTest::addColumn<QString>("uri");
    // What the warning says failed, so the game's developer can tell
    QTest::addColumn<QString>("why");

    QTest::newRow("no name") << qsl("gmcp:") << qsl("its message name is not a dotted Package.Message name");
    QTest::newRow("one part") << qsl("gmcp:Target") << qsl("its message name is not a dotted Package.Message name");
    QTest::newRow("empty part") << qsl("gmcp:Game..Set") << qsl("its message name is not a dotted Package.Message name");
    QTest::newRow("trailing dot") << qsl("gmcp:Game.Set.") << qsl("its message name is not a dotted Package.Message name");
    QTest::newRow("part starts with a digit") << qsl("gmcp:Game.1Set") << qsl("its message name is not a dotted Package.Message name");
    QTest::newRow("hyphen") << qsl("gmcp:Game.Set-It") << qsl("its message name is not a dotted Package.Message name");
    QTest::newRow("name too long") << qsl("gmcp:A.") + QString(127, QLatin1Char('b')) << qsl("its message name is longer than 128 characters");
    QTest::newRow("space and nothing") << qsl("gmcp:Game.Set%20") << qsl("its data is not a single JSON value");
    QTest::newRow("not JSON") << qsl("gmcp:Game.Set%20rat") << qsl("its data is not a single JSON value");
    QTest::newRow("two values") << qsl("gmcp:Game.Set%201%2C2") << qsl("its data is not a single JSON value");
    QTest::newRow("closes the wrapper") << qsl("gmcp:Game.Set%201%5D%5B2") << qsl("its data is not a single JSON value");
    QTest::newRow("trailing comma") << qsl("gmcp:Game.Set%201%2C") << qsl("its data is not a single JSON value");
    QTest::newRow("a raw query mark cuts the JSON") << qsl("gmcp:Game.Set%20%22a?b%22") << qsl("its data is not a single JSON value");
    QTest::newRow("NUL in the JSON") << qsl("gmcp:Game.Set%20%22a%00b%22") << qsl("it holds a control character");
    QTest::newRow("newline in the name") << qsl("gmcp:Game.Set%0A") << qsl("it holds a control character");
    QTest::newRow("newline in the JSON") << qsl("gmcp:Game.Set%20%22a%0Ab%22") << qsl("it holds a control character");
    QTest::newRow("DEL in the JSON") << qsl("gmcp:Game.Set%20%22a%7Fb%22") << qsl("it holds a control character");
    QTest::newRow("C1 control in the JSON") << qsl("gmcp:Game.Set%20%22a%C2%85b%22") << qsl("it holds a control character");
    QTest::newRow("Core") << qsl("gmcp:Core.Hello") << qsl("the Core and Char.Login packages may not be sent from a link");
    QTest::newRow("Core in another case") << qsl("gmcp:cORE.sUPPORTS.Set%20%5B%5D") << qsl("the Core and Char.Login packages may not be sent from a link");
    QTest::newRow("Char.Login message") << qsl("gmcp:Char.Login.Credentials%20%7B%7D") << qsl("the Core and Char.Login packages may not be sent from a link");
    QTest::newRow("Char.Login in another case") << qsl("gmcp:CHAR.LOGIN.Reconnect") << qsl("the Core and Char.Login packages may not be sent from a link");
    QTest::newRow("Char.Login itself") << qsl("gmcp:char.login%20%7B%7D") << qsl("the Core and Char.Login packages may not be sent from a link");
    QTest::newRow("encoded Core") << qsl("gmcp:%43ore.Hello") << qsl("the Core and Char.Login packages may not be sent from a link");
    QTest::newRow("a selection with data that is not an object") << qsl("gmcp:Game.Set%20%22rat%22?config={\"selection\":{\"group\":\"g\",\"value\":\"v\"}}") << qsl("a selection link's data has to be a JSON object");
    QTest::newRow("scheme in capitals") << qsl("GMCP:Game.Set") << qsl("unsupported URI scheme");
  }

  void test_Osc8GmcpLinkThatIsNotValidIsPlainText() {
    QFETCH(QString, uri);
    QFETCH(QString, why);

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QRegularExpression::escape(why)));
    injectData(qsl("\x1b]8;;") + uri + qsl("\x1b\\Text\x1b]8;;\x1b\\"));

    QVERIFY2(!findFirstLinkPositionWithId().has_value(), "a link was made");
    QVERIFY(bufferShows(qsl("Text")));
  }

  void test_Osc8GmcpMenuItem_data() {
    QTest::addColumn<QString>("item");
    QTest::addColumn<QString>("expected");

    QTest::newRow("valid") << qsl("gmcp:IRE.Target.Set%20%22rat%22") << qsl("sendGMCP(%1)").arg(LuaLiteral::quote(qsl("IRE.Target.Set \"rat\"")));
    QTest::newRow("not valid shows greyed out") << qsl("gmcp:Target") << QString();
    QTest::newRow("refused shows greyed out") << qsl("gmcp:Core.Hello") << QString();
    QTest::newRow("capitals are not typed at the game") << qsl("GMCP:Target") << QString();
    // Encoded once, as a send: item's would be, so it arrives as a '?' that an item has no parameters to start
    QTest::newRow("a question mark in its data") << qsl("gmcp:Game.Say%20%22why%3F%22") << qsl("sendGMCP(%1)").arg(LuaLiteral::quote(qsl("Game.Say \"why?\"")));
  }

  void test_Osc8GmcpMenuItem() {
    QFETCH(QString, item);
    QFETCH(QString, expected);

    injectData(qsl("\x1b]8;;send:look?config={\"menu\":[{\"Pick\":\"%1\"},{\"Look\":\"send:look\"}]}\x1b\\Text\x1b]8;;\x1b\\").arg(QString(item).replace(qsl("%22"), qsl("%2522")).replace(qsl("%20"), qsl("%2520"))));

    const QStringList commands = findFirstLinkCommands();
    QCOMPARE(commands.size(), 2);
    QCOMPARE(commands.first(), expected);
  }

  void test_Osc8GmcpSelectionAddsItsState_data() {
    QTest::addColumn<QString>("uri");
    QTest::addColumn<QString>("expectedSelected");
    QTest::addColumn<QString>("expectedCleared");

    QTest::newRow("no data") << qsl("gmcp:Game.Pref.Set") << qsl("Game.Pref.Set {\"selected\":true}") << qsl("Game.Pref.Set {\"selected\":false}");
    QTest::newRow("an object") << qsl("gmcp:Game.Pref.Set%20%7B%22pref%22%3A%22hints%22%7D") << qsl("Game.Pref.Set {\"pref\":\"hints\",\"selected\":true}") << qsl("Game.Pref.Set {\"pref\":\"hints\",\"selected\":false}");
    QTest::newRow("replaces selected") << qsl("gmcp:Game.Pref.Set%20%7B%22selected%22%3A%22x%22%7D") << qsl("Game.Pref.Set {\"selected\":true}") << qsl("Game.Pref.Set {\"selected\":false}");
    // The parser refuses these raw, so rewriting the object must not turn their escapes into them
    QTest::newRow("escaped DEL and C1 stay escaped") << qsl("gmcp:Game.Pref.Set%20%7B%22a%22%3A%22x%5Cu0085y%5Cu007fz%22%7D") << qsl("Game.Pref.Set {\"a\":\"x\\u0085y\\u007fz\",\"selected\":true}") << qsl("Game.Pref.Set {\"a\":\"x\\u0085y\\u007fz\",\"selected\":false}");
  }

  void test_Osc8GmcpSelectionAddsItsState() {
    QFETCH(QString, uri);
    QFETCH(QString, expectedSelected);
    QFETCH(QString, expectedCleared);

    THyperlinkSelectionManager &manager = mpHost->mainConsoleView()->getHyperlinkSelectionManager();
    const QString group = qsl("gmcpSelection%1").arg(QTest::currentDataTag());
    injectData(qsl("\x1b]8;;%1?config={\"selection\":{\"group\":\"%2\",\"value\":\"v\",\"exclusive\":false}}\x1b\\Text\x1b]8;;\x1b\\").arg(uri, group));
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "the link was refused");
    const Mudlet::HyperlinkStyling styling = findFirstLinkStyling();
    QCOMPARE(styling.actionScheme, Mudlet::HyperlinkStyling::ActionGmcp);

    manager.setSelected(group, qsl("v"), true);
    QCOMPARE(manager.modifyUriForSelection(styling.actionScheme, styling.baseCommand, group, qsl("v")), qsl("sendGMCP(%1)").arg(LuaLiteral::quote(expectedSelected)));
    manager.setSelected(group, qsl("v"), false);
    QCOMPARE(manager.modifyUriForSelection(styling.actionScheme, styling.baseCommand, group, qsl("v")), qsl("sendGMCP(%1)").arg(LuaLiteral::quote(expectedCleared)));
  }

  void test_Osc8LocalLinkDoesNothingOutsideTheClient_data() {
    QTest::addColumn<QString>("uri");
    QTest::addColumn<QString>("expectedTooltip");

    QTest::newRow("bare") << qsl("local:") << QString();
    QTest::newRow("a tooltip") << qsl("local:?config={\"tooltip\":\"It needs a silver key\"}") << qsl("It needs a silver key");
    QTest::newRow("reserved text before the query is ignored") << qsl("local:later?config={\"tooltip\":\"Note\"}") << qsl("Note");
    QTest::newRow("a spoiler") << qsl("local:?config={\"spoiler\":true}") << qsl("Click to reveal");
  }

  void test_Osc8LocalLinkDoesNothingOutsideTheClient() {
    QFETCH(QString, uri);
    QFETCH(QString, expectedTooltip);

    injectData(qsl("\x1b]8;;") + uri + qsl("\x1b\\Text\x1b]8;;\x1b\\"));

    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "the link was refused");
    QCOMPARE(findFirstLinkCommands(), QStringList(QString()));
    QCOMPARE(mpHost->mainConsoleView()->buffer.getLinkTooltip(std::get<2>(*pos)), expectedTooltip);
  }

  void test_Osc8LocalSchemeInCapitalsIsPlainText() {
    injectData(qsl("\x1b]8;;LOCAL:\x1b\\Text\x1b]8;;\x1b\\"));
    QVERIFY(!findFirstLinkPositionWithId().has_value());
    QVERIFY(bufferShows(qsl("Text")));
  }

  void test_Osc8LocalMenuItemIsLeftOut_data() {
    QTest::addColumn<QString>("item");
    QTest::newRow("lower case") << qsl("local:");
    QTest::newRow("capitals") << qsl("LOCAL:");
  }

  void test_Osc8LocalMenuItemIsLeftOut() {
    QFETCH(QString, item);
    injectData(qsl("\x1b]8;;send:look?config={\"menu\":[{\"Nothing\":\"%1\"},{\"Look\":\"send:look\"}]}\x1b\\Text\x1b]8;;\x1b\\").arg(item));
    QCOMPARE(findFirstLinkCommands(), QStringList(qsl("send(%1, false)").arg(LuaLiteral::quote(qsl("look")))));
  }

  void test_Osc8AMenuOfOnlyLocalItemsLeavesTheLinksOwnAction() {
    injectData(qsl("\x1b]8;;send:look?config={\"tooltip\":\"Look\",\"menu\":[{\"Nothing\":\"local:\"}]}\x1b\\Text\x1b]8;;\x1b\\"));
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    QCOMPARE(findFirstLinkCommands(), QStringList(qsl("send(%1, false)").arg(LuaLiteral::quote(qsl("look")))));
    QCOMPARE(mpHost->mainConsoleView()->buffer.getLinkTooltip(std::get<2>(*pos)), qsl("Look"));
  }

  void test_Osc8LocalNoteOrControl_data() {
    QTest::addColumn<QString>("uri");
    QTest::addColumn<bool>("isNote");

    QTest::newRow("bare") << qsl("local:") << true;
    QTest::newRow("a tooltip") << qsl("local:?config={\"tooltip\":\"Note\"}") << true;
    QTest::newRow("style only") << qsl("local:?config={\"style\":{\"color\":\"red\"}}") << true;
    QTest::newRow("reveals by itself") << qsl("local:?config={\"visibility\":{\"action\":\"reveal\",\"delay\":100}}") << true;
    QTest::newRow("a spoiler") << qsl("local:?config={\"spoiler\":true}") << false;
    QTest::newRow("a selection") << qsl("local:?config={\"selection\":{\"group\":\"notes\",\"value\":\"a\"}}") << false;
    QTest::newRow("a menu") << qsl("local:?config={\"menu\":[{\"Look\":\"send:look\"}]}") << false;
    QTest::newRow("a click hides it") << qsl("local:?config={\"visibility\":{\"action\":\"conceal\"}}") << false;
    QTest::newRow("a click hides it after showing") << qsl("local:?config={\"visibility\":{\"action\":\"reveal-then-conceal\"}}") << false;
    QTest::newRow("a send link") << qsl("send:look") << false;
  }

  // A note is skipped by Tab in both directions; anything a click acts on stays a stop
  void test_Osc8LocalNoteOrControl() {
    QFETCH(QString, uri);
    QFETCH(bool, isNote);

    injectData(qsl("\x1b]8;;") + uri + qsl("\x1b\\First\x1b]8;;\x1b\\ then \x1b]8;;send:north\x1b\\North\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto first = findNthDistinctLinkPosition(1);
    auto second = findNthDistinctLinkPosition(2);
    QVERIFY(first.has_value() && second.has_value());
    QCOMPARE(console->buffer.linkIsNote(std::get<2>(*first)), isNote);

    int line = -1;
    int column = -1;
    QVERIFY(console->buffer.findNextLink(0, -1, line, column));
    const auto &expected = isNote ? *second : *first;
    QCOMPARE(line, std::get<0>(expected));
    QCOMPARE(column, std::get<1>(expected));

    // Backwards from the link after it, a note is passed over, which leaves that link the only stop
    const bool found = console->buffer.findPreviousLink(std::get<0>(*second), std::get<1>(*second), line, column);
    QCOMPARE(found && std::make_pair(line, column) == std::make_pair(std::get<0>(*first), std::get<1>(*first)), !isNote);

    // Forward from the last link the search wraps to the top, where a note is passed over too
    bool wrapped = false;
    const bool wrappedTo = console->buffer.findNextLink(std::get<0>(*second), std::get<1>(*second), line, column, &wrapped);
    QCOMPARE(wrappedTo && wrapped && std::make_pair(line, column) == std::make_pair(std::get<0>(*first), std::get<1>(*first)), !isNote);
  }

  void activateLink(TTextEdit *pane, const std::tuple<int, int, int> &pos, const bool withMouse) {
    pane->setCaretPosition(std::get<0>(pos), std::get<1>(pos));
    if (withMouse) {
      // The caret's position is the bottom left of its cell
      const QPoint global = pane->caretGlobalPosition() + QPoint(1, -1);
      const QPointF local = pane->mapFromGlobal(global);
      QMouseEvent press(QEvent::MouseButtonPress, local, QPointF(global), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(pane, &press);
    } else {
      QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
      QApplication::sendEvent(pane, &activate);
    }
  }

  void test_Osc8LocalLinkWithAMenuOpensItWhenActivated_data() {
    QTest::addColumn<bool>("withMouse");
    QTest::newRow("Return") << false;
    QTest::newRow("left click") << true;
  }

  void test_Osc8LocalLinkWithAMenuOpensItWhenActivated() {
    QFETCH(bool, withMouse);
    injectData(qsl("\x1b]8;;local:?config={\"menu\":[{\"Look\":\"send:look\"},{\"Wield\":\"send:wield\"}],\"style\":{\"active\":{\"color\":\"red\"}}}\x1b\\Word\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    const int linkId = std::get<2>(*pos);
    QCOMPARE(console->buffer.getLinkTooltip(linkId), qsl("Click for menu"));
    QVERIFY(console->buffer.linkOpensItsMenu(linkId));

    // Only the keyboard path uses caret mode
    if (!withMouse) {
      mpHost->setCaretEnabled(true);
    }
    const auto caretOff = qScopeGuard([this] {
      if (mpHost->caretEnabled()) {
        mpHost->setCaretEnabled(false);
      }
    });
    TTextEdit *pane = console->mUpperPane;
    // The popup takes the pane's focus, and without it the checks that caret mode survives would pass regardless
    if (!withMouse) {
      pane->setFocus();
      QTRY_VERIFY(pane->hasFocus());
    }
    const QByteArray sentBefore = mpServer->receivedSoFar();
    activateLink(pane, *pos, withMouse);

    QMenu *menu = pane->findChild<QMenu *>();
    QVERIFY2(menu && menu->isVisible(), "activating the link did not open its menu");
    const auto closeMenu = qScopeGuard([&] {
      if (QMenu *open = pane->findChild<QMenu *>()) {
        open->close();
      }
    });
    QStringList labels;
    for (QAction *action : menu->actions()) {
      labels << action->text();
    }
    QCOMPARE(labels, QStringList({qsl("Look"), qsl("Wield")}));
    QVERIFY2(withMouse || mpHost->caretEnabled(), "opening the menu took the player out of caret mode");
    QVERIFY2(console->buffer.getLinkState(linkId) != Mudlet::HyperlinkStyling::StateActive, "the popup takes the release, leaving the link active");
    QTest::qWait(50);
    QCOMPARE(mpServer->receivedSoFar(), sentBefore);
    menu->close();
    QTRY_VERIFY(!pane->findChild<QMenu *>());
    QVERIFY2(withMouse || mpHost->caretEnabled(), "closing the menu took the player out of caret mode");
  }

  // Activating changes the selection, and choosing an item from the menu it opened must not change it back
  void test_Osc8LocalMenuAndSelectionTogglesOnce_data() {
    QTest::addColumn<bool>("withMouse");
    QTest::newRow("Return") << false;
    QTest::newRow("left click") << true;
  }

  void test_Osc8LocalMenuAndSelectionTogglesOnce() {
    QFETCH(bool, withMouse);
    const QString group = qsl("menuAndSelection%1").arg(withMouse);
    injectData(qsl("\x1b]8;;local:?config={\"selection\":{\"group\":\"%1\",\"value\":\"v\",\"exclusive\":false},\"menu\":[{\"Look\":\"send:look\"},{\"Wield\":\"send:wield\"}]}\x1b\\Word\x1b]8;;\x1b\\").arg(group));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    const int linkId = std::get<2>(*pos);

    // Only the keyboard path uses caret mode
    if (!withMouse) {
      mpHost->setCaretEnabled(true);
    }
    const auto caretOff = qScopeGuard([this] {
      if (mpHost->caretEnabled()) {
        mpHost->setCaretEnabled(false);
      }
    });
    TTextEdit *pane = console->mUpperPane;
    activateLink(pane, *pos, withMouse);
    QVERIFY(console->buffer.isLinkSelected(linkId));

    QMenu *menu = pane->findChild<QMenu *>();
    QVERIFY(menu);
    const QByteArray sentBefore = mpServer->receivedSoFar();
    menu->actions().first()->trigger();
    menu->close();
    QTRY_VERIFY(!pane->findChild<QMenu *>());
    QVERIFY2(console->buffer.isLinkSelected(linkId), "choosing an item changed the selection a second time");
    QTRY_VERIFY2(mpServer->receivedSoFar().mid(sentBefore.size()).contains("look"), "choosing an item did not run it");
    QVERIFY(!mpServer->receivedSoFar().mid(sentBefore.size()).contains("wield"));
  }

  // A player who closes the menu without a pick has done nothing, so the link stays until an item is picked
  void test_Osc8LocalMenuThatConcealsWaitsForAPick() {
    injectData(qsl("\x1b]8;;local:?config={\"visibility\":{\"action\":\"conceal\"},\"menu\":[{\"Look\":\"send:look\"}]}\x1b\\Word\x1b]8;;\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    const int linkId = std::get<2>(*pos);
    TTextEdit *pane = console->mUpperPane;
    for (QMenu *stale : pane->findChildren<QMenu *>()) {
      delete stale;
    }

    activateLink(pane, *pos, true);
    QMenu *menu = pane->findChild<QMenu *>();
    QVERIFY(menu);
    QVERIFY2(!console->getHyperlinkVisibilityManager().isLinkConcealed(linkId), "opening the menu concealed the link");
    menu->actions().first()->trigger();
    menu->close();
    QTRY_VERIFY(!pane->findChild<QMenu *>());
    QVERIFY2(console->getHyperlinkVisibilityManager().isLinkConcealed(linkId), "picking an item did not conceal the link");
  }

  // The tooltip shares a list with the menu's labels, so revealing must not take them with it
  void test_Osc8RevealingASpoilerKeepsItsMenu_data() {
    QTest::addColumn<QString>("uri");
    QTest::addColumn<QString>("menu");
    QTest::addColumn<int>("items");
    QTest::addColumn<bool>("opensOnClick");
    QTest::addColumn<QString>("tooltip");
    QTest::newRow("two items") << qsl("local:") << qsl("[{\"Look\":\"send:look\"},{\"Wield\":\"send:wield\"}]") << 2 << true << qsl("Click for menu");
    QTest::newRow("one item") << qsl("local:") << qsl("[{\"Look\":\"send:look\"}]") << 1 << true << qsl("Click for menu");
    QTest::newRow("send link") << qsl("send:look") << qsl("[{\"Look\":\"send:look\"},{\"Wield\":\"send:wield\"}]") << 2 << false << qsl("Right-click for menu");
  }

  void test_Osc8RevealingASpoilerKeepsItsMenu() {
    QFETCH(QString, uri);
    QFETCH(QString, menu);
    QFETCH(int, items);
    QFETCH(bool, opensOnClick);
    QFETCH(QString, tooltip);
    injectData(qsl("\x1b]8;;%1?config={\"spoiler\":true,\"menu\":%2}\x1b\\Word\x1b]8;;\x1b\\").arg(uri, menu));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    const int linkId = std::get<2>(*pos);
    QVERIFY(console->buffer.isSpoilerUnrevealed(linkId));
    console->buffer.revealSpoilerLink(linkId);

    QCOMPARE(console->buffer.linkOpensItsMenu(linkId), opensOnClick);
    QCOMPARE(console->buffer.getLinkTooltip(linkId), tooltip);
    const QStringList hints = console->getLinkStore().getHintsConst(linkId);
    QCOMPARE(hints.size(), items + 1);
    QCOMPARE(hints.at(1), qsl("Look"));
  }

  void test_Osc8RevealedLocalSpoilerBecomesANote() {
    injectData(qsl("\x1b]8;;local:?config={\"spoiler\":true}\x1b\\Word\x1b]8;;\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    const int linkId = std::get<2>(*pos);
    QVERIFY(!console->buffer.linkIsNote(linkId));
    console->buffer.revealSpoilerLink(linkId);
    QVERIFY(console->buffer.linkIsNote(linkId));
  }

  // Nothing happened, so a note does not take the visited style
  void test_Osc8ActivatingANoteDoesNothing_data() {
    QTest::addColumn<bool>("withMouse");
    QTest::newRow("Return") << false;
    QTest::newRow("left click") << true;
  }

  void test_Osc8ActivatingANoteDoesNothing() {
    QFETCH(bool, withMouse);
    injectData(qsl("\x1b]8;;local:?config={\"tooltip\":\"Note\"}\x1b\\Word\x1b]8;;\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());

    // Only the keyboard path uses caret mode
    if (!withMouse) {
      mpHost->setCaretEnabled(true);
    }
    const auto caretOff = qScopeGuard([this] {
      if (mpHost->caretEnabled()) {
        mpHost->setCaretEnabled(false);
      }
    });
    activateLink(console->mUpperPane, *pos, withMouse);
    QVERIFY(!console->buffer.isLinkVisited(std::get<2>(*pos)));
  }

  // The caret can still land on a note, where the Menu key opens what it would on any other text
  void test_Osc8TheMenuKeyOnANoteOpensTheConsolesMenu() {
    injectData(qsl("\x1b]8;;local:?config={\"tooltip\":\"Note\"}\x1b\\Word\x1b]8;;\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    auto [line, col, linkId] = *pos;
    TTextEdit *pane = console->mUpperPane;
    for (QMenu *stale : pane->findChildren<QMenu *>()) {
      delete stale;
    }
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    pane->setCaretPosition(line, col);
    QCOMPARE(console->buffer.getFocusedLink(), linkId);

    QTest::keyClick(pane, Qt::Key_Menu);
    const auto closeMenu = qScopeGuard([&] {
      if (QMenu *open = pane->findChild<QMenu *>()) {
        open->close();
      }
    });
    QVERIFY2(!console->buffer.isLinkVisited(linkId), "the Menu key activated the note");
    QVERIFY2(pane->findChild<QMenu *>(), "the Menu key on a note opened no menu");
  }

  void test_Osc8RightClickingANoteOpensTheConsolesMenu() {
    injectData(qsl("\x1b]8;;local:?config={\"tooltip\":\"Note\"}\x1b\\Word\x1b]8;;\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    auto [line, col, linkId] = *pos;
    TTextEdit *pane = console->mUpperPane;
    for (QMenu *stale : pane->findChildren<QMenu *>()) {
      delete stale;
    }
    pane->setCaretPosition(line, col);
    // The caret's position is the bottom left of its cell
    const QPoint global = pane->caretGlobalPosition() + QPoint(1, -1);
    const QPointF local = pane->mapFromGlobal(global);
    QMouseEvent release(QEvent::MouseButtonRelease, local, QPointF(global), Qt::RightButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(pane, &release);
    const auto closeMenu = qScopeGuard([&] {
      if (QMenu *open = pane->findChild<QMenu *>()) {
        open->close();
      }
    });
    QVERIFY2(!console->buffer.isLinkVisited(linkId), "right-clicking activated the note");
    QVERIFY2(pane->findChild<QMenu *>(), "right-clicking a note opened no menu");
  }

  void test_Osc8AMenuOfOnlySeparatorsLeavesTheLinksOwnAction() {
    injectData(qsl("\x1b]8;;send:look?config={\"menu\":[\"-\",{\"Nothing\":\"local:\"}]}\x1b\\Text\x1b]8;;\x1b\\"));
    QCOMPARE(findFirstLinkCommands(), QStringList(qsl("send(%1, false)").arg(LuaLiteral::quote(qsl("look")))));
  }

  // A checklist's state lives in the client, so ticking it has no message to build
  void test_Osc8LocalSelectionTogglesAndSendsNothing() {
    injectData(qsl("\x1b]8;;local:?config={\"selection\":{\"group\":\"recipe\",\"value\":\"flour\",\"exclusive\":false}}\x1b\\flour\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    const int linkId = std::get<2>(*pos);
    QVERIFY(!console->buffer.isLinkSelected(linkId));

    const Mudlet::HyperlinkStyling styling = findFirstLinkStyling();
    QCOMPARE(console->getHyperlinkSelectionManager().modifyUriForSelection(styling.actionScheme, styling.baseCommand, qsl("recipe"), qsl("flour")), QString());

    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(std::get<0>(*pos), std::get<1>(*pos));
    QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(console->mUpperPane, &activate);
    QVERIFY(console->buffer.isLinkSelected(linkId));
    QCOMPARE(console->getLinkStore().getLinksConst(linkId), QStringList(QString()));
  }

  void test_LinkAnnouncementSaysWhatItDoes_data() {
    QTest::addColumn<QString>("uri");
    QTest::addColumn<QString>("expected");

    QTest::newRow("send") << qsl("send:look") << qsl("Send: look, link");
    QTest::newRow("gmcp") << qsl("gmcp:Game.UI.Close?config={\"tooltip\":\"Close\"}") << qsl("Close, link");
    QTest::newRow("note") << qsl("local:?config={\"tooltip\":\"It needs a silver key\"}") << qsl("It needs a silver key, note");
    QTest::newRow("note with no tooltip") << qsl("local:") << qsl("note");
    QTest::newRow("spoiler") << qsl("local:?config={\"spoiler\":true}") << qsl("Click to reveal, button");
    QTest::newRow("radio button") << qsl("local:?config={\"selection\":{\"group\":\"announceA\",\"value\":\"a\"}}") << qsl("radio button, not checked");
    QTest::newRow("radio button checked") << qsl("local:?config={\"selection\":{\"group\":\"announceB\",\"value\":\"a\",\"selected\":true}}") << qsl("radio button, checked");
    QTest::newRow("checkbox") << qsl("local:?config={\"selection\":{\"group\":\"announceC\",\"value\":\"a\",\"exclusive\":false}}") << qsl("checkbox, not checked");
    QTest::newRow("checkbox checked") << qsl("local:?config={\"selection\":{\"group\":\"announceD\",\"value\":\"a\",\"exclusive\":false,\"selected\":true}}") << qsl("checkbox, checked");
    QTest::newRow("menu") << qsl("local:?config={\"menu\":[{\"Look\":\"send:look\"}]}") << qsl("Click for menu, link, has menu");
    QTest::newRow("disabled") << qsl("send:look?config={\"disabled\":true,\"tooltip\":\"Locked\"}") << qsl("Locked, link, disabled");
  }

  void test_LinkAnnouncementSaysWhatItDoes() {
    QFETCH(QString, uri);
    QFETCH(QString, expected);

    injectData(qsl("\x1b]8;;") + uri + qsl("\x1b\\Text\x1b]8;;\x1b\\"));
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    QCOMPARE(mpHost->mainConsoleView()->mUpperPane->linkAnnouncement(std::get<2>(*pos)), expected);
  }

  // A "config" parameter carrying something that is not an object is not a
  // config, so it must not displace a valid one earlier in the same query.
  void test_Osc8ValuelessConfigDoesNotDisplaceAValidOne_data() {
    QTest::addColumn<QString>("query");

    QTest::newRow("second config empty")
        << qsl("?config={\"tooltip\":\"FIRST\"}&config=");
    QTest::newRow("second config not an object")
        << qsl("?config={\"tooltip\":\"FIRST\"}&config=junk");
    QTest::newRow("second config empty, encoded separator")
        << qsl("?config={\"tooltip\":\"FIRST\"}&config%3D");
  }

  void test_Osc8ValuelessConfigDoesNotDisplaceAValidOne() {
    QFETCH(QString, query);

    injectData(qsl("\x1b]8;;https://example.com/") + query +
               qsl("\x1b\\Link\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    QCOMPARE(console->buffer.getLinkTooltip(linkId), qsl("FIRST"));
  }

  // preset= is matched on its raw key by the same loop as config=, so a
  // registered preset must still resolve while a percent-encoded name must not.
  void test_Osc8PresetNameMatchedOnRawKeyOnly() {
    injectData(qsl("\x1b]8;;preset:danger?config=%7B%22style%22%3A%7B%22color%"
                   "22%3A%22red%22%7D%7D\x1b\\\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    // Returns 0 when the query produced no link at all. Each caller has to
    // reject that before asking for styling, because getStyling() answers an
    // unknown id with a default-constructed styling whose hasCustomStyling is
    // false - which would let the negative assertion below pass without a link
    // ever having been created. The buffer is cleared first for the same
    // reason: the scan runs backwards, so a query that makes no link would
    // otherwise find the one left by the previous query and be checked against
    // that instead.
    auto linkIdFor = [&](const QString &query) {
      console->buffer.clear();
      injectData(qsl("\x1b]8;;https://example.com/") + query +
                 qsl("\x1b\\Link\x1b]8;;\x1b\\"));
      int linkId = 0;
      for (int line = console->buffer.getLastLineNumber();
           line >= 0 && linkId == 0; --line) {
        linkId = console->buffer.getLinkIndexAt(line, 0);
      }
      return linkId;
    };

    const int rawKeyLink = linkIdFor(qsl("?preset=danger"));
    QVERIFY2(rawKeyLink > 0, "No link found for ?preset=danger");
    QVERIFY2(console->getLinkStore().getStyling(rawKeyLink).hasCustomStyling,
             "A registered preset named by its raw key should style the link");

    const int laterParamLink = linkIdFor(qsl("?page=1&preset=danger"));
    QVERIFY2(laterParamLink > 0, "No link found for ?page=1&preset=danger");
    QVERIFY2(console->getLinkStore().getStyling(laterParamLink).hasCustomStyling,
             "A preset should resolve when it is not the first parameter");

    const int encodedNameLink = linkIdFor(qsl("?%70%72%65%73%65%74=danger"));
    QVERIFY2(encodedNameLink > 0,
             "No link found for the percent-encoded preset name");
    QVERIFY2(!console->getLinkStore().getStyling(encodedNameLink).hasCustomStyling,
             "A percent-encoded 'preset' name is URL data, not a preset");
  }

  // =====================================================================
  // OSC 8 Hyperlink Context Menu Title Tests
  // =====================================================================

  // Data-driven test: verifies menuTitle text is parsed correctly from various
  // config JSON shapes (simple string, object, compact syntax, invalid types).
  void test_Osc8Title_TextParsing_data() {
    QTest::addColumn<QString>("config");
    QTest::addColumn<QString>("expectedTitle");
    QTest::addColumn<bool>("hasCustomStyling");

    QTest::newRow("simple string")
        << qsl(R"({"title":"Lamb and Barley Stew","menu":[{"View Details":"send:look stew"}]})")
        << qsl("Lamb and Barley Stew") << false;
    QTest::newRow("compact ti shorthand")
        << qsl(R"({"ti":"Rusty Sword","m":[{"Equip":"send:wield sword"}]})")
        << qsl("Rusty Sword") << false;
    QTest::newRow("title without menu")
        << qsl(R"({"title":"Lonely Title"})") << qsl("Lonely Title") << false;
    QTest::newRow("menu without title")
        << qsl(R"({"menu":[{"North":"send:north"}]})") << QString() << false;
    QTest::newRow("empty string")
        << qsl(R"({"title":"","menu":[{"Action":"send:action"}]})") << QString()
        << false;
    QTest::newRow("object with empty text")
        << qsl(R"({"title":{"text":"","style":{"color":"#ff0000"}},"menu":[{"Action":"send:action"}]})")
        << QString() << true;
    QTest::newRow("object without text key")
        << qsl(R"({"title":{"style":{"color":"#ff0000"}},"menu":[{"Action":"send:action"}]})")
        << QString() << true;
    QTest::newRow("object without style key")
        << qsl(R"({"title":{"text":"Style-less Title"},"menu":[{"Action":"send:action"}]})")
        << qsl("Style-less Title") << false;
    QTest::newRow("unicode characters")
        << qsl(R"({"title":"Potion du Guerrier","menu":[{"Drink":"send:drink potion"}]})")
        << qsl("Potion du Guerrier") << false;
    QTest::newRow("special characters")
        << qsl(R"({"title":"Item <Rare> [+5] & More!","menu":[{"Use":"send:use item"}]})")
        << qsl("Item <Rare> [+5] & More!") << false;
    QTest::newRow("alongside other config")
        << qsl(R"({"title":"Full Config","tooltip":"A helpful tooltip","style":{"color":"#00ffff"},"menu":[{"Action 1":"send:action1"}]})")
        << qsl("Full Config") << true;
    QTest::newRow("numeric value ignored")
        << qsl(R"({"title":42,"menu":[{"Action":"send:action"}]})") << QString()
        << false;
    QTest::newRow("boolean value ignored")
        << qsl(R"({"title":true,"menu":[{"Action":"send:action"}]})")
        << QString() << false;
    QTest::newRow("array value ignored")
        << qsl(R"({"title":["a","b"],"menu":[{"Action":"send:action"}]})")
        << QString() << false;
  }

  void test_Osc8Title_TextParsing() {
    QFETCH(QString, config);
    QFETCH(QString, expectedTitle);
    QFETCH(bool, hasCustomStyling);

    injectData(buildOsc8WithConfig(qsl("send:action"), qsl("[Link]"), config));

    // Verify a link was actually created in the buffer - prevents silent
    // passes when the injection pipeline is broken entirely.
    QStringList commands = findFirstLinkCommands();
    QVERIFY2(!commands.isEmpty(), "No hyperlink found in buffer");

    auto styling = findFirstLinkStyling();
    QCOMPARE(styling.menuTitle, expectedTitle);
    if (!hasCustomStyling) {
      QVERIFY2(!styling.menuTitleStyle.hasCustomStyling,
               "Expected no custom styling on menu title");
    }
  }

  // Data-driven test: verifies menuTitleStyle properties are parsed correctly.
  void test_Osc8Title_StyleParsing_data() {
    QTest::addColumn<QString>("config");
    QTest::addColumn<QString>("expectedTitle");
    QTest::addColumn<bool>("bold");
    QTest::addColumn<bool>("italic");
    QTest::addColumn<bool>("underlined");
    QTest::addColumn<bool>("strikeOut");
    QTest::addColumn<QString>("fgColor");
    QTest::addColumn<QString>("bgColor");
    QTest::addColumn<int>("underlineStyle");
    QTest::addColumn<QString>("underlineColor");

    QTest::newRow("bold and color")
        << qsl(R"({"title":{"text":"Magic Shop - Potions","style":{"color":"#ffd700","bold":true}},"menu":[{"Buy":"send:buy potion"}]})")
        << qsl("Magic Shop - Potions") << true << false << false << false
        << qsl("#ffd700") << QString() << -1 << QString();
    QTest::newRow("italic and background")
        << qsl(R"({"title":{"text":"Sir Galahad the Brave","style":{"color":"#ffffff","bg":"#333333","italic":true}},"menu":[{"Talk":"send:talk galahad"}]})")
        << qsl("Sir Galahad the Brave") << false << true << false << false
        << qsl("#ffffff") << qsl("#333333") << -1 << QString();
    QTest::newRow("all text decorations")
        << qsl(R"({"title":{"text":"Decorated Title","style":{"color":"#ff0000","bold":true,"italic":true,"underline":true,"strikethrough":true}},"menu":[{"Action":"send:action"}]})")
        << qsl("Decorated Title") << true << true << true << true
        << qsl("#ff0000") << QString() << -1 << QString();
    QTest::newRow("wavy underline")
        << qsl(R"({"title":{"text":"Wavy Title","style":{"color":"#00ff00","underline":"wavy"}},"menu":[{"Test":"send:test"}]})")
        << qsl("Wavy Title") << false << false << true << false
        << qsl("#00ff00") << QString()
        << static_cast<int>(Mudlet::HyperlinkStyling::UnderlineWavy)
        << QString();
    QTest::newRow("dotted underline")
        << qsl(R"({"title":{"text":"Dotted Title","style":{"color":"#00ff00","underline":"dotted"}},"menu":[{"Test":"send:test"}]})")
        << qsl("Dotted Title") << false << false << true << false
        << qsl("#00ff00") << QString()
        << static_cast<int>(Mudlet::HyperlinkStyling::UnderlineDotted)
        << QString();
    QTest::newRow("dashed underline")
        << qsl(R"({"title":{"text":"Dashed Title","style":{"color":"#00ff00","underline":"dashed"}},"menu":[{"Test":"send:test"}]})")
        << qsl("Dashed Title") << false << false << true << false
        << qsl("#00ff00") << QString()
        << static_cast<int>(Mudlet::HyperlinkStyling::UnderlineDashed)
        << QString();
    QTest::newRow("background-color CSS property")
        << qsl(R"({"title":{"text":"CSS BG Title","style":{"color":"#ffffff","background-color":"#660000"}},"menu":[{"Action":"send:action"}]})")
        << qsl("CSS BG Title") << false << false << false << false
        << qsl("#ffffff") << qsl("#660000") << -1 << QString();
    QTest::newRow("text-decoration-color")
        << qsl(R"({"title":{"text":"Color Decoration","style":{"color":"#ffffff","underline":true,"text-decoration-color":"#ff00ff"}},"menu":[{"Action":"send:action"}]})")
        << qsl("Color Decoration") << false << false << true << false
        << qsl("#ffffff") << QString() << -1 << qsl("#ff00ff");
  }

  void test_Osc8Title_StyleParsing() {
    QFETCH(QString, config);
    QFETCH(QString, expectedTitle);
    QFETCH(bool, bold);
    QFETCH(bool, italic);
    QFETCH(bool, underlined);
    QFETCH(bool, strikeOut);
    QFETCH(QString, fgColor);
    QFETCH(QString, bgColor);
    QFETCH(int, underlineStyle);
    QFETCH(QString, underlineColor);

    injectData(buildOsc8WithConfig(qsl("send:action"), qsl("[Link]"), config));

    auto styling = findFirstLinkStyling();
    QCOMPARE(styling.menuTitle, expectedTitle);
    QCOMPARE(styling.menuTitleStyle.isBold, bold);
    QCOMPARE(styling.menuTitleStyle.isItalic, italic);
    QCOMPARE(styling.menuTitleStyle.isUnderlined, underlined);
    QCOMPARE(styling.menuTitleStyle.isStrikeOut, strikeOut);
    if (!fgColor.isEmpty()) {
      QVERIFY(styling.menuTitleStyle.hasForegroundColor);
      QCOMPARE(styling.menuTitleStyle.foregroundColor, QColor(fgColor));
    }
    if (!bgColor.isEmpty()) {
      QVERIFY(styling.menuTitleStyle.hasBackgroundColor);
      QCOMPARE(styling.menuTitleStyle.backgroundColor, QColor(bgColor));
    }
    if (underlineStyle >= 0) {
      QCOMPARE(styling.menuTitleStyle.underlineStyle,
               static_cast<Mudlet::HyperlinkStyling::UnderlineStyle>(
                   underlineStyle));
    }
    if (!underlineColor.isEmpty()) {
      QVERIFY(styling.menuTitleStyle.hasUnderlineColor);
      QCOMPARE(styling.menuTitleStyle.underlineColor, QColor(underlineColor));
    }
  }

  void test_Osc8Title_LinkTextDisplayedInBuffer() {
    QString config = qsl(
        R"({"title":"Lamb and Barley Stew","menu":[{"View Details":"send:look stew"}]})");
    injectData(buildOsc8WithConfig(qsl("send:look stew"),
                                   qsl("[Lamb and Barley Stew]"), config));

    TMainConsole *console = mpHost->mainConsoleView();
    QString allText;
    for (int i = 0; i <= console->buffer.getLastLineNumber(); ++i) {
      allText += console->buffer.line(i);
    }
    QVERIFY2(
        allText.contains(qsl("[Lamb and Barley Stew]")),
        qPrintable(
            qsl("Expected link text in buffer but got '%1'").arg(allText)));
  }

  // =====================================================================
  // OSC 8 Hyperlink Navigation Tests (Tab/Shift+Tab support)
  // =====================================================================

  void test_FindNextLink_MultipleLinks() {
    // Inject two distinct links on the same line
    injectData(qsl("\x1b]8;;send:north\x1b\\North\x1b]8;;\x1b\\ - "
                   "\x1b]8;;send:south\x1b\\South\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();

    // Starting from position 0 (on the first link), findNextLink should find
    // the second
    int outLine = -1, outCol = -1;
    bool found = console->buffer.findNextLink(0, 0, outLine, outCol);
    QVERIFY2(found, "Expected to find a second link after the first");

    // The second link should be at a column past "North - "
    int secondLinkIndex = console->buffer.getLinkIndexAt(outLine, outCol);
    QVERIFY2(secondLinkIndex > 0,
             "Expected a valid link index at the found position");

    // Verify it's actually a different link from the first
    int firstLinkIndex = console->buffer.getLinkIndexAt(0, 0);
    QVERIFY2(
        firstLinkIndex != secondLinkIndex,
        "findNextLink should return a different link than the starting one");
  }

  void test_FindNextLink_NoLinks() {
    // Inject plain text with no links
    injectData(qsl("Just some plain text with no links"));

    TMainConsole *console = mpHost->mainConsoleView();

    int outLine = -1, outCol = -1;
    bool found = console->buffer.findNextLink(0, 0, outLine, outCol);
    QVERIFY2(!found, "findNextLink should return false when no links exist");
  }

  void test_FindNextLink_SkipsCurrentLink() {
    // Inject a single link
    injectData(qsl("\x1b]8;;send:look\x1b\\Look around\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();

    // Find where the link starts
    auto pos = findFirstLinkPosition();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol] = *pos;

    // Starting from the link, there should be no "next" link
    int outLine = -1, outCol = -1;
    bool found2 =
        console->buffer.findNextLink(linkLine, linkCol, outLine, outCol);
    QVERIFY2(!found2,
             "findNextLink should skip the current link and find nothing else");
  }

  void test_FindPreviousLink_MultipleLinks() {
    // Inject two distinct links
    injectData(qsl("\x1b]8;;send:north\x1b\\North\x1b]8;;\x1b\\ - "
                   "\x1b]8;;send:south\x1b\\South\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();

    // Find the first and second distinct links
    auto first = findNthDistinctLinkPosition(1);
    QVERIFY2(first.has_value(), "Expected to find a first link in the buffer");
    auto [firstLine, firstCol, firstLinkId] = *first;

    auto second = findNthDistinctLinkPosition(2);
    QVERIFY2(second.has_value(),
             "Expected to find a second link in the buffer");
    auto [secondLine, secondCol, secondLinkId] = *second;

    // From the second link, findPreviousLink should find the first
    int outLine = -1, outCol = -1;
    bool found = console->buffer.findPreviousLink(secondLine, secondCol,
                                                  outLine, outCol);
    QVERIFY2(found, "Expected to find the first link when scanning backward "
                    "from the second");

    int foundLinkId = console->buffer.getLinkIndexAt(outLine, outCol);
    QCOMPARE(foundLinkId, firstLinkId);
  }

  void test_FindPreviousLink_AtStartOfBuffer() {
    // Inject a single link
    injectData(qsl("\x1b]8;;send:look\x1b\\Look\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();

    // Starting from 0,0 there should be no previous link
    int outLine = -1, outCol = -1;
    bool found = console->buffer.findPreviousLink(0, 0, outLine, outCol);
    QVERIFY2(!found,
             "findPreviousLink should return false at the start of the buffer");
  }

  // =====================================================================
  // OSC 8 Hyperlink Tooltip Tests
  // =====================================================================

  void test_GetLinkTooltip_data() {
    QTest::addColumn<QString>("config");
    QTest::addColumn<QString>("expectedTooltip");

    QTest::newRow("tooltip from config")
        << qsl(R"({"tooltip":"A magical sword","style":{"color":"#ff0000"}})")
        << qsl("A magical sword");
    QTest::newRow("no tooltip in config - uses default send hint")
        << qsl(R"({"style":{"color":"#00ff00"}})") << qsl("Send: look sword");
    QTest::newRow("empty config - uses default send hint")
        << QString() << qsl("Send: look sword");
  }

  void test_GetLinkTooltip() {
    QFETCH(QString, config);
    QFETCH(QString, expectedTooltip);

    injectData(
        buildOsc8WithConfig(qsl("send:look sword"), qsl("[Sword]"), config));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    QString tooltip = console->buffer.getLinkTooltip(linkId);
    QCOMPARE(tooltip, expectedTooltip);
  }

  void test_GetLinkTooltip_InvalidIndex() {
    TMainConsole *console = mpHost->mainConsoleView();

    // Index 0 and negative should return empty
    QCOMPARE(console->buffer.getLinkTooltip(0), QString());
    QCOMPARE(console->buffer.getLinkTooltip(-1), QString());
    // Non-existent positive index should return empty
    QCOMPARE(console->buffer.getLinkTooltip(99999), QString());
  }

  // =====================================================================
  // OSC 8 Hyperlink Visited State Tests
  // =====================================================================

  void test_LinkVisitedState() {
    injectData(qsl("\x1b]8;;send:look\x1b\\Look\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    int linkId = 0;
    for (int line = console->buffer.getLastLineNumber();
         line >= 0 && linkId == 0; --line) {
      linkId = console->buffer.getLinkIndexAt(line, 0);
    }
    QVERIFY2(linkId > 0, "Expected to find a link in the buffer");

    // Should not be visited initially
    QVERIFY2(!console->buffer.isLinkVisited(linkId),
             "Link should not be visited initially");

    // Mark as visited
    console->buffer.markLinkAsVisited(linkId);
    QVERIFY2(console->buffer.isLinkVisited(linkId),
             "Link should be visited after markLinkAsVisited");
  }

  // =====================================================================
  // OSC 8 Hyperlink Accessible Attributes Tests
  // =====================================================================

  void test_LinkAttributes_ExposedInAccessible() {
    injectData(qsl("\x1b]8;;https://example.com\x1b\\Click me\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();

    // Find the link position in the buffer
    auto pos = findFirstLinkPosition();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol] = *pos;

    // Create the accessible interface for the upper pane
    TTextEdit *pane = console->mUpperPane;
    QVERIFY2(pane, "Expected upper pane to exist");

    TAccessibleTextEdit accessible(pane);

    // Compute the offset for the link position
    int offset = 0;
    for (int i = 0; i < linkLine; ++i) {
      offset += console->buffer.line(i).length() + 1; // +1 for \n
    }
    offset += linkCol;

    // Query attributes at the link offset
    int startOffset = 0, endOffset = 0;
    QString attrs = accessible.attributes(offset, &startOffset, &endOffset);

    // Verify link-specific attributes are present
    QVERIFY2(
        attrs.contains(qsl("text-link:")),
        qPrintable(
            qsl("Expected 'text-link:' in attributes but got: %1").arg(attrs)));
    QVERIFY2(
        attrs.contains(qsl("example.com")),
        qPrintable(qsl("Expected URL in attributes but got: %1").arg(attrs)));
  }

  void test_LinkAttributes_NotPresentOnPlainText() {
    injectData(qsl("Just plain text here"));

    TMainConsole *console = mpHost->mainConsoleView();
    TTextEdit *pane = console->mUpperPane;
    QVERIFY2(pane, "Expected upper pane to exist");

    TAccessibleTextEdit accessible(pane);

    // Query attributes at position 0 (plain text)
    int startOffset = 0, endOffset = 0;
    QString attrs = accessible.attributes(0, &startOffset, &endOffset);

    // Verify no link attributes are present
    QVERIFY2(!attrs.contains(qsl("text-link:")),
             qPrintable(
                 qsl("Did not expect 'text-link:' in plain text attributes: %1")
                     .arg(attrs)));
  }

  void test_LinkAttributes_VisitedState() {
    injectData(qsl("\x1b]8;;send:look\x1b\\Look\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();

    // Find the link
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;

    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    TAccessibleTextEdit accessible(pane);

    int offset = 0;
    for (int i = 0; i < linkLine; ++i) {
      offset += console->buffer.line(i).length() + 1;
    }
    offset += linkCol;

    // Before visiting: should not have visited attribute
    int s = 0, e = 0;
    QString attrsBefore = accessible.attributes(offset, &s, &e);
    QVERIFY2(!attrsBefore.contains(qsl("text-link-visited:true")),
             "Link should not show visited before being visited");

    // Mark as visited
    console->buffer.markLinkAsVisited(linkId);

    // After visiting: should have visited attribute
    QString attrsAfter = accessible.attributes(offset, &s, &e);
    QVERIFY2(
        attrsAfter.contains(qsl("text-link-visited:true")),
        qPrintable(
            qsl("Expected 'text-link-visited:true' after visiting but got: %1")
                .arg(attrsAfter)));
  }

  // The style has to be on the text from the start, not wait for a click, and
  // to come back after anything that gives the link another state for a moment.
  void test_DisabledLinkHasItsStyleFromTheStart() {
    injectData(qsl("\x1b]8;;send:look?config={\"disabled\":true,\"style\":{\"disabled\":{\"color\":\"#808080\",\"strikethrough\":true}}}\x1b\\Off\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto showsDisabledStyle = [&, line = linkLine, col = linkCol]() {
      const TChar &ch = console->buffer.buffer.at(line).at(col);
      return ch.foreground() == QColor(0x80, 0x80, 0x80) && (ch.allDisplayAttributes() & TChar::StrikeOut);
    };

    QCOMPARE(console->buffer.getLinkState(linkId), Mudlet::HyperlinkStyling::StateDisabled);
    QVERIFY2(showsDisabledStyle(), "the disabled style is not on the text as printed");

    console->buffer.setHoveredLink(linkId);
    QCOMPARE(console->buffer.getLinkState(linkId), Mudlet::HyperlinkStyling::StateDisabled);
    console->buffer.setHoveredLink(0);

    console->buffer.setFocusedLink(linkId);
    QCOMPARE(console->buffer.getLinkState(linkId), Mudlet::HyperlinkStyling::StateDisabled);
    console->buffer.setFocusedLink(0);
    QCOMPARE(console->buffer.getLinkState(linkId), Mudlet::HyperlinkStyling::StateDisabled);

    console->buffer.setActiveLink(linkId);
    console->buffer.setActiveLink(0);
    QCOMPARE(console->buffer.getLinkState(linkId), Mudlet::HyperlinkStyling::StateDisabled);
    QVERIFY2(showsDisabledStyle(), "the disabled style did not come back");
  }

  // A game that styles only :focus still sees it, since focus-visible falls back to focus
  void test_KeyboardFocusShowsTheFocusStyle_data() {
    QTest::addColumn<QString>("style");

    QTest::newRow("focus") << qsl("{\"color\":\"#ffffff\",\"focus\":{\"color\":\"#00ff00\"}}");
    QTest::newRow("focus-visible") << qsl("{\"color\":\"#ffffff\",\"focus-visible\":{\"color\":\"#00ff00\"}}");
    QTest::newRow("focus-visible over focus") << qsl("{\"color\":\"#ffffff\",\"focus\":{\"color\":\"#ff0000\"},\"focus-visible\":{\"color\":\"#00ff00\"}}");
  }

  void test_KeyboardFocusShowsTheFocusStyle() {
    QFETCH(QString, style);

    injectData(qsl("\x1b]8;;send:look?config={\"style\":%1}\x1b\\Look\x1b]8;;\x1b\\ around").arg(style));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto shownColor = [&, line = linkLine, col = linkCol]() {
      return console->buffer.buffer.at(line).at(col).foreground();
    };
    QCOMPARE(shownColor(), QColor(0xff, 0xff, 0xff));

    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    QCOMPARE(console->buffer.getFocusedLink(), linkId);
    QCOMPARE(shownColor(), QColor(0x00, 0xff, 0x00));

    console->buffer.setHoveredLink(linkId);
    console->buffer.setHoveredLink(0);
    QVERIFY2(shownColor() == QColor(0x00, 0xff, 0x00), "the focus style went when the pointer passed over the link");
    console->buffer.setActiveLink(linkId);
    console->buffer.setActiveLink(0);
    QVERIFY2(shownColor() == QColor(0x00, 0xff, 0x00), "the focus style went when the link was pressed");

    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());
    QCOMPARE(console->buffer.getFocusedLink(), 0);
    QCOMPARE(shownColor(), QColor(0xff, 0xff, 0xff));
  }

  void test_ALinkWithoutAFocusStyleKeepsItsFormatting_data() {
    QTest::addColumn<QString>("link");

    QTest::newRow("bold from the link's style") << qsl("\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\",\"bold\":true,\"italic\":true}}\x1b\\Look\x1b]8;;\x1b\\ around");
    QTest::newRow("bold from the game's text") << qsl("\x1b[0m\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\"}}\x1b\\\x1b[1;3mLook\x1b[22;23m\x1b]8;;\x1b\\ around");
  }

  void test_ALinkWithoutAFocusStyleKeepsItsFormatting() {
    QFETCH(QString, link);

    injectData(link);

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto attributes = [&, line = linkLine, col = linkCol]() {
      return console->buffer.buffer.at(line).at(col).allDisplayAttributes();
    };
    QVERIFY(attributes() & TChar::Bold);
    QVERIFY(attributes() & TChar::Italic);
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());

    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    QCOMPARE(console->buffer.getFocusedLink(), linkId);
    QVERIFY2(attributes() & TChar::Bold, "focus took the bold off the link");
    QVERIFY2(attributes() & TChar::Italic, "focus took the italics off the link");

    console->buffer.setHoveredLink(linkId);
    console->buffer.setHoveredLink(0);
    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());
    QVERIFY2(attributes() & TChar::Bold, "losing focus took the bold off the link");
  }

  void test_ToggledSelectionWithoutAFocusStyleShowsAtOnce() {
    injectData(qsl("\x1b]8;;send:channel%20newbie?config={\"selection\":{\"group\":\"channels\",\"value\":\"newbie\",\"exclusive\":false},\"style\":{\"color\":\"#ffffff\",\"selected\":{\"color\":\"#ff0000\"}}}\x1b\\Newbie\x1b]8;;\x1b\\ channel"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });

    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(console->mUpperPane, &activate);
    QVERIFY(console->buffer.isLinkSelected(linkId));
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).foreground(), QColor(0xff, 0x00, 0x00));
  }

  void test_ALinkActivatedFromTheKeyboardIsVisitedOnceFocusLeaves() {
    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\",\"visited\":{\"color\":\"#ff00ff\"},\"focus-visible\":{\"color\":\"#00ff00\"}}}\x1b\\Look\x1b]8;;\x1b\\ around"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto shownColor = [&, line = linkLine, col = linkCol]() {
      return console->buffer.buffer.at(line).at(col).foreground();
    };
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });

    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(console->mUpperPane, &activate);
    QVERIFY(console->buffer.isLinkVisited(linkId));
    QCOMPARE(shownColor(), QColor(0x00, 0xff, 0x00));

    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());
    QCOMPARE(shownColor(), QColor(0xff, 0x00, 0xff));
  }

  // With no base color to draw, leaving a state has to bring back the color the game sent
  void test_LeavingAStateRestoresTheGamesColor_data() {
    QTest::addColumn<QString>("state");

    QTest::newRow("focus-visible") << qsl("focus-visible");
    QTest::newRow("hover") << qsl("hover");
  }

  void test_LeavingAStateRestoresTheGamesColor() {
    QFETCH(QString, state);

    injectData(qsl("\x1b[0;31m\x1b]8;;send:look?config={\"style\":{\"%1\":{\"color\":\"#00ff00\"}}}\x1b\\Look\x1b]8;;\x1b\\ around\x1b[0m").arg(state));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto shownColor = [&, line = linkLine, col = linkCol]() {
      return console->buffer.buffer.at(line).at(col).foreground();
    };
    const QColor printed = shownColor();
    QVERIFY(printed != QColor(0x00, 0xff, 0x00));
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());

    if (state == qsl("hover")) {
      console->buffer.setHoveredLink(linkId);
    } else {
      console->mUpperPane->setCaretPosition(linkLine, linkCol);
    }
    QCOMPARE(shownColor(), QColor(0x00, 0xff, 0x00));
    if (state == qsl("hover")) {
      console->buffer.setHoveredLink(0);
    } else {
      console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());
    }
    QCOMPARE(shownColor(), printed);
  }

  // A state the game gave no style leaves the link showing the one below it
  void test_AnUnstyledPointerStateKeepsTheStyleBelowIt() {
    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\",\"focus-visible\":{\"color\":\"#00ff00\"}}}\x1b\\Look\x1b]8;;\x1b\\ around"));
    injectData(qsl("\x1b]8;;send:vote?config={\"selection\":{\"group\":\"poll\",\"value\":\"a\",\"selected\":true},\"style\":{\"color\":\"#ffffff\",\"selected\":{\"color\":\"#ff0000\"}}}\x1b\\Vote\x1b]8;;\x1b\\ here"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto focusLink = findNthDistinctLinkPosition(1);
    auto voteLink = findNthDistinctLinkPosition(2);
    QVERIFY2(focusLink.has_value() && voteLink.has_value(), "Expected to find two links in the buffer");
    auto [line, col, linkId] = *focusLink;
    auto [voteLine, voteCol, voteId] = *voteLink;
    const auto colorAt = [&](int atLine, int atCol) {
      return console->buffer.buffer.at(atLine).at(atCol).foreground();
    };

    console->buffer.setHoveredLink(voteId);
    QVERIFY2(colorAt(voteLine, voteCol) == QColor(0xff, 0x00, 0x00), "hovering a link with no hover style hid its selection");
    console->buffer.setHoveredLink(0);

    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(line, col + qsl("Look ").size());
    console->buffer.setHoveredLink(linkId);
    console->mUpperPane->setCaretPosition(line, col);
    QVERIFY2(colorAt(line, col) == QColor(0x00, 0xff, 0x00), "a pointer with no hover style kept focus from showing");
    console->buffer.setHoveredLink(0);
    console->buffer.setHoveredLink(linkId);
    QVERIFY2(colorAt(line, col) == QColor(0x00, 0xff, 0x00), "hovering with no hover style hid the focus");
    console->buffer.setActiveLink(linkId);
    QVERIFY2(colorAt(line, col) == QColor(0x00, 0xff, 0x00), "pressing with no pressed style hid the focus");
    console->buffer.setActiveLink(0);
    console->buffer.setHoveredLink(0);
    QCOMPARE(colorAt(line, col), QColor(0x00, 0xff, 0x00));
  }

  void test_ToggledSelectionKeepsAHoverStyle() {
    injectData(qsl("\x1b]8;;send:channel%20newbie?config={\"selection\":{\"group\":\"channels\",\"value\":\"newbie\",\"exclusive\":false},\"style\":{\"color\":\"#ffffff\",\"hover\":{\"color\":\"#0000ff\"},\"selected\":{\"color\":\"#ff0000\"},\"focus-visible\":{\"color\":\"#00ff00\"}}}\x1b\\Newbie\x1b]8;;\x1b\\ channel"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });

    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    console->buffer.setHoveredLink(linkId);
    QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(console->mUpperPane, &activate);
    QVERIFY(console->buffer.isLinkSelected(linkId));
    QVERIFY2(console->buffer.buffer.at(linkLine).at(linkCol).foreground() == QColor(0x00, 0x00, 0xff), "toggling took the hover style off the link under the pointer");
    console->buffer.setHoveredLink(0);
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).foreground(), QColor(0x00, 0xff, 0x00));
  }

  void test_LeavingCaretModeEndsTheFocusStyle() {
    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\",\"focus-visible\":{\"color\":\"#00ff00\"}}}\x1b\\Look\x1b]8;;\x1b\\ around"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto shownColor = [&, line = linkLine, col = linkCol]() {
      return console->buffer.buffer.at(line).at(col).foreground();
    };
    mpHost->setCaretEnabled(true);
    auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());
    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    QCOMPARE(shownColor(), QColor(0x00, 0xff, 0x00));

    mpHost->setCaretEnabled(false);
    caretOff.dismiss();
    QCOMPARE(console->buffer.getFocusedLink(), 0);
    QCOMPARE(shownColor(), QColor(0xff, 0xff, 0xff));
    console->buffer.setHoveredLink(linkId);
    console->buffer.setHoveredLink(0);
    QCOMPARE(shownColor(), QColor(0xff, 0xff, 0xff));
  }

  // A link the game gave no focus style still shows the keyboard player where the caret is
  void test_ALinkWithoutAFocusStyleShowsMudletsFocusCue_data() {
    QTest::addColumn<QString>("link");
    QTest::addColumn<bool>("underlinedByTheGame");

    QTest::newRow("no configuration") << qsl("\x1b[0m\x1b]8;;send:look\x1b\\\x1b[1mLook\x1b[22m\x1b]8;;\x1b\\ around") << false;
    QTest::newRow("a color") << qsl("\x1b[0m\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\"}}\x1b\\\x1b[1mLook\x1b[22m\x1b]8;;\x1b\\ around") << false;
    QTest::newRow("underlined by the game") << qsl("\x1b[0m\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\"}}\x1b\\\x1b[1;4mLook\x1b[22;24m\x1b]8;;\x1b\\ around") << true;
  }

  void test_ALinkWithoutAFocusStyleShowsMudletsFocusCue() {
    QFETCH(QString, link);
    QFETCH(bool, underlinedByTheGame);

    injectData(link);

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto attributes = [&, line = linkLine, col = linkCol]() {
      return console->buffer.buffer.at(line).at(col).allDisplayAttributes();
    };
    const QColor printed = console->buffer.buffer.at(linkLine).at(linkCol).foreground();
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());

    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    QCOMPARE(console->buffer.getFocusedLink(), linkId);
    QVERIFY2(attributes() & TChar::Underline, "a focused link without a focus style showed no cue");
    QVERIFY2(attributes() & TChar::Bold, "the focus cue took the game's bold off the link");
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).foreground(), printed);
    const Mudlet::HyperlinkStyling focused = console->buffer.getEffectiveHyperlinkStyling(linkId);
    QVERIFY(focused.hasUnderlineColor);
    QCOMPARE(focused.underlineColor, QColor(0, 120, 215));

    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());
    QCOMPARE(static_cast<bool>(attributes() & TChar::Underline), underlinedByTheGame);
    QVERIFY2(attributes() & TChar::Bold, "losing focus took the game's bold off the link");
  }

  void test_AColorOnlyFocusStyleKeepsTheGamesBoldAndItalics() {
    injectData(qsl("\x1b[0m\x1b]8;;send:look?config={\"style\":{\"focus-visible\":{\"color\":\"#00ff00\"}}}\x1b\\\x1b[1;3mLook\x1b[22;23m\x1b]8;;\x1b\\ around"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto attributes = [&, line = linkLine, col = linkCol]() {
      return console->buffer.buffer.at(line).at(col).allDisplayAttributes();
    };
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });

    for (int pass = 0; pass < 2; ++pass) {
      console->mUpperPane->setCaretPosition(linkLine, linkCol);
      QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).foreground(), QColor(0x00, 0xff, 0x00));
      QVERIFY2((attributes() & TChar::Bold) && (attributes() & TChar::Italic), "the focus style took the game's bold or italics off the link");
      console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());
      QVERIFY2((attributes() & TChar::Bold) && (attributes() & TChar::Italic), "losing focus took the game's bold or italics off the link");
    }
  }

  void test_LeavingAStateKeepsEachCharactersOwnColor_data() {
    QTest::addColumn<QString>("config");
    QTest::addColumn<bool>("byHover");

    QTest::newRow("focus") << qsl("{\"style\":{\"focus-visible\":{\"color\":\"#00ff00\"}}}") << false;
    QTest::newRow("hover over a selected link") << qsl("{\"selection\":{\"selected\":true},\"style\":{\"hover\":{\"color\":\"#00ff00\"}}}") << true;
  }

  void test_LeavingAStateKeepsEachCharactersOwnColor() {
    QFETCH(QString, config);
    QFETCH(bool, byHover);

    injectData(qsl("\x1b[0;31m\x1b]8;;send:look?config=%1\x1b\\R\x1b[32mG\x1b]8;;\x1b\\\x1b[0m end").arg(config));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto colorAt = [&, line = linkLine](int col) {
      return console->buffer.buffer.at(line).at(col).foreground();
    };
    const QColor printedR = colorAt(linkCol);
    const QColor printedG = colorAt(linkCol + 1);
    QVERIFY(printedR != printedG);
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("RG ").size());

    if (byHover) {
      console->buffer.setHoveredLink(linkId);
    } else {
      console->mUpperPane->setCaretPosition(linkLine, linkCol);
    }
    QCOMPARE(colorAt(linkCol + 1), QColor(0x00, 0xff, 0x00));
    if (byHover) {
      console->buffer.setHoveredLink(0);
    } else {
      console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("RG ").size());
    }
    QCOMPARE(colorAt(linkCol), printedR);
    QCOMPARE(colorAt(linkCol + 1), printedG);
  }

  void test_RedrawingALinkKeepsItsTextSelected() {
    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"hover\":{\"color\":\"#00ff00\"}}}\x1b\\Look\x1b]8;;\x1b\\ around"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    for (TChar &character : console->buffer.buffer[linkLine].expand()) {
      if (character.linkIndex() == linkId) {
        character.select();
      }
    }

    console->buffer.setHoveredLink(linkId);
    QVERIFY2(console->buffer.buffer.at(linkLine).at(linkCol).isSelected(), "drawing the hover style deselected the text");
    console->buffer.setHoveredLink(0);
    QVERIFY2(console->buffer.buffer.at(linkLine).at(linkCol).isSelected(), "taking the hover style off deselected the text");
  }

  void test_AScriptRemovingPartOfALinkLeavesTheRestItsColors() {
    injectData(qsl("\x1b[0;31m\x1b]8;;send:look?config={\"style\":{\"hover\":{\"color\":\"#00ff00\"}}}\x1b\\R\x1b[34mB\x1b]8;;\x1b\\\x1b[0m end"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const QColor printedR = console->buffer.buffer.at(linkLine).at(linkCol).foreground();
    QVERIFY(printedR != console->buffer.buffer.at(linkLine).at(linkCol + 1).foreground());

    // While the hover style is drawn, so the colors under it are the saved ones
    console->buffer.setHoveredLink(linkId);
    mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("moveCursor(%1, %2)\nselectSection(%3, 1)\nreplace(\"\")").arg(linkCol).arg(linkLine).arg(linkCol + 1));
    QCOMPARE(console->buffer.line(linkLine).mid(linkCol, 2), qsl("R "));
    console->buffer.setHoveredLink(0);
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).foreground(), printedR);
  }

  void test_ALinkWhoseTextNeedsTwoCharactersKeepsEachLookInLine() {
    injectData(qsl("\x1b[0;31mx\x1b]8;;send:look?config={\"style\":{\"link\":{\"color\":\"#00ff00\"}}}\x1b\\AB\U0001F5E1\x1b]8;;\x1b\\\x1b[0m end"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const QColor gameColor = console->buffer.buffer.at(linkLine).at(linkCol - 1).foreground();
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).foreground(), QColor(0x00, 0xff, 0x00));

    console->buffer.markLinkAsVisited(linkId);
    QVERIFY2(console->buffer.buffer.at(linkLine).at(linkCol).foreground() == gameColor, "the first character kept the unvisited style");
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol + 1).foreground(), gameColor);
  }

  void test_ALinkActivatedFromTheKeyboardWithoutAFocusStyleShowsVisitedAtOnce() {
    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\",\"visited\":{\"color\":\"#ff00ff\"}}}\x1b\\Look\x1b]8;;\x1b\\ around"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });

    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(console->mUpperPane, &activate);
    QVERIFY(console->buffer.isLinkVisited(linkId));
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).foreground(), QColor(0xff, 0x00, 0xff));
    QVERIFY2(console->buffer.buffer.at(linkLine).at(linkCol).allDisplayAttributes() & TChar::Underline, "the focus cue went when the link was visited");
  }

  void test_AScriptMovingPartOfALinkIntoAnotherLeavesTheRestItsColors() {
    injectData(qsl("\x1b[0;31m\x1b]8;;send:look?config={\"style\":{\"hover\":{\"color\":\"#00ff00\"}}}\x1b\\R\x1b[34mB\x1b]8;;\x1b\\\x1b[0m end"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const QColor printedR = console->buffer.buffer.at(linkLine).at(linkCol).foreground();

    console->buffer.setHoveredLink(linkId);
    mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("moveCursor(%1, %2)\nselectSection(%3, 1)\nsetLink([[send('other')]], 'Other')").arg(linkCol).arg(linkLine).arg(linkCol + 1));
    QVERIFY(console->buffer.getLinkIndexAt(linkLine, linkCol + 1) != linkId);
    console->buffer.setHoveredLink(0);
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).foreground(), printedR);
  }

  void test_AWrappedLinkKeepsEachCharactersOwnColor() {
    TMainConsole *console = mpHost->mainConsoleView();
    const int wrapAt = console->buffer.mWrapAt;
    const int hangingIndent = console->buffer.mWrapHangingIndent;
    const auto unwrap = qScopeGuard([console, wrapAt, hangingIndent] {
      console->buffer.setWrapAt(wrapAt);
      console->buffer.setWrapHangingIndent(hangingIndent);
    });
    console->buffer.setWrapAt(10);
    console->buffer.setWrapHangingIndent(2);
    injectData(qsl("wrapped \x1b[0;31m\x1b]8;;send:look?config={\"style\":{\"link\":{\"color\":\"#00ff00\"}}}\x1b\\RRRR \x1b[34mBBBB\x1b]8;;\x1b\\\x1b[0m"));

    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    QCOMPARE(console->buffer.line(linkLine), qsl("  RRRR "));
    QCOMPARE(console->buffer.line(linkLine + 1), qsl("  BBBB"));
    QCOMPARE(console->buffer.buffer.at(linkLine).at(2).foreground(), QColor(0x00, 0xff, 0x00));
    const QColor gameColor = console->buffer.buffer.at(linkLine - 1).at(0).foreground();

    // With no visited style, the game's own colors show again
    console->buffer.markLinkAsVisited(linkId);
    for (int column = 0; column < 6; ++column) {
      QVERIFY2(console->buffer.buffer.at(linkLine).at(column).foreground() != QColor(0x00, 0xff, 0x00), qPrintable(qsl("column %1 kept the unvisited style").arg(column)));
      QVERIFY(console->buffer.buffer.at(linkLine).at(column).foreground() != gameColor);
      QCOMPARE(console->buffer.buffer.at(linkLine + 1).at(column).foreground(), console->buffer.buffer.at(linkLine + 1).at(2).foreground());
    }
    QVERIFY(console->buffer.buffer.at(linkLine).at(2).foreground() != console->buffer.buffer.at(linkLine + 1).at(2).foreground());
  }

  void test_ALinkEndingWithHeldTextKeepsItsColors() {
    undoServerWrap();
    const QString padding(63, QLatin1Char('x'));
    feedFromServer(padding + qsl(" \x1b[31mr\x1b]8;;send:look?config={\"style\":{\"link\":{\"color\":\"#00ff00\"}}}\x1b\\alpha\n"));
    feedFromServer(qsl("\x1b[34m- a list entry\x1b[0m\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int heldLine = lineStartingWith(padding);
    QVERIFY2(heldLine >= 0, qPrintable(qsl("the held line is missing: '%1'").arg(allBufferText())));
    const int linkId = console->buffer.getLinkIndexAt(heldLine, 65);
    QVERIFY(linkId > 0);
    QCOMPARE(console->buffer.buffer.at(heldLine).at(65).foreground(), QColor(0x00, 0xff, 0x00));
    const QColor red = console->buffer.buffer.at(heldLine).at(64).foreground();

    // With no visited style, the game's own red shows again
    console->buffer.markLinkAsVisited(linkId);
    QCOMPARE(console->buffer.buffer.at(heldLine).at(65).foreground(), red);
    QCOMPARE(console->buffer.buffer.at(heldLine).at(69).foreground(), red);
  }

  void test_AStateThatTurnsBoldOffGivesTheTextsBoldBackAfter() {
    injectData(qsl("\x1b[1m\x1b]8;;send:look?config={\"style\":{\"hover\":{\"bold\":false}}}\x1b\\Bold\x1b]8;;\x1b\\\x1b[0m plain"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto bold = [&, line = linkLine, column = linkCol] {
        return static_cast<bool>(console->buffer.buffer.at(line).at(column).allDisplayAttributes() & TChar::Bold);
    };
    QVERIFY(bold());

    console->buffer.setHoveredLink(linkId);
    QVERIFY2(!bold(), "\"bold\": false left the game's bold on");
    console->buffer.setHoveredLink(0);
    QVERIFY2(bold(), "the game's bold did not come back");
  }

  void test_ATriggerCopyingItsLineGetsTheLinksStyleAtRest() {
    mpHost->mLuaInterpreter.compileAndExecuteScript(
        qsl("createMiniConsole('oscTriggerCopy', 0, 0, 300, 100)\noscCopyTrigger = tempRegexTrigger('^Copied ', [[selectCurrentLine()\ncopy()\nappendBuffer('oscTriggerCopy')]])"));
    const auto removeTrigger = qScopeGuard([this] { mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("killTrigger(oscCopyTrigger)")); });
    injectData(qsl("Copied \x1b]8;;send:look?config={\"style\":{\"link\":{\"color\":\"#00ff00\"}}}\x1b\\Look\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int line = lineStartingWith(qsl("Copied "));
    QVERIFY(line >= 0);
    QCOMPARE(console->buffer.buffer.at(line).at(7).foreground(), QColor(0x00, 0xff, 0x00));
    TConsole *mini = console->subConsoleWidget(qsl("oscTriggerCopy"));
    QVERIFY(mini);
    int copiedLine = -1;
    for (int i = 0; i <= mini->buffer.getLastLineNumber(); ++i) {
      if (mini->buffer.line(i).startsWith(qsl("Copied "))) {
        copiedLine = i;
      }
    }
    QVERIFY2(copiedLine >= 0, "the trigger did not copy its line");
    QCOMPARE(mini->buffer.buffer.at(copiedLine).at(7).foreground(), QColor(0x00, 0xff, 0x00));
  }

  void test_ALinkOnALineATriggerFedKeepsItsColorsOnceVisited() {
    mpHost->mLuaInterpreter.compileAndExecuteScript(qsl(
        "oscFeedTrigger = tempRegexTrigger('^Feeding$', [[feedTriggers('\\27[34mFed \\27]8;;send:look?config={\"style\":{\"link\":{\"color\":\"#00ff00\"}}}\\27\\\\Look\\27]8;;\\27\\\\\\27[0m\\n')]])"));
    const auto removeTrigger = qScopeGuard([this] { mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("killTrigger(oscFeedTrigger)")); });
    injectData(qsl("Feeding"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int line = lineStartingWith(qsl("Fed "));
    QVERIFY2(line >= 0, qPrintable(qsl("the fed line is missing: '%1'").arg(allBufferText())));
    const int linkId = console->buffer.getLinkIndexAt(line, 4);
    QVERIFY(linkId > 0);
    QCOMPARE(console->buffer.buffer.at(line).at(4).foreground(), QColor(0x00, 0xff, 0x00));
    const QColor blue = console->buffer.buffer.at(line).at(0).foreground();

    console->buffer.markLinkAsVisited(linkId);
    QCOMPARE(console->buffer.buffer.at(line).at(4).foreground(), blue);
  }

  void test_ATriggersColorOnALinkStaysOnceTheLineIsCommitted() {
    mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("oscRecolorTrigger = tempRegexTrigger('^Recolor ', [[selectString('Look', 1)\nsetFgColor(0, 0, 255)\nresetFormat()]])"));
    const auto removeTrigger = qScopeGuard([this] { mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("killTrigger(oscRecolorTrigger)")); });
    injectData(qsl("Recolor \x1b]8;;send:look?config={\"style\":{\"color\":\"#00ff00\"}}\x1b\\Look\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int line = lineStartingWith(qsl("Recolor "));
    QVERIFY(line >= 0);
    QCOMPARE(console->buffer.buffer.at(line).at(9).foreground(), QColor(0x00, 0x00, 0xff));
  }

  void test_ALinkConcealedWhileHoveredLeavesNoHoverLook() {
    injectData(qsl("\x1b]8;;send:look?config={\"visibility\":{\"action\":\"conceal\",\"expire\":{\"input\":true}},\"style\":{\"hover\":{\"bg\":\"#00ff00\"}}}\x1b\\Hint\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const QColor background = console->buffer.buffer.at(linkLine).at(linkCol).background();

    console->buffer.setHoveredLink(linkId);
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).background(), QColor(0x00, 0xff, 0x00));
    console->getHyperlinkVisibilityManager().onLinkClicked(linkId);
    QVERIFY(!bufferShows(qsl("Hint")));
    console->buffer.setHoveredLink(0);
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).background(), background);
  }

  void test_ACopiedLinkLosesItsFocusStyleWhenFocusLeaves() {
    injectData(qsl("\x1b[0;31m\x1b]8;;send:look?config={\"style\":{\"focus-visible\":{\"color\":\"#00ff00\"}}}\x1b\\Look\x1b]8;;\x1b\\ around\x1b[0m"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const QColor printed = console->buffer.buffer.at(linkLine).at(linkCol).foreground();
    mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("createMiniConsole('oscCopyFocus', 0, 0, 300, 100)\nmoveCursor(%1, %2)\nselectSection(%1, 4)\ncopy()\nappendBuffer('oscCopyFocus')").arg(linkCol).arg(linkLine));
    TConsole *mini = console->subConsoleWidget(qsl("oscCopyFocus"));
    QVERIFY(mini);
    int copiedLine = -1;
    for (int i = 0; i <= mini->buffer.getLastLineNumber(); ++i) {
      if (mini->buffer.line(i).startsWith(qsl("Look"))) {
        copiedLine = i;
      }
    }
    QVERIFY2(copiedLine >= 0, "the link was not copied");
    const int copiedLink = mini->buffer.getLinkIndexAt(copiedLine, 0);
    QVERIFY(copiedLink > 0);

    mini->buffer.setFocusedLink(copiedLink);
    QCOMPARE(mini->buffer.buffer.at(copiedLine).at(0).foreground(), QColor(0x00, 0xff, 0x00));
    mini->buffer.setFocusedLink(0);
    QCOMPARE(mini->buffer.buffer.at(copiedLine).at(0).foreground(), printed);
  }

  // A script's color on a link survives its states: one without a color leaves it, one with a color gives it back as it ends
  void test_AScriptsColorOnALinkSurvivesItsStates() {
    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"hover\":{\"color\":\"#00ff00\"}}}\x1b\\Look\x1b]8;;\x1b\\ around"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    for (TChar &character : console->buffer.buffer[linkLine].expand()) {
      if (character.linkIndex() == linkId) {
        character.setForeground(QColor(0x00, 0x00, 0xff));
      }
    }

    console->buffer.markLinkAsVisited(linkId);
    QVERIFY2(console->buffer.buffer.at(linkLine).at(linkCol).foreground() == QColor(0x00, 0x00, 0xff), "marking the link visited undid the script's color");
    console->buffer.setHoveredLink(linkId);
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).foreground(), QColor(0x00, 0xff, 0x00));
    console->buffer.setHoveredLink(0);
    QVERIFY2(console->buffer.buffer.at(linkLine).at(linkCol).foreground() == QColor(0x00, 0x00, 0xff), "leaving hover undid the script's color");
  }

  // The rest of a link arriving while the caret is on it is part of the same link, and loses the focus style with it
  void test_FocusLeavesAllOfALinkSplitByAFlush() {
    TMainConsole *console = mpHost->mainConsoleView();
    feedFromServer(qsl("\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\",\"focus-visible\":{\"color\":\"#00ff00\"}}}\x1b\\FLUSHED \r"));
    const int flushedLine = lineStartingWith(qsl("FLUSHED"));
    QVERIFY2(flushedLine >= 0, qPrintable(allBufferText()));
    const int linkId = console->buffer.getLinkIndexAt(flushedLine, 0);
    QVERIFY(linkId > 0);
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(flushedLine, 0);
    QCOMPARE(console->buffer.getFocusedLink(), linkId);

    feedFromServer(qsl("REST\x1b]8;;\x1b\\ after\n"));
    const int restLine = lineStartingWith(qsl("REST"));
    QVERIFY2(restLine >= 0, qPrintable(allBufferText()));
    console->mUpperPane->setCaretPosition(restLine, qsl("REST ").size());
    QCOMPARE(console->buffer.getFocusedLink(), 0);
    const int newFlushedLine = lineStartingWith(qsl("FLUSHED"));
    QVERIFY2(console->buffer.buffer.at(newFlushedLine).at(0).foreground() == QColor(0xff, 0xff, 0xff), "the part before the flush kept the focus style");
    QVERIFY2(console->buffer.buffer.at(restLine).at(0).foreground() == QColor(0xff, 0xff, 0xff), "the part after the flush kept the focus style");
  }

  void test_ALinkCopiedWhileFocusedIsCopiedWithoutTheFocusStyle() {
    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\",\"focus-visible\":{\"color\":\"#00ff00\"}}}\x1b\\Look\x1b]8;;\x1b\\ around"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    mpHost->setCaretEnabled(true);
    auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });
    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    QCOMPARE(console->buffer.getFocusedLink(), linkId);

    mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("createMiniConsole('oscFocusCopy', 0, 0, 300, 100)\nmoveCursor(%1, %2)\nselectSection(%1, 4)\ncopy()\nappendBuffer('oscFocusCopy')").arg(linkCol).arg(linkLine));
    mpHost->setCaretEnabled(false);
    caretOff.dismiss();
    TConsole *mini = console->subConsoleWidget(qsl("oscFocusCopy"));
    QVERIFY(mini);
    int copiedLine = -1;
    for (int i = 0; i <= mini->buffer.getLastLineNumber(); ++i) {
      if (mini->buffer.line(i).startsWith(qsl("Look"))) {
        copiedLine = i;
      }
    }
    QVERIFY2(copiedLine >= 0, "the link was not copied");
    QCOMPARE(mini->buffer.buffer.at(copiedLine).at(0).foreground(), QColor(0xff, 0xff, 0xff));
  }

  void test_HoverOutranksKeyboardFocus() {
    injectData(qsl("\x1b]8;;send:look?config={\"style\":{\"color\":\"#ffffff\",\"hover\":{\"color\":\"#0000ff\"},\"focus-visible\":{\"color\":\"#00ff00\"}}}\x1b\\Look\x1b]8;;\x1b\\ around"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto shownColor = [&, line = linkLine, col = linkCol]() {
      return console->buffer.buffer.at(line).at(col).foreground();
    };
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });

    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());
    QCOMPARE(console->buffer.getFocusedLink(), 0);
    console->buffer.setHoveredLink(linkId);
    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    QCOMPARE(console->buffer.getFocusedLink(), linkId);
    QVERIFY2(shownColor() == QColor(0x00, 0x00, 0xff), "the caret arriving took the hover style off the link under the pointer");
    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Look ").size());
    QVERIFY2(shownColor() == QColor(0x00, 0x00, 0xff), "the caret leaving took the hover style off the link under the pointer");
    console->buffer.setHoveredLink(0);
    QCOMPARE(shownColor(), QColor(0xff, 0xff, 0xff));
  }

  // Enter in caret mode toggles a selection without moving the caret off the link
  void test_ToggledSelectionKeepsTheFocusStyle() {
    injectData(qsl("\x1b]8;;send:channel%20newbie?config={\"selection\":{\"group\":\"channels\",\"value\":\"newbie\",\"exclusive\":false},\"style\":{\"color\":\"#ffffff\",\"selected\":{\"color\":\"#ff0000\"},\"focus-visible\":{\"color\":\"#00ff00\"}}}\x1b\\Newbie\x1b]8;;\x1b\\ channel"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto shownColor = [&, line = linkLine, col = linkCol]() {
      return console->buffer.buffer.at(line).at(col).foreground();
    };
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] { mpHost->setCaretEnabled(false); });

    console->mUpperPane->setCaretPosition(linkLine, linkCol);
    QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(console->mUpperPane, &activate);
    QVERIFY(console->buffer.isLinkSelected(linkId));
    QVERIFY2(shownColor() == QColor(0x00, 0xff, 0x00), "toggling the selection took the focus style off the focused link");

    console->mUpperPane->setCaretPosition(linkLine, linkCol + qsl("Newbie ").size());
    QCOMPARE(shownColor(), QColor(0xff, 0x00, 0x00));
  }

  void test_DisabledOutranksSelectedFromTheStart_data() {
    QTest::addColumn<QString>("selection");

    QTest::newRow("in a group") << qsl("{\"group\":\"ranks\",\"value\":\"a\",\"selected\":true,\"disabled\":true}");
    QTest::newRow("no group") << qsl("{\"selected\":true,\"disabled\":true}");
    QTest::newRow("disabled without a group") << qsl("{\"disabled\":true}");
  }

  void test_DisabledOutranksSelectedFromTheStart() {
    QFETCH(QString, selection);

    injectData(qsl("\x1b]8;;send:look?config={\"selection\":%1,\"style\":{\"selected\":{\"color\":\"#00ff00\"},\"disabled\":{\"color\":\"#808080\"}}}\x1b\\Off\x1b]8;;\x1b\\").arg(selection));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    QCOMPARE(console->buffer.getLinkState(linkId), Mudlet::HyperlinkStyling::StateDisabled);
    QCOMPARE(console->buffer.buffer.at(linkLine).at(linkCol).foreground(), QColor(0x80, 0x80, 0x80));
  }

  // The flush marker splits the link's text, and held text commits apart from the link's own line
  void test_DisabledStyleSurvivesTheLinkBeingSplit() {
    TMainConsole *console = mpHost->mainConsoleView();
    const QString link = qsl("\x1b]8;;send:look?config={\"disabled\":true,\"style\":{\"disabled\":{\"color\":\"#808080\"}}}\x1b\\");

    feedFromServer(link + qsl("FLUSHED \r"));
    feedFromServer(qsl("REST\x1b]8;;\x1b\\\n"));
    int line = lineStartingWith(qsl("REST"));
    QVERIFY2(line >= 1, qPrintable(allBufferText()));
    QCOMPARE(console->buffer.buffer.at(line).at(0).foreground(), QColor(0x80, 0x80, 0x80));
    const int flushedLine = lineStartingWith(qsl("FLUSHED"));
    QVERIFY2(flushedLine >= 0, qPrintable(allBufferText()));
    QCOMPARE(console->buffer.buffer.at(flushedLine).at(0).foreground(), QColor(0x80, 0x80, 0x80));

    undoServerWrap();
    feedFromServer(QString(64, QLatin1Char('x')) + qsl(" alpha\n"));
    feedFromServer(qsl("- ") + link + qsl("listed\x1b]8;;\x1b\\\n"));
    line = lineStartingWith(qsl("- listed"));
    QVERIFY2(line >= 0, qPrintable(allBufferText()));
    QCOMPARE(console->buffer.buffer.at(line).at(2).foreground(), QColor(0x80, 0x80, 0x80));
  }

  void test_DisabledStyleKeepsTheTextsOwnFormatting() {
    injectData(qsl("\x1b[0m\x1b]8;;send:look?config={\"disabled\":true,\"style\":{\"disabled\":{\"color\":\"#808080\"}}}\x1b\\\x1b[1mOff\x1b[22m\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    const TChar &ch = console->buffer.buffer.at(std::get<0>(*pos)).at(std::get<1>(*pos));
    QCOMPARE(ch.foreground(), QColor(0x80, 0x80, 0x80));
    QVERIFY2(ch.allDisplayAttributes() & TChar::Bold, "the disabled style cleared the game's bold");
  }

  void test_PressingADisabledLinkLeavesItAsPrinted() {
    injectData(qsl("\x1b[0m\x1b]8;;send:look?config={\"disabled\":true,\"style\":{\"disabled\":{\"strikethrough\":true}}}\x1b\\\x1b[1mOff\x1b[22m\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    const auto attributes = [&, line = linkLine, col = linkCol]() {
      return console->buffer.buffer.at(line).at(col).allDisplayAttributes();
    };
    QVERIFY(attributes() & TChar::StrikeOut);

    console->buffer.setActiveLink(linkId);
    QVERIFY2(attributes() & TChar::StrikeOut, "pressing the link dropped its disabled style");
    console->buffer.setActiveLink(0);
    QVERIFY2(attributes() & TChar::StrikeOut, "releasing the link dropped its disabled style");
    QVERIFY2(attributes() & TChar::Bold, "releasing the link cleared the game's bold");
    QCOMPARE(console->buffer.getLinkState(linkId), Mudlet::HyperlinkStyling::StateDisabled);
  }

  void test_DisabledLinkInAGroupKeepsTheTextsOwnFormatting() {
    injectData(qsl("\x1b[0m\x1b]8;;send:look?config={\"selection\":{\"group\":\"boldgroup\",\"value\":\"off\",\"disabled\":true},\"style\":{\"disabled\":{\"color\":\"#808080\"}}}\x1b\\\x1b[1mOff\x1b[22m\x1b]8;;\x1b\\"));
    injectData(qsl("after\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    const TChar &ch = console->buffer.buffer.at(std::get<0>(*pos)).at(std::get<1>(*pos));
    QCOMPARE(ch.foreground(), QColor(0x80, 0x80, 0x80));
    QVERIFY2(ch.allDisplayAttributes() & TChar::Bold, "the group's restyle cleared the game's bold");
  }

  void test_LinkThatIsNotDisabledStartsInTheDefaultState() {
    injectData(qsl("\x1b]8;;send:look?config={\"disabled\":false,\"style\":{\"disabled\":{\"color\":\"#808080\"}}}\x1b\\Open\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    QCOMPARE(console->buffer.getLinkState(linkId), Mudlet::HyperlinkStyling::StateDefault);
  }

  void test_LinkAttributes_DisabledState() {
    injectData(qsl("\x1b]8;;send:look\x1b\\Disabled Link\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();

    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;

    // Set link state to disabled
    console->buffer.setLinkState(linkId,
                                 Mudlet::HyperlinkStyling::StateDisabled);

    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    TAccessibleTextEdit accessible(pane);

    int offset = 0;
    for (int i = 0; i < linkLine; ++i) {
      offset += console->buffer.line(i).length() + 1;
    }
    offset += linkCol;

    int s = 0, e = 0;
    QString attrs = accessible.attributes(offset, &s, &e);
    QVERIFY2(
        attrs.contains(qsl("text-link-disabled:true;")),
        qPrintable(
            qsl("Expected 'text-link-disabled:true;' in attributes but got: %1")
                .arg(attrs)));
  }

  void test_LinkAttributes_SelectedState() {
    injectData(qsl("\x1b]8;;send:look\x1b\\Select Me\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();

    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;

    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    TAccessibleTextEdit accessible(pane);

    int offset = 0;
    for (int i = 0; i < linkLine; ++i) {
      offset += console->buffer.line(i).length() + 1;
    }
    offset += linkCol;

    // Before selecting: should not have selected attribute
    int s = 0, e = 0;
    QString attrsBefore = accessible.attributes(offset, &s, &e);
    QVERIFY2(!attrsBefore.contains(qsl("text-link-selected:true")),
             "Link should not show selected before being selected");

    // Mark as selected
    console->buffer.setLinkSelected(linkId, true);

    // After selecting: should have selected attribute
    QString attrsAfter = accessible.attributes(offset, &s, &e);
    QVERIFY2(attrsAfter.contains(qsl("text-link-selected:true;")),
             qPrintable(qsl("Expected 'text-link-selected:true;' after "
                            "selecting but got: %1")
                            .arg(attrsAfter)));
  }

  void test_LinkAttributes_UrlSanitization() {
    injectData(
        qsl("\x1b]8;;https://example.com:8080/path\x1b\\Look\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();

    auto pos = findFirstLinkPosition();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol] = *pos;

    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    TAccessibleTextEdit accessible(pane);

    int offset = 0;
    for (int i = 0; i < linkLine; ++i) {
      offset += console->buffer.line(i).length() + 1;
    }
    offset += linkCol;

    int s = 0, e = 0;
    QString attrs = accessible.attributes(offset, &s, &e);
    // Colons in the URL should be escaped as \:
    QVERIFY2(attrs.contains(qsl("\\:")),
             qPrintable(qsl("Expected escaped colons (\\:) in text-link "
                            "attribute but got: %1")
                            .arg(attrs)));
    // Verify the attribute does not contain an unescaped colon after
    // "text-link:" The "text-link:" prefix itself has an unescaped colon, but
    // colons within the URL value must be escaped
    int linkAttrStart = attrs.indexOf(qsl("text-link:"));
    QVERIFY(linkAttrStart >= 0);
    QString linkValue = attrs.mid(linkAttrStart + 10); // after "text-link:"
    int semiPos = linkValue.indexOf(QLatin1Char(';'));
    QVERIFY(semiPos > 0);
    linkValue = linkValue.left(semiPos);
    // Every colon in the value should be preceded by a backslash
    for (int i = 0; i < linkValue.size(); ++i) {
      if (linkValue.at(i) == QLatin1Char(':')) {
        QVERIFY2(i > 0 && linkValue.at(i - 1) == QLatin1Char('\\'),
                 qPrintable(qsl("Found unescaped colon in text-link value: %1")
                                .arg(linkValue)));
      }
    }
  }

  void test_LinkAttributes_SemicolonAndBackslashEscaping() {
    // URL contains semicolons and backslashes that must be escaped in
    // IAccessible2 text attributes
    injectData(qsl("\x1b]8;;https://example.com/"
                   "path;param\\extra\x1b\\Look\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();

    auto pos = findFirstLinkPosition();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol] = *pos;

    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    TAccessibleTextEdit accessible(pane);

    int offset = 0;
    for (int i = 0; i < linkLine; ++i) {
      offset += console->buffer.line(i).length() + 1;
    }
    offset += linkCol;

    int s = 0, e = 0;
    QString attrs = accessible.attributes(offset, &s, &e);

    // Extract the text-link value, skipping escaped semicolons (\;)
    int linkAttrStart = attrs.indexOf(qsl("text-link:"));
    QVERIFY(linkAttrStart >= 0);
    QString linkValue = attrs.mid(linkAttrStart + 10);
    int semiEnd = -1;
    for (int i = 0; i < linkValue.length(); ++i) {
      if (linkValue.at(i) == QLatin1Char(';') &&
          (i == 0 || linkValue.at(i - 1) != QLatin1Char('\\'))) {
        semiEnd = i;
        break;
      }
    }
    QVERIFY(semiEnd > 0);
    linkValue = linkValue.left(semiEnd);

    // Semicolons within the URL value should be escaped as \;
    QVERIFY2(linkValue.contains(qsl("\\;")),
             qPrintable(qsl("Expected escaped semicolons in text-link "
                            "value but got: %1")
                            .arg(linkValue)));
    // Backslashes within the URL value should be escaped as double backslash
    const QString escapedBackslash = qsl("\\\\");
    QVERIFY2(linkValue.contains(escapedBackslash),
             qPrintable(qsl("Expected escaped backslashes in text-link "
                            "value but got: %1")
                            .arg(linkValue)));
  }

  void test_LinkAttributes_GroupAttribute() {
    // Link with a selection group should expose text-link-group attribute
    QString config = qsl(
        R"({"selection":{"group":"combat","value":"sword","toggle":true}})");
    injectData(
        buildOsc8WithConfig(qsl("send:equip sword"), qsl("[Sword]"), config));

    TMainConsole *console = mpHost->mainConsoleView();

    auto pos = findFirstLinkPosition();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol] = *pos;

    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    TAccessibleTextEdit accessible(pane);

    int offset = 0;
    for (int i = 0; i < linkLine; ++i) {
      offset += console->buffer.line(i).length() + 1;
    }
    offset += linkCol;

    int s = 0, e = 0;
    QString attrs = accessible.attributes(offset, &s, &e);

    QVERIFY2(attrs.contains(qsl("text-link-group:")),
             qPrintable(qsl("Expected 'text-link-group:' in attributes "
                            "but got: %1")
                            .arg(attrs)));
    // The group value should contain the group name (may be escaped)
    QVERIFY2(attrs.contains(qsl("combat")),
             qPrintable(qsl("Expected group name 'combat' in attributes "
                            "but got: %1")
                            .arg(attrs)));
  }

  // =====================================================================
  // OSC 8 Hyperlink QAccessible::Description Tests
  // =====================================================================

  void test_Description_CaretOnLink() {
    QString config = qsl(
        R"({"tooltip":"A magical sword","menu":[{"View Details":"send:look sword"}]})");
    injectData(
        buildOsc8WithConfig(qsl("send:look sword"), qsl("[Sword]"), config));

    TMainConsole *console = mpHost->mainConsoleView();

    // Find the link position
    auto pos = findFirstLinkPosition();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol] = *pos;

    // Enable caret mode and move caret to the link
    mpHost->setCaretEnabled(true);
    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    pane->setCaretPosition(linkLine, linkCol);

    TAccessibleTextEdit accessible(pane);
    QString desc = accessible.text(QAccessible::Description);

    QVERIFY2(
        desc.contains(qsl("A magical sword")),
        qPrintable(
            qsl("Expected tooltip in Description but got: '%1'").arg(desc)));

    // Cleanup: disable caret mode
    mpHost->setCaretEnabled(false);
  }

  void test_Description_CaretNotOnLink() {
    injectData(qsl("Plain text with no links"));

    TMainConsole *console = mpHost->mainConsoleView();

    // Enable caret mode, caret at line 0 col 0 (plain text)
    mpHost->setCaretEnabled(true);
    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    pane->setCaretPosition(0, 0);

    TAccessibleTextEdit accessible(pane);
    QString desc = accessible.text(QAccessible::Description);

    QVERIFY(desc.isEmpty());

    // Cleanup
    mpHost->setCaretEnabled(false);
  }

  // =====================================================================
  // OSC 8 attributes() run-range / caret-cell isolation Tests
  // =====================================================================

  // Helper: compute the offset of a (line, column) position the same way the
  // accessible interface does it (one '\n' per line break).
  int offsetForPosition(TMainConsole *console, int line, int column) {
    int offset = 0;
    for (int i = 0; i < line; ++i) {
      offset += console->buffer.line(i).length() + 1;
    }
    return offset + column;
  }

  void test_Attributes_RunRangeCoversFullLink() {
    // A whole link run should be returned in a single attributes() call
    // (start..end describe the contiguous range with these attributes).
    injectData(qsl("\x1b]8;;https://example.com\x1b\\Click me\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;

    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    TAccessibleTextEdit accessible(pane);

    const int offset = offsetForPosition(console, linkLine, linkCol);
    int startOffset = -1, endOffset = -1;
    QString attrs = accessible.attributes(offset, &startOffset, &endOffset);

    QVERIFY2(attrs.contains(qsl("text-link:")),
             qPrintable(qsl("Expected link attributes; got: %1").arg(attrs)));

    // The reported range must include the queried offset and stay within the
    // link span on this line.
    QVERIFY2(startOffset <= offset && offset < endOffset,
             qPrintable(qsl("Range [%1,%2) must include offset %3")
                            .arg(startOffset)
                            .arg(endOffset)
                            .arg(offset)));

    // Every column inside [startCol, endCol) on this line must belong to the
    // same linkId, otherwise the run-expansion crossed a boundary.
    const int lineStart = offsetForPosition(console, linkLine, 0);
    for (int o = startOffset; o < endOffset; ++o) {
      const int col = o - lineStart;
      QVERIFY2(col >= 0 && col < console->buffer.line(linkLine).length(),
               "run range should not cross a line boundary");
      QCOMPARE(console->buffer.getLinkIndexAt(linkLine, col), linkId);
    }
  }

  void test_Attributes_RunRangeStopsAtLinkBoundary() {
    // " " between "X" and the link must not be merged with the link's run.
    injectData(qsl("X \x1b]8;;https://example.com\x1b\\L\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    QVERIFY2(linkCol >= 1, "Link should be preceded by plain text");

    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    TAccessibleTextEdit accessible(pane);

    // Query attributes at the plain-text character immediately before the link.
    const int plainOffset = offsetForPosition(console, linkLine, linkCol - 1);
    int s = -1, e = -1;
    QString plainAttrs = accessible.attributes(plainOffset, &s, &e);
    QVERIFY2(!plainAttrs.contains(qsl("text-link:")),
             "Plain text before link should not have link attributes");
    // The run from the plain-text query must end at or before the link starts.
    const int linkOffset = offsetForPosition(console, linkLine, linkCol);
    QVERIFY2(e <= linkOffset,
             qPrintable(qsl("Plain run [%1,%2) leaked into link starting at %3")
                            .arg(s)
                            .arg(e)
                            .arg(linkOffset)));
  }

  void test_Attributes_CaretCellIsolatedFromRun() {
    // The caret cell renders inverted; it must not be merged into a
    // neighbouring run even when they otherwise share styling.
    injectData(qsl("\x1b]8;;https://example.com\x1b\\Hello\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;

    mpHost->setCaretEnabled(true);
    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    // Park the caret on the second character of the link.
    pane->setCaretPosition(linkLine, linkCol + 1);

    TAccessibleTextEdit accessible(pane);

    const int caretOffset = offsetForPosition(console, linkLine, linkCol + 1);
    int sCaret = -1, eCaret = -1;
    QString attrsCaret = accessible.attributes(caretOffset, &sCaret, &eCaret);
    QVERIFY2(attrsCaret.contains(qsl("text-link:")),
             "Caret-on-link should still report link attributes");
    // The caret cell's range must be just the caret cell, not the whole link.
    QCOMPARE(eCaret - sCaret, 1);

    // The character before the caret must form its own run that ends at the
    // caret cell (does not engulf it).
    const int beforeOffset = offsetForPosition(console, linkLine, linkCol);
    int sBefore = -1, eBefore = -1;
    accessible.attributes(beforeOffset, &sBefore, &eBefore);
    QVERIFY2(eBefore == caretOffset,
             qPrintable(qsl("Run before caret should end at caret offset %1, "
                            "got [%2,%3)")
                            .arg(caretOffset)
                            .arg(sBefore)
                            .arg(eBefore)));

    mpHost->setCaretEnabled(false);
  }

  // =====================================================================
  // OSC 8 link navigation key Tests
  // =====================================================================

  void test_FindLink_WrapForward() {
    // With only one link in the buffer, starting from after it we should wrap
    // to the start and rediscover the same link (and report wrapped == true).
    injectData(qsl("\x1b]8;;send:look\x1b\\Look\x1b]8;;\x1b\\ trailing text"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    Q_UNUSED(linkLine);
    Q_UNUSED(linkCol);

    // Scan forward starting at a position past the only link: the search must
    // fall through to the wrap-around branch and rediscover the same link.
    const int lastLine = console->buffer.getLastLineNumber();
    const int lastCol = console->buffer.line(lastLine).length() - 1;
    int outLine2 = -1, outCol2 = -1;
    bool wrapped2 = false;
    bool found2 = console->buffer.findNextLink(lastLine, lastCol, outLine2,
                                               outCol2, &wrapped2);
    QVERIFY2(found2, "findNextLink with wrap should rediscover the only link");
    QVERIFY2(wrapped2, "wrapped should be set to true when the search wrapped");
    QCOMPARE(console->buffer.getLinkIndexAt(outLine2, outCol2), linkId);
  }

  void test_FindLink_WrapBackward() {
    // Place the link on a later line so that a backward search from line 0
    // exhausts the pre-start range and falls through to the wrap path.
    injectData(qsl("plain leading line"));
    injectData(qsl("\x1b]8;;send:look\x1b\\Look\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY2(pos.has_value(), "Expected to find a link in the buffer");
    auto [linkLine, linkCol, linkId] = *pos;
    QVERIFY2(linkLine > 0,
             "Test setup expects the link on a line after the leading text");
    Q_UNUSED(linkCol);

    // Searching backward from the very start of the buffer must wrap to find
    // the only link further down the buffer.
    int outLine = -1, outCol = -1;
    bool wrapped = false;
    bool found =
        console->buffer.findPreviousLink(0, 0, outLine, outCol, &wrapped);
    QVERIFY2(found,
             "findPreviousLink with wrap should rediscover the only link");
    QVERIFY2(wrapped,
             "wrapped should be set to true when backward search wrapped");
    QCOMPARE(outLine, linkLine);
    QCOMPARE(console->buffer.getLinkIndexAt(outLine, outCol), linkId);
  }

  // A closing popup can leave the window inactive, and only the active window's focus widget hears a popup open
  bool focusPaneInActiveWindow(TTextEdit *pane) {
    mudlet::self()->show();
    pane->window()->activateWindow();
    pane->setFocus();
    return QTest::qWaitFor([pane] { return QApplication::activeWindow() == pane->window() && pane->hasFocus(); }, 3000);
  }

  // The pane's own menu only borrows the focus, so caret mode stays on, and the menu must still get the keys
  void test_ALinkMenuLeavesCaretModeOn() {
    injectData(qsl("\x1b]8;;send:look?config={\"menu\":[{\"Look\":\"send:look\"},{\"Wield\":\"send:wield\"}]}\x1b\\Sword\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());

    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] {
      if (mpHost->caretEnabled()) {
        mpHost->setCaretEnabled(false);
      }
    });
    TTextEdit *pane = console->mUpperPane;
    QVERIFY(focusPaneInActiveWindow(pane));
    pane->setCaretPosition(std::get<0>(*pos), std::get<1>(*pos));
    QKeyEvent menuKey(QEvent::KeyPress, Qt::Key_Menu, Qt::NoModifier);
    QApplication::sendEvent(pane, &menuKey);

    QMenu *menu = pane->findChild<QMenu *>();
    QVERIFY2(menu && menu->isVisible(), "the Menu key did not open the link's menu");
    const auto closeMenu = qScopeGuard([pane] {
      if (QMenu *open = pane->findChild<QMenu *>()) {
        open->close();
      }
    });
    QVERIFY2(mpHost->caretEnabled(), "opening the menu took the player out of caret mode");

    // Through the window, as a real key arrives: caret mode's keyboard grab would otherwise beat the menu to it
    const int caretLine = pane->mpCaret->mCaretLine;
    QTest::keyClick(pane->window()->windowHandle(), Qt::Key_Down);
    QVERIFY2(menu->activeAction(), "the menu did not get the key");
    QCOMPARE(pane->mpCaret->mCaretLine, caretLine);

    menu->close();
    QTRY_VERIFY(!pane->findChild<QMenu *>());
    QVERIFY2(mpHost->caretEnabled(), "closing the menu took the player out of caret mode");
    QVERIFY2(pane->hasFocus() || !QApplication::activeWindow(), "the pane did not get the focus back");
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
    // The test platform leaves the window inactive when a popup closes, so never hands the focus back itself
    QFocusEvent focusBack(QEvent::FocusIn, Qt::PopupFocusReason);
    QApplication::sendEvent(pane, &focusBack);
    QCOMPARE(QWidget::keyboardGrabber(), pane);
#endif
  }

  // A menu that isn't the pane's, such as the menu bar's, may open a dialog, which the keyboard grab would keep keys from
  void test_AnotherWidgetsMenuStillEndsCaretMode() {
    mpHost->setCaretEnabled(true);
    const auto caretOff = qScopeGuard([this] {
      if (mpHost->caretEnabled()) {
        mpHost->setCaretEnabled(false);
      }
    });
    TTextEdit *pane = mpHost->mainConsoleView()->mUpperPane;
    QVERIFY(focusPaneInActiveWindow(pane));

    QMenu menu(pane->window());
    menu.addAction(qsl("Elsewhere"));
    menu.popup(pane->mapToGlobal(QPoint(1, 1)));
    const auto closeMenu = qScopeGuard([&menu] { menu.close(); });
    QVERIFY2(!mpHost->caretEnabled(), "a menu that was not the pane's left caret mode on");
  }

  void test_KeyNav_CtrlBracketRight_MovesToNextLink() {
    injectData(qsl("\x1b]8;;send:north\x1b\\North\x1b]8;;\x1b\\ - "
                   "\x1b]8;;send:south\x1b\\South\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto first = findNthDistinctLinkPosition(1);
    auto second = findNthDistinctLinkPosition(2);
    QVERIFY(first.has_value() && second.has_value());
    auto [firstLine, firstCol, firstLinkId] = *first;
    auto [secondLine, secondCol, secondLinkId] = *second;
    Q_UNUSED(firstLinkId);

    mpHost->setCaretEnabled(true);
    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    pane->setCaretPosition(firstLine, firstCol);

    QKeyEvent press(QEvent::KeyPress, Qt::Key_BracketRight,
                    Qt::ControlModifier);
    QApplication::sendEvent(pane, &press);

    QCOMPARE(pane->mpCaret->mCaretLine, secondLine);
    QCOMPARE(pane->mpCaret->mCaretColumn, secondCol);
    QCOMPARE(console->buffer.getFocusedLink(), secondLinkId);

    mpHost->setCaretEnabled(false);
  }

  void test_KeyNav_CtrlBracketLeft_MovesToPreviousLink() {
    injectData(qsl("\x1b]8;;send:north\x1b\\North\x1b]8;;\x1b\\ - "
                   "\x1b]8;;send:south\x1b\\South\x1b]8;;\x1b\\"));

    TMainConsole *console = mpHost->mainConsoleView();
    auto first = findNthDistinctLinkPosition(1);
    auto second = findNthDistinctLinkPosition(2);
    QVERIFY(first.has_value() && second.has_value());
    auto [firstLine, firstCol, firstLinkId] = *first;
    auto [secondLine, secondCol, secondLinkId] = *second;
    Q_UNUSED(secondLinkId);

    mpHost->setCaretEnabled(true);
    TTextEdit *pane = console->mUpperPane;
    QVERIFY(pane);
    pane->setCaretPosition(secondLine, secondCol);

    QKeyEvent press(QEvent::KeyPress, Qt::Key_BracketLeft, Qt::ControlModifier);
    QApplication::sendEvent(pane, &press);

    QCOMPARE(pane->mpCaret->mCaretLine, firstLine);
    QCOMPARE(pane->mpCaret->mCaretColumn, firstCol);
    QCOMPARE(console->buffer.getFocusedLink(), firstLinkId);

    mpHost->setCaretEnabled(false);
  }

  // An OSC 8 sequence that opens a link replaces one still open, as the OSC 8
  // spec has it, even when Mudlet then rejects the new one: the text after it
  // must not join the open link, nor take on the rejected link's config.
  void test_ARejectedLinkEndsTheOpenOne_data() {
    QTest::addColumn<QString>("rejectedLink");

    QTest::newRow("unsupported scheme")
        << qsl("\x1b]8;;gmcp:Foo\x1b\\");
    QTest::newRow("unsupported scheme with a spoiler")
        << qsl("\x1b]8;;gmcp:Foo?config={\"spoiler\":true}\x1b\\");
    QTest::newRow("unsupported scheme with a selection")
        << qsl("\x1b]8;;gmcp:Foo?config={\"selection\":{\"group\":\"g\",\"value\":\"v\",\"selected\":true}}\x1b\\");
  }

  void test_ARejectedLinkEndsTheOpenOne() {
    QFETCH(QString, rejectedLink);

    injectData(qsl("REJECTED \x1b]8;;send:look\x1b\\Look ") + rejectedLink +
               qsl("more\x1b]8;;\x1b\\ after\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int line = lineStartingWith(qsl("REJECTED"));
    QVERIFY(line >= 0);
    QCOMPARE(console->buffer.line(line), qsl("REJECTED Look more after"));

    const int lookLink = console->buffer.getLinkIndexAt(line, 9);
    QVERIFY2(lookLink > 0, "the link that was open is no longer a link");
    QCOMPARE(console->getLinkStore().getLinksConst(lookLink),
             QStringList(qsl("send(%1, false)").arg(LuaLiteral::quote(qsl("look")))));
    QCOMPARE(console->buffer.getLinkIndexAt(line, 14), 0);
    QVERIFY(!console->buffer.isLinkSelected(lookLink));
  }

  // The link that is ended gets its own config, whichever link replaced it
  void test_AReplacedLinkKeepsItsOwnConfig_data() {
    QTest::addColumn<QString>("nextLink");
    QTest::addColumn<bool>("nextIsALink");

    QTest::newRow("rejected") << qsl("\x1b]8;;gmcp:Foo\x1b\\") << false;
    QTest::newRow("accepted") << qsl("\x1b]8;;send:b\x1b\\") << true;
  }

  void test_AReplacedLinkKeepsItsOwnConfig() {
    QFETCH(QString, nextLink);
    QFETCH(bool, nextIsALink);

    injectData(qsl("SPOIL \x1b]8;;send:a?config={\"spoiler\":true}\x1b\\A ") +
               nextLink + qsl("more\x1b]8;;\x1b\\\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int line = lineStartingWith(qsl("SPOIL"));
    QVERIFY(line >= 0);
    QCOMPARE(console->buffer.line(line), qsl("SPOIL   more"));

    const int spoiler = console->buffer.getLinkIndexAt(line, 6);
    QVERIFY(spoiler > 0);
    const int next = console->buffer.getLinkIndexAt(line, 8);
    QCOMPARE(next > 0, nextIsALink);
    QVERIFY(next != spoiler);
  }

  // A preset definition registers a style and opens no link, so the open
  // link carries on through it
  void test_APresetDefinitionLeavesTheOpenLink() {
    injectData(qsl("PRESETMID \x1b]8;;send:a\x1b\\A \x1b]8;;preset:mid?config={\"s\":{\"c\":\"red\"}}\x1b\\B\x1b]8;;\x1b\\\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int line = lineStartingWith(qsl("PRESETMID"));
    QVERIFY(line >= 0);
    const int link = console->buffer.getLinkIndexAt(line, 10);
    QVERIFY(link > 0);
    QCOMPARE(console->buffer.getLinkIndexAt(line, 12), link);
  }

  // Whichever of an MXP link and an OSC 8 link opened inside the other takes
  // the text it wraps, and the outer one takes back the text after it
  void test_Osc8LinkInsideAnMxpLink_data() {
    QTest::addColumn<QString>("inside");
    // What the second y sends, or empty when it is the MXP link's again
    QTest::addColumn<QString>("secondSends");

    QTest::newRow("one link")
        << qsl("\x1b]8;;send:look\x1b\\yy\x1b]8;;\x1b\\") << qsl("look");
    QTest::newRow("two links")
        << qsl("\x1b]8;;send:look\x1b\\y\x1b]8;;send:read\x1b\\y\x1b]8;;\x1b\\") << qsl("read");
    QTest::newRow("a rejected link after an accepted one")
        << qsl("\x1b]8;;send:look\x1b\\y\x1b]8;;gmcp:Foo\x1b\\y\x1b]8;;\x1b\\") << QString();
  }

  void test_Osc8LinkInsideAnMxpLink() {
    QFETCH(QString, inside);
    QFETCH(QString, secondSends);
    forceMxpOn();

    feedFromServer(qsl("MXPOSC <SEND \"north\">xx ") + inside +
                   qsl(" ww</SEND> after\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int line = lineStartingWith(qsl("MXPOSC"));
    QVERIFY(line >= 0);
    QCOMPARE(console->buffer.line(line), qsl("MXPOSC xx yy ww after"));

    const int sendLink = console->buffer.getLinkIndexAt(line, 7);
    QVERIFY2(sendLink > 0, "the MXP link's text is not a link");
    QCOMPARE(console->getLinkStore().getLinksConst(sendLink),
             QStringList(qsl("send(%1)").arg(LuaLiteral::quote(qsl("north")))));
    const int osc8Link = console->buffer.getLinkIndexAt(line, 10);
    QVERIFY2(osc8Link > 0 && osc8Link != sendLink,
             "the OSC 8 link's text is not its own link");
    QCOMPARE(console->getLinkStore().getLinksConst(osc8Link),
             QStringList(qsl("send(%1, false)").arg(LuaLiteral::quote(qsl("look")))));
    const int secondLink = console->buffer.getLinkIndexAt(line, 11);
    if (secondSends.isEmpty()) {
      QCOMPARE(secondLink, sendLink);
    } else {
      QVERIFY2(secondLink > 0 && secondLink != sendLink,
               "the second y is not an OSC 8 link");
      QCOMPARE(console->getLinkStore().getLinksConst(secondLink),
               QStringList(qsl("send(%1, false)").arg(LuaLiteral::quote(secondSends))));
    }
    QCOMPARE(console->buffer.getLinkIndexAt(line, 12), sendLink);
    QCOMPARE(console->buffer.getLinkIndexAt(line, 13), sendLink);
    QCOMPARE(console->buffer.getLinkIndexAt(line, 16), 0);
  }

  void test_MxpLinkInsideAnOsc8Link() {
    forceMxpOn();

    feedFromServer(qsl("OSCMXP \x1b]8;;send:look\x1b\\aa <SEND \"north\">xx</SEND> bb\x1b]8;;\x1b\\ after\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int line = lineStartingWith(qsl("OSCMXP"));
    QVERIFY(line >= 0);
    QCOMPARE(console->buffer.line(line), qsl("OSCMXP aa xx bb after"));

    const int osc8Link = console->buffer.getLinkIndexAt(line, 7);
    QVERIFY2(osc8Link > 0, "the OSC 8 link's text is not a link");
    const int sendLink = console->buffer.getLinkIndexAt(line, 10);
    QVERIFY2(sendLink > 0 && sendLink != osc8Link,
             "the MXP link's text is not its own link");
    QCOMPARE(console->getLinkStore().getLinksConst(sendLink),
             QStringList(qsl("send(%1)").arg(LuaLiteral::quote(qsl("north")))));
    QCOMPARE(console->buffer.getLinkIndexAt(line, 13), osc8Link);
    QCOMPARE(console->buffer.getLinkIndexAt(line, 16), 0);
  }


  // An OSC 8 link the game never closes used to stay open for the rest of the
  // session: every later line carried its id, so a click anywhere ran a command
  // the server chose, on text that looks exactly like ordinary output. The link
  // is bounded to the line it began on, the way the MXP parser resets per line
  // and an abandoned CSI is dropped.
  void test_AnUnclosedHyperlinkDoesNotClaimLaterLines() {
    injectData(qsl("\x1b]8;;send:unclosed\x1b\\click me"));
    injectData(qsl("FOLLOWING LINE"));
    injectData(qsl("LATER LINE"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int lastLine = console->buffer.getLastLineNumber();
    // The three lines before the last, which is left empty by the final newline.
    const int laterLine = lastLine - 1;
    const int followingLine = lastLine - 2;
    const int linkLine = lastLine - 3;

    QCOMPARE(console->buffer.line(followingLine).trimmed(), qsl("FOLLOWING LINE"));
    QCOMPARE(console->buffer.line(laterLine).trimmed(), qsl("LATER LINE"));

    QVERIFY2(console->buffer.getLinkIndexAt(linkLine, 0) > 0,
             "the text the game did mark as a link is no longer a link at all");
    QCOMPARE(console->buffer.getLinkIndexAt(followingLine, 0), 0);
    QCOMPARE(console->buffer.getLinkIndexAt(laterLine, 0), 0);
  }

  // The same line-end ending finalises the link rather than dropping what it
  // asked for: a spoiler whose closing sequence never arrives still has its
  // text set aside and masked on the line it was on, where clearing the state
  // alone would have left the spoiler on show.
  void test_AnUnclosedSpoilerIsStillMaskedOnItsLine() {
    injectData(qsl("\x1b]8;;send:reveal?config={\"spoiler\":true}\x1b\\SECRET"));
    injectData(qsl("AFTER THE SPOILER"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int lastLine = console->buffer.getLastLineNumber();
    const int afterLine = lastLine - 1;
    const int spoilerLine = lastLine - 2;

    QCOMPARE(console->buffer.line(afterLine).trimmed(), qsl("AFTER THE SPOILER"));
    const int spoilerLinkId = console->buffer.getLinkIndexAt(spoilerLine, 0);
    QVERIFY2(spoilerLinkId > 0, "the spoiler text the game marked is no longer a link");
    QVERIFY2(console->buffer.isSpoilerUnrevealed(spoilerLinkId),
             "the spoiler was not set aside, so its text is on show");
    QVERIFY2(!console->buffer.line(spoilerLine).contains(qsl("SECRET")),
             "the spoiler's own text is still visible on the line");
    QCOMPARE(console->buffer.getLinkIndexAt(afterLine, 0), 0);
  }

  // The carriage return cTelnet appends when the game falls quiet part way
  // through a line is not the end of the line, so a link it lands in must
  // carry on into the text that arrives after it.
  void test_AFlushMarkerDoesNotEndAnOpenHyperlink_data() {
    QTest::addColumn<QString>("firstPacket");
    QTest::addColumn<QString>("secondPacket");
    QTest::addColumn<QString>("secondPart");

    QTest::newRow("inside the link text")
        << qsl("\x1b]8;;send:split\x1b\\FLUSHED \r")
        << qsl("REST\x1b]8;;\x1b\\\n")
        << qsl("REST");
    QTest::newRow("right after the opening sequence")
        << qsl("\x1b]8;;send:split\x1b\\\r")
        << qsl("WHOLE LINK\x1b]8;;\x1b\\\n")
        << qsl("WHOLE LINK");
  }

  void test_AFlushMarkerDoesNotEndAnOpenHyperlink() {
    QFETCH(QString, firstPacket);
    QFETCH(QString, secondPacket);
    QFETCH(QString, secondPart);

    feedFromServer(firstPacket);
    feedFromServer(secondPacket);

    TMainConsole *console = mpHost->mainConsoleView();
    const int secondLine = lineStartingWith(secondPart);
    QVERIFY2(secondLine >= 0, qPrintable(qsl("'%1' never reached the buffer: '%2'").arg(secondPart, allBufferText())));
    QVERIFY2(console->buffer.getLinkIndexAt(secondLine, 0) > 0,
             "the text after the flush marker is no longer part of the link");
  }

  // A line the game wrapped is held back and joined onto the rest, and a link
  // broken by that wrap belongs to the one line the player sees.
  void test_AHyperlinkTheGameWrapsCarriesOnIntoTheJoinedLine() {
    undoServerWrap();
    const QString padding(64, QLatin1Char('x'));
    feedFromServer(padding + qsl(" \x1b]8;;send:wrapped\x1b\\alpha\n"));
    feedFromServer(qsl("beta tail.\x1b]8;;\x1b\\\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int joinedLine = lineStartingWith(padding);
    QVERIFY2(joinedLine >= 0, qPrintable(qsl("the wrapped line never reached the buffer: '%1'").arg(allBufferText())));
    QCOMPARE(console->buffer.line(joinedLine), padding + qsl(" alpha beta tail."));
    const int linkId = console->buffer.getLinkIndexAt(joinedLine, 65);
    QVERIFY2(linkId > 0, "the half of the link before the wrap is not a link");
    QCOMPARE(console->buffer.getLinkIndexAt(joinedLine, 71), linkId);
    QCOMPARE(console->buffer.getLinkIndexAt(joinedLine, 76), linkId);
  }

  // A link opened after the held text counts its columns from where it
  // opened, so they have to move along by the held text once it is joined on
  // in front - or masking a spoiler there blanks the start of the line instead.
  void test_ASpoilerAfterHeldTextIsMaskedWhereItLandsInTheJoinedLine() {
    undoServerWrap();
    const QString heldText = QString(64, QLatin1Char('x')) + qsl(" alpha");
    feedFromServer(heldText + qsl("\n"));
    feedFromServer(qsl("\x1b]8;;send:reveal?config={\"spoiler\":true}\x1b\\beta tail.\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int joinedLine = lineStartingWith(heldText);
    QVERIFY2(joinedLine >= 0, qPrintable(qsl("the held text is missing or was masked: '%1'").arg(allBufferText())));
    QCOMPARE(console->buffer.line(joinedLine), heldText + qsl(" ") + QString(10, QLatin1Char(' ')));
    QCOMPARE(console->buffer.getLinkIndexAt(joinedLine, 0), 0);
    QVERIFY2(console->buffer.getLinkIndexAt(joinedLine, 71) > 0, "the spoiler text is no longer a link");
  }

  // Held text that turns out to be a whole line takes a link it opened with
  // it: the line after is not clickable, and a spoiler is masked on its own
  // line rather than at its columns on the next one.
  void test_AHyperlinkEndsWithHeldTextThatIsCommittedAlone() {
    undoServerWrap();
    const QString padding(64, QLatin1Char('x'));
    feedFromServer(padding + qsl(" \x1b]8;;send:reveal?config={\"spoiler\":true}\x1b\\alpha\n"));
    // a list entry is never the continuation of the line above
    feedFromServer(qsl("- a list entry\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int heldLine = lineStartingWith(padding);
    const int nextLine = lineStartingWith(qsl("- a list entry"));
    QVERIFY2(heldLine >= 0 && nextLine >= 0, qPrintable(qsl("a line is missing: '%1'").arg(allBufferText())));
    QCOMPARE(console->buffer.line(heldLine), padding + qsl(" ") + QString(5, QLatin1Char(' ')));
    QVERIFY2(console->buffer.getLinkIndexAt(heldLine, 65) > 0, "the spoiler text is no longer a link");
    for (int column = 0; column < console->buffer.line(nextLine).size(); ++column) {
      QCOMPARE(console->buffer.getLinkIndexAt(nextLine, column), 0);
    }
  }

  // A link closed while text is held back cannot know its columns in the
  // joined line yet, so it is registered once the join is settled, at the
  // columns the held text moved it to - not where a reveal would write over
  // the held text.
  void test_AClosedLinkBehindHeldTextIsRegisteredWhereTheJoinPutsIt() {
    undoServerWrap();
    const QString heldText = QString(64, QLatin1Char('x')) + qsl(" alpha");
    feedFromServer(heldText + qsl("\n"));
    feedFromServer(qsl("\x1b]8;;send:hide?config={\"visibility\":{\"action\":\"reveal\",\"delay\":20000}}\x1b\\beta\x1b]8;;\x1b\\ tail.\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int joinedLine = lineStartingWith(heldText);
    QVERIFY2(joinedLine >= 0, qPrintable(qsl("the held text never reached the buffer: '%1'").arg(allBufferText())));
    // Concealed where the link landed: the held text in front is untouched
    QCOMPARE(console->buffer.line(joinedLine), heldText + qsl("      tail."));
    const int linkId = console->buffer.getLinkIndexAt(joinedLine, 71);
    QVERIFY2(linkId > 0, "the link text is no longer a link");
    QVERIFY(console->getHyperlinkVisibilityManager().trackedLinkIds().contains(linkId));
  }

  bool bufferShows(const QString &text) {
    TBuffer &buffer = mpHost->mainConsoleView()->buffer;
    for (int line = 0; line <= buffer.getLastLineNumber(); ++line) {
      if (buffer.line(line).contains(text)) {
        return true;
      }
    }
    return false;
  }

  QString expireLink(const QString &action, const QString &settings) {
    return qsl("\x1b]8;;send:look?config={\"visibility\":{\"action\":\"%1\",%2}}\x1b\\Hint\x1b]8;;\x1b\\").arg(action, settings);
  }

  void test_Osc8ExpireEventsCountFromWhenALinkIsPrinted_data() {
    QTest::addColumn<QString>("action");
    QTest::addColumn<QString>("event");

    for (const QString &action : {qsl("conceal"), qsl("reveal"), qsl("reveal-then-conceal")}) {
      for (const QString &event : {qsl("input"), qsl("prompt"), qsl("output")}) {
        QTest::addRow("%s on %s", qPrintable(action), qPrintable(event)) << action << event;
      }
    }
  }

  void test_Osc8ExpireEventsCountFromWhenALinkIsPrinted() {
    QFETCH(QString, action);
    QFETCH(QString, event);
    const bool startsVisible = action == qsl("conceal");

    injectData(expireLink(action, qsl("\"expire\":{\"%1\":true,\"outputDelay\":30}").arg(event)));
    auto &manager = mpHost->mainConsoleView()->getHyperlinkVisibilityManager();
    QCOMPARE(bufferShows(qsl("Hint")), startsVisible);

    if (event == qsl("input")) {
      manager.onUserInput();
    } else if (event == qsl("prompt")) {
      manager.onPromptReceived();
      QVERIFY2(bufferShows(qsl("Hint")) == startsVisible, "the prompt ending the link's own output counted");
      manager.onPromptReceived();
    } else {
      QTest::qWait(60ms);
      manager.onDataReceived();
    }
    QCOMPARE(bufferShows(qsl("Hint")), !startsVisible);
  }

  void test_Osc8ExpiredRevealThenConcealHidesWhenClicked() {
    injectData(expireLink(qsl("reveal-then-conceal"), qsl("\"expire\":{\"input\":true}")));
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    const int linkId = std::get<2>(*pos);
    auto &manager = mpHost->mainConsoleView()->getHyperlinkVisibilityManager();

    QVERIFY2(!bufferShows(qsl("Hint")), "a link waiting for an event showed at once");
    manager.onUserInput();
    QVERIFY(bufferShows(qsl("Hint")));
    manager.onLinkClicked(linkId);
    QVERIFY(!bufferShows(qsl("Hint")));
  }

  void test_Osc8ClickingAConcealLinkWithExpireHidesItAtOnce() {
    injectData(expireLink(qsl("conceal"), qsl("\"expire\":{\"input\":true}")));
    auto pos = findFirstLinkPositionWithId();
    QVERIFY(pos.has_value());
    QVERIFY(bufferShows(qsl("Hint")));
    mpHost->mainConsoleView()->getHyperlinkVisibilityManager().onLinkClicked(std::get<2>(*pos));
    QVERIFY(!bufferShows(qsl("Hint")));
  }

  void test_Osc8AnExpireEventBeatsTheDelay_data() {
    QTest::addColumn<QString>("action");
    QTest::addColumn<bool>("showsAfterwards");

    QTest::newRow("conceal") << qsl("conceal") << false;
    QTest::newRow("reveal") << qsl("reveal") << true;
  }

  void test_Osc8AnExpireEventBeatsTheDelay() {
    QFETCH(QString, action);
    QFETCH(bool, showsAfterwards);

    injectData(expireLink(action, qsl("\"delay\":60000,\"expire\":{\"input\":true}")));
    QCOMPARE(bufferShows(qsl("Hint")), !showsAfterwards);
    mpHost->mainConsoleView()->getHyperlinkVisibilityManager().onUserInput();
    QCOMPARE(bufferShows(qsl("Hint")), showsAfterwards);
  }

  // A game's prompt arrives in the same read as the text before it, or in a
  // later one, and either way it is the next prompt that hides the link.
  void test_Osc8PromptExpiryWithARealGoAhead_data() {
    QTest::addColumn<bool>("promptInTheSameRead");
    QTest::addColumn<bool>("forceGaOff");
    QTest::newRow("same read") << true << false;
    QTest::newRow("later read") << false << false;
    QTest::newRow("same read, GA interpretation forced off") << true << true;
    QTest::newRow("later read, GA interpretation forced off") << false << true;
  }

  void test_Osc8PromptExpiryWithARealGoAhead() {
    QFETCH(bool, promptInTheSameRead);
    QFETCH(bool, forceGaOff);
    const bool wasGaDriver = mpHost->mTelnet.mGA_Driver;
    const bool wasForceGaOff = mpHost->mTelnet.mFORCE_GA_OFF;
    const auto restoreFlags = qScopeGuard([this, wasGaDriver, wasForceGaOff] {
      mpHost->mTelnet.mGA_Driver = wasGaDriver;
      mpHost->mTelnet.mFORCE_GA_OFF = wasForceGaOff;
    });
    mpHost->mTelnet.mFORCE_GA_OFF = forceGaOff;

    const QByteArray prompt = QByteArray("> ") + QByteArray("\xff\xf9", 2);
    QByteArray link = (expireLink(qsl("conceal"), qsl("\"expire\":{\"prompt\":true}")) + qsl("\r\n")).toUtf8();
    if (promptInTheSameRead) {
      QByteArray read = link + prompt;
      mpHost->mTelnet.loopbackTest(read);
    } else {
      mpHost->mTelnet.loopbackTest(link);
      QTest::qWait(50ms);
      QByteArray read = prompt;
      mpHost->mTelnet.loopbackTest(read);
    }
    QTest::qWait(50ms);
    QVERIFY2(bufferShows(qsl("Hint")), "the link's own prompt hid it");

    QByteArray next = prompt;
    mpHost->mTelnet.loopbackTest(next);
    QTest::qWait(50ms);
    QVERIFY2(!bufferShows(qsl("Hint")), "the next prompt did not hide it");
  }

  // A trigger reading gmcp has to see the GMCP that came in the same read, as it always has
  void test_ForcedOffGoAheadLeavesScriptsTheirOrder() {
    const bool wasForceGaOff = mpHost->mTelnet.mFORCE_GA_OFF;
    const bool wasGmcpEnabled = mpHost->mEnableGMCP;
    const auto restoreFlags = qScopeGuard([this, wasForceGaOff, wasGmcpEnabled] {
      mpHost->mTelnet.mFORCE_GA_OFF = wasForceGaOff;
      mpHost->mEnableGMCP = wasGmcpEnabled;
    });
    mpHost->mTelnet.mFORCE_GA_OFF = true;
    mpHost->mEnableGMCP = true;

    TLuaInterpreter &lua = mpHost->mLuaInterpreter;
    lua.compileAndExecuteScript(qsl(R"(
      forcedOffOrder = ""
      forcedOffHandler = registerAnonymousEventHandler("gmcp.ForcedOffOrder", function() forcedOffOrder = forcedOffOrder .. "gmcp," end)
      forcedOffTrigger = tempRegexTrigger("^forcedofftext", function() forcedOffOrder = forcedOffOrder .. "trigger," end)
    )"));
    const auto removeHandlers = qScopeGuard([&lua] {
      lua.compileAndExecuteScript(qsl("killAnonymousEventHandler(forcedOffHandler); killTrigger(forcedOffTrigger)"));
    });

    QByteArray read = QByteArray("forcedofftext") + QByteArray("\xff\xf9", 2) + QByteArray("\xff\xfa\xc9", 3) + QByteArray("ForcedOffOrder 1") + QByteArray("\xff\xf0", 2);
    mpHost->mTelnet.loopbackTest(read);
    QTest::qWait(50ms);

    QCOMPARE(lua.getLuaString(qsl("forcedOffOrder")), qsl("gmcp,trigger,"));
  }

  void test_Osc8OutputExpiryWaitsForAQuietGap() {
    // Wide enough that a stalled machine can't turn the burst into a gap
    feedFromServer(expireLink(qsl("conceal"), qsl("\"expire\":{\"output\":true,\"outputDelay\":1000}")) + qsl("\n"));
    feedFromServer(qsl("the same burst\n"));
    QVERIFY2(bufferShows(qsl("Hint")), "the link's own burst of text hid it");

    QTest::qWait(1100ms);
    feedFromServer(qsl("after a gap\n"));
    QVERIFY2(!bufferShows(qsl("Hint")), "text after a quiet gap did not hide it");
  }

  void test_Osc8OutputExpiryIgnoresSteadyOutput() {
    feedFromServer(expireLink(qsl("conceal"), qsl("\"expire\":{\"output\":true,\"outputDelay\":1000}")) + qsl("\n"));
    for (int i = 0; i < 8; ++i) {
      QTest::qWait(150ms);
      feedFromServer(qsl("steady %1\n").arg(i));
    }
    QVERIFY2(bufferShows(qsl("Hint")), "output with no gap in it hid the link once the delay had passed since it was printed");
  }

  void test_Osc8OutputExpiryCountsFromAScriptPrintedLink() {
    std::string printed = (expireLink(qsl("conceal"), qsl("\"expire\":{\"output\":true,\"outputDelay\":2000}")) + qsl("\n")).toStdString();
    mpHost->printOnDisplay(printed, false);
    QVERIFY(bufferShows(qsl("Hint")));
    feedFromServer(qsl("the game speaks at once\n"));
    QVERIFY2(bufferShows(qsl("Hint")), "the first data after a script printed the link hid it");
  }

  void test_Osc8OutputDelayBelongsToEachLink() {
    const QString shortDelay = qsl("\x1b]8;;send:a?config={\"visibility\":{\"action\":\"conceal\",\"expire\":{\"output\":true,\"outputDelay\":30}}}\x1b\\Brief\x1b]8;;\x1b\\");
    const QString longDelay = qsl("\x1b]8;;send:b?config={\"visibility\":{\"action\":\"conceal\",\"expire\":{\"output\":true,\"outputDelay\":60000}}}\x1b\\Lasting\x1b]8;;\x1b\\");
    feedFromServer(shortDelay + qsl("\n") + longDelay + qsl("\n"));
    QTest::qWait(60ms);
    feedFromServer(qsl("after a gap\n"));
    QVERIFY(!bufferShows(qsl("Brief")));
    QVERIFY2(bufferShows(qsl("Lasting")), "one link's outputDelay decided another's");
  }

  // cTelnet posts these with no game text in them, and script output isn't the game's
  void test_Osc8OutputExpiryIgnoresWhatIsNotGameOutput_data() {
    QTest::addColumn<QByteArray>("posted");
    QTest::addColumn<bool>("fromServer");

    QTest::newRow("bare flush marker") << QByteArray("\r") << true;
    QTest::newRow("empty post at a disconnect") << QByteArray() << true;
    QTest::newRow("prompt marker alone") << QByteArray("\xff") << true;
    QTest::newRow("prompt read as a newline") << QByteArray("\n") << true;
    QTest::newRow("script output") << QByteArray("printed by a script\n") << false;
  }

  void test_Osc8OutputExpiryIgnoresWhatIsNotGameOutput() {
    QFETCH(QByteArray, posted);
    QFETCH(bool, fromServer);

    feedFromServer(expireLink(qsl("conceal"), qsl("\"expire\":{\"output\":true,\"outputDelay\":30}")) + qsl("\n"));
    QTest::qWait(60ms);
    std::string data = posted.toStdString();
    mpHost->printOnDisplay(data, fromServer);
    QVERIFY2(bufferShows(qsl("Hint")), "something that is not game output hid the link");
  }

  void test_Osc8ExpiryRemovesWholeLinesInABatch() {
    const QString wholeLine = qsl("\x1b]8;;send:%1?config={\"visibility\":{\"action\":\"conceal\",\"wholeline\":true,\"expire\":{\"input\":true}}}\x1b\\%2\x1b]8;;\x1b\\");
    feedFromServer(wholeLine.arg(qsl("a"), qsl("FirstGone")) + qsl("\n") + wholeLine.arg(qsl("b"), qsl("SecondGone")) + qsl("\n") + wholeLine.arg(qsl("c"), qsl("ThirdGone")) + qsl(" ") + wholeLine.arg(qsl("d"), qsl("SameLine")) + qsl("\nThe text that stays\n"));
    QVERIFY(bufferShows(qsl("SecondGone")));

    mpHost->mainConsoleView()->getHyperlinkVisibilityManager().onUserInput();

    for (const QString &gone : {qsl("FirstGone"), qsl("SecondGone"), qsl("ThirdGone"), qsl("SameLine")}) {
      QVERIFY2(!bufferShows(gone), qPrintable(gone));
    }
    QVERIFY2(bufferShows(qsl("The text that stays")), "a neighbouring line went with the links");
  }

  void test_Osc8InputExpiryHearsTheInputLine() {
    injectData(expireLink(qsl("conceal"), qsl("\"expire\":{\"input\":true}")));
    QVERIFY(bufferShows(qsl("Hint")));

    QVERIFY2(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("send('from a script', false)")), "the script did not run");
    QVERIFY2(bufferShows(qsl("Hint")), "a script's send() counted as the player's input");

    TCommandLine *commandLine = mpHost->mainConsoleView()->mpCommandLine;
    QVERIFY(commandLine);
    QTest::keyClicks(commandLine, qsl("look"));
    QTest::keyClick(commandLine, Qt::Key_Return);
    QVERIFY2(!bufferShows(qsl("Hint")), "the player's command did not hide the link");
  }

  // Every link with visibility settings that closes while text is held keeps
  // them, including one ended by the link that replaced it.
  void test_EveryLinkClosedBehindHeldTextKeepsItsVisibility_data() {
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<int>("rowOffset");
    QTest::addColumn<int>("firstColumn");

    // joined onto the held text, after the space the join puts back
    QTest::newRow("joined") << QString() << 0 << 71;
    // a list entry is never the continuation of the line above
    QTest::newRow("committed alone") << qsl("- ") << 1 << 2;
  }

  void test_EveryLinkClosedBehindHeldTextKeepsItsVisibility() {
    QFETCH(QString, prefix);
    QFETCH(int, rowOffset);
    QFETCH(int, firstColumn);

    undoServerWrap();
    const QString heldText = QString(64, QLatin1Char('y')) + qsl(" alpha");
    feedFromServer(heldText + qsl("\n"));
    const QString reveal = qsl("?config={\"visibility\":{\"action\":\"reveal\",\"delay\":20000}}");
    feedFromServer(prefix + qsl("\x1b]8;;send:a") + reveal + qsl("\x1b\\beta \x1b]8;;send:b") + reveal +
                   qsl("\x1b\\gamma\x1b]8;;\x1b\\ tail.\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int heldLine = lineStartingWith(heldText);
    QVERIFY2(heldLine >= 0, qPrintable(qsl("the held text never reached the buffer: '%1'").arg(allBufferText())));
    const int line = heldLine + rowOffset;
    const int first = console->buffer.getLinkIndexAt(line, firstColumn);
    const int second = console->buffer.getLinkIndexAt(line, firstColumn + 5);
    QVERIFY2(first > 0 && second > 0 && first != second, "the two links are not where they were written");
    const auto tracked = console->getHyperlinkVisibilityManager().trackedLinkIds();
    QVERIFY2(tracked.contains(first), "the replaced link lost its visibility settings");
    QVERIFY2(tracked.contains(second), "the link that replaced it lost its visibility settings");
  }

  // Held text the next line does not continue is committed on its own, and a
  // link closed on that next line is then a single-line link at exactly the
  // columns it recorded - so it keeps its visibility, as it did before held
  // text was ever considered (raised in review of #11023).
  void test_AClosedLinkAfterHeldTextCommittedAloneKeepsItsVisibility() {
    undoServerWrap();
    const QString heldText = QString(64, QLatin1Char('x')) + qsl(" alpha");
    feedFromServer(heldText + qsl("\n"));
    // a list entry is never the continuation of the line above
    feedFromServer(qsl("- \x1b]8;;send:hide?config={\"visibility\":{\"action\":\"reveal\",\"delay\":20000}}\x1b\\item\x1b]8;;\x1b\\\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int heldLine = lineStartingWith(heldText);
    QVERIFY2(heldLine >= 0, qPrintable(qsl("the held text never reached the buffer: '%1'").arg(allBufferText())));
    QCOMPARE(console->buffer.line(heldLine), heldText);
    QCOMPARE(console->buffer.line(heldLine + 1), qsl("-     "));
    const int linkId = console->buffer.getLinkIndexAt(heldLine + 1, 2);
    QVERIFY2(linkId > 0, "the link text is no longer a link");
    QVERIFY2(console->getHyperlinkVisibilityManager().trackedLinkIds().contains(linkId), "the link lost its visibility settings");
  }

  // A link whose opening sequence comes just before a line break has no text
  // on that line: it is for the line after it, so the break does not end it
  // (raised in review of #11023).
  void test_ALinkOpenedJustBeforeALineBreakIsForTheLineAfterIt() {
    feedFromServer(qsl("Exits: \x1b]8;;send:north\x1b\\\nnorth\x1b]8;;\x1b\\\nafter\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int linkLine = lineStartingWith(qsl("north"));
    QVERIFY2(linkLine > 0, qPrintable(qsl("the link's line is missing: '%1'").arg(allBufferText())));
    QVERIFY2(console->buffer.getLinkIndexAt(linkLine, 0) > 0, "the line the link was opened for is plain text");
    QCOMPARE(console->buffer.getLinkIndexAt(linkLine - 1, 0), 0);
    QCOMPARE(console->buffer.getLinkIndexAt(linkLine + 1, 0), 0);
  }

  // The flush marker right after held text, with nothing of the next line
  // yet, has nothing to carry a link into: the held text ended at the game's
  // own newline, so a link begun in it ends with it rather than landing on
  // whatever unrelated line comes next (raised in review of #11023).
  void test_AFlushMarkerAfterAHeldLineDoesNotCarryItsLinkOn() {
    undoServerWrap();
    const QString padding(64, QLatin1Char('x'));
    feedFromServer(padding + qsl(" \x1b]8;;send:held\x1b\\alpha\n"));
    feedFromServer(qsl("\r"));
    feedFromServer(qsl("- a list entry\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int heldLine = lineStartingWith(padding);
    const int nextLine = lineStartingWith(qsl("- a list entry"));
    QVERIFY2(heldLine >= 0 && nextLine >= 0, qPrintable(qsl("a line is missing: '%1'").arg(allBufferText())));
    QVERIFY2(console->buffer.getLinkIndexAt(heldLine, 65) > 0, "the held text is no longer a link");
    for (int column = 0; column < console->buffer.line(nextLine).size(); ++column) {
      QCOMPARE(console->buffer.getLinkIndexAt(nextLine, column), 0);
    }
  }

  // What is accepted: a prompt without GA or EOR that ends inside a link is
  // indistinguishable, at the flush marker, from a line the game is still
  // sending, so the link carries on into the one line that follows - and ends
  // there, where it used to claim every line after it.
  void test_ALinkOpenAtAPromptWithoutGoAheadReachesOneLineAtMost() {
    feedFromServer(qsl("HP 10 \x1b]8;;send:x\x1b\\go\r"));
    feedFromServer(qsl("You arrive.\nLater.\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int arriveLine = lineStartingWith(qsl("You arrive."));
    QVERIFY2(arriveLine > 0, qPrintable(qsl("a line is missing: '%1'").arg(allBufferText())));
    QCOMPARE(console->buffer.getLinkIndexAt(arriveLine + 1, 0), 0);
  }

  // A spoiler the flush marker lands in is committed a piece at a time, and
  // each piece is masked as it goes: the next line is out of reach of the
  // masking the link gets when it ends. Revealing it restores every piece.
  void test_ASpoilerSplitByTheFlushMarkerIsMaskedOnEveryLine() {
    feedFromServer(qsl("\x1b]8;;send:reveal?config={\"spoiler\":true}\x1b\\SEC\r"));
    feedFromServer(qsl("RET\x1b]8;;\x1b\\ after\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    QVERIFY2(!allBufferText().contains(qsl("SEC")) && !allBufferText().contains(qsl("RET")),
             qPrintable(qsl("part of the spoiler is on show: '%1'").arg(allBufferText())));
    const int restLine = lineStartingWith(qsl("    after"));
    QVERIFY2(restLine > 0, qPrintable(qsl("the rest of the spoiler's line is missing: '%1'").arg(allBufferText())));
    const int linkId = console->buffer.getLinkIndexAt(restLine, 0);
    QVERIFY2(linkId > 0, "the spoiler text after the flush marker is no longer a link");
    QCOMPARE(console->buffer.getLinkIndexAt(restLine - 1, 0), linkId);

    console->buffer.revealSpoilerLink(linkId);
    QCOMPARE(console->buffer.line(restLine - 1), qsl("SEC"));
    QCOMPARE(console->buffer.line(restLine), qsl("RET after"));
  }

  // The flush marker commits held text as a line of its own, but it still
  // does not end a link that began there: the text after carries on in it.
  void test_AFlushMarkerAfterHeldTextDoesNotEndItsHyperlink() {
    undoServerWrap();
    const QString padding(64, QLatin1Char('x'));
    feedFromServer(padding + qsl(" \x1b]8;;send:held\x1b\\alpha\n"));
    feedFromServer(qsl("beta \r"));
    feedFromServer(qsl("tail.\x1b]8;;\x1b\\\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int heldLine = lineStartingWith(padding);
    QVERIFY2(heldLine >= 0, qPrintable(qsl("the held text never reached the buffer: '%1'").arg(allBufferText())));
    QCOMPARE(console->buffer.line(heldLine + 1), qsl("beta "));
    QCOMPARE(console->buffer.line(heldLine + 2), qsl("tail."));
    const int linkId = console->buffer.getLinkIndexAt(heldLine, 65);
    QVERIFY2(linkId > 0, "the held text is no longer a link");
    QCOMPARE(console->buffer.getLinkIndexAt(heldLine + 1, 0), linkId);
    QCOMPARE(console->buffer.getLinkIndexAt(heldLine + 2, 0), linkId);
  }

  // A spoiler that began in held text and closes before the rest of the line
  // arrives is masked across the joined line once the two are joined - not at
  // its held columns in the text after, and not before the join, which would
  // hide the break the join puts back between them.
  void test_ASpoilerClosedAcrossHeldTextIsMaskedOnceJoined() {
    undoServerWrap();
    const QString padding(64, QLatin1Char('x'));
    feedFromServer(padding + qsl(" \x1b]8;;send:reveal?config={\"spoiler\":true}\x1b\\alpha\n"));
    feedFromServer(qsl("beta\x1b]8;;\x1b\\ tail.\n"));

    TMainConsole *console = mpHost->mainConsoleView();
    const int joinedLine = lineStartingWith(padding);
    QVERIFY2(joinedLine >= 0, qPrintable(qsl("the held text never reached the buffer: '%1'").arg(allBufferText())));
    QCOMPARE(console->buffer.line(joinedLine), padding + QString(11, QLatin1Char(' ')) + qsl(" tail."));
    const int linkId = console->buffer.getLinkIndexAt(joinedLine, 65);
    QVERIFY2(linkId > 0, "the spoiler text is no longer a link");

    console->buffer.revealSpoilerLink(linkId);
    QCOMPARE(console->buffer.line(joinedLine), padding + qsl(" alpha beta tail."));
  }

  // An MXP <SEND> inside a spoiler keeps its own link id, so it is left on show
  // rather than masked: the reveal only restores the spoiler's own characters.
  void test_AnMxpLinkInsideASpoilerDoesNotGarbleItsReveal_data() {
    QTest::addColumn<QString>("spoilerEnd");

    QTest::newRow("closed") << qsl("\x1b]8;;\x1b\\ after");
    QTest::newRow("ended by the next link") << qsl("\x1b]8;;send:next\x1b\\ after\x1b]8;;\x1b\\");
  }

  void test_AnMxpLinkInsideASpoilerDoesNotGarbleItsReveal() {
    QFETCH(QString, spoilerEnd);

    const bool mxpWasEnabled = mpHost->mMxpProcessor.isEnabled();
    mpHost->setForceMXPProcessorOn(true);
    mpHost->mMxpProcessor.enable();
    feedFromServer(qsl("SPOILMXP \x1b]8;;send:look?config={\"spoiler\":true}\x1b\\aa <SEND \"north\">nn</SEND> bb") + spoilerEnd + qsl("\n"));
    if (!mxpWasEnabled) {
      mpHost->mMxpProcessor.disable();
    }
    mpHost->setForceMXPProcessorOn(false);

    TMainConsole *console = mpHost->mainConsoleView();
    const int line = lineStartingWith(qsl("SPOILMXP"));
    QVERIFY2(line >= 0, qPrintable(qsl("the line never reached the buffer: '%1'").arg(allBufferText())));
    QCOMPARE(console->buffer.line(line), qsl("SPOILMXP    nn    after"));
    const int linkId = console->buffer.getLinkIndexAt(line, 9);
    QVERIFY2(linkId > 0, "the spoiler text is no longer a link");
    const int sendId = console->buffer.getLinkIndexAt(line, 12);
    QVERIFY2(sendId > 0 && sendId != linkId, "the MXP link inside the spoiler lost its own id");

    console->buffer.revealSpoilerLink(linkId);
    QCOMPARE(console->buffer.line(line), qsl("SPOILMXP aa nn bb after"));
  }

  void cleanupTestCase() {
    delete mpServer;
    mpServer = nullptr;
    mpHost = nullptr;
    // Null when initTestCase skipped or failed ahead of mudlet::start()
    if (mudlet::self()) {
      const QString path =
          MudletApp::getMudletPath(enums::profileHomePath, mHostname);
      QDir(path).removeRecursively();
      delete mudlet::self();
    }
    mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME")
                       : qputenv("XDG_CONFIG_HOME", mSavedXdg);
  }

  // Before any test that sends OSC 67: the link opens while the buffer has no
  // Markdown state, which the first on sequence then makes
  void test_Osc8LinkOpenedBeforeMarkdownStartsKeepsItsDestination() {
    TMainConsole *console = mpHost->mainConsoleView();
    QVERIFY2(!console->buffer.markdown(),
             "an earlier test sent OSC 67, so this proves nothing");
    injectData(qsl("\x1b]8;;send:early\x1b\\\x1b]67;1\x1b\\early\x1b]8;;"
                   "\x1b\\\x1b]67;0\x1b\\"));
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("early"));
    const TMarkdownBlock *pBlock = console->buffer.markdownBlock(line);
    QVERIFY2(pBlock, "the line was not read as Markdown");
    QCOMPARE(pBlock->links.size(), 1);
    QCOMPARE(pBlock->links.first().destination, qsl("send:early"));
  }

  // A Markdown link is an OSC 8 link written another way: the same action, the same rules
  void test_MarkdownLinkRunsWhatTheSameOsc8LinkRuns() {
    injectData(qsl("\x1b]8;;send:look\x1b\\look\x1b]8;;\x1b\\"));
    const QStringList osc8 = findFirstLinkCommands();
    QVERIFY2(!osc8.isEmpty(), "the OSC 8 link to compare with was not made");
    mpHost->mainConsoleView()->buffer.clear();
    injectData(qsl("\x1b]67;1\x1b\\[look](send:look)\x1b]67;0\x1b\\"));
    QCOMPARE(findFirstLinkCommands(), osc8);
  }

  // Shown as a link in Mudlet's own way, as Markdown renderers show theirs,
  // where an OSC 8 link with no style looks like the text around it
  void test_MarkdownLinkWithNoStyleIsUnderlined() {
    injectData(qsl("\x1b]67;1\x1b\\go [north](send:north)\x1b]67;0\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("go north"));
    QVERIFY2(!console->buffer.buffer.at(line).at(0).isUnderlined(),
             "the text before the link was underlined");
    QVERIFY2(console->buffer.buffer.at(line).at(3).isUnderlined(),
             "the Markdown link was not drawn as a link");
  }

  // A style in the link's configuration is used, as an OSC 8 link's is, and
  // takes the place of the default underline
  void test_MarkdownLinkUsesTheStyleInItsConfiguration() {
    injectData(qsl("\x1b]67;1\x1b\\[north](send:north?config=%7B%22style%22%3A%7B"
                   "%22color%22%3A%22%2300ff00%22%2C%22bold%22%3Atrue%7D%7D)"
                   "\x1b]67;0\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("north"));
    const TChar &styled = console->buffer.buffer.at(line).at(0);
    QVERIFY2(console->buffer.getLinkIndexAt(line, 0) > 0, "the link was not made");
    QCOMPARE(styled.foreground(), QColor(0x00, 0xff, 0x00));
    QVERIFY2(styled.isBold(), "the style's bold was not used");
    QVERIFY2(!styled.isUnderlined(), "a styled link took the default underline as well");
  }

  // An OSC 8 link's own style survives the Markdown read, with Markdown bold
  // added to it
  void test_Osc8LinkStyleSurvivesOnAMarkdownLine() {
    injectData(qsl("\x1b]67;1\x1b\\**\x1b]8;;send:look?config={\"style\":{\"color\""
                   ":\"#00ff00\"}}\x1b\\look\x1b]8;;\x1b\\**\x1b]67;0\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("look"));
    const TChar &styled = console->buffer.buffer.at(line).at(0);
    QCOMPARE(styled.foreground(), QColor(0x00, 0xff, 0x00));
    QVERIFY2(styled.isBold(), "the Markdown bold around the link was lost");
  }

  // With a menu, the title takes the place of the link's own tooltip, and
  // the menu's labels stay
  void test_MarkdownLinkTitleIsTheTooltipOfALinkWithAMenu() {
    injectData(qsl("\x1b]67;1\x1b\\[look](send:look?config=%7B%22menu%22%3A%5B%7B"
                   "%22Look%22%3A%22send%3Alook%22%7D%2C%7B%22Read%22%3A%22send%3A"
                   "read%22%7D%5D%7D \"Walk north\")\x1b]67;0\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    const int linkId = console->buffer.getLinkIndexAt(line, 0);
    QVERIFY2(linkId > 0, "the Markdown link was not made");
    const QStringList hints = console->getLinkStore().getHintsConst(linkId);
    QVERIFY2(hints.size() > 1, "the link's menu was lost");
    QCOMPARE(hints.first(), qsl("Walk north"));
  }

  void test_MarkdownLinkTitleIsItsTooltip() {
    injectData(qsl("\x1b]67;1\x1b\\[a](send:a \"Walk north\")\x1b]67;0\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    const int linkId = console->buffer.getLinkIndexAt(line, 0);
    QVERIFY2(linkId > 0, "the Markdown link was not made");
    QCOMPARE(console->getLinkStore().getHintsConst(linkId),
             QStringList{qsl("Walk north")});
  }

  void test_MarkdownLinkWithNoSchemeHasNoAction() {
    injectData(qsl("\x1b]67;1\x1b\\[x](north)\x1b]67;0\x1b\\"));
    QVERIFY2(findFirstLinkCommands().isEmpty(),
             "a destination with no scheme was made a link");
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("x"));
    QCOMPARE(console->buffer.getLinkIndexAt(line, 0), 0);
  }

  void test_MarkdownLinksFollowTheHyperlinkPreference() {
    mpHost->mEnableOSC8Hyperlinks = false;
    injectData(qsl("\x1b]67;1\x1b\\[look](send:look)\x1b]67;0\x1b\\"));
    mpHost->mEnableOSC8Hyperlinks = true;
    QVERIFY2(findFirstLinkCommands().isEmpty(),
             "a Markdown link was made with hyperlinks turned off");
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("look"));
    for (int column = 0; column < 4; ++column) {
      QCOMPARE(console->buffer.getLinkIndexAt(line, column), 0);
    }
  }

  // Markers removed before it move the text an OSC 8 link covers, and the
  // link has to move with it
  void test_Osc8LinkAfterMarkdownBoldStaysOnItsText() {
    injectData(qsl("\x1b]67;1\x1b\\**bold** \x1b]8;;send:go\x1b\\go\x1b]8;;"
                   "\x1b\\\x1b]67;0\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("bold go"));
    QCOMPARE(console->buffer.getLinkIndexAt(line, 4), 0);
    QVERIFY2(console->buffer.getLinkIndexAt(line, 5) > 0,
             "the OSC 8 link left its text");
    QVERIFY2(console->buffer.getLinkIndexAt(line, 6) > 0,
             "the OSC 8 link left its text");
  }

  // A spoiler made by a Markdown link's configuration is hidden as an OSC 8
  // one is, until revealed
  void test_MarkdownSpoilerLinkIsHiddenUntilRevealed() {
    injectData(qsl("\x1b]67;1\x1b\\[Word](local:?config=%7B%22spoiler%22%3Atrue"
                   "%7D)\x1b]67;0\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("    "));
    const int linkId = console->buffer.getLinkIndexAt(line, 0);
    QVERIFY2(linkId > 0, "the Markdown spoiler link was not made");
    console->buffer.revealSpoilerLink(linkId);
    QCOMPARE(console->buffer.line(line), qsl("Word"));
  }

  // Once on a Markdown line, an open OSC 8 link carries past the message's
  // end as color does
  void test_Osc8LinkOpenedInMarkdownCarriesPastItsMessage() {
    injectData(qsl("\x1b]67;1\x1b\\\x1b]8;;send:go\x1b\\a"));
    injectData(qsl("\x1b]67;0\x1b\\b"));
    injectData(qsl("c\x1b]8;;\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int last = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(last), qsl("c"));
    const int linkId = console->buffer.getLinkIndexAt(last - 2, 0);
    QVERIFY2(linkId > 0, "the link was not made on its Markdown line");
    QCOMPARE(console->buffer.getLinkIndexAt(last - 1, 0), linkId);
    QCOMPARE(console->buffer.getLinkIndexAt(last, 0), linkId);
  }

  // Hidden before triggers and apps see the line, where nothing will wrap it
  void test_ALinkThatStartsHiddenIsHiddenAsItsLineIsCommitted() {
    QString committed;
    TConsoleModel &model = mpHost->mainConsoleModel();
    const auto watch = connect(&model.mNotifier, &TConsoleModelNotifier::lineCommitted, this,
                               [&committed, &model](const int line) {
                                 committed = model.buffer.line(line);
                               });
    const auto forget = qScopeGuard([watch] { disconnect(watch); });
    injectData(qsl("\x1b]67;1\x1b\\# Seen ") +
               expireLink(qsl("reveal"), qsl("\"delay\":60000,\"expire\":{\"input\":true}")) +
               qsl("\x1b]67;0\x1b\\"));
    QCOMPARE(committed, qsl("Seen     "));
  }

  // Hidden before triggers and apps see the line, where the wrap the line is
  // about to get leaves the link whole on one row
  void test_ALinkThatStartsHiddenOnALineThatWrapsIsHiddenAsItIsCommitted() {
    TMainConsole *console = mpHost->mainConsoleView();
    const int savedWrap = console->buffer.mWrapAt;
    console->buffer.setWrapAt(20);
    const auto restoreWrap = qScopeGuard(
        [console, savedWrap] { console->buffer.setWrapAt(savedWrap); });
    QString committed;
    TConsoleModel &model = mpHost->mainConsoleModel();
    const auto watch = connect(&model.mNotifier, &TConsoleModelNotifier::lineCommitted, this,
                               [&committed, &model](const int line) {
                                 committed = model.buffer.line(line);
                               });
    const auto forget = qScopeGuard([watch] { disconnect(watch); });
    injectData(qsl("\x1b]67;1\x1b\\Seen ") +
               expireLink(qsl("reveal"), qsl("\"delay\":60000,\"expire\":{\"input\":true}")) +
               qsl(" one two three four\x1b]67;0\x1b\\"));
    QCOMPARE(committed, qsl("Seen      one two three four"));
  }

  // A trigger's nested commit places only the links it makes, so the outer
  // line's are placed once that line has wrapped
  void test_ALinkOnAMarkdownLineIsPlacedAfterItWrapsWhenATriggerFeedsALine() {
    TMainConsole *console = mpHost->mainConsoleView();
    const int savedWrap = console->buffer.mWrapAt;
    console->buffer.setWrapAt(20);
    const auto restoreWrap = qScopeGuard(
        [console, savedWrap] { console->buffer.setWrapAt(savedWrap); });
    mpHost->mLuaInterpreter.compileAndExecuteScript(
        qsl("SpecFeederTrigger = tempTrigger('Seen one', function() feedTriggers('SpecFed\\n') end)"));
    const auto kill = qScopeGuard([this] {
      mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("killTrigger(SpecFeederTrigger)"));
    });
    injectData(qsl("\x1b]67;1\x1b\\Seen one two three four ") +
               expireLink(qsl("reveal"), qsl("\"delay\":60000,\"expire\":{\"input\":true}")) +
               qsl("\x1b]67;0\x1b\\"));
    QVERIFY2(console->buffer.lineBuffer.join(QString()).contains(qsl("SpecFed")), "the trigger fed no line");
    QVERIFY2(!console->buffer.lineBuffer.join(QString()).contains(qsl("Hint")), "the hidden link showed");
    console->getHyperlinkVisibilityManager().onUserInput();
    QVERIFY2(console->buffer.lineBuffer.join(QString()).contains(qsl("Hint")),
             "the link was not shown again where it wrapped to");
  }

  // A reveal that comes due while the line's triggers run, as a prompt one
  // feeds can bring, here brought by input, is not undone where the link lands
  void test_ALinkRevealedWhileItsMarkdownLineIsCommittedStaysShown() {
    TMainConsole *console = mpHost->mainConsoleView();
    const int savedWrap = console->buffer.mWrapAt;
    console->buffer.setWrapAt(20);
    const auto restoreWrap = qScopeGuard(
        [console, savedWrap] { console->buffer.setWrapAt(savedWrap); });
    auto &manager = console->getHyperlinkVisibilityManager();
    const auto watch = connect(&mpHost->mainConsoleModel().mNotifier, &TConsoleModelNotifier::lineCommitted, this,
                               [&manager](int) { manager.onUserInput(); });
    const auto forget = qScopeGuard([watch] { disconnect(watch); });
    injectData(qsl("\x1b]67;1\x1b\\Seen one two three four ") +
               expireLink(qsl("reveal"), qsl("\"delay\":60000,\"expire\":{\"input\":true}")) +
               qsl("\x1b]67;0\x1b\\"));
    const QStringList &rows = console->buffer.lineBuffer;
    int head = rows.size() - 1;
    while (head > 0 && !rows.at(head).startsWith(qsl("Seen one"))) {
      --head;
    }
    QVERIFY2(!rows.at(head).contains(qsl("Hint")), "the link did not wrap past the line's first row");
    QVERIFY2(rows.mid(head + 1).join(QString()).contains(qsl("Hint")),
             "the link shown as its line was committed was hidden again where it landed");
  }

  // Shown again where it was hidden: the columns are counted after the
  // heading's markers came out
  void test_Osc8VisibilityOnAMarkdownLineHidesAndShowsItsOwnText() {
    injectData(qsl("\x1b]67;1\x1b\\# Seen ") +
               expireLink(qsl("reveal"), qsl("\"delay\":60000,\"expire\":{\"input\":true}")) +
               qsl("\x1b]67;0\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("Seen     "));
    console->getHyperlinkVisibilityManager().onUserInput();
    QCOMPARE(console->buffer.line(line), qsl("Seen Hint"));
  }

  // Past the wrap column the link lands on a later row, and is hidden and
  // shown there
  void test_Osc8VisibilityPastTheWrapColumnOfAMarkdownLine() {
    TMainConsole *console = mpHost->mainConsoleView();
    const int savedWrap = console->buffer.mWrapAt;
    console->buffer.setWrapAt(20);
    const auto restoreWrap = qScopeGuard(
        [console, savedWrap] { console->buffer.setWrapAt(savedWrap); });
    injectData(qsl("\x1b]67;1\x1b\\Seen one two three four ") +
               expireLink(qsl("reveal"), qsl("\"delay\":60000,\"expire\":{\"input\":true}")) +
               qsl("\x1b]67;0\x1b\\"));
    const int last = console->buffer.getLastLineNumber() - 1;
    QVERIFY2(console->buffer.wrapsFromPreviousLine(last),
             "the line did not wrap, so this proves nothing");
    QVERIFY2(!console->buffer.line(last).contains(qsl("Hint")),
             "the hidden link showed");
    console->getHyperlinkVisibilityManager().onUserInput();
    QVERIFY2(console->buffer.line(last).contains(qsl("Hint")),
             "the link was not shown again on the row it wrapped onto");
  }

  // A link that starts hidden and that wrapping splits across rows is shown,
  // as an OSC 8 link over more than one line is: none of its text is lost
  void test_HiddenLinkSplitByWrappingOnAMarkdownLineIsShown() {
    TMainConsole *console = mpHost->mainConsoleView();
    const int savedWrap = console->buffer.mWrapAt;
    console->buffer.setWrapAt(20);
    const auto restoreWrap = qScopeGuard(
        [console, savedWrap] { console->buffer.setWrapAt(savedWrap); });
    injectData(qsl("\x1b]67;1\x1b\\Seen one two \x1b]8;;send:look?config={\"visibility\":"
                   "{\"action\":\"reveal\",\"delay\":60000,\"expire\":{\"input\":true}}}"
                   "\x1b\\Hint text here\x1b]8;;\x1b\\ and the rest\x1b]67;0\x1b\\"));
    const int last = console->buffer.getLastLineNumber() - 1;
    QVERIFY2(console->buffer.wrapsFromPreviousLine(last) && console->buffer.wrapsFromPreviousLine(last - 1),
             "the line did not wrap, so this proves nothing");
    const QString shown = console->buffer.line(last - 2) + qsl(" ") + console->buffer.line(last - 1) +
                          qsl(" ") + console->buffer.line(last);
    QVERIFY2(shown.contains(qsl("Hint")) && shown.contains(qsl("here")),
             qPrintable(qsl("the split link's text was lost: %1").arg(shown)));
  }

  // The indent wrapping puts in front of a row carries the row's first
  // format, link and all, but hiding the link hides only its own text
  void test_HidingALinkAtTheStartOfAnIndentedMarkdownLineHidesItsText() {
    TMainConsole *console = mpHost->mainConsoleView();
    const int savedWrap = console->buffer.mWrapAt;
    const int savedIndent = console->buffer.mWrapIndent;
    console->buffer.setWrapAt(20);
    console->buffer.setWrapIndent(2);
    const auto restore = qScopeGuard([console, savedWrap, savedIndent] {
      console->buffer.setWrapAt(savedWrap);
      console->buffer.setWrapIndent(savedIndent);
    });
    injectData(qsl("\x1b]67;1\x1b\\\x1b]8;;send:look?config={\"visibility\":"
                   "{\"action\":\"conceal\"}}\x1b\\north\x1b]8;;\x1b\\ and then some "
                   "more words\x1b]67;0\x1b\\"));
    int head = console->buffer.getLastLineNumber() - 1;
    while (head > 0 && console->buffer.wrapsFromPreviousLine(head)) {
      --head;
    }
    QVERIFY2(console->buffer.line(head).startsWith(qsl("  north")),
             qPrintable(qsl("the line was not indented as set: %1").arg(console->buffer.line(head))));
    const int linkId = console->buffer.getLinkIndexAt(head, 2);
    QVERIFY2(linkId > 0, "the link was not made");
    console->getHyperlinkVisibilityManager().onLinkClicked(linkId);
    QCOMPARE(console->buffer.line(head).left(7), qsl("       "));
    QVERIFY2(console->buffer.line(head).mid(7).startsWith(qsl(" and")),
             qPrintable(qsl("hiding the link took other text: %1").arg(console->buffer.line(head))));
  }

  // Markdown is a new way for a game to make links, so its destinations meet
  // the same refusals and clean-up as OSC 8's
  void test_MarkdownLinkDestinationsMeetTheOsc8Rules_data() {
    QTest::addColumn<QString>("destination");
    QTest::addColumn<QStringList>("commands");
    QTest::newRow("file") << qsl("file:///etc/passwd") << QStringList();
    QTest::newRow("javascript") << qsl("javascript:alert%281%29") << QStringList();
    QTest::newRow("preset") << qsl("preset:danger") << QStringList();
    QTest::newRow("mailto with an attachment")
        << qsl("mailto:a@example.com?subject=Hi&attach=/etc/hostname")
        << QStringList{qsl("openUrl(%1)").arg(LuaLiteral::quote(qsl("mailto:a@example.com?subject=Hi")))};
  }

  void test_MarkdownLinkDestinationsMeetTheOsc8Rules() {
    QFETCH(QString, destination);
    QFETCH(QStringList, commands);
    injectData(qsl("\x1b]67;1\x1b\\[x](%1)\x1b]67;0\x1b\\").arg(destination));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("x"));
    QCOMPARE(findFirstLinkCommands(), commands);
  }

  // An OSC 8 spoiler is hidden after the line is read as Markdown, so
  // trimming the line cannot take it, and it can still be revealed
  void test_Osc8SpoilerAloneOnAMarkdownLineCanBeRevealed() {
    injectData(qsl("\x1b]67;1\x1b\\\x1b]8;;local:?config={\"spoiler\":true}"
                   "\x1b\\Bob\x1b]8;;\x1b\\\x1b]67;0\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    QCOMPARE(console->buffer.line(line), qsl("   "));
    const int linkId = console->buffer.getLinkIndexAt(line, 0);
    QVERIFY2(linkId > 0, "the spoiler's link was lost");
    console->buffer.revealSpoilerLink(linkId);
    QCOMPARE(console->buffer.line(line), qsl("Bob"));
  }

  // A Markdown link in a selection group starts selected as the same OSC 8
  // link would
  void test_MarkdownLinkInASelectionGroupStartsSelected() {
    injectData(qsl("\x1b]67;1\x1b\\[a](send:a?config=%7B%22selection%22%3A%7B%22"
                   "group%22%3A%22g%22%2C%22value%22%3A%22a%22%2C%22selected%22%3A"
                   "true%7D%7D)\x1b]67;0\x1b\\"));
    TMainConsole *console = mpHost->mainConsoleView();
    const int line = console->buffer.getLastLineNumber() - 1;
    const int linkId = console->buffer.getLinkIndexAt(line, 0);
    QVERIFY2(linkId > 0, "the Markdown link was not made");
    QCOMPARE(console->buffer.getLinkState(linkId),
             Mudlet::HyperlinkStyling::StateSelected);
  }
};

#include "TOscTest.moc"
MUDLET_GROUPED_TEST_MAIN(TOscTest)

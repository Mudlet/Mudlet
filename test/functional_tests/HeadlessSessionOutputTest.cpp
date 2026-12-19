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
 * What THeadlessSession tells an app that draws the main console as the GUI
 * draws it. Each test makes a session of its own, and with it the process's one
 * profile pool.
 *
 * Run with: ctest -R HeadlessSessionOutputTest -V
 */

#include <QDir>
#include <QFile>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <optional>
#include <utility>

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "RefusedPort.h"
#include "TConsoleModel.h"
#include "THeadlessSession.h"
#include "TelnetServerStub.h"

#include "GroupedTest.h"

class HeadlessSessionOutputTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;

    static bool writeProfile(const QString& name, const QString& script, const QString& hostXml = QString())
    {
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, name);
        if (!QDir().mkpath(saveFolder)) {
            return false;
        }
        QFile saveFile(qsl("%1/2020-01-01#00-00-00.xml").arg(saveFolder));
        if (!saveFile.open(QIODevice::WriteOnly)) {
            return false;
        }
        saveFile.write(qsl(R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
<HostPackage><Host>%2</Host></HostPackage>
<ScriptPackage><Script isActive="yes" isFolder="no"><name>headlessSessionOutput</name><packageName></packageName><script>%1</script><eventHandlerList/></Script></ScriptPackage>
</MudletPackage>
)")
                               .arg(script.toHtmlEscaped(), hostXml)
                               .toUtf8());
        return true;
    }

    static QList<QVariantList> wrapsSent(const QSignalSpy& spy)
    {
        QList<QVariantList> wraps;
        for (const auto& arguments : spy) {
            wraps << arguments.mid(1);
        }
        return wraps;
    }

    static QVariantList wrap(const int wrapAt, const int indent, const int hangingIndent) { return {wrapAt, indent, hangingIndent}; }

    static void followTheConnection(THeadlessSession& session, QStringList& events)
    {
        connect(&session, &THeadlessSession::connecting, &session, [&events]() {
            events << qsl("connecting");
        });
        connect(&session, &THeadlessSession::connected, &session, [&events]() {
            events << qsl("connected");
        });
        connect(&session, &THeadlessSession::disconnected, &session, [&events]() {
            events << qsl("disconnected");
        });
    }

    // Each run as "text|foreground|background|styles", a colour of the profile's own as "own", a link as "@"
    static QString styledPiece(const QString& text, const QList<THeadlessSession::TextRun>& runs)
    {
        QStringList parts;
        int covered = 0;
        for (const THeadlessSession::TextRun& run : runs) {
            if (run.start != covered || run.length <= 0) {
                return qsl("runs out of step at %1 in \"%2\"").arg(run.start).arg(text);
            }
            covered += run.length;
            parts << qsl("%1|%2|%3|%4%5")
                             .arg(text.mid(run.start, run.length).replace(QChar::LineFeed, qsl("\\n")),
                                  run.defaultForeground ? qsl("own") : run.foreground.name(),
                                  run.defaultBackground ? qsl("own") : run.background.name(),
                                  QString::number(run.styles.toInt()),
                                  run.link ? qsl("@") : QString());
        }
        if (covered != text.size()) {
            return qsl("runs cover %1 of \"%2\"").arg(covered).arg(text);
        }
        return parts.join(qsl(" + "));
    }

    // Each line lineShown sends, by its text, with the id it came with; and the updates linesUpdated sends since last asked
    static void followLineIds(THeadlessSession& session, QHash<QString, qint64>& idOf)
    {
        connect(&session,
                &THeadlessSession::lineShown,
                &session,
                [&idOf](const QString&, const QString& text, bool, const QList<THeadlessSession::TextRun>&, qint64, bool, const QList<qint64>& lineIds) {
                    const QStringList lines = text.split(QChar::LineFeed);
                    for (int i = 0; i < lines.size() && i < lineIds.size(); ++i) {
                        idOf.insert(lines.at(i), lineIds.at(i));
                    }
                });
    }

    static QList<THeadlessSession::LineUpdate> takeUpdates(QSignalSpy& updated)
    {
        QList<THeadlessSession::LineUpdate> all;
        for (const QVariantList& arguments : std::as_const(updated)) {
            all.append(arguments.at(1).value<QList<THeadlessSession::LineUpdate>>());
        }
        updated.clear();
        return all;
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
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        QVERIFY2(!HostManager::self(), "A profile pool already exists, so a session cannot make its own.");
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void test_theWrapAProfileLoadsWithIsKnownAtProfileLoaded()
    {
        const QString name = qsl("Headless Saved Wrap");
        QVERIFY(writeProfile(name, QString(), qsl("<wrapAt>80</wrapAt><wrapIndentCount>3</wrapIndentCount><wrapHangingIndentCount>5</wrapHangingIndentCount>")));
        THeadlessSession session;
        QCOMPARE(session.consoleWrap(), THeadlessSession::ConsoleWrap{});
        std::optional<THeadlessSession::ConsoleWrap> loadedWith;
        connect(&session, &THeadlessSession::profileLoaded, this, [&]() {
            loadedWith = session.consoleWrap();
        });
        QSignalSpy wraps(&session, &THeadlessSession::consoleWrapChanged);
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(loadedWith);
        QCOMPARE(loadedWith->wrapAt, 80);
        QCOMPARE(loadedWith->indent, 3);
        QCOMPARE(loadedWith->hangingIndent, 5);
        QTest::qWait(100);
        QCOMPARE(wraps.count(), 0);
        QVERIFY(session.shutdown(false));
        QCOMPARE(session.consoleWrap(), THeadlessSession::ConsoleWrap{});
    }

    void test_eachWrapSetterReachesTheSession()
    {
        const QString name = qsl("Headless Wrap");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QSignalSpy wraps(&session, &THeadlessSession::consoleWrapChanged);
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);

        QVERIFY(session.runLua(qsl(R"lua(setWindowWrap("main", 60))lua")));
        QTRY_COMPARE_WITH_TIMEOUT(wraps.count(), 1, 10000);
        QCOMPARE(wraps.constFirst().at(0).toString(), name);
        QVERIFY(session.runLua(qsl(R"lua(setWindowWrapIndent("main", 2))lua")));
        QTRY_COMPARE_WITH_TIMEOUT(wraps.count(), 2, 10000);
        QVERIFY(session.runLua(qsl(R"lua(setWindowWrapHangingIndent("main", 4))lua")));
        QTRY_COMPARE_WITH_TIMEOUT(wraps.count(), 3, 10000);
        QCOMPARE(wrapsSent(wraps), (QList<QVariantList>{wrap(60, 0, 0), wrap(60, 2, 0), wrap(60, 2, 4)}));
        QCOMPARE(session.consoleWrap(), (THeadlessSession::ConsoleWrap{60, 2, 4}));

        // The same again, a mini console's, and a change undone before the event loop runs
        QVERIFY(session.runLua(qsl(R"lua(
setWindowWrap("main", 60) setWindowWrapIndent("main", 2) setWindowWrapHangingIndent("main", 4)
createMiniConsole("headlessWrapMini", 0, 0, 200, 100)
setWindowWrap("headlessWrapMini", 30) setWindowWrapIndent("headlessWrapMini", 1) setWindowWrapHangingIndent("headlessWrapMini", 1)
setWindowWrap("main", 61) setWindowWrap("main", 60)
)lua")));
        QTest::qWait(100);
        QCOMPARE(wraps.count(), 3);
        QVERIFY(session.shutdown(false));
    }

    void test_aWrapChangeOwedToAProfileLetGoIsNotSent()
    {
        const QString name = qsl("Headless Wrap Let Go");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QSignalSpy wraps(&session, &THeadlessSession::consoleWrapChanged);
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(setWindowWrap("main", 70))lua")));
        QVERIFY(session.shutdown(false));
        QTest::qWait(100);
        QCOMPARE(wraps.count(), 0);
    }

    void test_theColoursAProfileLoadsWithAreKnownAtProfileLoaded()
    {
        const QString name = qsl("Headless Saved Colours");
        QVERIFY(writeProfile(name, QString(), qsl(R"(<mFgColor>#a0b0c0</mFgColor><mBgColor alpha="255">#102030</mBgColor>)")));
        THeadlessSession session;
        QCOMPARE(session.consoleForeground(), QColor());
        QCOMPARE(session.consoleBackground(), QColor());
        QColor loadedForeground;
        QColor loadedBackground;
        connect(&session, &THeadlessSession::profileLoaded, this, [&]() {
            loadedForeground = session.consoleForeground();
            loadedBackground = session.consoleBackground();
        });
        QSignalSpy colors(&session, &THeadlessSession::consoleColorsChanged);
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QCOMPARE(loadedForeground, QColor(0xa0, 0xb0, 0xc0));
        QCOMPARE(loadedBackground, QColor(0x10, 0x20, 0x30));
        QTest::qWait(100);
        QCOMPARE(colors.count(), 0);
        QVERIFY(session.shutdown(false));
        QCOMPARE(session.consoleForeground(), QColor());
        QCOMPARE(session.consoleBackground(), QColor());
    }

    void test_aScriptsBackgroundColourReachesTheSession()
    {
        const QString name = qsl("Headless Colours");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QSignalSpy colors(&session, &THeadlessSession::consoleColorsChanged);
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        const QColor foreground = session.consoleForeground();
        QVERIFY(foreground.isValid());

        QVERIFY(session.runLua(qsl(R"lua(setBackgroundColor("main", 10, 20, 30))lua")));
        QTRY_COMPARE_WITH_TIMEOUT(colors.count(), 1, 10000);
        QCOMPARE(colors.constFirst().at(0).toString(), name);
        QCOMPARE(colors.constFirst().at(1).value<QColor>(), foreground);
        QCOMPARE(colors.constFirst().at(2).value<QColor>(), QColor(10, 20, 30));
        QCOMPARE(session.consoleBackground(), QColor(10, 20, 30));

        // The same again, and a mini console's
        QVERIFY(session.runLua(qsl(R"lua(
setBackgroundColor("main", 10, 20, 30)
createMiniConsole("headlessColoursMini", 0, 0, 200, 100)
setBackgroundColor("headlessColoursMini", 200, 100, 50)
)lua")));
        QTest::qWait(100);
        QCOMPARE(colors.count(), 1);

        // The game redefining its palette refreshes the profile's colours, which stay as they were
        Host* host = session.host();
        QSignalSpy refreshed(&host->mainConsoleModel().mNotifier, &TConsoleModelNotifier::colorsChanged);
        host->setMayRedefineColors(true);
        std::string redefine = "\x1b]P1123456\x07";
        host->mainConsoleModel().buffer.translateToPlainText(redefine, true);
        QCOMPARE(host->mRed, QColor(0x12, 0x34, 0x56));
        QCOMPARE(refreshed.count(), 1);
        QTest::qWait(100);
        QCOMPARE(colors.count(), 1);
        QVERIFY(session.shutdown(false));
    }

    void test_theErrorConsolesColoursReachTheSession()
    {
        const QString name = qsl("Headless Error Colours");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QSignalSpy errors(&session, &THeadlessSession::errorConsoleText);
        QVERIFY(session.runLua(qsl(R"lua(tempRegexTrigger("^headless boom$", [[error("headless boom")]]) feedTriggers("headless boom\n"))lua")));
        QCOMPARE(errors.count(), 3);
        QCOMPARE(errors.at(0).at(0).toString(), name);
        QCOMPARE(errors.at(0).at(1).toString(), qsl("[ERROR:]"));
        QVERIFY2(errors.at(2).at(1).toString().contains(qsl("headless boom")), qPrintable(errors.at(2).at(1).toString()));
        const QList<QColor> foregrounds{QColor(Qt::blue), QColor(Qt::green), QColor(Qt::red)};
        for (int piece = 0; piece < 3; ++piece) {
            QCOMPARE(errors.at(piece).at(2).value<QColor>(), foregrounds.at(piece));
            QCOMPARE(errors.at(piece).at(3).value<QColor>(), QColor(Qt::black));
        }
        QVERIFY(session.shutdown(false));
    }

    // The operating system's round trip for the connection, from the first, GA or no GA, and not lengthened by a
    // reply the game holds back
    void test_theKernelsRoundTripReachesTheSession()
    {
        const QString name = qsl("Headless Kernel Latency");
        QVERIFY(writeProfile(name, QString()));
        TelnetServerStub server;
        server.setWelcomeMessage(qsl("Welcome to the latency test."));
        server.start(qsl("127.0.0.1"));
        QVERIFY(server.isListening());
        QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);

        THeadlessSession session;
        QList<std::pair<std::optional<double>, double>> lags;
        connect(&session, &THeadlessSession::latencyChanged, this, [&](const QString& profile, const std::optional<double> network, const double processing) {
            QCOMPARE(profile, name);
            lags.append({network, processing});
        });
        QCOMPARE(session.start({.profile = name, .connect = true}), THeadlessSession::StartResult::started);
        QTRY_VERIFY_WITH_TIMEOUT(!lags.isEmpty(), 10000);
        QVERIFY2(lags.constFirst().first, "A game that has sent no GA gave no network figure");

        // With GA, so that the reply would be timed from the command if anything still did that
        server.sendRaw("hp 10> \xff\xf9");
        QTRY_VERIFY_WITH_TIMEOUT(session.host()->mTelnet.mGA_Driver, 10000);
        QVERIFY(session.submit(qsl("look")));
        QTRY_VERIFY_WITH_TIMEOUT(server.receivedSoFar().contains("look"), 10000);
        QTest::qWait(300);
        server.sendRaw("You see a room.\nhp 10> \xff\xf9");
        QTest::qWait(500);
        for (const auto& [network, processing] : lags) {
            QVERIFY(network);
            QVERIFY2(*network >= 0 && *network < 0.25, qPrintable(QString::number(*network)));
            QVERIFY(processing >= 0);
        }
        QVERIFY(session.shutdown(false));
    }

    // A game that sends nothing until the player types still has the round trip the connection was made with
    void test_theKernelsRoundTripReachesTheSessionBeforeTheGameSendsAnything()
    {
        const QString name = qsl("Headless Kernel Latency Silent");
        QVERIFY(writeProfile(name, QString()));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);

        THeadlessSession session;
        QList<std::optional<double>> lags;
        connect(&session, &THeadlessSession::latencyChanged, this, [&](const QString& profile, const std::optional<double> network, const double) {
            QCOMPARE(profile, name);
            lags.append(network);
        });
        QCOMPARE(session.start({.profile = name, .connect = true}), THeadlessSession::StartResult::started);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 10000);
        std::unique_ptr<QTcpSocket> game(server.nextPendingConnection());
        QTRY_VERIFY_WITH_TIMEOUT(!lags.isEmpty(), 10000);
        QVERIFY2(lags.constFirst(), "A connection the game has sent nothing on gave no network figure");
        QVERIFY2(*lags.constFirst() >= 0 && *lags.constFirst() < 0.25, qPrintable(QString::number(*lags.constFirst())));
        QVERIFY(session.shutdown(false));
    }

    // Without the operating system's figure there is nothing to show until text arrives
    void test_noLagIsSentForASilentGameWithoutTheKernelsRoundTrip()
    {
        const QString name = qsl("Headless Latency Silent");
        QVERIFY(writeProfile(name, QString()));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);

        THeadlessSession session;
        QSignalSpy lags(&session, &THeadlessSession::latencyChanged);
        QSignalSpy connected(&session, &THeadlessSession::connected);
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        session.host()->mTelnet.mKernelNetworkLatencyAllowed = false;
        session.host()->mTelnet.reconnect();
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 10000);
        std::unique_ptr<QTcpSocket> game(server.nextPendingConnection());
        QTRY_COMPARE_WITH_TIMEOUT(connected.count(), 1, 10000);
        // Several times the pacing interval
        QTest::qWait(500);
        QCOMPARE(lags.count(), 0);
        QVERIFY(session.shutdown(false));
    }

    // Where the operating system has no figure the lag is timed from a command to the game's reply, which a game
    // without GA does not allow
    void test_theLagTheLatencyBoxShowsReachesTheSession()
    {
        const QString name = qsl("Headless Latency");
        QVERIFY(writeProfile(name, QString()));
        TelnetServerStub server;
        server.setWelcomeMessage(qsl("Welcome to the latency test."));
        server.start(qsl("127.0.0.1"));
        QVERIFY(server.isListening());
        QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);

        THeadlessSession session;
        QList<std::pair<std::optional<double>, double>> lags;
        connect(&session, &THeadlessSession::latencyChanged, this, [&](const QString& profile, const std::optional<double> network, const double processing) {
            QCOMPARE(profile, name);
            lags.append({network, processing});
        });
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        session.host()->mTelnet.mKernelNetworkLatencyAllowed = false;
        session.host()->mTelnet.reconnect();
        QTRY_VERIFY_WITH_TIMEOUT(!lags.isEmpty(), 10000);
        for (const auto& [network, processing] : lags) {
            QVERIFY(!network);
            QVERIFY(processing >= 0);
        }

        server.sendRaw("hp 10> \xff\xf9");
        QTRY_VERIFY_WITH_TIMEOUT(lags.constLast().first.has_value(), 10000);
        QVERIFY(lags.constLast().second >= 0);

        QVERIFY(session.submit(qsl("look")));
        QTRY_VERIFY_WITH_TIMEOUT(server.receivedSoFar().contains("look"), 10000);
        QTest::qWait(300);
        server.sendRaw("You see a room.\nhp 10> \xff\xf9");
        QTRY_VERIFY_WITH_TIMEOUT(lags.constLast().first.value_or(0) >= 0.25, 10000);
        QVERIFY2(*lags.constLast().first < 5, qPrintable(QString::number(*lags.constLast().first)));
        QVERIFY(session.shutdown(false));
    }

    void test_noLagIsSentWithNoTextOrForAProfileLetGo()
    {
        const QString name = qsl("Headless Latency Let Go");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QSignalSpy lags(&session, &THeadlessSession::latencyChanged);
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QTest::qWait(100);
        QCOMPARE(lags.count(), 0);
        QVERIFY(session.runLua(qsl(R"lua(feedTriggers("headless lag\n"))lua")));
        QTRY_COMPARE_WITH_TIMEOUT(lags.count(), 1, 10000);
        QVERIFY(session.shutdown(false));

        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(feedTriggers("headless lag\n"))lua")));
        QVERIFY(session.shutdown(false));
        QTest::qWait(100);
        QCOMPARE(lags.count(), 1);
    }

    void test_connectingComesBeforeTheConnectionIsMade()
    {
        const QString name = qsl("Headless Connecting");
        QVERIFY(writeProfile(name, QString()));
        TelnetServerStub server;
        server.start(qsl("127.0.0.1"));
        QVERIFY(server.isListening());
        QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);

        THeadlessSession session;
        QSignalSpy connecting(&session, &THeadlessSession::connecting);
        QStringList events;
        followTheConnection(session, events);
        QCOMPARE(session.start({.profile = name, .connect = true}), THeadlessSession::StartResult::started);
        QTRY_VERIFY_WITH_TIMEOUT(events.contains(qsl("connected")), 10000);
        QCOMPARE(events, (QStringList{qsl("connecting"), qsl("connected")}));
        QCOMPARE(connecting.constFirst().at(0).toString(), name);

        events.clear();
        QVERIFY(session.runLua(qsl("reconnect()")));
        QTRY_VERIFY_WITH_TIMEOUT(events.contains(qsl("connected")), 10000);
        QCOMPARE(events.mid(events.indexOf(qsl("connecting"))), (QStringList{qsl("connecting"), qsl("connected")}));
        QVERIFY(session.shutdown(false));
    }

    void test_connectingComesBeforeAConnectionThatCannotBeMade()
    {
        const QString name = qsl("Headless Connecting Refused");
        QVERIFY(writeProfile(name, QString()));
        RefusedPort refused;
        QVERIFY(refused.reserve());
        const quint16 port = refused.port();
        QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(port)).first);

        THeadlessSession session;
        QStringList events;
        followTheConnection(session, events);
        QCOMPARE(session.start({.profile = name, .connect = true}), THeadlessSession::StartResult::started);
        QTRY_VERIFY_WITH_TIMEOUT(events.contains(qsl("disconnected")), 10000);
        QCOMPARE(events, (QStringList{qsl("connecting"), qsl("disconnected")}));
        QVERIFY(session.shutdown(false));
    }

    void test_aConnectCalledOffForASaveThatDidNotLoadEndsInDisconnected()
    {
        const QString name = qsl("Headless Connecting Corrupt");
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, name);
        QVERIFY(QDir().mkpath(saveFolder));
        QFile saveFile(qsl("%1/2020-01-01#00-00-00.xml").arg(saveFolder));
        QVERIFY(saveFile.open(QIODevice::WriteOnly));
        saveFile.write("<?xml version=\"1.0\"?><MudletPackage version=\"1.001\"><HostPackage><Host");
        saveFile.close();
        TelnetServerStub server;
        server.start(qsl("127.0.0.1"));
        QVERIFY(server.isListening());
        QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);

        THeadlessSession session;
        QStringList events;
        followTheConnection(session, events);
        QCOMPARE(session.start({.profile = name, .connect = true}), THeadlessSession::StartResult::loadFailed);
        QTRY_VERIFY_WITH_TIMEOUT(events.contains(qsl("disconnected")), 10000);
        QTest::qWait(500);
        QCOMPARE(events, (QStringList{qsl("connecting"), qsl("disconnected")}));
        QVERIFY(session.shutdown(false));
    }

    void test_aConnectCalledOffDuringTheAddressLookupEndsInDisconnected()
    {
        const QString name = qsl("Headless Connecting Called Off");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QStringList events;
        followTheConnection(session, events);
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(connectToServer("nonexistent.invalid", 23) disconnect())lua")));
        QTRY_VERIFY_WITH_TIMEOUT(events.contains(qsl("disconnected")), 10000);
        QTest::qWait(500);
        QCOMPARE(events, (QStringList{qsl("connecting"), qsl("disconnected")}));
        QVERIFY(session.shutdown(false));
    }

    void test_noConnectingIsSentForAProfileLetGo()
    {
        const QString name = qsl("Headless Connecting Let Go");
        QVERIFY(writeProfile(name, QString()));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);

        THeadlessSession session;
        QSignalSpy connecting(&session, &THeadlessSession::connecting);
        QCOMPARE(session.start({.profile = name, .connect = true}), THeadlessSession::StartResult::started);
        QVERIFY(session.shutdown(false));
        QTest::qWait(100);
        QCOMPARE(connecting.count(), 0);
    }

    void test_whatScriptsEchoComesWithItsColours()
    {
        const QString name = qsl("Headless Echo Colours");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QStringList plain;
        QStringList styled;
        int linkId = 0;
        connect(&session, &THeadlessSession::localText, &session, [&plain](const QString&, const QString& text) {
            plain << text;
        });
        connect(&session, &THeadlessSession::localTextStyled, &session, [&](const QString& profile, const QString& text, const QList<THeadlessSession::TextRun>& runs) {
            QCOMPARE(profile, name);
            // After the plain signal for the same piece
            QCOMPARE(plain.count(), styled.count() + 1);
            QCOMPARE(plain.constLast(), text);
            styled << styledPiece(text, runs);
            for (const THeadlessSession::TextRun& run : runs) {
                if (run.link) {
                    linkId = run.link;
                }
            }
        });
        const auto pieces = [&]() {
            const QStringList taken = styled;
            styled.clear();
            plain.clear();
            return taken.join(qsl(" ; "));
        };
        const QString underline = QString::number(THeadlessSession::TextStyles(THeadlessSession::TextStyle::Underline).toInt());

        QVERIFY(session.runLua(qsl(R"lua(cecho("<red>hot<reset> plain\n"))lua")));
        QCOMPARE(pieces(), qsl("hot|#ff0000|own|0 ;  plain\\n|own|own|0"));
        QVERIFY(session.runLua(qsl(R"lua(decho("<10,20,30:40,50,60>dd<r>\n"))lua")));
        QCOMPARE(pieces(), qsl("dd|#0a141e|#28323c|0 ; \\n|own|own|0"));
        QVERIFY(session.runLua(qsl(R"lua(hecho("#ff00ffpink#r\n"))lua")));
        QCOMPARE(pieces(), qsl("pink|#ff00ff|own|0 ; \\n|own|own|0"));
        QVERIFY(session.runLua(qsl(R"lua(setFgColor(0, 255, 0) setBgColor(0, 0, 255) setUnderline(true) echo("go\non") resetFormat() echo("\n"))lua")));
        QCOMPARE(pieces(), qsl("go\\non|#00ff00|#0000ff|%1 ; \\n|own|own|0").arg(underline));

        // A link in an echo is named, in the colours it was written in
        QVERIFY(session.runLua(qsl(R"lua(echo("see ") echoLink("here", function() end, "the hint", true) echo("\n"))lua")));
        QCOMPARE(pieces(), qsl("see |own|own|0 ; here|own|own|0@ ; \\n|own|own|0"));
        QVERIFY(linkId);
        const std::optional<THeadlessSession::Link> link = session.link(linkId);
        QVERIFY(link);
        QCOMPARE(link->tooltip, qsl("the hint"));

        // A piece that ends a line another left open starts with that line feed, in the colours of what follows
        QVERIFY(session.runLua(qsl(R"lua(echo("open") moveCursor("main", 0, getLineNumber("main")) setFgColor(255, 0, 0) insertText("in") resetFormat() moveCursorEnd("main") echo("\n"))lua")));
        QCOMPARE(pieces(), qsl("open|own|own|0 ; \\nin|#ff0000|own|0 ; \\n\\n|own|own|0"));

        // Text copied in from another buffer keeps its colours, but not the ids of that buffer's links
        QVERIFY(session.runLua(qsl(R"lua(createBuffer("copied")
cecho("copied", "<red>x")
echoLink("copied", "lnk", function() end, "a hint", true)
echo("copied", "\n")
moveCursor("copied", 0, 0)
selectCurrentLine("copied")
copy("copied")
appendBuffer("main"))lua")));
        QCOMPARE(pieces(), qsl("x|#ff0000|own|0 + lnk\\n|own|own|0"));

        // An echo is told in the colours it was written in, though a handler its write ran changed them
        QVERIFY(session.runLua(qsl(R"lua(setConsoleBufferSize("main", 100, 10)
shrunk = 0
registerAnonymousEventHandler("sysBufferShrinkEvent", function() shrunk = shrunk + 1 setFgColor(255, 0, 0) end)
for i = 1, 150 do resetFormat() echo("x\n") end
resetFormat())lua")));
        QVERIFY(session.runLua(qsl("assert(shrunk > 0)")));
        const QString echoed = pieces();
        QVERIFY2(!echoed.contains(qsl("#ff0000")), qPrintable(echoed));
        QVERIFY(session.shutdown(false));
    }

    void test_aCommandsEchoComesWithItsColours()
    {
        const QString name = qsl("Headless Command Echo Colours");
        QVERIFY(writeProfile(name, QString()));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);

        THeadlessSession session;
        bool prompted = false;
        connect(&session, &THeadlessSession::outputLine, &session, [&prompted](const QString&, const QString&, const bool isPrompt) {
            prompted = prompted || isPrompt;
        });
        QStringList styled;
        bool afterPrefix = false;
        connect(&session, &THeadlessSession::localTextStyled, &session, [&styled, &afterPrefix](const QString&, const QString& text, const QList<THeadlessSession::TextRun>& runs) {
            // Not Mudlet's own messages, such as a PTB's welcome: each is a "[  OK  ]  - " prefix, then its text
            const bool prefix = text.startsWith(QLatin1Char('['));
            if (!prefix && !afterPrefix) {
                styled << styledPiece(text, runs);
            }
            afterPrefix = prefix;
        });
        QCOMPARE(session.start({.profile = name, .connect = true}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"(tempTrigger("Welcome", [[send("from a trigger")]]))")));
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 10000);
        std::unique_ptr<QTcpSocket> game(server.nextPendingConnection());
        game->write("Welcome\r\nhp 10> \xff\xf9");
        QTRY_VERIFY_WITH_TIMEOUT(prompted, 10000);
        // In a trigger, at the prompt, and below other text, each in the command's own colours
        QVERIFY(session.submit(qsl("look")));
        QVERIFY(session.runLua(qsl(R"lua(echo("later\n"))lua")));
        QVERIFY(session.submit(qsl("again")));
        QCOMPARE(styled.join(qsl(" ; ")), qsl("from a trigger\\n|#717100|own|0 ; look\\n|#717100|own|0 ; later\\n|own|own|0 ; again\\n|#717100|own|0"));
        QVERIFY(session.shutdown(false));
    }

    // The console draws these on the end of a line that was already sent whole
    void test_whatTheConsoleDrawsOnTheLineAboveSaysSo()
    {
        const QString name = qsl("Headless Echo Anchor");
        QVERIFY(writeProfile(name, QString()));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QVERIFY(MudletApp::writeProfileData(name, qsl("url"), qsl("127.0.0.1")).first);
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);

        THeadlessSession session;
        bool prompted = false;
        connect(&session, &THeadlessSession::outputLine, &session, [&prompted](const QString&, const QString&, const bool isPrompt) {
            prompted = prompted || isPrompt;
        });
        QCOMPARE(session.start({.profile = name, .connect = true}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(qsl(R"lua(tempTrigger("Welcome", [[echo(" <tagged>") echo(" <twice>") send("from a trigger")]])
tempTrigger("Second", [[echo(" <second>")]])
tempTrigger("Third", [[echo("\n<below>")]]))lua")));
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 10000);
        std::unique_ptr<QTcpSocket> game(server.nextPendingConnection());
        QStringList local;
        connect(&session, &THeadlessSession::localTextStyled, &session, [&local](const QString&, const QString& text, const QList<THeadlessSession::TextRun>&, const bool continuesLine) {
            local << (continuesLine ? qsl("+") : qsl("|")) + QString(text).replace(QChar::LineFeed, qsl("\\n"));
        });
        game->write("Welcome\r\nSecond\r\nThird\r\nhp 10> \xff\xf9");
        QTRY_VERIFY_WITH_TIMEOUT(prompted, 10000);
        QVERIFY(session.submit(qsl("look")));
        QVERIFY(session.runLua(qsl(R"lua(echo("later\n"))lua")));
        QVERIFY(session.submit(qsl("again")));
        // The first echo onto a trigger's line and the command typed at the prompt; a piece still open is
        // carried on without it, and a command below other text is a line of its own
        QCOMPARE(local.join(QString()), qsl("+ <tagged>| <twice>|\\nfrom a trigger\\n+ <second>+\\n\\n<below>+\\nlook\\n|later\\n|again\\n"));

        QStringList shown;
        connect(&session, &THeadlessSession::lineShown, &session, [&shown](const QString&, const QString& text, bool, const QList<THeadlessSession::TextRun>&, qint64, const bool continuesLine) {
            shown << (continuesLine ? qsl("+") : qsl("|")) + QString(text).replace(QChar::LineFeed, qsl("\\n"));
        });
        QVERIFY(session.runLua(qsl(R"lua(tempRegexTrigger("^gag and echo$", [[deleteLine() echo(" echoed") echo(" twice")]])
tempRegexTrigger("^gag and cecho$", [[deleteLine() cecho("\n<red>OUCH")]])
tempRegexTrigger("^feed and echo$", [[feedTriggers("fed\n") echo("echoed after the feed")]])
tempRegexTrigger("^send$", [[send("a command")]])
tempRegexTrigger("^send empty$", [[send("")]])
tempRegexTrigger("^gag and end$", [[deleteLine() echo("\n")]])
feedTriggers("before\ngag and echo\nbefore cecho\ngag and cecho\nfeed and echo\nsend\nsend empty\ngag and end\nlast\n"))lua")));
        // An echo after deleteLine() goes on the line above, unless it starts with a line feed or follows fed
        // lines; the blank line of an empty command echo is sent, and a line feed that only ends a line is not
        QCOMPARE(shown.join(QString()), qsl("|before+ echoed twice|before cecho|OUCH|feed and echo|fed|echoed after the feed|send|a command|send empty||last"));
        QVERIFY(session.shutdown(false));
    }

    // Text the console draws on a line of its own must not say it joins the line above
    void test_onlyWhatTheConsoleDrawsOnTheLineAboveSaysSo()
    {
        const QString name = qsl("Headless Echo Anchor Lines");
        QVERIFY(writeProfile(name, QString()));
        QStringList events;
        const auto mark = [](const QString& kind, const bool continuesLine, const QString& text) {
            return kind + (continuesLine ? qsl("+:") : qsl(":")) + QString(text).replace(QChar::LineFeed, qsl("\\n"));
        };
        const QString triggers = qsl(R"lua(
tempRegexTrigger("^two sends$", [[send("a") send("b")]])
tempRegexTrigger("^send tag$", [[send("a")]])
tempRegexTrigger("^send tag$", [[echo(" <tag>")]])
tempRegexTrigger("^sendall$", [[sendAll("n", "e", "look")]])
tempRegexTrigger("^send echo$", [[send("a") echo("x\n")]])
tempRegexTrigger("^$", [[if blankLineEchoes then echo("onblank\n") end]])
tempRegexTrigger("^feed echo$", [[feedTriggers("fed\n") echo("note\n")]])
tempRegexTrigger("^clear send$", [[clearWindow() send("c")]])
tempRegexTrigger("^plain$", [[echo(" tag\n")]])
tempRegexTrigger("^gag echo send$", [[deleteLine() echo(" R5") send("s")]])
tempRegexTrigger("^gag cecho send$", [[deleteLine() cecho("<red> A") cecho("<blue>B") send("x")]])
tempRegexTrigger("^gag echo feed$", [[deleteLine() echo(" R8") feedTriggers("fed\n")]])
tempRegexTrigger("^gag insert$", [[deleteLine() moveCursorEnd() insertText(" I")]])
tempRegexTrigger("^gag onto blank$", [[deleteLine() echo("R9")]])
tempRegexTrigger("^nest plain$", [[feedTriggers("inner x\n") echo(" N")]])
tempRegexTrigger("^inner x$", [[echo(" X")]])
tempRegexTrigger("^nest sendin$", [[feedTriggers("send tagx\n") echo(" N")]])
tempRegexTrigger("^nest gagsend$", [[deleteLine() feedTriggers("send tagx\n") echo(" N")]])
tempRegexTrigger("^send tagx$", [[send("a")]])
tempRegexTrigger("^nest deep$", [[feedTriggers("mid deep\n") echo(" O")]])
tempRegexTrigger("^mid deep$", [[feedTriggers("deep none\n")]])
tempRegexTrigger("^nest ins$", [[feedTriggers("\n") moveCursor("main", 0, getLastLineNumber("main") - 1) insertText("x")]])
tempRegexTrigger("^gag feed echo$", [[deleteLine() feedTriggers("fed\n") echo("after")]])
tempRegexTrigger("^current$", [[moveCursor("main", 3, getLineNumber("main") - 1) insertText("X")]])
)lua");
        const QStringList fed{qsl(R"(feedTriggers("first\ntwo sends\n"))"),
                              qsl(R"(feedTriggers("send tag\n"))"),
                              qsl(R"(feedTriggers("sendall\n"))"),
                              qsl(R"(feedTriggers("send echo\n"))"),
                              qsl(R"(feedTriggers("feed echo\n"))"),
                              qsl(R"(feedTriggers("clear send\n"))"),
                              qsl(R"(feedTriggers("plain\n"))"),
                              qsl(R"(feedTriggers("one\ngag echo send\nbelow\n"))"),
                              qsl(R"(feedTriggers("one\ngag cecho send\nbelow\n"))"),
                              qsl(R"(feedTriggers("one\ngag echo feed\nbelow\n"))"),
                              qsl(R"(feedTriggers("one\ngag insert\nbelow\n"))"),
                              qsl(R"(feedTriggers("one\n\ngag onto blank\nbelow\n"))"),
                              qsl(R"(feedTriggers("one\ngag feed echo\nbelow\n"))"),
                              qsl(R"(blankLineEchoes = true feedTriggers("\n"))"),
                              qsl(R"(feedTriggers("nest plain\n"))"),
                              qsl(R"(feedTriggers("nest sendin\n"))"),
                              qsl(R"(feedTriggers("one\nnest gagsend\n"))"),
                              qsl(R"(feedTriggers("nest deep\n"))"),
                              qsl(R"(blankLineEchoes = false feedTriggers("nest ins\n"))"),
                              qsl(R"(feedTriggers("abc\ncurrent\n"))")};
        const auto run = [&events, &fed](THeadlessSession& session) {
            QStringList steps;
            for (const QString& text : fed) {
                events.clear();
                if (!session.runLua(text)) {
                    return QStringList{qsl("the Lua did not run")};
                }
                steps << events.join(qsl(" "));
            }
            return steps;
        };
        {
            THeadlessSession session;
            QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
            QVERIFY(session.runLua(triggers));
            connect(&session, &THeadlessSession::outputLine, &session, [&events, &mark](const QString&, const QString& text, bool) {
                events << mark(qsl("O"), false, text);
            });
            connect(&session, &THeadlessSession::localTextStyled, &session, [&events, &mark](const QString&, const QString& text, const QList<THeadlessSession::TextRun>&, const bool continuesLine) {
                events << mark(qsl("T"), continuesLine, text);
            });
            const QStringList expected{qsl("O:first O:two sends T:a\\n T:b\\n"),
                                       qsl("O:send tag T:a\\n T: <tag>"),
                                       qsl("O:sendall T:\\nn\\n T:e\\n T:look\\n"),
                                       qsl("O:send echo T:a\\n T:x\\n"),
                                       qsl("O:feed echo O:fed T:note\\n"),
                                       qsl("O:clear send T:c\\n"),
                                       qsl("O:plain T+: tag\\n"),
                                       qsl("O:one O:gag echo send T+: R5 T:\\ns\\n O:below"),
                                       qsl("O:one O:gag cecho send T+: A T:B T:\\nx\\n O:below"),
                                       qsl("O:one O:gag echo feed T+: R8 O:fed O:below"),
                                       qsl("O:one O:gag insert T:\\n I O:below"),
                                       qsl("O:one O: O:gag onto blank T:\\nR9 O:below"),
                                       qsl("O:one O:gag feed echo O:fed T:\\nafter O:below"),
                                       qsl("O: T+:\\nonblank\\n"),
                                       qsl("O:nest plain O:inner x T+: X T:\\n N"),
                                       qsl("O:nest sendin O:send tagx T:\\na\\n T: N"),
                                       qsl("O:one O:nest gagsend O:send tagx T:\\na\\n T: N"),
                                       qsl("O:nest deep O:mid deep O:deep none T:\\n O"),
                                       qsl("O:nest ins O: T:\\nx"),
                                       qsl("O:abc O:current T:\\nX")};
            QCOMPARE(run(session), expected);
            QVERIFY(session.shutdown(false));
        }
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QVERIFY(session.runLua(triggers));
        connect(&session,
                &THeadlessSession::lineShown,
                &session,
                [&events, &mark](const QString&, const QString& text, bool, const QList<THeadlessSession::TextRun>&, qint64, const bool continuesLine) {
                    events << mark(qsl("S"), continuesLine, text);
                });
        const QStringList expected{qsl("S:first S:two sends S:a S:b"),
                                   qsl("S:send tag S:a S: <tag>"),
                                   qsl("S:sendall S:n S:e S:look"),
                                   qsl("S:send echo S:a S:x"),
                                   qsl("S:feed echo S:fed S:note"),
                                   qsl("S:c"),
                                   qsl("S:plain tag\\n"),
                                   qsl("S:one S+: R5 S:s S:below"),
                                   qsl("S:one S+: AB S:x S:below"),
                                   qsl("S:one S+: R8 S:fed S:below"),
                                   qsl("S:one S: I S:below"),
                                   qsl("S:one S: S+:R9 S:below"),
                                   qsl("S:one S:fed S:after S:below"),
                                   qsl("S:onblank\\n"),
                                   qsl("S:nest plain S:inner x X S: N"),
                                   qsl("S:nest sendin S:send tagx S:a S: N"),
                                   qsl("S:one S:send tagx S:a S: N"),
                                   qsl("S:nest deep S:mid deep S:deep none S: O"),
                                   qsl("S:nest ins S: S+:x"),
                                   // The pass's own line is sent ahead of what it wrote onto the line above
                                   qsl("S:abc S:current S:X")};
        QCOMPARE(run(session), expected);
        QVERIFY(session.shutdown(false));
    }

    // A line lineShown sent that a script then changes or deletes where it stands comes again, by its id
    void test_aLineAScriptChangesAfterItWasShownIsSentAgain()
    {
        const QString name = qsl("Headless Lines Updated");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QHash<QString, qint64> idOf;
        connect(&session,
                &THeadlessSession::lineShown,
                &session,
                [&idOf](const QString&, const QString& text, bool, const QList<THeadlessSession::TextRun>&, qint64, bool, const QList<qint64>& lineIds) {
                    const QStringList lines = text.split(QChar::LineFeed);
                    for (int i = 0; i < lines.size() && i < lineIds.size(); ++i) {
                        idOf.insert(lines.at(i), lineIds.at(i));
                    }
                });
        // No line is followed while nothing listens for its updates
        QVERIFY(session.runLua(qsl(R"(feedTriggers("unfollowed\n"))")));
        QVERIFY(idOf.contains(qsl("unfollowed")));
        QCOMPARE(idOf.value(qsl("unfollowed")), qint64(0));
        QSignalSpy updated(&session, &THeadlessSession::linesUpdated);
        const auto updates = [&updated]() {
            QList<THeadlessSession::LineUpdate> all;
            for (const QVariantList& arguments : std::as_const(updated)) {
                all.append(arguments.at(1).value<QList<THeadlessSession::LineUpdate>>());
            }
            updated.clear();
            return all;
        };
        QVERIFY(session.runLua(qsl(R"lua(
function headlessLineOf(text)
  for i = getLineCount(), 0, -1 do
    moveCursor("main", 0, i)
    if getCurrentLine() == text then return i end
  end
end
feedTriggers("alpha\nbeta\ngamma\n")
)lua")));
        const qint64 alpha = idOf.value(qsl("alpha"));
        const qint64 beta = idOf.value(qsl("beta"));
        const qint64 gamma = idOf.value(qsl("gamma"));
        QVERIFY(alpha > 0 && beta > 0 && gamma > 0);
        QCOMPARE(QSet<qint64>({alpha, beta, gamma}).size(), 3);
        QVERIFY(session.runLua(qsl(R"(moveCursor("main", 0, headlessLineOf("unfollowed")) selectCurrentLine() replace("UNFOLLOWED") moveCursorEnd())")));
        QVERIFY(!updated.wait(200));

        QVERIFY(session.runLua(qsl(R"(moveCursor("main", 0, headlessLineOf("beta")) selectCurrentLine() replace("BETA") moveCursorEnd())")));
        QVERIFY(updated.wait(1000));
        QList<THeadlessSession::LineUpdate> got = updates();
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().lineId, beta);
        QCOMPARE(got.first().text, qsl("BETA"));
        QVERIFY(!got.first().deleted);

        // A restyle is a change, as are two lines a turn changed, sent once and in the order they stand
        QVERIFY(session.runLua(qsl(R"lua(
moveCursor("main", 0, headlessLineOf("gamma")) selectCurrentLine() setFgColor(255, 0, 0)
moveCursor("main", 0, headlessLineOf("alpha")) selectCurrentLine() replace("ALPHA")
moveCursorEnd()
)lua")));
        QVERIFY(updated.wait(1000));
        QCOMPARE(updated.size(), 1);
        got = updates();
        QCOMPARE(got.size(), 2);
        QCOMPARE(got.at(0).lineId, alpha);
        QCOMPARE(got.at(0).text, qsl("ALPHA"));
        QCOMPARE(got.at(1).lineId, gamma);
        QCOMPARE(got.at(1).text, qsl("gamma"));
        QVERIFY(!got.at(1).runs.isEmpty());
        QCOMPARE(got.at(1).runs.first().foreground, QColor(255, 0, 0));

        QVERIFY(session.runLua(qsl(R"(moveCursor("main", 0, headlessLineOf("BETA")) deleteLine() moveCursorEnd())")));
        QVERIFY(updated.wait(1000));
        got = updates();
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().lineId, beta);
        QVERIFY(got.first().deleted);
        QVERIFY(got.first().text.isEmpty());

        // A line shown after them is not one of theirs, and a clear forgets them all
        QVERIFY(session.runLua(qsl(R"(feedTriggers("delta\n"))")));
        QVERIFY(idOf.value(qsl("delta")) > 0);
        QVERIFY(!QSet<qint64>({alpha, beta, gamma}).contains(idOf.value(qsl("delta"))));
        QVERIFY(session.runLua(qsl(R"(clearWindow() feedTriggers("after\n") moveCursor("main", 0, headlessLineOf("after")) selectCurrentLine() replace("AFTER") moveCursorEnd())")));
        QVERIFY(updated.wait(1000));
        got = updates();
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().lineId, idOf.value(qsl("after")));
        QCOMPARE(got.first().text, qsl("AFTER"));
        QVERIFY(session.shutdown(false));
    }

    void test_aLineFedInsideATriggerIsUpdatedForWhatTheTriggerDidNext()
    {
        const QString name = qsl("Headless Nested Line Updates");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QHash<QString, qint64> idOf;
        followLineIds(session, idOf);
        QSignalSpy updated(&session, &THeadlessSession::linesUpdated);
        // The lines it feeds are sent after its own, once it has ended, as they were when the feed ended
        QVERIFY(session.runLua(qsl(R"lua(
function headlessLineOf(text)
  for i = getLineCount(), 0, -1 do
    moveCursor("main", 0, i)
    if getCurrentLine() == text then return i end
  end
end
tempRegexTrigger("^outer$", [[feedTriggers("gone\nkept\n") headlessLineOf("gone") deleteLine() headlessLineOf("kept") selectCurrentLine() replace("KEPT") moveCursorEnd()]])
feedTriggers("outer\n")
)lua")));
        QVERIFY2(idOf.value(qsl("gone")) > 0 && idOf.value(qsl("kept")) > 0, qPrintable(QStringList(idOf.keys()).join(u',')));
        QVERIFY(updated.wait(1000));
        const QList<THeadlessSession::LineUpdate> got = takeUpdates(updated);
        QCOMPARE(got.size(), 2);
        QCOMPARE(got.at(0).lineId, idOf.value(qsl("gone")));
        QVERIFY(got.at(0).deleted);
        QCOMPARE(got.at(1).lineId, idOf.value(qsl("kept")));
        QCOMPARE(got.at(1).text, qsl("KEPT"));
        QVERIFY(session.shutdown(false));
    }

    void test_eachLineIdIsOfTheLineItsTextStandsOn()
    {
        const QString name = qsl("Headless Line Ids In Step");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QHash<QString, qint64> idOf;
        followLineIds(session, idOf);
        QSignalSpy updated(&session, &THeadlessSession::linesUpdated);
        // A line feed a script writes into a line parts the text sent, into a line not followed, without moving the
        // ids of the lines after it
        QVERIFY(session.runLua(qsl(R"lua(
tempRegexTrigger("^first$", [[echo("\nsecond") wrapLine("main", getLineNumber()) selectString("first", 1) replace("one\ntwo")]])
feedTriggers("first\n")
)lua")));
        QStringList seen;
        for (auto it = idOf.cbegin(); it != idOf.cend(); ++it) {
            seen << qsl("%1=%2").arg(it.key()).arg(it.value());
        }
        QVERIFY2(idOf.value(qsl("one")) > 0, qPrintable(seen.join(u',')));
        QVERIFY2(idOf.contains(qsl("two")) && idOf.value(qsl("two")) == 0, qPrintable(seen.join(u',')));
        QVERIFY2(idOf.value(qsl("second")) > 0 && idOf.value(qsl("second")) != idOf.value(qsl("one")), qPrintable(seen.join(u',')));
        QVERIFY(session.runLua(qsl(R"lua(
for i = getLineCount(), 0, -1 do
  moveCursor("main", 0, i)
  if getCurrentLine() == "second" then break end
end
selectCurrentLine() replace("SECOND") moveCursorEnd()
)lua")));
        QVERIFY(updated.wait(1000));
        const QList<THeadlessSession::LineUpdate> got = takeUpdates(updated);
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().lineId, idOf.value(qsl("second")));
        QCOMPARE(got.first().text, qsl("SECOND"));
        QVERIFY(session.shutdown(false));
    }

    void test_anEchoOntoALineShownBeforeUpdatesWereFollowedIsNotFollowed()
    {
        const QString name = qsl("Headless Line Ids Followed Late");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QHash<QString, qint64> idOf;
        followLineIds(session, idOf);
        QVERIFY(session.runLua(qsl(R"(feedTriggers("before\n"))")));
        QCOMPARE(idOf.value(qsl("before"), -1), qint64(0));
        QSignalSpy updated(&session, &THeadlessSession::linesUpdated);
        // Drawn on the end of a line the app was told it does not follow, so not followed either
        QVERIFY(session.runLua(qsl(R"lua(tempRegexTrigger("^gag$", [[deleteLine() echo(" tail")]]) feedTriggers("gag\n"))lua")));
        QCOMPARE(idOf.value(qsl(" tail"), -1), qint64(0));
        QVERIFY(session.runLua(qsl(R"lua(
for i = getLineCount(), 0, -1 do
  moveCursor("main", 0, i)
  if getCurrentLine() == "before tail" then break end
end
selectCurrentLine() replace("BEFORE") moveCursorEnd()
)lua")));
        QVERIFY(!updated.wait(200));
        QVERIFY(session.shutdown(false));
    }

    // An edit to a table row drops its block, whose cells' offsets would no longer hold; one to a heading's text keeps it
    void test_anUpdatedLineCarriesItsMarkdownBlock()
    {
        const QString name = qsl("Headless Line Updates Markdown");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        using Block = THeadlessSession::MarkdownBlock;
        QMap<Block::Kind, qint64> idOfKind;
        connect(&session,
                &THeadlessSession::lineShown,
                &session,
                [&idOfKind](const QString&, const QString&, bool, const QList<THeadlessSession::TextRun>&, qint64, bool, const QList<qint64>& lineIds, const Block& markdown) {
                    if (!lineIds.isEmpty()) {
                        idOfKind.insert(markdown.kind, lineIds.first());
                    }
                });
        QSignalSpy updated(&session, &THeadlessSession::linesUpdated);
        QVERIFY(session.runLua(qsl("feedTelnet('\\27]67;1\\27\\\\# SpecUpdHead\\n\\n| SpecUpdA |\\n|---|\\n| SpecUpdCell |\\n\\27]67;0\\27\\\\')")));
        // No line feed follows the closing sequence, so cTelnet holds the table until its posting timer fires
        QTRY_VERIFY_WITH_TIMEOUT(idOfKind.value(Block::Kind::tableRow) > 0, 5000);
        QVERIFY(idOfKind.value(Block::Kind::heading) > 0);
        QVERIFY(session.runLua(qsl(R"lua(
for _, text in ipairs({"SpecUpdCell", "SpecUpdHead"}) do
  for i = getLineCount(), 0, -1 do
    moveCursor("main", 0, i)
    if getCurrentLine():find(text, 1, true) then break end
  end
  selectString(text, 1) replace(text .. "Edited")
end
moveCursorEnd()
)lua")));
        QTRY_VERIFY_WITH_TIMEOUT(!updated.isEmpty(), 1000);
        const QList<THeadlessSession::LineUpdate> got = takeUpdates(updated);
        QCOMPARE(got.size(), 2);
        const auto updateOf = [&got](const qint64 lineId) {
            return std::find_if(got.cbegin(), got.cend(), [lineId](const THeadlessSession::LineUpdate& update) {
                return update.lineId == lineId;
            });
        };
        const auto row = updateOf(idOfKind.value(Block::Kind::tableRow));
        QVERIFY(row != got.cend());
        QVERIFY(row->text.contains(qsl("SpecUpdCellEdited")));
        QCOMPARE(row->markdown.kind, Block::Kind::none);
        const auto heading = updateOf(idOfKind.value(Block::Kind::heading));
        QVERIFY(heading != got.cend());
        QVERIFY(heading->text.endsWith(qsl("SpecUpdHeadEdited")));
        QCOMPARE(heading->markdown.kind, Block::Kind::heading);
        QCOMPARE(heading->text.mid(heading->markdown.contentStart), qsl("SpecUpdHeadEdited"));
        QVERIFY(session.shutdown(false));
    }

    void test_lineIdsAreKeptOnlyWhileLineUpdatesAreFollowed()
    {
        const QString name = qsl("Headless Line Ids Kept While Followed");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QHash<QString, qint64> idOf;
        followLineIds(session, idOf);
        const TBuffer& buffer = session.host()->mainConsoleModel().buffer;
        QVERIFY(session.runLua(qsl(R"lua(
function headlessReplaceLine(text, with)
  for i = getLineCount(), 0, -1 do
    moveCursor("main", 0, i)
    if getCurrentLine() == text then
      selectCurrentLine() replace(with) moveCursorEnd()
      return
    end
  end
end
feedTriggers("before\n")
)lua")));
        QCOMPARE(idOf.value(qsl("before"), -1), qint64(0));
        QVERIFY(buffer.lineIdBuffer.isEmpty());

        // The lines already held get ids once an app follows them, but only those sent since are followed
        std::optional<QSignalSpy> updated(std::in_place, &session, &THeadlessSession::linesUpdated);
        QVERIFY(session.runLua(qsl(R"(feedTriggers("followed\n"))")));
        QCOMPARE(buffer.lineIdBuffer.size(), buffer.lineBuffer.size());
        const qint64 followed = idOf.value(qsl("followed"));
        QVERIFY(followed > 0);
        QCOMPARE(buffer.lineIdBuffer.at(buffer.lineBuffer.indexOf(qsl("followed"))), followed);
        QVERIFY(session.runLua(qsl(R"(headlessReplaceLine("before", "BEFORE"))")));
        QVERIFY(!updated->wait(200));
        QVERIFY(session.runLua(qsl(R"(headlessReplaceLine("followed", "FOLLOWED"))")));
        QVERIFY(updated->wait(1000));
        QList<THeadlessSession::LineUpdate> got = takeUpdates(*updated);
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().lineId, followed);
        QCOMPARE(got.first().text, qsl("FOLLOWED"));

        // Let go of with the next line, so a line sent before is not followed when an app follows them again
        updated.reset();
        QVERIFY(session.runLua(qsl(R"(feedTriggers("unfollowed\n"))")));
        QCOMPARE(idOf.value(qsl("unfollowed"), -1), qint64(0));
        QVERIFY(buffer.lineIdBuffer.isEmpty());
        updated.emplace(&session, &THeadlessSession::linesUpdated);
        QVERIFY(session.runLua(qsl(R"(feedTriggers("again\n"))")));
        const qint64 again = idOf.value(qsl("again"));
        QVERIFY(again > followed);
        QVERIFY(session.runLua(qsl(R"(headlessReplaceLine("FOLLOWED", "followed"))")));
        QVERIFY(!updated->wait(200));
        QVERIFY(session.runLua(qsl(R"(headlessReplaceLine("again", "AGAIN"))")));
        QVERIFY(updated->wait(1000));
        got = takeUpdates(*updated);
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().lineId, again);
        QVERIFY(session.shutdown(false));
    }

    void test_linesTrimmedOffTheTopLeaveTheRestFollowed()
    {
        const QString name = qsl("Headless Line Ids Trimmed");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QHash<QString, qint64> idOf;
        followLineIds(session, idOf);
        QSignalSpy updated(&session, &THeadlessSession::linesUpdated);
        QVERIFY(session.runLua(qsl(R"lua(
setConsoleBufferSize("main", 100, 50)
local lines = {}
for i = 1, 160 do lines[i] = "line " .. i end
feedTriggers(table.concat(lines, "\n") .. "\n")
)lua")));
        QVERIFY(idOf.value(qsl("line 150")) > 0);
        QVERIFY(session.runLua(qsl(R"(assert(getLineCount() < 160))")));
        // Trimmed lines go without an update
        QVERIFY(!updated.wait(200));
        QVERIFY(session.runLua(qsl(R"lua(
for i = getLineCount(), 0, -1 do
  moveCursor("main", 0, i)
  if getCurrentLine() == "line 150" then break end
end
selectCurrentLine() replace("LINE 150") moveCursorEnd()
)lua")));
        QVERIFY(updated.wait(1000));
        const QList<THeadlessSession::LineUpdate> got = takeUpdates(updated);
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().lineId, idOf.value(qsl("line 150")));
        QCOMPARE(got.first().text, qsl("LINE 150"));
        QVERIFY(session.shutdown(false));
    }

    void test_aHeldLineIsUpdatedOnlyOnceItWasShown()
    {
        const QString name = qsl("Headless Held Line Updates");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QHash<QString, qint64> idOf;
        followLineIds(session, idOf);
        QList<qint64> shownIds;
        QList<qint64> updatedBeforeShown;
        int updates = 0;
        connect(&session,
                &THeadlessSession::lineShown,
                &session,
                [&shownIds](const QString&, const QString&, bool, const QList<THeadlessSession::TextRun>&, qint64, bool, const QList<qint64>& lineIds) {
                    shownIds.append(lineIds);
                });
        connect(&session, &THeadlessSession::linesUpdated, &session, [&](const QString&, const QList<THeadlessSession::LineUpdate>& lineUpdates) {
            for (const THeadlessSession::LineUpdate& update : lineUpdates) {
                ++updates;
                if (!shownIds.contains(update.lineId)) {
                    updatedBeforeShown.append(update.lineId);
                }
            }
        });
        // An app that runs the event loop while a pass still holds the lines it fed
        connect(&session, &THeadlessSession::outputLine, &session, [](const QString&, const QString& text, bool, const QList<THeadlessSession::TextRun>&, qint64) {
            if (text == qsl("last")) {
                QCoreApplication::processEvents();
            }
        });
        QVERIFY(session.runLua(qsl(R"lua(
function headlessLineOf(text)
  for i = getLineCount(), 0, -1 do
    moveCursor("main", 0, i)
    if getCurrentLine() == text then return i end
  end
end
tempRegexTrigger("^outer$", [[feedTriggers("gone\nkept\n") headlessLineOf("gone") deleteLine() headlessLineOf("kept") selectCurrentLine() replace("KEPT") moveCursorEnd() feedTriggers("last\n")]])
feedTriggers("outer\n")
)lua")));
        QVERIFY(QTest::qWaitFor(
                [&updates]() {
                    return updates >= 2;
                },
                1000));
        QVERIFY2(updatedBeforeShown.isEmpty(), qPrintable(QString::number(updatedBeforeShown.size())));
        QVERIFY(session.shutdown(false));
    }

    void test_aLineFeedInAMiddleRowLeavesTheRowsAfterItTheirIds()
    {
        const QString name = qsl("Headless Line Ids Middle Row");
        QVERIFY(writeProfile(name, QString()));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QHash<QString, qint64> idOf;
        followLineIds(session, idOf);
        QSignalSpy updated(&session, &THeadlessSession::linesUpdated);
        QVERIFY(session.runLua(qsl(R"lua(
function headlessLineOf(text)
  for i = getLineCount(), 0, -1 do
    moveCursor("main", 0, i)
    if getCurrentLine() == text then return i end
  end
end
tempRegexTrigger("^first$", [[echo("\nsecond\nthird") wrapLine("main", getLineNumber()) headlessLineOf("second") selectString("second", 1) replace("2a\n2b") moveCursorEnd()]])
feedTriggers("first\n")
)lua")));
        QStringList seen;
        for (auto it = idOf.cbegin(); it != idOf.cend(); ++it) {
            seen << qsl("%1=%2").arg(it.key()).arg(it.value());
        }
        QVERIFY2(idOf.value(qsl("first")) > 0 && idOf.value(qsl("2a")) > 0, qPrintable(seen.join(u',')));
        QVERIFY2(idOf.contains(qsl("2b")) && idOf.value(qsl("2b")) == 0, qPrintable(seen.join(u',')));
        QVERIFY2(idOf.value(qsl("third")) > 0 && idOf.value(qsl("third")) != idOf.value(qsl("2a")), qPrintable(seen.join(u',')));
        QVERIFY(session.shutdown(false));
    }
};

#include "HeadlessSessionOutputTest.moc"
MUDLET_GROUPED_TEST_MAIN(HeadlessSessionOutputTest)

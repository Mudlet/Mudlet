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

/*
 * The platform services an app that embeds Mudlet through THeadlessSession supplies in place of the ones the
 * desktop gets from Qt Widgets: the clipboard, a file picker, opening a web page, speech, and the sounds and
 * refused certificates it shows.
 *
 * Run with: ctest -R HeadlessSessionPlatformTest -V
 */

#include <QClipboard>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QtTest/QtTest>
#if !defined(QT_NO_SSL)
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#endif

#include "Host.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "THeadlessSession.h"
#include "TLuaInterpreter.h"
#include "TMedia.h"
#include "TMediaData.h"
#if !defined(QT_NO_SSL)
#include "LoopbackTlsCertificate.h"
#endif

#include "GroupedTest.h"

class HeadlessSessionPlatformTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;

    static bool writeProfile(const QString& name)
    {
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, name);
        if (!QDir().mkpath(saveFolder)) {
            return false;
        }
        QFile saveFile(qsl("%1/2020-01-01#00-00-00.xml").arg(saveFolder));
        if (!saveFile.open(QIODevice::WriteOnly)) {
            return false;
        }
        saveFile.write(R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE MudletPackage>
<MudletPackage version="1.001">
<HostPackage><Host></Host></HostPackage>
</MudletPackage>
)");
        return true;
    }

    static QString luaGlobalString(Host* host, const char* name)
    {
        lua_State* L = host->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, name);
        // Anything but a string names its type, so an empty string cannot pass for nil
        const QString value = lua_type(L, -1) == LUA_TSTRING ? QString::fromUtf8(lua_tostring(L, -1)) : qsl("<%1>").arg(QString::fromUtf8(luaL_typename(L, -1)));
        lua_pop(L, 1);
        return value;
    }

    // 50ms of 8kHz 8-bit mono silence
    static bool writeSilentWav(const QString& path)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            return false;
        }
        const quint32 samples = 400;
        QByteArray wav;
        QDataStream stream(&wav, QIODevice::WriteOnly);
        stream.setByteOrder(QDataStream::LittleEndian);
        stream.writeRawData("RIFF", 4);
        stream << quint32(36 + samples);
        stream.writeRawData("WAVEfmt ", 8);
        stream << quint32(16) << quint16(1) << quint16(1) << quint32(8000) << quint32(8000) << quint16(1) << quint16(8);
        stream.writeRawData("data", 4);
        stream << samples;
        wav.append(QByteArray(samples, '\x80'));
        return file.write(wav) == wav.size();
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
        // Qt's mock speech engine, so nothing a test leaves to the engine is said aloud
        qputenv("MUDLET_TEST_MODE", "1");
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
    }

    void cleanupTestCase()
    {
        qunsetenv("MUDLET_TEST_MODE");
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void test_scriptsUseTheAppsClipboard()
    {
        const QString name = qsl("Headless Clipboard");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        const auto run = [&session](const QString& lua) {
            return session.runLua(lua) ? luaGlobalString(session.host(), "headlessClip") : qsl("<failed>");
        };

        QCOMPARE(run(qsl("headlessClip = tostring(setClipboardText('from a script'))")), qsl("true"));
        QCOMPARE(QGuiApplication::clipboard()->text(), qsl("from a script"));
        QCOMPARE(run(qsl("headlessClip = getClipboardText()")), qsl("from a script"));

        QString appClipboard = qsl("the app's");
        QStringList written;
        THeadlessSession::setClipboard(
                [&appClipboard]() {
                    return appClipboard;
                },
                [&written](const QString& text) {
                    written.append(text);
                });
        QCOMPARE(run(qsl("headlessClip = getClipboardText()")), qsl("the app's"));
        QCOMPARE(run(qsl("headlessClip = tostring(setClipboardText('to the app'))")), qsl("true"));
        QCOMPARE(written, QStringList{qsl("to the app")});
        QCOMPARE(QGuiApplication::clipboard()->text(), qsl("from a script"));
        appClipboard.clear();
        QCOMPARE(run(qsl("headlessClip = getClipboardText()")), QString());

        // Half a clipboard is none: the system's is used again
        THeadlessSession::setClipboard(
                []() {
                    return qsl("read only");
                },
                nullptr);
        QCOMPARE(run(qsl("headlessClip = getClipboardText()")), qsl("from a script"));
        QCOMPARE(run(qsl("setClipboardText('back home') headlessClip = getClipboardText()")), qsl("back home"));
        QCOMPARE(written, QStringList{qsl("to the app")});
        QVERIFY(session.shutdown(false));
    }

    void test_invokeFileDialogAsksTheAppsPicker()
    {
        const QString name = qsl("Headless File Picker");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        const QString folder = QDir::cleanPath(mConfigDir.path());
        const auto run = [&session](const QString& lua) {
            return session.runLua(qsl("headlessPicked = %1").arg(lua)) ? luaGlobalString(session.host(), "headlessPicked") : qsl("<failed>");
        };

        // With nobody to choose, as a cancel
        QCOMPARE(run(qsl("invokeFileDialog(true, 'A file')")), QString());

        QStringList asked;
        QString answer = qsl("/chosen/file.txt");
        std::optional<bool> shutdownWhilePicking;
        THeadlessSession::setFilePicker([&](const bool wantsFolder, const QString& title, const QString& location) {
            asked.append(qsl("%1|%2|%3").arg(wantsFolder ? qsl("folder") : qsl("file"), title, location));
            // The player choosing: the event loop runs meanwhile, as under the desktop's modal dialog, and the
            // profile cannot be closed under the script that waits
            QTimer::singleShot(0, &session, [&session, &shutdownWhilePicking]() {
                shutdownWhilePicking = session.shutdown(false);
            });
            QTest::qWait(20);
            return answer;
        });
        // true picks a file, false a folder, as the desktop's dialog does
        QCOMPARE(run(qsl("invokeFileDialog(true, 'A file', [[%1]])").arg(folder)), qsl("/chosen/file.txt"));
        QCOMPARE(shutdownWhilePicking, std::optional<bool>(false));
        answer = qsl("/chosen");
        QCOMPARE(run(qsl("invokeFileDialog(false, 'A folder', [[%1]])").arg(folder)), qsl("/chosen"));
        answer.clear();
        QCOMPARE(run(qsl("invokeFileDialog(true, 'Cancelled')")), QString());
        QCOMPARE(asked, (QStringList{qsl("file|A file|%1").arg(folder), qsl("folder|A folder|%1").arg(folder), qsl("file|Cancelled|%1").arg(MudletApp::getMudletPath(enums::profileHomePath, name))}));

        THeadlessSession::setFilePicker(nullptr);
        QCOMPARE(run(qsl("invokeFileDialog(true, 'A file')")), QString());
        QCOMPARE(asked.size(), 3);
        QVERIFY(session.shutdown(false));
    }

    void test_openUrlAsksTheApp()
    {
        const QString name = qsl("Headless Web Pages");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        const auto run = [&session](const QString& lua) {
            return session.runLua(qsl("headlessOpened = tostring(%1)").arg(lua)) ? luaGlobalString(session.host(), "headlessOpened") : qsl("<failed>");
        };

        QList<QUrl> asked;
        THeadlessSession::setWebPageOpener([&asked](const QUrl& url) {
            asked.append(url);
            return url.scheme() == qsl("https");
        });
        QCOMPARE(run(qsl("openUrl('https://www.mudlet.org/')")), qsl("true"));
        QCOMPARE(run(qsl("openWebPage('https://wiki.mudlet.org/')")), qsl("true"));
        // A page the app did not open is false, as on the desktop
        QCOMPARE(run(qsl("openUrl('gopher://example.com/')")), qsl("false"));
        QCOMPARE(asked, (QList<QUrl>{QUrl(qsl("https://www.mudlet.org/")), QUrl(qsl("https://wiki.mudlet.org/")), QUrl(qsl("gopher://example.com/"))}));
        // Not a URL at all is refused before the app is asked
        QCOMPARE(run(qsl("openUrl('http://exa mple.com:99999/')")), qsl("false"));
        QCOMPARE(asked.size(), 3);

        THeadlessSession::setWebPageOpener(nullptr);
        QVERIFY(session.shutdown(false));
    }

    void test_aSoundStartingIsToldToTheApp()
    {
        using SoundSource = THeadlessSession::SoundSource;
        const QString name = qsl("Headless Sound Started");
        QVERIFY(writeProfile(name));
        const QString mediaFolder = MudletApp::getMudletPath(enums::profileMediaPath, name);
        QVERIFY(QDir().mkpath(mediaFolder));
        QVERIFY(writeSilentWav(qsl("%1/silence.wav").arg(mediaFolder)));
        THeadlessSession session;
        QStringList heard;
        connect(&session, &THeadlessSession::soundStarted, this, [&heard](const SoundSource source) {
            heard.append(source == SoundSource::scripts ? qsl("scripts") : qsl("game"));
        });
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        QTest::qWait(50);
        QVERIFY(heard.isEmpty());

        // A preload plays nothing. A file's stops before play(); a stream's, as playVideoFile() can ask for, reaches it
        QVERIFY(session.runLua(qsl("assert(playSoundFile({name = 'silence.wav', volume = 0}))")));
        TMediaData streamPreload{};
        streamPreload.setMediaProtocol(TMediaData::MediaProtocolAPI);
        streamPreload.setMediaType(TMediaData::MediaTypeSound);
        streamPreload.setMediaInput(TMediaData::MediaInputStream);
        streamPreload.setMediaFileName(qsl("silence.wav"));
        streamPreload.setMediaUrl(qsl("http://127.0.0.1:9/"));
        streamPreload.setMediaVolume(TMediaData::MediaVolumePreload);
        session.host()->mpMedia->playMedia(streamPreload);
        QTest::qWait(50);
        QVERIFY(heard.isEmpty());

        QVERIFY(session.runLua(qsl("assert(playSoundFile({name = 'silence.wav', key = 'headlessSound'}))")));
        // From the event loop, not inside the script's call
        QVERIFY(heard.isEmpty());
        QTRY_COMPARE(heard, QStringList{qsl("scripts")});

        session.host()->mAcceptServerMedia = true;
        TMediaData fromTheGame{};
        fromTheGame.setMediaProtocol(TMediaData::MediaProtocolGMCP);
        fromTheGame.setMediaType(TMediaData::MediaTypeSound);
        fromTheGame.setMediaFileName(qsl("silence.wav"));
        session.host()->mpMedia->playMedia(fromTheGame);
        QTRY_COMPARE(heard, (QStringList{qsl("scripts"), qsl("game")}));
        QVERIFY(session.shutdown(false));
    }

#if !defined(QT_NO_SSL)
    void test_theCertificateASecureConnectionWasRefusedForIsGiven()
    {
        if (QSslSocket::activeBackend() != QLatin1String("openssl")) {
            QSKIP("Serving a certificate from an in-memory PEM key is only relied on with the OpenSSL backend.");
        }
        const QString name = qsl("Headless Refused Certificate");
        QVERIFY(writeProfile(name));
        const QSslCertificate certificate{QByteArray(csmLoopbackCertificatePem)};
        QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
        configuration.setLocalCertificate(certificate);
        configuration.setPrivateKey(QSslKey(QByteArray(csmLoopbackPrivateKeyPem), QSsl::Rsa));
        QSslServer server;
        server.setSslConfiguration(configuration);
        QVERIFY(server.listen(QHostAddress::LocalHost));

        THeadlessSession session;
        QVERIFY(!session.refusedCertificate());
        QSignalSpy disconnected(&session, &THeadlessSession::disconnected);
        std::optional<THeadlessSession::RefusedCertificate> atDisconnect;
        connect(&session, &THeadlessSession::disconnected, this, [&session, &atDisconnect]() {
            atDisconnect = session.refusedCertificate();
        });
        // Not 127.0.0.1: a secure connect dials the name the lookup returns, and Windows
        // reverse-resolves 127.0.0.1 to the machine's own name, whose addresses this server is not on
        QCOMPARE(session.start({.profile = name, .connect = true, .host = qsl("localhost"), .port = server.serverPort(), .tls = true}), THeadlessSession::StartResult::started);
        QTRY_COMPARE_WITH_TIMEOUT(disconnected.size(), 1, 10000);
        QVERIFY(atDisconnect);
        QCOMPARE(atDisconnect->issuedTo, qsl("localhost"));
        QCOMPARE(atDisconnect->issuer, qsl("localhost"));
        QCOMPARE(atDisconnect->expires, certificate.expiryDate());
        QCOMPARE(atDisconnect->serial, QString::fromLatin1(certificate.serialNumber()));
        QVERIFY(atDisconnect->selfSigned);
        QVERIFY(!atDisconnect->expired);
        QVERIFY(!atDisconnect->others);
        QCOMPARE(atDisconnect->errors, QStringList{QSslError(QSslError::SelfSignedCertificate).errorString()});
        // Kept until the next connection is dialled
        QVERIFY(session.refusedCertificate());

        // Accepted, as "Accept self-signed certificates" does, nothing is refused
        session.host()->mSslIgnoreSelfSigned = true;
        QSignalSpy connected(&session, &THeadlessSession::connected);
        QVERIFY(session.runLua(qsl("reconnect()")));
        QTRY_COMPARE_WITH_TIMEOUT(connected.size(), 1, 10000);
        QVERIFY(!session.refusedCertificate());
        QVERIFY(session.runLua(qsl("disconnect()")));
        QTRY_COMPARE_WITH_TIMEOUT(disconnected.size(), 2, 10000);
        QVERIFY(!atDisconnect);
        QVERIFY(session.shutdown(false));
    }
#endif

    void test_scriptsSpeechCanGoToTheApp()
    {
        const QString name = qsl("Headless Script Speech");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        if (!session.runLua(qsl("assert(ttsSpeak)"))) {
            QSKIP("Mudlet was built without text to speech.");
        }
        if (!session.runLua(qsl("assert(#ttsGetVoices() > 0)"))) {
            QSKIP("Qt's mock speech engine is unavailable here, so nothing can be made to speak");
        }
        QVERIFY(session.runLua(qsl(R"lua(
headlessSpeech = ""
for _, name in ipairs({"ttsSpeechQueued", "ttsSpeechStarted", "ttsSpeechReady"}) do
  registerAnonymousEventHandler(name, function(event, text)
    headlessSpeech = headlessSpeech .. event:gsub("ttsSpeech", "") .. (text and ("(" .. text .. ")") or "") .. " "
  end)
end
)lua")));
        const auto heard = [&session]() {
            return luaGlobalString(session.host(), "headlessSpeech").trimmed();
        };
        const auto events = [&session, &heard]() {
            const QString events = heard();
            session.runLua(qsl("headlessSpeech = ''"));
            return events;
        };
        const auto state = [&session]() {
            return session.runLua(qsl("headlessState = ttsGetState()")) ? luaGlobalString(session.host(), "headlessState") : QString();
        };

        QStringList said;
        bool taking = true;
        THeadlessSession::setScriptSpeech([&said, &taking](const QString& text) {
            if (taking) {
                said.append(text);
            }
            return taking;
        });
        QVERIFY(session.runLua(qsl("ttsSpeak('hello there')")));
        QCOMPARE(said, QStringList{qsl("hello there")});
        QCOMPARE(state(), qsl("ttsSpeechReady"));
        // From the event loop, not inside the script's call
        QCOMPARE(heard(), QString());
        QTRY_COMPARE(heard(), qsl("Started(hello there) Ready"));
        events();

        QVERIFY(session.runLua(qsl("ttsQueue('one') ttsQueue('two')")));
        QCOMPARE(said, (QStringList{qsl("hello there"), qsl("one"), qsl("two")}));
        QVERIFY(session.runLua(qsl("assert(#ttsGetQueue() == 0)")));
        QTRY_COMPARE(heard(), qsl("Queued(one) Queued(two) Started(one) Ready Started(two) Ready"));
        events();

        // A reader that queues the next line as the last one ends
        QVERIFY(session.runLua(qsl(R"lua(
headlessLines = {"b", "c"}
headlessReader = registerAnonymousEventHandler("ttsSpeechReady", function()
  local line = table.remove(headlessLines, 1)
  if line then
    ttsQueue(line)
  end
end)
ttsQueue("a")
)lua")));
        QTRY_COMPARE(said.mid(3), (QStringList{qsl("a"), qsl("b"), qsl("c")}));
        QTest::qWait(50);
        QCOMPARE(said.size(), 6);
        QVERIFY(session.runLua(qsl("assert(#ttsGetQueue() == 0) killAnonymousEventHandler(headlessReader)")));
        // And one that speaks each line as the last one ends, for more lines than Lua's C stack is deep
        QVERIFY(session.runLua(qsl(R"lua(
headlessLeft = 300
headlessReader = registerAnonymousEventHandler("ttsSpeechReady", function()
  if headlessLeft > 0 then
    headlessLeft = headlessLeft - 1
    ttsSpeak("line " .. headlessLeft)
  end
end)
ttsSpeak("line 300")
)lua")));
        QTRY_COMPARE(said.last(), qsl("line 0"));
        QCOMPARE(said.size(), 6 + 301);
        QVERIFY(session.runLua(qsl("killAnonymousEventHandler(headlessReader)")));
        QTest::qWait(50);
        events();

        // Refused, the engine says it, and the app taking the next one stops it mid-utterance
        taking = false;
        QVERIFY(session.runLua(qsl("ttsSpeak('a long line for the engine to say')")));
        QTRY_COMPARE(state(), qsl("ttsSpeechStarted"));
        QCOMPARE(events(), qsl("Started(a long line for the engine to say)"));
        taking = true;
        QVERIFY(session.runLua(qsl("ttsSpeak('over it')")));
        QCOMPARE(state(), qsl("ttsSpeechReady"));
        QTest::qWait(100);
        QCOMPARE(events(), qsl("Started(over it) Ready"));
        QCOMPARE(said.last(), qsl("over it"));

        // A line queued behind one the engine says goes to the app once the engine is done
        taking = false;
        QVERIFY(session.runLua(qsl("ttsSpeak('the engine says this one')")));
        QTRY_COMPARE(state(), qsl("ttsSpeechStarted"));
        QVERIFY(session.runLua(qsl("ttsQueue('and the app this one')")));
        QCOMPARE(said.last(), qsl("over it"));
        taking = true;
        QVERIFY(session.runLua(qsl("ttsSkip()")));
        QTRY_COMPARE(said.last(), qsl("and the app this one"));
        QVERIFY(session.runLua(qsl("assert(#ttsGetQueue() == 0)")));

        // A queued line the app refuses goes to the idle engine
        taking = false;
        QVERIFY(session.runLua(qsl("ttsQueue('the engine says a queued one')")));
        QTRY_COMPARE(state(), qsl("ttsSpeechStarted"));
        QCOMPARE(said.last(), qsl("and the app this one"));
        QVERIFY(session.runLua(qsl("ttsSkip()")));
        QTRY_COMPARE(state(), qsl("ttsSpeechReady"));
        taking = true;

        THeadlessSession::setScriptSpeech(nullptr);
        QVERIFY(session.runLua(qsl("ttsSpeak('engine again')")));
        QTRY_COMPARE(state(), qsl("ttsSpeechStarted"));
        QCOMPARE(said.last(), qsl("and the app this one"));
        QVERIFY(session.runLua(qsl("ttsSkip()")));
        // Its last line's events, which a later session's profiles would otherwise hear
        QTest::qWait(50);
        QVERIFY(session.shutdown(false));
    }

#ifdef QT_TEXTTOSPEECH_LIB
    void test_speechEventsKeepTheOrderTheLinesWereAskedFor()
    {
        const QString name = qsl("Headless Speech Order");
        QVERIFY(writeProfile(name));
        THeadlessSession session;
        QCOMPARE(session.start({.profile = name, .connect = false}), THeadlessSession::StartResult::started);
        if (!session.runLua(qsl("assert(#ttsGetVoices() > 0)"))) {
            QSKIP("Qt's mock speech engine is unavailable here, so nothing can be made to speak");
        }
        QVERIFY(session.runLua(qsl(R"lua(
headlessSpeech = ""
for _, name in ipairs({"ttsSpeechQueued", "ttsSpeechStarted", "ttsSpeechReady", "ttsSpeechError"}) do
  registerAnonymousEventHandler(name, function(event, text)
    headlessSpeech = headlessSpeech .. event:gsub("ttsSpeech", "") .. (text and ("(" .. text .. ")") or "") .. " "
  end)
end
)lua")));
        const auto heard = [&session]() {
            return luaGlobalString(session.host(), "headlessSpeech").trimmed();
        };
        const auto currentLine = [&session]() {
            return session.runLua(qsl("headlessLine = ttsGetCurrentLine()")) ? luaGlobalString(session.host(), "headlessLine") : QString();
        };
        const auto stopTheEngine = [&session]() {
            if (!session.runLua(qsl("ttsSkip()"))) {
                return false;
            }
            const bool ready = QTest::qWaitFor([&session]() {
                return session.runLua(qsl("assert(ttsGetState() == 'ttsSpeechReady')"));
            });
            QTest::qWait(50);
            return ready && session.runLua(qsl("headlessSpeech = ''"));
        };
        QVERIFY(stopTheEngine());

        // A line asked for while Android's engine starts is said as it comes up, not over what a Ready handler says
        TLuaInterpreter::speechEngineStartingForTesting() = true;
        TLuaInterpreter::ttsStateChanged(QTextToSpeech::State::Error);
        QVERIFY(session.runLua(qsl("ttsSpeak('asked for early')")));
        TLuaInterpreter::speechEngineStartingForTesting() = std::nullopt;
        QVERIFY(session.runLua(qsl(R"lua(
headlessNextLine = "the next line is a long line for the engine to say"
headlessReader = registerAnonymousEventHandler("ttsSpeechReady", function()
  if headlessNextLine then
    ttsSpeak(headlessNextLine)
    headlessNextLine = nil
  end
end)
)lua")));
        QCOMPARE(heard(), qsl("Error"));
        QVERIFY(session.runLua(qsl("headlessSpeech = ''")));
        TLuaInterpreter::ttsStateChanged(QTextToSpeech::State::Ready);
        QTRY_COMPARE(heard(), qsl("Started(asked for early) Ready Started(the next line is a long line for the engine to say)"));
        QCOMPARE(currentLine(), qsl("the next line is a long line for the engine to say"));
        QVERIFY(session.runLua(qsl("killAnonymousEventHandler(headlessReader)")));
        QVERIFY(stopTheEngine());

        THeadlessSession::setScriptSpeech([](const QString& text) {
            return text.startsWith(qsl("app"));
        });
        // The app takes the first and the engine the second, before the first's events are raised
        QVERIFY(session.runLua(qsl("ttsSpeak('app one') ttsSpeak('engine two is a long line for the engine to say')")));
        QTRY_COMPARE(heard(), qsl("Started(app one) Ready Started(engine two is a long line for the engine to say)"));
        QCOMPARE(currentLine(), qsl("engine two is a long line for the engine to say"));
        QVERIFY(stopTheEngine());
        QVERIFY(session.runLua(qsl("ttsQueue('app three') ttsQueue('engine four is a long line for the engine to say')")));
        QTRY_COMPARE(heard(),
                     qsl("Queued(app three) Queued(engine four is a long line for the engine to say) Started(app three) Ready Started(engine four is a long line "
                         "for the engine to say)"));
        QVERIFY(stopTheEngine());
        THeadlessSession::setScriptSpeech(nullptr);
        QVERIFY(session.shutdown(false));
    }
#endif
};

#include "HeadlessSessionPlatformTest.moc"
MUDLET_GROUPED_TEST_MAIN(HeadlessSessionPlatformTest)

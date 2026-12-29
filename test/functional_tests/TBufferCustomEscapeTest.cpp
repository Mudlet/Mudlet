/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 ***************************************************************************/

#include <QDir>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "GroupedTest.h"
#include "Host.h"
#include "HostManager.h"
#include "MudletInstanceCoordinator.h"
#include "TBuffer.h"
#include "TEvent.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "mudlet.h"

class TBufferCustomEscapeTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    const QString mProfileName = QStringLiteral("test_custom_escape");
    QPointer<Host> mpHost;
    TBuffer* mpBuffer = nullptr;

    static TBuffer::CustomVisualCodes batVisualCodes() { return TBuffer::CustomVisualCodes{"00", "20", "21", "22", "23", "24", "25", "29", {"30", "31"}}; }

    QString feedServerStream(const QString& rawChunk)
    {
        std::string utf8 = rawChunk.toUtf8().toStdString();
        mpBuffer->translateToPlainText(utf8, true);
        return QString::fromStdString(utf8);
    }

    void installEventRecorder()
    {
        mpHost->getLuaInterpreter()->compileAndExecuteScript(QStringLiteral("_testCustomEvents = {}; if _testCustomHandler then killAnonymousEventHandler(_testCustomHandler) end; "
                                                                            "_testCustomHandler = registerAnonymousEventHandler('sysCustomEscapeReceived', function(ev, code, arg, body) "
                                                                            "table.insert(_testCustomEvents, {ev = ev, code = code, arg = arg, body = body}) end)"));
    }

    QString lastLuaExpr(const QString& expr)
    {
        mpHost->getLuaInterpreter()->compileAndExecuteScript(QStringLiteral("_testOut = tostring(") + expr + QStringLiteral(")"));
        lua_State* L = mpHost->getLuaInterpreter()->getLuaGlobalState();
        lua_getglobal(L, "_testOut");
        const QString val = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
        return val;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(QStringLiteral("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        auto* hostManager = HostManager::self();
        QVERIFY2(hostManager->addHost(mProfileName, QStringLiteral("23"), QString(), QString()), "failed to create Host");
        mpHost = hostManager->getHost(mProfileName);
        QVERIFY(mpHost);

        mpHost->getLuaInterpreter()->loadGlobal();
        mpBuffer = new TBuffer(mpHost.data());
    }

    void init()
    {
        mpHost->clearCustomEscapeDelimiters();
        mpBuffer->clear();
        mpBuffer->mEncoding = QByteArrayLiteral("UTF-8");
        installEventRecorder();
    }

    void testDisabledByDefault()
    {
        const QString input = QStringLiteral("\x1b<50100 200 200 250 300 350\x1b>50Hello World");
        const QString output = feedServerStream(input);

        QVERIFY(output.contains(QStringLiteral("50100 200")));
        QVERIFY(output.contains(QStringLiteral("Hello World")));
    }

    void testInlineColorsAndNestedStyleStack()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        auto* model = mpHost->mainConsoleModelOrNull();
        QVERIFY(model);
        model->buffer.clear();
        std::string ansiOuter = "\x1b[1m\x1b[38;2;255;255;0m\x1b[44mYellow \x1b<20FF0000\x1b|Red\x1b>20 StillYellow\x1b[0m\n";
        model->buffer.translateToPlainText(ansiOuter, true);

        const auto& line = model->buffer.buffer.at(0);
        const QColor yellowFg = line.at(0).foreground();
        const QColor blueBg = line.at(0).background();
        QVERIFY(line.at(0).isBold());
        QCOMPARE(line.at(7).foreground(), QColor(0xFF, 0x00, 0x00));
        QCOMPARE(line.at(7).background(), blueBg);
        QCOMPARE(line.at(12).foreground(), yellowFg);
        QCOMPARE(line.at(12).background(), blueBg);
        QVERIFY(line.at(12).isBold());
    }

    void testGenericModeAndConfigurableInlineCodes()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"));
        QCOMPARE(feedServerStream(QStringLiteral("Click \x1b<30cmd\x1b|Here\x1b>30 now\n")), QStringLiteral("Click  now\n"));

        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());
        QCOMPARE(feedServerStream(QStringLiteral("Click \x1b<30cmd\x1b|Here\x1b>30 now\n")), QStringLiteral("Click Here now\n"));
    }

    void testClearAndSetResetsStaleFrame()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        auto* model = mpHost->mainConsoleModelOrNull();
        QVERIFY(model);
        model->buffer.clear();

        std::string stale = "\x1b<10chan_chat\x1b|Unfinished frame";
        model->buffer.translateToPlainText(stale, true);
        QCOMPARE(stale, std::string());

        mpHost->clearCustomEscapeDelimiters();
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        std::string nextLine = "Fresh line after reset\n";
        model->buffer.translateToPlainText(nextLine, true);
        QCOMPARE(nextLine, std::string("Fresh line after reset\n"));
    }

    void testSplitCsiAcrossGaAndStrayDelimiters()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        std::string p1 = "\x1b<10chan_sales\x1b|Hello \x1b[3\xff";
        std::string p2 = "6mSplitGA\x1b>99StillOpen\x1b>10\x1b>xyAfter\n";
        mpBuffer->setNextChunkEndsWithPromptMarker(true);
        mpBuffer->translateToPlainText(p1, true);
        mpBuffer->translateToPlainText(p2, true);

        QCOMPARE(p1 + p2, std::string("\xff\x1b>xyAfter\n"));
        QCOMPARE(lastLuaExpr(QStringLiteral("#_testCustomEvents")), QStringLiteral("1"));
        QCOMPARE(lastLuaExpr(QStringLiteral("_testCustomEvents[1].code")), QStringLiteral("10"));
        QCOMPARE(lastLuaExpr(QStringLiteral("_testCustomEvents[1].arg")), QStringLiteral("chan_sales"));
        QCOMPARE(lastLuaExpr(QStringLiteral("_testCustomEvents[1].body")), QStringLiteral("Hello SplitGA\x1b>99StillOpen"));
    }

    void testNonAsciiSplitUtf8AndLatin1Encoding()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        std::string u1 = "\x1b<10chan_chat\x1b|Hyv\xc3";
        std::string u2 = "\xa4!\x1b>10\n";
        mpBuffer->translateToPlainText(u1, true);
        mpBuffer->translateToPlainText(u2, true);
        QCOMPARE(lastLuaExpr(QStringLiteral("_testCustomEvents[#_testCustomEvents].body")), QStringLiteral("Hyvä!"));

        mpBuffer->mEncoding = QByteArrayLiteral("ISO 8859-1");
        std::string latin1 = "\x1b<10chan_chat\x1b|Hyv\xe4!\x1b>10\n";
        mpBuffer->translateToPlainText(latin1, true);
        QCOMPARE(lastLuaExpr(QStringLiteral("_testCustomEvents[#_testCustomEvents].body")), QStringLiteral("Hyvä!"));

        mpBuffer->mEncoding = QByteArrayLiteral("ISO 8859-1");
        std::string latin1Ff = "\x1b<10arg_\xff"
                               "\x1b|Hyv\xff!\x1b>10\n";
        mpBuffer->translateToPlainText(latin1Ff, true);
        QCOMPARE(lastLuaExpr(QStringLiteral("_testCustomEvents[#_testCustomEvents].arg")), QString::fromUtf8("arg_\xc3\xbf"));
        QCOMPARE(lastLuaExpr(QStringLiteral("_testCustomEvents[#_testCustomEvents].body")), QString::fromUtf8("Hyv\xc3\xbf!"));
        mpBuffer->mEncoding = QByteArrayLiteral("UTF-8");

        std::string sgrOrder = "plain\x1b[31mred\x1b[0m\n";
        mpBuffer->translateToPlainText(sgrOrder, true);
        QCOMPARE(mpBuffer->mForeGroundColor, mpHost->mFgColor);

        std::string pal256 = "\x1b[38;5;200mpalette\x1b[0m\n";
        mpBuffer->translateToPlainText(pal256, true);
        QVERIFY(!mpBuffer->mBlink);
    }

    void testHeaderAndBodyBoundsEnforced()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        const std::string longVisualHeader = "\x1b<20" + std::string(300, 'A') + "Tail\n";
        std::string stream = longVisualHeader;
        mpBuffer->translateToPlainText(stream, true);
        QVERIFY(stream.find("Tail\n") != std::string::npos);

        std::string hugeFrame = "\x1b<50" + std::string(66000, 'X') + "Recovered\n";
        mpBuffer->translateToPlainText(hugeFrame, true);
        QVERIFY(hugeFrame.find("Recovered\n") != std::string::npos);
    }

    void testPromptMarkerPreservedAfterCustomScanning()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        // Plain GA/EOR prompt ending with '\xff' when setNextChunkEndsWithPromptMarker(true) was called
        std::string prompt = "HP: 100/100 > \xff";
        mpBuffer->setNextChunkEndsWithPromptMarker(true);
        mpBuffer->translateToPlainText(prompt, true);
        QCOMPARE(prompt, std::string("HP: 100/100 > \xff"));

        // Prompt containing an inline visual tag must also retain its trailing '\xff'
        std::string coloredPrompt = "\x1b<20FF0000\x1b|HP\x1b>20: 100 > \xff";
        mpBuffer->setNextChunkEndsWithPromptMarker(true);
        mpBuffer->translateToPlainText(coloredPrompt, true);
        QVERIFY(!coloredPrompt.empty());
        QCOMPARE(coloredPrompt.back(), '\xff');
    }

    void testSplitAnsiSgrPreservedAcrossCustomVisualSpan()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        // Outer red ANSI SGR split across two chunks ("\x1b[3" + "1m") before a custom visual span
        std::string chunk1 = "\x1b[3";
        std::string chunk2 = "1m\x1b<2000FF00\x1b|green\x1b>20tail\x1b[0m\n";
        mpBuffer->translateToPlainText(chunk1, true);
        mpBuffer->translateToPlainText(chunk2, true);

        const QColor expectedRed = mpHost->mRed;
        const std::string expectedRedSgr = "\x1b[38;2;" + std::to_string(expectedRed.red()) + ";" + std::to_string(expectedRed.green()) + ";" + std::to_string(expectedRed.blue()) + "m";
        QVERIFY2(chunk2.find(expectedRedSgr + "tail") != std::string::npos, chunk2.c_str());

        // Long (>64-byte) SGR sequence with leading zero parameters still preserves outer red
        const std::string longRedSgr = "\x1b[" + std::string(40, '0') + ";0;0;0;0;0;0;0;0;0;0;0;0;0;0;31m";
        std::string longStream = longRedSgr + "\x1b<2000FF00\x1b|green\x1b>20longtail\x1b[0m\n";
        mpBuffer->translateToPlainText(longStream, true);
        QVERIFY2(longStream.find(expectedRedSgr + "longtail") != std::string::npos, longStream.c_str());
    }

    void cleanupTestCase()
    {
        delete mpBuffer;
        mpBuffer = nullptr;
        if (HostManager::self()) {
            HostManager::self()->deleteHost(mProfileName);
        }
        if (mSavedXdg.isEmpty()) {
            qunsetenv("XDG_CONFIG_HOME");
        } else {
            qputenv("XDG_CONFIG_HOME", mSavedXdg);
        }
    }
};

MUDLET_GROUPED_TEST_MAIN(TBufferCustomEscapeTest)
#include "TBufferCustomEscapeTest.moc"

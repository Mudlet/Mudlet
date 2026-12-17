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

    static TBuffer::CustomVisualCodes batVisualCodes() { return TBuffer::CustomVisualCodes{"00", "20", "21", "22", "23", "24", "25", "29"}; }

    QString feedServerStream(const QString& rawChunk)
    {
        std::string utf8 = rawChunk.toUtf8().toStdString();
        mpBuffer->translateToPlainText(utf8, true);
        return QString::fromStdString(utf8);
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

        mpBuffer = new TBuffer(mpHost.data());
    }

    void init()
    {
        mpHost->clearCustomEscapeDelimiters();
        mpBuffer->clear();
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

        // Split across TCP chunks to verify ANSI SGR preservation across chunk boundaries
        std::string chunk1 = "\x1b<20FFFFFF\x1b|Outer \x1b<20FF0000\x1b|In";
        std::string chunk2 = "ner\x1b>20 Back\x1b>20\n";
        mpBuffer->translateToPlainText(chunk1, true);
        mpBuffer->translateToPlainText(chunk2, true);

        const std::string combined = chunk1 + chunk2;
        QCOMPARE(combined, std::string("\x1b[38;2;255;255;255mOuter \x1b[38;2;255;0;0mInner\x1b[22m\x1b[23m\x1b[24m\x1b[25m\x1b[38;2;255;255;255m\x1b[49m Back\x1b[39m\n"));

        auto* model = mpHost->mainConsoleModelOrNull();
        QVERIFY(model);
        model->buffer.clear();
        std::string p1 = "\x1b<20FFFFFF\x1b|Outer \x1b<20FF0000\x1b|In";
        std::string p2 = "ner\x1b>20 Back\x1b>20\n";
        model->buffer.translateToPlainText(p1, true);
        model->buffer.translateToPlainText(p2, true);

        const auto& line = model->buffer.buffer.at(0);
        QCOMPARE(line.at(0).foreground(), QColor(0xFF, 0xFF, 0xFF));
        QCOMPARE(line.at(6).foreground(), QColor(0xFF, 0x00, 0x00));
        QCOMPARE(line.at(12).foreground(), QColor(0xFF, 0xFF, 0xFF));
    }

    void testGenericModeWithoutVisualCodes()
    {
        // When visualCodes is omitted, tag "20" is NOT intercepted as an ANSI color
        // and instead strips cleanly from the console for Lua sysCustomEscapeEvent handling.
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"));

        const QString input = QStringLiteral("Before \x1b<20FF0000\x1b|CustomPayload\x1b>20 After\n");
        const QString visible = feedServerStream(input);

        QCOMPARE(visible, QStringLiteral("Before  After\n"));
    }

    void testSilentMetadataTagStripping()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        const QString input = QStringLiteral("You hit the orc.\x1b<50100 200 150 250 300 350\x1b>50\n");
        const QString visible = feedServerStream(input);

        QCOMPARE(visible, QStringLiteral("You hit the orc.\n"));
    }

    void testFragmentedTcpPackets()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        const QString part1 = feedServerStream(QStringLiteral("Room desc\x1b"));
        const QString part2 = feedServerStream(QStringLiteral("<50102 1001 500 "));
        const QString part3 = feedServerStream(QStringLiteral("600 300 400\x1b>"));
        const QString part4 = feedServerStream(QStringLiteral("50 continues.\n"));

        QCOMPARE(part1 + part2 + part3 + part4, QStringLiteral("Room desc continues.\n"));
    }

    void testUnfinishedFrameClearedOnReset()
    {
        mpHost->setCustomEscapeDelimiters(QStringLiteral("\x1b<"), QStringLiteral("\x1b>"), QStringLiteral("\x1b|"), batVisualCodes());

        // Feed an incomplete opening frame (simulating disconnect mid-frame after ESC<10channelESC|)
        const QString partial = feedServerStream(QStringLiteral("\x1b<10chan_chat\x1b|Incomplete message without closing tag"));
        QCOMPARE(partial, QString());

        // Simulate disconnect/reconnect or delimiter reset
        mpBuffer->resetCustomEscapeState();

        // Subsequent text after reconnect must appear normally in the console
        const QString afterReconnect = feedServerStream(QStringLiteral("Welcome back!\n"));
        QCOMPARE(afterReconnect, QStringLiteral("Welcome back!\n"));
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

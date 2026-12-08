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

// The "Silence speech" shortcut and menu entry. A spec cannot press either, and
// the reading of incoming text happens in TTextEdit with no Lua entry point.
//
// Run with: ctest -R SpeechSilenceTest -V

#include <QAccessible>
#include <QMenuBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ShortcutsManager.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "mudlet.h"

#include "GroupedTest.h"

class SpeechSilenceTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("SpeechSilence-Test");

    inline static QStringList smAnnouncements;

    static void recordAnnouncement(QAccessibleEvent* event)
    {
        if (event->type() == QAccessible::Announcement) {
            smAnnouncements.append(static_cast<QAccessibleAnnouncementEvent*>(event)->message());
        }
    }

    // Qt only hands events to the handler while accessibility is active, which no screen reader makes it here
    static bool startRecordingAnnouncements()
    {
        smAnnouncements.clear();
        QAccessible::installUpdateHandler(recordAnnouncement);
        QAccessible::setActive(true);
        return QAccessible::isActive();
    }

    static void stopRecordingAnnouncements()
    {
        QAccessible::setActive(false);
        QAccessible::installUpdateHandler(nullptr);
    }

    bool runLua(const QString& script) { return mpHost->getLuaInterpreter()->compileAndExecuteScript(script); }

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
        // Qt's mock speech engine, so nothing is said out loud
        qputenv("MUDLET_TEST_MODE", "1");

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        // A save of its own, or loading the profile goes off to install the default packages
        const QString saveFolder = MudletApp::getMudletPath(enums::profileXmlFilesPath, mProfileName);
        QVERIFY(QDir().mkpath(saveFolder));
        QFile save(qsl("%1profile.xml").arg(saveFolder));
        QVERIFY(save.open(QFile::WriteOnly | QFile::Text));
        save.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<MudletPackage version=\"1.001\">\n  <HostPackage>\n    <Host>\n    </Host>\n  </HostPackage>\n</MudletPackage>\n");
        save.close();

        mudlet::self()->doAutoLogin(mProfileName, true);
        mpHost = HostManager::self()->getHost(mProfileName);
        QVERIFY2(mpHost, "the seeded profile was not loaded");
        QVERIFY2(mpHost->mainConsoleView(), "the profile was loaded with no view");
        QCOMPARE(mudlet::self()->getActiveHost(), mpHost);
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        delete mudlet::self();
        qunsetenv("MUDLET_TEST_MODE");
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // After every case, as an assertion that fails would jump over a reset at its end
    void cleanup()
    {
        stopRecordingAnnouncements();
        if (TLuaInterpreter::speechSilenced()) {
            mudlet::self()->slot_toggleSpeechSilenced();
        }
    }

    void test_theShortcutCanBeBoundButHasNoDefault()
    {
        ShortcutsManager* pShortcuts = ShortcutsManager::self();
        QVERIFY(pShortcuts);
        const QKeySequence* pDefault = pShortcuts->getDefault(qsl("Silence speech"));
        QVERIFY2(pDefault, "Silence speech is not among the shortcuts Preferences lists");
        QVERIFY(pDefault->isEmpty());
        QCOMPARE(pShortcuts->getLabel(qsl("Silence speech")), mudlet::tr("Silence speech"));
    }

    // Through the window, as a keyboard does, and with the menu bar both shown and hidden, since hiding it moves
    // Mudlet's keys off the menu actions and onto QShortcuts of their own
    void test_aBoundKeyTurnsSilenceOnAndOff()
    {
        auto it = mpHost->profileShortcuts.find(qsl("Silence speech"));
        QVERIFY2(it != mpHost->profileShortcuts.end(), "the profile holds no Silence speech shortcut to bind");
        *it->second = QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F12);
        QVERIFY(QMetaObject::invokeMethod(mudlet::self(), "slot_assignShortcutsFromProfile", Q_ARG(Host*, mpHost)));
        const enums::controlsVisibility savedMenuBarVisibility = mudlet::self()->menuBarVisibility();
        auto unbind = qScopeGuard([this, savedMenuBarVisibility]() {
            if (auto it = mpHost->profileShortcuts.find(qsl("Silence speech")); it != mpHost->profileShortcuts.end()) {
                *it->second = QKeySequence();
            }
            mudlet::self()->setMenuBarVisibility(savedMenuBarVisibility);
            QMetaObject::invokeMethod(mudlet::self(), "slot_assignShortcutsFromProfile", Q_ARG(Host*, mpHost));
        });
        mudlet::self()->show();
        mudlet::self()->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(mudlet::self()), "the main window never became active, so no shortcut can fire");

        for (const bool menuBarShown : {true, false}) {
            mudlet::self()->setMenuBarVisibility(menuBarShown ? enums::visibleAlways : enums::visibleNever);
            QVERIFY(QMetaObject::invokeMethod(mudlet::self(), "slot_updateShortcuts"));
            QCOMPARE(mudlet::self()->dactionSilenceSpeech->shortcut().isEmpty(), !menuBarShown);
            const QString where = menuBarShown ? qsl("with the menu bar shown") : qsl("with the menu bar hidden");

            QTest::keyClick(mudlet::self()->windowHandle(), Qt::Key_F12, Qt::ControlModifier | Qt::ShiftModifier);
            QVERIFY2(TLuaInterpreter::speechSilenced(), qPrintable(qsl("the bound key did not silence speech %1").arg(where)));
            QVERIFY(mudlet::self()->dactionSilenceSpeech->isChecked());
            QTest::keyClick(mudlet::self()->windowHandle(), Qt::Key_F12, Qt::ControlModifier | Qt::ShiftModifier);
            QVERIFY2(!TLuaInterpreter::speechSilenced(), qPrintable(qsl("the bound key did not bring speech back %1").arg(where)));
            QVERIFY(!mudlet::self()->dactionSilenceSpeech->isChecked());
        }
    }

    void test_theMenuEntryTurnsSilenceOnAndOffAndSaysSo()
    {
        QAction* pEntry = mudlet::self()->dactionSilenceSpeech;
        QVERIFY(pEntry->isCheckable());
        QVERIFY(!pEntry->isChecked());
        QSignalSpy changed(mudlet::self(), &mudlet::signal_speechSilencedChanged);
        const bool active = startRecordingAnnouncements();

        pEntry->trigger();
        const bool silencedAfterFirst = TLuaInterpreter::speechSilenced();
        const bool checkedAfterFirst = pEntry->isChecked();
        pEntry->trigger();
        const QStringList said = smAnnouncements;
        stopRecordingAnnouncements();

        QVERIFY(silencedAfterFirst);
        QVERIFY(checkedAfterFirst);
        QVERIFY(!TLuaInterpreter::speechSilenced());
        QVERIFY(!pEntry->isChecked());
        QCOMPARE(changed.count(), 2);
        QCOMPARE(changed.at(0).at(0).toBool(), true);
        QCOMPARE(changed.at(1).at(0).toBool(), false);
        if (!active) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        QCOMPARE(said, (QStringList{mudlet::tr("Speech silenced"), mudlet::tr("Speech resumed")}));
    }

    void test_aScriptsAnnouncementIsDroppedWhileSilenced()
    {
        QSignalSpy requested(mpHost, &Host::signal_announcementRequested);

        mudlet::self()->slot_toggleSpeechSilenced();
        QVERIFY(runLua(qsl("announce('while silenced')")));
        mudlet::self()->slot_toggleSpeechSilenced();
        QVERIFY(runLua(qsl("announce('after silence')")));

        QCOMPARE(requested.count(), 1);
        QCOMPARE(requested.at(0).at(0).toString(), qsl("after silence"));
    }

    void test_incomingTextIsNotReadOutWhileSilenced()
    {
        TMainConsole* pConsole = mpHost->mainConsoleView();
        const bool active = startRecordingAnnouncements();

        mudlet::self()->slot_toggleSpeechSilenced();
        smAnnouncements.clear();
        pConsole->print(qsl("printed while silenced\n"));
        const QStringList saidWhileSilenced = smAnnouncements;
        mudlet::self()->slot_toggleSpeechSilenced();
        smAnnouncements.clear();
        pConsole->print(qsl("printed after silence\n"));
        const QStringList saidAfter = smAnnouncements;
        stopRecordingAnnouncements();

        if (!active) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        QVERIFY2(saidWhileSilenced.isEmpty(), qPrintable(saidWhileSilenced.join(qsl(" | "))));
        QCOMPARE(saidAfter, QStringList{qsl("printed after silence")});
    }

    void test_aLiveRegionLabelIsNotReadOutWhileSilenced()
    {
        mudlet::self()->show();
        QVERIFY(QTest::qWaitForWindowExposed(mudlet::self()));
        const bool labelsWereAccessible = mpHost->mAccessibleLabels;
        mpHost->setAccessibleLabels(true);
        QVERIFY(runLua(qsl("createLabel('speechSilenceLabel', 0, 0, 300, 30, 1)")));
        QVERIFY(runLua(qsl("assert(setLabelLiveRegion('speechSilenceLabel', 'assertive'))")));
        const bool active = startRecordingAnnouncements();

        mudlet::self()->slot_toggleSpeechSilenced();
        smAnnouncements.clear();
        QVERIFY(runLua(qsl("echo('speechSilenceLabel', 'changed while silenced')")));
        const QStringList saidWhileSilenced = smAnnouncements;
        mudlet::self()->slot_toggleSpeechSilenced();
        smAnnouncements.clear();
        QVERIFY(runLua(qsl("echo('speechSilenceLabel', 'changed after silence')")));
        const bool heardAfter = QTest::qWaitFor(
                [] {
                    return smAnnouncements.contains(qsl("changed after silence"));
                },
                3000);
        stopRecordingAnnouncements();
        QVERIFY(runLua(qsl("deleteLabel('speechSilenceLabel')")));
        mpHost->setAccessibleLabels(labelsWereAccessible);

        if (!active) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        QVERIFY2(saidWhileSilenced.isEmpty(), qPrintable(saidWhileSilenced.join(qsl(" | "))));
        QVERIFY2(heardAfter, qPrintable(smAnnouncements.join(qsl(" | "))));
    }

    void test_aLabelChangeWhileSilencedIsNotSpokenOnceSilenceLifts()
    {
        mudlet::self()->show();
        QVERIFY(QTest::qWaitForWindowExposed(mudlet::self()));
        const bool labelsWereAccessible = mpHost->mAccessibleLabels;
        mpHost->setAccessibleLabels(true);
        QVERIFY(runLua(qsl("createLabel('speechSilenceLabel', 0, 0, 300, 30, 1)")));
        QVERIFY(runLua(qsl("assert(setLabelLiveRegion('speechSilenceLabel', 'assertive'))")));
        const bool active = startRecordingAnnouncements();

        // Heard, so the label holds back further changes for its announcement interval
        QVERIFY(runLua(qsl("echo('speechSilenceLabel', 'before silence')")));
        const QStringList saidBefore = smAnnouncements;
        mudlet::self()->slot_toggleSpeechSilenced();
        QVERIFY(runLua(qsl("echo('speechSilenceLabel', 'changed while silenced')")));
        mudlet::self()->slot_toggleSpeechSilenced();
        smAnnouncements.clear();
        QTest::qWait(1500);
        const QStringList saidAfter = smAnnouncements;
        stopRecordingAnnouncements();
        QVERIFY(runLua(qsl("deleteLabel('speechSilenceLabel')")));
        mpHost->setAccessibleLabels(labelsWereAccessible);

        if (!active) {
            QSKIP("QAccessible::setActive(true) does not make isActive() true without a screen reader before Qt 6.10");
        }
        QVERIFY2(saidBefore.contains(qsl("before silence")), qPrintable(saidBefore.join(qsl(" | "))));
        QVERIFY2(!saidAfter.contains(qsl("changed while silenced")), qPrintable(saidAfter.join(qsl(" | "))));
    }

#ifdef QT_TEXTTOSPEECH_LIB
    void test_silencingStopsSpeechAndDropsWhatScriptsSayMeanwhile()
    {
        QVERIFY(runLua(qsl("speechSilenceVoices = #ttsGetVoices()")));
        QVERIFY(runLua(qsl("assert(speechSilenceVoices ~= nil)")));
        if (!runLua(qsl("assert(speechSilenceVoices > 0)"))) {
            QSKIP("Qt's mock text-to-speech engine is not installed");
        }
        const QString longLine = qsl("a line long enough that the engine is still saying it when the next ones are queued ").repeated(4);
        QVERIFY(runLua(qsl("for i = 1, 3 do ttsQueue([[%1]]) end").arg(longLine)));
        QVERIFY2(runLua(qsl("assert(#ttsGetQueue() > 0)")), "nothing waited in the queue, so silencing it would prove nothing");

        mudlet::self()->slot_toggleSpeechSilenced();
        QVERIFY2(runLua(qsl("assert(#ttsGetQueue() == 0)")), "the lines queued before silencing are still waiting");
        QVERIFY2(runLua(qsl("assert(ttsGetState() == 'ttsSpeechReady')")), "the line being said was not stopped");

        // An idle engine takes a queued line straight off the queue, so the state is what tells
        QVERIFY(runLua(qsl("ttsQueue('queued while silenced')")));
        QVERIFY2(runLua(qsl("assert(#ttsGetQueue() == 0 and ttsGetState() == 'ttsSpeechReady')")), "a line queued while silenced was kept or said");
        QVERIFY(runLua(qsl("ttsSpeak('spoken while silenced')")));
        QVERIFY2(runLua(qsl("assert(ttsGetState() == 'ttsSpeechReady')")), "a line spoken while silenced was said");

        mudlet::self()->slot_toggleSpeechSilenced();
        // First after silence, as a ttsSpeak() would clear anything silencing left stuck in the queue
        QVERIFY(runLua(qsl("ttsQueue('queued after silence')")));
        QVERIFY2(runLua(qsl("assert(ttsGetCurrentLine() == 'queued after silence')")), "the queue did not start again with silence turned off");
        QVERIFY(runLua(qsl("ttsSkip()")));
        QVERIFY(runLua(qsl("ttsSpeak('spoken after silence')")));
        QVERIFY2(runLua(qsl("assert(ttsGetCurrentLine() == 'spoken after silence')")), "speech did not come back with silence turned off");
        QVERIFY(runLua(qsl("ttsSkip()")));
    }
#endif
};

#include "SpeechSilenceTest.moc"
MUDLET_GROUPED_TEST_MAIN(SpeechSilenceTest)

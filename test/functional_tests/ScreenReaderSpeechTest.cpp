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

// Announcements reach the screen reader through Prism, so they are still heard while Mudlet is in the background

#include <QAccessible>
#include <QSet>
#include <QThread>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <prism.h>

#include "GroupedTest.h"
#include "PortableModeTestHelper.h"
#include "TScreenReader.h"
#include "mudlet.h"

namespace {
struct Spoken
{
    QString backend;
    QString text;
    bool interrupt = false;
};

QList<Spoken> smSpoken;
QStringList smBrailled;
QStringList smQtAnnouncements;
// Backends, by name, that refuse to speak or to start
QSet<QString> smMute;
QSet<QString> smAbsent;
// Backends whose reply times out, though the text is still queued and spoken
QSet<QString> smSlow;
bool smBrailleFails = false;
QStringList smProbed;

QString nameOf(void* instance)
{
    return QString::fromLatin1(static_cast<const char*>(instance));
}

void* PRISM_CALL createBackend(void* userdata)
{
    return userdata;
}

void PRISM_CALL destroyBackend(void*) {}

bool PRISM_CALL supported([[maybe_unused]] void* instance)
{
    return true;
}

PrismError PRISM_CALL initialize(void* instance)
{
    smProbed.append(nameOf(instance));
    return smAbsent.contains(nameOf(instance)) ? PRISM_ERROR_BACKEND_NOT_AVAILABLE : PRISM_OK;
}

PrismError PRISM_CALL speak(void* instance, const char* text, bool interrupt)
{
    if (smSlow.contains(nameOf(instance))) {
        smSpoken.append({nameOf(instance), QString::fromUtf8(text), interrupt});
        QThread::msleep(1100);
        return PRISM_ERROR_BACKEND_NOT_AVAILABLE;
    }
    if (smMute.contains(nameOf(instance))) {
        return PRISM_ERROR_BACKEND_NOT_AVAILABLE;
    }
    smSpoken.append({nameOf(instance), QString::fromUtf8(text), interrupt});
    return PRISM_OK;
}

PrismError PRISM_CALL braille(void*, const char* text)
{
    if (smBrailleFails) {
        return PRISM_ERROR_INTERNAL;
    }
    smBrailled.append(QString::fromUtf8(text));
    return PRISM_OK;
}

// As the real screen readers do it: speech first, then braille, reporting braille's result
PrismError PRISM_CALL output(void* instance, const char* text, bool interrupt)
{
    const PrismError spoken = speak(instance, text, interrupt);
    return spoken == PRISM_OK ? braille(instance, text) : spoken;
}

void recordQtAnnouncement(QAccessibleEvent* event)
{
    if (event->type() == QAccessible::Announcement) {
        smQtAnnouncements.append(static_cast<QAccessibleAnnouncementEvent*>(event)->message());
    }
}

// Lets the next reselection happen: the pause after one that found a reader is a second, and doubles after each that did not
void waitOutReselectPause(int afterFruitlessProbes = 0)
{
    QTest::qWait((1000 << afterFruitlessProbes) + 100);
}
} // namespace

class ScreenReaderSpeechTest : public QObject
{
    Q_OBJECT

    PrismRegistry* mpRegistry = nullptr;
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdgConfigHome;

    // A speech engine ranked above the screen readers, to show it is passed over
    PrismRegistry* buildRegistry()
    {
        static const char speechEngine[] = "speech engine";
        static const char screenReader[] = "screen reader";
        static const char spareReader[] = "spare reader";
        static PrismBackendVTable vtable{};
        vtable.size = sizeof(PrismBackendVTable);
        vtable.create = createBackend;
        vtable.destroy = destroyBackend;
        vtable.is_supported = supported;
        vtable.initialize = initialize;
        vtable.speak = speak;
        vtable.braille = braille;
        vtable.output = output;

        PrismRegistryBuilder* builder = prism_registry_builder_new();
        PrismBackendId id = 0;
        const uint64_t speaks = PRISM_BACKEND_IS_SUPPORTED_AT_RUNTIME | PRISM_BACKEND_SUPPORTS_SPEAK | PRISM_BACKEND_SUPPORTS_BRAILLE | PRISM_BACKEND_SUPPORTS_OUTPUT;
        const uint64_t reads = speaks | PRISM_BACKEND_IS_SCREEN_READER;
        if (prism_registry_builder_add_backend(builder, speechEngine, 200, speaks, &vtable, const_cast<char*>(speechEngine), nullptr, &id) != PRISM_OK
            || prism_registry_builder_add_backend(builder, screenReader, 100, reads, &vtable, const_cast<char*>(screenReader), nullptr, &id) != PRISM_OK
            || prism_registry_builder_add_backend(builder, spareReader, 50, reads, &vtable, const_cast<char*>(spareReader), nullptr, &id) != PRISM_OK) {
            prism_registry_builder_free(builder);
            return nullptr;
        }
        PrismRegistry* registry = prism_registry_freeze(builder);
        prism_registry_builder_free(builder);
        return registry;
    }

    void resetRecords()
    {
        smSpoken.clear();
        smBrailled.clear();
        smQtAnnouncements.clear();
        smMute.clear();
        smAbsent.clear();
        smSlow.clear();
        smBrailleFails = false;
        smProbed.clear();
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - cannot redirect the config dir for this test");
        }
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdgConfigHome = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());
        mpRegistry = buildRegistry();
        QVERIFY(mpRegistry);

        mudlet::start();
        mudlet::self()->setupConfig();
        QAccessible::installUpdateHandler(recordQtAnnouncement);
        // init() is not run, so Mudlet has none of its own; the off/on toggle starts this one whatever isActive() said
        mudlet::self()->mpScreenReader = new TScreenReader(mudlet::self(), mpRegistry);
        QAccessible::setActive(false);
        QAccessible::setActive(true);
    }

    void cleanupTestCase()
    {
        QAccessible::setActive(false);
        QAccessible::installUpdateHandler(nullptr);
        delete mudlet::self();
        prism_registry_release(mpRegistry);
        if (mSavedXdgConfigHome.isEmpty()) {
            qunsetenv("XDG_CONFIG_HOME");
        } else {
            qputenv("XDG_CONFIG_HOME", mSavedXdgConfigHome);
        }
    }

    void init()
    {
        resetRecords();
        mudlet::self()->mApplicationActive = true;
        mudlet::self()->mSpeakInBackground = true;
    }

    void test_screenReaderSpeaksNotSpeechEngine()
    {
        mudlet::self()->announce(qsl("You see a dragon."));

        QCOMPARE(smSpoken.size(), 1);
        QCOMPARE(smSpoken.first().backend, qsl("screen reader"));
        QCOMPARE(smSpoken.first().text, qsl("You see a dragon."));
        QVERIFY(smQtAnnouncements.isEmpty());
    }

    void test_backgroundSpeechFollowsSetting()
    {
        mudlet::self()->mApplicationActive = false;
        mudlet::self()->announce(qsl("A dragon bites you."));
        QCOMPARE(smSpoken.size(), 1);
        QVERIFY(smQtAnnouncements.isEmpty());

        resetRecords();
        mudlet::self()->mSpeakInBackground = false;
        mudlet::self()->announce(qsl("A dragon bites you again."));
        QVERIFY(smSpoken.isEmpty());
        if (!QAccessible::isActive()) {
            QSKIP("before Qt 6.10, QAccessible::setActive(true) does not make isActive() true without a screen reader");
        }
        QCOMPARE(smQtAnnouncements, QStringList{qsl("A dragon bites you again.")});
    }

    void test_foregroundSpeechIgnoresSetting()
    {
        mudlet::self()->mSpeakInBackground = false;
        mudlet::self()->announce(qsl("Hello"));
        QCOMPARE(smSpoken.size(), 1);
    }

    void test_noKindInterrupts()
    {
        for (const auto& kind : {qsl("all"), qsl("mostrecent"), qsl("importantall"), qsl("importantmostrecent"), qsl("currentthenmostrecent")}) {
            mudlet::self()->announce(kind, kind);
        }

        QCOMPARE(smSpoken.size(), 5);
        for (const auto& spoken : std::as_const(smSpoken)) {
            QVERIFY2(!spoken.interrupt, qPrintable(spoken.text));
        }
    }

    void test_brailleGetsTheTextToo()
    {
        mudlet::self()->announce(qsl("You see a dragon."));
        QCOMPARE(smBrailled, QStringList{qsl("You see a dragon.")});
    }

    void test_brailleFailureIsNotSpokenTwice()
    {
        waitOutReselectPause();
        smBrailleFails = true;
        mudlet::self()->announce(qsl("once only"));
        QCOMPARE(smSpoken.size(), 1);
        QVERIFY(smQtAnnouncements.isEmpty());
    }

    void test_timedOutLineIsNotRepeated()
    {
        waitOutReselectPause();
        smSlow = {qsl("screen reader")};
        mudlet::self()->announce(qsl("late"));
        QCOMPARE(smSpoken.size(), 1);
        QVERIFY(smQtAnnouncements.isEmpty());

        smSlow.clear();
        waitOutReselectPause(1);
        mudlet::self()->announce(qsl("on time"));
        QCOMPARE(smSpoken.size(), 2);
    }

    void test_busyReaderIsNotWaitedOnEveryLine()
    {
        const qsizetype probes = smProbed.size();
        smSlow = {qsl("screen reader")};
        mudlet::self()->announce(qsl("first"));
        QElapsedTimer quick;
        quick.start();
        mudlet::self()->announce(qsl("second"));
        QVERIFY(quick.elapsed() < 500);

        // Tried again after two seconds, and slow again, so the wait is now four
        waitOutReselectPause(1);
        mudlet::self()->announce(qsl("again"));
        waitOutReselectPause(1);
        quick.restart();
        mudlet::self()->announce(qsl("third"));
        QVERIFY(quick.elapsed() < 500);

        smSlow.clear();
        waitOutReselectPause(1);
        mudlet::self()->announce(qsl("fourth"));
        QCOMPARE(smQtAnnouncements, (QStringList{qsl("second"), qsl("third")}));
        QCOMPARE(smSpoken.size(), 3);
        QCOMPARE(smSpoken.last().text, qsl("fourth"));
        QCOMPARE(smProbed.size(), probes);
    }

    void test_returningReaderStartsWithShortWaits()
    {
        waitOutReselectPause();
        smMute = {qsl("screen reader"), qsl("spare reader")};
        smAbsent = smMute;
        mudlet::self()->announce(qsl("gone"));

        smMute.clear();
        smAbsent.clear();
        smSlow = {qsl("screen reader")};
        waitOutReselectPause(1);
        mudlet::self()->announce(qsl("still starting"));

        smSlow.clear();
        waitOutReselectPause(1);
        mudlet::self()->announce(qsl("ready"));
        QCOMPARE(smSpoken.size(), 2);
        QCOMPARE(smSpoken.last().text, qsl("ready"));
    }

    void test_htmlIsSpokenAsPlainText()
    {
        mudlet::self()->announce(qsl("<b>bold</b> move"), QString(), false);
        QCOMPARE(smSpoken.size(), 1);
        QCOMPARE(smSpoken.first().text, qsl("bold move"));
    }

    void test_failedSpeechFallsBackToQt()
    {
        if (!QAccessible::isActive()) {
            QSKIP("before Qt 6.10, QAccessible::setActive(true) does not make isActive() true without a screen reader");
        }
        smMute = {qsl("screen reader"), qsl("spare reader")};
        mudlet::self()->announce(qsl("lost?"));
        mudlet::self()->announce(qsl("lost again"));
        QVERIFY(smSpoken.isEmpty());
        QCOMPARE(smQtAnnouncements, (QStringList{qsl("lost?"), qsl("lost again")}));
        QCOMPARE(smProbed.count(qsl("screen reader")), 1);
    }

    void test_lineGoesToTheReaderThatTookOver()
    {
        waitOutReselectPause();
        mudlet::self()->announce(qsl("here"));
        smSpoken.clear();
        waitOutReselectPause();
        smMute = {qsl("screen reader")};
        smAbsent = {qsl("screen reader")};
        mudlet::self()->announce(qsl("still there?"));

        QCOMPARE(smSpoken.size(), 1);
        QCOMPARE(smSpoken.first().backend, qsl("spare reader"));
        QVERIFY(smQtAnnouncements.isEmpty());
    }

    void test_readerThatComesBackIsFoundAgain()
    {
        waitOutReselectPause();
        smMute = {qsl("screen reader"), qsl("spare reader")};
        smAbsent = smMute;
        mudlet::self()->announce(qsl("anyone?"));
        QVERIFY(smSpoken.isEmpty());

        // Back too soon for Prism's poll to have noticed it was gone
        smMute.clear();
        smAbsent.clear();
        waitOutReselectPause(1);
        mudlet::self()->announce(qsl("back"));
        QCOMPARE(smSpoken.size(), 1);
        QCOMPARE(smSpoken.first().backend, qsl("screen reader"));
    }

    void test_goneReaderIsProbedLessAndLessOften()
    {
        waitOutReselectPause();
        smMute = {qsl("screen reader"), qsl("spare reader")};
        smAbsent = smMute;
        mudlet::self()->announce(qsl("one"));
        mudlet::self()->announce(qsl("two"));
        QCOMPARE(smProbed.count(qsl("spare reader")), 1);

        waitOutReselectPause(1);
        mudlet::self()->announce(qsl("three"));
        QCOMPARE(smProbed.count(qsl("spare reader")), 2);

        // Now four seconds
        waitOutReselectPause(1);
        mudlet::self()->announce(qsl("four"));
        QCOMPARE(smProbed.count(qsl("spare reader")), 2);
        QVERIFY(smSpoken.isEmpty());
    }

    void test_accessibilityOffStopsPrism()
    {
        QAccessible::setActive(false);
        mudlet::self()->announce(qsl("nobody listening"));
        QVERIFY(smSpoken.isEmpty());

        QAccessible::setActive(true);
        mudlet::self()->announce(qsl("listening again"));
        QCOMPARE(smSpoken.size(), 1);
    }
};

#include "ScreenReaderSpeechTest.moc"
MUDLET_GROUPED_TEST_MAIN(ScreenReaderSpeechTest)

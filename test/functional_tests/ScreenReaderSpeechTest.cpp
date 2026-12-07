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
QStringList smQtAnnouncements;
bool smReaderFails = false;

void* PRISM_CALL createBackend(void* userdata)
{
    return userdata;
}

void PRISM_CALL destroyBackend(void*) {}

bool PRISM_CALL supported(void*)
{
    return true;
}

PrismError PRISM_CALL initialize(void*)
{
    return PRISM_OK;
}

PrismError PRISM_CALL record(void* instance, const char* text, bool interrupt)
{
    if (smReaderFails) {
        return PRISM_ERROR_BACKEND_NOT_AVAILABLE;
    }
    smSpoken.append({QString::fromLatin1(static_cast<const char*>(instance)), QString::fromUtf8(text), interrupt});
    return PRISM_OK;
}

void recordQtAnnouncement(QAccessibleEvent* event)
{
    if (event->type() == QAccessible::Announcement) {
        smQtAnnouncements.append(static_cast<QAccessibleAnnouncementEvent*>(event)->message());
    }
}
} // namespace

class ScreenReaderSpeechTest : public QObject
{
    Q_OBJECT

    PrismRegistry* mpRegistry = nullptr;
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdgConfigHome;

    // A speech engine ranked above the screen reader, to show it is passed over
    PrismRegistry* buildRegistry()
    {
        static const char speechEngine[] = "speech engine";
        static const char screenReader[] = "screen reader";
        static PrismBackendVTable vtable{};
        vtable.size = sizeof(PrismBackendVTable);
        vtable.create = createBackend;
        vtable.destroy = destroyBackend;
        vtable.is_supported = supported;
        vtable.initialize = initialize;
        vtable.speak = record;
        vtable.output = record;

        PrismRegistryBuilder* builder = prism_registry_builder_new();
        PrismBackendId id = 0;
        const uint64_t speaks = PRISM_BACKEND_IS_SUPPORTED_AT_RUNTIME | PRISM_BACKEND_SUPPORTS_SPEAK | PRISM_BACKEND_SUPPORTS_OUTPUT;
        if (prism_registry_builder_add_backend(builder, speechEngine, 200, speaks, &vtable, const_cast<char*>(speechEngine), nullptr, &id) != PRISM_OK
            || prism_registry_builder_add_backend(builder, screenReader, 100, speaks | PRISM_BACKEND_IS_SCREEN_READER, &vtable, const_cast<char*>(screenReader), nullptr, &id) != PRISM_OK) {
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
        smQtAnnouncements.clear();
        smReaderFails = false;
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - cannot redirect the config dir for this test");
        }
        QVERIFY(mConfigDir.isValid());
        mSavedXdgConfigHome = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());
        mpRegistry = buildRegistry();
        QVERIFY(mpRegistry);

        mudlet::start();
        mudlet::self()->setupConfig();
        QAccessible::installUpdateHandler(recordQtAnnouncement);
        // Built after Mudlet's own, so this one is told when accessibility comes on below
        delete mudlet::self()->mpScreenReader;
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

    void test_mostRecentKindsInterrupt()
    {
        mudlet::self()->announce(qsl("one"), qsl("all"));
        mudlet::self()->announce(qsl("two"), qsl("mostrecent"));
        mudlet::self()->announce(qsl("three"), qsl("importantmostrecent"));
        mudlet::self()->announce(qsl("four"), qsl("currentthenmostrecent"));

        QCOMPARE(smSpoken.size(), 4);
        QVERIFY(!smSpoken.at(0).interrupt);
        QVERIFY(smSpoken.at(1).interrupt);
        QVERIFY(smSpoken.at(2).interrupt);
        QVERIFY(!smSpoken.at(3).interrupt);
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
        smReaderFails = true;
        mudlet::self()->announce(qsl("lost?"));
        QVERIFY(smSpoken.isEmpty());
        QCOMPARE(smQtAnnouncements, QStringList{qsl("lost?")});

        // It picks the screen reader up again once it answers
        smReaderFails = false;
        mudlet::self()->announce(qsl("back"));
        QCOMPARE(smSpoken.size(), 1);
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

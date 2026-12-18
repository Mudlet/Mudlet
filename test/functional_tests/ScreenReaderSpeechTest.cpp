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

// Announcements reach the screen reader through its own interface, so they are still heard while Mudlet is in the background

#include <QAccessible>
#include <QSet>
#include <QThread>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "GroupedTest.h"
#include "PortableModeTestHelper.h"
#include "TScreenReader.h"
#include "mudlet.h"

namespace {
struct Spoken
{
    QString backend;
    QString text;
};

QList<Spoken> smSpoken;
QStringList smBrailled;
QStringList smQtAnnouncements;
// Screen readers, by name, that refuse to speak or are not running
QSet<QString> smMute;
QSet<QString> smAbsent;
// Screen readers whose reply times out, though the text is still queued and spoken
QSet<QString> smSlow;
QStringList smProbed;

class FakeReader final : public TScreenReaderBackend
{
    QString mName;

public:
    explicit FakeReader(const QString& name)
    : mName(name)
    {
    }

    bool running() override
    {
        smProbed.append(mName);
        return !smAbsent.contains(mName);
    }

    bool speak(const QString& text) override
    {
        if (smSlow.contains(mName)) {
            smSpoken.append({mName, text});
            QThread::msleep(1100);
            return false;
        }
        if (smMute.contains(mName)) {
            return false;
        }
        smSpoken.append({mName, text});
        return true;
    }

    void braille(const QString& text) override { smBrailled.append(text); }
};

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

    QTemporaryDir mConfigDir;
    QByteArray mSavedXdgConfigHome;

    void resetRecords()
    {
        smSpoken.clear();
        smBrailled.clear();
        smQtAnnouncements.clear();
        smMute.clear();
        smAbsent.clear();
        smSlow.clear();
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

        mudlet::start();
        mudlet::self()->setupConfig();
        QAccessible::installUpdateHandler(recordQtAnnouncement);
        std::vector<std::unique_ptr<TScreenReaderBackend>> readers;
        readers.push_back(std::make_unique<FakeReader>(qsl("screen reader")));
        readers.push_back(std::make_unique<FakeReader>(qsl("spare reader")));
        // init() is not run, so Mudlet has none of its own; the off/on toggle starts this one whatever isActive() said
        mudlet::self()->mpScreenReader = std::make_unique<TScreenReader>(std::move(readers));
        QAccessible::setActive(false);
        QAccessible::setActive(true);
    }

    void cleanupTestCase()
    {
        QAccessible::setActive(false);
        QAccessible::installUpdateHandler(nullptr);
        delete mudlet::self();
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

    void test_firstRunningReaderSpeaks()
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

    void test_brailleGetsTheTextToo()
    {
        mudlet::self()->announce(qsl("You see a dragon."));
        QCOMPARE(smBrailled, QStringList{qsl("You see a dragon.")});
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

    void test_accessibilityOffStopsSpeech()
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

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

#include "GroupedTest.h"
#include <QtTest/QtTest>

#include <QElapsedTimer>
#include <QThread>
#include <QTimer>

#include "EventLoopPump.h"

using namespace std::chrono_literals;

/*
 * The macOS CI legs are what make pumpingFromInsideATimerCallback() worth
 * having: that is the position a nested QEventLoop::exec() stops seeing Qt
 * timers in (issue #9670), and no other platform reproduces it.
 */
class EventLoopPumpTest : public QObject
{
    Q_OBJECT

private slots:
    void runsOutTheClockWithNoCondition();
    void makesOnePassForAZeroTimeout();
    void stopsAsSoonAsTheConditionHolds();
    void stopsWithoutPumpingWhenTheConditionAlreadyHolds();
    void deliversATimerThatComesDueWhilePumping();
    void deliversATimerThatCameDueWhileTheThreadWasStalled();
    void pumpingFromInsideATimerCallback();

private:
    bool mDelivered = false;
};

void EventLoopPumpTest::runsOutTheClockWithNoCondition()
{
    QElapsedTimer elapsed;
    elapsed.start();
    QVERIFY(!EventLoopPump::pumpFor(120));
    QVERIFY2(elapsed.elapsed() >= 110, qPrintable(QString::number(elapsed.elapsed())));
}

void EventLoopPumpTest::makesOnePassForAZeroTimeout()
{
    bool delivered = false;
    QMetaObject::invokeMethod(
            this,
            [&delivered]() {
                delivered = true;
            },
            Qt::QueuedConnection);

    QVERIFY(!EventLoopPump::pumpFor(0));
    QVERIFY2(delivered, "a zero timeout did not deliver the already-posted event");
}

void EventLoopPumpTest::stopsAsSoonAsTheConditionHolds()
{
    bool done = false;
    QTimer::singleShot(50ms, this, [&done]() {
        done = true;
    });

    QElapsedTimer elapsed;
    elapsed.start();
    QVERIFY(EventLoopPump::pumpFor(5000, [&done]() {
        return done;
    }));
    QVERIFY2(elapsed.elapsed() < 2000, qPrintable(QString::number(elapsed.elapsed())));
}

void EventLoopPumpTest::stopsWithoutPumpingWhenTheConditionAlreadyHolds()
{
    mDelivered = false;
    QMetaObject::invokeMethod(
            this,
            [this]() {
                mDelivered = true;
            },
            Qt::QueuedConnection);

    QVERIFY(EventLoopPump::pumpFor(1000, []() {
        return true;
    }));
    QVERIFY2(!mDelivered, "a condition that already held should not have pumped anything");

    // Drain the still-queued event so it cannot turn up mid-way through the
    // next test.
    QVERIFY(!EventLoopPump::pumpFor(20));
    QVERIFY(mDelivered);
}

void EventLoopPumpTest::deliversATimerThatComesDueWhilePumping()
{
    bool fired = false;
    QTimer::singleShot(40ms, this, [&fired]() {
        fired = true;
    });

    QVERIFY(!EventLoopPump::pumpFor(300));
    QVERIFY2(fired, "a timer that came due during the pump did not fire");
}

void EventLoopPumpTest::deliversATimerThatCameDueWhileTheThreadWasStalled()
{
    bool fired = false;
    QTimer::singleShot(40ms, this, [&fired]() {
        fired = true;
    });

    // The condition runs between a pass and the deadline check, where a descheduled CI runner loses its time;
    // the queued marker holds the stall back until a pass has run
    bool pumped = false;
    QMetaObject::invokeMethod(
            this,
            [&pumped]() {
                pumped = true;
            },
            Qt::QueuedConnection);
    bool stalled = false;
    QVERIFY(!EventLoopPump::pumpFor(100, [&pumped, &stalled]() {
        if (pumped && !stalled) {
            stalled = true;
            QThread::sleep(300ms);
        }
        return false;
    }));
    QVERIFY(stalled);
    QVERIFY2(fired, "a timer that came due during the pump did not fire");
}

void EventLoopPumpTest::pumpingFromInsideATimerCallback()
{
    // A regression here hangs rather than fails: nothing ever completes the
    // outer callback.
    bool innerFired = false;
    bool firedDuringPump = false;
    bool outerDone = false;

    QTimer::singleShot(0ms, this, [&]() {
        QTimer::singleShot(40ms, this, [&innerFired]() {
            innerFired = true;
        });
        QVERIFY(!EventLoopPump::pumpFor(300));
        firedDuringPump = innerFired;
        outerDone = true;
    });

    QVERIFY(EventLoopPump::pumpFor(5000, [&outerDone]() {
        return outerDone;
    }));
    QVERIFY2(firedDuringPump, "a timer did not fire while pumping from inside a timer callback");
}

MUDLET_GROUPED_TEST_MAIN(EventLoopPumpTest)
#include "EventLoopPumpTest.moc"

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
 * The Mudlet Tutorial's game runs inside Mudlet, at localhost port 0. Opening it to play
 * dials nothing and shows no connection error, pressing Connect from inside it dials nothing
 * and says nothing, a real address or port under the same name is still dialled, and the
 * interface tour run over it neither welcomes the player twice nor sends them off to
 * connect to the tutorial they are in.
 *
 * Run with: ctest -R TutorialProfileTest -V
 */

#include "Host.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "TUiTour.h"
#include "mudlet.h"

#include <QtTest/QtTest>

#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>

#include "GroupedTest.h"

using namespace std::chrono_literals;

class TutorialProfileTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mXdgDir;
    QByteArray mSavedXdg;
    const QString mTutorial = qsl("Mudlet Tutorial");

    // Whitespace dropped from both: a message longer than the wrap width is split across lines
    static bool mainBufferHolds(Host* host, QString text)
    {
        static const QRegularExpression whitespace(qsl("\\s+"));
        return host->mainConsoleModel().buffer.lineBuffer.join(QString()).remove(whitespace).contains(text.remove(whitespace));
    }

    // As the connection dialog leaves a profile it is about to open, then opened the way it opens it
    static Host* openToPlay(const QString& name)
    {
        MudletApp::writeProfileData(name, qsl("url"), qsl("localhost"));
        MudletApp::writeProfileData(name, qsl("port"), qsl("0"));
        mudlet::self()->openProfile(name, true);
        return HostManager::self()->getHost(name);
    }

    static TUiTour* openTour()
    {
        for (auto* pTour : mudlet::self()->findChildren<TUiTour*>()) {
            if (pTour->isVisible()) {
                return pTour;
            }
        }
        return nullptr;
    }

    static QString cardText(TUiTour* pTour)
    {
        QStringList texts;
        for (auto* pLabel : pTour->findChildren<QLabel*>()) {
            texts << pLabel->text();
        }
        return texts.join(QChar::LineFeed);
    }

    // Next turns into Finish on the last step, which closes the tour, so this stops one click short
    static QString lastStepText(TUiTour* pTour)
    {
        static const QRegularExpression progressText(qsl("^(\\d+) of (\\d+)$"));
        auto* pNext = pTour->findChild<QPushButton*>(qsl("uiTourNextButton"));
        for (int click = 0; click < 20; ++click) {
            for (auto* pLabel : pTour->findChildren<QLabel*>()) {
                const auto match = progressText.match(pLabel->text());
                if (match.hasMatch() && match.captured(1) == match.captured(2)) {
                    return cardText(pTour);
                }
            }
            pNext->click();
        }
        return {};
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - cannot redirect the config dir for this test");
        }

        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        QVERIFY(mXdgDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mXdgDir.path())));
        qputenv("XDG_CONFIG_HOME", mXdgDir.path().toUtf8());

        mudlet::start();
        mudlet::self()->setupConfig();
        QVERIFY(MudletApp::getMudletPath(enums::profilesPath).startsWith(mXdgDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        mudlet::self()->show();
        QVERIFY(QTest::qWaitForWindowExposed(mudlet::self()));
        // A fresh config is a first launch, so the first profile opened gets the interface tour
        QVERIFY(TUiTour::shouldShowOnFirstProfile());
    }

    void cleanupTestCase()
    {
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
        delete mudlet::self();
    }

    // A dial is under way from the moment connectIt() returns, well before any message about it
    void test_playingTheTutorialDialsNothingAndShowsNoError()
    {
        Host* pHost = openToPlay(mTutorial);
        QVERIFY(pHost);
        QVERIFY(pHost->runsMudletTutorial());
        QCOMPARE(pHost->mTelnet.getConnectionState(), QAbstractSocket::UnconnectedState);
        QVERIFY2(!mainBufferHolds(pHost, qsl("Unable to connect")), "the tutorial opened on a connection error");
        QVERIFY2(!mainBufferHolds(pHost, qsl("offline mode")), "a player who asked to play the tutorial was told it opened offline");
    }

    void test_theTourOverTheTutorialSkipsItsWelcomeAndDoesNotSendThePlayerToIt()
    {
        QVERIFY2(QTest::qWaitFor(
                         []() {
                             return openTour() != nullptr;
                         },
                         5s),
                 "opening the tutorial as the first profile brought up no tour");
        TUiTour* pTour = openTour();
        QVERIFY2(!cardText(pTour).contains(qsl("Welcome to Mudlet!")), "the tour welcomed a player the tutorial welcomes itself");

        const QString lastStep = lastStepText(pTour);
        QVERIFY2(!lastStep.isEmpty(), "the tour never reached its last step");
        QVERIFY2(!lastStep.contains(qsl("connect to the <b>Mudlet Tutorial</b>")), qPrintable(lastStep));
        QVERIFY2(lastStep.contains(qsl("You are in the <b>Mudlet Tutorial</b>")), qPrintable(lastStep));
        delete pTour;
    }

    void test_connectingFromTheTutorialQuietlyDialsNothing()
    {
        Host* pHost = HostManager::self()->getHost(mTutorial);
        QVERIFY2(pHost, "needs the tutorial opened by test_playingTheTutorialDialsNothingAndShowsNoError");
        const auto linesBefore = pHost->mainConsoleModel().buffer.lineBuffer.size();
        const QSignalSpy dials(&pHost->mTelnet, &cTelnet::signal_connecting);
        pHost->mTelnet.reconnect();
        QCOMPARE(dials.count(), 0);
        QCOMPARE(pHost->mainConsoleModel().buffer.lineBuffer.size(), linesBefore);
    }

    // The controls: each is one condition away from the tutorial, and each is dialled
    void test_aScriptInTheTutorialCanStillDialARealPort()
    {
        Host* pHost = HostManager::self()->getHost(mTutorial);
        QVERIFY2(pHost, "needs the tutorial opened by test_playingTheTutorialDialsNothingAndShowsNoError");
        const QSignalSpy dials(&pHost->mTelnet, &cTelnet::signal_connecting);
        pHost->mTelnet.connectIt(qsl("localhost"), 4000);
        QCOMPARE(dials.count(), 1);
        pHost->mTelnet.disconnectIt();
    }

    void test_theTutorialsNameElsewhereIsStillAGame()
    {
        Host* pHost = HostManager::self()->getHost(mTutorial);
        QVERIFY2(pHost, "needs the tutorial opened by test_playingTheTutorialDialsNothingAndShowsNoError");
        pHost->setUrl(qsl("127.0.0.1"));
        QVERIFY(!pHost->runsMudletTutorial());
        pHost->setUrl(qsl("localhost"));
        pHost->setPort(4000);
        QVERIFY(!pHost->runsMudletTutorial());
        pHost->setPort(0);
        QVERIFY(pHost->runsMudletTutorial());
    }

    void test_anotherProfileAtTheTutorialsAddressIsDialled()
    {
        Host* pHost = openToPlay(qsl("Tutorial-Control-Test"));
        QVERIFY(pHost);
        QVERIFY2(pHost->mTelnet.getConnectionState() != QAbstractSocket::UnconnectedState || mainBufferHolds(pHost, qsl("Unable to connect")),
                 "a profile at localhost:0 was not dialled, so the tutorial cases prove nothing");
    }

    void test_theTourElsewhereStillPointsAtTheTutorial()
    {
        Host* pOther = HostManager::self()->getHost(qsl("Tutorial-Control-Test"));
        QVERIFY2(pOther, "needs the profile opened by test_anotherProfileAtTheTutorialsAddressIsDialled");
        mudlet::self()->activateProfile(pOther);
        auto* pTour = new TUiTour(mudlet::self());
        pTour->start();
        const QString lastStep = lastStepText(pTour);
        delete pTour;
        QVERIFY2(lastStep.contains(qsl("connect to the <b>Mudlet Tutorial</b>")), qPrintable(lastStep));
    }
};

#include "TutorialProfileTest.moc"
MUDLET_GROUPED_TEST_MAIN(TutorialProfileTest)

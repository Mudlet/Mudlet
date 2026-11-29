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
 * The Mudlet Tutorial's game runs inside Mudlet, on localhost with no port. Dialling it
 * greeted every new player with "Unable to connect to localhost:0 ... Check your internet
 * connection" under the interface tour, whose last step then told them to connect to the
 * tutorial they were already in.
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

#include "GroupedTest.h"

using namespace std::chrono_literals;

class TutorialProfileTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mXdgDir;
    QByteArray mSavedXdg;

    // Joined with nothing between: a message longer than the wrap width is split across lines
    static bool mainBufferHolds(Host* host, const QString& text) { return host->mainConsoleModel().buffer.lineBuffer.join(QString()).contains(text); }

    static Host* openProfileToPlay(const QString& name)
    {
        if (!HostManager::self()->addHost(name, QString(), QString(), QString())) {
            return nullptr;
        }
        Host* pHost = HostManager::self()->getHost(name);
        pHost->loadProfileSave(QString());
        pHost->setUrl(qsl("localhost"));
        pHost->setPort(0);
        mudlet::self()->addConsoleForNewHost(pHost);
        pHost->loadMapAndConnect(true);
        return pHost;
    }

    static QString lastTourStepText(Host* pHost)
    {
        mudlet::self()->activateProfile(pHost);
        auto* pTour = new TUiTour(mudlet::self());
        pTour->start();
        auto* pNext = pTour->findChild<QPushButton*>(qsl("uiTourNextButton"));
        // Next turns into Finish on the last step, which closes the tour, so stop one click short
        static const QRegularExpression progressText(qsl("^(\\d+) of (\\d+)$"));
        for (int guard = 0; guard < 20; ++guard) {
            QString progress;
            for (auto* pLabel : pTour->findChildren<QLabel*>()) {
                if (progressText.match(pLabel->text()).hasMatch()) {
                    progress = pLabel->text();
                }
            }
            const auto match = progressText.match(progress);
            if (match.hasMatch() && match.captured(1) == match.captured(2)) {
                break;
            }
            pNext->click();
        }
        QStringList texts;
        for (auto* pLabel : pTour->findChildren<QLabel*>()) {
            texts << pLabel->text();
        }
        delete pTour;
        return texts.join(QChar::LineFeed);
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
    }

    void cleanupTestCase()
    {
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
        delete mudlet::self();
    }

    // The control: the same address under another name is dialled, and its failure is what the player was shown
    void test_anotherProfileOnTheSameAddressIsStillDialled()
    {
        Host* pHost = openProfileToPlay(qsl("Tutorial-Control-Test"));
        QVERIFY(pHost);
        QVERIFY2(QTest::qWaitFor(
                         [pHost]() {
                             return mainBufferHolds(pHost, qsl("Unable to connect"));
                         },
                         10s),
                 "a profile on localhost:0 was not dialled, so the tutorial case below proves nothing");
    }

    void test_playingTheTutorialDialsNothingAndShowsNoError()
    {
        Host* pHost = openProfileToPlay(qsl("Mudlet Tutorial"));
        QVERIFY(pHost);
        QVERIFY(pHost->runsMudletTutorial());
        QTest::qWait(1000);
        QCOMPARE(pHost->mTelnet.getConnectionState(), QAbstractSocket::UnconnectedState);
        QVERIFY2(!mainBufferHolds(pHost, qsl("Attempting")), "the tutorial dialled out");
        QVERIFY2(!mainBufferHolds(pHost, qsl("Unable to connect")), "the tutorial opened on a connection error");
        QVERIFY2(!mainBufferHolds(pHost, qsl("offline mode")), "a player who asked to play the tutorial was told it opened offline");
    }

    void test_connectingFromTheTutorialSaysThereIsNoServer()
    {
        Host* pHost = HostManager::self()->getHost(qsl("Mudlet Tutorial"));
        QVERIFY(pHost);
        pHost->mTelnet.reconnect();
        QTest::qWait(1000);
        QCOMPARE(pHost->mTelnet.getConnectionState(), QAbstractSocket::UnconnectedState);
        QVERIFY2(mainBufferHolds(pHost, qsl("no game server to connect to")), "connecting from the tutorial did not say why nothing happened");
        QVERIFY2(!mainBufferHolds(pHost, qsl("Unable to connect")), "connecting from the tutorial dialled localhost:0");
    }

    void test_theToursLastStepDoesNotSendTheTutorialPlayerToTheTutorial()
    {
        Host* pTutorial = HostManager::self()->getHost(qsl("Mudlet Tutorial"));
        Host* pOther = HostManager::self()->getHost(qsl("Tutorial-Control-Test"));
        QVERIFY(pTutorial && pOther);

        const QString elsewhere = lastTourStepText(pOther);
        QVERIFY2(elsewhere.contains(qsl("connect to the <b>Mudlet Tutorial</b>")), qPrintable(elsewhere));

        const QString inTutorial = lastTourStepText(pTutorial);
        QVERIFY2(!inTutorial.contains(qsl("connect to the <b>Mudlet Tutorial</b>")), qPrintable(inTutorial));
        QVERIFY2(inTutorial.contains(qsl("You are in the <b>Mudlet Tutorial</b>")), qPrintable(inTutorial));
    }
};

#include "TutorialProfileTest.moc"
MUDLET_GROUPED_TEST_MAIN(TutorialProfileTest)

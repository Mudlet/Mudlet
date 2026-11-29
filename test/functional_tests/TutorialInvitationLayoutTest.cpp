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
 * The tutorial invitation is the whole of what a brand new user sees, so it has
 * to fit: the dialog shrinks around it, and a QTextBrowser's size hint says
 * nothing about the document it holds, which used to cut off the invitation's
 * last line and leave it scrolling.
 *
 * A fresh install is the only state that shows the invitation, so this runs in
 * a process of its own - mudlet::experiencedMudletPlayer() memoises for the
 * life of the process, and TutorialInvitationGateTest owns the opposite case.
 *
 * Run with: ctest -R TutorialInvitationLayoutTest -V
 */

#include <QtTest/QtTest>

#include <QPushButton>
#include <QScrollBar>

#include "HostManager.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "MudletInstanceCoordinator.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class TutorialInvitationLayoutTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        QVERIFY(mConfigDir.isValid());
        // $XDG_CONFIG_HOME/mudlet/profiles is the opt-in marker, without which
        // setupConfig() would keep using a legacy ~/.config/mudlet
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        QVERIFY2(MudletApp::getQSettings()->allKeys().isEmpty(), "a fresh config dir must start out with an empty Mudlet.ini - something wrote settings before init()");
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        QVERIFY2(!mudlet::self()->experiencedMudletPlayer(), "a config dir this test just created has to read as a brand new install");
    }

    void cleanupTestCase()
    {
        delete mudlet::self();
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void test_invitationIsShownWholeOnAFreshInstall()
    {
        // filled out before it is shown, as mudlet::slot_showConnectionDialog()
        // does it: nothing is laid out yet at that point
        auto* dlg = new dlgConnectionProfiles();
        dlg->fillout_form();
        dlg->show();

        auto* skipButton = dlg->findChild<QPushButton*>(qsl("skipToGamesButton"));
        QVERIFY(skipButton);
        QVERIFY2(skipButton->isVisibleTo(dlg), "a fresh install has to be offered the tutorial instead of the games list");
        QVERIFY2(dlg->welcome_message->isVisibleTo(dlg), "the invitation itself has to be up");

        verifyInvitationFits(dlg);

        // filling the form again with the dialog already up takes the other
        // path, which measures inline instead of waiting for showEvent()
        dlg->fillout_form();
        verifyInvitationFits(dlg);

        dlg->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // Every start-up runs the password migration, whose completion signals make the dialog refresh its
    // current game a moment after the invitation went up
    void test_passwordMigrationLeavesTheInvitationUp()
    {
        auto* dlg = new dlgConnectionProfiles();
        dlg->fillout_form();
        dlg->show();
        QVERIFY2(dlg->welcome_message->isVisibleTo(dlg), "a fresh install has to start out with the invitation up");
        QVERIFY2(dlg->listWidget_profiles->currentItem(), "the refresh only reaches the form with a game picked");

        mudlet::self()->signal_passwordsMigratedToSecure();
        mudlet::self()->signal_characterPasswordsMigrated();

        auto* skipButton = dlg->findChild<QPushButton*>(qsl("skipToGamesButton"));
        QVERIFY(skipButton);
        QVERIFY2(skipButton->isVisibleTo(dlg), "the refresh must not end the invitation");
        QVERIFY2(dlg->welcome_message->isVisibleTo(dlg), "the refresh swapped the invitation, and its Start Tutorial link, for connection details with no Connect button");
        QVERIFY2(!dlg->tabWidget_connectionInfo->isVisibleTo(dlg), "the connection details must stay hidden behind the invitation");
        QVERIFY2(!dlg->informationArea->isVisibleTo(dlg), "the game's information must stay hidden behind the invitation");

        dlg->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    void test_startTutorialIsTheInvitationsDefaultButton()
    {
        auto* dlg = new dlgConnectionProfiles();
        const QString profilesTitle = dlg->windowTitle();
        dlg->fillout_form();
        dlg->show();

        auto* startButton = dlg->findChild<QPushButton*>(qsl("startTutorialButton"));
        auto* skipButton = dlg->findChild<QPushButton*>(qsl("skipToGamesButton"));
        QVERIFY(startButton);
        QVERIFY(skipButton);
        QVERIFY2(startButton->isVisibleTo(dlg), "the invitation has no Start Tutorial button to press");
        QVERIFY2(startButton->isDefault(), "Enter on the invitation has to start the tutorial");
        QVERIFY2(!skipButton->isDefault() && !skipButton->autoDefault(), "Skip must not take Enter from Start Tutorial");
        QVERIFY2(startButton->property(uiDesign::scmProp_primaryButton).toBool(), "Start Tutorial has to be drawn as the window's primary button");
        QVERIFY2(!startButton->accessibleDescription().isEmpty(), "a screen reader has to be told what Start Tutorial does");
        QVERIFY2(QApplication::focusWidget() == startButton || dlg->focusWidget() == startButton, "the invitation has to open with Start Tutorial focused");
        QVERIFY2(dlg->windowTitle() != profilesTitle, "the invitation still carries the games list's title");

        skipButton->click();
        QVERIFY2(!startButton->isVisibleTo(dlg), "Start Tutorial stays up beside the games list");
        QCOMPARE(dlg->windowTitle(), profilesTitle);
        auto* connectButton = dlg->findChild<QPushButton*>(qsl("connectButton"));
        QVERIFY(connectButton);
        QVERIFY2(connectButton->isDefault(), "Enter in the games list has to mean Connect again once the invitation is gone");

        dlg->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    // Last: it opens the tutorial's profile, after which this is no longer a fresh install
    void test_enterOnTheInvitationStartsTheTutorial()
    {
        auto* dlg = new dlgConnectionProfiles();
        dlg->fillout_form();
        dlg->show();
        QVERIFY(QTest::qWaitForWindowExposed(dlg));
        auto* startButton = dlg->findChild<QPushButton*>(qsl("startTutorialButton"));
        QVERIFY(startButton);
        QVERIFY2(startButton->isVisible(), "this is not a first-launch dialog - Start Tutorial is not shown");
        QSignalSpy clicks(startButton, &QPushButton::clicked);

        QTest::keyClick(dlg, Qt::Key_Return);

        QCOMPARE(clicks.count(), 1);
        QVERIFY2(QTest::qWaitFor(
                         []() {
                             return HostManager::self()->getHost(qsl("Mudlet Tutorial")) != nullptr;
                         },
                         10s),
                 "pressing Enter on the invitation did not open the tutorial's profile");

        dlg->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

private:
    // Being unable to scroll it is the behavioural question; the floor under it
    // is what the offscreen platform can still answer, as it never shrinks the
    // dialog around the invitation the way a real window manager does
    void verifyInvitationFits(dlgConnectionProfiles* dlg) const
    {
        auto* pWelcome = dlg->welcome_message;
        pWelcome->document()->setTextWidth(pWelcome->viewport()->width());
        const int documentHeight = qCeil(pWelcome->document()->size().height());
        QVERIFY2(documentHeight > 0, "an invitation that measures as empty proves nothing - are the bundled fonts registered?");
        QVERIFY2(pWelcome->minimumHeight() >= documentHeight,
                 qPrintable(qsl("the invitation may be shrunk to %1 pixels although its text needs %2, which cuts off its last line").arg(pWelcome->minimumHeight()).arg(documentHeight)));
        const int roomForText = documentHeight + 2 * pWelcome->frameWidth();
        QVERIFY2(pWelcome->maximumHeight() <= roomForText,
                 qPrintable(qsl("the invitation may grow to %1 pixels although its text needs %2, which leaves a blank band under it").arg(pWelcome->maximumHeight()).arg(roomForText)));
        QVERIFY2(pWelcome->verticalScrollBar()->maximum() == 0, qPrintable(qsl("the invitation does not fit: it can be scrolled by %1 pixels").arg(pWelcome->verticalScrollBar()->maximum())));
    }
};

#include "TutorialInvitationLayoutTest.moc"
MUDLET_GROUPED_TEST_MAIN(TutorialInvitationLayoutTest)

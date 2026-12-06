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

#include <QCheckBox>
#include <QLabel>
#include <QMenuBar>
#include <QPushButton>
#include <QtTest/QtTest>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "TFeatureCallout.h"
#include "enums.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

/*
 * A feature callout is a Qt::ToolTip window, which the platforms Mudlet ships
 * on keep above ordinary windows - including the windows of whatever
 * application the player switches to. It therefore has to step aside while
 * Mudlet is not the active application, without that counting as the player
 * having dealt with it.
 *
 * Run with: ctest -R FeatureCalloutTest -V
 */
class FeatureCalloutTest : public QObject
{
    Q_OBJECT

private:
    QByteArray mSavedXdg;
    QTemporaryDir mConfig;
    const QString mFeatureId = qsl("test-callout");
    QWidget* mpWindow = nullptr;
    QCheckBox* mpAnchor = nullptr;

    QString dismissedKey() const { return qsl("whatsNew/%1/dismissed").arg(mFeatureId); }

    QString shownCountKey() const { return qsl("whatsNew/%1/shownCount").arg(mFeatureId); }

    bool dismissed() const { return MudletApp::getQSettings()->value(dismissedKey(), false).toBool(); }

    int shownCount() const { return MudletApp::getQSettings()->value(shownCountKey(), 0).toInt(); }

    QList<TFeatureCallout*> visibleCallouts() const
    {
        QList<TFeatureCallout*> result;
        for (auto* callout : mpWindow->findChildren<TFeatureCallout*>(Qt::FindDirectChildrenOnly)) {
            if (callout->isVisible()) {
                result.append(callout);
            }
        }
        return result;
    }

    int anchorCentre() const { return mpAnchor->mapToGlobal(QPoint(mpAnchor->width() / 2, 0)).x(); }

    // Whichever application state this platform happens to report is not the
    // one these cases are about, so pin it rather than wait on a real one
    TFeatureCallout* shownCallout()
    {
        auto* callout = new TFeatureCallout(mFeatureId, mpAnchor, qsl("Title"), qsl("Body"));
        callout->showAnchored();
        callout->slot_applicationStateChanged(Qt::ApplicationActive);
        return callout;
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }
        QVERIFY(mConfig.isValid());
        // $XDG_CONFIG_HOME/mudlet/profiles is the opt-in that makes setupConfig()
        // adopt it, so this test never writes to the real settings
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfig.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfig.path().toUtf8());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfig.path()));
    }

    void cleanupTestCase()
    {
        delete mudlet::self();
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        MudletApp::getQSettings()->remove(dismissedKey());
        MudletApp::getQSettings()->remove(shownCountKey());
        TFeatureCallout::smSessionShown.clear();
        mpWindow = new QWidget;
        mpWindow->resize(400, 300);
        mpWindow->move(80, 80);
        mpAnchor = new QCheckBox(qsl("Undo the game's own wrapping"), mpWindow);
        mpAnchor->move(40, 120);
        mpWindow->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpWindow));
    }

    // Deletes any callout still open along with the window it is parented to
    void cleanup()
    {
        delete mpWindow;
        mpWindow = nullptr;
        mpAnchor = nullptr;
    }

    void test_stepsAsideWhileAnotherApplicationIsActive()
    {
        auto* callout = shownCallout();
        QVERIFY2(callout->isVisible(), "the callout did not appear while Mudlet was the active application");

        callout->slot_applicationStateChanged(Qt::ApplicationInactive);
        QVERIFY2(!callout->isVisible(), "the callout stayed on screen once Mudlet was no longer the active application");
        QVERIFY2(!callout->testAttribute(Qt::WA_WState_Created), "the callout kept its native window, which on X11 stays on screen however hidden the widget is");
        QVERIFY2(!dismissed(), "switching away from Mudlet was recorded as the player having dealt with the callout");

        callout->slot_applicationStateChanged(Qt::ApplicationActive);
        QVERIFY2(callout->isVisible(), "the callout did not come back when Mudlet became the active application again");
    }

    // The balloon has to appear without anything driving the application state,
    // which is the one thing every other case here has to fake
    void test_appearsWithNobodyDrivingTheApplicationState()
    {
        auto* callout = new TFeatureCallout(mFeatureId, mpAnchor, qsl("Title"), qsl("Body"));
        callout->showAnchored();

        QVERIFY2(QTest::qWaitFor(
                         [callout]() {
                             return callout->isVisible();
                         },
                         3s),
                 "the callout never appeared, so it is waiting for an activation that this platform does not report");
    }

    void test_waitsForActivationWhenRaisedWhileInTheBackground()
    {
        auto* callout = new TFeatureCallout(mFeatureId, mpAnchor, qsl("Title"), qsl("Body"));
        callout->slot_applicationStateChanged(Qt::ApplicationInactive);
        callout->showAnchored();
        QVERIFY2(!callout->isVisible(), "a callout raised while Mudlet was in the background put itself on top of the foreground application");

        callout->slot_applicationStateChanged(Qt::ApplicationActive);
        QVERIFY2(callout->isVisible(), "a callout held back while Mudlet was in the background never appeared");
    }

    void test_reanchorsToAWindowThatMovedWhileHidden()
    {
        auto* callout = shownCallout();
        const int centreBefore = anchorCentre();
        QCOMPARE(callout->x() + callout->width() / 2, centreBefore);

        callout->slot_applicationStateChanged(Qt::ApplicationInactive);
        mpWindow->move(mpWindow->x() + 120, mpWindow->y() + 60);
        QTest::qWait(50ms);
        callout->slot_applicationStateChanged(Qt::ApplicationActive);

        QVERIFY2(anchorCentre() != centreBefore, "the window did not actually move, so nothing was re-anchored");
        QCOMPARE(callout->x() + callout->width() / 2, anchorCentre());
    }

    // A balloon the player keeps ignoring gives up after a set number of
    // appearances, so coming back to Mudlet must not count as one of them
    void test_comingBackDoesNotSpendAnotherAppearance()
    {
        auto* callout = shownCallout();
        QCOMPARE(shownCount(), 1);

        for (int i = 0; i < 3; ++i) {
            callout->slot_applicationStateChanged(Qt::ApplicationInactive);
            callout->slot_applicationStateChanged(Qt::ApplicationActive);
        }

        QVERIFY2(callout->isVisible(), "the callout stopped coming back part way through");
        QCOMPARE(shownCount(), 1);
    }

    void test_anAnchorThatIsNotOnScreenSpendsNothing()
    {
        mpAnchor->hide();

        auto* callout = new TFeatureCallout(mFeatureId, mpAnchor, qsl("Title"), qsl("Body"));
        callout->showAnchored();

        QVERIFY2(!callout->isVisible(), "the callout appeared pointing at an anchor that is not on screen");
        QCOMPARE(shownCount(), 0);
    }

    void test_doesNotComeBackToAnAnchorThatWentAway()
    {
        QPointer<TFeatureCallout> callout = shownCallout();

        callout->slot_applicationStateChanged(Qt::ApplicationInactive);
        mpAnchor->hide();
        if (callout) {
            callout->slot_applicationStateChanged(Qt::ApplicationActive);
        }
        // the balloon closes itself, which is a deferred delete
        QTest::qWait(50ms);

        QVERIFY2(!callout || !callout->isVisible(), "the callout came back pointing at an anchor that is no longer on screen");
        QVERIFY2(!dismissed(), "the anchor going away was recorded as the player having dealt with the callout");
    }

    void test_gotItStillDismissesForGood()
    {
        auto* gotItButton = shownCallout()->findChild<QPushButton*>();
        QVERIFY(gotItButton);
        QTest::mouseClick(gotItButton, Qt::LeftButton);

        QVERIFY2(dismissed(), "clicking \"Got it\" no longer retires the callout");
    }

    void test_aLinkInTheBodyRunsItsActionAndDismisses()
    {
        bool ran = false;
        auto* callout = new TFeatureCallout(mFeatureId, mpAnchor, qsl("Title"), qsl("Turn it on in <a href=\"x\">Settings</a>."), nullptr, [&ran]() {
            ran = true;
        });
        callout->showAnchored();
        callout->slot_applicationStateChanged(Qt::ApplicationActive);
        QLabel* link = nullptr;
        for (auto* label : callout->findChildren<QLabel*>()) {
            if (label->text().contains(qsl("<a "))) {
                link = label;
            }
        }
        QVERIFY(link);
        QVERIFY2(link->textInteractionFlags().testFlag(Qt::LinksAccessibleByMouse), "the link cannot be clicked");
        QVERIFY2(link->textInteractionFlags().testFlag(Qt::LinksAccessibleByKeyboard), "the link is not marked as keyboard accessible");
        QPointer<TFeatureCallout> guard(callout);
        emit link->linkActivated(qsl("x"));

        QVERIFY2(ran, "following the link did not run its action");
        QVERIFY2(dismissed(), "following the link did not retire the callout");
        QTRY_VERIFY2(!guard || !guard->isVisible(), "the callout stayed up after its link was followed");
    }

    void test_pointsAtOneMenuOfAMenuBar()
    {
        auto* menuBar = new QMenuBar(mpWindow);
        menuBar->addMenu(qsl("Games"));
        QAction* optionsMenu = menuBar->addMenu(qsl("Options"))->menuAction();
        menuBar->move(0, 0);
        menuBar->resize(mpWindow->width(), menuBar->sizeHint().height());
        menuBar->show();
        const QRect optionsRect = menuBar->actionGeometry(optionsMenu);
        QVERIFY(!optionsRect.isEmpty());

        auto* callout = new TFeatureCallout(mFeatureId, menuBar, qsl("Title"), qsl("Body"), optionsMenu);
        callout->showAnchored();
        callout->slot_applicationStateChanged(Qt::ApplicationActive);
        QCOMPARE(callout->x() + callout->width() / 2, menuBar->mapToGlobal(QPoint(optionsRect.left() + optionsRect.width() / 2, 0)).x());

        QTest::mousePress(menuBar, Qt::LeftButton, {}, menuBar->actionGeometry(menuBar->actions().constFirst()).center());
        QVERIFY2(!dismissed(), "opening a different menu was taken as the player having found the feature");

        QTest::mousePress(menuBar, Qt::LeftButton, {}, optionsRect.center());
        QVERIFY2(dismissed(), "opening the menu the callout points at did not retire it");
        if (auto* popup = QApplication::activePopupWidget()) {
            popup->close();
        }
    }

    void test_staysAwayWhileItsMenuIsFoldedIntoTheOverflow()
    {
        auto* menuBar = new QMenuBar(mpWindow);
        menuBar->addMenu(qsl("Games"));
        menuBar->addMenu(qsl("Toolbox"));
        QAction* optionsMenu = menuBar->addMenu(qsl("Options"))->menuAction();
        menuBar->resize(menuBar->actionGeometry(menuBar->actions().constFirst()).width() + 30, menuBar->sizeHint().height());
        menuBar->show();
        QVERIFY2(!menuBar->rect().contains(menuBar->actionGeometry(optionsMenu)), "the menu bar is not narrow enough to fold the menu away");

        auto* callout = new TFeatureCallout(mFeatureId, menuBar, qsl("Title"), qsl("Body"), optionsMenu);
        callout->showAnchored();
        callout->slot_applicationStateChanged(Qt::ApplicationActive);

        QVERIFY2(!callout->isVisible(), "the callout pointed at a menu that is folded out of sight");
        QCOMPARE(shownCount(), 0);
    }

    void test_retiresWhenItsMenuFoldsAwayAfterAppearing()
    {
        auto* menuBar = new QMenuBar(mpWindow);
        menuBar->addMenu(qsl("Games"));
        menuBar->addMenu(qsl("Toolbox"));
        QAction* optionsMenu = menuBar->addMenu(qsl("Options"))->menuAction();
        menuBar->resize(mpWindow->width(), menuBar->sizeHint().height());
        menuBar->show();

        auto* callout = new TFeatureCallout(mFeatureId, menuBar, qsl("Title"), qsl("Body"), optionsMenu);
        callout->showAnchored();
        callout->slot_applicationStateChanged(Qt::ApplicationActive);
        QVERIFY(callout->isVisible());

        menuBar->resize(menuBar->actionGeometry(menuBar->actions().constFirst()).width() + 30, menuBar->sizeHint().height());
        QVERIFY2(!menuBar->rect().contains(menuBar->actionGeometry(optionsMenu)), "the menu bar is not narrow enough to fold the menu away");

        QVERIFY2(visibleCallouts().isEmpty(), "the callout kept pointing at a menu folded out of sight");
        QVERIFY(!dismissed());
    }

    void test_offeredAtTwoAnchorsShowsOneBalloon()
    {
        const bool firstLaunch = MudletApp::firstLaunch();
        MudletApp::setFirstLaunch(false);
        auto* menuBar = new QMenuBar(mpWindow);
        QAction* optionsMenu = menuBar->addMenu(qsl("Options"))->menuAction();
        menuBar->resize(mpWindow->width(), menuBar->sizeHint().height());
        menuBar->show();
        mpAnchor->hide();

        TFeatureCallout::maybeShow(mFeatureId, mpAnchor, qsl("Title"), qsl("Body"));
        TFeatureCallout::maybeShow(mFeatureId, menuBar, optionsMenu, qsl("Title"), qsl("Body"));
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return !visibleCallouts().isEmpty();
                         },
                         3s),
                 "neither anchor got a balloon, though the menu bar was on screen");
        QTest::qWait(200ms);
        MudletApp::setFirstLaunch(firstLaunch);

        const QList<TFeatureCallout*> callouts = visibleCallouts();
        QCOMPARE(callouts.size(), 1);
        const QRect optionsRect = menuBar->actionGeometry(optionsMenu);
        QCOMPARE(callouts.constFirst()->x() + callouts.constFirst()->width() / 2, menuBar->mapToGlobal(QPoint(optionsRect.left() + optionsRect.width() / 2, 0)).x());
    }

    void test_bothAnchorsOnScreenStillShowsOneBalloon()
    {
        const QString featureId = qsl("two-anchors-callout");
        MudletApp::getQSettings()->remove(qsl("whatsNew/%1/dismissed").arg(featureId));
        const bool firstLaunch = MudletApp::firstLaunch();
        MudletApp::setFirstLaunch(false);
        auto* menuBar = new QMenuBar(mpWindow);
        QAction* optionsMenu = menuBar->addMenu(qsl("Options"))->menuAction();
        menuBar->resize(mpWindow->width(), menuBar->sizeHint().height());
        menuBar->show();

        TFeatureCallout::maybeShow(featureId, mpAnchor, qsl("Title"), qsl("Body"));
        TFeatureCallout::maybeShow(featureId, menuBar, optionsMenu, qsl("Title"), qsl("Body"));
        QVERIFY2(QTest::qWaitFor(
                         [this]() {
                             return !visibleCallouts().isEmpty();
                         },
                         3s),
                 "neither anchor got a balloon");
        QTest::qWait(200ms);
        MudletApp::setFirstLaunch(firstLaunch);

        QCOMPARE(visibleCallouts().size(), 1);
    }

    void test_reachedBeforeItsDelayShowsNothing()
    {
        const QString featureId = qsl("reached-early-callout");
        MudletApp::getQSettings()->remove(qsl("whatsNew/%1/dismissed").arg(featureId));
        const bool firstLaunch = MudletApp::firstLaunch();
        MudletApp::setFirstLaunch(false);

        TFeatureCallout::maybeShow(featureId, mpAnchor, qsl("Title"), qsl("Body"));
        TFeatureCallout::dismiss(featureId);
        QTest::qWait(1500ms);
        MudletApp::setFirstLaunch(firstLaunch);

        QVERIFY2(visibleCallouts().isEmpty(), "the balloon appeared after the player had already reached the feature");
    }

    void test_reachingTheFeatureElsewhereRetiresOnlyItsOwnCallout()
    {
        QPointer<TFeatureCallout> callout = shownCallout();
        QPointer<TFeatureCallout> otherCallout = new TFeatureCallout(qsl("other-callout"), mpAnchor, qsl("Title"), qsl("Body"));
        otherCallout->showAnchored();
        otherCallout->slot_applicationStateChanged(Qt::ApplicationActive);

        TFeatureCallout::dismiss(mFeatureId);
        QTest::qWait(50ms);

        QVERIFY2(dismissed(), "reaching the feature without using the callout did not retire it");
        QVERIFY2(!callout || !callout->isVisible(), "the callout stayed on screen after the player reached the feature another way");
        QVERIFY2(otherCallout && otherCallout->isVisible(), "dismissing one feature also took down the callout for another");
        QVERIFY(!MudletApp::getQSettings()->value(qsl("whatsNew/other-callout/dismissed"), false).toBool());
    }
};

#include "FeatureCalloutTest.moc"
MUDLET_GROUPED_TEST_MAIN(FeatureCalloutTest)

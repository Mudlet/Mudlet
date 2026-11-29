/***************************************************************************
 *   Copyright (C) 2026 by Michael Conley - sousesider@gmail.com           *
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
 * What a screen reader is told about a script's label: its role, its name and
 * its press action. The role and press action are not reachable from Lua, so
 * they are asked of the label's accessible interface directly.
 *
 * Run with: ctest -R LabelAccessibleInterfaceTest -V
 */

#include <QAccessible>
#include <QFile>
#include <QImage>
#include <QSignalSpy>
#include <QtTest/QtTest>
#include <chrono>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "TAccessibleLabel.h"
#include "TCommandLine.h"
#include "TLabel.h"
#include "TLuaInterpreter.h"
#include "TCaretNavigation.h"
#include "TTextEdit.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// Before Qt 6.10, QAccessible::setActive() only told activation observers and left the
// platform inactive, so with no screen reader isActive() stays false and TLabel rightly
// announces nothing; Qt 6.10 made it activate the platform accessibility
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
#define SKIP_UNLESS_ACCESSIBILITY_ACTIVE()                                                                                                                                                             \
    if (!QAccessible::isActive()) {                                                                                                                                                                    \
        QSKIP("before Qt 6.10, QAccessible::setActive(true) does not make isActive() true without a screen reader");                                                                                   \
    }
#else
#define SKIP_UNLESS_ACCESSIBILITY_ACTIVE()
#endif

// Unnamed namespace: other tests in the same grouped binary have a PaintCounter of their own
namespace {
class PaintCounter : public QObject
{
public:
    int mCount = 0;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Paint) {
            ++mCount;
        }
        return QObject::eventFilter(watched, event);
    }
};
} // namespace

class LabelAccessibleInterfaceTest : public QObject
{
    Q_OBJECT

private:
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("LabelAccessibleInterface-Test-Host");
    QString mPort;
    const QString mLocalhost = qsl("localhost");
    const QString mLabelName = qsl("accessibleLabel");
    // a configuration directory of its own, so the profile this opens is never
    // one of the developer's
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdgConfigHome;

    TLabel* label() const { return mpHost->mainConsoleView()->labelWidget(mLabelName); }

    QAccessibleInterface* accessible() const { return QAccessible::queryAccessibleInterface(label()); }

    bool runLua(const QString& script) const { return mpHost->getLuaInterpreter()->compileAndExecuteScript(script); }

    bool luaHolds(const QString& condition) const { return runLua(qsl("assert(%1)").arg(condition)); }

    inline static QList<QAccessible::Event> smEvents;
    inline static QList<std::pair<QString, QAccessible::AnnouncementPoliteness>> smAnnouncements;
    // What a screen reader asking at once would hear as the new name
    inline static QStringList smNamesAtNameChange;
    inline static QObject* smWatched = nullptr;

    static void recordEvent(QAccessibleEvent* event)
    {
        if (event->object() != smWatched) {
            return;
        }
        smEvents.append(event->type());
        if (event->type() == QAccessible::NameChanged) {
            QAccessibleInterface* pInterface = event->accessibleInterface();
            smNamesAtNameChange.append(pInterface ? pInterface->text(QAccessible::Name) : QString());
        }
        if (event->type() == QAccessible::Announcement) {
            const auto* announcement = static_cast<QAccessibleAnnouncementEvent*>(event);
            smAnnouncements.append({announcement->message(), announcement->politeness()});
        }
    }

    // Qt only hands events to the handler while accessibility is active, which no screen reader makes it here
    void listenTo(QObject* object)
    {
        smEvents.clear();
        smAnnouncements.clear();
        smNamesAtNameChange.clear();
        smWatched = object;
        QAccessible::installUpdateHandler(recordEvent);
        QAccessible::setActive(true);
    }

    void stopListening()
    {
        QAccessible::setActive(false);
        QAccessible::installUpdateHandler(nullptr);
        smWatched = nullptr;
    }

private slots:
    void initTestCase()
    {
        QAccessible::installFactory(TAccessibleLabel::labelFactory);

        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - cannot redirect the config dir for this test");
        }
        QVERIFY(mConfigDir.isValid());
        // setupConfig() only adopts $XDG_CONFIG_HOME once the profiles
        // directory under it is there to be adopted
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdgConfigHome = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        QVERIFY2(mpServer->serverPort() != 0, "the telnet stub did not start listening");
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        MudletApp::getQSettings()->setValue(qsl("uiTourShown"), true);
        MudletApp::getQSettings()->sync();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        const QString path = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
        QDir(path).removeRecursively();

        QTimer::singleShot(0ms, qApp, [this]() {
            mudlet::self()->startAutoLogin({});
            QTest::qWait(100ms);
            QTest::mouseClick(mudlet::self()->mpConnectionDialog->new_profile_button, Qt::LeftButton);
            QTest::qWait(100ms);
            QTest::keyClicks(QApplication::focusWidget(), mHostname);
            QTest::qWait(100ms);
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
            QTest::qWait(100ms);
            QTest::keyClicks(QApplication::focusWidget(), mLocalhost);
            QTest::qWait(100ms);
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
            QTest::qWait(100ms);
            QTest::keyClicks(QApplication::focusWidget(), mPort);
            QTest::qWait(100ms);
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        });

        QSignalSpy spy(mudlet::self(), &mudlet::signal_profileLoaded);
        // A ceiling, not a delay: it returns as soon as the profile loads
        if (!spy.wait(10s)) {
            QFAIL("Profile took too long to load.");
        }
        mpHost = mudlet::self()->getActiveHost();
        if (!mpHost) {
            QFAIL("No active host available for the test.");
        }

        auto [created, createMessage] = mpHost->createLabel(qsl("main"), mLabelName, 10, 10, 200, 40, true, false);
        QVERIFY2(created, qPrintable(createMessage));
        QVERIFY(label());
    }

    void cleanupTestCase()
    {
        if (mpHost && mpHost->mainConsoleView()) {
            mpHost->deleteLabel(mLabelName);
        }
        delete mpServer;
        mpServer = nullptr;
        mpHost = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            const QString path = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
            QDir(path).removeRecursively();
            delete mudlet::self();
        }
        if (mSavedXdgConfigHome.isEmpty()) {
            qunsetenv("XDG_CONFIG_HOME");
        } else {
            qputenv("XDG_CONFIG_HOME", mSavedXdgConfigHome);
        }
    }

    void init()
    {
        QVERIFY(runLua(
                qsl("setConfig('accessibleLabels', false); setLabelClickCallback('%1', nil); setLabelReleaseCallback('%1', nil); setLabelAccessibleName('%1', ''); setLabelAccessibleRole('%1', ''); "
                    "setLabelLiveRegion('%1', 'off'); clearLabelAccessibleValue('%1'); disableClickthrough('%1'); resetBackgroundImage('%1'); resetLabelToolTip('%1'); "
                    "echo('%1', 'plain'); accessibleLabelClicks = nil; accessibleLabelReleased = nil; accessibleLinkHit = nil")
                        .arg(mLabelName)));
    }

    void test_aLabelIsStaticTextUntilItHasAClickCallback()
    {
        QAccessibleInterface* pInterface = accessible();
        QVERIFY2(pInterface, "the label has no accessible interface - is TAccessibleLabel's factory installed?");
        QCOMPARE(pInterface->role(), QAccessible::StaticText);
        QVERIFY2(!pInterface->actionInterface() || !pInterface->actionInterface()->actionNames().contains(QAccessibleActionInterface::pressAction()), "a label nobody can click offers a press action");

        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() end)").arg(mLabelName)));
        QCOMPARE(pInterface->role(), QAccessible::Button);
        QVERIFY(pInterface->actionInterface());
        QVERIFY(pInterface->actionInterface()->actionNames().contains(QAccessibleActionInterface::pressAction()));

        QVERIFY(runLua(qsl("setLabelClickCallback('%1', nil)").arg(mLabelName)));
        QCOMPARE(pInterface->role(), QAccessible::StaticText);
    }

    // A mouse user can work a label with only a release callback, so a screen reader user can too
    void test_aReleaseCallbackAloneMakesAButton()
    {
        QVERIFY(runLua(qsl("setLabelReleaseCallback('%1', function() accessibleLabelReleased = true end)").arg(mLabelName)));
        QCOMPARE(accessible()->role(), QAccessible::Button);
        accessible()->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QVERIFY(luaHolds(qsl("accessibleLabelReleased")));
    }

    // A drag handle has a click callback but is no button, so its script says so
    void test_aScriptSetRoleOverridesTheCallbacks()
    {
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() accessibleLabelClicks = 1 end)").arg(mLabelName)));
        QVERIFY(runLua(qsl("assert(setLabelAccessibleRole('%1', 'text'))").arg(mLabelName)));
        QCOMPARE(accessible()->role(), QAccessible::StaticText);
        accessible()->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QVERIFY(luaHolds(qsl("accessibleLabelClicks == nil")));
    }

    void test_aLabelWithNoTextIsNamedByItsToolTip()
    {
        QVERIFY(runLua(qsl("echo('%1', ''); setLabelToolTip('%1', '<b>Open</b> the map')").arg(mLabelName)));
        QCOMPARE(accessible()->text(QAccessible::Name), qsl("Open the map"));
        QVERIFY2(accessible()->text(QAccessible::Description).isEmpty(), "the tooltip is read twice, as the name and as the description");

        // an inline image is text to Qt, one object replacement character, but nothing to read
        QVERIFY(runLua(qsl("echo('%1', '<img src=\"nowhere.png\">'); setLabelToolTip('%1', 'Open the map')").arg(mLabelName)));
        QCOMPARE(accessible()->text(QAccessible::Name), qsl("Open the map"));
        QVERIFY(runLua(qsl("echo('%1', '')").arg(mLabelName)));

        // Qt shows this one as it is written, tags and all
        QVERIFY(runLua(qsl("setLabelToolTip('%1', 'Add one for <name> & more')").arg(mLabelName)));
        QCOMPARE(accessible()->text(QAccessible::Name), qsl("Add one for <name> & more"));

        QVERIFY(runLua(qsl("echo('%1', 'Map')").arg(mLabelName)));
        QCOMPARE(accessible()->text(QAccessible::Description), qsl("Add one for <name> & more"));
        QVERIFY(runLua(qsl("resetLabelToolTip('%1')").arg(mLabelName)));
    }

    // Adjustable.Container titles its bar "&nbsp;&nbsp;Title"; the markup and entities are read as what they show
    void test_theNameIsTheTextAsItIsShown()
    {
        QVERIFY(runLua(qsl("echo('%1', '&nbsp;&nbsp;<b>Map</b> &amp; <i>Exits</i> &lt;3&gt;')").arg(mLabelName)));
        QCOMPARE(accessible()->text(QAccessible::Name), qsl("Map & Exits <3>"));
        QVERIFY(luaHolds(qsl("getLabelAccessibleName('%1') == 'Map & Exits <3>'").arg(mLabelName)));
    }

    // An image or icon shows no text, so its author has to name it
    void test_anAuthoredNameIsUsedUntilItIsCleared()
    {
        QVERIFY(runLua(qsl("echo('%1', '<img src=\"nowhere.png\">')").arg(mLabelName)));
        QVERIFY(runLua(qsl("assert(setLabelAccessibleName('%1', 'Open the map'))").arg(mLabelName)));
        QCOMPARE(accessible()->text(QAccessible::Name), qsl("Open the map"));
        QVERIFY(luaHolds(qsl("getLabelAccessibleName('%1') == 'Open the map'").arg(mLabelName)));

        QVERIFY(runLua(qsl("echo('%1', 'Map')").arg(mLabelName)));
        QCOMPARE(accessible()->text(QAccessible::Name), qsl("Open the map"));

        QVERIFY(runLua(qsl("setLabelAccessibleName('%1', '')").arg(mLabelName)));
        QCOMPARE(accessible()->text(QAccessible::Name), qsl("Map"));
    }

    // A screen reader's press is the left click a mouse would make, so a Geyser handler reading event.button still works
    void test_aPressRunsTheClickCallbackAsALeftClick()
    {
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function(event) accessibleLabelClicks = (accessibleLabelClicks or 0) + 1; accessibleLabelButton = event.button end)").arg(mLabelName)));
        accessible()->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QVERIFY(luaHolds(qsl("accessibleLabelClicks == 1")));
        QVERIFY(luaHolds(qsl("accessibleLabelButton == 'LeftButton'")));
    }

    // Off by default: a button joining the Tab order changes how existing packages behave
    void test_aButtonTakesTabFocusOnlyWhileAccessibleLabelsIsOn()
    {
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() end)").arg(mLabelName)));
        QCOMPARE(label()->focusPolicy(), Qt::NoFocus);

        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true)")));
        QCOMPARE(label()->focusPolicy(), Qt::TabFocus);

        QVERIFY(runLua(qsl("setLabelAccessibleRole('%1', 'text')").arg(mLabelName)));
        QCOMPARE(label()->focusPolicy(), Qt::NoFocus);
        QVERIFY(runLua(qsl("setLabelAccessibleRole('%1', '')").arg(mLabelName)));
        QCOMPARE(label()->focusPolicy(), Qt::TabFocus);

        QVERIFY(runLua(qsl("setLabelClickCallback('%1', nil)").arg(mLabelName)));
        QCOMPARE(label()->focusPolicy(), Qt::NoFocus);

        QVERIFY(runLua(qsl("setLabelReleaseCallback('%1', function() end)").arg(mLabelName)));
        QCOMPARE(label()->focusPolicy(), Qt::TabFocus);
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', false)")));
        QCOMPARE(label()->focusPolicy(), Qt::NoFocus);
    }

    void test_aButtonCreatedWhileAccessibleLabelsIsOnTakesTabFocus()
    {
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true)")));
        const QString later = qsl("accessibleLabelLater");
        auto [created, createMessage] = mpHost->createLabel(qsl("main"), later, 10, 110, 200, 40, true, false);
        QVERIFY2(created, qPrintable(createMessage));
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() end)").arg(later)));
        QCOMPARE(mpHost->mainConsoleView()->labelWidget(later)->focusPolicy(), Qt::TabFocus);
        mpHost->deleteLabel(later);
    }

    // QLabel gives a label with a link focus of its own, for reaching the link
    void test_aLabelWithALinkKeepsItsFocus()
    {
        QVERIFY(runLua(qsl("echo('%1', '<a href=\"send:look\">look</a>')").arg(mLabelName)));
        QCOMPARE(label()->focusPolicy(), Qt::StrongFocus);
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true); setConfig('accessibleLabels', false)")));
        QCOMPARE(label()->focusPolicy(), Qt::StrongFocus);
    }

    void test_spaceAndEnterPressAFocusedButton()
    {
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function(event) accessibleLabelClicks = (accessibleLabelClicks or 0) + 1; accessibleLabelButton = event.button end)").arg(mLabelName)));
        QTest::keyClick(label(), Qt::Key_Space);
        QVERIFY2(luaHolds(qsl("accessibleLabelClicks == nil")), "Space pressed a button with accessibleLabels off");

        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true)")));
        QTest::keyClick(label(), Qt::Key_Space);
        QTest::keyClick(label(), Qt::Key_Return);
        QTest::keyClick(label(), Qt::Key_Enter, Qt::KeypadModifier);
        QVERIFY(luaHolds(qsl("accessibleLabelClicks == 3")));
        QVERIFY(luaHolds(qsl("accessibleLabelButton == 'LeftButton'")));

        QTest::keyClick(label(), Qt::Key_Space, Qt::ControlModifier);
        QVERIFY2(luaHolds(qsl("accessibleLabelClicks == 3")), "Ctrl+Space pressed the button");
    }

private:
    // Through the keys a player has, sent to the window as a real key press is, so the command line taking
    // Tab for completion and caret mode holding the keyboard both stay in the way
    void key(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) { QTest::keyClick(mudlet::self()->windowHandle(), key, modifiers); }

    TTextEdit* pane() const { return mpHost->mainConsoleView()->mUpperPane; }

    qsizetype lineHolding(const QString& text) const { return mpHost->mainConsoleView()->buffer.lineBuffer.indexOf(text); }

    const QString mLowerName = qsl("aaaAccessibleLower");

    TLabel* lower() const { return mpHost->mainConsoleView()->labelWidget(mLowerName); }

    // Two links in the game text above where caret mode starts, the label as a button, and a second button lower
    // down whose name sorts first, so only the order on screen puts the label first
    bool setUpLinksAndButtons()
    {
        auto [created, createMessage] = mpHost->createLabel(qsl("main"), mLowerName, 10, 110, 200, 40, true, false);
        if (!created) {
            qWarning() << createMessage;
            return false;
        }
        if (!runLua(qsl("clearWindow(); echo('top\\n'); echoLink('LINKONE', '', 'the first link'); echo('\\n'); "
                        "echoLink('LINKTWO', '', 'the second link'); echo('\\nbottom\\n'); "
                        "setConfig('accessibleLabels', true); setLabelClickCallback('%1', function() end); setLabelClickCallback('%2', function() end)")
                            .arg(mLabelName, mLowerName))) {
            return false;
        }
        mudlet::self()->show();
        mudlet::self()->activateWindow();
        if (!QTest::qWaitFor(
                    []() {
                        return QApplication::activeWindow() == mudlet::self();
                    },
                    5000)) {
            qWarning() << "the main window never became active";
            return false;
        }
        mpHost->setCaretEnabled(true);
        return QTest::qWaitFor(
                [this]() {
                    return QApplication::focusWidget() == pane();
                },
                1000);
    }

    void tearDownLinksAndButtons()
    {
        if (mpHost->caretEnabled()) {
            mpHost->setCaretEnabled(false);
        }
        mpHost->mainConsoleView()->forgetCaretOrigin();
        mpHost->mCaretShortcut = Host::CaretShortcut::None;
        mpHost->deleteLabel(mLowerName);
        runLua(qsl("clearWindow()"));
    }

    // a window that has just been shown or activated goes on painting for a while
    static bool settlePaints(const PaintCounter& counter)
    {
        int seen = -1;
        for (int wait = 0; wait < 25; ++wait) {
            if (seen == counter.mCount) {
                return true;
            }
            seen = counter.mCount;
            QTest::qWait(200ms);
        }
        return false;
    }

private slots:
    // A gauge sets its text label on every prompt, mostly to what it already says, and repainting a
    // translucent label redraws everything under it as well
    void test_anUnfocusedLabelGivenTheTextItHasIsNotRepainted()
    {
        mudlet::self()->show();
        QTRY_VERIFY(label()->isVisible());
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true); setLabelClickCallback('%1', function() end); echo('%1', 'steady')").arg(mLabelName)));
        PaintCounter counter;
        label()->installEventFilter(&counter);
        QTRY_VERIFY2(counter.mCount > 0, "the label was never painted, so no paint count below means anything");
        QVERIFY2(settlePaints(counter), "the label never stopped being repainted, so no paint count below means anything");

        counter.mCount = 0;
        for (int prompt = 0; prompt < 10; ++prompt) {
            QVERIFY(runLua(qsl("echo('%1', 'steady')").arg(mLabelName)));
            QTest::qWait(20ms);
        }
        // the window may repaint the label for reasons of its own while this runs, but not on every prompt
        QVERIFY2(counter.mCount < 5, qPrintable(qsl("the label was repainted %1 times for being given its own text 10 times").arg(counter.mCount)));

        counter.mCount = 0;
        QVERIFY(runLua(qsl("echo('%1', 'changed')").arg(mLabelName)));
        QTRY_VERIFY2(counter.mCount > 0, "new text was not painted");
    }

    // the outline a focused button is drawn with has to go when it stops being one but keeps the focus
    void test_aFocusedLabelThatStopsBeingAButtonLosesItsOutline()
    {
        auto restore = qScopeGuard([this]() {
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        mpHost->setCaretEnabled(false);
        QVERIFY(runLua(qsl("echo('%1', '<a href=\"send:look\">look</a>')").arg(mLabelName)));
        label()->setFocus(Qt::TabFocusReason);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        PaintCounter counter;
        label()->installEventFilter(&counter);
        QVERIFY2(settlePaints(counter), "the label never stopped being repainted, so no paint count below means anything");

        counter.mCount = 0;
        QVERIFY(runLua(qsl("setLabelAccessibleRole('%1', 'text')").arg(mLabelName)));
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        QTRY_VERIFY2(counter.mCount > 0, "the label kept the outline of a button it no longer is");
    }

    // Caret mode starts below the links, so Tab goes on to the buttons, then round to the first link, the second,
    // and the buttons again; Shift+Tab goes the other way
    void test_tabCyclesThroughTheLinksAndTheButtons()
    {
        auto restore = qScopeGuard([this]() {
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        const QString lower = mLowerName;
        QWidget* pLower = mpHost->mainConsoleView()->labelWidget(lower);
        QTRY_COMPARE(QApplication::focusWidget(), pane());
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), pLower);
        key(Qt::Key_Tab);
        QTRY_VERIFY2(mpHost->caretEnabled(), "leaving the last button did not go back to the main window");
        QTRY_COMPARE(QApplication::focusWidget(), pane());
        QCOMPARE(pane()->mpCaret->mCaretLine, lineHolding(qsl("LINKONE")));
        key(Qt::Key_Tab);
        QCOMPARE(pane()->mpCaret->mCaretLine, lineHolding(qsl("LINKTWO")));
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));

        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(QApplication::focusWidget(), pane());
        QCOMPARE(pane()->mpCaret->mCaretLine, lineHolding(qsl("LINKTWO")));
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(pane()->mpCaret->mCaretLine, lineHolding(qsl("LINKONE")));
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(QApplication::focusWidget(), pLower);
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
    }

    void test_withNoButtonsTheLinksWrapAsBefore()
    {
        auto restore = qScopeGuard([this]() {
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        const QString lower = mLowerName;
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', false)")));
        QTRY_COMPARE(QApplication::focusWidget(), pane());

        key(Qt::Key_Tab);
        QCOMPARE(pane()->mpCaret->mCaretLine, lineHolding(qsl("LINKONE")));
        key(Qt::Key_Tab);
        QCOMPARE(pane()->mpCaret->mCaretLine, lineHolding(qsl("LINKTWO")));
        key(Qt::Key_Tab);
        QCOMPARE(pane()->mpCaret->mCaretLine, lineHolding(qsl("LINKONE")));
        QCOMPARE(QApplication::focusWidget(), pane());
    }

    // With Tab as the caret shortcut, Tab leaves caret mode, so Ctrl+] and Ctrl+[ are the way to the buttons
    void test_ctrlBracketsReachTheButtonsWhenTabTogglesCaretMode()
    {
        auto restore = qScopeGuard([this]() {
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        const QString lower = mLowerName;
        mpHost->mCaretShortcut = Host::CaretShortcut::Tab;
        QTRY_COMPARE(QApplication::focusWidget(), pane());

        key(Qt::Key_BracketRight, Qt::ControlModifier);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        mpHost->setCaretEnabled(true);
        QTRY_COMPARE(QApplication::focusWidget(), pane());
        // backwards from the bottom, the links come first
        key(Qt::Key_BracketLeft, Qt::ControlModifier);
        QCOMPARE(pane()->mpCaret->mCaretLine, lineHolding(qsl("LINKTWO")));
        key(Qt::Key_BracketLeft, Qt::ControlModifier);
        key(Qt::Key_BracketLeft, Qt::ControlModifier);
        QTRY_COMPARE(QApplication::focusWidget(), mpHost->mainConsoleView()->labelWidget(lower));

        mpHost->setCaretEnabled(true);
        QTRY_COMPARE(QApplication::focusWidget(), pane());
        key(Qt::Key_Tab);
        QTRY_VERIFY2(!mpHost->caretEnabled(), "Tab as the caret shortcut no longer leaves caret mode");
    }

    void test_typingOnAButtonCarriesOnInTheCommandLine()
    {
        auto restore = qScopeGuard([this]() {
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        const QString lower = mLowerName;
        TCommandLine* pCommandLine = mpHost->mainConsoleView()->mpCommandLine;
        pCommandLine->clear();
        QTRY_COMPARE(QApplication::focusWidget(), pane());
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));

        QTest::keyClick(mudlet::self()->windowHandle(), 'n');
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pCommandLine));
        QCOMPARE(pCommandLine->toPlainText(), qsl("n"));
        pCommandLine->clear();
    }

    // A close button deletes its own label; the focus has to go somewhere the player can still use
    void test_aFocusedButtonThatGoesOrStopsBeingOneHandsTheFocusOn()
    {
        const QString lower = mLowerName;
        const QString third = qsl("accessibleLabelThird");
        auto restore = qScopeGuard([this, third]() {
            mpHost->deleteLabel(third);
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        auto [created, createMessage] = mpHost->createLabel(qsl("main"), third, 10, 160, 200, 40, true, false);
        QVERIFY2(created, qPrintable(createMessage));
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() end)").arg(third)));
        QTRY_COMPARE(QApplication::focusWidget(), pane());
        key(Qt::Key_Tab);
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), mpHost->mainConsoleView()->labelWidget(lower));

        QVERIFY(runLua(qsl("setLabelClickCallback('%1', nil)").arg(lower)));
        QTRY_COMPARE(QApplication::focusWidget(), mpHost->mainConsoleView()->labelWidget(third));

        QVERIFY(runLua(qsl("deleteLabel('%1')").arg(third)));
        QTRY_VERIFY2(mpHost->caretEnabled(), "deleting the last button did not hand the focus back to the main window");
        QTRY_COMPARE(QApplication::focusWidget(), pane());
    }

    // A screen reader keeps hold of what it was last told has the focus
    void test_theHandOffDoesNotAnnounceTheCommandLine()
    {
        auto restore = qScopeGuard([this]() {
            stopListening();
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        QTRY_COMPARE(QApplication::focusWidget(), pane());
        TCommandLine* pCommandLine = mpHost->mainConsoleView()->mpCommandLine;
        listenTo(pCommandLine->focusProxy() ? pCommandLine->focusProxy() : pCommandLine);
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        QVERIFY2(!smEvents.contains(QAccessible::Focus), "the command line was announced as focused as the button took the focus");
    }

    // Arriving on a button, Return presses it; Tab then steps through its own links, which Return and Space open,
    // before the next button
    void test_aButtonsOwnLinksComeFirst()
    {
        auto restore = qScopeGuard([this]() {
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        QVERIFY(runLua(qsl("echo('%1', '<a href=\"accessibleLinkNorth = true\">north</a> <a href=\"accessibleLinkSouth = true\">south</a>'); "
                           "setLabelClickCallback('%1', function() accessibleButtonPressed = true end)")
                               .arg(mLabelName)));

        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        QVERIFY(!label()->hasSelectedText());
        key(Qt::Key_Return);
        QVERIFY2(luaHolds(qsl("accessibleButtonPressed")), "Return did not press a button that carries links");

        key(Qt::Key_Tab);
        QCOMPARE(label()->selectedText(), qsl("north"));
        key(Qt::Key_Return);
        QVERIFY2(luaHolds(qsl("accessibleLinkNorth")), "Return did not open the focused link");
        key(Qt::Key_Tab);
        QCOMPARE(label()->selectedText(), qsl("south"));
        key(Qt::Key_Space);
        QVERIFY2(luaHolds(qsl("accessibleLinkSouth")), "Space did not open the focused link");
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));

        // the window losing the focus and getting it back leaves QLabel's link focused
        QFocusEvent away(QEvent::FocusOut, Qt::ActiveWindowFocusReason);
        QApplication::sendEvent(label(), &away);
        QFocusEvent back(QEvent::FocusIn, Qt::ActiveWindowFocusReason);
        QApplication::sendEvent(label(), &back);
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(lower()));

        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(label()->selectedText(), qsl("south"));
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(label()->selectedText(), qsl("north"));
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(QApplication::focusWidget(), pane());
    }

    // With nothing to press, the stop is its first link going forwards and its last going back
    void test_aLabelWithOnlyLinksIsATabStop()
    {
        auto restore = qScopeGuard([this]() {
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', nil); echo('%1', '<a href=\"accessibleLinkNorth = true\">north</a> <a href=\"accessibleLinkSouth = true\">south</a>')").arg(mLabelName)));

        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        QCOMPARE(label()->selectedText(), qsl("north"));
        key(Qt::Key_Tab);
        QCOMPARE(label()->selectedText(), qsl("south"));
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(lower()));
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        QCOMPARE(label()->selectedText(), qsl("south"));

        QVERIFY(runLua(qsl("echo('%1', '<a href=\"accessibleLinkOnly = true\">only</a>')").arg(mLabelName)));
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(lower()));
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        QCOMPARE(label()->selectedText(), qsl("only"));
        key(Qt::Key_Return);
        QVERIFY2(luaHolds(qsl("accessibleLinkOnly")), "Return did not open a label's only link");
    }

    // Most game text has no links, so caret mode's Tab goes straight on to the buttons and comes back to the main window
    void test_withNoLinksInTheTextTabGoesStraightToTheButtons()
    {
        auto restore = qScopeGuard([this]() {
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        QVERIFY(runLua(qsl("clearWindow(); echo('plain\\n')")));

        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(lower()));
        key(Qt::Key_Tab);
        QTRY_VERIFY(mpHost->caretEnabled());
        QTRY_COMPARE(QApplication::focusWidget(), pane());
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
    }

    // Qt asks a widget being hidden with the focus to pass it on, which a label with links must not take as a step
    void test_hidingAFocusedLabelHandsTheFocusOn()
    {
        auto restore = qScopeGuard([this]() {
            runLua(qsl("showWindow('%1')").arg(mLabelName));
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        QVERIFY(runLua(qsl("echo('%1', '<a href=\"accessibleNoop = 1\">north</a> <a href=\"accessibleNoop = 2\">south</a> <a href=\"accessibleNoop = 3\">west</a>')").arg(mLabelName)));
        key(Qt::Key_Tab);
        key(Qt::Key_Tab);
        QCOMPARE(label()->selectedText(), qsl("north"));

        QVERIFY(runLua(qsl("hideWindow('%1')").arg(mLabelName)));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(lower()));
    }

    // Labels at the same corner, as a Geyser gauge's are, read neither before nor after each other
    void test_buttonsAtTheSameCornerAreEachReached()
    {
        const QString twin = qsl("accessibleLabelTwin");
        auto restore = qScopeGuard([this, twin]() {
            mpHost->deleteLabel(twin);
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        auto [created, createMessage] = mpHost->createLabel(qsl("main"), twin, 10, 110, 200, 40, true, false);
        QVERIFY2(created, qPrintable(createMessage));
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() end)").arg(twin)));
        const QList<QWidget*> pair{lower(), mpHost->mainConsoleView()->labelWidget(twin)};

        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        key(Qt::Key_Tab);
        QTRY_VERIFY(pair.contains(QApplication::focusWidget()));
        QWidget* pFirst = QApplication::focusWidget();
        key(Qt::Key_Tab);
        QTRY_VERIFY(pair.contains(QApplication::focusWidget()) && QApplication::focusWidget() != pFirst);
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(QApplication::focusWidget(), pFirst);
    }

    // Held, or with a modifier, Space is neither a press nor typing
    void test_spaceOnAButtonStaysThere()
    {
        auto restore = qScopeGuard([this]() {
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        TCommandLine* pCommandLine = mpHost->mainConsoleView()->mpCommandLine;
        pCommandLine->clear();
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        key(Qt::Key_Space, Qt::ShiftModifier);
        QTest::qWait(20ms);
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        QVERIFY(pCommandLine->toPlainText().isEmpty());
    }

    void test_theCaretShortcutAndKeybindingsWorkFromAButton()
    {
        auto restore = qScopeGuard([this]() {
            runLua(qsl("killKey(accessibleF5Key)"));
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        QVERIFY(runLua(qsl("accessibleF5Key = tempKey(mudlet.key.F5, [[accessibleF5 = true]])")));
        mpHost->mCaretShortcut = Host::CaretShortcut::F6;

        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        key(Qt::Key_F5);
        QTRY_VERIFY2(luaHolds(qsl("accessibleF5")), "a keybinding did not run from a focused button");

        mpHost->setCaretEnabled(true);
        QTRY_COMPARE(QApplication::focusWidget(), pane());
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        key(Qt::Key_F6);
        QTRY_VERIFY(mpHost->caretEnabled());
        QTRY_COMPARE(QApplication::focusWidget(), pane());
    }

    // macOS sends Ctrl+Tab only as a possible shortcut, with no key press after it, and a QWidget would take the
    // press that stands in for it to step the focus to the next button
    void test_ctrlTabFromAButtonTurnsCaretModeOnOnMacOS()
    {
#if !defined(Q_OS_MACOS)
        QSKIP("only macOS delivers Ctrl+Tab without a key press");
#else
        auto restore = qScopeGuard([this]() {
            mpHost->mCaretShortcut = Host::CaretShortcut::None;
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        mpHost->mCaretShortcut = Host::CaretShortcut::CtrlTab;

        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        // As QNSView sends it: the native Tab key code, then nothing if the override is claimed
        QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_Tab, Qt::MetaModifier, 0, 0x30, 0, qsl("\t"));
        override.ignore();
        QApplication::sendEvent(label(), &override);
        QVERIFY(override.isAccepted());
        QTRY_VERIFY2(mpHost->caretEnabled(), "Ctrl+Tab from a focused button did not turn caret mode on");
        QTRY_COMPARE(QApplication::focusWidget(), pane());
#endif
    }

    // A keybinding pressed on a button sends the keyboard to the command line, which goes on reclaiming it for a
    // moment afterwards; the caret shortcut pressed straight after has to keep it
    void test_theCaretShortcutRightAfterAKeybindingStays()
    {
        auto restore = qScopeGuard([this]() {
            runLua(qsl("killKey(accessibleF5Key)"));
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        QVERIFY(runLua(qsl("accessibleF5Key = tempKey(mudlet.key.F5, [[accessibleF5 = true]])")));
        mpHost->mCaretShortcut = Host::CaretShortcut::F6;

        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        key(Qt::Key_F5);
        QVERIFY(luaHolds(qsl("accessibleF5")));
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(mpHost->mainConsoleView()->mpCommandLine));
        key(Qt::Key_F6);
        QVERIFY(mpHost->caretEnabled());
        QTest::qWait(100ms);
        QVERIFY2(mpHost->caretEnabled(), "the command line took the keyboard back out of caret mode");
        QCOMPARE(QApplication::focusWidget(), pane());
    }

    // A busy main thread handles both key presses before the keybinding's hand-off to the command line runs
    void test_theCaretShortcutAheadOfAKeybindingsHandOffStays()
    {
        auto restore = qScopeGuard([this]() {
            runLua(qsl("killKey(accessibleF5Key)"));
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        QVERIFY(runLua(qsl("accessibleF5Key = tempKey(mudlet.key.F5, [[accessibleF5 = true]])")));
        mpHost->mCaretShortcut = Host::CaretShortcut::F6;

        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(label()));
        QCoreApplication::postEvent(label(), new QKeyEvent(QEvent::KeyPress, Qt::Key_F5, Qt::NoModifier));
        QCoreApplication::postEvent(label(), new QKeyEvent(QEvent::KeyPress, Qt::Key_F6, Qt::NoModifier));
        QTest::qWait(100ms);
        QVERIFY(luaHolds(qsl("accessibleF5")));
        QVERIFY2(mpHost->caretEnabled(), "the keybinding's hand-off took the keyboard back out of caret mode");
        QCOMPARE(QApplication::focusWidget(), pane());
    }

    // Without caret mode to go back to, the way out of the buttons is the command line
    void test_leavingTheButtonsWithoutCaretModeGoesToTheCommandLine()
    {
        auto restore = qScopeGuard([this]() {
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        mpHost->setCaretEnabled(false);
        TCommandLine* pCommandLine = mpHost->mainConsoleView()->mpCommandLine;
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pCommandLine));
        lower()->setFocus(Qt::OtherFocusReason);
        key(Qt::Key_Tab);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pCommandLine));
        QVERIFY(!mpHost->caretEnabled());
    }

    // Destroyed with a scroll box, a focused button would leave the keyboard with nobody
    void test_aButtonDyingWithItsContainerHandsTheFocusOn()
    {
        const QString box = qsl("accessibleLabelBox");
        const QString boxed = qsl("accessibleLabelBoxed");
        auto restore = qScopeGuard([this, box]() {
            runLua(qsl("deleteScrollBox('%1')").arg(box));
            tearDownLinksAndButtons();
        });
        QVERIFY(setUpLinksAndButtons());
        mpHost->setCaretEnabled(false);
        QVERIFY(runLua(qsl("assert(createScrollBox('%1', 300, 10, 200, 100)); createLabel('%1', '%2', 0, 0, 100, 30, 1); "
                           "setLabelClickCallback('%2', function() end)")
                               .arg(box, boxed)));
        TLabel* pBoxed = mpHost->mainConsoleView()->labelWidget(boxed);
        QVERIFY(pBoxed);
        QTRY_VERIFY(pBoxed->isVisible());
        pBoxed->setFocus(Qt::TabFocusReason);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pBoxed));

        QVERIFY(runLua(qsl("deleteScrollBox('%1')").arg(box)));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(mpHost->mainConsoleView()->mpCommandLine));
    }

    // A floating user window is a window of its own: neither Tab, the caret shortcut nor typing takes the
    // keyboard from it to the main window
    void test_aFloatingWindowsButtonsAreLeftOut()
    {
        const QString floating = qsl("accessibleLabelFloatingWindow");
        const QString floatingLabel = qsl("accessibleLabelFloating");
        QVERIFY(runLua(qsl("openUserWindow('%1', false, false, 'f'); createLabel('%1', '%2', 0, 0, 100, 30, 1); "
                           "setConfig('accessibleLabels', true); setLabelClickCallback('%2', function() end)")
                               .arg(floating, floatingLabel)));
        auto restore = qScopeGuard([this, floating, floatingLabel]() {
            mpHost->mCaretShortcut = Host::CaretShortcut::None;
            runLua(qsl("deleteLabel('%1'); hideWindow('%2')").arg(floatingLabel, floating));
        });
        TLabel* pFloating = mpHost->mainConsoleView()->labelWidget(floatingLabel);
        QVERIFY(pFloating);
        QTRY_VERIFY(pFloating->isVisible());
        QWidget* pWindow = pFloating->window();
        QVERIFY(pWindow != mpHost->mainConsoleView()->window());
        QVERIFY(!mpHost->mainConsoleView()->keyboardButtons().contains(pFloating));

        pWindow->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(pWindow));
        pFloating->setFocus(Qt::TabFocusReason);
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pFloating));
        mpHost->mCaretShortcut = Host::CaretShortcut::F6;
        QTest::keyClick(pWindow->windowHandle(), Qt::Key_F6);
        QVERIFY2(!mpHost->caretEnabled(), "the caret shortcut on a floating window's button turned caret mode on in the main window");
        QTest::keyClick(pWindow->windowHandle(), 'n');
        QVERIFY2(mpHost->mainConsoleView()->mpCommandLine->toPlainText().isEmpty(), "typing on a floating window's button went to the main command line");
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pFloating));
    }

    // A mouse click passes through it to what is underneath, so a screen reader cannot press it either
    void test_aClickThroughLabelIsNotAButton()
    {
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() accessibleLabelClicks = 1 end); enableClickthrough('%1')").arg(mLabelName)));
        QCOMPARE(accessible()->role(), QAccessible::StaticText);
        QVERIFY(luaHolds(qsl("getLabelAccessibleRole('%1') == 'text'").arg(mLabelName)));
        QVERIFY(runLua(qsl("disableClickthrough('%1')").arg(mLabelName)));
        QCOMPARE(accessible()->role(), QAccessible::Button);
    }

    // As a Geyser gauge's back label is, so a screen reader reads the gauge's value
    void test_aLabelWithAValueIsAProgressBar()
    {
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
        });
        QVERIFY(accessible()->valueInterface() == nullptr);
        QVERIFY(runLua(qsl("assert(setLabelAccessibleValue('%1', 30, 0, 200))").arg(mLabelName)));
        QCOMPARE(accessible()->role(), QAccessible::ProgressBar);
        QAccessibleValueInterface* value = accessible()->valueInterface();
        QVERIFY(value);
        QCOMPARE(value->currentValue().toDouble(), 30.0);
        QCOMPARE(value->minimumValue().toDouble(), 0.0);
        QCOMPARE(value->maximumValue().toDouble(), 200.0);
        QCOMPARE(value->minimumStepSize().toDouble(), 2.0);
        QVERIFY2(smEvents.contains(QAccessible::ActionChanged), "gaining a value was not announced as a role change");
        QVERIFY2(smEvents.contains(QAccessible::ValueChanged), "the value was not announced");

        smEvents.clear();
        QVERIFY(runLua(qsl("setLabelAccessibleValue('%1', 50, 0, 200)").arg(mLabelName)));
        QCOMPARE(accessible()->valueInterface()->currentValue().toDouble(), 50.0);
        QVERIFY2(smEvents.contains(QAccessible::ValueChanged), "a new value was not announced");
        QVERIFY2(!smEvents.contains(QAccessible::ActionChanged), "a new value was announced as a role change");
        // A gauge is set on every prompt, mostly to the value it has
        smEvents.clear();
        QVERIFY(runLua(qsl("setLabelAccessibleValue('%1', 50, 0, 200)").arg(mLabelName)));
        QVERIFY2(smEvents.isEmpty(), "a value that did not change was announced");

        // A button stays one, and has no value to read
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() end)").arg(mLabelName)));
        QCOMPARE(accessible()->role(), QAccessible::Button);
        QVERIFY(accessible()->valueInterface() == nullptr);
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', nil)").arg(mLabelName)));

        smEvents.clear();
        QVERIFY(runLua(qsl("clearLabelAccessibleValue('%1')").arg(mLabelName)));
        QCOMPARE(accessible()->role(), QAccessible::StaticText);
        QVERIFY(accessible()->valueInterface() == nullptr);
        QVERIFY2(smEvents.contains(QAccessible::ActionChanged), "losing the value was not announced as a role change");
    }

    // As Qt's own interface for a QLabel says of one
    void test_anImageLabelIsAGraphic()
    {
        QImage image(16, 16, QImage::Format_RGB32);
        image.fill(Qt::red);
        const QString path = mConfigDir.filePath(qsl("accessible-label.png"));
        QVERIFY(image.save(path));
        QVERIFY(runLua(qsl("assert(setBackgroundImage('%1', [[%2]]))").arg(mLabelName, path)));
        QCOMPARE(accessible()->role(), QAccessible::Graphic);
        QVERIFY2(luaHolds(qsl("getLabelAccessibleRole('%1') == 'graphic'").arg(mLabelName)), "a script was told an image label is something other than the graphic a screen reader hears");
    }

    // The SVG is a layer under the text, so a label with text over it shows text
    void test_anSvgLabelIsAGraphicOnlyWithoutText()
    {
        QFile svg(mConfigDir.filePath(qsl("accessible-label.svg")));
        QVERIFY(svg.open(QIODevice::WriteOnly));
        svg.write("<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16'><rect width='16' height='16' fill='red'/></svg>");
        svg.close();
        QVERIFY(runLua(qsl("echo('%1', 'Map'); assert(setBackgroundImage('%1', [[%2]]))").arg(mLabelName, svg.fileName())));
        QCOMPARE(accessible()->role(), QAccessible::StaticText);
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
        });
        QVERIFY(runLua(qsl("echo('%1', '')").arg(mLabelName)));
        QCOMPARE(accessible()->role(), QAccessible::Graphic);
        QVERIFY2(smEvents.contains(QAccessible::ActionChanged), "emptying the text over an SVG was not announced as a role change");
    }

    void test_aPressLeavesALinkUnderTheLabelAlone()
    {
        QVERIFY(runLua(qsl("echo('%1', '<a href=\"accessibleLinkHit = true\">' .. string.rep('W', 60) .. '</a>')").arg(mLabelName)));
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() accessibleLabelClicks = 1 end)").arg(mLabelName)));
        accessible()->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QVERIFY(luaHolds(qsl("accessibleLabelClicks == 1")));
        QVERIFY2(luaHolds(qsl("accessibleLinkHit == nil")), "the press activated the link under the label's centre");
    }

    // A screen reader keeps what it was told about a control until it hears it changed
    void test_changesAreAnnounced()
    {
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
        });

        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() end)").arg(mLabelName)));
        QVERIFY2(smEvents.contains(QAccessible::ActionChanged), "gaining a click callback was not announced");

        smEvents.clear();
        QVERIFY(runLua(qsl("setLabelAccessibleName('%1', 'Open the map')").arg(mLabelName)));
        QVERIFY2(smEvents.contains(QAccessible::NameChanged), "an authored name was not announced");

        smEvents.clear();
        QVERIFY(runLua(qsl("setLabelAccessibleName('%1', ''); echo('%1', ''); setLabelToolTip('%1', 'Map')").arg(mLabelName)));
        QVERIFY2(smEvents.contains(QAccessible::NameChanged), "a tooltip naming the label was not announced");

        QVERIFY(runLua(qsl("resetLabelToolTip('%1')").arg(mLabelName)));

        smEvents.clear();
        QVERIFY(runLua(qsl("enableClickthrough('%1')").arg(mLabelName)));
        QVERIFY2(smEvents.contains(QAccessible::ActionChanged), "turning click-through on was not announced");
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
        QVERIFY2(smEvents.contains(QAccessible::RoleChanged), "a button becoming text was not announced as a role change");
#endif

        // a screen reader may say the label again on hearing of a change that changed nothing
        smEvents.clear();
        QVERIFY(runLua(qsl("enableClickthrough('%1'); setLabelAccessibleRole('%1', ''); setLabelAccessibleName('%1', '')").arg(mLabelName)));
        QVERIFY2(smEvents.isEmpty(), "settings that did not change were announced");

        smEvents.clear();
        QImage image(16, 16, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const QString path = mConfigDir.filePath(qsl("accessible-label-event.png"));
        QVERIFY(image.save(path));
        QVERIFY(runLua(qsl("disableClickthrough('%1'); setLabelClickCallback('%1', nil); echo('%1', 'Map')").arg(mLabelName)));
        smEvents.clear();
        QVERIFY(runLua(qsl("assert(setBackgroundImage('%1', [[%2]]))").arg(mLabelName, path)));
        QVERIFY2(smEvents.contains(QAccessible::NameChanged), "the text an image replaced was not announced");
        QVERIFY2(smEvents.contains(QAccessible::ActionChanged), "a label becoming a graphic was not announced");

        QVERIFY(runLua(qsl("resetBackgroundImage('%1'); setLabelToolTip('%1', 'Map')").arg(mLabelName)));
        smEvents.clear();
        QVERIFY(runLua(qsl("resetBackgroundImage('%1'); setLabelToolTip('%1', 'Map')").arg(mLabelName)));
        QVERIFY2(smEvents.isEmpty(), "removing an image that was not there, or repeating a tooltip, was announced");

        QVERIFY(runLua(qsl("resetLabelToolTip('%1'); setLabelAccessibleName('%1', 'Open the map')").arg(mLabelName)));
        smEvents.clear();
        QVERIFY(runLua(qsl("echo('%1', 'North')").arg(mLabelName)));
        QVERIFY2(!smEvents.contains(QAccessible::NameChanged), "new text was announced as a new name for a label a script named");

        QVERIFY(runLua(qsl("setLabelAccessibleName('%1', '')").arg(mLabelName)));
        smEvents.clear();
        QVERIFY(runLua(qsl("echo('%1', 'South')").arg(mLabelName)));
        QCOMPARE(smEvents.count(QAccessible::NameChanged), 1);
    }

    void test_aLiveLabelAnnouncesItsNewText()
    {
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
        });
        SKIP_UNLESS_ACCESSIBILITY_ACTIVE()
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true); assert(setLabelLiveRegion('%1', 'polite'))").arg(mLabelName)));

        QVERIFY(runLua(qsl("echo('%1', '<b>HP</b> 50')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 1);
        QCOMPARE(smAnnouncements.at(0).first, qsl("HP 50"));
        QCOMPARE(smAnnouncements.at(0).second, QAccessible::AnnouncementPoliteness::Polite);

        // a gauge redrawn every prompt with the same value
        QVERIFY(runLua(qsl("echo('%1', 'HP 50')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 1);

        QVERIFY(runLua(qsl("setLabelLiveRegion('%1', 'assertive'); echo('%1', 'You are bleeding')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 2);
        QCOMPARE(smAnnouncements.at(1).second, QAccessible::AnnouncementPoliteness::Assertive);

        QVERIFY(runLua(qsl("echo('%1', '')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 2);
    }

    void test_aNamedLiveLabelAnnouncesItsText()
    {
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
        });
        SKIP_UNLESS_ACCESSIBILITY_ACTIVE()
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true); setLabelAccessibleName('%1', 'Health'); assert(setLabelLiveRegion('%1', 'polite'))").arg(mLabelName)));

        QVERIFY(runLua(qsl("echo('%1', 'HP 50')").arg(mLabelName)));
        QVERIFY(runLua(qsl("echo('%1', 'HP 40')").arg(mLabelName)));
        QTRY_COMPARE(smAnnouncements.size(), 2);
        QCOMPARE(smAnnouncements.at(0).first, qsl("HP 50"));
        QCOMPARE(smAnnouncements.at(1).first, qsl("HP 40"));
    }

    void test_aHiddenLiveLabelIsQuiet()
    {
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
            runLua(qsl("showWindow('%1')").arg(mLabelName));
        });
        SKIP_UNLESS_ACCESSIBILITY_ACTIVE()
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true); assert(setLabelLiveRegion('%1', 'polite')); hideWindow('%1')").arg(mLabelName)));

        QVERIFY(runLua(qsl("echo('%1', 'HP 50')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 0);

        QVERIFY(runLua(qsl("showWindow('%1'); echo('%1', 'HP 40')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 1);
    }

    // A gauge redrawn several times a second would build a backlog of stale values in a screen reader
    void test_aFastChangingLiveLabelSaysOnlyItsLatestText()
    {
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
        });
        SKIP_UNLESS_ACCESSIBILITY_ACTIVE()
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true); assert(setLabelLiveRegion('%1', 'polite'))").arg(mLabelName)));

        QVERIFY(runLua(qsl("echo('%1', 'HP 50'); echo('%1', 'HP 49'); echo('%1', 'HP 48'); echo('%1', 'HP 47')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 1);
        QCOMPARE(smAnnouncements.at(0).first, qsl("HP 50"));
        QTest::qWait(500);
        QCOMPARE(smAnnouncements.size(), 1);
        QTRY_COMPARE(smAnnouncements.size(), 2);
        QCOMPARE(smAnnouncements.at(1).first, qsl("HP 47"));

        // Back at the value last read by the time the interval ends, it says nothing more
        QVERIFY(runLua(qsl("echo('%1', 'HP 46'); echo('%1', 'HP 47')").arg(mLabelName)));
        QTest::qWait(1500);
        QCOMPARE(smAnnouncements.size(), 2);

        // A script raising the politeness as the value falls has the waiting text spoken at once, at the new level
        QVERIFY(runLua(qsl("echo('%1', 'HP 20'); echo('%1', 'HP 10'); setLabelLiveRegion('%1', 'assertive')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 4);
        QCOMPARE(smAnnouncements.at(2).first, qsl("HP 20"));
        QCOMPARE(smAnnouncements.at(3).first, qsl("HP 10"));
        QCOMPARE(smAnnouncements.at(3).second, QAccessible::AnnouncementPoliteness::Assertive);
    }

    // Qt reads a focused label's new name itself, and an unnamed label's name is its text
    void test_aFocusedLiveButtonIsReadOnce()
    {
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
            label()->clearFocus();
        });
        SKIP_UNLESS_ACCESSIBILITY_ACTIVE()
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true); setLabelClickCallback('%1', function() end); assert(setLabelLiveRegion('%1', 'polite'))").arg(mLabelName)));
        mudlet::self()->show();
        mudlet::self()->activateWindow();
        QTRY_COMPARE(QApplication::activeWindow(), static_cast<QWidget*>(mudlet::self()));
        label()->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(label()->hasFocus());
        smEvents.clear();

        QVERIFY(runLua(qsl("echo('%1', 'Attack ready')").arg(mLabelName)));
        QVERIFY2(smEvents.contains(QAccessible::NameChanged), "the new text was not announced as the focused label's name");
        QVERIFY2(!smNamesAtNameChange.isEmpty() && smNamesAtNameChange.last() == qsl("Attack ready"), qPrintable(qsl("asked at once, the name was: %1").arg(smNamesAtNameChange.join(qsl(" | ")))));
        QCOMPARE(smAnnouncements.size(), 0);

        // Read as the name while it waited out the interval, it is not read again once the focus has gone
        QVERIFY(runLua(qsl("echo('%1', 'Attack charging')").arg(mLabelName)));
        label()->clearFocus();
        QTest::qWait(1500);
        QCOMPARE(smAnnouncements.size(), 0);
        label()->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(label()->hasFocus());

        // A script's name stays put, so the text is only heard through the announcement
        QVERIFY(runLua(qsl("setLabelAccessibleName('%1', 'Attack'); echo('%1', 'Attack cooling')").arg(mLabelName)));
        QTRY_COMPARE(smAnnouncements.size(), 1);
        QCOMPARE(smAnnouncements.at(0).first, qsl("Attack cooling"));
    }

    // QLabel takes a qproperty-text as the style sheet is applied, without TLabel::setText() being called for it
    void test_textFromAStyleSheetIsAnnounced()
    {
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
            runLua(qsl("setLabelStyleSheet('%1', '')").arg(mLabelName));
        });
        SKIP_UNLESS_ACCESSIBILITY_ACTIVE()
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true); assert(setLabelLiveRegion('%1', 'polite'))").arg(mLabelName)));

        QVERIFY(runLua(qsl("setLabelStyleSheet('%1', [[qproperty-text: \"HP 30\";]])").arg(mLabelName)));
        QTRY_COMPARE(smAnnouncements.size(), 1);
        QCOMPARE(smAnnouncements.at(0).first, qsl("HP 30"));
        QVERIFY2(smNamesAtNameChange.contains(qsl("HP 30")), qPrintable(qsl("asked at once, the name was: %1").arg(smNamesAtNameChange.join(qsl(" | ")))));

        // Restyled with its text left alone, as a gauge is recoloured at low health, it says nothing
        QTest::qWait(1500);
        QVERIFY(runLua(qsl("setLabelStyleSheet('%1', [[qproperty-text: \"HP 30\"; color: red;]])").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 1);
    }

    // Text waiting out the interval is not spoken once the label should be quiet
    void test_aPacedLabelDropsWaitingTextWhenItGoesQuiet()
    {
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
            runLua(qsl("showWindow('%1')").arg(mLabelName));
        });
        SKIP_UNLESS_ACCESSIBILITY_ACTIVE()
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true); assert(setLabelLiveRegion('%1', 'polite'))").arg(mLabelName)));

        QVERIFY(runLua(qsl("echo('%1', 'HP 50'); echo('%1', 'HP 49'); setLabelLiveRegion('%1', 'off')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 1);

        QVERIFY(runLua(qsl("setLabelLiveRegion('%1', 'polite'); echo('%1', 'HP 48'); echo('%1', 'HP 47'); hideWindow('%1')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 2);
        QTest::qWait(1500);
        QCOMPARE(smAnnouncements.size(), 2);
        // Spoken at once, so the interval had ended while it was hidden
        QVERIFY(runLua(qsl("showWindow('%1'); echo('%1', 'HP 46')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 3);

        // A script setting the live region it already has on every prompt leaves the pacing alone
        QVERIFY(runLua(qsl("echo('%1', 'HP 45'); setLabelLiveRegion('%1', 'polite')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 3);
        QTRY_COMPARE(smAnnouncements.size(), 4);
        QCOMPARE(smAnnouncements.at(3).first, qsl("HP 45"));

        // Hidden and shown again before the interval ends, it does not go on to say what was waiting
        QVERIFY(runLua(qsl("echo('%1', 'HP 44'); hideWindow('%1'); showWindow('%1')").arg(mLabelName)));
        QTest::qWait(1500);
        QCOMPARE(smAnnouncements.size(), 4);
    }

    void test_aLabelIsQuietUnlessLiveWithAccessibleLabelsOn()
    {
        listenTo(label());
        auto restore = qScopeGuard([this]() {
            stopListening();
        });

        QVERIFY(runLua(qsl("setConfig('accessibleLabels', true); echo('%1', 'not live')").arg(mLabelName)));
        QVERIFY(runLua(qsl("setConfig('accessibleLabels', false); setLabelLiveRegion('%1', 'polite'); echo('%1', 'setting off')").arg(mLabelName)));
        QCOMPARE(smAnnouncements.size(), 0);
    }

    void test_aLabelThatDeletesItselfWhenPressedIsLeftAlone()
    {
        const QString doomed = qsl("accessibleLabelDoomed");
        auto [created, createMessage] = mpHost->createLabel(qsl("main"), doomed, 10, 60, 200, 40, true, false);
        QVERIFY2(created, qPrintable(createMessage));
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() deleteLabel('%1') end); setLabelReleaseCallback('%1', function() accessibleLabelReleased = true end)").arg(doomed)));
        QPointer<TLabel> pDoomed = mpHost->mainConsoleView()->labelWidget(doomed);
        QVERIFY(pDoomed);
        QAccessible::queryAccessibleInterface(pDoomed)->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QVERIFY2(luaHolds(qsl("accessibleLabelReleased == nil")), "the release callback ran on a label the click callback deleted");
        QTRY_VERIFY2(pDoomed.isNull(), "the label the callback deleted is still there");
    }

    // Last: a package's host section resets the profile's other settings to their defaults
    void test_aPackageChangesAccessibleLabelsOnlyWhenItSaysSo()
    {
        QVERIFY(runLua(qsl("setLabelClickCallback('%1', function() end)").arg(mLabelName)));
        const auto writePackage = [this](const QString& name, const QString& hostAttributes) {
            QFile file(mConfigDir.filePath(name + qsl(".xml")));
            if (!file.open(QIODevice::WriteOnly)) {
                return QString();
            }
            file.write(qsl("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE MudletPackage>\n<MudletPackage version=\"1.001\">"
                           "<HostPackage><Host %1></Host></HostPackage></MudletPackage>\n")
                               .arg(hostAttributes)
                               .toUtf8());
            return file.fileName();
        };
        const QString turnsOn = writePackage(qsl("accessibleLabelsOn"), qsl("accessibleLabels=\"yes\""));
        const QString saysNothing = writePackage(qsl("accessibleLabelsUnsaid"), QString());
        const QString turnsOff = writePackage(qsl("accessibleLabelsOff"), qsl("accessibleLabels=\"no\""));
        QVERIFY(!turnsOn.isEmpty() && !saysNothing.isEmpty() && !turnsOff.isEmpty());
        auto restore = qScopeGuard([this]() {
            runLua(qsl("uninstallPackage('accessibleLabelsOn'); uninstallPackage('accessibleLabelsUnsaid'); uninstallPackage('accessibleLabelsOff')"));
        });

        QVERIFY(runLua(qsl("assert(installPackage([[%1]]))").arg(turnsOn)));
        QCOMPARE(label()->focusPolicy(), Qt::TabFocus);
        QVERIFY(runLua(qsl("assert(installPackage([[%1]]))").arg(saysNothing)));
        QVERIFY2(mpHost->mAccessibleLabels, "a package from before the setting turned it off");
        QCOMPARE(label()->focusPolicy(), Qt::TabFocus);
        QVERIFY(runLua(qsl("assert(installPackage([[%1]]))").arg(turnsOff)));
        QVERIFY(!mpHost->mAccessibleLabels);
        QCOMPARE(label()->focusPolicy(), Qt::NoFocus);
    }
};

#include "LabelAccessibleInterfaceTest.moc"
MUDLET_GROUPED_TEST_MAIN(LabelAccessibleInterfaceTest)

#ifndef MUDLET_PROFILETESTHELPER_H
#define MUDLET_PROFILETESTHELPER_H

/***************************************************************************
 *   Copyright (C) 2026 by Mike Conley - mike.conley@stickmud.com          *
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

#include <chrono>

#include <QApplication>
#include <QSignalSpy>
#include <QWidget>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "TUiTour.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

// Creating a profile by driving the connection dialog is the first thing nearly
// every functional test does, and it used to be copied into each of them as a
// QTimer::singleShot lambda that stepped through the dialog on fixed 100ms
// sleeps. That cost two intermittent aborts of the whole test executable:
//
//  - focus could still be elsewhere when the sleep expired, and
//    QTest::keyClicks(nullptr, ...) trips QTEST_ASSERT inside QtTest, which is
//    a qFatal() rather than a test failure;
//  - the interaction ran inside the very event loop the caller was waiting on
//    with QSignalSpy::wait(), so while it was mid-flight in its own nested
//    QTest::qWait() loops the caller's timeout could not take effect - a
//    one-second wait was seen running for the full five-minute QtTest watchdog.
//
// Waiting for the state each step actually needs removes both: nothing is ever
// handed a null widget, and every wait here returns a bool at its own deadline
// instead of blocking someone else's. See issue #9973.
namespace TestProfile {

// Waits until 'target' is the focused widget. Naming the widget matters rather
// than merely waiting for focus to move: tests that create a profile more than
// once per process can arrive with focus already sitting on the field about to
// be typed into, and a wait for focus to *change* never returns for those.
inline bool waitForFocus(QWidget* target, const std::chrono::milliseconds timeout)
{
    return QTest::qWaitFor([target]() { return QApplication::focusWidget() == target; }, timeout);
}

// The dialog's "Connect" button, which is its default button - so a Return in
// any of the fields activates it, but only once it is enabled. Both it and
// "Offline" carry AcceptRole, so the default flag is what tells them apart.
inline QPushButton* connectButton(dlgConnectionProfiles* dialog)
{
    const auto buttons = dialog->dialog_buttonbox->buttons();
    for (QAbstractButton* button : buttons) {
        auto* pushButton = qobject_cast<QPushButton*>(button);
        if (pushButton && pushButton->isDefault()) {
            return pushButton;
        }
    }
    return nullptr;
}

// Waits for 'field' to take focus, types into it, then tabs on to the next one.
// Typing into the focused widget rather than straight into 'field' keeps the
// dialog seeing exactly the interaction a user would produce, selection state
// included.
inline bool typeFieldAndAdvance(QWidget* field, const QString& text, const std::chrono::milliseconds timeout)
{
    if (!field || !waitForFocus(field, timeout)) {
        return false;
    }
    QTest::keyClicks(field, text);
    QTest::keyClick(field, Qt::Key_Tab);
    return true;
}

// Drives the connection dialog to create and open a profile. Returns the loaded
// Host, or nullptr having warned about the step that timed out - callers should
// QVERIFY the result rather than dereferencing it.
inline Host* create(const QString& profileName,
                    const QString& address,
                    const QString& port,
                    const std::chrono::milliseconds timeout = std::chrono::seconds(15))
{
    if (!MudletApp::getQSettings()) {
        qWarning() << "TestProfile::create() - called before mudlet::setupConfig(), so there are no settings to open a profile with";
        return nullptr;
    }
    // A fresh config dir reads as a first run, whose tour opens a second after the profile loads and takes the
    // keyboard. This stops only the tour: the rest of the first-run guidance needs a setting written before init().
    TUiTour::rememberShown();
    mudlet::self()->startAutoLogin({});

    // Until the zero-timer in slot_showConnectionDialog() has shown and activated
    // the dialog, the focus slot_addProfile() sets reaches only the window, never
    // QApplication::focusWidget(), which is what the waits below read. Activation
    // is queued, so a window an earlier test left open can be holding it.
    if (!QTest::qWaitFor(
                []() {
                    dlgConnectionProfiles* dialog = mudlet::self()->mpConnectionDialog;
                    if (!dialog || !dialog->isVisible()) {
                        return false;
                    }
                    if (!dialog->isActiveWindow()) {
                        dialog->activateWindow();
                        return false;
                    }
                    return true;
                },
                timeout)) {
        const dlgConnectionProfiles* dialog = mudlet::self()->mpConnectionDialog;
        qWarning() << "TestProfile::create() - the connection dialog never became active. dialog:" << dialog << "visible:" << (dialog && dialog->isVisible())
                   << "active:" << (dialog && dialog->isActiveWindow()) << "activation is held by:" << QApplication::focusWindow();
        return nullptr;
    }

    dlgConnectionProfiles* dialog = mudlet::self()->mpConnectionDialog;
    QTest::mouseClick(dialog->new_profile_button, Qt::LeftButton);

    if (!typeFieldAndAdvance(dialog->profile_name_entry, profileName, timeout)) {
        qWarning() << "TestProfile::create() - the profile name field never took focus";
        return nullptr;
    }
    if (!typeFieldAndAdvance(dialog->host_name_entry, address, timeout)) {
        qWarning() << "TestProfile::create() - the address field never took focus";
        return nullptr;
    }
    if (!waitForFocus(dialog->port_entry, timeout)) {
        qWarning() << "TestProfile::create() - the port field never took focus";
        return nullptr;
    }
    QTest::keyClicks(dialog->port_entry, port);

    // Every field is filled, but the port is validated asynchronously and the
    // Connect button stays disabled until that has run - a Return arriving
    // first does nothing at all. This is the state the fixed sleep this
    // replaces was really waiting for.
    if (!QTest::qWaitFor(
                []() {
                    QPushButton* button = connectButton(mudlet::self()->mpConnectionDialog);
                    return button != nullptr && button->isEnabled();
                },
                timeout)) {
        // Every check validateProfile() fails adds its reason to the notification
        // area, so that text says why Connect stayed disabled
        const dlgConnectionProfiles* current = mudlet::self()->mpConnectionDialog;
        qWarning() << "TestProfile::create() - the Connect button never became enabled. The dialog says:" << current->notificationAreaMessageBox->text().trimmed()
                   << "- name:" << current->profile_name_entry->text() << "address:" << current->host_name_entry->text() << "port:" << current->port_entry->text();
        return nullptr;
    }

    // Connect the spy before the click that loads the profile, so the signal
    // cannot arrive before there is anything listening for it
    QSignalSpy profileLoaded(mudlet::self(), &mudlet::signal_profileLoaded);
    QTest::mouseClick(connectButton(mudlet::self()->mpConnectionDialog), Qt::LeftButton);
    // The profile usually loads synchronously inside the click, and
    // QSignalSpy::wait() only returns for a signal that arrives while it is
    // waiting - so check what the spy already holds before waiting for more.
    // The version this replaces never had to: its click ran inside the wait.
    if (profileLoaded.isEmpty() && !profileLoaded.wait(timeout)) {
        qWarning() << "TestProfile::create() - the profile did not finish loading";
        return nullptr;
    }

    Host* pHost = mudlet::self()->getActiveHost();
    // A new profile fits its wrap to the window, which splits the 100-column lines most cases write into a small
    // offscreen one; a case about Fit to window turns it back on
    if (pHost) {
        pHost->setMainConsoleWrapAt(100);
        pHost->mWordWrapAnnounceTimer.stop();
    }
    return pHost;
}

// A test that creates the same profile in every test function must have the
// last one's directory gone first, or create() finds the name "already in use"
// and times out. Windows will not delete a file that is still open - a Host
// keeps log/errors.txt open for as long as it lives - and a file only just
// closed can stay locked for a moment while it is scanned, so a single
// removeRecursively() can leave the directory behind. Keep trying until it
// goes; removeRecursively() is true for a directory that is not there.
inline bool removeProfileDirectory(const QString& profileName, const std::chrono::milliseconds timeout = std::chrono::seconds(5))
{
    QDir dir(MudletApp::getMudletPath(enums::profileHomePath, profileName));
    return QTest::qWaitFor([&dir]() { return dir.removeRecursively(); }, timeout);
}

// create() can pump the event loop, so the stub may already be connected when it
// returns, and QSignalSpy::wait() only sees signals sent while it waits.
inline bool waitForConnection(Host* host)
{
    QSignalSpy connected(&host->mTelnet, &cTelnet::signal_connected);
    return host->mTelnet.getConnectionState() == QAbstractSocket::ConnectedState || connected.wait(std::chrono::seconds(8));
}

} // namespace TestProfile

#endif // MUDLET_PROFILETESTHELPER_H

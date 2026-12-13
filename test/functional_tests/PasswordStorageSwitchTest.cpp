/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers - mudlet@mudlet.org           *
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
 * Preferences -> Store passwords in -> the profile moves each character password out of secure
 * storage, and secure storage on a desktop is the system keychain first. A hook stands in for the
 * keychain, so nothing here reaches the machine's own.
 *
 * Run with: ctest -R PasswordStorageSwitchTest -V
 */

#include "CredentialManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "mudlet.h"

#include <QtTest/QtTest>

#include <QDir>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>

#if defined(INCLUDE_OWN_QT6_KEYCHAIN)
#include <qtkeychain/keychain.h>
#else
#include <qt6keychain/keychain.h>
#endif

#include "GroupedTest.h"

using namespace std::chrono_literals;

class PasswordStorageSwitchTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdgConfigHome;
    const QString mProfile = qsl("PasswordStorageSwitch");
    const QString mSecret = qsl("keychain-secret");

    // What the stand-in keychain was asked: the entries read, and those removed
    struct KeychainLog
    {
        QStringList reads;
        QStringList removals;
    };

    QString currentEntry() const { return CredentialManager::generateServiceName(mProfile, qsl("character")); }

    // Answers every keychain job of the credential stores made until the guard goes, from the event loop: the profile's
    // current entry with readAnswer, holding mSecret when that is NoError, every other read with nothing there, and
    // every removal as done
    auto standInForTheKeychain(const QKeychain::Error readAnswer, std::shared_ptr<KeychainLog> log)
    {
        const QByteArray testMode = qgetenv("MUDLET_TEST_MODE");
        // In test mode the credential store never asks the keychain
        qunsetenv("MUDLET_TEST_MODE");
        CredentialManager::readTextForTesting() = mSecret;
        CredentialManager::jobStartHookForTesting() = [readAnswer, log, entry = currentEntry()](QKeychain::Job* job) {
            QKeychain::Error error = QKeychain::NoError;
            if (qobject_cast<QKeychain::DeletePasswordJob*>(job)) {
                log->removals << job->key();
            } else {
                log->reads << job->key();
                error = job->key() == entry ? readAnswer : QKeychain::EntryNotFound;
            }
            QTimer::singleShot(0, job, [job, error]() {
                if (error == QKeychain::NoError) {
                    job->emitFinished();
                } else {
                    job->emitFinishedWithError(error, qsl("synthetic: the stand-in keychain's answer"));
                }
            });
            return false;
        };
        return qScopeGuard([testMode]() {
            CredentialManager::jobStartHookForTesting() = nullptr;
            CredentialManager::readTextForTesting().reset();
            CredentialManager::forgetStoreRefusal();
            testMode.isNull() ? qunsetenv("MUDLET_TEST_MODE") : qputenv("MUDLET_TEST_MODE", testMode);
        });
    }

    static bool migrateToTheProfiles(QSignalSpy& done)
    {
        if (!mudlet::self()->migratePasswordsToProfileStorage()) {
            return false;
        }
        return done.wait(10000);
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config root cannot be redirected away from the real one");
        }
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdgConfigHome = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
    }

    void cleanupTestCase()
    {
        delete mudlet::self();
        mSavedXdgConfigHome.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdgConfigHome);
    }

    void init()
    {
        CredentialManager::profileStorageOverrideForTesting().reset();
        mudlet::self()->setStorePasswordsSecurely(true);
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, mProfile)));
    }

    void cleanup() { QVERIFY(QDir(MudletApp::getMudletPath(enums::profileHomePath, mProfile)).removeRecursively()); }

    void testAKeychainPasswordMovesIntoTheProfile()
    {
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::NoError, log);
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);
        QSignalSpy toSecure(mudlet::self(), &mudlet::signal_passwordsMigratedToSecure);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(log->reads.contains(currentEntry()), qPrintable(qsl("the keychain entry the password is saved in was never read, only: %1").arg(log->reads.join(qsl(", ")))));
        QCOMPARE(MudletApp::readProfileData(mProfile, qsl("password")), mSecret);
        QVERIFY2(log->removals.contains(currentEntry()), "the password was copied into the profile but left in the keychain");
        QVERIFY(mudlet::self()->passwordsNotMigratedToProfiles().isEmpty());
        QVERIFY2(toSecure.isEmpty(), "a move into the profiles was announced as a move into secure storage");
    }

    void testAPasswordTheKeychainRefusesIsReportedAndStaysThere()
    {
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::AccessDenied, log);
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(mudlet::self()->passwordsNotMigratedToProfiles().contains(mProfile), "a password the keychain would not hand over was reported as moved");
        QVERIFY(MudletApp::readProfileData(mProfile, qsl("password")).isEmpty());
        QVERIFY2(log->removals.isEmpty(), "secure storage was cleared of a password that was never moved");
    }

    void testAKeychainPasswordThatCannotBeSavedInTheProfileStaysThere()
    {
        const QString passwordPath = MudletApp::getMudletPath(enums::profileDataItemPath, mProfile, qsl("password"));
        QVERIFY(QDir().mkpath(passwordPath));
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::NoError, log);
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(log->reads.contains(currentEntry()), "the keychain entry the password is saved in was never read");
        QVERIFY2(mudlet::self()->passwordsNotMigratedToProfiles().contains(mProfile), "a password that could not be saved in the profile was reported as moved");
        QVERIFY2(log->removals.isEmpty(), "secure storage was cleared of a password the profile could not take");
    }
};

#include "PasswordStorageSwitchTest.moc"
MUDLET_GROUPED_TEST_MAIN(PasswordStorageSwitchTest)

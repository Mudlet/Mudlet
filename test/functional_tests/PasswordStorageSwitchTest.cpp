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
 * keychain, so nothing here reaches the machine's own. On Linux and the BSDs Mudlet also asks the
 * Secret Service which entries are locked, so where dbus-daemon is installed a private session bus
 * replaces the desktop's.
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
#include <QElapsedTimer>
#include <QPointer>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <memory>
#include <optional>

#if defined(INCLUDE_OWN_QT6_KEYCHAIN)
#include <qtkeychain/keychain.h>
#else
#include <qt6keychain/keychain.h>
#endif

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
#include "PrivateSessionBusTestHelper.h"
#include <QDBusVirtualObject>
#include <QThread>
#endif

#include "GroupedTest.h"

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
// Lists the entry with this key as locked, whatever is searched for beside it
class StandInSecretService : public QDBusVirtualObject
{
public:
    explicit StandInSecretService(const QString& lockedKey)
    : mLockedKey(lockedKey)
    {
    }
    QString introspect(const QString&) const override { return {}; }
    bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override
    {
        if (message.member() != qsl("SearchItems")) {
            return false;
        }
        const auto attributes = qdbus_cast<QMap<QString, QString>>(message.arguments().value(0));
        QList<QDBusObjectPath> locked;
        if (attributes.value(qsl("user")) == mLockedKey) {
            locked << QDBusObjectPath(qsl("/org/freedesktop/secrets/collection/login/1"));
        }
        return connection.send(message.createReply({QVariant::fromValue(QList<QDBusObjectPath>()), QVariant::fromValue(locked)}));
    }

private:
    const QString mLockedKey;
};
#endif

class PasswordStorageSwitchTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdgConfigHome;
    const QString mProfile = qsl("PasswordStorageSwitch");
    const QString mSecret = qsl("keychain-secret");
    const QString mOlderFileCopy = qsl("older-file-copy");
    // Profiles beside mProfile, for the tests that move several
    QStringList mOtherProfiles;

    void addProfiles(const int count)
    {
        for (int number = 1; number <= count; ++number) {
            const QString profile = qsl("%1%2").arg(mProfile).arg(number);
            QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, profile)));
            mOtherProfiles << profile;
        }
    }

    // What the stand-in keychain was asked: the entries read, written and removed
    struct KeychainLog
    {
        QStringList reads;
        QStringList writes;
        QStringList removals;
        // The reads and removals left unanswered, each of which keeps its lookup or removal alive until it answers
        QList<QPointer<QKeychain::Job>> held;
    };

    // Answered in the end, as a keychain that stalls does: a read still waiting when the run ends is counted as leaked,
    // with the lookup it holds
    static void answerHeldReads(KeychainLog& log)
    {
        for (const QPointer<QKeychain::Job>& read : std::as_const(log.held)) {
            if (read) {
                read->emitFinishedWithError(QKeychain::EntryNotFound, qsl("synthetic: the stalled keychain answers at last"));
            }
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    QString currentEntry() const { return CredentialManager::generateServiceName(mProfile, qsl("character")); }

    // Answers every keychain job of the credential stores made until the guard goes, from the event loop: the read of
    // entry - the profile's current one unless named - with readAnswer, holding mSecret when that is NoError, every other
    // read with otherReads, every write as done and every removal with removalAnswer. No readAnswer leaves that read
    // unanswered, and brings the lookup's deadline forward to meet it; no removalAnswer leaves every removal unanswered.
    auto standInForTheKeychain(const std::optional<QKeychain::Error> readAnswer,
                               std::shared_ptr<KeychainLog> log,
                               const QKeychain::Error otherReads = QKeychain::EntryNotFound,
                               const std::optional<QKeychain::Error> removalAnswer = QKeychain::NoError,
                               const QString& entry = QString())
    {
        const QByteArray testMode = qgetenv("MUDLET_TEST_MODE");
        // In test mode the credential store never asks the keychain
        qunsetenv("MUDLET_TEST_MODE");
        CredentialManager::readTextForTesting() = mSecret;
        CredentialManager::jobStartHookForTesting() = [readAnswer, otherReads, removalAnswer, log, entry = entry.isEmpty() ? currentEntry() : entry](QKeychain::Job* job) {
            QKeychain::Error error = QKeychain::NoError;
            if (qobject_cast<QKeychain::DeletePasswordJob*>(job)) {
                log->removals << job->key();
                if (!removalAnswer) {
                    log->held << job;
                    return false;
                }
                error = *removalAnswer;
            } else if (qobject_cast<QKeychain::WritePasswordJob*>(job)) {
                log->writes << job->key();
            } else {
                log->reads << job->key();
                if (job->key() != entry) {
                    error = otherReads;
                } else if (readAnswer) {
                    error = *readAnswer;
                } else {
                    // A lookup's read and its deadline are both children of the lookup's scope
                    if (auto* deadline = job->parent() ? job->parent()->findChild<QTimer*>(Qt::FindDirectChildrenOnly) : nullptr) {
                        deadline->start(50);
                    }
                    log->held << job;
                    return false;
                }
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
        return qScopeGuard([testMode, log]() {
            answerHeldReads(*log);
            CredentialManager::jobStartHookForTesting() = nullptr;
            CredentialManager::readTextForTesting().reset();
            CredentialManager::forgetStoreRefusal();
            testMode.isNull() ? qunsetenv("MUDLET_TEST_MODE") : qputenv("MUDLET_TEST_MODE", testMode);
        });
    }

    static bool migrateToTheProfiles(QSignalSpy& done) { return mudlet::self()->migratePasswordsToProfileStorage() && done.wait(10000); }

public:
    static void initMain()
    {
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        TestSessionBus::start();
#endif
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
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        TestSessionBus::stop();
#endif
        mSavedXdgConfigHome.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdgConfigHome);
    }

    void init()
    {
        CredentialManager::profileStorageOverrideForTesting().reset();
        mudlet::self()->setStorePasswordsSecurely(true);
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, mProfile)));
    }

    void cleanup()
    {
        QVERIFY(QDir(MudletApp::getMudletPath(enums::profileHomePath, mProfile)).removeRecursively());
        for (const QString& profile : std::as_const(mOtherProfiles)) {
            QVERIFY(QDir(MudletApp::getMudletPath(enums::profileHomePath, profile)).removeRecursively());
        }
        mOtherProfiles.clear();
    }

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

    // libsecret says there is no such entry when its unlock prompt is dismissed
    void testAPasswordInALockedKeychainEntryIsReportedAndStaysThere()
    {
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        QVERIFY2(TestSessionBus::sProblem.isEmpty(), qPrintable(TestSessionBus::sProblem));
        if (!TestSessionBus::spDaemon) {
            QVERIFY2(!qEnvironmentVariableIsSet("MUDLET_TEST_REQUIRE_DBUS"), "MUDLET_TEST_REQUIRE_DBUS is set, but dbus-daemon is not installed");
            QSKIP("dbus-daemon is not installed, so there is no private session bus to list a locked entry on");
        }
        const QString connectionName = qsl("PasswordStorageSwitchTest stand-in");
        // Mudlet waits for the answer on the main thread, so it has to come from another
        QThread answering;
        StandInSecretService service(currentEntry());
        service.moveToThread(&answering);
        answering.start();
        const auto stopAnswering = qScopeGuard([&answering, &connectionName]() {
            QDBusConnection::disconnectFromBus(connectionName);
            answering.quit();
            answering.wait();
        });
        QDBusConnection standIn = QDBusConnection::connectToBus(TestSessionBus::sAddress, connectionName);
        QVERIFY2(standIn.isConnected(), qPrintable(standIn.lastError().message()));
        QCOMPARE(TestSessionBus::busId(QDBusConnection::sessionBus()), TestSessionBus::busId(standIn));
        QVERIFY(standIn.registerVirtualObject(qsl("/org/freedesktop/secrets"), &service));
        QVERIFY(standIn.registerService(qsl("org.freedesktop.secrets")));
        addProfiles(1);
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::EntryNotFound, log);
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        // The other profile has no password at all, which is nothing to report
        QCOMPARE(mudlet::self()->passwordsNotMigratedToProfiles(), QStringList{mProfile});
        QVERIFY2(log->removals.isEmpty(), "secure storage was cleared of a password that was never moved");
#else
        QSKIP("only the Secret Service, on Linux and the BSDs, reports a locked entry this way");
#endif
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

    // A file copy is left behind by a save the keychain did not take, so it can be older than the keychain entry
    void testAnOlderFileCopyBehindARefusedKeychainEntryIsNotMoved()
    {
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::AccessDenied, log);
        QVERIFY(CredentialManager::storeCredentialToFile(mProfile, qsl("character"), mOlderFileCopy));
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(log->removals.isEmpty(), "secure storage was cleared of a keychain entry that would not be read");
        QVERIFY2(MudletApp::readProfileData(mProfile, qsl("password")).isEmpty(), "the file's copy was saved in the profile in place of the keychain entry it could not read");
        QVERIFY2(mudlet::self()->passwordsNotMigratedToProfiles().contains(mProfile), "a password the keychain would not hand over was reported as moved");
        QCOMPARE(CredentialManager::retrieveCredentialFromFile(mProfile, qsl("character")), mOlderFileCopy);
    }

    void testAnOlderFileCopyBehindAStalledKeychainReadIsNotMoved()
    {
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(std::nullopt, log);
        QVERIFY(CredentialManager::storeCredentialToFile(mProfile, qsl("character"), mOlderFileCopy));
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(log->removals.isEmpty(), "a removal was queued behind a keychain read that never answered");
        QVERIFY2(MudletApp::readProfileData(mProfile, qsl("password")).isEmpty(), "the file's copy was saved in the profile in place of the keychain entry it could not read");
        QVERIFY2(mudlet::self()->passwordsNotMigratedToProfiles().contains(mProfile), "a password the keychain never handed over was reported as moved");
        QCOMPARE(CredentialManager::retrieveCredentialFromFile(mProfile, qsl("character")), mOlderFileCopy);

        QVERIFY2(!log->held.isEmpty(), "no keychain read was held back, so this test did not stall one");
        answerHeldReads(*log);
        QVERIFY2(std::none_of(log->held.cbegin(),
                              log->held.cend(),
                              [](const QPointer<QKeychain::Job>& read) {
                                  return !read.isNull();
                              }),
                 "a stalled keychain read outlived its answer");
    }

    // The store answers the profile's other reads, so the failed one is that entry's own and may hold a password
    void testAKeychainEntryThatFailsToReadIsReported()
    {
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::OtherError, log);
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(log->reads.contains(currentEntry()), "the keychain entry the password is saved in was never read");
        QVERIFY2(log->removals.isEmpty(), "secure storage was cleared of a keychain entry that would not be read");
        QVERIFY2(mudlet::self()->passwordsNotMigratedToProfiles().contains(mProfile), "a keychain entry that failed to read was reported as moved");
    }

    // Where secure storage keeps passwords when there is no keychain service to ask
    void testWithNoKeychainServiceTheFileCopyMoves()
    {
#if !defined(Q_OS_DARWIN) && !defined(Q_OS_WIN) && !defined(Q_OS_ANDROID)
        // libsecret's answer to every read when no Secret Service is running
        const QKeychain::Error noService = QKeychain::OtherError;
#else
        const QKeychain::Error noService = QKeychain::NoBackendAvailable;
#endif
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(noService, log, noService);
        QVERIFY(CredentialManager::storeCredentialToFile(mProfile, qsl("character"), mOlderFileCopy));
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QCOMPARE(MudletApp::readProfileData(mProfile, qsl("password")), mOlderFileCopy);
        QVERIFY(mudlet::self()->passwordsNotMigratedToProfiles().isEmpty());
        QVERIFY(CredentialManager::retrieveCredentialFromFile(mProfile, qsl("character")).isEmpty());
    }

    // QtKeychain runs one job at a time for the whole process, so a profile's reads wait on those of the profiles ahead of it
    void testEveryProfileIsMovedThroughAKeychainThatAnswersOneJobAtATime()
    {
        addProfiles(5);
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::NoError, log);
        auto queue = std::make_shared<QList<QPointer<QKeychain::Job>>>();
        CredentialManager::jobStartHookForTesting() = [queue](QKeychain::Job* job) {
            // Each lookup is given 200ms from its first read, as long as four of this keychain's answers
            if (qobject_cast<QKeychain::ReadPasswordJob*>(job) && job->parent()) {
                if (auto* deadline = job->parent()->findChild<QTimer*>(Qt::FindDirectChildrenOnly); deadline && !deadline->property("shortened").toBool()) {
                    deadline->setProperty("shortened", true);
                    deadline->start(200);
                }
            }
            queue->append(job);
            return false;
        };
        QTimer keychainAnswers;
        connect(&keychainAnswers, &QTimer::timeout, this, [queue]() {
            while (!queue->isEmpty()) {
                if (const QPointer<QKeychain::Job> job = queue->takeFirst()) {
                    job->emitFinished();
                    return;
                }
            }
        });
        keychainAnswers.start(50);
        const auto answerTheRest = qScopeGuard([queue]() {
            while (!queue->isEmpty()) {
                if (const QPointer<QKeychain::Job> job = queue->takeFirst()) {
                    job->emitFinished();
                }
            }
        });
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(mudlet::self()->passwordsNotMigratedToProfiles().isEmpty(), qPrintable(mudlet::self()->passwordsNotMigratedToProfiles().join(qsl(", "))));
        QCOMPARE(MudletApp::readProfileData(mProfile, qsl("password")), mSecret);
        for (const QString& profile : std::as_const(mOtherProfiles)) {
            QCOMPARE(MudletApp::readProfileData(profile, qsl("password")), mSecret);
        }
    }

    // A keychain that never answers holds up every later job in the process, so the switch gives up after one deadline
    void testAKeychainThatNeverAnswersHoldsTheSwitchForOneDeadlineNotOnePerProfile()
    {
        addProfiles(3);
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::NoError, log);
        CredentialManager::jobStartHookForTesting() = [log](QKeychain::Job* job) {
            if (qobject_cast<QKeychain::ReadPasswordJob*>(job) && job->parent()) {
                if (auto* deadline = job->parent()->findChild<QTimer*>(Qt::FindDirectChildrenOnly); deadline && !deadline->property("shortened").toBool()) {
                    deadline->setProperty("shortened", true);
                    deadline->start(200);
                }
            }
            log->held << job;
            return false;
        };
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);
        QElapsedTimer elapsed;
        elapsed.start();

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(elapsed.elapsed() < 600, qPrintable(qsl("the switch waited %1ms, a deadline for each profile rather than one in total").arg(elapsed.elapsed())));
        QCOMPARE(mudlet::self()->passwordsNotMigratedToProfiles().size(), 4);
        QVERIFY(mudlet::self()->passwordsNotMigratedToProfiles().contains(mProfile));
        for (const QString& profile : std::as_const(mOtherProfiles)) {
            QVERIFY(mudlet::self()->passwordsNotMigratedToProfiles().contains(profile));
        }
        QTest::qWait(50);
        QCOMPARE(toProfiles.count(), 1);
    }

    // In test or portable storage every profile is done before the switch returns, and each must not start the next
    void testWithNoKeychainToWaitOnTheMoveIsAnnouncedOnce()
    {
        addProfiles(2);
        const QByteArray testMode = qgetenv("MUDLET_TEST_MODE");
        qputenv("MUDLET_TEST_MODE", "1");
        const auto restoreTestMode = qScopeGuard([testMode]() {
            testMode.isNull() ? qunsetenv("MUDLET_TEST_MODE") : qputenv("MUDLET_TEST_MODE", testMode);
        });
        const QStringList profiles = QStringList{mProfile} + mOtherProfiles;
        for (const QString& profile : profiles) {
            QVERIFY(CredentialManager::storeCredentialToFile(profile, qsl("character"), mSecret));
        }
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY(mudlet::self()->migratePasswordsToProfileStorage());
        QTest::qWait(50);

        QCOMPARE(toProfiles.count(), 1);
        QVERIFY(mudlet::self()->passwordsNotMigratedToProfiles().isEmpty());
        for (const QString& profile : profiles) {
            QCOMPARE(MudletApp::readProfileData(profile, qsl("password")), mSecret);
        }
    }

    // Before 4.20.0 the password was kept in the keychain as "Mudlet profile", keyed by the profile's name
    void testAPasswordInThePre420KeychainEntryMovesIntoTheProfile()
    {
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::NoError, log, QKeychain::EntryNotFound, QKeychain::NoError, mProfile);
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QCOMPARE(MudletApp::readProfileData(mProfile, qsl("password")), mSecret);
        QVERIFY(mudlet::self()->passwordsNotMigratedToProfiles().isEmpty());
        QTRY_VERIFY2(log->removals.contains(mProfile), "the password was copied into the profile but left in the pre-4.20.0 keychain entry");
        QVERIFY2(log->writes.isEmpty(), qPrintable(qsl("the password was written back to the keychain: %1").arg(log->writes.join(qsl(", ")))));
        QVERIFY2(CredentialManager::retrieveCredentialFromFile(mProfile, qsl("character")).isEmpty(), "the password was copied into the profile but left in the encrypted file");
    }

    void testAPasswordInThePre420KeychainEntryThatCannotBeSavedInTheProfileStaysInSecureStorage()
    {
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileDataItemPath, mProfile, qsl("password"))));
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::NoError, log, QKeychain::EntryNotFound, QKeychain::NoError, mProfile);
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(mudlet::self()->passwordsNotMigratedToProfiles().contains(mProfile), "a password that could not be saved in the profile was reported as moved");
        QVERIFY2(!log->removals.contains(currentEntry()), "secure storage was cleared of a password the profile could not take");
        QCOMPARE(CredentialManager::retrieveCredentialFromFile(mProfile, qsl("character")), mSecret);
    }

    void testASwitchBackWaitsUntilThePasswordsAreOutOfSecureStorage()
    {
        addProfiles(1);
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::NoError, log, QKeychain::EntryNotFound, std::nullopt);
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY(mudlet::self()->migratePasswordsToProfileStorage());
        QTRY_VERIFY(!log->held.isEmpty());
        QTest::qWait(100);

        QVERIFY2(toProfiles.isEmpty(), "the move was said to be done while a password was still being removed from secure storage");
        QVERIFY2(!mudlet::self()->migratePasswordsToSecureStorage(), "a switch back started while a password was still being removed from secure storage");
        QElapsedTimer waited;
        waited.start();
        while (toProfiles.isEmpty() && waited.elapsed() < 10000) {
            for (const QPointer<QKeychain::Job>& removal : std::exchange(log->held, {})) {
                if (removal) {
                    removal->emitFinished();
                }
            }
            QTest::qWait(10);
        }
        QVERIFY2(!toProfiles.isEmpty(), "the migration never said it was done");
        QTest::qWait(50);
        QCOMPARE(toProfiles.count(), 1);
        QCOMPARE(MudletApp::readProfileData(mProfile, qsl("password")), mSecret);
        QVERIFY(mudlet::self()->passwordsNotMigratedToProfiles().isEmpty());
    }

    // The current entry is the newest copy, so an older one read after it failed must not stand in for it
    void testAnOlderKeychainEntryBehindOneThatFailsToReadIsNotMoved()
    {
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::OtherError, log, QKeychain::NoError);
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(MudletApp::readProfileData(mProfile, qsl("password")).isEmpty(), "an older keychain entry was saved in the profile in place of the one that failed to read");
        QVERIFY2(log->removals.isEmpty(), "secure storage was cleared of a keychain entry that would not be read");
        QVERIFY2(mudlet::self()->passwordsNotMigratedToProfiles().contains(mProfile), "a keychain entry that failed to read was reported as moved");
    }

    void testAPasswordTheKeychainWillNotRemoveIsReported()
    {
        auto log = std::make_shared<KeychainLog>();
        const auto keychain = standInForTheKeychain(QKeychain::NoError, log, QKeychain::EntryNotFound, QKeychain::AccessDenied);
        QSignalSpy toProfiles(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles);

        QVERIFY2(migrateToTheProfiles(toProfiles), "the migration never said it was done");

        QVERIFY2(log->removals.contains(currentEntry()), "the keychain was never asked to remove the password");
        QVERIFY2(mudlet::self()->passwordsNotMigratedToProfiles().contains(mProfile), "a password the keychain would not remove was reported as moved out of it");
    }
};

#include "PasswordStorageSwitchTest.moc"
MUDLET_GROUPED_TEST_MAIN(PasswordStorageSwitchTest)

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
 * Covers the bookkeeping behind "Install" in the package manager's Explore
 * view - dlgPackageManager::slot_installPackageFromRepository(), which downloads
 * every selected package and then installs the batch once the last one has
 * landed - and the repository index refresh it starts when a selection cannot
 * be resolved from the cached index, dlgPackageManager::downloadRepositoryIndex().
 *
 * Nothing but that button starts one, so there is no Lua entry point and the
 * busted suite cannot reach any of it. What decides when the batch is finished
 * is a single counter shared between the reply handlers, and the tests here pin
 * down the ends of it that are easiest to get wrong: a download that fails, a
 * selection the repository index cannot answer for, one whose file cannot be
 * opened for writing, and a reply landing while the loop is stopped inside a
 * later selection's warning box. A counter left short of zero leaves the modal
 * "Downloading packages..." dialog up for the rest of the session, on top of a
 * profile the user can no longer click on.
 *
 * The index refresh tests (#10217) check that the cached mpkg.packages.json, which
 * the Explore view is filled from, is replaced only by an index that arrived
 * whole: a refresh that fails, is answered with something else, or is cut off by
 * closing the dialog must leave it as it was.
 *
 * The downloads are pointed at a stub standing in as an HTTP proxy rather than
 * at github.com: an application proxy is the one place a QNetworkAccessManager
 * built with no seam for a test can still be redirected, and it means these
 * tests neither reach the network nor depend on a name resolving. To answer an
 * index refresh the stub opens the tunnel and terminates its TLS itself.
 *
 * A real profile rather than a bare Host, because the dialog connects to
 * mpHost->mainConsoleView() in its constructor and installs into a profile directory.
 *
 * Run with: ctest -R PackageRepositoryDownloadTest -V
 */

#include <QtTest/QtTest>

#include <QDir>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkProxyFactory>
#include <QRegularExpression>
#include <QPointer>
#include <QProgressDialog>
#include <QScopeGuard>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslSocket>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTimer>
#include <chrono>

#include "Host.h"
#include "LoopbackTlsCertificate.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TelnetServerStub.h"
#include "dlgPackageManager.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// Stands in as the HTTP proxy every download in this file is pointed at. The
// package URLs are https, so what a real proxy would see first is a CONNECT
// establishing the tunnel - which is exactly the point at which this one either
// hangs up or says nothing at all, or else opens the tunnel and answers the
// request inside it itself.
class StubProxy : public QTcpServer
{
    Q_OBJECT

public:
    enum class Answer {
        // hang up as soon as the connection is accepted, before the tunnel
        // request is even read, so the reply fails as soon as it is made - a
        // machine that is online but cannot reach the repository
        Refuse,
        // accept and then say nothing, so the download stays in flight until
        // the request's own 30s transfer timeout, which outlasts these tests
        Stall,
        // open the tunnel and answer whatever is asked inside it with a 200
        // carrying the body given to serve()
        Serve,
    };

    explicit StubProxy(QObject* parent = nullptr)
    : QTcpServer(parent)
    {
    }

    void setAnswer(const Answer answer) { mAnswer = answer; }

    void serve(const QByteArray& body)
    {
        mAnswer = Answer::Serve;
        mBody = body;
    }

    QNetworkProxy asApplicationProxy() const { return QNetworkProxy(QNetworkProxy::HttpProxy, qsl("127.0.0.1"), serverPort()); }

protected:
    void incomingConnection(const qintptr socketDescriptor) override
    {
        auto* socket = new QSslSocket(this);
        socket->setSocketDescriptor(socketDescriptor);
        connect(socket, &QSslSocket::disconnected, socket, &QObject::deleteLater);
        if (mAnswer == Answer::Refuse) {
            socket->disconnectFromHost();
        } else if (mAnswer == Answer::Serve) {
            socket->setLocalCertificate(QSslCertificate(QByteArray(csmLoopbackCertificatePem)));
            socket->setPrivateKey(QSslKey(QByteArray(csmLoopbackPrivateKeyPem), QSsl::Rsa));
            connect(socket, &QSslSocket::readyRead, this, [this, socket]() {
                answerRequest(socket);
            });
        }
    }

private:
    void answerRequest(QSslSocket* socket)
    {
        const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
        if (!request.contains("\r\n\r\n")) {
            socket->setProperty("request", request);
            return;
        }
        socket->setProperty("request", QByteArray());
        if (request.startsWith("CONNECT ")) {
            socket->write("HTTP/1.1 200 Connection established\r\n\r\n");
            socket->flush();
            socket->startServerEncryption();
            return;
        }
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " + QByteArray::number(mBody.size()) + "\r\nConnection: close\r\n\r\n");
        socket->write(mBody);
        socket->flush();
        socket->disconnectFromHost();
    }

    Answer mAnswer = Answer::Refuse;
    QByteArray mBody;
};

// Closes any message box that appears, recording what it said. The download
// failure path reports itself with a static QMessageBox::warning(), which spins
// a nested event loop inside the reply handler and would otherwise stop the
// test dead - and what it said is worth keeping, since it is the proof that the
// download was really attempted and really failed.
class MessageBoxDismisser : public QObject
{
    Q_OBJECT

public:
    explicit MessageBoxDismisser(QObject* parent = nullptr)
    : QObject(parent)
    {
        mSinceStart.start();
        connect(&mTimer, &QTimer::timeout, this, &MessageBoxDismisser::dismissAny);
        mTimer.start(25ms);
    }

    // Leaves a box that is on its own up until another is stacked on top of it,
    // for at most this long. Answering a lone box is what would let the run
    // continue past the very nesting a test is waiting to observe, and how long
    // the event that stacks the second one takes is not something a loaded CI
    // runner - or a developer's machine - holds to any fixed figure. The cap is
    // there so a stack that never comes ends the test rather than hanging it.
    void setWaitForStacking(std::chrono::milliseconds maxWait) { mWaitForStackingMs = maxWait.count(); }

    // Whether two boxes were ever open at once while that wait was in force, i.e.
    // whether the nesting actually happened rather than the cap running out
    bool sawStacking() const { return mSawStacking; }

    // Whether the progress dialog was ever seen gone while a warning box was
    // still up. finishBatch() is what takes that dialog down, and every warning
    // here is raised from inside the loop that finishBatch() ends, so a true
    // means the batch was wound up while the loop was still stopped one frame
    // further in - the failure the nesting tests exist to catch.
    bool progressGoneWhileBoxUp() const { return mProgressGoneWhileBoxUp; }

    QStringList seen() const { return mSeen; }

private:
    void dismissAny()
    {
        const auto widgets = QApplication::topLevelWidgets();
        QList<QMessageBox*> visible;
        for (QWidget* widget : widgets) {
            auto* box = qobject_cast<QMessageBox*>(widget);
            if (box && box->isVisible()) {
                visible << box;
            }
        }
        if (visible.size() >= 2) {
            mSawStacking = true;
        }
        if (!visible.isEmpty() && !mProgressGoneWhileBoxUp) {
            // allWidgets() rather than the top-level list above: the progress
            // dialog is parented to the package manager, so it need not be
            // enumerated as a window of its own.
            bool progressUp = false;
            for (QWidget* widget : QApplication::allWidgets()) {
                auto* progress = qobject_cast<QProgressDialog*>(widget);
                if (progress && progress->isVisible()) {
                    progressUp = true;
                    break;
                }
            }
            mProgressGoneWhileBoxUp = !progressUp;
        }

        const qint64 now = mSinceStart.elapsed();
        for (QMessageBox* box : visible) {
            mFirstSeen.insert(box, mFirstSeen.value(box, now));
        }

        // Which box is on top, asked of the modal stack Qt keeps rather than
        // worked out from when this timer first saw each one. Two boxes routinely
        // turn up inside a single 25ms poll - a reply failing inside a warning's
        // own event loop does exactly that - and then they share a timestamp, so
        // the tie falls to the order QApplication::topLevelWidgets() returns,
        // which is not defined. That is a coin flip, and it decided the recorded
        // order of the nesting test below often enough to fail it about six runs
        // in ten. activeModalWidget() is the innermost modal by construction.
        auto* newest = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!newest || !visible.contains(newest)) {
            // Not one of ours on top (the progress dialog is modal too). With a
            // single box up there is no ambiguity left to resolve; with more,
            // wait rather than guess.
            newest = (visible.size() == 1) ? visible.constFirst() : nullptr;
        }
        if (!newest) {
            return;
        }

        // Still waiting for the interleaving under test and nothing has stacked
        // yet: leave the one box that is up alone. Answering it is what would let
        // the run continue past the very nesting it is here to observe. Once a
        // stack has been seen the wait is spent, so the boxes that unwind
        // afterwards are not held for it a second time.
        if (!mSawStacking && mWaitForStackingMs > 0 && visible.size() < 2 && now - mFirstSeen.value(newest) < mWaitForStackingMs) {
            return;
        }

        // Answering the innermost is what unwinds the stack: an outer box cannot
        // return until the one inside it has, so this records them top down.
        mSeen << newest->text();
        mFirstSeen.remove(newest);
        newest->done(QMessageBox::Ok);
    }

    QTimer mTimer;
    QElapsedTimer mSinceStart;
    QHash<QMessageBox*, qint64> mFirstSeen;
    qint64 mWaitForStackingMs = 0;
    bool mSawStacking = false;
    bool mProgressGoneWhileBoxUp = false;
    QStringList mSeen;
};

// Records the URL of every request any network manager makes, whoever owns the manager, while still
// pointing them all at the stub proxy - a count of managers would miss one that is shared or unparented
class RequestRecorder
{
public:
    RequestRecorder()
    : mProxy(QNetworkProxy::applicationProxy())
    {
        // Owned, and deleted when replaced, by Qt
        QNetworkProxyFactory::setApplicationProxyFactory(new Forwarder(this));
    }

    ~RequestRecorder() { QNetworkProxy::setApplicationProxy(mProxy); }

    QStringList iconRequests() const
    {
        QStringList icons;
        for (const QString& url : mUrls) {
            if (url.startsWith(qsl("https://github.com/Mudlet/mudlet-package-repository/raw/refs/heads/main/")) && !url.contains(qsl("/packages/"))) {
                icons << url;
            }
        }
        return icons;
    }

private:
    class Forwarder : public QNetworkProxyFactory
    {
    public:
        explicit Forwarder(RequestRecorder* recorder)
        : mpRecorder(recorder)
        {
        }

        QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery& query) override
        {
            mpRecorder->mUrls << query.url().toString();
            return {mpRecorder->mProxy};
        }

    private:
        RequestRecorder* mpRecorder;
    };

    QNetworkProxy mProxy;
    QStringList mUrls;
};

class PackageRepositoryDownloadTest : public QObject
{
    Q_OBJECT

private:
    TelnetServerStub* mpServer = nullptr;
    StubProxy* mpProxy = nullptr;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("PackageRepositoryDownload-Test");
    const QString mLocalhost = qsl("localhost");
    QString mPort;
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    QSslConfiguration mOriginalSslConfiguration;

    QString profileHome() const { return MudletApp::getMudletPath(enums::profileHomePath, mProfileName); }

    // The repository index the package manager caches beside the profile, which
    // its constructor reads to fill the Explore view. Seeding it is what puts a
    // package in that list without a byte crossing the network.
    bool writeRepositoryIndex(const QJsonArray& packages) const
    {
        QFile file(qsl("%1/mpkg.packages.json").arg(profileHome()));
        if (!file.open(QIODevice::WriteOnly)) {
            return false;
        }
        QJsonObject root;
        root.insert(qsl("packages"), packages);
        return file.write(QJsonDocument(root).toJson()) > 0;
    }

    QByteArray readRepositoryIndex() const
    {
        QFile file(qsl("%1/mpkg.packages.json").arg(profileHome()));
        if (!file.open(QIODevice::ReadOnly)) {
            return QByteArray();
        }
        return file.readAll();
    }

    static QJsonObject repositoryEntry(const QString& name, const QString& fileName)
    {
        QJsonObject entry;
        entry.insert(qsl("mpackage"), name);
        entry.insert(qsl("filename"), fileName);
        entry.insert(qsl("version"), qsl("1.0.0"));
        entry.insert(qsl("title"), name);
        entry.insert(qsl("description"), qsl("a package that exists only in this test"));
        entry.insert(qsl("author"), qsl("PackageRepositoryDownloadTest"));
        return entry;
    }

    // A dialog showing the Explore view - the only view whose Install button
    // downloads anything - with the given packages listed in it.
    dlgPackageManager* openManagerListing(const QJsonArray& packages)
    {
        if (!writeRepositoryIndex(packages)) {
            return nullptr;
        }
        auto* manager = new dlgPackageManager(nullptr, mpHost);
        manager->pushButton_explore->click();
        return manager;
    }

    // Selects without making anything the current item: the current item is
    // what starts an icon download, and that is a second network request with
    // nothing to do with what is being tested here.
    static bool selectPackages(dlgPackageManager* manager, const QStringList& names)
    {
        if (!manager) {
            return false;
        }
        for (const QString& name : names) {
            const auto items = manager->packageList->findItems(name, Qt::MatchExactly);
            if (items.size() != 1) {
                return false;
            }
            items.constFirst()->setSelected(true);
        }
        return manager->packageList->selectedItems().size() == names.size();
    }

    // A QProgressDialog is disposed of with deleteLater(), and a DeferredDelete
    // posted at the event loop level already being run is not delivered by a
    // plain processEvents() - so ask for it by name.
    static bool settle()
    {
        qApp->processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return true;
    }

    static bool downloadDialogStillUp(dlgPackageManager* manager) { return manager && !manager->findChildren<QProgressDialog*>().isEmpty(); }

    // How many file descriptors this process holds on 'path'. The descriptor is
    // what matters for the half-written package, and counting it holds whether or
    // not the QFile is still reachable from the dialog.
    //
    // Matched as a prefix because the kernel renders a descriptor still held on an
    // unlinked file as "<path> (deleted)"; an exact comparison would score that
    // zero and pass the test for the one leak it is least able to afford to miss.
    static int openHandlesFor(const QString& path)
    {
        int count = 0;
        const QDir descriptors(qsl("/proc/self/fd"));
        const auto entries = descriptors.entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
        for (const QString& entry : entries) {
            if (QFile::symLinkTarget(descriptors.absoluteFilePath(entry)).startsWith(path)) {
                ++count;
            }
        }
        return count;
    }

    // What an index refresh left of its own beside the profile: a named temporary
    // file, or a descriptor still held on the index or on the unnamed temporary
    // file Linux can write it through first ("<dir>/#<inode> (deleted)" in /proc),
    // which no directory listing shows.
    QStringList indexRefreshLeftovers() const
    {
        QStringList leftovers = QDir(profileHome()).entryList({qsl("mpkg.packages.json?*")}, QDir::Files | QDir::Hidden);
        const int handles = openHandlesFor(qsl("%1/mpkg.packages.json").arg(profileHome())) + openHandlesFor(qsl("%1/#").arg(profileHome()));
        if (handles > 0) {
            leftovers << qsl("%1 open file descriptor(s)").arg(handles);
        }
        return leftovers;
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        QVERIFY(mConfigDir.isValid());
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0); // ephemeral OS-assigned port avoids collisions across concurrent test runs
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        mpHost = TestProfile::create(mProfileName, mLocalhost, mPort);
        QVERIFY2(mpHost, "No active host after profile creation");

        mpProxy = new StubProxy(qApp);
        QVERIFY2(mpProxy->listen(QHostAddress::LocalHost, 0), "Could not start the stub proxy the downloads are pointed at");
        QNetworkProxy::setApplicationProxy(mpProxy->asApplicationProxy());

        // The stub answers for raw.githubusercontent.com with a certificate issued to localhost
        mOriginalSslConfiguration = QSslConfiguration::defaultConfiguration();
        QSslConfiguration configuration = mOriginalSslConfiguration;
        configuration.setPeerVerifyMode(QSslSocket::VerifyNone);
        QSslConfiguration::setDefaultConfiguration(configuration);
    }

    void cleanupTestCase()
    {
        QSslConfiguration::setDefaultConfiguration(mOriginalSslConfiguration);
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        delete mpProxy;
        mpProxy = nullptr;
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            QDir(profileHome()).removeRecursively();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // A download that fails still has to end the batch: the count reaches zero,
    // and the modal progress dialog closes. One package is enough, since the
    // count then has a single step to make and zero is the only value that ends
    // the batch - a count decremented twice for one download steps over it.
    void test_aFailedDownloadEndsTheBatch()
    {
        mpProxy->setAnswer(StubProxy::Answer::Refuse);
        MessageBoxDismisser dismisser;

        QPointer<dlgPackageManager> manager = openManagerListing({repositoryEntry(qsl("failing-package"), qsl("failing-package.mpackage"))});
        QVERIFY2(selectPackages(manager, {qsl("failing-package")}), "The package under test was not listed in the Explore view");

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));
        QVERIFY2(downloadDialogStillUp(manager), "No progress dialog was raised for the download");

        QTRY_VERIFY_WITH_TIMEOUT(!dismisser.seen().isEmpty(), 15s);
        QVERIFY2(dismisser.seen().constFirst().contains(qsl("failing-package")), "The reported failure was not the one this test arranged");

        QTRY_VERIFY_WITH_TIMEOUT(settle() && !downloadDialogStillUp(manager), 15s);
        QVERIFY2(manager->findChildren<QNetworkAccessManager*>().isEmpty(), "The batch's network manager outlived the batch");

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // The words the network gave are what a player can quote when asking for help
    void test_aFailedDownloadSaysWhatTheNetworkSaid()
    {
        mpProxy->setAnswer(StubProxy::Answer::Refuse);
        MessageBoxDismisser dismisser;

        QPointer<dlgPackageManager> manager = openManagerListing({repositoryEntry(qsl("unreachable-package"), qsl("unreachable-package.mpackage"))});
        QVERIFY2(selectPackages(manager, {qsl("unreachable-package")}), "The package under test was not listed in the Explore view");
        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(!dismisser.seen().isEmpty(), 15s);
        const QString message = dismisser.seen().constFirst();
        const QRegularExpressionMatch reason = QRegularExpression(qsl("network error: (.+)$")).match(message);
        QVERIFY2(reason.hasMatch() && !reason.captured(1).trimmed().isEmpty(), qPrintable(qsl("The failure does not say what the network reported: %1").arg(message)));

        QTRY_VERIFY_WITH_TIMEOUT(settle() && !downloadDialogStillUp(manager), 15s);
        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // A selected package the repository index cannot answer for never gets as far
    // as a request, so no reply will ever end the batch on its behalf: the count
    // has to be settled where the selection is refused, and the batch closed after
    // the loop. An entry with no filename is how the index produces one.
    void test_aPackageWithNothingToDownloadEndsTheBatch()
    {
        mpProxy->setAnswer(StubProxy::Answer::Refuse);
        MessageBoxDismisser dismisser;

        QPointer<dlgPackageManager> manager = openManagerListing({repositoryEntry(qsl("nameless-package"), QString())});
        QVERIFY2(selectPackages(manager, {qsl("nameless-package")}), "The package under test was not listed in the Explore view");

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(!dismisser.seen().isEmpty(), 15s);
        QVERIFY2(dismisser.seen().constFirst().contains(qsl("nameless-package")), "The reported failure was not the one this test arranged");

        QTRY_VERIFY_WITH_TIMEOUT(settle() && !downloadDialogStillUp(manager), 15s);

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // The file a download is written into is a child of the dialog, so closing the
    // package manager mid-download takes it, and its handle on the half-written
    // package, with it. The reply handler that would otherwise dispose of it has
    // the dialog for its context object and never runs once the dialog is gone.
    void test_closingMidDownloadReleasesTheDownloadFile()
    {
        mpProxy->setAnswer(StubProxy::Answer::Stall);
        MessageBoxDismisser dismisser;

        QPointer<dlgPackageManager> manager = openManagerListing({repositoryEntry(qsl("stalled-package"), qsl("stalled-package.mpackage"))});
        QVERIFY2(selectPackages(manager, {qsl("stalled-package")}), "The package under test was not listed in the Explore view");

        const QString downloadPath = qsl("%1/stalled-package.mpackage").arg(profileHome());
        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        // Ownership is assertable everywhere; the descriptor below only on Linux
        QCOMPARE(manager->findChildren<QFile*>().size(), 1);
#ifdef Q_OS_LINUX
        QCOMPARE(openHandlesFor(downloadPath), 1); // the download file is open, i.e. the download really did start
#endif

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);

#ifdef Q_OS_LINUX
        QCOMPARE(openHandlesFor(downloadPath), 0);
#endif
    }

    // The third way a selection can end without a download: its file cannot be
    // opened for writing. Like the refusals it has no reply to end the batch on
    // its behalf, and unlike them it used to say nothing at all, so the progress
    // dialog was the only thing the user had to go on. A directory sitting where
    // the download wants to write is a portable way to make open() fail.
    void test_aPackageThatCannotBeWrittenEndsTheBatch()
    {
        mpProxy->setAnswer(StubProxy::Answer::Stall);
        MessageBoxDismisser dismisser;

        const QString downloadPath = qsl("%1/blocked-package.mpackage").arg(profileHome());
        QVERIFY(QDir().mkpath(downloadPath));

        QPointer<dlgPackageManager> manager = openManagerListing({repositoryEntry(qsl("blocked-package"), qsl("blocked-package.mpackage"))});
        QVERIFY2(selectPackages(manager, {qsl("blocked-package")}), "The package under test was not listed in the Explore view");

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(!dismisser.seen().isEmpty(), 15s);
        QVERIFY2(dismisser.seen().constFirst().contains(qsl("blocked-package")), "The reported failure was not the one this test arranged");

        QTRY_VERIFY_WITH_TIMEOUT(settle() && !downloadDialogStillUp(manager), 15s);

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
        QVERIFY(QDir(downloadPath).removeRecursively());
    }

    // A download that arrives but will not install says why in the dialog's own notice
    void test_aDownloadThatWillNotInstallSaysWhy()
    {
        mpProxy->serve(QByteArrayLiteral("not a package archive"));

        QPointer<dlgPackageManager> manager = openManagerListing({repositoryEntry(qsl("unreadable-package"), qsl("unreadable-package.mpackage"))});
        QVERIFY2(selectPackages(manager, {qsl("unreadable-package")}), "The package under test was not listed in the Explore view");
        auto* notice = manager->findChild<QLabel*>(qsl("notificationAreaMessageBox"));
        QVERIFY2(notice, "SETUP: the dialog has no notice to read");

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));
        QTRY_VERIFY_WITH_TIMEOUT(settle() && !downloadDialogStillUp(manager), 15s);

        const QString shown = notice->text();
        const QString reason = shown.section(qsl("Failed to install unreadable-package: "), 1).trimmed();
        QVERIFY2(!reason.isEmpty(), qPrintable(qsl("The notice does not give a reason after the package's name: %1").arg(shown)));

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // A refusal's warning box runs an event loop, so a download started by an
    // earlier selection can finish while the loop is stopped inside it. What
    // stops that from ending the batch early - tearing down the progress dialog
    // and resetting the package list while the loop is still holding pointers
    // into it - is that a refusal counts itself only after its box closes, so
    // its own selection is still outstanding for as long as the box is up, and
    // the count cannot be zero.
    //
    // Three selections, with the refusal in the middle: the last one is the one
    // that would be run against a torn-down batch, so it reporting its own
    // failure is what says the loop came through the middle one intact.
    void test_aReplyFinishingInsideARefusalDoesNotEndTheBatchEarly()
    {
        mpProxy->setAnswer(StubProxy::Answer::Refuse);
        MessageBoxDismisser dismisser;
        // Hold the refusal's box open until the download's failure is stacked on
        // top of it, rather than for a fixed stretch and hoping the reply lands
        // inside it. The loop is stopped inside that box for exactly as long as
        // the box is up, so waiting on the stack itself is what makes the order
        // below causal instead of a race against how fast a refused connection
        // comes back - which varies enough to fail this outright, roughly six
        // runs in ten locally, never mind on a shared CI runner.
        dismisser.setWaitForStacking(20s);

        QPointer<dlgPackageManager> manager = openManagerListing({repositoryEntry(qsl("a-first-download"), qsl("a-first-download.mpackage")),
                                                                  repositoryEntry(qsl("b-nameless-refusal"), QString()),
                                                                  repositoryEntry(qsl("c-second-download"), qsl("c-second-download.mpackage"))});
        QVERIFY2(selectPackages(manager, {qsl("a-first-download"), qsl("b-nameless-refusal"), qsl("c-second-download")}), "The packages under test were not listed in the Explore view");

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(settle() && dismisser.seen().size() == 3, 30s);

        // Without this the run could come out green having never stacked one box
        // inside another, which is the whole of what it is here to exercise. The
        // wait above is capped, so this is also what separates "the reply never
        // landed inside the refusal" from the ordering failures below.
        QVERIFY2(dismisser.sawStacking(), "No two warnings were ever open at once, so nothing finished inside the refusal and the case under test never happened");

        // Recorded newest first, so the first download's failure coming out ahead
        // of the refusal that was already on screen is what pins the nesting: the
        // only event loop it could have been delivered in is that refusal's
        QVERIFY2(dismisser.seen().at(0).contains(qsl("a-first-download")), "The first download did not fail inside the refusal's warning");
        QVERIFY2(dismisser.seen().at(1).contains(qsl("b-nameless-refusal")), "The refusal's warning was not the one underneath");
        QVERIFY2(dismisser.seen().at(2).contains(qsl("c-second-download")), "The selection after the refusal was never processed");

        QTRY_VERIFY_WITH_TIMEOUT(settle() && !downloadDialogStillUp(manager), 15s);

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // The same nesting, with the refusal last. That ordering is what actually
    // puts the bookkeeping at risk, and the case above cannot: with the refusal
    // in the middle the selections after it are still outstanding, so the count
    // cannot reach zero inside its box however the refusal counts itself, and
    // moving that count to before the box leaves every assertion there green.
    //
    // Last, every other selection has already been counted, so a refusal that
    // counted itself before showing its box would take the count to zero the
    // moment a download failed inside that box - running finishBatch() there,
    // which closes the progress dialog, drops the network manager and resets the
    // package list while the loop is still stopped one frame further in. The
    // progress dialog still being up at the instant the two boxes are stacked is
    // what says that did not happen.
    void test_aRefusalLastKeepsTheBatchOpenUntilItsBoxCloses()
    {
        mpProxy->setAnswer(StubProxy::Answer::Refuse);
        MessageBoxDismisser dismisser;
        dismisser.setWaitForStacking(20s);

        QPointer<dlgPackageManager> manager = openManagerListing({repositoryEntry(qsl("a-first-download"), qsl("a-first-download.mpackage")),
                                                                  repositoryEntry(qsl("b-second-download"), qsl("b-second-download.mpackage")),
                                                                  repositoryEntry(qsl("c-nameless-refusal"), QString())});
        QVERIFY2(selectPackages(manager, {qsl("a-first-download"), qsl("b-second-download"), qsl("c-nameless-refusal")}), "The packages under test were not listed in the Explore view");

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(settle() && dismisser.seen().size() == 3, 30s);

        QVERIFY2(dismisser.sawStacking(), "No two warnings were ever open at once, so nothing finished inside the refusal and the case under test never happened");
        QVERIFY2(!dismisser.progressGoneWhileBoxUp(), "The batch was wound up while the loop was still stopped inside the refusal's warning");

        QTRY_VERIFY_WITH_TIMEOUT(settle() && !downloadDialogStillUp(manager), 15s);

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // A refusal's warning box runs an event loop, and a script installing or
    // removing a package inside it rebuilds the list the selection was taken
    // from, freeing its items. The selections after the box still have to be
    // the packages the user picked.
    void test_aListRebuiltInsideARefusalStillDownloadsTheRestOfTheSelection()
    {
        mpProxy->setAnswer(StubProxy::Answer::Refuse);
        MessageBoxDismisser dismisser;
        // Holds the lone refusal box up long enough for the rebuild below to
        // happen inside it; nothing stacks on it, so the cap is what ends it
        dismisser.setWaitForStacking(1s);

        QPointer<dlgPackageManager> manager =
                openManagerListing({repositoryEntry(qsl("a-nameless-refusal"), QString()), repositoryEntry(qsl("b-after-the-rebuild"), qsl("b-after-the-rebuild.mpackage"))});
        QVERIFY2(selectPackages(manager, {qsl("a-nameless-refusal"), qsl("b-after-the-rebuild")}), "The packages under test were not listed in the Explore view");

        bool rebuiltInsideTheBox = false;
        QTimer rebuilder;
        connect(&rebuilder, &QTimer::timeout, this, [this, &rebuiltInsideTheBox]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!rebuiltInsideTheBox && box && box->text().contains(qsl("a-nameless-refusal"))) {
                rebuiltInsideTheBox = true;
                emit mpHost->signal_packageListChanged();
            }
        });
        rebuilder.start(5ms);

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(settle() && dismisser.seen().size() == 2, 30s);
        QVERIFY2(rebuiltInsideTheBox, "The package list was never rebuilt while the refusal was up, so the case under test never happened");
        QVERIFY2(dismisser.seen().at(1).contains(qsl("b-after-the-rebuild")), "The selection after the rebuild was not the package that was picked");

        QTRY_VERIFY_WITH_TIMEOUT(settle() && !downloadDialogStillUp(manager), 15s);

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // A selection the index cannot answer for sends the package manager to fetch
    // a fresh index. When that fetch fails the index already on disk is still
    // the best there is, and it is what the Explore view is filled from next time.
    void test_aFailedIndexRefreshKeepsTheCachedIndex_10217()
    {
        mpProxy->setAnswer(StubProxy::Answer::Refuse);
        MessageBoxDismisser dismisser;

        QPointer<dlgPackageManager> manager =
                openManagerListing({repositoryEntry(qsl("a-unanswerable-package"), QString()), repositoryEntry(qsl("b-cached-package"), qsl("b-cached-package.mpackage"))});
        const QByteArray cachedIndex = readRepositoryIndex();
        QVERIFY2(!cachedIndex.isEmpty(), "The repository index was not seeded");
        QVERIFY2(selectPackages(manager, {qsl("a-unanswerable-package")}), "The package under test was not listed in the Explore view");

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(!dismisser.seen().isEmpty(), 15s);
        QVERIFY2(dismisser.seen().constFirst().contains(qsl("a-unanswerable-package")), "The reported failure was not the one this test arranged");
        // the refresh's network manager is disposed of by the handler that ends it
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager->findChildren<QNetworkAccessManager*>().isEmpty(), 15s);

        QCOMPARE(readRepositoryIndex(), cachedIndex);
        const QStringList leftovers = indexRefreshLeftovers();
        QVERIFY2(leftovers.isEmpty(), qPrintable(qsl("The failed refresh left files behind: %1").arg(leftovers.join(qsl(", ")))));

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    void test_aSuccessfulIndexRefreshReplacesTheCachedIndex_10217()
    {
        if (!QSslSocket::supportsSsl()) {
            QSKIP("no TLS backend to answer the https refresh with");
        }
        QJsonObject refreshed;
        refreshed.insert(qsl("packages"), QJsonArray{repositoryEntry(qsl("a-unanswerable-package"), QString()), repositoryEntry(qsl("c-refreshed-package"), qsl("c-refreshed-package.mpackage"))});
        const QByteArray refreshedIndex = QJsonDocument(refreshed).toJson();
        mpProxy->serve(refreshedIndex);
        MessageBoxDismisser dismisser;

        QPointer<dlgPackageManager> manager =
                openManagerListing({repositoryEntry(qsl("a-unanswerable-package"), QString()), repositoryEntry(qsl("b-cached-package"), qsl("b-cached-package.mpackage"))});
        QVERIFY2(readRepositoryIndex() != refreshedIndex, "The seeded index is already the one the refresh serves");
        QVERIFY2(selectPackages(manager, {qsl("a-unanswerable-package")}), "The package under test was not listed in the Explore view");

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(!dismisser.seen().isEmpty(), 15s);
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager->findChildren<QNetworkAccessManager*>().isEmpty(), 15s);

        QCOMPARE(readRepositoryIndex(), refreshedIndex);
        const QStringList leftovers = indexRefreshLeftovers();
        QVERIFY2(leftovers.isEmpty(), qPrintable(qsl("The refresh left files behind: %1").arg(leftovers.join(qsl(", ")))));

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    void test_aRefreshAnsweredWithSomethingOtherThanAnIndexKeepsTheCachedIndex_10217_data()
    {
        QTest::addColumn<QByteArray>("body");
        // A captive portal or a proxy can answer the refresh with a page of its own and a success status
        QTest::newRow("captive portal page") << QByteArrayLiteral("<html><body>Sign in to the network to continue</body></html>");
        // Valid JSON, but not an index: the reader would refuse it and leave the Explore view empty
        QTest::newRow("JSON without a packages array") << QByteArrayLiteral(R"({"message":"API rate limit exceeded"})");
    }

    void test_aRefreshAnsweredWithSomethingOtherThanAnIndexKeepsTheCachedIndex_10217()
    {
        QFETCH(QByteArray, body);
        if (!QSslSocket::supportsSsl()) {
            QSKIP("no TLS backend to answer the https refresh with");
        }
        mpProxy->serve(body);
        MessageBoxDismisser dismisser;

        QPointer<dlgPackageManager> manager =
                openManagerListing({repositoryEntry(qsl("a-unanswerable-package"), QString()), repositoryEntry(qsl("b-cached-package"), qsl("b-cached-package.mpackage"))});
        const QByteArray cachedIndex = readRepositoryIndex();
        QVERIFY2(!cachedIndex.isEmpty(), "The repository index was not seeded");
        QVERIFY2(selectPackages(manager, {qsl("a-unanswerable-package")}), "The package under test was not listed in the Explore view");

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(!dismisser.seen().isEmpty(), 15s);
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager->findChildren<QNetworkAccessManager*>().isEmpty(), 15s);

        QCOMPARE(readRepositoryIndex(), cachedIndex);
        const QStringList leftovers = indexRefreshLeftovers();
        QVERIFY2(leftovers.isEmpty(), qPrintable(qsl("The refused refresh left files behind: %1").arg(leftovers.join(qsl(", ")))));

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // On a slow network the dialog can be closed while the refresh is still downloading
    void test_closingTheDialogMidRefreshKeepsTheCachedIndex_10217()
    {
        mpProxy->setAnswer(StubProxy::Answer::Stall);
        MessageBoxDismisser dismisser;

        QPointer<dlgPackageManager> manager =
                openManagerListing({repositoryEntry(qsl("a-unanswerable-package"), QString()), repositoryEntry(qsl("b-cached-package"), qsl("b-cached-package.mpackage"))});
        const QByteArray cachedIndex = readRepositoryIndex();
        QVERIFY2(!cachedIndex.isEmpty(), "The repository index was not seeded");
        QVERIFY2(selectPackages(manager, {qsl("a-unanswerable-package")}), "The package under test was not listed in the Explore view");

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(!dismisser.seen().isEmpty(), 15s);
        // the stalled refresh's network manager, which only the handler that ends it would dispose of
        QTRY_VERIFY_WITH_TIMEOUT(settle() && !manager->findChildren<QNetworkAccessManager*>().isEmpty(), 15s);

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);

        QCOMPARE(readRepositoryIndex(), cachedIndex);
        const QStringList leftovers = indexRefreshLeftovers();
        QVERIFY2(leftovers.isEmpty(), qPrintable(qsl("The abandoned refresh left files behind: %1").arg(leftovers.join(qsl(", ")))));
    }

    // A profile directory that cannot take new files can still have its index rewritten in place
    void test_aRefreshIntoADirectoryThatCannotTakeNewFilesStillReplacesTheIndex_10217()
    {
        if (!QSslSocket::supportsSsl()) {
            QSKIP("no TLS backend to answer the https refresh with");
        }
        QJsonObject refreshed;
        refreshed.insert(qsl("packages"), QJsonArray{repositoryEntry(qsl("a-unanswerable-package"), QString()), repositoryEntry(qsl("c-refreshed-package"), qsl("c-refreshed-package.mpackage"))});
        const QByteArray refreshedIndex = QJsonDocument(refreshed).toJson();
        mpProxy->serve(refreshedIndex);
        MessageBoxDismisser dismisser;

        QPointer<dlgPackageManager> manager =
                openManagerListing({repositoryEntry(qsl("a-unanswerable-package"), QString()), repositoryEntry(qsl("b-cached-package"), qsl("b-cached-package.mpackage"))});
        QVERIFY2(selectPackages(manager, {qsl("a-unanswerable-package")}), "The package under test was not listed in the Explore view");

        const QFileDevice::Permissions writable = QFile::permissions(profileHome());
        QVERIFY(QFile::setPermissions(profileHome(), writable & ~(QFileDevice::WriteOwner | QFileDevice::WriteUser | QFileDevice::WriteGroup | QFileDevice::WriteOther)));
        auto restore = qScopeGuard([this, writable]() {
            QFile::setPermissions(profileHome(), writable);
        });
        QFile canary(qsl("%1/mpkg.packages.json.canary").arg(profileHome()));
        if (canary.open(QIODevice::WriteOnly)) {
            canary.remove();
            manager->close();
            QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
            QSKIP("this process can create files in a read-only directory (root, or a platform that ignores the mode)");
        }

        QVERIFY(QMetaObject::invokeMethod(manager, "slot_installPackageFromRepository"));

        QTRY_VERIFY_WITH_TIMEOUT(!dismisser.seen().isEmpty(), 15s);
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager->findChildren<QNetworkAccessManager*>().isEmpty(), 15s);

        QCOMPARE(readRepositoryIndex(), refreshedIndex);

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    void test_aPackageMissingFromTheIndexSaysSo_10948_data()
    {
        QTest::addColumn<bool>("inUpdates");
        QTest::newRow("Explore") << false;
        QTest::newRow("Updates") << true;
    }

    // Planted: every index read relists the view, so no real refresh leaves a row like this behind
    void test_aPackageMissingFromTheIndexSaysSo_10948()
    {
        QFETCH(bool, inUpdates);
        mpProxy->setAnswer(StubProxy::Answer::Refuse);

        QPointer<dlgPackageManager> manager = openManagerListing({repositoryEntry(qsl("listed-package"), qsl("listed-package.mpackage"))});
        QVERIFY(manager);
        if (inUpdates) {
            manager->pushButton_updates->click();
        }
        manager->packageList->addItem(qsl("vanished-package"));
        const auto rows = manager->packageList->findItems(qsl("vanished-package"), Qt::MatchExactly);
        QCOMPARE(rows.size(), 1);
        RequestRecorder requests;

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(qsl("package not found in the repository index: \"vanished-package\"")));
        manager->packageList->setCurrentItem(rows.constFirst());

        const QString shown = manager->packageDescription->toPlainText();
        QVERIFY2(shown.contains(qsl("vanished-package")) && shown.contains(qsl("could not be found in the package index")),
                 qPrintable(qsl("The details pane did not explain that the package is missing from the index, it held: \"%1\"").arg(shown)));
        // The dialog is never shown, so the heading is elided to a default-sized label at whatever width the system font gives
        const QString heading = manager->label_packageName->text();
        QVERIFY2(!heading.isEmpty() && (heading == qsl("vanished-package") || manager->label_packageName->toolTip() == qsl("vanished-package")),
                 qPrintable(qsl("The heading did not name the selected package, it read \"%1\" with tooltip \"%2\"").arg(heading, manager->label_packageName->toolTip())));
        QVERIFY2(!manager->label_icon->pixmap().isNull(), "No icon was shown for a package the index does not list");
        QVERIFY2(manager->pushButton_website->isHidden(), "The website button was offered for a package the index does not list");
        QVERIFY2(manager->pushButton_report->isHidden(), "The report button was offered for a package the index does not list");
        QVERIFY2(requests.iconRequests().isEmpty(), qPrintable(qsl("An icon was requested for a package the index does not list: %1").arg(requests.iconRequests().join(qsl(", ")))));

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // The positive control for the case above: what it expects to be withheld is offered for a listed package
    void test_aListedPackageOffersItsLinksAndIcon()
    {
        mpProxy->setAnswer(StubProxy::Answer::Refuse);
        QJsonObject entry = repositoryEntry(qsl("listed-package"), qsl("listed-package.mpackage"));
        entry.insert(qsl("icon"), qsl("icons/listed-package.png"));

        QPointer<dlgPackageManager> manager = openManagerListing({entry, repositoryEntry(qsl("other-package"), qsl("other-package.mpackage"))});
        QVERIFY(manager);
        const auto rows = manager->packageList->findItems(qsl("other-package"), Qt::MatchExactly);
        QCOMPARE(rows.size(), 1);
        manager->packageList->setCurrentItem(rows.constFirst());
        RequestRecorder requests;

        manager->packageList->setCurrentItem(manager->packageList->findItems(qsl("listed-package"), Qt::MatchExactly).constFirst());

        QVERIFY2(manager->packageDescription->toPlainText().contains(qsl("exists only in this test")), "The listed package's description was not shown");
        QVERIFY2(!manager->pushButton_website->isHidden(), "The website button was not offered for a listed package");
        QVERIFY2(!manager->pushButton_report->isHidden(), "The report button was not offered for a listed package");
        QCOMPARE(requests.iconRequests(), QStringList{qsl("https://github.com/Mudlet/mudlet-package-repository/raw/refs/heads/main/icons/listed-package.png")});

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    void test_exploreIsListedOnceTheIndexLands_10948_data()
    {
        QTest::addColumn<QString>("searchText");
        QTest::newRow("unfiltered") << QString();
        QTest::newRow("searched while waiting") << qsl("arrives");
    }

    // With no index on disk the constructor downloads one; Explore opened before it lands has to say why
    // it is empty, and list the packages once it has landed rather than wait for the view to be switched.
    void test_exploreIsListedOnceTheIndexLands_10948()
    {
        QFETCH(QString, searchText);
        mpProxy->setAnswer(StubProxy::Answer::Refuse);
        QFile::remove(qsl("%1/mpkg.packages.json").arg(profileHome()));

        QPointer<dlgPackageManager> manager = new dlgPackageManager(nullptr, mpHost);
        manager->pushButton_explore->click();
        QCOMPARE(manager->packageList->count(), 0);
        const QString shown = manager->packageDescription->toPlainText();
        QVERIFY2(shown.contains(qsl("not available")), qPrintable(qsl("Explore had no index to list and did not say so, the details pane held: \"%1\"").arg(shown)));
        manager->lineEdit_searchBar->setText(searchText);

        // The refused download writes nothing, so what its handler reads is this
        QVERIFY(writeRepositoryIndex({repositoryEntry(qsl("arrives-later"), qsl("arrives-later.mpackage"))}));
        QTRY_VERIFY2_WITH_TIMEOUT(settle() && manager->packageList->findItems(qsl("arrives-later"), Qt::MatchExactly).size() == 1, "The downloaded index was not listed in Explore", 15s);
        QVERIFY2(manager->pushButton_explore->isChecked(), "Listing the downloaded index left the Explore view");
        const QString shownAfter = manager->packageDescription->toPlainText();
        QVERIFY2(!shownAfter.contains(qsl("not available")), qPrintable(qsl("The index was listed but the details pane still said it was not available: \"%1\"").arg(shownAfter)));

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // With no listing there is nothing to search and nothing to compare versions against, so neither
    // an empty search nor an empty Updates list may be blamed on the player or called up to date
    void test_anEmptyListWithNoListingSaysTheListingIsMissing()
    {
        mpProxy->setAnswer(StubProxy::Answer::Refuse);
        QFile::remove(qsl("%1/mpkg.packages.json").arg(profileHome()));

        QPointer<dlgPackageManager> manager = new dlgPackageManager(nullptr, mpHost);
        manager->show();
        auto* pEmpty = manager->findChild<QLabel*>(qsl("packagesEmptyState"));
        QVERIFY(pEmpty);
        // Let the refused download finish, so this is the state a player offline is left in
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager->findChildren<QNetworkAccessManager*>().isEmpty(), 15s);

        manager->pushButton_explore->click();
        QVERIFY2(pEmpty->isVisible() && pEmpty->text().contains(qsl("not available")), qPrintable(qsl("Explore with no listing says: %1").arg(pEmpty->text())));
        manager->lineEdit_searchBar->setText(qsl("anything"));
        QVERIFY2(pEmpty->isVisible() && pEmpty->text().contains(qsl("not available")), qPrintable(qsl("a search with no listing to search says: %1").arg(pEmpty->text())));

        manager->pushButton_updates->click();
        QVERIFY2(pEmpty->isVisible() && pEmpty->text().contains(qsl("not available")), qPrintable(qsl("Updates with no listing to compare against says: %1").arg(pEmpty->text())));

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
    }

    // A plain .xml package comes with no title, author, version or description to show
    void test_anInstalledPackageWithNoDetailsSaysSo()
    {
        const QString xmlPath = qsl("%1/detail-less-package.xml").arg(mConfigDir.path());
        QFile xml(xmlPath);
        QVERIFY(xml.open(QIODevice::WriteOnly));
        QVERIFY(xml.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE MudletPackage>\n<MudletPackage version=\"1.001\">\n<TriggerPackage/>\n</MudletPackage>\n") > 0);
        xml.close();
        QVERIFY(mpHost->installPackage(xmlPath, enums::PackageModuleType::Package).first);
        QVERIFY2(!mpHost->mPackageInfo.contains(qsl("detail-less-package")), "The package under test came with details after all");

        QPointer<dlgPackageManager> manager = openManagerListing({});
        QVERIFY(manager);
        manager->pushButton_installed->click();
        const auto rows = manager->packageList->findItems(qsl("detail-less-package"), Qt::MatchExactly);
        QCOMPARE(rows.size(), 1);
        manager->packageList->setCurrentItem(rows.constFirst());

        const QString shown = manager->packageDescription->toPlainText();
        QVERIFY2(shown.contains(qsl("detail-less-package")) && shown.contains(qsl("without any details")),
                 qPrintable(qsl("The details pane did not say the package has no details, it held: \"%1\"").arg(shown)));
        const QString heading = manager->label_packageName->text();
        QVERIFY2(!heading.isEmpty() && (heading == qsl("detail-less-package") || manager->label_packageName->toolTip() == qsl("detail-less-package")),
                 qPrintable(qsl("The heading did not name the selected package, it read \"%1\" with tooltip \"%2\"").arg(heading, manager->label_packageName->toolTip())));
        QVERIFY2(!manager->label_icon->pixmap().isNull(), "No icon was shown for an installed package with no details");

        manager->close();
        QTRY_VERIFY_WITH_TIMEOUT(settle() && manager.isNull(), 15s);
        // The install saved the profile, and a removal is refused while a save is still running
        mpHost->waitForProfileSave();
        QVERIFY(mpHost->uninstallPackage(qsl("detail-less-package"), enums::PackageModuleType::Package));
    }
};

#include "PackageRepositoryDownloadTest.moc"
MUDLET_GROUPED_TEST_MAIN(PackageRepositoryDownloadTest)

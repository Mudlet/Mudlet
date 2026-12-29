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
 * A second Mudlet hands a link or package to the running one over a local
 * socket. Windows pipes have no buffer, so the write only completes once the
 * running instance's event loop reads it. The running instance is played here
 * by a server whose thread is busy for a while, so this only bites on Windows.
 *
 * Run with: ctest -R InstanceForwardTest -V
 */

#include <QtTest/QtTest>

#include "GroupedTest.h"
#include "MudletInstanceCoordinator.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <atomic>
#include <chrono>
#include <cstring>
#include <latch>
#include <thread>

#if defined(Q_OS_UNIX)
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

using namespace std::chrono_literals;

class InstanceForwardTest : public QObject
{
    Q_OBJECT

private:
#if defined(Q_OS_UNIX)
    // Bound and closed without listening or unlinking, as a killed Mudlet leaves it
    static bool leaveStaleSocket(const QString& name)
    {
        const QByteArray path = QFile::encodeName(QDir::cleanPath(qsl("%1/%2").arg(QDir::tempPath(), name)));
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (static_cast<size_t>(path.size()) >= sizeof(address.sun_path)) {
            return false;
        }
        std::memcpy(address.sun_path, path.constData(), path.size());
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) {
            return false;
        }
        const bool bound = ::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
        ::close(fd);
        return bound && QFileInfo::exists(QFile::decodeName(path));
    }
#endif

    static QString uniqueServerName() { return qsl("MudletInstanceForwardTest-%1-%2").arg(QCoreApplication::applicationPid()).arg(QRandomGenerator::global()->generate()); }

    // Busy without reading, as a running Mudlet loading a profile is, then collects what the client sent
    static QByteArray receiveAfterBusyPeriod(QLocalServer& server)
    {
        std::this_thread::sleep_for(1500ms);
        QByteArray received;
        QLocalSocket* connection = nullptr;
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 10000 && !received.endsWith('\n')) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            if (!connection) {
                connection = server.nextPendingConnection();
            }
            if (connection) {
                connection->waitForReadyRead(20);
                received += connection->readAll();
            }
        }
        return received;
    }

private slots:
    void telnetUriSurvivesBusyRunningInstance()
    {
        const QString name = uniqueServerName();
        QLocalServer server;
        QVERIFY(server.listen(name));

        MudletInstanceCoordinator coordinator(name);
        coordinator.queueTelnetUri(qsl("telnet://localhost:23"));

        bool forwarded = false;
        std::thread client([&coordinator, &forwarded] {
            forwarded = coordinator.forwardTelnetUriToRunningInstance();
        });
        const QByteArray received = receiveAfterBusyPeriod(server);
        client.join();

        QCOMPARE(received, QByteArrayLiteral("TELNET_URI:telnet://localhost:23\n"));
        QVERIFY2(forwarded, "the link reached the running instance, yet a second instance would have started too");
    }

    void packagesSurviveBusyRunningInstance()
    {
        const QString name = uniqueServerName();
        QLocalServer server;
        QVERIFY(server.listen(name));

        MudletInstanceCoordinator coordinator(name);
        coordinator.queuePackage(qsl("/tmp/example.mpackage"));

        bool installed = false;
        std::thread client([&coordinator, &installed] {
            installed = coordinator.installPackagesRemotely();
        });
        const QByteArray received = receiveAfterBusyPeriod(server);
        client.join();

        QCOMPARE(received, QByteArrayLiteral("/tmp/example.mpackage\n"));
        QVERIFY2(installed, "the package reached the running instance, yet a second instance would have started too");
    }

    void aSocketLeftByACrashedInstanceIsTakenOver()
    {
#if defined(Q_OS_UNIX)
        const QString name = uniqueServerName();
        const auto cleanup = qScopeGuard([&name] {
            QLocalServer::removeServer(name);
        });
        QVERIFY(leaveStaleSocket(name));

        MudletInstanceCoordinator running(name);
        QVERIFY(running.tryToStart());
        QVERIFY2(running.isListening(), "the first Mudlet after a crash never answers the ones started after it");

        MudletInstanceCoordinator second(name);
        QVERIFY2(!second.tryToStart(), "a second Mudlet did not find the running one");
#else
        QSKIP("only Unix leaves a local socket behind when its owner dies");
#endif
    }

    // Two at once must not each remove the other's socket: the one left listening would be unreachable
    void twoMudletsStartedTogetherAfterACrashLeaveOneListening()
    {
#if defined(Q_OS_UNIX)
        for (int round = 0; round < 100; ++round) {
            const QString name = uniqueServerName();
            const auto cleanup = qScopeGuard([&name] {
                QLocalServer::removeServer(name);
            });
            QVERIFY(leaveStaleSocket(name));

            std::latch start(2);
            std::latch checked(1);
            std::atomic<int> listening{0};
            std::atomic<int> answered{0};
            const auto startOne = [&] {
                MudletInstanceCoordinator coordinator(name);
                start.arrive_and_wait();
                if (coordinator.tryToStart() && coordinator.isListening()) {
                    ++listening;
                }
                ++answered;
                checked.wait();
            };
            std::thread first(startOne);
            std::thread second(startOne);
            while (answered < 2) {
                std::this_thread::sleep_for(1ms);
            }
            const int listeners = listening;
            checked.count_down();
            first.join();
            second.join();
            QVERIFY2(listeners == 1, qPrintable(qsl("round %1 left %2 Mudlets listening").arg(round).arg(listeners)));
        }
#else
        QSKIP("only Unix leaves a local socket behind when its owner dies");
#endif
    }
};

#include "InstanceForwardTest.moc"
MUDLET_GROUPED_TEST_MAIN(InstanceForwardTest)

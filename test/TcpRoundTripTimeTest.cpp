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
 * tcpRoundTripTime() and tcpSocketConnectedTo() over real loopback TCP
 * connections, made directly and through a proxy.
 *
 * Run with: ctest -R TcpRoundTripTimeTest -V
 */

#include "GroupedTest.h"
#include "TcpRoundTripTime.h"

#include <QHostAddress>
#include <QNetworkProxy>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest/QtTest>

#include <chrono>

using namespace std::chrono_literals;

namespace {
// A documentation address (RFC 5737), so that nothing could ever answer as this game but the proxy
const QHostAddress csGameAddress(qsl("192.0.2.1"));
const quint16 csGamePort = 23;
} // namespace

class TcpRoundTripTimeTest : public QObject
{
    Q_OBJECT

    // Grants every CONNECT it is asked for and then stays silent, which is all a client socket needs to count itself
    // connected to the game it named
    static void grantConnects(QTcpServer& proxy, const QNetworkProxy::ProxyType type)
    {
        connect(&proxy, &QTcpServer::newConnection, &proxy, [&proxy, type]() {
            while (QTcpSocket* client = proxy.nextPendingConnection()) {
                connect(client, &QIODevice::readyRead, client, [client, type]() {
                    const QByteArray in = client->property("in").toByteArray() + client->readAll();
                    client->setProperty("in", in);
                    if (type == QNetworkProxy::HttpProxy) {
                        if (in.endsWith("\r\n\r\n")) {
                            client->write("HTTP/1.1 200 Connection established\r\n\r\n");
                        }
                        return;
                    }
                    // SOCKS5: a greeting offering no authentication, then a CONNECT to an IPv4 address and port
                    if (in.size() == 3) {
                        client->write(QByteArray::fromHex("0500"));
                    } else if (in.size() == 3 + 10) {
                        client->write(QByteArray::fromHex("05000001000000000000"));
                    }
                });
            }
        });
    }

private slots:
    void aLoopbackConnectionHasASmallRoundTrip_data()
    {
        QTest::addColumn<QString>("loopbackText");
        QTest::newRow("IPv4") << qsl("127.0.0.1");
        QTest::newRow("IPv6") << qsl("::1");
    }

    void aLoopbackConnectionHasASmallRoundTrip()
    {
        QFETCH(QString, loopbackText);
        const QHostAddress loopback(loopbackText);
        QTcpServer server;
        if (!server.listen(loopback)) {
            QSKIP(qPrintable(qsl("This machine cannot listen on %1: %2").arg(loopbackText, server.errorString())));
        }
        QTcpSocket client;
        client.connectToHost(loopback, server.serverPort());
        QVERIFY(client.waitForConnected(5000));
        QVERIFY(server.waitForNewConnection(5000));
        QTcpSocket* accepted = server.nextPendingConnection();
        QVERIFY(accepted);
        for (int exchange = 0; exchange < 3; ++exchange) {
            QVERIFY(client.write("look\n") > 0);
            client.waitForBytesWritten(5000);
            QVERIFY(accepted->waitForReadyRead(5000));
            accepted->readAll();
            QVERIFY(accepted->write("You see a room.\n") > 0);
            accepted->waitForBytesWritten(5000);
            QVERIFY(client.waitForReadyRead(5000));
            client.readAll();
        }

        QVERIFY2(tcpSocketConnectedTo(client.socketDescriptor(), client.peerAddress(), client.peerPort()), "A direct connection is not connected to its own peer");
        QVERIFY(!tcpSocketConnectedTo(client.socketDescriptor(), client.peerAddress(), static_cast<quint16>(client.peerPort() + 1)));
        QVERIFY(!tcpSocketConnectedTo(client.socketDescriptor(), csGameAddress, client.peerPort()));

        const auto roundTrip = tcpRoundTripTime(client.socketDescriptor());
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_DARWIN) || defined(Q_OS_WINDOWS)
        QVERIFY2(roundTrip, "The operating system gave no round-trip time for a connected loopback socket");
        QVERIFY2(*roundTrip >= 0us && *roundTrip < 100ms, qPrintable(qsl("A loopback round trip took %1us").arg(roundTrip->count())));
#else
        QVERIFY(!roundTrip);
#endif
    }

    void anInvalidDescriptorHasNoRoundTripOrPeer()
    {
        QVERIFY(!tcpRoundTripTime(-1));
        QVERIFY(!tcpSocketConnectedTo(-1, QHostAddress(QHostAddress::LocalHost), csGamePort));
        QTcpSocket unconnected;
        QCOMPARE(unconnected.socketDescriptor(), qintptr(-1));
        QVERIFY(!tcpRoundTripTime(unconnected.socketDescriptor()));
    }

    // Qt names the game as the peer of a socket it connects through a proxy, which the descriptor is not connected to
    void aProxiedSocketIsNotConnectedToTheGame_data()
    {
        QTest::addColumn<int>("type");
        QTest::newRow("HTTP") << static_cast<int>(QNetworkProxy::HttpProxy);
        QTest::newRow("SOCKS5") << static_cast<int>(QNetworkProxy::Socks5Proxy);
    }

    void aProxiedSocketIsNotConnectedToTheGame()
    {
        QFETCH(int, type);
        const auto proxyType = static_cast<QNetworkProxy::ProxyType>(type);
        QTcpServer proxy;
        QVERIFY(proxy.listen(QHostAddress::LocalHost));
        grantConnects(proxy, proxyType);

        QTcpSocket client;
        client.setProxy(QNetworkProxy(proxyType, qsl("127.0.0.1"), proxy.serverPort()));
        QSignalSpy connected(&client, &QAbstractSocket::connected);
        client.connectToHost(csGameAddress, csGamePort);
        QVERIFY2(connected.wait(5000), qPrintable(client.errorString()));
        QCOMPARE(client.peerAddress(), csGameAddress);
        QCOMPARE(client.peerPort(), csGamePort);

        QVERIFY(!tcpSocketConnectedTo(client.socketDescriptor(), client.peerAddress(), client.peerPort()));
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_DARWIN) || defined(Q_OS_WINDOWS)
        if (proxyType == QNetworkProxy::HttpProxy) {
            // Which is why the peer is checked: the descriptor is a TCP socket, and has the round trip to the proxy
            QVERIFY(tcpRoundTripTime(client.socketDescriptor()));
        }
#endif
    }
};

MUDLET_GROUPED_TEST_GUILESS_MAIN(TcpRoundTripTimeTest)

#include "TcpRoundTripTimeTest.moc"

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

#include "TcpRoundTripTime.h"

#if defined(Q_OS_WINDOWS)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#else
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/types.h>
#endif

#include <QHostAddress>
#include <QtEndian>

namespace {
#if defined(Q_OS_WINDOWS)
using NativeSocket = SOCKET;
using AddressLength = int;
#else
using NativeSocket = int;
using AddressLength = socklen_t;
#endif
} // namespace

std::optional<std::chrono::microseconds> tcpRoundTripTime(const qintptr socketDescriptor)
{
    const auto socket = static_cast<NativeSocket>(socketDescriptor);
#if defined(Q_OS_WINDOWS) && defined(SIO_TCP_INFO)
    // TCP_INFO_v0 is declared alongside SIO_TCP_INFO; the call fails on Windows older than 10 version 1703
    DWORD version = 0;
    TCP_INFO_v0 info{};
    DWORD returned = 0;
    if (WSAIoctl(socket, SIO_TCP_INFO, &version, sizeof(version), &info, sizeof(info), &returned, nullptr, nullptr) != 0) {
        return std::nullopt;
    }
    return std::chrono::microseconds(info.RttUs);
#elif defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    tcp_info info{};
    socklen_t length = sizeof(info);
    if (getsockopt(socket, IPPROTO_TCP, TCP_INFO, &info, &length) != 0) {
        return std::nullopt;
    }
    return std::chrono::microseconds(info.tcpi_rtt);
#elif defined(Q_OS_DARWIN)
    tcp_connection_info info{};
    socklen_t length = sizeof(info);
    if (getsockopt(socket, IPPROTO_TCP, TCP_CONNECTION_INFO, &info, &length) != 0) {
        return std::nullopt;
    }
    // Whole milliseconds here, microseconds on the other platforms
    return std::chrono::milliseconds(info.tcpi_srtt);
#else
    Q_UNUSED(socket)
    return std::nullopt;
#endif
}

bool tcpSocketConnectedTo(const qintptr socketDescriptor, const QHostAddress& peer, const quint16 port)
{
    sockaddr_storage address{};
    AddressLength length = sizeof(address);
    if (getpeername(static_cast<NativeSocket>(socketDescriptor), reinterpret_cast<sockaddr*>(&address), &length) != 0) {
        return false;
    }

    quint16 addressPort = 0;
    if (address.ss_family == AF_INET) {
        addressPort = qFromBigEndian(reinterpret_cast<const sockaddr_in*>(&address)->sin_port);
    } else if (address.ss_family == AF_INET6) {
        addressPort = qFromBigEndian(reinterpret_cast<const sockaddr_in6*>(&address)->sin6_port);
    } else {
        return false;
    }
    return addressPort == port && QHostAddress(reinterpret_cast<const sockaddr*>(&address)).isEqual(peer);
}

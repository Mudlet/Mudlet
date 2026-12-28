#ifndef MUDLET_TCPROUNDTRIPTIME_H
#define MUDLET_TCPROUNDTRIPTIME_H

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

#include <QtGlobal>

#include <chrono>
#include <optional>

class QHostAddress;

// The operating system's smoothed round-trip time for a connected TCP socket: none where the platform has no such
// figure or the descriptor is not a TCP socket
std::optional<std::chrono::microseconds> tcpRoundTripTime(qintptr socketDescriptor);

// Whether the descriptor is itself connected to peer:port. A socket connected through a proxy has the game as its
// peerAddress(), while its descriptor is the connection to the proxy - or, for SOCKS5, not a socket at all.
bool tcpSocketConnectedTo(qintptr socketDescriptor, const QHostAddress& peer, quint16 port);

#endif // MUDLET_TCPROUNDTRIPTIME_H

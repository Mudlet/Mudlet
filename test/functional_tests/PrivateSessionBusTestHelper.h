#ifndef MUDLET_PRIVATESESSIONBUSTESTHELPER_H
#define MUDLET_PRIVATESESSIONBUSTESTHELPER_H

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

#include "utils.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>

// A dbus-daemon of the test's own in place of the desktop's session bus. Qt can open the session bus while the
// QApplication starts, so start() belongs in the test's initMain(), before that.
namespace TestSessionBus {

// dbus-daemon's own session.conf less its service directories, so asking for a
// missing service cannot start the real one installed on the machine
inline const QByteArray csmDaemonConfig = QByteArrayLiteral("<busconfig>"
                                                            "<type>session</type>"
                                                            "<listen>unix:tmpdir=/tmp</listen>"
                                                            "<auth>EXTERNAL</auth>"
                                                            "<policy context=\"default\">"
                                                            "<allow send_destination=\"*\" eavesdrop=\"true\"/>"
                                                            "<allow eavesdrop=\"true\"/>"
                                                            "<allow own=\"*\"/>"
                                                            "</policy>"
                                                            "</busconfig>");

inline QProcess* spDaemon = nullptr;
inline QString sAddress;
inline QString sProblem;

// Leaves spDaemon unset where dbus-daemon is not installed, and says in sProblem why an installed one is no use
inline void start()
{
    const QString daemon = QStandardPaths::findExecutable(qsl("dbus-daemon"));
    if (daemon.isEmpty()) {
        return;
    }

    QTemporaryFile config;
    if (!config.open() || config.write(csmDaemonConfig) != csmDaemonConfig.size() || !config.flush()) {
        sProblem = qsl("could not write the dbus-daemon configuration: %1").arg(config.errorString());
        return;
    }

    // No QCoreApplication yet, so no event loop: QProcess is only waited on
    spDaemon = new QProcess();
    spDaemon->start(daemon, {qsl("--config-file=%1").arg(config.fileName()), qsl("--nofork"), qsl("--print-address=1")});
    if (!spDaemon->waitForStarted()) {
        sProblem = qsl("dbus-daemon did not start: %1").arg(spDaemon->errorString());
        return;
    }
    while (!spDaemon->canReadLine() && spDaemon->waitForReadyRead()) {
    }
    sAddress = QString::fromUtf8(spDaemon->readLine()).trimmed();
    if (sAddress.isEmpty()) {
        sProblem = qsl("dbus-daemon printed no address: %1").arg(QString::fromLocal8Bit(spDaemon->readAllStandardError()));
        return;
    }
    qputenv("DBUS_SESSION_BUS_ADDRESS", sAddress.toUtf8());
}

inline void stop()
{
    if (spDaemon) {
        spDaemon->terminate();
        spDaemon->waitForFinished();
        delete spDaemon;
        spDaemon = nullptr;
    }
}

inline QString busId(const QDBusConnection& connection)
{
    const QDBusReply<QString> reply = connection.call(QDBusMessage::createMethodCall(qsl("org.freedesktop.DBus"), qsl("/org/freedesktop/DBus"), qsl("org.freedesktop.DBus"), qsl("GetId")));
    return reply.isValid() ? reply.value() : QString();
}

} // namespace TestSessionBus

#endif // MUDLET_PRIVATESESSIONBUSTESTHELPER_H

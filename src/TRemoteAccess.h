#ifndef MUDLET_TREMOTEACCESS_H
#define MUDLET_TREMOTEACCESS_H

/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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

#include "TRemoteIdentity.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <memory>

class QJsonObject;
class QLockFile;
class QSettings;
class TRemoteEngine;
class TRemotePeer;
namespace rtc {
class WebSocket;
} // namespace rtc

// Lets a paired phone play through this Mudlet over a direct WebRTC data channel, speaking TRemoteEngine's protocol.
// An introducing server only passes offer and answer; the phone checks this PC's certificate against the fingerprint
// its pairing code gave it, and this PC answers only a phone proving the code's secret, so that server can pose as
// neither.
class TRemoteAccess : public QObject
{
    Q_OBJECT

public:
    struct Settings
    {
        bool enabled = false;
        // As a browser on the phone reaches it, e.g. https://example.org; its WebSocket is /ws there
        QString server;
        // The one UDP port phones connect to, so a firewall needs a single rule; 0 for any
        quint16 udpPort = csmDefaultUdpPort;

        bool operator==(const Settings&) const = default;
    };
    enum class State {
        Off,
        // Waiting to reach the introducing server, or for it to take this PC
        Connecting,
        // Registered: a paired phone may connect
        Waiting,
        PhoneConnected,
        // Cannot run; error() says why
        Failed
    };

    static constexpr quint16 csmDefaultUdpPort = 50505;
    static const QStringList& defaultIceServers();

    // dir keeps this PC's identity
    explicit TRemoteAccess(const QString& dir, QObject* parent = nullptr);
    ~TRemoteAccess() override;

    static Settings readSettings(const QSettings& settings);
    static void writeSettings(QSettings& settings, const Settings&);

    // Starts or stops as the settings say
    void apply(const Settings&);
    const Settings& settings() const { return mSettings; }
    State state() const { return mState; }
    const QString& error() const { return mError; }
    // What went wrong last while running, such as a phone that is not paired trying to connect; empty when nothing did
    const QString& problem() const { return mProblem; }
    // How the phone reached this PC, while one is connected, such as "directly, on the same network"
    const QString& path() const { return mPath; }
    // What the pairing code carries, as a link the phone opens; empty while it cannot be made
    QString pairingUrl() const;
    // A new identity: every phone paired before has to scan the new code
    bool forgetPairedPhones();
    const TRemoteIdentity& identity() const { return mIdentity; }
    TRemoteEngine* engine() const { return mpEngine; }
    // For the next phone to connect; none finds a route on the local network only
    void setIceServers(const QStringList& servers) { mIceServers = servers; }

    // The introducing server's WebSocket for a server address as the settings hold it, e.g. wss://example.org/ws
    static QString webSocketUrl(const QString& server);

signals:
    void signal_stateChanged();

private:
    void start();
    void stop();
    void setState(State, const QString& error = QString());
    void setProblem(const QString&);
    // The introducer's progress shows only while no phone plays
    void setIntroducerState(State);
    void connectIntroducer();
    void closeIntroducer();
    void retryIntroducer();
    QString certificateAuthoritiesFile() const;
    bool sendToIntroducer(const QJsonObject&);
    void introducerMessage(const QJsonObject&);
    void answerOffer(const QString& sid, const QString& sdp, const QString& mac);
    void peerOpened(TRemotePeer*);
    void peerFinished(TRemotePeer*, const QString& why);
    void followActiveProfile();

    TRemoteIdentity mIdentity;
    QString mDir;
    QString mAuthoritiesFile;
    QStringList mIceServers = defaultIceServers();
    Settings mSettings;
    State mState = State::Off;
    QString mError;
    QString mProblem;
    QString mPath;
    TRemoteEngine* mpEngine = nullptr;
    // The phone playing, and one answering that has yet to open its channel
    QPointer<TRemotePeer> mpPeer;
    QPointer<TRemotePeer> mpPendingPeer;
    std::shared_ptr<rtc::WebSocket> mIntroducer;
    std::unique_ptr<QLockFile> mpRunningLock;
    bool mRetryQueued = false;
    int mRetryMs = 0;
    // Bumped by stop(), so an introducer callback or retry queued before a stop is dropped
    int mGeneration = 0;
    // Lives as long as this does; callbacks hold a weak copy to find out
    std::shared_ptr<int> mAlive = std::make_shared<int>(0);
};

#endif // MUDLET_TREMOTEACCESS_H

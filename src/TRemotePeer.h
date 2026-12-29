#ifndef MUDLET_TREMOTEPEER_H
#define MUDLET_TREMOTEPEER_H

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

#include "TRemoteEngine.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

class TRemoteIdentity;
namespace rtc {
class DataChannel;
class PeerConnection;
} // namespace rtc

// One phone's direct connection: the answering side of a WebRTC peer connection, and the data channel the phone opens
// on it, each of whose messages is one protocol frame.
class TRemotePeer : public QObject, public TRemoteChannel
{
    Q_OBJECT

public:
    // How long, from the phone's offer, until its channel must be open
    static constexpr int csmOpenTimeoutMs = 30000;
    // How long, from the phone's offer, this side gathers candidates before answering with those it has
    static constexpr int csmGatheringCapMs = 2000;

    TRemotePeer(const TRemoteIdentity& identity, const QStringList& iceServers, quint16 udpPort, QObject* parent);
    ~TRemotePeer() override;

    // Answers the phone's offer; onAnswer gets the answer once this side has gathered its candidates, or after csmGatheringCapMs. False, having
    // emitted finished(), for an offer this side cannot answer
    bool start(const QString& offerSdp, std::function<void(QString)> onAnswer);
    // The SHA-256 fingerprint DTLS will hold the phone to, as an offer gives it; empty unless the offer has exactly one
    // fingerprint, a valid sha-256 one
    static QString offerFingerprint(const QString& offerSdp);
    // As "directly, on the same network": what the connection's chosen pair of candidates says of the route
    QString path() const;

    void sendFrame(const QByteArray& json) override;
    qint64 bufferedBytes() const override;
    qsizetype maxFrameBytes() const override;
    void close() override;
    // Ends the connection now: finished() is emitted with why
    void finish(const QString& why);

signals:
    void opened();
    void frameReceived(const QByteArray& json);
    void drained();
    void finished(const QString& why);

private:
    static void post(const std::weak_ptr<int>& alive, std::function<void()> fn);
    // Once only: when gathering completes or its time is up, whichever comes first
    void answer(const std::function<void(QString)>& onAnswer, const QString& sdp);

    QByteArray mCertificatePem;
    QByteArray mKeyPem;
    QStringList mIceServers;
    quint16 mUdpPort = 0;
    std::shared_ptr<rtc::PeerConnection> mPeer;
    std::shared_ptr<rtc::DataChannel> mChannel;
    bool mFinished = false;
    bool mAnswered = false;
    bool mSendFailed = false;
    // Why the phone's address on the local network could not be used, for when no route is found; once one of its
    // addresses is in, the others failing is no reason
    bool mHiddenAddressAdded = false;
    QString mHiddenAddressError;
    std::shared_ptr<int> mAlive = std::make_shared<int>(0);
};

#endif // MUDLET_TREMOTEPEER_H

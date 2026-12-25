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

#include "TRemotePeer.h"

#include "TRemoteIdentity.h"
#include "utils.h"

#include <QCoreApplication>
#include <QDebug>
#include <QHostInfo>
#include <QRegularExpression>
#include <QTimer>

#include <rtc/rtc.hpp>

#include <algorithm>
#include <limits>

TRemotePeer::TRemotePeer(const TRemoteIdentity& identity, const QStringList& iceServers, const quint16 udpPort, QObject* parent)
: QObject(parent)
, mCertificatePem(identity.certificatePem())
, mKeyPem(identity.keyPem())
, mIceServers(iceServers)
, mUdpPort(udpPort)
{
}

TRemotePeer::~TRemotePeer()
{
    mFinished = true;
    mAlive.reset();
    if (mChannel) {
        mChannel->resetCallbacks();
        mChannel->close();
    }
    if (mPeer) {
        mPeer->resetCallbacks();
        mPeer->close();
    }
}

void TRemotePeer::post(const std::weak_ptr<int>& alive, std::function<void()> fn)
{
    // Posted to the application, not to this, which may be gone by the time a callback on another thread gets here
    QMetaObject::invokeMethod(
            qApp,
            [alive, fn = std::move(fn)]() {
                if (alive.lock()) {
                    fn();
                }
            },
            Qt::QueuedConnection);
}

bool TRemotePeer::start(const QString& offerSdp, std::function<void(QString)> onAnswer)
{
    rtc::Configuration config;
    // Strings, not paths: libdatachannel takes a PEM it is given as the certificate itself
    config.certificatePemFile = mCertificatePem.toStdString();
    config.keyPemFile = mKeyPem.toStdString();
    if (mUdpPort) {
        config.enableIceUdpMux = true;
        config.portRangeBegin = mUdpPort;
        config.portRangeEnd = mUdpPort;
    }
    try {
        for (const QString& server : mIceServers) {
            config.iceServers.emplace_back(server.toStdString());
        }
        mPeer = std::make_shared<rtc::PeerConnection>(config);
    } catch (const std::exception& e) {
        //: Why a phone could not connect to this Mudlet: the connection could not be set up on this computer; %1 is libdatachannel's reason, in English. It ends a longer sentence, so it starts in lower case and has no final full stop
        finish(tr("this computer could not set up a connection: %1").arg(QString::fromUtf8(e.what())));
        return false;
    }
    QTimer::singleShot(csmOpenTimeoutMs, this, [this]() {
        if (mChannel) {
            return;
        }
        if (mHiddenAddressError.isEmpty()) {
            //: Why a phone could not connect to this Mudlet: no direct route between them was found in time. It ends a longer sentence, so it starts in lower case and has no final full stop
            finish(tr("no direct route to the phone was found within %n seconds", nullptr, csmOpenTimeoutMs / 1000));
        } else {
            //: Why a phone could not connect to this Mudlet: no direct route was found in time, perhaps because the phone's address on the local network, which its browser hides behind a .local name, could not be used; %n is the number of seconds, %1 the system's or libdatachannel's reason. It ends a longer sentence, so it starts in lower case and has no final full stop
            finish(tr("no direct route to the phone was found within %n seconds, and its address on the local network could not be used: %1", nullptr, csmOpenTimeoutMs / 1000)
                           .arg(mHiddenAddressError));
        }
    });

    // Taken here, on the main thread: the callbacks below run on libdatachannel's, while this may be being destroyed
    const std::weak_ptr<int> alive = mAlive;
    mPeer->onGatheringStateChange([this, alive, peer = std::weak_ptr<rtc::PeerConnection>(mPeer), onAnswer](const rtc::PeerConnection::GatheringState state) {
        if (state != rtc::PeerConnection::GatheringState::Complete) {
            return;
        }
        const auto pc = peer.lock();
        const auto description = pc ? pc->localDescription() : std::nullopt;
        if (!description) {
            return;
        }
        const QString sdp = QString::fromStdString(std::string(*description));
        post(alive, [this, onAnswer, sdp]() {
            answer(onAnswer, sdp);
        });
    });
    // A STUN server that never answers would otherwise hold the answer until libjuice gives up on it, some 20 seconds
    // later; the candidates gathered by now are the local ones and those of any STUN server that did answer
    QTimer::singleShot(csmGatheringCapMs, this, [this, onAnswer]() {
        const auto description = mPeer ? mPeer->localDescription() : std::nullopt;
        if (description) {
            answer(onAnswer, QString::fromStdString(std::string(*description)));
        }
    });
    mPeer->onStateChange([this, alive](const rtc::PeerConnection::State state) {
        if (state != rtc::PeerConnection::State::Failed && state != rtc::PeerConnection::State::Closed) {
            return;
        }
        post(alive, [this, state]() {
            if (state == rtc::PeerConnection::State::Failed) {
                //: Why a phone could not connect to this Mudlet, or why its connection ended: the network between them failed. It ends a longer sentence, so it starts in lower case and has no final full stop
                finish(tr("the connection failed"));
            } else {
                //: Why a phone could not connect to this Mudlet, or why its connection ended: the phone closed it. It ends a longer sentence, so it starts in lower case and has no final full stop
                finish(tr("the phone left"));
            }
        });
    });
    mPeer->onDataChannel([this, alive](std::shared_ptr<rtc::DataChannel> channel) {
        // Set here, on libdatachannel's thread, not once posted, so that no message the phone sends at once is missed
        channel->onMessage([this, alive](rtc::message_variant message) {
            if (!std::holds_alternative<std::string>(message)) {
                return;
            }
            QByteArray json = QByteArray::fromStdString(std::get<std::string>(message));
            post(alive, [this, json = std::move(json)]() {
                if (!mFinished) {
                    emit frameReceived(json);
                }
            });
        });
        channel->onClosed([this, alive]() {
            post(alive, [this]() {
                //: Why a phone could not connect to this Mudlet, or why its connection ended: the phone closed it. It ends a longer sentence, so it starts in lower case and has no final full stop
                finish(tr("the phone closed the connection"));
            });
        });
        channel->setBufferedAmountLowThreshold(static_cast<size_t>(TRemoteEngine::csmLowWaterBytes));
        channel->onBufferedAmountLow([this, alive]() {
            post(alive, [this]() {
                emit drained();
            });
        });
        post(alive, [this, channel]() {
            // The protocol has one channel; a second would interleave its frames with the first's
            if (mFinished || mChannel) {
                channel->resetCallbacks();
                channel->close();
                return;
            }
            mChannel = channel;
            emit opened();
        });
    });

    // Browsers hide a phone's address on the local network behind a random .local name, which libdatachannel looks up
    // only for a candidate added on its own; without it this PC cannot send first, and its firewall drops the phone.
    // Looked up here, through the system, because libdatachannel would block its own thread on it
    static const QRegularExpression csmHiddenCandidate(qsl("^a=candidate:(\\S+ \\d+ \\S+ \\d+ )(\\S+\\.local)( [^\\r\\n]*)\\r?\\n"), QRegularExpression::MultilineOption);
    const QString sdp = QString(offerSdp).remove(csmHiddenCandidate);
    try {
        mPeer->setRemoteDescription(rtc::Description(sdp.toStdString(), rtc::Description::Type::Offer));
    } catch (const std::exception& e) {
        const QString why = QString::fromUtf8(e.what());
        if (mUdpPort) {
            //: Why a phone could not connect to this Mudlet: its offer could not be answered; %1 is libdatachannel's reason, in English, %2 the UDP port number set in the dialog. It ends a longer sentence after a colon: it starts in lower case, and its second sentence, which starts with a capital, has no final full stop
            finish(tr("the phone's offer could not be answered: %1. Another program, or another Mudlet, may be using UDP port %2").arg(why).arg(mUdpPort));
        } else {
            //: Why a phone could not connect to this Mudlet: its offer could not be answered; %1 is libdatachannel's reason, in English. It ends a longer sentence, so it starts in lower case and has no final full stop
            finish(tr("the phone's offer could not be answered: %1").arg(why));
        }
        return false;
    }

    for (const QRegularExpressionMatch& match : csmHiddenCandidate.globalMatch(offerSdp)) {
        const QString before = match.captured(1);
        const QString after = match.captured(3).trimmed();
        QHostInfo::lookupHost(match.captured(2), this, [this, before, after](const QHostInfo& info) {
            if (mHiddenAddressAdded) {
                return;
            }
            if (info.error() != QHostInfo::NoError) {
                mHiddenAddressError = info.errorString();
                qWarning().noquote() << "TRemotePeer: cannot look up the phone's local address" << info.hostName() << "-" << mHiddenAddressError;
                return;
            }
            for (const QHostAddress& address : info.addresses()) {
                if (address.protocol() != QAbstractSocket::IPv4Protocol && address.protocol() != QAbstractSocket::IPv6Protocol) {
                    continue;
                }
                try {
                    mPeer->addRemoteCandidate(rtc::Candidate(qsl("candidate:%1%2 %3").arg(before, address.toString(), after).toStdString()));
                    mHiddenAddressAdded = true;
                    mHiddenAddressError.clear();
                    return;
                } catch (const std::exception& e) {
                    mHiddenAddressError = QString::fromUtf8(e.what());
                    qWarning() << "TRemotePeer: could not add the phone's local address:" << e.what();
                }
            }
        });
    }
    return true;
}

void TRemotePeer::answer(const std::function<void(QString)>& onAnswer, const QString& sdp)
{
    if (mFinished || mAnswered) {
        return;
    }
    mAnswered = true;
    onAnswer(sdp);
}

QString TRemotePeer::offerFingerprint(const QString& offerSdp)
{
    // One line only: with more, which one DTLS is checked against depends on where each sits
    if (offerSdp.count(qsl("a=fingerprint"), Qt::CaseInsensitive) != 1) {
        return {};
    }
    try {
        const rtc::Description description(offerSdp.toStdString(), rtc::Description::Type::Offer);
        const std::optional<rtc::CertificateFingerprint> fingerprint = description.fingerprint();
        if (!fingerprint || fingerprint->algorithm != rtc::CertificateFingerprint::Algorithm::Sha256 || !fingerprint->isValid()) {
            return {};
        }
        return QString::fromStdString(fingerprint->value).toUpper();
    } catch (const std::exception&) {
        return {};
    }
}

QString TRemotePeer::path() const
{
    rtc::Candidate local;
    rtc::Candidate remote;
    if (!mPeer || !mPeer->getSelectedCandidatePair(&local, &remote)) {
        return {};
    }
    if (local.type() == rtc::Candidate::Type::Relayed || remote.type() == rtc::Candidate::Type::Relayed) {
        //: How a phone is connected to this Mudlet: through a relay server
        return tr("through a relay");
    }
    if (local.type() == rtc::Candidate::Type::Host && remote.type() == rtc::Candidate::Type::Host) {
        //: How a phone is connected to this Mudlet: both are on the same local network
        return tr("directly, on the same network");
    }
    //: How a phone is connected to this Mudlet: directly, over the internet
    return tr("directly, across the internet");
}

void TRemotePeer::sendFrame(const QByteArray& json)
{
    if (mFinished || mSendFailed || !mChannel) {
        return;
    }
    if (static_cast<size_t>(json.size()) > mChannel->maxMessageSize()) {
        qWarning() << "TRemotePeer: dropped a frame of" << json.size() << "bytes, more than the phone takes in one message";
        return;
    }
    try {
        mChannel->send(json.toStdString());
    } catch (const std::exception& e) {
        mSendFailed = true;
        //: Why a phone's connection to this Mudlet ended: sending to it failed; %1 is libdatachannel's reason, in English. It ends a longer sentence, so it starts in lower case and has no final full stop
        const QString why = tr("sending to the phone failed: %1").arg(QString::fromUtf8(e.what()));
        // Not from inside the engine's own call, which goes on to use this
        post(mAlive, [this, why]() {
            finish(why);
        });
    }
}

qsizetype TRemotePeer::maxFrameBytes() const
{
    if (!mChannel) {
        return csmDefaultFrameBytes;
    }
    return static_cast<qsizetype>(std::min<size_t>(mChannel->maxMessageSize(), std::numeric_limits<int>::max()));
}

qint64 TRemotePeer::bufferedBytes() const
{
    return mChannel ? static_cast<qint64>(mChannel->bufferedAmount()) : 0;
}

void TRemotePeer::close()
{
    post(mAlive, [this]() {
        //: Why a phone's connection to this Mudlet ended: it spoke a protocol this Mudlet does not. It ends a longer sentence, so it starts in lower case and has no final full stop
        finish(tr("the phone's app does not speak this Mudlet's protocol"));
    });
}

void TRemotePeer::finish(const QString& why)
{
    if (mFinished) {
        return;
    }
    mFinished = true;
    // Closed now, not when deleted later, so the phone learns at once
    if (mChannel) {
        mChannel->resetCallbacks();
        mChannel->close();
    }
    if (mPeer) {
        mPeer->resetCallbacks();
        mPeer->close();
    }
    emit finished(why);
}

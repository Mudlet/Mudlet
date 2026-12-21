#ifndef MUDLET_TREMOTEENGINE_H
#define MUDLET_TREMOTEENGINE_H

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

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <deque>

class Host;
class TBuffer;

// Where the engine writes its frames: a phone's data channel, or a test's stand-in. Each frame is one JSON object.
class TRemoteChannel
{
public:
    virtual ~TRemoteChannel() = default;
    virtual void sendFrame(const QByteArray& json) = 0;
    // What is written and not yet sent on
    virtual qint64 bufferedBytes() const = 0;
    // What a data channel carries in one message when the phone's offer names no size (RFC 8841)
    static constexpr qsizetype csmDefaultFrameBytes = 65536;
    virtual qsizetype maxFrameBytes() const { return csmDefaultFrameBytes; }
    // Ends the connection, as the engine does after refusing a hello or a frame that is not JSON; the caller must not
    // assume it has ended when this returns
    virtual void close() = 0;
};

// The Android engine host's protocol (Mudlet/android docs/protocol.md) for the profile in front, so a phone app works
// unchanged against it: the main console's lines, its last line, the connection's state and the game's hidden input;
// other requests are answered with `error`, as the protocol has an engine answer one it does not know. Switching the
// profile in front keeps the earlier lines; a paragraph Mudlet wrapped into rows is one line, as the phone wraps it.
class TRemoteEngine : public QObject
{
    Q_OBJECT

public:
    static constexpr int csmProtocolVersion = 54;
    // Past this much unsent, the phone is lagging, and only answers go to it until it drains below the low mark
    static constexpr qint64 csmHighWaterBytes = 4 * 1024 * 1024;
    static constexpr qint64 csmLowWaterBytes = 256 * 1024;
    static constexpr int csmMinimumRingLines = 2000;
    // What a phone is asked to keep at most, as the Android app's own engine does
    static constexpr int csmMaximumRingLines = 100000;

    // One stretch of a line's text with one look, as the protocol's runs carry it
    struct Run
    {
        int start = 0;
        int length = 0;
        qint64 fg = -1;
        qint64 bg = -1;
        int attributes = 0;
        bool operator==(const Run&) const = default;
    };

    explicit TRemoteEngine(QObject* parent = nullptr);

    // The profile whose main console is mirrored, the active one; null for none
    void setFront(Host* pHost);
    Host* front() const;
    // A phone's channel, replacing the one before; it says hello first
    void attach(TRemoteChannel* channel);
    void detach(TRemoteChannel* channel);
    void receive(const QByteArray& json);
    // The channel's unsent bytes fell below csmLowWaterBytes
    void channelDrained();

    const QString& instance() const { return mInstance; }
    qint64 lastSeq() const { return mNextSeq - 1; }
    // Mirrors what the front profile's main console holds now, as the next pass of the event loop would
    void flushNow() { flushFront(); }

private:
    struct StoredLine
    {
        qint64 seq = 0;
        QString text;
        QList<Run> runs;
        bool prompt = false;
        qint64 time = 0;
        bool deleted = false;
        // Changed after it was first stored, so a phone attaching again is sent it as it now is
        bool changed = false;
    };
    // A paragraph of the front profile's main console, as its rows hold it
    struct Paragraph
    {
        qint64 id = 0;
        QString text;
        QList<Run> runs;
        bool prompt = false;
        qint64 time = 0;
    };

    void watchFront();
    void queueFlush();
    void flushFront();
    void scanWholeBuffer(TBuffer& buffer);
    void resync();
    Paragraph paragraphAt(const TBuffer& buffer, int firstRow, int endRow) const;
    void runsOf(const TBuffer& buffer, int row, int offset, QList<Run>& runs) const;

    qint64 storeLine(const Paragraph& paragraph);
    void updateLine(qint64 seq, const Paragraph& paragraph);
    void deleteLine(qint64 seq);
    void sendLineUpdate(const StoredLine& line);
    void storeClear();
    void storeTail(const Paragraph& tail);
    void setStatus(const QString& key, const QString& value);
    void setHiddenInput(bool wanted);
    void trimRing();
    StoredLine* storedLine(qint64 seq);

    void greet(const QJsonObject& hello);
    void sendState();
    void sendLinesAfter(qint64 seq, bool replay);
    void sendTail();
    void catchUp();
    bool live() const;
    void sendLive(const QByteArray& json);
    void sendAnswer(const QJsonObject& frame);
    void sendError(const QString& message, const QJsonValue& re = QJsonValue());
    void checkLag();
    void sendSendError(const QString& why);

    void handleSend(const QJsonObject& message);
    void handleSendHidden(const QJsonObject& message);
    void handleDismissHidden();
    void handleConnect();
    void handleDisconnect();

    static QByteArray frame(const QJsonObject& object);
    QByteArray fittedFrame(QJsonObject object) const;
    static QJsonArray runsJson(const QList<Run>& runs);
    QByteArray lineFrame(const StoredLine& line, bool replay) const;
    QByteArray lineUpdatedFrame(const StoredLine& line) const;
    QByteArray tailFrame() const;
    QByteArray statusFrame(const QString& key, const QString& value) const;

    QString mInstance;
    qint64 mNextSeq = 1;
    std::deque<StoredLine> mRing;
    int mRingLimit = csmMinimumRingLines;
    // Every line up to this one has left the ring; 0 for none
    qint64 mTrimmedUpTo = 0;
    // The newest line when the console was last emptied; -1 for never
    qint64 mClearedAt = -1;
    Paragraph mTail;
    QHash<QString, QString> mStatus;
    bool mHiddenInput = false;

    TRemoteChannel* mpChannel = nullptr;
    bool mGreeted = false;
    bool mLagging = false;
    // The newest line the phone has been sent
    qint64 mUiSeq = 0;
    // Lines the phone had that changed while it lagged
    QSet<qint64> mMissedUpdates;

    QPointer<Host> mpFront;
    QList<QMetaObject::Connection> mFrontConnections;
    // The seq of each paragraph of the front profile's buffer mirrored so far, by the id of its first row; 0 for one
    // never sent
    QHash<qint64, qint64> mSeqOfParagraph;
    QSet<qint64> mDirtyParagraphs;
    QList<qint64> mRemovedSeqs;
    bool mScanWholeBuffer = false;
    bool mRemovalCoversEdit = false;
    bool mFlushQueued = false;
};

#endif // MUDLET_TREMOTEENGINE_H

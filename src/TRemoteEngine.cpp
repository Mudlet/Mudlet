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

#include "Host.h"
#include "TBuffer.h"
#include "TConsoleModel.h"
#include "ctelnet.h"
#include "utils.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <utility>

namespace {

constexpr qint64 csmRgbFlag = 0x1000000;

// The protocol's attribute bits, in the order of its table
constexpr int csmBold = 1;
constexpr int csmItalic = 2;
constexpr int csmUnderline = 4;
constexpr int csmStrikeOut = 8;
constexpr int csmReverse = 16;
constexpr int csmOverline = 32;
constexpr int csmBlink = 64;
constexpr int csmFastBlink = 128;
constexpr int csmConcealed = 256;

int attributesOf(const TChar& c)
{
    const TChar::AttributeFlags flags = c.allDisplayAttributes();
    int attributes = 0;
    if (flags & TChar::Bold) {
        attributes |= csmBold;
    }
    if (flags & TChar::Italic) {
        attributes |= csmItalic;
    }
    if (flags & (TChar::Underline | TChar::UnderlineWavy | TChar::UnderlineDotted | TChar::UnderlineDashed)) {
        attributes |= csmUnderline;
    }
    if (flags & TChar::StrikeOut) {
        attributes |= csmStrikeOut;
    }
    if (flags & TChar::Reverse) {
        attributes |= csmReverse;
    }
    if (flags & TChar::Overline) {
        attributes |= csmOverline;
    }
    // FastBlink wins when both are set, as the console draws it
    if (flags & TChar::FastBlink) {
        attributes |= csmFastBlink;
    } else if (flags & TChar::Blink) {
        attributes |= csmBlink;
    }
    if (flags & TChar::Concealed) {
        attributes |= csmConcealed;
    }
    return attributes;
}

qint64 colourOf(const QRgb colour, const QRgb defaultColour)
{
    const QRgb rgb = colour & 0xFFFFFF;
    return rgb == (defaultColour & 0xFFFFFF) ? -1 : (csmRgbFlag | rgb);
}

bool continuationRow(const TBuffer& buffer, const int row)
{
    return buffer.timeBuffer.at(row) == TBuffer::csmWrappedLineTimeStamp;
}

int paragraphStart(const TBuffer& buffer, int row)
{
    while (row > 0 && continuationRow(buffer, row)) {
        --row;
    }
    return std::max(row, 0);
}

int paragraphEnd(const TBuffer& buffer, const int firstRow, const int endRow)
{
    int row = firstRow + 1;
    while (row < endRow && continuationRow(buffer, row)) {
        ++row;
    }
    return row;
}

// Where the paragraph still being written starts: 0 for an empty buffer
int openParagraphStart(const TBuffer& buffer)
{
    return paragraphStart(buffer, static_cast<int>(buffer.lineBuffer.size()) - 1);
}

QString consoleColours(const TConsoleModel& model)
{
    return qsl("%1 %2").arg(model.mFgColor.name(QColor::HexRgb), model.mBgColor.name(QColor::HexRgb));
}

QString connectionStatus(const QAbstractSocket::SocketState state)
{
    switch (state) {
    case QAbstractSocket::ConnectedState:
        return qsl("connected");
    case QAbstractSocket::HostLookupState:
    case QAbstractSocket::ConnectingState:
        return qsl("connecting");
    default:
        return qsl("disconnected");
    }
}

} // namespace

TRemoteEngine::TRemoteEngine(QObject* parent)
: QObject(parent)
, mInstance(qsl("%1-%2").arg(QCoreApplication::applicationPid()).arg(QDateTime::currentMSecsSinceEpoch()))
{
    mStatus.insert(qsl("engineKind"), qsl("desktop"));
    mStatus.insert(qsl("connection"), qsl("disconnected"));
    mStatus.insert(qsl("scrollback"), QString::number(csmMinimumRingLines));
}

void TRemoteEngine::setFront(Host* pHost)
{
    if (mpFront == pHost) {
        return;
    }
    if (mpFront) {
        // What it wrote last goes out before another profile's lines follow
        flushFront();
        setStatus(qsl("profile"), qsl("%1 closed").arg(mpFront->getName()));
    }
    for (const QMetaObject::Connection& connection : std::as_const(mFrontConnections)) {
        disconnect(connection);
    }
    mFrontConnections.clear();
    mSeqOfParagraph.clear();
    mDirtyParagraphs.clear();
    mRemovedSeqs.clear();
    mScanWholeBuffer = false;
    mpFront = pHost;
    if (!mpFront) {
        storeTail({});
        setHiddenInput(false);
        setStatus(qsl("connection"), qsl("disconnected"));
        return;
    }

    mRingLimit = std::clamp(mpFront->getConsoleBufferSize(), csmMinimumRingLines, csmMaximumRingLines);
    TBuffer& buffer = mpFront->mainConsoleModel().buffer;
    buffer.keepLineIds();
    // Scrollback is seeded only while nothing has been stored yet: a profile that comes to the front after another
    // would otherwise repeat what the phone already has
    const bool seed = mNextSeq == 1;
    const int openStart = openParagraphStart(buffer);
    int kept = 0;
    int end = openStart;
    QList<std::pair<int, int>> seeded;
    for (int row = openStart - 1; row >= 0; --row) {
        if (continuationRow(buffer, row)) {
            continue;
        }
        if (seed && kept < mRingLimit) {
            seeded.prepend({row, end});
            ++kept;
        } else {
            mSeqOfParagraph.insert(buffer.lineIdBuffer.at(row), 0);
        }
        end = row;
    }
    for (const auto& [first, endRow] : std::as_const(seeded)) {
        const Paragraph paragraph = paragraphAt(buffer, first, endRow);
        mSeqOfParagraph.insert(paragraph.id, storeLine(paragraph));
    }

    watchFront();
    setStatus(qsl("profile"), qsl("%1 loaded").arg(mpFront->getName()));
    setStatus(qsl("connection"), connectionStatus(mpFront->mTelnet.getConnectionState()));
    setStatus(qsl("consoleColors"), consoleColours(mpFront->mainConsoleModel()));
    setStatus(qsl("scrollback"), QString::number(mRingLimit));
    setHiddenInput(mpFront->passwordEntryWanted());
    flushFront();
}

Host* TRemoteEngine::front() const
{
    return mpFront.data();
}

void TRemoteEngine::watchFront()
{
    Host* pHost = mpFront.data();
    TConsoleModel& model = pHost->mainConsoleModel();
    TConsoleModelNotifier* notifier = &model.mNotifier;
    TBuffer* buffer = &model.buffer;

    // Read as they are sent: a trim or a deletion moves every row after it before the flush runs
    mFrontConnections << connect(notifier, &TConsoleModelNotifier::linesChanged, this, [this, buffer](const int firstLine, const int lastLine) {
        const int rows = static_cast<int>(buffer->lineIdBuffer.size());
        for (int row = std::max(0, firstLine); row <= lastLine && row < rows; ++row) {
            mDirtyParagraphs.insert(buffer->lineIdBuffer.at(paragraphStart(*buffer, row)));
        }
        queueFlush();
    });
    mFrontConnections << connect(notifier, &TConsoleModelNotifier::linesRemoved, this, [this, buffer](const int firstLine, const int lastLine, const bool trimmed) {
        const int rows = static_cast<int>(buffer->lineIdBuffer.size());
        // A deletion that takes a paragraph's first rows but not its last has already handed its id to the row below
        const qint64 survivor = !trimmed && lastLine + 1 < rows ? buffer->lineIdBuffer.at(lastLine + 1) : -1;
        for (int row = std::max(0, firstLine); row <= lastLine && row < rows; ++row) {
            const qint64 id = buffer->lineIdBuffer.at(row);
            if (continuationRow(*buffer, row)) {
                if (!trimmed) {
                    mDirtyParagraphs.insert(buffer->lineIdBuffer.at(paragraphStart(*buffer, row)));
                }
                continue;
            }
            if (id == survivor) {
                mDirtyParagraphs.insert(id);
                continue;
            }
            const auto it = mSeqOfParagraph.constFind(id);
            if (it == mSeqOfParagraph.cend()) {
                continue;
            }
            if (!trimmed && it.value() > 0) {
                mRemovedSeqs.append(it.value());
            }
            mSeqOfParagraph.erase(it);
        }
        if (!trimmed) {
            // A script's deleteLine() sends contentEdited() next; this has already said all it changed
            mRemovalCoversEdit = true;
        }
        queueFlush();
    });
    mFrontConnections << connect(notifier, &TConsoleModelNotifier::bufferCleared, this, [this]() {
        mSeqOfParagraph.clear();
        mDirtyParagraphs.clear();
        mRemovedSeqs.clear();
        storeClear();
        queueFlush();
    });
    mFrontConnections << connect(notifier, &TConsoleModelNotifier::contentEdited, this, [this]() {
        if (std::exchange(mRemovalCoversEdit, false)) {
            return;
        }
        mScanWholeBuffer = true;
        queueFlush();
    });
    mFrontConnections << connect(notifier, &TConsoleModelNotifier::linesAppended, this, &TRemoteEngine::queueFlush);
    mFrontConnections << connect(notifier, &TConsoleModelNotifier::newLinesWritten, this, &TRemoteEngine::queueFlush);
    mFrontConnections << connect(notifier, &TConsoleModelNotifier::textPrinted, this, &TRemoteEngine::queueFlush);
    mFrontConnections << connect(notifier, &TConsoleModelNotifier::lineShown, this, &TRemoteEngine::queueFlush);
    mFrontConnections << connect(notifier, &TConsoleModelNotifier::colorsChanged, this, [this, &model]() {
        setStatus(qsl("consoleColors"), consoleColours(model));
    });

    mFrontConnections << connect(&pHost->mTelnet, &cTelnet::signal_connecting, this, [this]() {
        setStatus(qsl("connection"), qsl("connecting"));
    });
    mFrontConnections << connect(&pHost->mTelnet, &cTelnet::signal_connected, this, [this]() {
        setStatus(qsl("connection"), qsl("connected"));
    });
    const auto disconnected = [this]() {
        setStatus(qsl("connection"), qsl("disconnected"));
    };
    mFrontConnections << connect(&pHost->mTelnet, &cTelnet::signal_disconnected, this, disconnected);
    mFrontConnections << connect(&pHost->mTelnet, &cTelnet::signal_connectingCalledOff, this, disconnected);
    mFrontConnections << connect(pHost, &Host::signal_passwordEntryWantedChanged, this, &TRemoteEngine::setHiddenInput);
}

void TRemoteEngine::queueFlush()
{
    if (mFlushQueued) {
        return;
    }
    mFlushQueued = true;
    // Once the pass that wrote the text is over, so the triggers that gag or rewrite a line have had their say
    QMetaObject::invokeMethod(this, &TRemoteEngine::flushFront, Qt::QueuedConnection);
}

void TRemoteEngine::runsOf(const TBuffer& buffer, const int row, const int offset, QList<Run>& runs) const
{
    const TLineFormat& format = buffer.buffer.at(static_cast<size_t>(row));
    const int textLength = static_cast<int>(buffer.lineBuffer.at(row).size());
    const int length = std::min(textLength, static_cast<int>(format.size()));
    const QRgb defaultFg = mpFront->mainConsoleModel().mFgColor.rgb();
    const QRgb defaultBg = mpFront->mainConsoleModel().mBgColor.rgb();
    // skip is how many leading characters of the row were left out of the paragraph's text
    const int skip = std::max(0, -offset);
    for (int i = skip; i < length; ++i) {
        const TChar& c = format[static_cast<TLineFormat::size_type>(i)];
        const qint64 fg = colourOf(c.foregroundRgba(), defaultFg);
        const qint64 bg = colourOf(c.backgroundRgba(), defaultBg);
        const int attributes = attributesOf(c);
        const int at = offset + i;
        if (!runs.isEmpty()) {
            Run& last = runs.last();
            if (last.start + last.length == at && last.fg == fg && last.bg == bg && last.attributes == attributes) {
                ++last.length;
                continue;
            }
        }
        runs.append({at, 1, fg, bg, attributes});
    }
}

TRemoteEngine::Paragraph TRemoteEngine::paragraphAt(const TBuffer& buffer, const int firstRow, const int endRow) const
{
    Paragraph paragraph;
    paragraph.id = buffer.lineIdBuffer.at(firstRow);
    paragraph.prompt = buffer.promptBuffer.at(firstRow);
    const qint64 time = buffer.timeBuffer.at(firstRow);
    paragraph.time = time >= 0 ? time : QDateTime::currentMSecsSinceEpoch();
    for (int row = firstRow; row < endRow; ++row) {
        const QString& text = buffer.lineBuffer.at(row);
        // A paragraph's first row carries the wrap indent; a later one may carry the hanging indent
        int indent = row == firstRow ? buffer.wrapGapBuffer.at(row) : buffer.mWrapHangingIndent;
        int leadingSpaces = 0;
        while (leadingSpaces < text.size() && leadingSpaces < indent && text.at(leadingSpaces) == QChar::Space) {
            ++leadingSpaces;
        }
        indent = leadingSpaces;
        if (row != firstRow) {
            paragraph.text.append(QString(buffer.wrapGapBuffer.at(row), QChar::Space));
        }
        const int offset = static_cast<int>(paragraph.text.size()) - indent;
        paragraph.text.append(QStringView(text).mid(indent));
        runsOf(buffer, row, offset, paragraph.runs);
    }
    // Text in the console's own colours needs no run
    paragraph.runs.removeIf([](const Run& run) {
        return run.fg == -1 && run.bg == -1 && run.attributes == 0;
    });
    return paragraph;
}

void TRemoteEngine::flushFront()
{
    mFlushQueued = false;
    mRemovalCoversEdit = false;
    if (!mpFront) {
        return;
    }
    TBuffer& buffer = mpFront->mainConsoleModel().buffer;
    if (!buffer.lineIdsKept()) {
        buffer.keepLineIds();
    }
    for (const qint64 seq : std::as_const(mRemovedSeqs)) {
        deleteLine(seq);
    }
    mRemovedSeqs.clear();
    if (mScanWholeBuffer) {
        mScanWholeBuffer = false;
        scanWholeBuffer(buffer);
    }

    const int rows = static_cast<int>(buffer.lineBuffer.size());
    if (rows == 0) {
        storeTail({});
        return;
    }
    const int openStart = openParagraphStart(buffer);

    // Only a paragraph the phone has can be updated; looking for any other would walk the whole buffer
    mDirtyParagraphs.removeIf([this](const qint64 id) {
        return mSeqOfParagraph.value(id) <= 0;
    });
    for (int row = openStart - 1; row >= 0 && !mDirtyParagraphs.isEmpty(); --row) {
        const qint64 id = buffer.lineIdBuffer.at(row);
        if (!continuationRow(buffer, row) && mDirtyParagraphs.remove(id)) {
            updateLine(mSeqOfParagraph.value(id), paragraphAt(buffer, row, paragraphEnd(buffer, row, openStart)));
        }
    }
    mDirtyParagraphs.clear();

    QList<std::pair<int, int>> fresh;
    int end = openStart;
    for (int row = openStart - 1; row >= 0; --row) {
        if (continuationRow(buffer, row)) {
            continue;
        }
        if (mSeqOfParagraph.contains(buffer.lineIdBuffer.at(row))) {
            break;
        }
        fresh.prepend({row, end});
        end = row;
    }
    for (const auto& [first, endRow] : std::as_const(fresh)) {
        const Paragraph paragraph = paragraphAt(buffer, first, endRow);
        mSeqOfParagraph.insert(paragraph.id, storeLine(paragraph));
    }

    storeTail(paragraphAt(buffer, openStart, rows));
}

void TRemoteEngine::scanWholeBuffer(TBuffer& buffer)
{
    const int openStart = openParagraphStart(buffer);
    QSet<qint64> present;
    int newestMapped = -1;
    int oldestFresh = -1;
    for (int row = 0; row < openStart; ++row) {
        if (continuationRow(buffer, row)) {
            continue;
        }
        const qint64 id = buffer.lineIdBuffer.at(row);
        present.insert(id);
        if (mSeqOfParagraph.contains(id)) {
            newestMapped = row;
        } else if (oldestFresh < 0) {
            oldestFresh = row;
        }
    }
    for (auto it = mSeqOfParagraph.begin(); it != mSeqOfParagraph.end();) {
        if (present.contains(it.key())) {
            ++it;
            continue;
        }
        if (it.value() > 0) {
            deleteLine(it.value());
        }
        it = mSeqOfParagraph.erase(it);
    }
    // The protocol has no way to put a line between two the phone has, so a script that split or moved lines above the
    // newest one sent has the phone start again from what the console now holds
    if (oldestFresh >= 0 && oldestFresh < newestMapped) {
        resync();
        return;
    }
    // A rewrite that kept every paragraph where it was can still have changed their text
    for (int row = 0; row < openStart; ++row) {
        if (continuationRow(buffer, row)) {
            continue;
        }
        mDirtyParagraphs.insert(buffer.lineIdBuffer.at(row));
    }
}

void TRemoteEngine::resync()
{
    storeClear();
    mSeqOfParagraph.clear();
    mDirtyParagraphs.clear();
    if (!mpFront) {
        return;
    }
    const TBuffer& buffer = mpFront->mainConsoleModel().buffer;
    const int openStart = openParagraphStart(buffer);
    int kept = 0;
    for (int row = openStart - 1; row >= 0; --row) {
        if (continuationRow(buffer, row)) {
            continue;
        }
        // The newest of them are sent by flushFront(), as fresh lines; these are older than the ring keeps
        if (++kept > mRingLimit) {
            mSeqOfParagraph.insert(buffer.lineIdBuffer.at(row), 0);
        }
    }
}

qint64 TRemoteEngine::storeLine(const Paragraph& paragraph)
{
    StoredLine line;
    line.seq = mNextSeq++;
    line.text = paragraph.text;
    line.runs = paragraph.runs;
    line.prompt = paragraph.prompt;
    line.time = paragraph.time;
    mRing.push_back(line);
    trimRing();
    if (live()) {
        sendLive(lineFrame(mRing.back(), false));
        mUiSeq = line.seq;
    }
    return line.seq;
}

void TRemoteEngine::updateLine(const qint64 seq, const Paragraph& paragraph)
{
    StoredLine* line = storedLine(seq);
    if (!line || line->deleted || (line->text == paragraph.text && line->runs == paragraph.runs && line->prompt == paragraph.prompt)) {
        return;
    }
    line->text = paragraph.text;
    line->runs = paragraph.runs;
    line->prompt = paragraph.prompt;
    line->changed = true;
    sendLineUpdate(*line);
}

void TRemoteEngine::deleteLine(const qint64 seq)
{
    StoredLine* line = storedLine(seq);
    if (!line || line->deleted) {
        return;
    }
    line->deleted = true;
    line->changed = true;
    line->text.clear();
    line->runs.clear();
    sendLineUpdate(*line);
}

void TRemoteEngine::sendLineUpdate(const StoredLine& line)
{
    if (!mpChannel || !mGreeted || line.seq > mUiSeq) {
        return;
    }
    if (mLagging) {
        mMissedUpdates.insert(line.seq);
        return;
    }
    sendLive(lineUpdatedFrame(line));
}

void TRemoteEngine::storeClear()
{
    mRing.clear();
    mMissedUpdates.clear();
    mClearedAt = mNextSeq - 1;
    mTail = {};
    if (live()) {
        sendLive(frame({{qsl("t"), qsl("clear")}}));
    }
}

void TRemoteEngine::storeTail(const Paragraph& tail)
{
    if (tail.text == mTail.text && tail.runs == mTail.runs && tail.prompt == mTail.prompt) {
        return;
    }
    mTail = tail;
    if (live()) {
        sendTail();
    }
}

void TRemoteEngine::setStatus(const QString& key, const QString& value)
{
    const auto it = mStatus.constFind(key);
    if (it != mStatus.cend() && it.value() == value) {
        return;
    }
    mStatus.insert(key, value);
    if (live()) {
        sendLive(statusFrame(key, value));
    }
}

void TRemoteEngine::setHiddenInput(const bool wanted)
{
    if (mHiddenInput == wanted) {
        return;
    }
    mHiddenInput = wanted;
    if (live()) {
        sendLive(frame({{qsl("t"), qsl("hiddenInput")}, {qsl("wanted"), wanted}}));
    }
}

void TRemoteEngine::trimRing()
{
    while (static_cast<int>(mRing.size()) > mRingLimit) {
        mTrimmedUpTo = mRing.front().seq;
        mMissedUpdates.remove(mTrimmedUpTo);
        mRing.pop_front();
    }
}

TRemoteEngine::StoredLine* TRemoteEngine::storedLine(const qint64 seq)
{
    if (mRing.empty() || seq < mRing.front().seq || seq > mRing.back().seq) {
        return nullptr;
    }
    // Seqs only grow along the ring, so a binary search finds one
    const auto it = std::lower_bound(mRing.begin(), mRing.end(), seq, [](const StoredLine& line, const qint64 wanted) {
        return line.seq < wanted;
    });
    return it != mRing.end() && it->seq == seq ? &*it : nullptr;
}

void TRemoteEngine::attach(TRemoteChannel* channel)
{
    mpChannel = channel;
    mGreeted = false;
    mLagging = false;
    mMissedUpdates.clear();
    mUiSeq = 0;
}

void TRemoteEngine::detach(TRemoteChannel* channel)
{
    if (mpChannel != channel) {
        return;
    }
    mpChannel = nullptr;
    mGreeted = false;
    mLagging = false;
    mMissedUpdates.clear();
}

void TRemoteEngine::receive(const QByteArray& json)
{
    if (!mpChannel) {
        return;
    }
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (!document.isObject()) {
        sendError(qsl("not a JSON object"));
        mpChannel->close();
        return;
    }
    const QJsonObject message = document.object();
    const QString type = message.value(qsl("t")).toString();
    if (type == qsl("hello") && message.value(qsl("v")).toInt(-1) == csmProtocolVersion) {
        greet(message);
        return;
    }
    if (type == qsl("hello") || !mGreeted) {
        sendError(qsl("expected hello with v=%1").arg(csmProtocolVersion));
        mpChannel->close();
        return;
    }
    if (type == qsl("ping")) {
        QJsonObject pong{{qsl("t"), qsl("pong")}};
        if (message.contains(qsl("id"))) {
            pong.insert(qsl("id"), message.value(qsl("id")));
        }
        sendAnswer(pong);
    } else if (type == qsl("send")) {
        handleSend(message);
    } else if (type == qsl("sendHidden")) {
        handleSendHidden(message);
    } else if (type == qsl("dismissHidden")) {
        handleDismissHidden();
    } else if (type == qsl("connect")) {
        handleConnect();
    } else if (type == qsl("disconnect")) {
        handleDisconnect();
    } else {
        sendError(qsl("unknown type %1").arg(type), message.value(qsl("id")));
    }
}

void TRemoteEngine::greet(const QJsonObject& hello)
{
    // What arrived since the last pass goes out with the rest
    flushFront();
    const bool sameInstance = hello.value(qsl("instance")).toString() == mInstance;
    const qint64 uiLast = sameInstance ? std::clamp<qint64>(static_cast<qint64>(hello.value(qsl("lastSeq")).toDouble()), 0, mNextSeq - 1) : 0;

    mGreeted = true;
    mLagging = false;
    mMissedUpdates.clear();
    mpChannel->sendFrame(frame({{qsl("t"), qsl("hello")}, {qsl("v"), csmProtocolVersion}, {qsl("pid"), static_cast<qint64>(QCoreApplication::applicationPid())}, {qsl("instance"), mInstance}}));
    mUiSeq = uiLast;
    sendLinesAfter(uiLast, true);
    if (sameInstance) {
        for (const StoredLine& line : mRing) {
            if (line.seq > uiLast) {
                break;
            }
            if (line.changed) {
                mpChannel->sendFrame(lineUpdatedFrame(line));
            }
        }
    }
    sendTail();
    sendState();
    // The last line sent, not the newest: when lag cut the replay short, a phone dropped before the rest reached it
    // asks for the rest in its next hello
    mpChannel->sendFrame(frame({{qsl("t"), qsl("synced")}, {qsl("seq"), mUiSeq}}));
    checkLag();
}

void TRemoteEngine::sendState()
{
    for (auto it = mStatus.cbegin(); it != mStatus.cend(); ++it) {
        mpChannel->sendFrame(statusFrame(it.key(), it.value()));
    }
    mpChannel->sendFrame(frame({{qsl("t"), qsl("hiddenInput")}, {qsl("wanted"), mHiddenInput}}));
}

void TRemoteEngine::sendLinesAfter(const qint64 seq, const bool replay)
{
    if (mClearedAt >= 0 && (seq == 0 || mClearedAt >= seq)) {
        mpChannel->sendFrame(frame({{qsl("t"), qsl("clear")}}));
    }
    const qint64 from = std::max(seq, mClearedAt);
    if (mTrimmedUpTo > from) {
        mpChannel->sendFrame(frame({{qsl("t"), qsl("gap")}, {qsl("skipped"), mTrimmedUpTo - from}}));
    }
    for (const StoredLine& line : mRing) {
        if (line.seq <= from) {
            continue;
        }
        mUiSeq = line.seq;
        // A line a script deleted before the phone had it is not sent, and its seq is skipped
        if (line.deleted) {
            continue;
        }
        mpChannel->sendFrame(lineFrame(line, replay));
        if (mpChannel->bufferedBytes() > csmHighWaterBytes) {
            mLagging = true;
            return;
        }
    }
    mUiSeq = std::max(mUiSeq, mNextSeq - 1);
}

void TRemoteEngine::sendTail()
{
    mpChannel->sendFrame(tailFrame());
}

void TRemoteEngine::catchUp()
{
    mLagging = false;
    sendState();
    QList<qint64> missed(mMissedUpdates.cbegin(), mMissedUpdates.cend());
    std::sort(missed.begin(), missed.end());
    mMissedUpdates.clear();
    for (const qint64 seq : std::as_const(missed)) {
        if (const StoredLine* line = storedLine(seq)) {
            mpChannel->sendFrame(lineUpdatedFrame(*line));
        }
    }
    sendLinesAfter(mUiSeq, false);
    if (!mLagging) {
        sendTail();
        checkLag();
    }
}

void TRemoteEngine::channelDrained()
{
    if (mpChannel && mGreeted && mLagging && mpChannel->bufferedBytes() < csmLowWaterBytes) {
        catchUp();
    }
}

bool TRemoteEngine::live() const
{
    return mpChannel && mGreeted && !mLagging;
}

void TRemoteEngine::sendLive(const QByteArray& json)
{
    mpChannel->sendFrame(json);
    checkLag();
}

void TRemoteEngine::checkLag()
{
    if (mpChannel && mpChannel->bufferedBytes() > csmHighWaterBytes) {
        mLagging = true;
    }
}

void TRemoteEngine::sendAnswer(const QJsonObject& answer)
{
    if (mpChannel) {
        mpChannel->sendFrame(frame(answer));
    }
}

void TRemoteEngine::sendError(const QString& message, const QJsonValue& re)
{
    QJsonObject error{{qsl("t"), qsl("error")}, {qsl("message"), message}};
    if (!re.isUndefined() && !re.isNull()) {
        error.insert(qsl("re"), re);
    }
    sendAnswer(error);
}

void TRemoteEngine::sendSendError(const QString& why)
{
    // A status, which the phone shows as it shows the others; the text typed is never in it
    sendAnswer({{qsl("t"), qsl("status")}, {qsl("key"), qsl("sendError")}, {qsl("value"), why}});
}

void TRemoteEngine::handleSend(const QJsonObject& message)
{
    if (!mpFront) {
        sendError(qsl("send: no profile is open"));
        return;
    }
    // As the command line sends a paste: each line of it a command of its own, all to the profile it was typed for,
    // though an alias on one of them may bring another to the front or close this one
    const QPointer<Host> pHost = mpFront;
    const QStringList commands = message.value(qsl("text")).toString().split(QChar::LineFeed);
    for (QString command : commands) {
        if (!pHost) {
            return;
        }
        if (command.endsWith(QChar::CarriageReturn)) {
            command.chop(1);
        }
        pHost->send(command, true, false);
        // An alias may have closed the profile
        if (pHost) {
            pHost->playerSentLineFromCommandLine();
        }
    }
}

void TRemoteEngine::handleSendHidden(const QJsonObject& message)
{
    QString text = message.value(qsl("text")).toString();
    text.remove(QChar::CarriageReturn);
    text.remove(QChar::LineFeed);
    if (!mpFront || !mpFront->passwordEntryWanted()) {
        sendSendError(qsl("the game is not asking for hidden input"));
        return;
    }
    if (!mpFront->sendPasswordEntry(std::move(text))) {
        sendSendError(qsl("the hidden input was not sent: Mudlet is not connected to the game"));
    }
}

void TRemoteEngine::handleDismissHidden()
{
    if (!mpFront || !mpFront->passwordEntryWanted()) {
        sendSendError(qsl("the game is not asking for hidden input"));
        return;
    }
    mpFront->dismissPasswordEntry();
}

void TRemoteEngine::handleConnect()
{
    if (!mpFront) {
        sendError(qsl("connect: no profile is open"));
        return;
    }
    // The profile's own address: the phone cannot point this PC at another game
    const auto state = mpFront->mTelnet.getConnectionState();
    if (state == QAbstractSocket::UnconnectedState) {
        mpFront->mTelnet.connectIt(mpFront->getUrl(), mpFront->getPort());
    }
}

void TRemoteEngine::handleDisconnect()
{
    if (!mpFront) {
        sendError(qsl("disconnect: no profile is open"));
        return;
    }
    mpFront->mTelnet.disconnectIt();
}

QByteArray TRemoteEngine::frame(const QJsonObject& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QJsonArray TRemoteEngine::runsJson(const QList<Run>& runs)
{
    QJsonArray array;
    for (const Run& run : runs) {
        QJsonArray item{run.start, run.length, run.fg};
        if (run.bg != -1 || run.attributes != 0) {
            item.append(run.bg);
            item.append(run.attributes);
        }
        array.append(item);
    }
    return array;
}

QByteArray TRemoteEngine::lineFrame(const StoredLine& line, const bool replay) const
{
    QJsonObject object{{qsl("t"), qsl("line")}, {qsl("seq"), line.seq}, {qsl("text"), line.text}, {qsl("runs"), runsJson(line.runs)}, {qsl("prompt"), line.prompt}, {qsl("time"), line.time}};
    if (replay) {
        object.insert(qsl("replay"), true);
    }
    return fittedFrame(object);
}

QByteArray TRemoteEngine::fittedFrame(QJsonObject object) const
{
    const qsizetype limit = mpChannel ? mpChannel->maxFrameBytes() : TRemoteChannel::csmDefaultFrameBytes;
    QByteArray json = frame(object);
    if (json.size() <= limit) {
        return json;
    }
    // A frame the channel will not carry would leave the phone a seq short: the colours go first, then the end of the text
    object.insert(qsl("runs"), QJsonArray());
    json = frame(object);
    QString text = object.value(qsl("text")).toString();
    while (json.size() > limit && !text.isEmpty()) {
        const qsizetype over = json.size() - limit;
        text.chop(std::min(over, text.size()));
        object.insert(qsl("text"), text);
        json = frame(object);
    }
    return json;
}

QByteArray TRemoteEngine::lineUpdatedFrame(const StoredLine& line) const
{
    if (line.deleted) {
        return frame({{qsl("t"), qsl("lineUpdated")}, {qsl("seq"), line.seq}, {qsl("deleted"), true}});
    }
    return fittedFrame({{qsl("t"), qsl("lineUpdated")}, {qsl("seq"), line.seq}, {qsl("text"), line.text}, {qsl("runs"), runsJson(line.runs)}, {qsl("prompt"), line.prompt}});
}

QByteArray TRemoteEngine::tailFrame() const
{
    return fittedFrame({{qsl("t"), qsl("tail")}, {qsl("text"), mTail.text}, {qsl("runs"), runsJson(mTail.runs)}, {qsl("prompt"), mTail.prompt}, {qsl("time"), mTail.text.isEmpty() ? 0 : mTail.time}});
}

QByteArray TRemoteEngine::statusFrame(const QString& key, const QString& value) const
{
    return frame({{qsl("t"), qsl("status")}, {qsl("key"), key}, {qsl("value"), value}});
}

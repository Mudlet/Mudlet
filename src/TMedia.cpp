/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014-2017 by Ahmed Charles - acharles@outlook.com       *
 *   Copyright (C) 2014-2020, 2022-2026 by Stephen Lyons - slysven1@pm.me  *
 *   Copyright (C) 2025 by Mike Conley - mike.conley@stickmud.com          *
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


#include "TMedia.h"

#include "HostManager.h"
#include "MudletApp.h"
#include "MudletMedia.h"
#include "TDebug.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMetaMethod>
#include <QNetworkDiskCache>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>

using namespace std::chrono_literals;

namespace {
// Holds TMediaPlayer::reservedForPlay() for as long as its holder owns that player, however its
// scope is left.
class MediaPlayerReservation
{
public:
    MediaPlayerReservation() = default;
    ~MediaPlayerReservation()
    {
        if (mPlayer) {
            mPlayer->setReservedForPlay(false);
        }
    }
    Q_DISABLE_COPY(MediaPlayerReservation)

    void reserve(const std::shared_ptr<TMediaPlayer>& player)
    {
        if (mPlayer) {
            mPlayer->setReservedForPlay(false);
        }
        mPlayer = player;
        if (mPlayer) {
            mPlayer->setReservedForPlay(true);
        }
    }

private:
    std::shared_ptr<TMediaPlayer> mPlayer;
};

// parseJSONByMediaType() gives MediaTypeNotSet both for an absent/null/empty "type" and for an
// unknown one; only the former may be defaulted.
bool mediaTypeNamed(const QJsonObject& json)
{
    const auto mediaTypeJSON = json.value(qsl("type"));

    if (mediaTypeJSON.isUndefined() || mediaTypeJSON.isNull()) {
        return false;
    }

    return !mediaTypeJSON.isString() || !mediaTypeJSON.toString().isEmpty();
}

struct AudioFrame
{
    qint64 length = 0;
    // 0 when the header doesn't say
    int channels = 0;
    // The header bits every frame of one stream shares
    int streamBits = 0;
};

// The MPEG layer III frame starting at pos, with a length of 0 if there is none
AudioFrame mp3FrameAt(const QByteArrayView data, const qint64 pos)
{
    if (pos + 4 > data.size()) {
        return {};
    }

    const auto* header = reinterpret_cast<const uchar*>(data.data() + pos);
    if (header[0] != 0xFF || (header[1] & 0xE6) != 0xE2) {
        return {};
    }

    static constexpr int mpeg1Kbps[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
    static constexpr int mpeg2Kbps[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
    // Indexed by the header's version bits: 0 is MPEG-2.5, 2 is MPEG-2, 3 is MPEG-1
    static constexpr int sampleRates[4][3] = {{11025, 12000, 8000}, {}, {22050, 24000, 16000}, {44100, 48000, 32000}};
    const int version = (header[1] >> 3) & 3;
    const int bitrateIndex = header[2] >> 4;
    const int rateIndex = (header[2] >> 2) & 3;

    if (version == 1 || bitrateIndex == 0 || bitrateIndex == 15 || rateIndex == 3) {
        return {};
    }

    const int sampleRate = sampleRates[version][rateIndex];
    const int padding = (header[2] >> 1) & 1;
    const qint64 length = (version == 3 ? 144000 * mpeg1Kbps[bitrateIndex] : 72000 * mpeg2Kbps[bitrateIndex]) / sampleRate + padding;
    const int channels = (header[3] >> 6) == 3 ? 1 : 2;
    const int streamBits = (header[1] & 0x1E) << 8 | (header[2] & 0x0C);
    return {length, channels, streamBits};
}

// The AAC frame with an ADTS header starting at pos, with a length of 0 if there is none
AudioFrame aacFrameAt(const QByteArrayView data, const qint64 pos)
{
    if (pos + 7 > data.size()) {
        return {};
    }

    const auto* header = reinterpret_cast<const uchar*>(data.data() + pos);
    if (header[0] != 0xFF || (header[1] & 0xF6) != 0xF0 || ((header[2] >> 2) & 0x0F) > 12) {
        return {};
    }

    const qint64 length = (header[3] & 3) << 11 | header[4] << 3 | header[5] >> 5;
    if (length <= 7) {
        return {};
    }

    const int configuration = (header[2] & 1) << 2 | header[3] >> 6;
    const int channels = configuration == 7 ? 8 : configuration;
    const int streamBits = (header[1] & 0x0E) << 8 | (header[2] & 0xFC);
    return {length, channels, streamBits};
}

// Gives up when the first frame isn't within firstFrameLimit of the start, or of the end of an ID3 tag there
bool framesLoseChannels(const QByteArrayView data, AudioFrame (*frameAt)(QByteArrayView, qint64), const qint64 firstFrameLimit)
{
    qint64 pos = 0;

    // ID3v2: a 10 byte header holding a syncsafe size, plus 10 more if a footer follows
    while (pos + 10 <= data.size() && data.sliced(pos).startsWith("ID3")) {
        const auto* tag = reinterpret_cast<const uchar*>(data.data() + pos);
        pos += 10 + ((tag[6] & 0x7F) << 21 | (tag[7] & 0x7F) << 14 | (tag[8] & 0x7F) << 7 | (tag[9] & 0x7F)) + ((tag[5] & 0x10) ? 10 : 0);
    }

    const qint64 searchEnd = pos + firstFrameLimit;
    int mostChannels = 0;
    // Whether the last frame counted ran into one starting here
    bool expected = false;

    while (pos < data.size() && (mostChannels > 0 || pos < searchEnd)) {
        const AudioFrame frame = frameAt(data, pos);
        const AudioFrame next = frame.length > 0 ? frameAt(data, pos + frame.length) : AudioFrame{};
        const bool runsOn = next.length > 0 && next.streamBits == frame.streamBits;

        // A frame counts when it runs into another of its version and rate, or when the last one ran into it and it
        // fits in the file: anything else is a false sync, as in a tag or junk. A stream may change rate partway, as
        // when two files are joined, and FFmpeg follows it
        if (!runsOn && !(expected && frame.length > 0 && pos + frame.length <= data.size())) {
            expected = false;
            ++pos;
            continue;
        }

        // A start with fewer channels doesn't settle it: playback can start at a later part with more
        if (frame.channels > 0 && frame.channels < mostChannels) {
            return true;
        }

        mostChannels = std::max(mostChannels, frame.channels);
        expected = next.length > 0;
        pos += frame.length;
    }

    return false;
}

// Ogg files joined end to end play as one, each part starting with a page that holds its Vorbis header. Opus and FLAC
// parts are safe, as FFmpeg keeps to the first part's channels.
bool vorbisLosesChannels(const QByteArrayView data)
{
    static constexpr qint64 pageHeaderSize = 27;
    static constexpr qint64 channelsOffset = 11;
    int mostChannels = 0;
    // Tracks that play side by side have their first pages in a row; only the next part's come after other pages
    bool partCounted = false;
    qint64 pos = 0;

    while ((pos = data.indexOf("OggS", pos)) != -1 && pos + pageHeaderSize <= data.size()) {
        const auto* page = reinterpret_cast<const uchar*>(data.data() + pos);
        const qint64 bodyStart = pos + pageHeaderSize + page[26];
        if (bodyStart > data.size()) {
            break;
        }

        const QByteArrayView body = data.sliced(bodyStart);
        const bool startsStream = page[5] & 2;
        partCounted = partCounted && startsStream;
        if (startsStream && !partCounted && body.size() > channelsOffset && body.startsWith("\x01vorbis")) {
            const int channels = static_cast<uchar>(body[channelsOffset]);
            if (channels < mostChannels) {
                return true;
            }
            mostChannels = channels;
            partCounted = true;
        }

        pos = std::accumulate(page + pageHeaderSize, page + pageHeaderSize + page[26], bodyStart);
    }

    return false;
}

// Qt 6.12's FFmpeg backend builds its resampler from the first frame it plays and rebuilds it only on a seek or an
// output change, so a mono frame after a stereo one makes swresample read a missing channel. It tells the format
// from the content, so the file's name settles nothing.
bool losesChannels(const QString& fileName)
{
    static QHash<QString, bool> verdicts;
    const QFileInfo info(fileName);
    const QString key = qsl("%1|%2|%3").arg(info.absoluteFilePath(), QString::number(info.size()), QString::number(info.lastModified().toMSecsSinceEpoch()));

    if (const auto known = verdicts.constFind(key); known != verdicts.cend()) {
        return known.value();
    }

    QFile file(fileName);
    const qint64 size = file.open(QIODevice::ReadOnly) ? file.size() : 0;
    const uchar* mapped = size > 0 ? file.map(0, size) : nullptr;

    if (!mapped) {
        return false;
    }

    const QByteArrayView data(mapped, size);
    bool verdict = false;
    if (data.startsWith("OggS")) {
        verdict = vorbisLosesChannels(data);
    } else if (!data.startsWith("fLaC")) { // whose silent frames can pass for AAC ones
        // Where FFmpeg stops looking for a first frame too, unless the file's name gives the format away
        static constexpr qint64 probeLimit = 1024 * 1024;
        static const QStringList mp3Suffixes{qsl("mp3"), qsl("mp2"), qsl("m2a"), qsl("mpa")};
        const QString suffix = info.suffix().toLower();
        verdict = framesLoseChannels(data, mp3FrameAt, mp3Suffixes.contains(suffix) ? size : probeLimit) || framesLoseChannels(data, aacFrameAt, suffix == qsl("aac") ? size : probeLimit);
    }
    verdicts.insert(key, verdict);
    return verdict;
}

// An unknown type is refused, not read as an absent one: a Play would default to a sound that the
// server's stop for the type it meant never reaches, and a Stop or Pause would act on every type.
bool unknownMediaTypeRefused(const QJsonObject& json, const TMediaData& mediaData, const QString& request)
{
    if (mediaData.mediaType() != TMediaData::MediaTypeNotSet || !mediaTypeNamed(json)) {
        return false;
    }

    const auto mediaTypeJSON = json.value(qsl("type"));
    // toVariant().toString() gives nothing for an array or an object
    const QString named = mediaTypeJSON.isArray()    ? QString::fromUtf8(QJsonDocument(mediaTypeJSON.toArray()).toJson(QJsonDocument::Compact))
                          : mediaTypeJSON.isObject() ? QString::fromUtf8(QJsonDocument(mediaTypeJSON.toObject()).toJson(QJsonDocument::Compact))
                                                     : mediaTypeJSON.toVariant().toString();
    qWarning().noquote() << qsl("TMedia WARNING - ignored a %1 naming an unknown media type: %2.").arg(request, named);
    return true;
}

// As the game sent it, for a warning: toVariant().toString() gives nothing for an array or an object
QString jsonText(const QJsonValue& value)
{
    if (value.isArray()) {
        return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
    }
    if (value.isObject()) {
        return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
    }
    return value.toVariant().toString();
}

// A number field may arrive as a JSON number or as a string, and need not be whole. Not toInt(),
// which gives 0 for any number that is not whole - the preload volume, or the default elsewhere.
std::optional<double> mediaNumber(const QJsonValue& value)
{
    bool isNumber = value.isDouble();
    double number = value.toDouble();

    if (value.isString()) {
        number = value.toString().toDouble(&isNumber);
    }

    if (!isNumber || !std::isfinite(number)) {
        return std::nullopt;
    }

    // qRound() of anything outside int's range is undefined
    return std::clamp(number, static_cast<double>(std::numeric_limits<int>::min()), static_cast<double>(std::numeric_limits<int>::max()));
}

// Every pass is a playlist entry built up front, so a huge count from a game would hang Mudlet
constexpr int maxQueuedLoops = 10000;

// The download events share their shape with the downloadFile() ones, so these fill in what TMedia has of the rest
void appendResponse(TEvent& event, Host* host, QNetworkReply* reply)
{
    event.mArgumentList << QString::number(host->getLuaInterpreter()->createHttpResponseTable(reply));
    event.mArgumentTypeList << ARGUMENT_TYPE_TABLE;
}

// Also where the request id goes: no script call started a media download, so it has none
void appendNil(TEvent& event)
{
    event.mArgumentList << QString();
    event.mArgumentTypeList << ARGUMENT_TYPE_NIL;
}

bool pendingDownloadMeetsCriteria(const TMediaData& pending, const TMediaData& criteria)
{
    return pending.mediaProtocol() == criteria.mediaProtocol() && (criteria.mediaType() == TMediaData::MediaTypeNotSet || pending.mediaType() == criteria.mediaType());
}
} // namespace

// Public
TMedia::TMedia(Host* pHost, const QString& profileName)
{
    mpHost = pHost;
    mProfileName = profileName;

    mpNetworkAccessManager = new QNetworkAccessManager(this);
    connect(mpNetworkAccessManager, &QNetworkAccessManager::finished, this, &TMedia::slot_writeFile);
}

void TMedia::playMedia(TMediaData& mediaData)
{
    if (!isMediaProtocolAllowed(mediaData)) {
        return;
    }

    // Check if we should resume an existing paused media
    if ((mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP || mediaData.mediaProtocol() == TMediaData::MediaProtocolAPI) && resume(mediaData)) {
        return; // Paused media was resumed. Processing complete.
    }

    if (mediaData.mediaInput() == TMediaData::MediaInputNotSet) {
        mediaData.setMediaInput(TMediaData::MediaInputFile);
    }

    // Normalize file paths
    mediaData.setMediaFileName(mediaData.mediaFileName().replace(QLatin1Char('\\'), QLatin1Char('/')));

    // Handle MSP special case
    if (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP && mediaData.mediaFileName() == qsl("Off")) {
        TMedia::processUrl(mediaData);
        return;
    }

    if (mediaData.mediaInput() == TMediaData::MediaInputStream) {
        TMedia::setupMediaAbsolutePathFileName(mediaData);
    } else if (mediaData.mediaInput() == TMediaData::MediaInputFile) {
        const bool fileRelative = TMedia::isFileRelative(mediaData);

        if (!fileRelative && (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP || mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP)) {
            return; // MSP and GMCP files should not have absolute paths.
        }

        // A relative path can still escape the profile's media directory via ".."
        // segments; reject those so a hostile server cannot read or overwrite
        // files elsewhere on disk (relative sub-directories remain permitted).
        if ((mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP || mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP) && mediaFilePathEscapesMediaDir(mediaData)) {
            qWarning() << qsl("TMedia::playMedia() WARNING - rejected a media file name that escapes the profile media directory: %1.").arg(mediaData.mediaFileName());
            return;
        }

        if ((mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP || mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP) && mediaFileNameReservedForCopies(mediaData.mediaFileName())) {
            qWarning() << qsl("TMedia::playMedia() WARNING - rejected a media file name in a folder kept for scripts' copies: %1.").arg(mediaData.mediaFileName());
            return;
        }

        if (!mediaData.mediaFileName().contains(QLatin1Char('*')) && !mediaData.mediaFileName().contains(QLatin1Char('?'))) { // File path wildcards are * and ?
            // Append appropriate file extension for MSP files
            if (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP && !mediaData.mediaFileName().contains(QLatin1Char('.'))) {
                switch (mediaData.mediaType()) {
                case TMediaData::MediaTypeSound:
                    mediaData.setMediaFileName(mediaData.mediaFileName().append(".wav"));
                    break;
                case TMediaData::MediaTypeMusic:
                    mediaData.setMediaFileName(mediaData.mediaFileName().append(".mid"));
                    break;
                }
            }

            // API files may start as absolute, but get copied into the media folder for processing.
            if (!fileRelative && !TMedia::transitionNonRelativeFile(mediaData)) {
                return;
            }

            const QString absolutePathFileName = TMedia::setupMediaAbsolutePathFileName(mediaData);

            // Not exists(): names like "." or "sub/." resolve to a directory, which the player fails
            // to load and then raises sysMediaFinished for. isFile() follows symlinks.
            if (!QFileInfo(absolutePathFileName).isFile()) {
                if (fileRelative) {
                    if (!TMedia::processUrl(mediaData)) {
                        return;
                    }

                    TMedia::downloadFile(mediaData);
                }

                return;
            }

            // Preload check (volume 0 is used to preload media)
            if (mediaData.mediaVolume() == TMediaData::MediaVolumePreload) {
                return;
            }
        }
    }

    TMedia::play(mediaData);
}

QList<TMediaData> TMedia::playingMedia(TMediaData& mediaData)
{
    QList<TMediaData> matchingMediaDataList;

    if (!isMediaProtocolAllowed(mediaData)) {
        return matchingMediaDataList;
    }

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);

    if (mediaPlayerList.isEmpty()) {
        return matchingMediaDataList;
    }

    if (!mediaData.mediaFileName().isEmpty()) {
        const bool fileRelative = TMedia::isFileRelative(mediaData);

        if (!fileRelative && (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP || mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP)) {
            return matchingMediaDataList; // MSP and GMCP files should not have absolute paths.
        }

        if (!fileRelative) {
            mediaData = requestForFilePlayers(mediaData);
        }
    }

    for (const auto& pPlayer : std::as_const(mediaPlayerList)) {
        if (!pPlayer) {
            continue;
        }

        if (pPlayer->getPlaybackState() != QMediaPlayer::PlayingState && pPlayer->mediaPlayer()->mediaStatus() != QMediaPlayer::LoadingMedia) {
            continue;
        }

        if (!isMediaMatch(pPlayer, mediaData, BareName::AlsoMatchesSourceFile)) {
            continue;
        }

        if (mediaData.mediaPriority() != TMediaData::MediaPriorityNotSet && pPlayer->mediaData().mediaPriority() != TMediaData::MediaPriorityNotSet
            && pPlayer->mediaData().mediaPriority() > mediaData.mediaPriority()) {
            continue;
        }

        matchingMediaDataList.append(pPlayer->mediaData());
    }

    return matchingMediaDataList;
}

QList<TMediaData> TMedia::pausedMedia(TMediaData& mediaData)
{
    QList<TMediaData> matchingMediaDataList;

    if (!isMediaProtocolAllowed(mediaData)) {
        return matchingMediaDataList;
    }

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);

    if (mediaPlayerList.isEmpty()) {
        return matchingMediaDataList;
    }

    if (!mediaData.mediaFileName().isEmpty()) {
        const bool fileRelative = TMedia::isFileRelative(mediaData);

        if (!fileRelative && (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP || mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP)) {
            return matchingMediaDataList; // MSP and GMCP files should not have absolute paths.
        }

        if (!fileRelative) {
            mediaData = requestForFilePlayers(mediaData);
        }
    }

    for (const auto& pPlayer : std::as_const(mediaPlayerList)) {
        if (!pPlayer) {
            continue;
        }

        if (pPlayer->getPlaybackState() != QMediaPlayer::PausedState) {
            continue;
        }

        if (!isMediaMatch(pPlayer, mediaData, BareName::AlsoMatchesSourceFile)) {
            continue;
        }

        if (mediaData.mediaPriority() != TMediaData::MediaPriorityNotSet && pPlayer->mediaData().mediaPriority() != TMediaData::MediaPriorityNotSet
            && pPlayer->mediaData().mediaPriority() > mediaData.mediaPriority()) {
            continue;
        }

        matchingMediaDataList.append(pPlayer->mediaData());
    }

    return matchingMediaDataList;
}

void TMedia::pauseMedia(TMediaData& mediaData)
{
    if (!isMediaProtocolAllowed(mediaData)) {
        return;
    }

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);

    if (mediaPlayerList.isEmpty()) {
        return;
    }

    if (!mediaData.mediaFileName().isEmpty() && mediaData.mediaInput() == TMediaData::MediaInputFile) {
        const bool fileRelative = TMedia::isFileRelative(mediaData);

        if (!fileRelative && (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP || mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP)) {
            return; // MSP and GMCP files should not have absolute paths.
        }
    }

    const TMediaData fileRequest = requestForFilePlayers(mediaData);

    for (const auto& pPlayer : std::as_const(mediaPlayerList)) {
        if (!pPlayer) {
            continue;
        }

        if (pPlayer->getPlaybackState() != QMediaPlayer::PlayingState) {
            continue;
        }

        if (!isMediaMatch(pPlayer, pPlayer->mediaData().mediaInput() == TMediaData::MediaInputFile ? fileRequest : mediaData, BareName::AlsoMatchesSourceFile)) {
            continue;
        }

        if (mediaData.mediaPriority() != TMediaData::MediaPriorityNotSet && pPlayer->mediaData().mediaPriority() != TMediaData::MediaPriorityNotSet
            && pPlayer->mediaData().mediaPriority() >= mediaData.mediaPriority()) {
            continue;
        }

        pPlayer->mediaPlayer()->pause();
    }
}

void TMedia::stopMedia(TMediaData& mediaData, const PriorityStop priorityStop)
{
    if (!isMediaProtocolAllowed(mediaData)) {
        return;
    }

    // MSP stops with the file name "Off", which is no file to match; and the priority every MSP
    // request carries would refuse to stop anything playing at or above it.
    if (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP && mediaData.mediaFileName() == qsl("Off")) {
        mediaData.setMediaFileName(QString());
        mediaData.setMediaPriority(TMediaData::MediaPriorityNotSet);
    }

    if (!mediaData.mediaFileName().isEmpty() && mediaData.mediaInput() == TMediaData::MediaInputFile) {
        const bool fileRelative = TMedia::isFileRelative(mediaData);

        if (!fileRelative && (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP || mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP)) {
            return; // MSP and GMCP files should not have absolute paths.
        }
    }

    const TMediaData fileRequest = requestForFilePlayers(mediaData);
    const auto stops = [&](const TMediaData& candidate) {
        const TMediaData& request = candidate.mediaInput() == TMediaData::MediaInputFile ? fileRequest : mediaData;
        if (!isMediaMatch(candidate, request, BareName::AlsoMatchesSourceFile)) {
            return false;
        }
        if (mediaData.mediaPriority() == TMediaData::MediaPriorityNotSet || candidate.mediaPriority() == TMediaData::MediaPriorityNotSet) {
            return true;
        }
        if (priorityStop == PriorityStop::Below) {
            return candidate.mediaPriority() < mediaData.mediaPriority();
        }
        return candidate.mediaPriority() <= mediaData.mediaPriority();
    };

    // A file still downloading has no player yet, and would start once it lands; as a preload it is
    // still saved, but not played. A play's priority stop leaves downloads alone: it matches every
    // name, and scripts rely on a sound they asked for still playing once its download lands.
    if (priorityStop != PriorityStop::Below) {
        for (TMediaData& pending : mMediaDownloads) {
            if (pendingDownloadMeetsCriteria(pending, mediaData) && stops(pending)) {
                pending.setMediaVolume(TMediaData::MediaVolumePreload);
            }
        }
    }

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);

    for (auto& pPlayer : mediaPlayerList) {
        if (!pPlayer || !stops(pPlayer->mediaData())) {
            continue;
        }

        // A pooled player between tracks holds no source and has nothing to stop. Criteria this
        // broad are the common case - a bare stopMusic() or Client.Media.Stop {} matches every
        // player there is - so without this each idle one would be ended all over again, and
        // told about with an empty file name and the key and tag of its last track.
        if (!pPlayer->mediaPlayer() || pPlayer->mediaPlayer()->source().isEmpty()) {
            continue;
        }

        // Whichever way this track is being ended below, it is not to start again. A looping
        // or multi-entry track restarts itself through playNextPass(), at its end or its finish
        // position, which would undo the stop that was just asked for - on a StoppedState-first
        // backend EndOfMedia can still be on its way when the stop arrives. An emptied playlist
        // is what playNextPass() checks, and play() builds a fresh one whenever this player is
        // picked up again.
        if (pPlayer->playlist()) {
            pPlayer->playlist()->clear();
        }

        if ((mediaData.mediaFadeAway() == TMediaData::MediaFadeAwayEnabled || mediaData.mediaFadeOut() != TMediaData::MediaFadeNotSet)
            && pPlayer->mediaData().mediaEnd() == TMediaData::MediaEndNotSet) {
            const int finishPosition = pPlayer->mediaData().mediaFinish();
            const int duration = pPlayer->mediaPlayer()->duration();
            const int currentPosition = pPlayer->mediaPlayer()->position();
            const int fadeOut = pPlayer->mediaData().mediaFadeOut() ? pPlayer->mediaData().mediaFadeOut() : mediaData.mediaFadeOut();
            const int remainingDuration = (finishPosition != TMediaData::MediaFinishNotSet ? finishPosition : duration) - currentPosition;
            const int endDuration = fadeOut != TMediaData::MediaFadeNotSet ? std::min(remainingDuration, fadeOut) : std::min(remainingDuration, 5000);

            // Only a playing track can be faded out: the position changes a fade is applied from
            // do not come for a player that is still loading or paused, and a track already past
            // its finish position has no stretch left to fade over, which is what a non-positive
            // endDuration says. Either way the stop is performed outright below, as a stop
            // without a fade-away is, and there is nothing to announce as fading.
            if (endDuration > 0 && pPlayer->getPlaybackState() == QMediaPlayer::PlayingState) {
                //: This word is part of a sentence like "Music fades" when the music is about to stop.
                printClosedCaption(pPlayer->mediaData(), tr("fades"));

                TMediaData updateMediaData = pPlayer->mediaData();
                updateMediaData.setMediaFadeOut(endDuration);
                updateMediaData.setMediaEnd(currentPosition + endDuration);
                pPlayer->setMediaData(updateMediaData);
                TMedia::updateMediaPlayerList(std::move(pPlayer));

                continue;
            }
        }

        stopPlayer(pPlayer);
    }
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#Client.Media
void TMedia::parseGMCP(QString& packageMessage, QString& gmcp)
{
    if (!mpHost->mAcceptServerMedia) {
        return;
    }
    // Checked now, so the first sound already knows whether it can be mixed. Not at launch or on GMCP
    // alone: the check loads FFmpeg, which a game that sends no media never needs.
    TMediaVoice::probeBackend();

    auto document = QJsonDocument::fromJson(gmcp.toUtf8());

    if (!document.isObject()) {
        return;
    }

    // This is JSON
    auto json = document.object();

    const QString package = packageMessage.toLower(); // Don't change original variable

    // Every field of a stop or pause is optional: an empty one means all of the server's media
    if (package == "client.media.stop") {
        TMedia::parseJSONForMediaStop(json);
        return;
    }

    if (package == "client.media.pause") {
        TMedia::parseJSONForMediaPause(json);
        return;
    }

    if (json.isEmpty()) {
        return;
    }

    if (package == "client.media.default" || package == "client.media") { // Client.Media obsolete
        TMedia::parseJSONForMediaDefault(json);
    } else if (package == "client.media.load") {
        TMedia::parseJSONForMediaLoad(json);
    } else if (package == "client.media.play") {
        TMedia::parseJSONForMediaPlay(json);
    } else if (package == "client.media.update") {
        TMedia::parseJSONForMediaUpdate(json);
    } else if (package == "client.media.listener") {
        TMedia::parseJSONForMediaListener(json);
    }
}

// Documentation: https://wiki.mudlet.org/w/Manual:Miscellaneous_Functions#purgeMediaCache
std::pair<bool, QString> TMedia::purgeMediaCache()
{
    const QString mediaPath = MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName());
    QDir mediaDir(mediaPath);

    if (!mediaDir.mkpath(mediaPath)) {
        qWarning() << qsl("TMedia::purgeMediaCache() WARNING - not able to reference directory: %1").arg(mediaPath);
        return {false, qsl("could not access the media directory \"%1\"").arg(mediaPath)};
    }

    stopAllMediaPlayers();

    if (!mediaDir.removeRecursively()) {
        qWarning() << qsl("TMedia::purgeMediaCache() WARNING - not able to remove all of directory: %1").arg(mediaPath);
        return {false, qsl("removed what could be removed, but not all of the media directory \"%1\" - some files may be in use or write protected").arg(mediaPath)};
    }

    return {true, QString()};
}

void TMedia::refreshAudioDevices()
{
    TMediaData mediaData{};
    mediaData.setMediaProtocol(TMediaData::MediaProtocolNotSet);
    mediaData.setMediaType(TMediaData::MediaTypeNotSet);

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);

    for (const auto& player : mediaPlayerList) {
        if (!player) {
            continue;
        }
        auto* mp = player->mediaPlayer();
        if (mp->playbackState() == QMediaPlayer::StoppedState) {
            continue;
        }
        player->refreshAudioOutput();
    }
}

void TMedia::muteMedia(const TMediaData::MediaProtocol mediaProtocol)
{
    setMediaPlayersMuted(mediaProtocol, true);
}

void TMedia::unmuteMedia(const TMediaData::MediaProtocol mediaProtocol)
{
    setMediaPlayersMuted(mediaProtocol, false);
}
// End Public

// Private
bool TMedia::isMediaProtocolAllowed(const TMediaData& mediaData) const
{
    if ((mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP && !mpHost->mEnableMSP) || (mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP && !mpHost->mAcceptServerMedia)) {
        return false;
    }
    return true;
}

QList<std::shared_ptr<TMediaPlayer>> TMedia::findMediaPlayersByCriteria(const TMediaData& mediaData)
{
    switch (mediaData.mediaProtocol()) {
    case TMediaData::MediaProtocolMSP:
        return (mediaData.mediaType() == TMediaData::MediaTypeSound) ? mMSPSoundList : mMSPMusicList;

    case TMediaData::MediaProtocolGMCP:
        if (mediaData.mediaType() == TMediaData::MediaTypeNotSet) {
            QList<std::shared_ptr<TMediaPlayer>> combinedList;
            combinedList.append(mGMCPSoundList);
            combinedList.append(mGMCPMusicList);
            combinedList.append(mGMCPVideoList);
            return combinedList;
        }
        return (mediaData.mediaType() == TMediaData::MediaTypeSound) ? mGMCPSoundList : (mediaData.mediaType() == TMediaData::MediaTypeMusic) ? mGMCPMusicList : mGMCPVideoList;

    case TMediaData::MediaProtocolAPI:
        if (mediaData.mediaType() == TMediaData::MediaTypeNotSet) {
            QList<std::shared_ptr<TMediaPlayer>> combinedList;
            combinedList.append(mAPISoundList);
            combinedList.append(mAPIMusicList);
            combinedList.append(mAPIVideoList);
            return combinedList;
        }
        return (mediaData.mediaType() == TMediaData::MediaTypeSound) ? mAPISoundList : (mediaData.mediaType() == TMediaData::MediaTypeMusic) ? mAPIMusicList : mAPIVideoList;

    case TMediaData::MediaProtocolNotSet:
        if (mediaData.mediaType() == TMediaData::MediaTypeNotSet) {
            QList<std::shared_ptr<TMediaPlayer>> combinedList;
            combinedList.append(mMSPSoundList);
            combinedList.append(mMSPMusicList);
            combinedList.append(mGMCPSoundList);
            combinedList.append(mGMCPMusicList);
            combinedList.append(mGMCPVideoList);
            combinedList.append(mAPISoundList);
            combinedList.append(mAPIMusicList);
            combinedList.append(mAPIVideoList);
            return combinedList;
        }
        return (mediaData.mediaType() == TMediaData::MediaTypeSound)   ? mMSPSoundList
               : (mediaData.mediaType() == TMediaData::MediaTypeMusic) ? mMSPMusicList
               : (mediaData.mediaType() == TMediaData::MediaTypeVideo) ? mGMCPVideoList
                                                                       : QList<std::shared_ptr<TMediaPlayer>>(); // Return empty list
    }

    return {}; // Default empty list fallback
}

// A pause, stop, resume or query carries no input type of its own. An absolute path an API call names plays
// from the copy transitionNonRelativeFile() made of it, so that is what a player of a file is matched
// against; a stream keeps the name it was given and is matched against it as asked.
TMediaData TMedia::requestForFilePlayers(const TMediaData& mediaData) const
{
    TMediaData fileRequest = mediaData;
    const QString& fileName = mediaData.mediaFileName();

    if (mediaData.mediaProtocol() != TMediaData::MediaProtocolAPI || mediaData.mediaInput() == TMediaData::MediaInputStream || fileName.isEmpty() || QFileInfo(fileName).isRelative()) {
        return fileRequest;
    }

    // A name ending in a separator names no file, and cleanPath() would drop the separator and make it
    // look like one, so it is left as given to match none.
    if (!fileName.endsWith(QLatin1Char('/'))) {
        fileRequest.setMediaFileName(mediaCacheFileName(fileName));
        fileRequest.setMediaSourcePath(QDir::cleanPath(fileName));
    }

    return fileRequest;
}

QString TMedia::mediaCacheFileName(const QString& absolutePath) const
{
    // Resolved, so a symlinked or differently cased spelling of a path still names the same copy
    return mediaCacheFileName(resolvedMediaPath(MudletApp::getMudletPath(enums::profileHomePath, mpHost->getName())),
                              resolvedMediaPath(MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName())),
                              resolvedMediaPath(absolutePath));
}

/*static*/ QString TMedia::resolvedMediaPath(const QString& path)
{
    if (const QString canonical = QFileInfo(path).canonicalFilePath(); !canonical.isEmpty()) {
        return canonical;
    }

    // A root has no parent to walk on to, even when it is missing: "/", a drive "C:/", or a share "//server/share"
    const auto isRoot = [](const QString& folder) {
        if (folder == QLatin1String("/") || (folder.size() == 3 && folder.at(0).isLetter() && folder.at(1) == QLatin1Char(':') && folder.at(2) == QLatin1Char('/'))) {
            return true;
        }
        if (folder.startsWith(QLatin1String("//"))) {
            const qsizetype serverEnd = folder.indexOf(QLatin1Char('/'), 2);
            return serverEnd < 0 || folder.indexOf(QLatin1Char('/'), serverEnd + 1) < 0;
        }
        return false;
    };

    // Walked up as given, not tidied first: ".." after a symlink leads out of the folder it points to
    QString existing = path;
    QString rest;
    while (!isRoot(existing)) {
        const qsizetype slash = existing.lastIndexOf(QLatin1Char('/'));
        if (slash < 0) {
            break;
        }
        QString parent = existing.left(slash);
        if (parent.isEmpty() || (parent.size() == 2 && parent.at(0).isLetter() && parent.at(1) == QLatin1Char(':'))) {
            parent.append(QLatin1Char('/'));
        }
        const QString name = existing.mid(slash + 1);
        rest = rest.isEmpty() ? name : qsl("%1/%2").arg(name, rest);
        existing = parent;
        if (const QString canonical = QFileInfo(existing).canonicalFilePath(); !canonical.isEmpty()) {
            return QDir::cleanPath(qsl("%1/%2").arg(canonical, rest));
        }
    }
    return QDir::cleanPath(path);
}

// Keeps the source's folders so same-named files in different folders get separate copies, under
// folders mediaFileNameReservedForCopies() keeps games out of.
/*static*/ QString TMedia::mediaCacheFileName(const QString& profileHome, const QString& mediaRoot, const QString& absolutePath)
{
    const QString source = QDir::cleanPath(absolutePath);
    const auto relativeTo = [&source](const QString& root) -> QString {
        const QString relative = QDir(QDir::cleanPath(root)).relativeFilePath(source);
        if (relative.isEmpty() || relative == qsl("..") || relative.startsWith(qsl("../")) || !QFileInfo(relative).isRelative()) {
            return {};
        }
        return relative;
    };

    if (const QString inMedia = relativeTo(mediaRoot); !inMedia.isEmpty()) {
        return inMedia;
    }
    if (const QString inProfile = relativeTo(profileHome); !inProfile.isEmpty()) {
        return qsl("_profile/%1").arg(inProfile);
    }

    QString mirrored = source;
    // ':' cannot be in a Windows folder name, so "c:/sounds" is filed under "C/sounds"
    if (mirrored.size() > 1 && mirrored.at(0).isLetter() && mirrored.at(1) == QLatin1Char(':')) {
        mirrored.replace(0, 2, mirrored.at(0).toUpper());
    }
#if defined(Q_OS_WINDOWS)
    // A share, "//server/share", apart from the drive folders, which are one letter long
    if (mirrored.startsWith(qsl("//"))) {
        mirrored = qsl("UNC/%1").arg(mirrored.mid(2));
    }
#endif
    while (mirrored.startsWith(QLatin1Char('/'))) {
        mirrored.remove(0, 1);
    }
    return qsl("_absolute/%1").arg(mirrored);
}

/*static*/ bool TMedia::mediaFileNameReservedForCopies(const QString& mediaFileName)
{
    // Case-insensitive: on macOS and Windows "_PROFILE" is the same folder
    const QString firstFolder = QDir::cleanPath(mediaFileName).section(QLatin1Char('/'), 0, 0);
    return firstFolder.compare(qsl("_profile"), Qt::CaseInsensitive) == 0 || firstFolder.compare(qsl("_absolute"), Qt::CaseInsensitive) == 0;
}

bool TMedia::isMediaMatch(const std::shared_ptr<TMediaPlayer>& player, const TMediaData& mediaData, BareName bareName)
{
    return player && isMediaMatch(player->mediaData(), mediaData, bareName);
}

bool TMedia::isMediaMatch(const TMediaData& playing, const TMediaData& mediaData, BareName bareName)
{
    if (!mediaData.mediaKey().isEmpty() && !playing.mediaKey().isEmpty() && playing.mediaKey() != mediaData.mediaKey()) {
        return false;
    }

    // The path a file was played from still names it after the symlink it was resolved through changes
    const bool sameSource = !mediaData.mediaSourcePath().isEmpty() && playing.mediaSourcePath() == mediaData.mediaSourcePath();
    // So stopSounds({name = "rain.wav"}) finds a rain.wav played from an absolute path, whose copy is filed
    // under the folders it came from
    const bool sameBareName = bareName == BareName::AlsoMatchesSourceFile && !mediaData.mediaFileName().contains(QLatin1Char('/')) && !playing.mediaSourcePath().isEmpty()
                              && QFileInfo(playing.mediaSourcePath()).fileName() == mediaData.mediaFileName();
    if (!sameSource && !sameBareName && !mediaData.mediaFileName().isEmpty() && !playing.mediaFileName().isEmpty() && playing.mediaFileName() != mediaData.mediaFileName()) {
        return false;
    }

    if (!mediaData.mediaTag().isEmpty() && !playing.mediaTag().isEmpty() && playing.mediaTag() != mediaData.mediaTag()) {
        return false;
    }

    return true;
}

bool TMedia::resume(TMediaData mediaData)
{
    bool resumed = false;

    if (!isMediaProtocolAllowed(mediaData)) {
        return resumed;
    }

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);

    if (mediaPlayerList.isEmpty()) {
        return resumed;
    }

    if (!mediaData.mediaFileName().isEmpty() && mediaData.mediaInput() == TMediaData::MediaInputFile) {
        const bool fileRelative = TMedia::isFileRelative(mediaData);

        if (!fileRelative && (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP || mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP)) {
            return resumed; // MSP and GMCP files will not have absolute paths. Something is wrong.
        }
    }

    const TMediaData fileRequest = requestForFilePlayers(mediaData);

    for (const auto& pPlayer : std::as_const(mediaPlayerList)) {
        if (!pPlayer) {
            continue;
        }

        if (pPlayer->getPlaybackState() != QMediaPlayer::PausedState) {
            continue;
        }

        if (!isMediaMatch(pPlayer, pPlayer->mediaData().mediaInput() == TMediaData::MediaInputFile ? fileRequest : mediaData)) {
            continue;
        }

        pPlayer->mediaPlayer()->play();
        resumed = true;
    }

    return resumed;
}

void TMedia::stopAllMediaPlayers()
{
    // A file still downloading must not start once it lands
    for (TMediaData& pending : mMediaDownloads) {
        pending.setMediaVolume(TMediaData::MediaVolumePreload);
    }

    TMediaData mediaData{};

    mediaData.setMediaProtocol(TMediaData::MediaProtocolNotSet);
    mediaData.setMediaType(TMediaData::MediaTypeNotSet);

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);

    for (const auto& pPlayer : std::as_const(mediaPlayerList)) {
        if (!pPlayer || !pPlayer->mediaPlayer() || pPlayer->mediaPlayer()->source().isEmpty()) {
            continue; // A pooled player between tracks has nothing playing to stop
        }

        // Everything the ending is described by has to be read before the source goes, because
        // releasing is what makes it unreadable.
        const TMediaData endedData = pPlayer->mediaData();
        const QUrl endedUrl = pPlayer->mediaPlayer()->source();
        const bool hadVideoOutput = pPlayer->mediaPlayer()->videoOutput() != nullptr;
        const quint64 claimedAt = pPlayer->claimGeneration();

        // No loop is to survive this: playNextPass() restarts one from the playlist,
        // and a StoppedState-first backend can still have EndOfMedia on its way.
        if (pPlayer->playlist()) {
            pPlayer->playlist()->clear();
        }

        pPlayer->mediaPlayer()->stop();

        // stop() can deliver StoppedState synchronously, whose handler raises sysMediaFinished
        // and so lets a script hand this player straight to another track. The release below is
        // direct - it carries no generation of its own for releaseMediaSourceAfterEvents()'
        // checks to catch - so this is the one thing standing between that new track and having
        // its source cleared out from under it.
        if (pPlayer->claimGeneration() != claimedAt) {
            continue;
        }

        // Released here rather than left to releaseMediaSourceAfterEvents(): this is a
        // teardown, so there is no loop left to restart and no reason to wait a turn, and a
        // caller may need the files free straight away - purgeMediaCache() deletes them. The
        // empty source left behind is also what tells any release already scheduled for this
        // player to stay quiet when its turn comes, so nothing is said twice.
        pPlayer->releaseSource();

        if (endedData.mediaWidget() == TMediaData::MediaWidgetLabel && endedData.mediaClose() == TMediaData::MediaCloseEnabled && hadVideoOutput) {
            emit signal_hideVideoOutput(pPlayer.get());
        }

        // Announced from here because releasing synchronously means no deferred turn will do
        // it: on a backend that reports StoppedState asynchronously nothing else ever would,
        // and a script waiting on sysMediaFinished would sit through the teardown none the
        // wiser. Skipped when stop() above already announced it - see endAnnounced().
        raiseMediaFinishedEvent(pPlayer, endedUrl, endedData);

        //: This word is part of a sentence like "Music stops" when the music is about to stop.
        printClosedCaption(endedData, tr("stops"));
    }
}

void TMedia::stopPlayer(const std::shared_ptr<TMediaPlayer>& player)
{
    // **Stop the player but keep it for reuse**
    // Only a player that had started reports a change back to StoppedState, and that
    // signal is what ends the playback and releases the source. One that is still loading
    // - where a stop issued soon after a play lands on an asynchronous backend - is
    // already stopped as far as Qt is concerned, so it reports nothing and its source
    // would be held for good.
    const bool willReportItsOwnStop = player->getPlaybackState() != QMediaPlayer::StoppedState;

    player->mediaPlayer()->stop();

    if (!willReportItsOwnStop) {
        releaseMediaSourceAfterEvents(player, player->mediaData(), PlaybackEnd::Stopped);
        // Announced at most once per playback, so a handler that stops the media it has
        // just been told about does not arrive back here for the same track: the source it
        // reads as live stays set until the deferred release above runs.
        raiseMediaFinishedEvent(player, player->mediaPlayer()->source(), player->mediaData());
    }
}

void TMedia::stopEndlessGameMedia()
{
    for (TMediaData& pending : mMediaDownloads) {
        if (pending.mediaProtocol() != TMediaData::MediaProtocolAPI && pending.mediaLoops() == TMediaData::MediaLoopsRepeat) {
            pending.setMediaVolume(TMediaData::MediaVolumePreload);
        }
    }

    const QList<std::shared_ptr<TMediaPlayer>> gamePlayers = mMSPSoundList + mMSPMusicList + mGMCPSoundList + mGMCPMusicList + mGMCPVideoList;

    for (const auto& pPlayer : gamePlayers) {
        if (!pPlayer || !pPlayer->mediaPlayer() || pPlayer->mediaPlayer()->source().isEmpty()) {
            continue;
        }

        // The playlist, not the loops asked for: a later play can change whether a track repeats, and a
        // fade-away stop empties it, so a track already fading is left to finish
        TMediaPlaylist* playlist = pPlayer->playlist();
        const bool repeats = playlist && !playlist->isEmpty() && playlist->playbackMode() == TMediaPlaylist::Loop;
        const TMediaData playing = pPlayer->mediaData();
        // A live stream has no length. Nor has one still loading, which is stopped in case it is live
        const bool live = playing.mediaInput() == TMediaData::MediaInputStream && playing.mediaFinish() == TMediaData::MediaFinishNotSet && pPlayer->mediaPlayer()->duration() <= 0;

        if (!repeats && !live) {
            continue;
        }

        if (playlist) {
            playlist->clear();
        }
        stopPlayer(pPlayer);
    }
}

void TMedia::updateMedia(TMediaData& mediaData, const std::optional<int> volume, const std::optional<int> pan, const QString& direction, const int glideMilliseconds)
{
    if (!isMediaProtocolAllowed(mediaData)) {
        return;
    }

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);
    const TMediaData fileRequest = requestForFilePlayers(mediaData);
    const bool placing = pan || !direction.isEmpty();

    // Names match as a stop's do, but a key or tag must be the sound's own: in a stop's match a sound
    // without one matches any, and would move with every keyed or tagged sound
    const auto selected = [&](const TMediaData& candidate) {
        const TMediaData& request = candidate.mediaInput() == TMediaData::MediaInputFile ? fileRequest : mediaData;
        return isMediaMatch(candidate, request, BareName::AlsoMatchesSourceFile) && (request.mediaKey().isEmpty() || candidate.mediaKey() == request.mediaKey())
               && (request.mediaTag().isEmpty() || candidate.mediaTag() == request.mediaTag());
    };
    const auto update = [&](TMediaData& data) {
        if (volume) {
            data.setMediaVolume(*volume);
        }
        if (placing && data.mediaType() == TMediaData::MediaTypeSound) {
            // A new direction takes over from a pan given earlier, or it would never be heard
            data.setMediaPan(pan);
            if (!direction.isEmpty()) {
                data.setMediaDirection(direction);
            }
        }
    };

    for (const auto& pPlayer : std::as_const(mediaPlayerList)) {
        // Not only a playing one: an update sent straight after the play can find the track still loading
        if (!pPlayer || !pPlayer->mediaPlayer() || pPlayer->mediaPlayer()->source().isEmpty() || !selected(pPlayer->mediaData())) {
            continue;
        }

        TMediaData updated = pPlayer->mediaData();
        update(updated);
        if (volume) {
            pPlayer->glideVolume(updated.mediaVolume(), glideMilliseconds);
        }
        if (placing && updated.mediaType() == TMediaData::MediaTypeSound) {
            pPlayer->setPan(stereoPan(updated, mListenerFacing), glideMilliseconds);
        }
        pPlayer->setMediaData(updated);
    }

    // A file still downloading has no player yet, and plays as its download says once it lands. A
    // preload is left alone: given a volume, it would play.
    for (TMediaData& pending : mMediaDownloads) {
        if (pendingDownloadMeetsCriteria(pending, mediaData) && pending.mediaVolume() != TMediaData::MediaVolumePreload && selected(pending)) {
            update(pending);
        }
    }
}

bool TMedia::setListenerFacing(const QString& facing, const FacingSetBy setBy)
{
    const QString canonical = canonicalMediaDirection(facing);
    bool relativeToPlayer = false;

    // A facing is a way the player can turn to: up, down and the relative words are not
    if (!mediaDirectionBearing(canonical, relativeToPlayer) || relativeToPlayer) {
        return false;
    }

    if (setBy == FacingSetBy::Script) {
        mScriptListenerFacing = canonical;
    }
    turnListener(canonical);
    return true;
}

void TMedia::resetListenerFacing()
{
    turnListener(mScriptListenerFacing.isEmpty() ? qsl("north") : mScriptListenerFacing);
}

void TMedia::turnListener(const QString& facing)
{
    mListenerFacing = facing;

    for (const auto& list : {mGMCPSoundList, mAPISoundList}) {
        for (const auto& pPlayer : list) {
            if (pPlayer && pPlayer->placed() && !pPlayer->mediaData().mediaPan()) {
                pPlayer->setPan(stereoPan(pPlayer->mediaData(), mListenerFacing), defaultGlideMilliseconds);
            }
        }
    }
}

QString TMedia::canonicalMediaDirection(const QString& direction)
{
    static const QHash<QString, QString> words{
            {qsl("n"), qsl("north")},     {qsl("north"), qsl("north")},   {qsl("ne"), qsl("northeast")}, {qsl("northeast"), qsl("northeast")},
            {qsl("e"), qsl("east")},      {qsl("east"), qsl("east")},     {qsl("se"), qsl("southeast")}, {qsl("southeast"), qsl("southeast")},
            {qsl("s"), qsl("south")},     {qsl("south"), qsl("south")},   {qsl("sw"), qsl("southwest")}, {qsl("southwest"), qsl("southwest")},
            {qsl("w"), qsl("west")},      {qsl("west"), qsl("west")},     {qsl("nw"), qsl("northwest")}, {qsl("northwest"), qsl("northwest")},
            {qsl("u"), qsl("up")},        {qsl("up"), qsl("up")},         {qsl("d"), qsl("down")},       {qsl("down"), qsl("down")},
            {qsl("ahead"), qsl("ahead")}, {qsl("behind"), qsl("behind")}, {qsl("left"), qsl("left")},    {qsl("right"), qsl("right")},
    };

    const QString key = direction.trimmed().toLower();

    if (const auto word = words.constFind(key); word != words.cend()) {
        return *word;
    }

    bool isNumber = false;
    const double degrees = key.toDouble(&isNumber);
    return isNumber ? canonicalMediaDirection(degrees) : QString();
}

QString TMedia::canonicalMediaDirection(const double degrees)
{
    if (!std::isfinite(degrees)) {
        return QString();
    }

    const int whole = qRound(std::fmod(degrees, 360.0));
    return QString::number(((whole % 360) + 360) % 360);
}

int TMedia::playersHoldingSource() const
{
    const auto countHeld = [](const QList<std::shared_ptr<TMediaPlayer>>& list) {
        int held = 0;
        for (const auto& player : list) {
            if (player && player->mediaPlayer() && !player->mediaPlayer()->source().isEmpty()) {
                ++held;
            }
        }
        return held;
    };

    return countHeld(mMSPSoundList) + countHeld(mMSPMusicList) + countHeld(mGMCPSoundList) + countHeld(mGMCPMusicList) + countHeld(mGMCPVideoList) + countHeld(mAPISoundList) + countHeld(mAPIMusicList)
           + countHeld(mAPIVideoList);
}

int TMedia::playersInPlayingState() const
{
    const auto countPlaying = [](const QList<std::shared_ptr<TMediaPlayer>>& list) {
        int playing = 0;
        for (const auto& player : list) {
            if (player && player->getPlaybackState() == QMediaPlayer::PlayingState) {
                ++playing;
            }
        }
        return playing;
    };

    return countPlaying(mMSPSoundList) + countPlaying(mMSPMusicList) + countPlaying(mGMCPSoundList) + countPlaying(mGMCPMusicList) + countPlaying(mGMCPVideoList) + countPlaying(mAPISoundList)
           + countPlaying(mAPIMusicList) + countPlaying(mAPIVideoList);
}

int TMedia::playersMixed() const
{
    int mixed = 0;
    for (const auto& list : {mMSPSoundList, mMSPMusicList, mGMCPSoundList, mGMCPMusicList, mGMCPVideoList, mAPISoundList, mAPIMusicList, mAPIVideoList}) {
        for (const auto& player : list) {
            if (player && player->mixed()) {
                ++mixed;
            }
        }
    }
    return mixed;
}

const TMediaVoice* TMedia::firstMixedVoice() const
{
    for (const auto& list : {mMSPSoundList, mMSPMusicList, mGMCPSoundList, mGMCPMusicList, mGMCPVideoList, mAPISoundList, mAPIMusicList, mAPIVideoList}) {
        for (const auto& player : list) {
            if (player && player->voice()) {
                return player->voice();
            }
        }
    }
    return nullptr;
}

int TMedia::playersPlaced() const
{
    int placed = 0;
    for (const auto& list : {mMSPSoundList, mMSPMusicList, mGMCPSoundList, mGMCPMusicList, mGMCPVideoList, mAPISoundList, mAPIMusicList, mAPIVideoList}) {
        for (const auto& player : list) {
            if (player && player->placed()) {
                ++placed;
            }
        }
    }
    return placed;
}

int TMedia::playersPlacedWithAudio() const
{
    int heard = 0;
    for (const auto& list : {mMSPSoundList, mMSPMusicList, mGMCPSoundList, mGMCPMusicList, mGMCPVideoList, mAPISoundList, mAPIMusicList, mAPIVideoList}) {
        for (const auto& player : list) {
            if (player && player->placed() && player->voice()->receivedAudio()) {
                ++heard;
            }
        }
    }
    return heard;
}

const TMediaVoice* TMedia::placedSound(const QString& key) const
{
    for (const auto& list : {mGMCPSoundList, mAPISoundList}) {
        for (const auto& player : list) {
            if (player && player->placed() && player->mediaData().mediaKey() == key && player->mediaPlayer() && !player->mediaPlayer()->source().isEmpty()) {
                return player->voice();
            }
        }
    }
    return nullptr;
}

int TMedia::mediaPlayerCount() const
{
    return mMSPSoundList.size() + mMSPMusicList.size() + mGMCPSoundList.size() + mGMCPMusicList.size() + mGMCPVideoList.size() + mAPISoundList.size() + mAPIMusicList.size() + mAPIVideoList.size();
}

void TMedia::setMediaPlayersMuted(const TMediaData::MediaProtocol mediaProtocol, const bool state)
{
    TMediaData mediaData{};
    mediaData.setMediaProtocol(mediaProtocol);

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);

    for (const auto& player : std::as_const(mediaPlayerList)) {
        if (!player) {
            continue;
        }

        player->setMuted(state);
    }
}

bool TMedia::transitionNonRelativeFile(TMediaData& mediaData)
{
    const QString source = mediaData.mediaFileName();
    const QString mediaRoot = MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName());
    const QString cacheFileName = mediaCacheFileName(source);
    const QString mediaFilePath = qsl("%1/%2").arg(mediaRoot, cacheFileName);

    // Checked first, or a mistyped path would leave its folders behind in the media directory
    if (!QFileInfo(source).isFile()) {
        // A file moved or deleted since it was played plays the copy made of it; Mudlet before 5.1 kept that
        // copy under the bare file name
        QString copy;
        // A path ending in a separator, ".", or "..", names no file, so no copy of one either
        const QString lastName = source.section(QLatin1Char('/'), -1);
        if (!lastName.isEmpty() && lastName != QLatin1String(".") && lastName != QLatin1String("..")) {
            if (QFileInfo(mediaFilePath).isFile()) {
                copy = cacheFileName;
            } else if (QFileInfo(qsl("%1/%2").arg(mediaRoot, lastName)).isFile()) {
                copy = lastName;
                // Not necessarily a copy of this file: a game's own download of that name is played just the same
                qWarning().noquote() << qsl("TMedia::transitionNonRelativeFile() WARNING - there is no file at %1, so %2 in the media folder is played in its place.").arg(source, lastName);
            }
        }

        if (copy.isEmpty()) {
            qWarning() << qsl("TMedia::transitionNonRelativeFile() WARNING - there is no file to play at %1.").arg(source);
            return false;
        }

        mediaData.setMediaFileName(copy);
        mediaData.setMediaSourcePath(QDir::cleanPath(source));
        return true;
    }

    if (!QFile::exists(mediaFilePath)) {
        const QString folder = QFileInfo(mediaFilePath).path();
        if (!QDir().mkpath(folder)) {
            qWarning() << qsl("TMedia::transitionNonRelativeFile() WARNING - could not create the folder %1 to copy %2 into.").arg(folder, source);
            return false;
        }
        if (!QFile::copy(source, mediaFilePath)) {
            qWarning() << qsl("TMedia::transitionNonRelativeFile() WARNING - could not copy %1 to %2.").arg(source, mediaFilePath);
            return false;
        }
    }

    mediaData.setMediaFileName(cacheFileName);
    mediaData.setMediaSourcePath(QDir::cleanPath(source));
    return true;
}

QString TMedia::getStreamUrl(const TMediaData& mediaData)
{
    return !mediaData.mediaUrl().endsWith(QLatin1Char('/')) ? qsl("%1/%2").arg(mediaData.mediaUrl(), mediaData.mediaFileName()) : qsl("%1%2").arg(mediaData.mediaUrl(), mediaData.mediaFileName());
}

QUrl TMedia::parseUrl(TMediaData& mediaData)
{
    QUrl url;

    if (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP && mediaData.mediaFileName() == qsl("Off")) {
        if (mediaData.mediaUrl().isEmpty()) { // MSP is !!SOUND(Off) or !!MUSIC(Off)
            mpHost->mpMedia->stopMedia(mediaData);
        } else { // MSP is !!SOUND(Off U=https://example.com/sounds) or !!MUSIC(Off U=https://example.com/sounds)
            url = QUrl::fromUserInput(mediaData.mediaUrl());
        }
    } else if (mediaData.mediaUrl().isEmpty()) {
        if (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP && !mpHost->mediaLocationMSP().isEmpty()) {
            url = QUrl::fromUserInput(mpHost->mediaLocationMSP());
        } else if (mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP && !mpHost->mediaLocationGMCP().isEmpty()) {
            url = QUrl::fromUserInput(mpHost->mediaLocationGMCP());
        } else {
            url = QUrl::fromUserInput(qsl("https://www.%1/media/").arg(mpHost->mUrl));
        }
    } else {
        url = QUrl::fromUserInput(mediaData.mediaUrl());
    }

    return url;
}

bool TMedia::isValidUrl(QUrl& url)
{
    bool isValid = false;

    if (!url.isValid()) {
        qWarning() << qsl("TMedia::isValidUrl() WARNING - attempt made to reference an invalid URL: %1 and the error message was: \"%2\".").arg(url.toString(), url.errorString());
    } else {
        isValid = true;
    }

    return isValid;
}

bool TMedia::isFileRelative(TMediaData& mediaData)
{
    bool isFileRelative = false;

    if (!QFileInfo(mediaData.mediaFileName()).isRelative()) {
        if (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP || mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP) {
            qWarning() << qsl("TMedia::isFileRelative() WARNING - attempt made to send an absolute path as a media file name: %1.  Only relative paths are permitted.").arg(mediaData.mediaFileName());
        }
    } else {
        isFileRelative = true;
    }

    return isFileRelative;
}

bool TMedia::mediaFilePathEscapesMediaDir(TMediaData& mediaData) const
{
    return mediaFilePathEscapesMediaDir(MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName()), mediaData.mediaFileName());
}

// Returns true if mediaFileName would resolve to a location outside mediaRoot. Two layers:
//  1. A lexical check (QDir::cleanPath) rejects "../" traversal without touching the disk.
//  2. A canonical check resolves symlinks in the existing path components, so a symlink that
//     already lives under the media directory but points elsewhere cannot be used to escape.
//     The target file itself normally does not exist yet (it is about to be downloaded), so we
//     canonicalise the deepest ancestor that does exist and re-check containment against the
//     canonicalised media root. Legitimate relative sub-directories and wildcards stay inside
//     mediaRoot and are permitted.
bool TMedia::mediaFilePathEscapesMediaDir(const QString& mediaRoot, const QString& mediaFileName)
{
    if (mediaFileName.isEmpty()) {
        return false;
    }

    const QString root = QDir::cleanPath(mediaRoot);
    const QString resolved = QDir::cleanPath(qsl("%1/%2").arg(root, mediaFileName));

    // Layer 1 - lexical containment.
    if (resolved != root && !resolved.startsWith(root + QLatin1Char('/'))) {
        return true;
    }

    // Layer 2 - canonical containment (symlink-aware).
    const QString canonicalRoot = QFileInfo(root).canonicalFilePath();

    if (canonicalRoot.isEmpty()) {
        // The media root does not exist yet, so there are no symlink components to follow; the
        // lexical check above is authoritative.
        return false;
    }

    QString ancestor = resolved;
    QString canonicalAncestor;

    while (!ancestor.isEmpty()) {
        canonicalAncestor = QFileInfo(ancestor).canonicalFilePath();

        if (!canonicalAncestor.isEmpty()) {
            break; // deepest existing ancestor found
        }

        const int lastSlash = ancestor.lastIndexOf(QLatin1Char('/'));

        if (lastSlash <= 0) {
            break;
        }

        ancestor = ancestor.left(lastSlash);
    }

    if (canonicalAncestor.isEmpty()) {
        return false;
    }

    return canonicalAncestor != canonicalRoot && !canonicalAncestor.startsWith(canonicalRoot + QLatin1Char('/'));
}

QStringList TMedia::parseFileNameList(TMediaData& mediaData, QDir& dir)
{
    QStringList fileNameList;

    // No more than one '*' wildcard per the specification
    if ((mediaData.mediaFileName().contains(QLatin1Char('*')) || mediaData.mediaFileName().contains(QLatin1Char('?'))) && mediaData.mediaFileName().count(QLatin1Char('*')) < 2) {
        if (!mediaData.mediaFileName().contains(QLatin1Char('/'))) {
            dir.setNameFilters(QStringList() << mediaData.mediaFileName());
        } else { // Directory information needs filtered from the filter
            dir.setNameFilters(QStringList() << mediaData.mediaFileName().section(QLatin1Char('/'), -1));
        }

        QStringList fileNames(dir.entryList(QDir::Files | QDir::Readable, QDir::Name));

        for (auto& fileName : std::as_const(fileNames)) {
            fileNameList << qsl("%1/%2").arg(dir.path(), fileName);
        }
    } else {
        if (mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP && !mediaData.mediaFileName().contains(QLatin1Char('.'))) {
            switch (mediaData.mediaType()) {
            case TMediaData::MediaTypeSound:
                mediaData.setMediaFileName(mediaData.mediaFileName().append(".wav"));
                break;
            case TMediaData::MediaTypeMusic:
                mediaData.setMediaFileName(mediaData.mediaFileName().append(".mid"));
                break;
            }
        }

        fileNameList << qsl("%1/%2").arg(MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName()), mediaData.mediaFileName());
    }

    return fileNameList;
}

QStringList TMedia::getFileNameList(TMediaData& mediaData)
{
    QStringList fileNameList;

    if (mediaData.mediaInput() == TMediaData::MediaInputStream) {
        return fileNameList << mediaData.mediaFileName();
    }

    if (mediaData.mediaInput() == TMediaData::MediaInputFile) {
        const QString mediaPath = MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName());
        QDir mediaDir(mediaPath);

        if (!mediaDir.mkpath(mediaPath)) {
            qWarning() << qsl("TMedia::getFileNameList() WARNING - attempt made to create a directory failed: %1").arg(MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName()));
            return fileNameList;
        }

        if (!mediaData.mediaFileName().isEmpty() && mediaData.mediaFileName().contains(QLatin1Char('/'))) {
            const QString mediaSubPath = qsl("%1/%2").arg(MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName()), mediaData.mediaFileName().section(QLatin1Char('/'), 0, -2));
            QDir mediaSubDir(mediaSubPath);

            if (!mediaSubDir.mkpath(mediaSubPath)) {
                qWarning() << qsl("TMedia::getFileNameList() WARNING - attempt made to create a directory failed: %1")
                                      .arg(MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName()), mediaData.mediaFileName().section(QLatin1Char('/'), 0, -2));
                return fileNameList;
            }

            fileNameList = TMedia::parseFileNameList(mediaData, mediaSubDir);
        }

        // If we did declare a sub directory, but didn't find the file there, we'll try a search in the root directory per the specification.
        if (fileNameList.isEmpty()) {
            fileNameList = TMedia::parseFileNameList(mediaData, mediaDir);
        }
    }

    return fileNameList;
}

QUrl TMedia::getFileUrl(TMediaData& mediaData)
{
    QUrl fileUrl;

    QString mediaLocation = QString();

    switch (mediaData.mediaProtocol()) {
    case TMediaData::MediaProtocolMSP:
        mediaLocation = mpHost->mediaLocationMSP();
        break;

    case TMediaData::MediaProtocolGMCP:
        mediaLocation = mpHost->mediaLocationGMCP();
        break;

    case TMediaData::MediaProtocolAPI:
        mediaLocation = mediaData.mediaUrl();
        break;
    }

    if (!mediaLocation.isEmpty()) {
        const bool endsWithSlash = mediaLocation.endsWith(QLatin1Char('/'));

        if (!endsWithSlash) {
            fileUrl = QUrl::fromUserInput(qsl("%1/%2").arg(mediaLocation, mediaData.mediaFileName()));
        } else {
            fileUrl = QUrl::fromUserInput(qsl("%1%2").arg(mediaLocation, mediaData.mediaFileName()));
        }
    }

    return fileUrl;
}

bool TMedia::processUrl(TMediaData& mediaData)
{
    bool continueProcessing = true;

    QUrl url = TMedia::parseUrl(mediaData);

    if (!TMedia::isValidUrl(url)) {
        continueProcessing = false;
    } else {
        switch (mediaData.mediaProtocol()) {
        case TMediaData::MediaProtocolMSP:
            if (mpHost->mediaLocationMSP().isEmpty() || url.toString() != mpHost->mediaLocationMSP()) {
                mpHost->setMediaLocationMSP(url.toString());
            }
            break;

        case TMediaData::MediaProtocolGMCP:
            if (mpHost->mediaLocationGMCP().isEmpty() || url.toString() != mpHost->mediaLocationGMCP()) {
                mpHost->setMediaLocationGMCP(url.toString());
            }
            break;

        case TMediaData::MediaProtocolAPI:
            break;

        default:
            continueProcessing = false;
        }
    }

    return continueProcessing;
}

void TMedia::slot_writeFile(QNetworkReply* reply)
{
    TEvent event{};
    TMediaData mediaData = mMediaDownloads.value(reply);
    // Listed until this returns, so a stop from a sysDownloadDone handler still reaches the request
    const auto unlist = qScopeGuard([this, reply] {
        mMediaDownloads.remove(reply);
    });

    if (reply->error() != QNetworkReply::NoError) {
        event.mArgumentList << qsl("sysDownloadError");
        event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
        event.mArgumentList << reply->errorString();
        event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
        event.mArgumentList << mediaData.mediaAbsolutePathFileName();
        event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
        event.mArgumentList << reply->url().toString();
        event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
        appendResponse(event, mpHost, reply);
        event.mArgumentList << QString(reply->readAll());
        event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
        appendNil(event);

        reply->deleteLater();
        mpHost->raiseEvent(event);
    } else {
        QSaveFile localFile(mediaData.mediaAbsolutePathFileName());

        if (!localFile.open(QFile::WriteOnly)) {
            event.mArgumentList << QLatin1String("sysDownloadError");
            event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
            event.mArgumentList << QLatin1String("Couldn't save to the destination file");
            event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
            event.mArgumentList << mediaData.mediaAbsolutePathFileName();
            event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
            event.mArgumentList << QLatin1String("Couldn't open the destination file for writing (permission errors?)");
            event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
            appendResponse(event, mpHost, reply);
            appendNil(event);

            reply->deleteLater();
            mpHost->raiseEvent(event);
            return;
        }

        const QByteArray downloaded = reply->readAll();
        qint64 const bytesWritten = localFile.write(downloaded);

        // A full disk can cut the write short with no error on the file, and commit() would put the part that landed in place
        if (bytesWritten != downloaded.size()) {
            event.mArgumentList << QLatin1String("sysDownloadError");
            event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
            event.mArgumentList << QLatin1String("Couldn't save to the destination file");
            event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
            event.mArgumentList << mediaData.mediaAbsolutePathFileName();
            event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
            event.mArgumentList << QLatin1String("Couldn't write downloaded content into the destination file");
            event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
            appendResponse(event, mpHost, reply);
            appendNil(event);

            reply->deleteLater();
            mpHost->raiseEvent(event);
        } else {
            localFile.flush();

            if (localFile.error() == QFile::NoError) {
                if (!localFile.commit()) {
                    event.mArgumentList << QLatin1String("sysDownloadError");
                    event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
                    event.mArgumentList << QLatin1String("Couldn't save to the destination file");
                    event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
                    event.mArgumentList << mediaData.mediaAbsolutePathFileName();
                    event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
                    event.mArgumentList << qsl("Failed to commit file: %1").arg(localFile.errorString());
                    event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
                    appendResponse(event, mpHost, reply);
                    appendNil(event);

                    reply->deleteLater();
                    mpHost->raiseEvent(event);
                    return;
                }

                event.mArgumentList << QLatin1String("sysDownloadDone");
                event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
                event.mArgumentList << mediaData.mediaAbsolutePathFileName();
                event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
                event.mArgumentList << QString::number(bytesWritten);
                event.mArgumentTypeList << ARGUMENT_TYPE_NUMBER;
                appendResponse(event, mpHost, reply);
                appendNil(event);

                reply->deleteLater();
                mpHost->raiseEvent(event);
                mediaData = mMediaDownloads.value(reply);

                // A preload (volume 0), whether asked for or left by a stop, wants the file
                // cached, not heard: playMedia() returns before playing one it already has,
                // so a download must not play the copy it has just made either.
                if (mediaData.mediaVolume() != TMediaData::MediaVolumePreload) {
                    TMedia::play(mediaData);
                }
            } else {
                event.mArgumentList << QLatin1String("sysDownloadError");
                event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
                event.mArgumentList << QLatin1String("Couldn't save to the destination file");
                event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
                event.mArgumentList << mediaData.mediaAbsolutePathFileName();
                event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
                event.mArgumentList << localFile.errorString();
                event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
                appendResponse(event, mpHost, reply);
                appendNil(event);

                reply->deleteLater();
                mpHost->raiseEvent(event);
            }
        }
    }
}

void TMedia::downloadFile(TMediaData& mediaData)
{
    // Central guard for every download/write path (Client.Media.Play preloads
    // via playMedia(), Client.Media.Load via parseJSONForMediaLoad()): never
    // write a server-supplied file name that escapes the profile media
    // directory through ".." segments.
    if (mediaFilePathEscapesMediaDir(mediaData)) {
        qWarning() << qsl("TMedia::downloadFile() WARNING - refused a media file name that escapes the profile media directory: %1.").arg(mediaData.mediaFileName());
        return;
    }

    // A game's file there would be played in place of the script's copy of its own file
    if ((mediaData.mediaProtocol() == TMediaData::MediaProtocolMSP || mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP) && mediaFileNameReservedForCopies(mediaData.mediaFileName())) {
        qWarning() << qsl("TMedia::downloadFile() WARNING - refused a media file name in a folder kept for scripts' copies: %1.").arg(mediaData.mediaFileName());
        return;
    }

    const QString mediaPath = MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName());
    const QDir mediaDir(mediaPath);

    if (!mediaDir.mkpath(mediaPath)) {
        qWarning() << qsl("TMedia::downloadFile() WARNING - attempt made to create a directory failed: %1").arg(MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName()));
        return;
    }

    if (!mediaData.mediaFileName().isEmpty() && mediaData.mediaFileName().contains(QLatin1Char('/'))) {
        const QString mediaSubPath = qsl("%1/%2").arg(MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName()), mediaData.mediaFileName().section(QLatin1Char('/'), 0, -2));
        const QDir mediaSubDir(mediaSubPath);

        if (!mediaSubDir.mkpath(mediaSubPath)) {
            qWarning() << qsl("TMedia::downloadFile() WARNING - attempt made to create a directory failed: %1")
                                  .arg(MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName()), mediaData.mediaFileName().section(QLatin1Char('/'), 0, -2));
            return;
        }
    }

    const QDir dir;
    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);

    if (!dir.mkpath(cacheDir)) {
        qWarning() << "TMedia::downloadFile() WARNING - couldn't create cache directory for sound file(s): " << cacheDir;
        return;
    }

    QUrl fileUrl = getFileUrl(mediaData);

    if (!TMedia::isValidUrl(fileUrl)) {
        return;
    }

    // Media is fetched from the network only. Refuse other schemes (e.g. file://) so a
    // server-supplied media URL cannot turn this download into a local file read.
    const QString scheme = fileUrl.scheme();
    if (scheme != qsl("http") && scheme != qsl("https")) {
        qWarning() << qsl("TMedia::downloadFile() WARNING - refused to download media from a non-HTTP(S) URL: %1").arg(fileUrl.toString());

        // Told the same way a download that fails is, so a script waiting on this media learns
        // the request is over rather than waiting on it forever.
        TEvent event{};
        event.mArgumentList << qsl("sysDownloadError");
        event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
        event.mArgumentList << qsl("Media can only be downloaded from an http:// or https:// URL, not \"%1\"").arg(fileUrl.toString());
        event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
        event.mArgumentList << mediaData.mediaAbsolutePathFileName();
        event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
        event.mArgumentList << fileUrl.toString();
        event.mArgumentTypeList << ARGUMENT_TYPE_STRING;
        // No request was made, so there is no response or body
        appendNil(event);
        appendNil(event);
        appendNil(event);
        mpHost->raiseEvent(event);
        return;
    }

    QNetworkRequest request = QNetworkRequest(fileUrl);
    request.setRawHeader(QByteArray("User-Agent"), QByteArray(qsl("Mozilla/5.0 (Mudlet/%1%2)").arg(APP_VERSION, MudletApp::buildSuffix()).toUtf8().constData()));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
#if !defined(QT_NO_SSL)
    if (fileUrl.scheme() == qsl("https")) {
        const QSslConfiguration config(QSslConfiguration::defaultConfiguration());
        request.setSslConfiguration(config);
    }
#endif
    mpHost->updateProxySettings(mpNetworkAccessManager);
    QNetworkReply* getReply = mpNetworkAccessManager->get(request);
    mMediaDownloads.insert(getReply, mediaData);
    connect(getReply, &QNetworkReply::errorOccurred, this, [=](QNetworkReply::NetworkError) {
        qWarning() << "TMedia::downloadFile() WARNING - couldn't download sound from " << fileUrl.url();
        getReply->deleteLater();
    });
}

QString TMedia::setupMediaAbsolutePathFileName(TMediaData& mediaData)
{
    QString absolutePathFileName;

    if (mediaData.mediaInput() == TMediaData::MediaInputFile) {
        absolutePathFileName = qsl("%1/%2").arg(MudletApp::getMudletPath(enums::profileMediaPath, mpHost->getName()), mediaData.mediaFileName());
    } else if (mediaData.mediaInput() == TMediaData::MediaInputStream) {
        absolutePathFileName = TMedia::getStreamUrl(mediaData);
    }

    mediaData.setMediaAbsolutePathFileName(absolutePathFileName);

    return absolutePathFileName;
}

// Seeking before the media is loaded, seekable and playing is silently dropped on async backends
// (#10459), so this is hooked to both signals that can complete that set; the last one seeks.
void TMedia::seekToMediaStart(const std::shared_ptr<TMediaPlayer>& player)
{
    QMediaPlayer* mediaPlayer = player->mediaPlayer();

    if (!mediaPlayer->isSeekable() || mediaPlayer->playbackState() != QMediaPlayer::PlayingState) {
        return;
    }

    const QMediaPlayer::MediaStatus mediaStatus = mediaPlayer->mediaStatus();

    if (mediaStatus != QMediaPlayer::LoadedMedia && mediaStatus != QMediaPlayer::BufferingMedia && mediaStatus != QMediaPlayer::BufferedMedia) {
        return;
    }

    const int startPosition = player->mediaData().mediaStart();

    if (startPosition <= TMediaData::MediaStartDefault) {
        return;
    }

    // Seeking to or past the end never raises EndOfMedia, so the player is never released and the
    // profile runs out of players. Servers may send such a start; play from the beginning instead.
    const qint64 duration = mediaPlayer->duration();

    if (duration > 0 && startPosition >= duration) {
        return;
    }

    // Both signals refire while buffering; don't drag the track back to its start each time.
    if (mediaPlayer->position() >= startPosition) {
        return;
    }

    mediaPlayer->setPosition(startPosition);
}

void TMedia::playNextPass(const std::shared_ptr<TMediaPlayer>& player)
{
    TMediaPlaylist* playlist = player->playlist();

    if (!playlist || playlist->isEmpty()) {
        return;
    }

    QUrl nextMedia = playlist->next();

    if (nextMedia.isEmpty() && playlist->playbackMode() == TMediaPlaylist::Loop) {
        playlist->setCurrentIndex(0);
        nextMedia = playlist->currentMedia();
    }

    if (nextMedia.isEmpty()) {
        return;
    }

    player->continuePlaying(nextMedia);
}

void TMedia::connectMediaPlayer(std::shared_ptr<TMediaPlayer>& player)
{
    if (!player || !player->mediaPlayer()) {
        qWarning() << qsl("TMedia::connectMediaPlayer() WARNING - Attempted to connect a null TMediaPlayer.");
        return;
    }

    std::weak_ptr<TMediaPlayer> weakPlayer = player; // Safe handling for longer-lived connections
    // Each disconnect below takes only TMedia's own handlers: a voice listens to the same player

    // Seekable changed connection
    disconnect(player->mediaPlayer(), &QMediaPlayer::seekableChanged, this, nullptr);
    connect(player->mediaPlayer(), &QMediaPlayer::seekableChanged, this, [weakPlayer](bool) {
        if (auto lockedPlayer = weakPlayer.lock()) { // Ensure the player is still valid
            seekToMediaStart(lockedPlayer);
        }
    });

    // Media status changed connection
    disconnect(player->mediaPlayer(), &QMediaPlayer::mediaStatusChanged, this, nullptr);
    connect(player->mediaPlayer(), &QMediaPlayer::mediaStatusChanged, this, [this, weakPlayer](QMediaPlayer::MediaStatus mediaStatus) {
        if (auto lockedPlayer = weakPlayer.lock()) {
            seekToMediaStart(lockedPlayer);

            if (mediaStatus == QMediaPlayer::EndOfMedia) {
                playNextPass(lockedPlayer);
            }
        }
    });

    disconnect(player->mediaPlayer(), &QMediaPlayer::errorOccurred, this, nullptr);
    connect(player->mediaPlayer(), &QMediaPlayer::errorOccurred, this, [this, weakPlayer](QMediaPlayer::Error error, const QString& errorString) {
        const auto lockedPlayer = weakPlayer.lock();

        if (!lockedPlayer || !lockedPlayer->mediaPlayer() || error == QMediaPlayer::NoError) {
            return;
        }

        qWarning().noquote() << qsl("TMedia::connectMediaPlayer() WARNING - media player error %1 on \"%2\": %3")
                                        .arg(QString::number(static_cast<int>(error)), lockedPlayer->mediaPlayer()->source().toString(), errorString);

        if (TDebug::smDebugMode && mpHost) {
            //: %1 is the media backend's own description of what went wrong, e.g. "Failed to load media".
            mpHost->printSystemMessage(qsl("%1\n").arg(tr("Media error: %1").arg(errorString)));
        }

        // Only a failure nothing else will report is ended from here. A track that was playing
        // reports StoppedState when the error takes it down, and the playback state handler
        // ends it from there. That leaves two cases: a player already stopped, which is where a
        // load failure lands because claimSource() leaves it stopped and there is no state to
        // change from; and Qt's darwin backend, which reports PlayingState for media it has
        // just failed to load and then never moves off it. InvalidMedia catches that second
        // case and only that one - it cannot be asked to carry the first, because Qt's FFmpeg
        // backend raises this signal before it sets the status.
        if (lockedPlayer->mediaPlayer()->mediaStatus() != QMediaPlayer::InvalidMedia && lockedPlayer->getPlaybackState() != QMediaPlayer::StoppedState) {
            return;
        }

        // Nothing else will end it: a source set on a player that was already stopped - which
        // is what every claimSource() on a new or finished player does, and what a loop restart
        // or playlist advance does from playNextPass() - has no state to change from.
        // Left alone the track falls silent still holding a source nothing will ever release,
        // and a script waiting on sysMediaFinished to start the next one waits forever.
        //
        // Ended a turn from now rather than here, because setSource() can deliver this error
        // synchronously from inside claimSource(): sysMediaFinished would then reach a script
        // in the middle of the playMusic() call that asked for the track, and a handler that
        // responds by playing the same undecodable file again would recurse until the stack
        // gave out. The claim generation says whether this failure is still anyone's to report
        // by the time the turn comes: a track that took the player over in between owns it now.
        const quint64 claimedAt = lockedPlayer->claimGeneration();

        QTimer::singleShot(0ms, this, [this, weakPlayer, claimedAt] {
            const auto endingPlayer = weakPlayer.lock();

            if (!endingPlayer || !endingPlayer->mediaPlayer() || endingPlayer->claimGeneration() != claimedAt) {
                return;
            }

            // The release armed below ignores playback state by design, since darwin claims to
            // be playing media it has just failed to load. That makes this the only place an
            // error the backend recovered from can be told apart from one it did not: a turn
            // on, media it has condemned says so with InvalidMedia, and media that is playing
            // without having been condemned is fine after all and must be left alone.
            if (endingPlayer->mediaPlayer()->mediaStatus() != QMediaPlayer::InvalidMedia && endingPlayer->getPlaybackState() == QMediaPlayer::PlayingState) {
                return;
            }

            releaseMediaSourceAfterEvents(endingPlayer, endingPlayer->mediaData(), PlaybackEnd::Failed);
            raiseMediaFinishedEvent(endingPlayer, endingPlayer->mediaPlayer()->source(), endingPlayer->mediaData());
        });
    });

    // Playback state changed connection
    disconnect(player->mediaPlayer(), &QMediaPlayer::playbackStateChanged, this, nullptr);
    connect(player->mediaPlayer(), &QMediaPlayer::playbackStateChanged, this, [this, weakPlayer](QMediaPlayerPlaybackState playbackState) {
        if (auto lockedPlayer = weakPlayer.lock()) {
            handlePlayerPlaybackStateChanged(playbackState, lockedPlayer);
        }
    });

    // Position changed connection (handles fade-in/fade-out effects)
    disconnect(player->mediaPlayer(), &QMediaPlayer::positionChanged, this, nullptr);
    connect(player->mediaPlayer(), &QMediaPlayer::positionChanged, this, [this, weakPlayer](qint64 progress) {
        if (auto lockedPlayer = weakPlayer.lock()) { // Ensure the player is still valid
            const int volume = lockedPlayer->mediaData().mediaVolume();
            const int duration = lockedPlayer->mediaPlayer()->duration();
            const int fadeInDuration = lockedPlayer->mediaData().mediaFadeIn();
            const int fadeOutDuration = lockedPlayer->mediaData().mediaFadeOut();
            const int startPosition = lockedPlayer->mediaData().mediaStart();
            const int finishPosition = lockedPlayer->mediaData().mediaFinish();
            const int endPosition = lockedPlayer->mediaData().mediaEnd();
            const bool fadeInUsed = fadeInDuration != TMediaData::MediaFadeNotSet;
            const bool fadeOutUsed = fadeOutDuration != TMediaData::MediaFadeNotSet;
            const bool finishUsed = finishPosition != TMediaData::MediaFinishNotSet;
            const bool endUsed = endPosition != TMediaData::MediaEndNotSet;
            const int relativeDuration = endUsed ? endPosition : finishUsed ? finishPosition : duration;
            const int relativeFadeInPosition = fadeInUsed ? startPosition + fadeInDuration : TMediaData::MediaFadeNotSet;
            const int relativeFadeOutPosition = fadeOutUsed ? relativeDuration - fadeOutDuration : TMediaData::MediaFadeNotSet;
            bool actionTaken = false;

            if (progress > relativeDuration && (endUsed || finishUsed)) {
                // stop() raises sysMediaFinished synchronously on the FFmpeg backend, so its handler
                // runs between passes; reserved so a sound it plays takes another player.
                const quint64 claimedAt = lockedPlayer->claimGeneration();
                const quint64 lastClaim = TMediaPlayer::lastClaim();
                {
                    MediaPlayerReservation reservation;
                    reservation.reserve(lockedPlayer);
                    lockedPlayer->mediaPlayer()->stop();
                }
                // An end is a fade-away stop, and media the handler plays under this key replaces the
                // loop. A finish at or before the start would cycle through empty passes forever.
                if (!endUsed && finishPosition > startPosition && lockedPlayer->claimGeneration() == claimedAt && !keyClaimedSince(lockedPlayer, lastClaim)) {
                    playNextPass(lockedPlayer);
                }
            } else {
                if (fadeInUsed) {
                    if (progress < relativeFadeInPosition) {
                        const double fadeInVolume = static_cast<double>(volume * (progress - startPosition)) / static_cast<double>(relativeFadeInPosition - startPosition);
                        lockedPlayer->setVolume(qRound(fadeInVolume));
                        actionTaken = true;
                    } else if (progress == relativeFadeInPosition) {
                        lockedPlayer->setVolume(volume);
                        actionTaken = true;
                    }
                }

                if (!actionTaken && fadeOutUsed && progress > 0) {
                    if (progress > relativeFadeOutPosition) {
                        const double fadeOutVolume = static_cast<double>(volume * (relativeDuration - progress)) / static_cast<double>(fadeOutDuration);
                        lockedPlayer->setVolume(qRound(fadeOutVolume));
                        actionTaken = true;
                    }
                }

                if (!actionTaken && ((fadeInUsed && progress > relativeFadeInPosition) || (fadeOutUsed && progress < relativeFadeOutPosition))) {
                    lockedPlayer->setVolume(volume);
                }
            }
        }
    });
}

void TMedia::purgeStoppedMediaPlayers(QList<std::shared_ptr<TMediaPlayer>>& mediaList)
{
    mediaList.erase(std::remove_if(mediaList.begin(),
                                   mediaList.end(),
                                   [](const std::shared_ptr<TMediaPlayer>& player) {
                                       // Reserved: owned by a request still in progress, so stopped without being finished.
                                       return player->getPlaybackState() == QMediaPlayer::StoppedState && !player->reservedForPlay();
                                   }),
                    mediaList.end());
}

// Helper for updating media player lists (now a static TMedia method)
template <typename T>
void TMedia::updateList(QList<std::shared_ptr<T>>& list, int index, std::shared_ptr<T> player, TMedia* mediaInstance)
{
    if (index == -1) {
        qDebug() << "TMedia::updateList() - Adding new player to list (index == -1)";
        list.append(std::move(player));
    } else if (index >= 0 && index < list.size()) {
        qDebug() << "TMedia::updateList() - Replacing existing player at index:" << index;
        list[index] = std::move(player);
    } else {
        qWarning() << "TMedia::updateList() - Invalid index:" << index << " for list size:" << list.size() << ". Appending instead.";
        list.append(std::move(player));
    }

    if (list.size() > mediaInstance->getMaxUnprunedPlayers()) {
        qDebug() << "TMedia::updateList() - List exceeded max allowed size (" << mediaInstance->getMaxUnprunedPlayers() << "). Purging stopped players.";
        TMedia::purgeStoppedMediaPlayers(list);

        if (TDebug::smDebugMode && mediaInstance && mediaInstance->mpHost) {
            mediaInstance->mpHost->printSystemMessage(qsl("%1\n").arg(tr("Too many stopped media players. Purging stopped players.")));
        }

        if (list.size() > mediaInstance->getMaxUnprunedPlayers()) {
            qWarning() << "TMedia::updateList() - List still exceeds max size after purging. Removing oldest active player.";
            list.removeFirst(); // Evict the oldest player to enforce cap

            if (TDebug::smDebugMode && mediaInstance && mediaInstance->mpHost) {
                mediaInstance->mpHost->printSystemMessage(qsl("%1\n").arg(tr("Too many stopped media players. Removed oldest active player.")));
            }
        }
    }

    qDebug() << "TMedia::updateList() - List size after update:" << list.size();
}

void TMedia::updateMediaPlayerList(std::shared_ptr<TMediaPlayer> player)
{
    if (!player) {
        qDebug() << "TMedia::updateMediaPlayerList() - Player is null. Aborting update.";
        return;
    }

    int matchedMediaPlayerIndex = -1;
    TMediaData mediaData = player->mediaData();

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);

    qDebug() << "TMedia::updateMediaPlayerList() - Searching for existing player in list.";
    for (int i = 0; i < mediaPlayerList.size(); ++i) {
        if (mediaPlayerList[i] && mediaPlayerList[i]->mediaPlayer() == player->mediaPlayer()) {
            matchedMediaPlayerIndex = i;
            connectMediaPlayer(mediaPlayerList[i]); // Ensure it's connected
            break;
        }
    }
    if (matchedMediaPlayerIndex != -1) {
        qDebug() << "TMedia::updateMediaPlayerList() - Found existing player at index:" << matchedMediaPlayerIndex;
    } else {
        qDebug() << "TMedia::updateMediaPlayerList() - No existing player found. Appending new one.";
    }

    QList<std::shared_ptr<TMediaPlayer>>* list = nullptr;

    qDebug() << "TMedia::updateMediaPlayerList() - Updating list for protocol:" << mediaData.mediaProtocol() << "and type:" << mediaData.mediaType();
    switch (mediaData.mediaProtocol()) {
    case TMediaData::MediaProtocolMSP:
        list = (mediaData.mediaType() == TMediaData::MediaTypeMusic) ? &mMSPMusicList : &mMSPSoundList;
        break;
    case TMediaData::MediaProtocolGMCP:
        list = (mediaData.mediaType() == TMediaData::MediaTypeMusic) ? &mGMCPMusicList : (mediaData.mediaType() == TMediaData::MediaTypeVideo) ? &mGMCPVideoList : &mGMCPSoundList;
        break;
    case TMediaData::MediaProtocolAPI:
        list = (mediaData.mediaType() == TMediaData::MediaTypeMusic) ? &mAPIMusicList : (mediaData.mediaType() == TMediaData::MediaTypeVideo) ? &mAPIVideoList : &mAPISoundList;
        break;
    }

    if (list) {
        TMedia::updateList<TMediaPlayer>(*list, matchedMediaPlayerIndex, std::move(player), this);
    } else {
        qWarning() << "TMedia::updateMediaPlayerList() - Could not determine appropriate list for player.";
    }
}

std::shared_ptr<TMediaPlayer> TMedia::getMediaPlayer(TMediaData& mediaData)
{
    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = findMediaPlayersByCriteria(mediaData);

    for (auto& existingPlayer : mediaPlayerList) {
        if (!existingPlayer || !existingPlayer->mediaPlayer()) {
            qWarning() << "TMedia::getMediaPlayer() - Skipping a null TMediaPlayer.";
            continue;
        }

        if (existingPlayer->reservedForPlay()) {
            continue; // Owned by a request in progress - see TMediaPlayer::reservedForPlay()
        }

        if (existingPlayer->getPlaybackState() != QMediaPlayer::PlayingState && existingPlayer->mediaPlayer()->mediaStatus() != QMediaPlayer::LoadingMedia) {
            return existingPlayer; // Reuse existing player
        }
    }

    // Cap to prevent overflow per media type
    int maxAllowed = getMaxAllowedSoundPlayers(); // Default fallback

    switch (mediaData.mediaType()) {
    case TMediaData::MediaTypeMusic:
        maxAllowed = getMaxAllowedMusicPlayers();
        break;
    case TMediaData::MediaTypeVideo:
        maxAllowed = getMaxAllowedVideoPlayers();
        break;
    case TMediaData::MediaTypeSound:
    default:
        maxAllowed = getMaxAllowedSoundPlayers();
        break;
    }

    if (mediaPlayerList.size() >= maxAllowed) {
        qWarning() << "TMedia::getMediaPlayer() - Too many active players for media type. Skipping creation.";

        if (TDebug::smDebugMode && mpHost) {
            mpHost->printSystemMessage(qsl("%1\n").arg(tr("Maximum allowed active media players reached for media type. Cannot play additional media.")));
        }

        return nullptr;
    }

    // No available player, create a new one
    if (auto* media = MudletMedia::self()) {
        media->watchAudioOutputDevices();
    }
    auto newPlayer = std::make_shared<TMediaPlayer>(mpHost, mediaData);

    if (!newPlayer || !newPlayer->mediaPlayer()) {
        qWarning() << "TMedia::getMediaPlayer() - Failed to create new TMediaPlayer or its QMediaPlayer is null.";
        return nullptr;
    }

    connectMediaPlayer(newPlayer);
    mediaPlayerList.append(newPlayer);

    return newPlayer;
}

// Dynamic limits for media players, based on host count
int TMedia::getMaxUnprunedPlayers() const
{
    int hostCount = std::max(1, HostManager::self()->getHostCount());
    return std::max(10, 25 / hostCount);
}

int TMedia::getMaxAllowedSoundPlayers() const
{
    int hostCount = std::max(1, HostManager::self()->getHostCount());
    return std::max(16, 65 / hostCount);
}

int TMedia::getMaxAllowedMusicPlayers() const
{
    int hostCount = std::max(1, HostManager::self()->getHostCount());
    return std::max(4, 20 / hostCount);
}

int TMedia::getMaxAllowedVideoPlayers() const
{
    int hostCount = std::max(1, HostManager::self()->getHostCount());
    return std::max(2, 10 / hostCount);
}

#ifdef MUDLET_MEMORY_TRACKING
void TMedia::getMediaPlayerCounts(int& soundPlayers, int& musicPlayers, int& stoppedPlayers) const
{
    soundPlayers = mAPISoundList.size() + mMSPSoundList.size() + mGMCPSoundList.size();
    musicPlayers = mAPIMusicList.size() + mMSPMusicList.size() + mGMCPMusicList.size();

    const auto countStopped = [](const QList<std::shared_ptr<TMediaPlayer>>& lst) {
        int n = 0;
        for (const auto& p : lst) {
            if (p && p->getPlaybackState() == QMediaPlayer::StoppedState) {
                ++n;
            }
        }
        return n;
    };

    stoppedPlayers = countStopped(mAPISoundList) + countStopped(mMSPSoundList) + countStopped(mGMCPSoundList) + countStopped(mAPIMusicList) + countStopped(mMSPMusicList) + countStopped(mGMCPMusicList)
                     + countStopped(mAPIVideoList) + countStopped(mGMCPVideoList);
}
#endif // MUDLET_MEMORY_TRACKING

// Tells scripts a playback is over. Raised for a failed load as well as for a stop, because a
// script that starts its next track from sysMediaFinished otherwise waits forever on the first
// file the backend cannot decode.
void TMedia::raiseMediaFinishedEvent(const std::shared_ptr<TMediaPlayer>& player, const QUrl& endedUrl, const TMediaData& endedData)
{
    if (!mpHost || !player) {
        return;
    }

    if (endedUrl.isEmpty()) {
        // A pooled player between tracks. There is no playback to report, and the event would
        // carry an empty file name and path with the key and tag of whatever it last played.
        return;
    }

    if (player->endAnnounced()) {
        // Already reported by whichever of the stop, the error and the StoppedState got here
        // first - see TMediaPlayer::endAnnounced().
        return;
    }

    // Set before the handlers run, not after: raiseEvent() dispatches synchronously, and a
    // handler that stops this player would otherwise arrive back here and announce again.
    player->noteEndAnnounced();

    TEvent mediaFinished{};
    mediaFinished.mArgumentList.append(qsl("sysMediaFinished"));

    mediaFinished.mArgumentList.append(endedUrl.fileName());
    mediaFinished.mArgumentList.append(endedUrl.path());
    mediaFinished.mArgumentList.append(mediaTypeToString(endedData.mediaType()));
    mediaFinished.mArgumentList.append(endedData.mediaKey());
    mediaFinished.mArgumentList.append(endedData.mediaTag());
    mediaFinished.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mediaFinished.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mediaFinished.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mediaFinished.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mediaFinished.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mediaFinished.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);

    mpHost->raiseEvent(mediaFinished);
}

// Ends a playback: releases the media source and prints the closing caption, one event-loop
// turn from now. Deferred so a StoppedState-first backend can still emit the EndOfMedia that
// restarts a loop - clearing the source immediately destroys the playback engine and that
// signal never arrives (#9566). See TMediaPlayer for the generation counters this compares.
//
// endedBy decides whether the player's own state gets a say in the deferred turn. A stop needs
// it: on an EndOfMedia-first backend the restart happened before the snapshot, so the
// continuation counter cannot see it and a player still reporting PlayingState is the only sign
// the track carried on. A failure must not have it, because a backend can report PlayingState
// for media it has just failed to load (Qt 6.9's darwin backend does), and believing that would
// leave the dead source held forever - no state change follows to schedule another release.
void TMedia::releaseMediaSourceAfterEvents(const std::shared_ptr<TMediaPlayer>& player, const TMediaData& endedData, const PlaybackEnd endedBy)
{
    const bool playbackStateDecides = (endedBy == PlaybackEnd::Stopped);

    if (!player->mediaPlayer() || player->mediaPlayer()->source().isEmpty()) {
        // Nothing left to end, so no caption for it either
        qDebug() << "TMedia::releaseMediaSourceAfterEvents() - asked to end a playback that is already holding no source; nothing to do.";
        return;
    }

    const std::weak_ptr<TMediaPlayer> weakPlayer = player;
    const quint64 claimedAt = player->claimGeneration();
    const quint64 continuedAt = player->continuationGeneration();

    QTimer::singleShot(0ms, this, [this, weakPlayer, endedData, claimedAt, continuedAt, playbackStateDecides] {
        const auto lockedPlayer = weakPlayer.lock();
        const bool stillOurs = lockedPlayer && lockedPlayer->claimGeneration() == claimedAt;
        // Two ways the same playback can have carried on during the deferred turn. When the
        // loop restarts through playNextPass() after the snapshot above - from EndOfMedia on a
        // StoppedState-first backend, or straight after the stop at a finish position - the
        // counter is what sees it; on an EndOfMedia-first backend the restart already happened
        // before the snapshot, so the counter cannot see it and the player still reporting
        // PlayingState is.
        const bool sameMediaContinues =
                lockedPlayer && (lockedPlayer->continuationGeneration() != continuedAt || (playbackStateDecides && stillOurs && lockedPlayer->getPlaybackState() == QMediaPlayer::PlayingState));

        if (sameMediaContinues) {
            // No caption either: nothing ended, so "stops" between the passes of a looping
            // track would be wrong. Logged because this is the one outcome that keeps a source
            // on purpose, which makes it the first thing to rule out when one is held too long.
            qDebug() << "TMedia::releaseMediaSourceAfterEvents() - the same playback carried on into another pass; keeping its source.";
            return;
        }

        // Releasing bumps no generation, so any path that clears the source itself leaves a
        // pending turn still looking entitled to end this playback - an error and the stop
        // that follows it, stopAllMediaPlayers(), the setupVideo() failure in play(). Each of
        // those announces its own ending, so this one has nothing left to do or to say.
        if (stillOurs && lockedPlayer->mediaPlayer() && lockedPlayer->mediaPlayer()->source().isEmpty()) {
            qDebug() << "TMedia::releaseMediaSourceAfterEvents() - this playback was already ended by whoever released the source; nothing left to do.";
            return;
        }

        if (!lockedPlayer) {
            qDebug() << "TMedia::releaseMediaSourceAfterEvents() - player was destroyed before its deferred release ran; its destructor released the source.";
        } else if (!stillOurs) {
            // A claimed player is already loading the source of the track that took it over,
            // which on an asynchronous backend still reads as stopped.
            qDebug() << "TMedia::releaseMediaSourceAfterEvents() - another track claimed this player before its deferred release ran; keeping the new source.";
        } else if (!lockedPlayer->mediaPlayer()) {
            qWarning() << "TMedia::releaseMediaSourceAfterEvents() WARNING - mediaPlayer() is null, cannot release the media source.";
        } else if (playbackStateDecides && lockedPlayer->getPlaybackState() != QMediaPlayer::StoppedState) {
            qDebug() << "TMedia::releaseMediaSourceAfterEvents() - player is no longer stopped, keeping its source.";
        } else {
            qDebug() << "TMedia::releaseMediaSourceAfterEvents() - releasing the media source of the playback that ended.";
            lockedPlayer->releaseSource();

            if (endedData.mediaWidget() == TMediaData::MediaWidgetLabel && endedData.mediaClose() == TMediaData::MediaCloseEnabled && lockedPlayer->mediaPlayer()->videoOutput() != nullptr) {
                emit signal_hideVideoOutput(lockedPlayer.get());
            }
        }

        // Printed on every path that got past the continuation check: the track this release
        // was scheduled for is over regardless of what has become of the player since.
        //: This word is part of a sentence like "Music stops" when the music is about to stop.
        printClosedCaption(endedData, tr("stops"));
    });
}

// Hands a player over to a track that is about to start on it. Call only once the request is
// certain to go ahead - a request that is then refused must not have ended anything.
void TMedia::claimPlayerFor(const std::shared_ptr<TMediaPlayer>& player, TMediaData& mediaData, const QUrl& mediaSource)
{
    // In this order: the ending is reported under the key and tag the player still carries for
    // the track that ended, and its source is released before claimSource() bumps the generation
    // that any release still pending on this player is judged against.
    endDisplacedPlayback(player);
    player->setMediaData(mediaData);
    player->claimSource(mediaSource);
}

// Ends whatever playback the player is still holding, so the track taking it over starts from a
// player with nothing loaded. A paused one is what makes this necessary: it keeps its source, and
// handing setSource() a player that is not stopped stops it - which would otherwise be reported
// as the new track ending, under the new track's key and tag, and could clear its source a turn
// later.
void TMedia::endDisplacedPlayback(const std::shared_ptr<TMediaPlayer>& player)
{
    if (!player || !player->mediaPlayer() || player->mediaPlayer()->source().isEmpty()) {
        return;
    }

    // Read before the source goes, because releasing is what makes it unreadable.
    const TMediaData endedData = player->mediaData();
    const QUrl endedUrl = player->mediaPlayer()->source();

    player->mediaPlayer()->stop();
    player->releaseSource();

    // Skipped when the stop above already announced it - see endAnnounced().
    raiseMediaFinishedEvent(player, endedUrl, endedData);
}

void TMedia::handlePlayerPlaybackStateChanged(QMediaPlayerPlaybackState playbackState, const std::shared_ptr<TMediaPlayer>& player)
{
    if (!player) {
        return;
    }

    if (playbackState == QMediaPlayer::StoppedState) {
        if (player->claimingSource()) {
            qDebug() << "TMedia::handlePlayerPlaybackStateChanged() - stopped a player that is being handed a new source; the playback it stopped was ended by whoever handed it over.";
            return;
        }

        if (!player->mediaPlayer() || player->mediaPlayer()->source().isEmpty()) {
            // Whoever released the source already ended this playback and raised its event. A
            // second one from here would carry an empty file name and path, because the URL
            // they describe is exactly what was just cleared.
            qDebug() << "TMedia::handlePlayerPlaybackStateChanged() - stopped a player that is already holding no source; its playback was ended elsewhere.";
            return;
        }

        // Scheduled before the event below, because a sysMediaFinished handler runs
        // synchronously and may hand this player to the next track - which would change both
        // the media data and the generations the release has to be judged against.
        releaseMediaSourceAfterEvents(player, player->mediaData(), PlaybackEnd::Stopped);
        raiseMediaFinishedEvent(player, player->mediaPlayer()->source(), player->mediaData());

        return;
    } else if (playbackState == QMediaPlayer::PlayingState && player->mediaData().mediaVolume() != TMediaData::MediaVolumePreload) { // NOLINT(readability-else-after-return)
        TEvent mediaStarted{};
        mediaStarted.mArgumentList.append(qsl("sysMediaStarted"));

        const QUrl mediaUrl = player->mediaPlayer()->source();
        mediaStarted.mArgumentList.append(mediaUrl.fileName());
        mediaStarted.mArgumentList.append(mediaUrl.path());
        mediaStarted.mArgumentList.append(mediaTypeToString(player->mediaData().mediaType()));
        mediaStarted.mArgumentList.append(player->mediaData().mediaKey());
        mediaStarted.mArgumentList.append(player->mediaData().mediaTag());
        mediaStarted.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mediaStarted.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mediaStarted.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mediaStarted.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mediaStarted.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mediaStarted.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);

        if (mpHost) {
            mpHost->raiseEvent(mediaStarted);
        }

        //: This word is part of a sentence like "Music plays" when the music is starting to play.
        printClosedCaption(player->mediaData(), tr("plays"));
        return;
    } else if (playbackState == QMediaPlayer::PausedState) { // NOLINT(readability-else-after-return)
        TEvent mediaPaused{};
        mediaPaused.mArgumentList.append(qsl("sysMediaPaused"));

        const QUrl mediaUrl = player->mediaPlayer()->source();
        mediaPaused.mArgumentList.append(mediaUrl.fileName());
        mediaPaused.mArgumentList.append(mediaUrl.path());
        mediaPaused.mArgumentList.append(mediaTypeToString(player->mediaData().mediaType()));
        mediaPaused.mArgumentList.append(player->mediaData().mediaKey());
        mediaPaused.mArgumentList.append(player->mediaData().mediaTag());
        mediaPaused.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mediaPaused.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mediaPaused.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mediaPaused.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mediaPaused.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mediaPaused.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);

        if (mpHost) {
            mpHost->raiseEvent(mediaPaused);
        }

        //: This word is part of a sentence like "Music pauses" when the music stops playing for a while.
        printClosedCaption(player->mediaData(), tr("pauses"));
    }
}

std::shared_ptr<TMediaPlayer> TMedia::matchMediaPlayer(TMediaData& mediaData)
{
    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = TMedia::findMediaPlayersByCriteria(mediaData);

    for (auto& pTestPlayer : mediaPlayerList) {
        if (!pTestPlayer) {
            continue;
        }

        if (pTestPlayer->getPlaybackState() == QMediaPlayer::PlayingState && pTestPlayer->mediaPlayer()->mediaStatus() != QMediaPlayer::LoadingMedia) {
            if (pTestPlayer->mediaData().mediaAbsolutePathFileName().endsWith(mediaData.mediaAbsolutePathFileName())) {
                // Is the same sound or music playing?
                pTestPlayer->setMediaData(mediaData);
                pTestPlayer->setVolume(mediaData.mediaFadeIn() != TMediaData::MediaFadeNotSet ? 1 : mediaData.mediaVolume());
                return pTestPlayer; // Return a pointer to the matched player
            }
        }
    }

    return nullptr; // No matching player found
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#priority:_1_to_100
bool TMedia::doesMediaHavePriorityToPlay(TMediaData& mediaData, const QString& absolutePathFileName)
{
    if (mediaData.mediaPriority() == TMediaData::MediaPriorityNotSet) {
        return true; // Default behavior: assume priority if not set
    }

    int maxMediaPriority = 0;

    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = TMedia::findMediaPlayersByCriteria(mediaData);

    for (const auto& pTestPlayer : std::as_const(mediaPlayerList)) {
        if (!pTestPlayer) {
            continue;
        }

        if (pTestPlayer->getPlaybackState() == QMediaPlayer::PlayingState && pTestPlayer->mediaPlayer()->mediaStatus() != QMediaPlayer::LoadingMedia) {
            if (!pTestPlayer->mediaData().mediaAbsolutePathFileName().endsWith(absolutePathFileName)) {
                // Is it a different sound or music than specified?
                if (pTestPlayer->mediaData().mediaPriority() != TMediaData::MediaPriorityNotSet && pTestPlayer->mediaData().mediaPriority() > maxMediaPriority) {
                    maxMediaPriority = pTestPlayer->mediaData().mediaPriority();
                }
            }
        }
    }

    if (maxMediaPriority >= mediaData.mediaPriority()) { // Our media has a lower priority
        return false;
    }

    // Stop lower-priority media if we have a higher priority
    TMediaData stopMediaData{};
    stopMediaData.setMediaProtocol(mediaData.mediaProtocol());
    stopMediaData.setMediaType(mediaData.mediaType());
    stopMediaData.setMediaPriority(mediaData.mediaPriority());
    mpHost->mpMedia->stopMedia(stopMediaData, PriorityStop::Below);

    return true;
}

bool TMedia::keyClaimedSince(const std::shared_ptr<TMediaPlayer>& player, const quint64 claim)
{
    const QString key = player->mediaData().mediaKey();
    if (key.isEmpty()) {
        return false;
    }

    for (const auto& otherPlayer : findMediaPlayersByCriteria(player->mediaData())) {
        if (otherPlayer && otherPlayer != player && otherPlayer->claimGeneration() > claim && otherPlayer->mediaData().mediaKey() == key) {
            return true;
        }
    }
    return false;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#key
void TMedia::matchMediaKeyAndStopMediaVariants(TMediaData& mediaData, const QString& absolutePathFileName)
{
    QList<std::shared_ptr<TMediaPlayer>> mediaPlayerList = TMedia::findMediaPlayersByCriteria(mediaData);

    for (const auto& pTestPlayer : std::as_const(mediaPlayerList)) {
        if (!pTestPlayer) {
            continue;
        }

        if (pTestPlayer->getPlaybackState() == QMediaPlayer::PlayingState && pTestPlayer->mediaPlayer()->mediaStatus() != QMediaPlayer::LoadingMedia) {
            if (!mediaData.mediaKey().isEmpty() && !pTestPlayer->mediaData().mediaKey().isEmpty() && mediaData.mediaKey() == pTestPlayer->mediaData().mediaKey()) {
                // Does it have the same key?
                if (!pTestPlayer->mediaData().mediaAbsolutePathFileName().endsWith(absolutePathFileName)
                    || (!mediaData.mediaUrl().isEmpty() && !pTestPlayer->mediaData().mediaUrl().isEmpty() && mediaData.mediaUrl() != pTestPlayer->mediaData().mediaUrl())) {
                    // Is it a different sound or music than specified?
                    TMediaData stopMediaData = pTestPlayer->mediaData();
                    mpHost->mpMedia->stopMedia(stopMediaData); // Stop it!
                }
            }
        }
    }
}

bool TMedia::canShowVideo() const
{
    return isSignalConnected(QMetaMethod::fromSignal(&TMedia::signal_setupVideoOutput));
}

bool TMedia::setupVideo(const std::shared_ptr<TMediaPlayer>& player)
{
    if (!player) {
        return false;
    }

    if (!isSignalConnected(QMetaMethod::fromSignal(&TMedia::signal_setupVideoOutput))) {
        qWarning() << "TMedia::setupVideo() WARNING - no receiver connected to signal_setupVideoOutput, video cannot be displayed";
    }

    bool setupSucceeded = false;
    emit signal_setupVideoOutput(player.get(), setupSucceeded);
    return setupSucceeded;
}

void TMedia::play(TMediaData& mediaData)
{
    if (!isMediaProtocolAllowed(mediaData)) {
        return;
    }

    if (mediaData.mediaInput() == TMediaData::MediaInputNotSet) {
        return;
    }

    QStringList fileNameList = TMedia::getFileNameList(mediaData);

    if (fileNameList.isEmpty()) {
        qWarning() << qsl("TMedia::play() WARNING - could not generate a list of media file names.");
        return;
    }

    const auto refused = [this](const QString& fileName) {
        if (!losesChannels(fileName)) {
            return false;
        }

        qWarning().noquote() << qsl("TMedia::play() WARNING - refusing \"%1\": it drops to fewer channels partway through, which crashes Qt's FFmpeg backend.").arg(fileName);
        static QSet<QString> reported;

        if (!reported.contains(fileName)) {
            reported.insert(fileName);
            //: %1 is the path of a sound or music file
            mpHost->printSystemMessage(tr("Not playing %1: it switches from stereo to mono partway through, which would crash Mudlet. "
                                          "Converting it to all stereo or all mono fixes this.")
                                               .arg(fileName)
                                       + QChar('\n'));
        }

        return true;
    };

    // Scans only the files it picks, so a wildcard over a large folder doesn't read every match first
    const auto pickFile = [this, &mediaData, &fileNameList, &refused]() -> QString {
        while (!fileNameList.isEmpty()) {
            if (fileNameList.size() == 1 && mediaData.mediaInput() == TMediaData::MediaInputStream) {
                return getStreamUrl(mediaData);
            }

            const qsizetype index = fileNameList.size() > 1 ? QRandomGenerator::global()->bounded(fileNameList.size()) : 0;
            const QString fileName = fileNameList.at(index);

            if (mediaData.mediaInput() != TMediaData::MediaInputFile || !refused(fileName)) {
                return fileName;
            }

            fileNameList.removeAt(index);
        }

        return QString();
    };

    // A file found playable stays in the list, so later picks always find one
    QString absolutePathFileName = pickFile();

    if (mediaData.mediaInput() == TMediaData::MediaInputFile && absolutePathFileName.isEmpty()) {
        return;
    }

    std::shared_ptr<TMediaPlayer> pPlayer;
    MediaPlayerReservation reservation;

    // Only match an existing media player for music and video
    if (mediaData.mediaType() == TMediaData::MediaTypeMusic || mediaData.mediaType() == TMediaData::MediaTypeVideo) {
        pPlayer = TMedia::matchMediaPlayer(mediaData);
    }

    bool sameMediaIsPlaying = (pPlayer != nullptr);

    // If no existing player is found, create a new one
    if (!sameMediaIsPlaying) {
        pPlayer = getMediaPlayer(mediaData);

        if (!pPlayer) {
            qWarning() << "TMedia::play() - Failed to create a new TMediaPlayer.";
            return;
        }
    }

    if (!pPlayer->mediaPlayer()) {
        qWarning() << "TMedia::play() - mediaPlayer() is null!";
        return;
    }

    // The stops below raise sysMediaFinished into script handlers synchronously - see
    // TMediaPlayer::reservedForPlay().
    reservation.reserve(pPlayer);

    // Ensure the player has a valid playlist
    TMediaPlaylist* playlist = pPlayer->playlist();

    if (!sameMediaIsPlaying) {
        if (!playlist) {
            playlist = new TMediaPlaylist;
        }

        playlist->clear();
        playlist->setPlaybackMode(TMediaPlaylist::Sequential);
    }

    if (mediaData.mediaLoops() == TMediaData::MediaLoopsDefault) { // Play once
        playlist->setPlaybackMode(TMediaPlaylist::Sequential);

        if (sameMediaIsPlaying) {
            if (mediaData.mediaContinue() == TMediaData::MediaContinueRestart) {
                mpHost->mpMedia->stopMedia(mediaData); // Stop the media; Restart it below.
                playlist->clear();
            } else {
                if (!playlist->isEmpty() && playlist->mediaCount() > 1) { // Purge media from the previous playlist
                    playlist->removeMedia(playlist->nextIndex(), playlist->mediaCount() - 1);
                }

                return; // No action required. Continue playing the same media.
            }
        }

        if (!TMedia::doesMediaHavePriorityToPlay(mediaData, absolutePathFileName)) {
            return;
        }

        if (!mediaData.mediaKey().isEmpty() && (mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP || mediaData.mediaProtocol() == TMediaData::MediaProtocolAPI)) {
            TMedia::matchMediaKeyAndStopMediaVariants(mediaData, absolutePathFileName);
        }

        const QUrl mediaSource = mediaData.mediaInput() == TMediaData::MediaInputFile ? QUrl::fromLocalFile(absolutePathFileName) : QUrl(absolutePathFileName);
        claimPlayerFor(pPlayer, mediaData, mediaSource);
    } else {
        if (mediaData.mediaLoops() == TMediaData::MediaLoopsRepeat) { // Repeat indefinitely
            playlist->setPlaybackMode(TMediaPlaylist::Loop);

            if (sameMediaIsPlaying) {
                if (mediaData.mediaContinue() == TMediaData::MediaContinueRestart) {
                    mpHost->mpMedia->stopMedia(mediaData);
                    playlist->clear();
                } else {
                    return; // Continue playing
                }
            }

            if (!TMedia::doesMediaHavePriorityToPlay(mediaData, absolutePathFileName)) {
                return;
            }

            if (!mediaData.mediaKey().isEmpty() && (mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP || mediaData.mediaProtocol() == TMediaData::MediaProtocolAPI)) {
                TMedia::matchMediaKeyAndStopMediaVariants(mediaData, absolutePathFileName);
            }

            const QUrl mediaSource = mediaData.mediaInput() == TMediaData::MediaInputFile ? QUrl::fromLocalFile(absolutePathFileName) : QUrl(absolutePathFileName);
            playlist->addMedia(mediaSource);
        } else { // Play a finite number of times
            playlist->setPlaybackMode(TMediaPlaylist::Sequential);

            if (sameMediaIsPlaying) {
                if (mediaData.mediaContinue() == TMediaData::MediaContinueRestart) {
                    mpHost->mpMedia->stopMedia(mediaData); // Stop the media; Restart it below.
                    playlist->clear();
                } else {
                    if (!playlist->isEmpty() && playlist->mediaCount() > 1) { // Purge media from the previous playlist
                        playlist->removeMedia(playlist->nextIndex(), playlist->mediaCount() - 1);
                    }

                    mediaData.setMediaLoops(mediaData.mediaLoops() - 1); // Subtract the currently playing media from the total
                }
            }

            for (int k = 0, loops = std::min(mediaData.mediaLoops(), maxQueuedLoops); k < loops; k++) {
                if (k > 0) {
                    absolutePathFileName = pickFile();
                }

                if (k == 0 && !TMedia::doesMediaHavePriorityToPlay(mediaData, absolutePathFileName)) {
                    return;
                }

                if (k == 0 && !mediaData.mediaKey().isEmpty() && (mediaData.mediaProtocol() == TMediaData::MediaProtocolGMCP || mediaData.mediaProtocol() == TMediaData::MediaProtocolAPI)) {
                    TMedia::matchMediaKeyAndStopMediaVariants(mediaData, absolutePathFileName);
                }

                const QUrl mediaSource = mediaData.mediaInput() == TMediaData::MediaInputFile ? QUrl::fromLocalFile(absolutePathFileName) : QUrl(absolutePathFileName);
                playlist->addMedia(mediaSource);
            }
        }

        if (sameMediaIsPlaying && mediaData.mediaContinue() == TMediaData::MediaContinueDefault) {
            return;
        }

        playlist->setCurrentIndex(0);
        pPlayer->setPlaylist(playlist);
        claimPlayerFor(pPlayer, mediaData, playlist->currentMedia());
    }

    // Video keeps an output of its own: its picture is timed against the player's audio clock
    pPlayer->setMixed(mediaData.mediaType() != TMediaData::MediaTypeVideo);
    // Only sounds are placed: the protocol lets music and video ignore a pan or direction
    pPlayer->setPan(mediaData.mediaType() == TMediaData::MediaTypeSound ? stereoPan(mediaData, mListenerFacing) : std::nullopt, 0);

    // Set volume and start position
    pPlayer->setVolume(mediaData.mediaFadeIn() != TMediaData::MediaFadeNotSet ? 1 : mediaData.mediaVolume());
    pPlayer->mediaPlayer()->setPosition(mediaData.mediaStart());

    switch (mediaData.mediaProtocol()) {
    case TMediaData::MediaProtocolAPI:
        pPlayer->setMuted(MudletMedia::self() && MudletMedia::self()->apiMuted());
        break;
    case TMediaData::MediaProtocolGMCP:
    case TMediaData::MediaProtocolMSP:
        pPlayer->setMuted(MudletMedia::self() && MudletMedia::self()->gameMuted());
        break;
    }

    // Handle video setup if applicable
    if (mediaData.mediaType() == TMediaData::MediaTypeVideo && !setupVideo(pPlayer)) {
        // Claiming the player disarmed any release still pending on it, so drop the source it
        // is now never going to play rather than leave it held indefinitely.
        pPlayer->releaseSource();

        // Same guards as the deferred release: a reused player can still be showing the widget
        // of an earlier clip, and hiding that is only wanted when this request asked for it.
        if (mediaData.mediaWidget() == TMediaData::MediaWidgetLabel && mediaData.mediaClose() == TMediaData::MediaCloseEnabled && pPlayer->mediaPlayer()->videoOutput() != nullptr) {
            emit signal_hideVideoOutput(pPlayer.get());
        }

        return;
    }

    pPlayer->mediaPlayer()->play();
    updateMediaPlayerList(std::move(pPlayer));
    if (mediaData.mediaVolume() != TMediaData::MediaVolumePreload) {
        emit signal_mediaStarted(mediaData.mediaProtocol() == TMediaData::MediaProtocolAPI);
    }
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#type:_sound
TMediaData::MediaType TMedia::parseJSONByMediaType(QJsonObject& json)
{
    TMediaData::MediaType mediaType = TMediaData::MediaTypeNotSet;

    auto mediaTypeJSON = json.value(qsl("type"));

    if (mediaTypeJSON != QJsonValue::Undefined && !mediaTypeJSON.toString().isEmpty()) {
        if (mediaTypeJSON.toString().toLower() == "sound") {
            mediaType = TMediaData::MediaTypeSound;
        } else if (mediaTypeJSON.toString().toLower() == "music") {
            mediaType = TMediaData::MediaTypeMusic;
        } else if (mediaTypeJSON.toString().toLower() == "video") {
            mediaType = TMediaData::MediaTypeVideo;
        }
    }

    return mediaType;
}

QString TMedia::mediaTypeToString(int mediaType)
{
    switch (mediaType) {
    case TMediaData::MediaTypeSound:
        return qsl("sound");
    case TMediaData::MediaTypeMusic:
        return qsl("music");
    case TMediaData::MediaTypeVideo:
        return qsl("video");
    default:
        return QString();
    }
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#input
int TMedia::parseJSONByMediaInput(QJsonObject& json)
{
    TMediaData::MediaInput mediaInput = TMediaData::MediaInputNotSet;

    auto mediaInputJSON = json.value(qsl("stream"));

    if (mediaInputJSON.isString() && mediaInputJSON.toString().toLower() == qsl("true")) {
        mediaInput = TMediaData::MediaInputStream;
    } else if (mediaInputJSON.isBool() && mediaInputJSON.toBool()) {
        mediaInput = TMediaData::MediaInputStream;
    }

    return mediaInput;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#name
QString TMedia::parseJSONByMediaFileName(QJsonObject& json)
{
    QString mediaFileName = QString();

    auto mediaFileNameJSON = json.value(qsl("name"));

    if (mediaFileNameJSON != QJsonValue::Undefined && !mediaFileNameJSON.toString().isEmpty()) {
        mediaFileName = mediaFileNameJSON.toString();
    }

    return mediaFileName;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#volume:_1_to_100
int TMedia::parseJSONByMediaVolume(QJsonObject& json)
{
    const auto volume = mediaNumber(json.value(qsl("volume")));

    if (!volume) {
        return TMediaData::MediaVolumeDefault;
    }

    return *volume == 0.0 ? TMediaData::MediaVolumePreload : qRound(qBound(static_cast<double>(TMediaData::MediaVolumeMin), *volume, static_cast<double>(TMediaData::MediaVolumeMax)));
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#fadein
int TMedia::parseJSONByMediaFadeIn(QJsonObject& json)
{
    const auto fadeIn = mediaNumber(json.value(qsl("fadein")));
    return fadeIn ? qRound(*fadeIn) : TMediaData::MediaFadeNotSet;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#fadeout
int TMedia::parseJSONByMediaFadeOut(QJsonObject& json)
{
    const auto fadeOut = mediaNumber(json.value(qsl("fadeout")));
    return fadeOut ? qRound(*fadeOut) : TMediaData::MediaFadeNotSet;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#start
int TMedia::parseJSONByMediaStart(QJsonObject& json)
{
    const auto start = mediaNumber(json.value(qsl("start")));
    return start ? qRound(*start) : TMediaData::MediaStartDefault;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#finish
int TMedia::parseJSONByMediaFinish(QJsonObject& json)
{
    const auto finish = mediaNumber(json.value(qsl("finish")));
    return finish ? qRound(*finish) : TMediaData::MediaFinishNotSet;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#priority:_1_to_100
int TMedia::parseJSONByMediaPriority(QJsonObject& json)
{
    const auto priority = mediaNumber(json.value(qsl("priority")));
    return priority ? qRound(*priority) : TMediaData::MediaPriorityNotSet;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#loops:_-1.2C_1_or_more
int TMedia::parseJSONByMediaLoops(QJsonObject& json)
{
    const auto loops = mediaNumber(json.value(qsl("loops")));

    if (!loops) {
        return TMediaData::MediaLoopsDefault;
    }

    // Only -1 itself repeats forever: a negative fraction rounded onto it would never stop
    if (*loops < 0.0) {
        return *loops == TMediaData::MediaLoopsRepeat ? TMediaData::MediaLoopsRepeat : TMediaData::MediaLoopsDefault;
    }

    return qRound(*loops);
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#continue:_true_or_false_.28for_music.29
TMediaData::MediaContinue TMedia::parseJSONByMediaContinue(QJsonObject& json)
{
    TMediaData::MediaContinue mediaContinue = TMediaData::MediaContinueDefault;

    auto mediaContinueJSON = json.value(qsl("continue"));

    if (mediaContinueJSON != QJsonValue::Undefined && mediaContinueJSON.isString() && !mediaContinueJSON.toString().isEmpty()) {
        if (mediaContinueJSON.toString() == "false") {
            mediaContinue = TMediaData::MediaContinueRestart;
        } else {
            mediaContinue = TMediaData::MediaContinueDefault;
        }
    } else if (mediaContinueJSON != QJsonValue::Undefined && !mediaContinueJSON.toBool(true)) {
        mediaContinue = TMediaData::MediaContinueRestart;
    }

    return mediaContinue;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#tag
QString TMedia::parseJSONByMediaTag(QJsonObject& json)
{
    QString mediaTag = QString();

    auto mediaTagJSON = json.value(qsl("tag"));

    if (mediaTagJSON != QJsonValue::Undefined && !mediaTagJSON.toString().isEmpty()) {
        mediaTag = mediaTagJSON.toString().toLower(); // To provide case insensitivity of MSP specification
    }

    return mediaTag;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#url
QString TMedia::parseJSONByMediaUrl(QJsonObject& json)
{
    QString mediaUrl = QString();

    auto mediaUrlJSON = json.value(qsl("url"));

    if (mediaUrlJSON != QJsonValue::Undefined && !mediaUrlJSON.toString().isEmpty()) {
        mediaUrl = mediaUrlJSON.toString();
    }

    return mediaUrl;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#key
QString TMedia::parseJSONByMediaKey(QJsonObject& json)
{
    QString mediaKey = QString();

    auto mediaKeyJSON = json.value(qsl("key"));

    if (mediaKeyJSON != QJsonValue::Undefined && !mediaKeyJSON.toString().isEmpty()) {
        mediaKey = mediaKeyJSON.toString();
    }

    return mediaKey;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#fadeaway
TMediaData::MediaFadeAway TMedia::parseJSONByMediaFadeAway(QJsonObject& json)
{
    TMediaData::MediaFadeAway mediaFadeAway = TMediaData::MediaFadeAwayDefault;

    auto mediaFadeAwayJSON = json.value(qsl("fadeaway"));

    if (mediaFadeAwayJSON != QJsonValue::Undefined && mediaFadeAwayJSON.isString() && !mediaFadeAwayJSON.toString().isEmpty()) {
        if (mediaFadeAwayJSON.toString() == "true") {
            mediaFadeAway = TMediaData::MediaFadeAwayEnabled;
        } else {
            mediaFadeAway = TMediaData::MediaFadeAwayDefault;
        }
    } else if (mediaFadeAwayJSON != QJsonValue::Undefined && mediaFadeAwayJSON.toBool(true)) {
        mediaFadeAway = TMediaData::MediaFadeAwayEnabled;
    }

    return mediaFadeAway;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#close
TMediaData::MediaClose TMedia::parseJSONByMediaClose(QJsonObject& json)
{
    TMediaData::MediaClose mediaClose = TMediaData::MediaCloseDefault;

    auto mediaCloseJSON = json.value(qsl("close"));

    if (mediaCloseJSON != QJsonValue::Undefined && mediaCloseJSON.isString() && !mediaCloseJSON.toString().isEmpty()) {
        if (mediaCloseJSON.toString() == "false") {
            mediaClose = TMediaData::MediaCloseDefault;
        } else {
            mediaClose = TMediaData::MediaCloseEnabled;
        }
    } else if (mediaCloseJSON != QJsonValue::Undefined && mediaCloseJSON.toBool(true)) {
        mediaClose = TMediaData::MediaCloseEnabled;
    }

    return mediaClose;
}

// Documentation: https://wiki.mudlet.org/w/Standards:MUD_Client_Media_Protocol#caption
QString TMedia::parseJSONByMediaCaption(QJsonObject& json)
{
    // Returns the 'caption' field if present, else empty string
    return json.contains("caption") && json["caption"].isString() ? json["caption"].toString() : QString();
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#Loading_Media
void TMedia::parseJSONForMediaDefault(QJsonObject& json)
{
    TMediaData mediaData{};

    mediaData.setMediaProtocol(TMediaData::MediaProtocolGMCP);
    mediaData.setMediaUrl(TMedia::parseJSONByMediaUrl(json));

    TMedia::processUrl(mediaData);
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#Loading_Media
void TMedia::parseJSONForMediaLoad(QJsonObject& json)
{
    TMediaData mediaData{};

    mediaData.setMediaProtocol(TMediaData::MediaProtocolGMCP);
    mediaData.setMediaFileName(TMedia::parseJSONByMediaFileName(json)); //Required
    mediaData.setMediaInput(TMediaData::MediaInputFile);
    mediaData.setMediaUrl(TMedia::parseJSONByMediaUrl(json));
    mediaData.setMediaTag(TMedia::parseJSONByMediaTag(json));
    mediaData.setMediaVolume(TMediaData::MediaVolumePreload);
    mediaData.setMediaCaption(TMedia::parseJSONByMediaCaption(json));

    mediaData.setMediaFileName(mediaData.mediaFileName().replace(QLatin1Char('\\'), QLatin1Char('/')));

    if (!TMedia::isFileRelative(mediaData)) {
        return;
    }

    if (!TMedia::processUrl(mediaData)) {
        return;
    }

    const QString absolutePathFileName = TMedia::setupMediaAbsolutePathFileName(mediaData);

    const QFile mediaFile(absolutePathFileName);

    if (!mediaFile.exists()) {
        TMedia::downloadFile(mediaData);
    }
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#Playing_Media
void TMedia::parseJSONForMediaPlay(QJsonObject& json)
{
    TMediaData mediaData{};

    mediaData.setMediaProtocol(TMediaData::MediaProtocolGMCP);
    mediaData.setMediaType(TMedia::parseJSONByMediaType(json));

    if (unknownMediaTypeRefused(json, mediaData, qsl("Client.Media.Play"))) {
        return;
    }

    if (mediaData.mediaType() == TMediaData::MediaTypeNotSet) {
        mediaData.setMediaType(TMediaData::MediaTypeSound);
    }

    mediaData.setMediaFileName(TMedia::parseJSONByMediaFileName(json)); //Required
    mediaData.setMediaUrl(TMedia::parseJSONByMediaUrl(json));
    mediaData.setMediaKey(TMedia::parseJSONByMediaKey(json));
    mediaData.setMediaTag(TMedia::parseJSONByMediaTag(json));
    mediaData.setMediaVolume(TMedia::parseJSONByMediaVolume(json));
    mediaData.setMediaFadeIn(TMedia::parseJSONByMediaFadeIn(json));
    mediaData.setMediaFadeOut(TMedia::parseJSONByMediaFadeOut(json));
    mediaData.setMediaStart(TMedia::parseJSONByMediaStart(json));
    mediaData.setMediaFinish(TMedia::parseJSONByMediaFinish(json));
    mediaData.setMediaLoops(TMedia::parseJSONByMediaLoops(json));
    mediaData.setMediaPriority(TMedia::parseJSONByMediaPriority(json));
    mediaData.setMediaContinue(TMedia::parseJSONByMediaContinue(json));
    mediaData.setMediaClose(TMedia::parseJSONByMediaClose(json));
    mediaData.setMediaCaption(TMedia::parseJSONByMediaCaption(json));
    mediaData.setMediaInput(TMedia::parseJSONByMediaInput(json));
    mediaData.setMediaPan(TMedia::parseJSONByMediaPan(json));
    mediaData.setMediaDirection(TMedia::parseJSONByMediaDirection(json));

    if (mediaData.mediaFileName().isEmpty()) {
        // An empty name resolves to the media directory, which playMedia() would try to download
        // over. A key/tag-only request is still a valid resume, so try that first.
        if (!resume(mediaData)) {
            qWarning() << qsl("TMedia::parseJSONForMediaPlay() WARNING - rejected a Client.Media.Play carrying no usable media file name.");
        }

        return;
    }

    if (mediaData.mediaInput() == TMediaData::MediaInputStream) {
        // Volume 0 asks for the file ahead of time, and a stream has none to fetch: it would only play silently
        if (mediaData.mediaVolume() == TMediaData::MediaVolumePreload) {
            return;
        }
        // Resolved as a download's url is, so a stream plays from wherever the same message would download from
        mediaData.setMediaUrl(TMedia::parseUrl(mediaData).toString());
        // Streams never reach downloadFile()'s http(s)-only check, so it is repeated here: a game must not get Mudlet to play a local file
        const QString streamUrl = TMedia::getStreamUrl(mediaData);
        const QString scheme = QUrl(streamUrl).scheme();
        if (scheme != qsl("http") && scheme != qsl("https")) {
            qWarning() << qsl("TMedia::parseJSONForMediaPlay() WARNING - refused to stream media from a non-HTTP(S) URL: %1").arg(streamUrl);
            return;
        }
    }

    TMedia::playMedia(mediaData);
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#Pausing_Media
void TMedia::parseJSONForMediaPause(QJsonObject& json)
{
    TMediaData mediaData{};

    mediaData.setMediaProtocol(TMediaData::MediaProtocolGMCP);
    mediaData.setMediaType(TMedia::parseJSONByMediaType(json));

    if (unknownMediaTypeRefused(json, mediaData, qsl("Client.Media.Pause"))) {
        return;
    }

    mediaData.setMediaFileName(TMedia::parseJSONByMediaFileName(json));
    mediaData.setMediaKey(TMedia::parseJSONByMediaKey(json));
    mediaData.setMediaTag(TMedia::parseJSONByMediaTag(json));
    mediaData.setMediaPriority(TMedia::parseJSONByMediaPriority(json));

    TMedia::pauseMedia(mediaData);
}

// Documentation: https://wiki.mudlet.org/w/Manual:Scripting#Stopping_Media
void TMedia::parseJSONForMediaStop(QJsonObject& json)
{
    TMediaData mediaData{};

    mediaData.setMediaProtocol(TMediaData::MediaProtocolGMCP);
    mediaData.setMediaType(TMedia::parseJSONByMediaType(json));

    if (unknownMediaTypeRefused(json, mediaData, qsl("Client.Media.Stop"))) {
        return;
    }

    mediaData.setMediaFileName(TMedia::parseJSONByMediaFileName(json));
    mediaData.setMediaKey(TMedia::parseJSONByMediaKey(json));
    mediaData.setMediaTag(TMedia::parseJSONByMediaTag(json));
    mediaData.setMediaPriority(TMedia::parseJSONByMediaPriority(json));
    mediaData.setMediaFadeAway(TMedia::parseJSONByMediaFadeAway(json));
    mediaData.setMediaFadeOut(TMedia::parseJSONByMediaFadeOut(json));

    TMedia::stopMedia(mediaData);
}

// Documentation: https://wiki.mudlet.org/w/Standards:MUD_Client_Media_Protocol
std::optional<int> TMedia::parseJSONByMediaPan(QJsonObject& json)
{
    const auto pan = mediaNumber(json.value(qsl("pan")));

    if (!pan) {
        if (json.contains(qsl("pan"))) {
            qWarning().noquote() << qsl("TMedia WARNING - ignored a pan that is not a number: %1.").arg(jsonText(json.value(qsl("pan"))));
        }
        return std::nullopt;
    }

    return qRound(qBound(static_cast<double>(TMediaData::MediaPanLeft), *pan, static_cast<double>(TMediaData::MediaPanRight)));
}

// Documentation: https://wiki.mudlet.org/w/Standards:MUD_Client_Media_Protocol
QString TMedia::parseJSONByMediaDirection(QJsonObject& json)
{
    const auto direction = json.value(qsl("direction"));
    QString canonical;

    if (direction.isDouble()) {
        canonical = canonicalMediaDirection(direction.toDouble());
    } else if (direction.isString()) {
        canonical = canonicalMediaDirection(direction.toString());
    }

    if (canonical.isEmpty() && json.contains(qsl("direction"))) {
        qWarning().noquote() << qsl("TMedia WARNING - ignored a direction that is not a compass direction, a way or degrees: %1.").arg(jsonText(direction));
    }

    return canonical;
}

// Documentation: https://wiki.mudlet.org/w/Standards:MUD_Client_Media_Protocol
void TMedia::parseJSONForMediaUpdate(QJsonObject& json)
{
    TMediaData mediaData{};

    mediaData.setMediaProtocol(TMediaData::MediaProtocolGMCP);
    mediaData.setMediaType(TMedia::parseJSONByMediaType(json));

    if (unknownMediaTypeRefused(json, mediaData, qsl("Client.Media.Update"))) {
        return;
    }

    mediaData.setMediaFileName(TMedia::parseJSONByMediaFileName(json));
    mediaData.setMediaKey(TMedia::parseJSONByMediaKey(json));
    mediaData.setMediaTag(TMedia::parseJSONByMediaTag(json));

    // Unlike a stop, an update with nothing to select it by would move every sound the game has. A type
    // only narrows a selection, as it would otherwise move every sound of that type.
    if (mediaData.mediaFileName().isEmpty() && mediaData.mediaKey().isEmpty() && mediaData.mediaTag().isEmpty()) {
        qWarning() << qsl("TMedia::parseJSONForMediaUpdate() WARNING - ignored a Client.Media.Update naming no key, name or tag.");
        return;
    }

    std::optional<int> volume;
    if (const auto number = mediaNumber(json.value(qsl("volume")))) {
        volume = qRound(qBound(static_cast<double>(TMediaData::MediaVolumeMin), *number, static_cast<double>(TMediaData::MediaVolumeMax)));
    }

    int glideMilliseconds = defaultGlideMilliseconds;
    if (const auto duration = mediaNumber(json.value(qsl("duration")))) {
        glideMilliseconds = std::max(0, qRound(*duration));
    }

    updateMedia(mediaData, volume, TMedia::parseJSONByMediaPan(json), TMedia::parseJSONByMediaDirection(json), glideMilliseconds);
}

// Documentation: https://wiki.mudlet.org/w/Standards:MUD_Client_Media_Protocol
void TMedia::parseJSONForMediaListener(QJsonObject& json)
{
    const auto facing = json.value(qsl("facing"));
    const QString canonical = facing.isDouble() ? canonicalMediaDirection(facing.toDouble()) : canonicalMediaDirection(facing.toString());

    if (!setListenerFacing(canonical, FacingSetBy::Game)) {
        qWarning() << qsl("TMedia::parseJSONForMediaListener() WARNING - ignored a Client.Media.Listener whose facing is not a compass direction or degrees.");
    }
}

std::optional<int> TMedia::stereoPan(const TMediaData& mediaData, const QString& facing)
{
    if (mediaData.mediaPan()) {
        return *mediaData.mediaPan();
    }

    bool relativeToPlayer = false;
    const auto bearing = mediaDirectionBearing(mediaData.mediaDirection(), relativeToPlayer);

    if (!bearing) {
        return std::nullopt;
    }

    bool facingRelative = false;
    const double facingBearing = relativeToPlayer ? 0.0 : mediaDirectionBearing(facing, facingRelative).value_or(0.0);
    // Clockwise of the way the player faces is to the right; ahead and behind both centre, as stereo
    // cannot tell front from back
    return qRound(TMediaData::MediaPanRight * std::sin((*bearing - facingBearing) * std::numbers::pi / 180.0));
}

std::optional<double> TMedia::mediaDirectionBearing(const QString& direction, bool& relativeToPlayer)
{
    static const QHash<QString, std::pair<double, bool>> bearings{
            {qsl("north"), {0.0, false}},
            {qsl("northeast"), {45.0, false}},
            {qsl("east"), {90.0, false}},
            {qsl("southeast"), {135.0, false}},
            {qsl("south"), {180.0, false}},
            {qsl("southwest"), {225.0, false}},
            {qsl("west"), {270.0, false}},
            {qsl("northwest"), {315.0, false}},
            {qsl("ahead"), {0.0, true}},
            {qsl("right"), {90.0, true}},
            {qsl("behind"), {180.0, true}},
            {qsl("left"), {270.0, true}},
    };

    relativeToPlayer = false;

    if (const auto bearing = bearings.constFind(direction); bearing != bearings.cend()) {
        relativeToPlayer = bearing->second;
        return bearing->first;
    }

    bool isNumber = false;
    const double degrees = direction.toDouble(&isNumber);
    return isNumber ? std::optional<double>(degrees) : std::nullopt;
}

QString TMedia::mediaDirectionCaption(const QString& direction)
{
    //: A direction a sound comes from, shown in brackets after its caption, e.g. "[a door creaks (north) plays]"
    if (direction == qsl("north")) {
        return tr("north");
    }
    //: A direction a sound comes from, shown in brackets after its caption, e.g. "[a door creaks (northeast) plays]"
    if (direction == qsl("northeast")) {
        return tr("northeast");
    }
    //: A direction a sound comes from, shown in brackets after its caption, e.g. "[a door creaks (east) plays]"
    if (direction == qsl("east")) {
        return tr("east");
    }
    //: A direction a sound comes from, shown in brackets after its caption, e.g. "[a door creaks (southeast) plays]"
    if (direction == qsl("southeast")) {
        return tr("southeast");
    }
    //: A direction a sound comes from, shown in brackets after its caption, e.g. "[a door creaks (south) plays]"
    if (direction == qsl("south")) {
        return tr("south");
    }
    //: A direction a sound comes from, shown in brackets after its caption, e.g. "[a door creaks (southwest) plays]"
    if (direction == qsl("southwest")) {
        return tr("southwest");
    }
    //: A direction a sound comes from, shown in brackets after its caption, e.g. "[a door creaks (west) plays]"
    if (direction == qsl("west")) {
        return tr("west");
    }
    //: A direction a sound comes from, shown in brackets after its caption, e.g. "[a door creaks (northwest) plays]"
    if (direction == qsl("northwest")) {
        return tr("northwest");
    }
    //: A direction a sound comes from, shown in brackets after its caption, e.g. "[footsteps (up) plays]"
    if (direction == qsl("up")) {
        return tr("up");
    }
    //: A direction a sound comes from, shown in brackets after its caption, e.g. "[footsteps (down) plays]"
    if (direction == qsl("down")) {
        return tr("down");
    }
    //: A sound coming from straight ahead of the player, shown in brackets after its caption, e.g. "[a wolf howls (ahead) plays]"
    if (direction == qsl("ahead")) {
        return tr("ahead");
    }
    //: A sound coming from behind the player, shown in brackets after its caption, e.g. "[a wolf howls (behind) plays]"
    if (direction == qsl("behind")) {
        return tr("behind");
    }
    //: A sound coming from the player's left, shown in brackets after its caption, e.g. "[a wolf howls (left) plays]"
    if (direction == qsl("left")) {
        return tr("left");
    }
    //: A sound coming from the player's right, shown in brackets after its caption, e.g. "[a wolf howls (right) plays]"
    if (direction == qsl("right")) {
        return tr("right");
    }
    //: Where a sound comes from as a compass bearing, shown in brackets after its caption. %1 is whole degrees, 0 being north and 90 east, e.g. "[a door creaks (45 degrees) plays]"
    return tr("%1 degrees").arg(direction);
}

void TMedia::printClosedCaption(const TMediaData& mediaData, const QString& action) const
{
    if (!mpHost || !mpHost->mEnableClosedCaption) {
        return;
    }

    QString message;
    // So where a sound comes from never depends on hearing it
    const QString placement =
            mediaData.mediaType() == TMediaData::MediaTypeSound && !mediaData.mediaDirection().isEmpty() ? qsl(" (%1)").arg(mediaDirectionCaption(mediaData.mediaDirection())) : QString();

    if (!mediaData.mediaCaption().isEmpty()) {
        message = qsl("[%1%2 %3]\n").arg(mediaData.mediaCaption(), placement, action);
    } else {
        //: This word is part of a sentence like "Music stops" when Mudlet handles a piece of music.
        const QString mediaType = mediaData.mediaType() == TMediaData::MediaTypeMusic ? tr("music") :
                                                                                      //: This word is part of a sentence like "Video stops" when Mudlet handles a video.
                                          mediaData.mediaType() == TMediaData::MediaTypeVideo ? tr("video")
                                                                                              //: This word is part of a sentence like "Sound stops" when Mudlet handles neither music nor video.
                                                                                              : tr("sound");
        const QString mediaKey = mediaData.mediaKey();
        // The file's own name, not the name of its copy in the cache
        const QString mediaFileName = mediaData.mediaSourcePath().isEmpty() ? mediaData.mediaFileName() : QFileInfo(mediaData.mediaSourcePath()).fileName();
        if (mediaKey.isEmpty()) {
            message = qsl("[%1 \"%2\"%3 %4]\n").arg(mediaType, mediaFileName, placement, action);
        } else {
            message = qsl("[%1 %2 \"%3\"%4 %5]\n").arg(mediaType, mediaKey, mediaFileName, placement, action);
        }
    }

    mpHost->printToMainConsole(message);
}
// End Private

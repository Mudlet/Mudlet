/***************************************************************************
 *   Copyright (C) 2002-2005 by Tomas Mecir - kmuddy@kmuddy.com            *
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2013-2014, 2017-2019, 2021-2022, 2025-2026              *
 *                                       by Stephen Lyons - slysven1@pm.me *
 *   Copyright (C) 2014-2017 by Ahmed Charles - acharles@outlook.com       *
 *   Copyright (C) 2015 by Florian Scheel - keneanung@googlemail.com       *
 *   Copyright (C) 2016 by Ian Adkins - ieadkins@gmail.com                 *
 *   Copyright (C) 2017 by Michael Hupp - darksix@northfire.org            *
 *   Copyright (C) 2017 by Colton Rasbury - rasbury.colton@gmail.com       *
 *   Copyright (C) 2023-2025 by Lecker Kebap - Leris@mudlet.org            *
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


#include "ctelnet.h"


#include "Host.h"
#include "MudletApp.h"
#include "TBuffer.h"
#include "TMxpProcessor.h"
#include "TConsoleModel.h"
#include "TDebug.h"
#include "TEvent.h"
#include "TGameTransport.h"
#include "TMap.h"
#include "TMedia.h"
#include "TRoomDB.h"
#include "TcpRoundTripTime.h"
#include "GMCPAuthenticator.h"
#include "TTextCodec.h"
#include "TEncodingHelper.h"
#include "TStringUtils.h"
#include "utils.h"
#include "discord.h"
#include "TAppFrontend.h"
#include "MudletReplay.h"
#include "MMCPServer.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalBlocker>
#include <QSslError>
#include <QStringDecoder>
#include <QtGlobal>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <utility>

using namespace std::chrono_literals;

constexpr int AUTO_LOGIN_USERNAME_DELAY_MS = 2000;
constexpr int AUTO_LOGIN_PASSWORD_DELAY_MS = 1000;
constexpr int AUTO_LOGIN_MAX_DELAY_MS = 60000;
// The longest a password step reached with no password stays open to a password that turns up
// afterwards, whatever else the connection looks like. An upper bound only: the password also
// needs the game's mask still up, which the game can take down sooner, and so can the safety
// timeout a line sent under the mask starts - see cTelnet::restartPasswordMaskTimeout():
constexpr std::chrono::milliseconds AUTO_LOGIN_LATE_PASSWORD_WINDOW = 5min;

static std::chrono::milliseconds autoLoginDelay(const QString& iniKey, const int fallback)
{
    bool parsed = false;
    const int raw = MudletApp::getQSettings()->value(iniKey, fallback).toInt(&parsed);
    return std::chrono::milliseconds(qBound(0, parsed ? raw : fallback, AUTO_LOGIN_MAX_DELAY_MS));
}

// How long ECHO+SGA must survive a submitted input line before it counts as
// character-at-a-time rather than a password mask - see
// cTelnet::checkCharacterModePattern():
constexpr auto CHARACTER_MODE_DETECT = 3s;

// A line sent this soon after a connection is made is taken to belong to the
// login, and starts a safety timeout that clears the masking if the game never
// sends the WONT ECHO that should end it - see
// cTelnet::restartPasswordMaskTimeout(). The timeout is started by each masked
// line the player sends, and by the auto-login password, which on a slow
// connection goes out before the prompt that masks it. Every further masked
// line restarts the timeout, so it only ever measures from the last line that
// went out. The phase restarts with every connection, so a reconnect gets one
// as well:
constexpr auto PASSWORD_MASK_LOGIN_PHASE = 5min;
constexpr auto PASSWORD_MASK_TIMEOUT = 60s;

// See cTelnet::checkNAWS(). Must outlast the 0.2s timer on which adjustable Geyser containers
// re-reserve their borders, the longest step of a resize:
constexpr auto NAWS_SETTLE_TIME = 300ms;

// Cap on cTelnet::mFailedConnectionRetryDelay as it doubles
constexpr auto FAILED_CONNECTION_RETRY_MAX_DELAY = 60s;

// A latency reading is the wall time between writing a command and reading the
// game's reply, which measures the network only for as long as Mudlet is there
// to notice the reply arriving: a client busy right across that arrival reads
// the reply late and reports its own stall as the ping (#10106). This beat
// tells the two apart while a reply is outstanding - it is delivered by the
// event loop, so a beat that comes late says the loop was not running.
constexpr auto NETWORK_LATENCY_BEAT = 100ms;
// How large a gap between beats a wait may contain before it counts as having
// been spent working rather than waiting. It is the whole gap, so it can never
// be smaller than NETWORK_LATENCY_BEAT: what a beat arriving on time is allowed
// on top of that is 150ms, longer than scheduling jitter and shorter than a
// freeze anyone would notice.
constexpr auto NETWORK_LATENCY_MAX_STALL = 250ms;
static_assert(NETWORK_LATENCY_MAX_STALL > NETWORK_LATENCY_BEAT, "a reading has to survive beats that arrive on time");

constexpr size_t BUFFER_SIZE = 100000L;

// buffer[from] must not be a byte this stops at: a zero-length run would leave the caller's loop on
// the same byte forever, so both callers need a branch for each of them, even one that only appends it.
// How long a partial line waits for its rest before it is shown anyway
static int partialLineHoldCap(const int timeOut)
{
    return std::max(10 * timeOut, 3000);
}

static int textRunEnd(const char* buffer, const int from, const int to)
{
    int i = from;
    while (i < to) {
        const char ch = buffer[i];
        if (ch == TN_IAC || ch == '\r' || ch == '\0' || ch == TN_BELL) {
            break;
        }
        ++i;
    }
    return i;
}

// The bytes that, straight after an ESC, open an OSC, DCS, SOS, PM or APC string sequence in TBuffer::translateToPlainText()
static bool stringSequenceIntroducer(const char ch)
{
    return ch == ']' || ch == 'P' || ch == 'X' || ch == '^' || ch == '_';
}

// A sequence ends at whichever comes first of a BEL, the String Terminator (ESC \) and the end of its line
// (endsStringSequence()), as in TBuffer::translateToPlainText(). A sequence longer than TBuffer buffers is still
// consumed up to one of those, so there is no length limit here.
void cTelnet::StringSequenceTracker::feed(const char* bytes, const size_t length)
{
    const char* const end = bytes + length;
    const char* next = bytes;
    while (next < end) {
        if (mOpen) {
            // Every byte inside a sequence can be one of its endings or the ESC of its String Terminator, so each
            // is looked at. An ESC inside one opens nothing: it either starts the String Terminator or is payload.
            const char ch = *next++;
            if (ch == TN_BELL || endsStringSequence(ch) || (mEscapePending && ch == '\\')) {
                mOpen = false;
                mEscapePending = false;
            } else {
                mEscapePending = ch == CHAR_ESC;
            }
            continue;
        }
        if (mEscapePending) {
            mEscapePending = false;
            if (stringSequenceIntroducer(*next)) {
                mOpen = true;
                ++next;
                continue;
            }
            // Any other byte leaves the ESC as a CSI, a character set designation, a short escape or a stray
            // one, none of which can open a sequence with a later byte; another ESC is looked at afresh below.
        }
        // Outside a sequence only the byte after each ESC counts, and the ESCs are found a run at a time
        const auto* escape = static_cast<const char*>(std::memchr(next, CHAR_ESC, static_cast<size_t>(end - next)));
        if (!escape) {
            return;
        }
        mEscapePending = true;
        next = escape + 1;
    }
}

// Upper bound on a single telnet subnegotiation (IAC SB ... IAC SE). Real ones
// (GMCP/MSDP/ATCP/...) are far smaller; this only guards against a server that
// opens an IAC SB and never sends IAC SE, which would otherwise grow the
// accumulation buffer without bound across reads.
constexpr size_t MAX_TELNET_SUBNEGOTIATION_LENGTH = 5_MB;

// TODO: https://github.com/Mudlet/Mudlet/issues/5780 (1 of 7) - investigate switching from using `char[]` to `std::array<char>`
char loadBuffer[BUFFER_SIZE + 1];
int loadedBytes;
QDataStream replayStream;
QFile replayFile;

static const QVector<unsigned char> expectedOrderForKaVirHandler = {static_cast<unsigned char>(OPT_TERMINAL_TYPE),
                                                                    static_cast<unsigned char>(OPT_NAWS),
                                                                    static_cast<unsigned char>(OPT_CHARSET),
                                                                    static_cast<unsigned char>(OPT_MSDP),
                                                                    static_cast<unsigned char>(OPT_MSSP),
                                                                    static_cast<unsigned char>(OPT_ATCP),
                                                                    static_cast<unsigned char>(OPT_MSP),
                                                                    static_cast<unsigned char>(OPT_MXP)};

cTelnet::cTelnet(Host* pH, const QString& profileName)
: mProfileName(profileName)
, mpHost(pH)
, mpPostingTimer(new QTimer(this))
{
    // initialize encoding to a sensible default - needs to be a different value
    // than that in the initialisation list so that it is processed as a change
    // to set up the initial encoder
    encodingChanged("UTF-8");
    termType = qsl("Mudlet " APP_VERSION);
    if (!MudletApp::buildSuffix().trimmed().isEmpty()) {
        termType.append(MudletApp::buildSuffix());
    }

    command = "";
    // The raw string literals are QByteArrays now not QStrings:
    if (mAcceptableEncodings.isEmpty()) {
        mAcceptableEncodings << "UTF-8";
        mAcceptableEncodings << "EUC-KR";
        mAcceptableEncodings << "SHIFT_JIS";
        mAcceptableEncodings << "EUC-JP";
        mAcceptableEncodings << "GBK";
        mAcceptableEncodings << "GB18030";
        mAcceptableEncodings << "BIG5";
        mAcceptableEncodings << "BIG5-HKSCS";
        mAcceptableEncodings << "ISO 8859-1";
        mAcceptableEncodings << TBuffer::getEncodingNames();
    }

    mpPostingTimer->setInterval(mTimeOut);
    connect(mpPostingTimer, &QTimer::timeout, this, &cTelnet::slot_timerPosting);

    mTimerLogin = new QTimer(this);
    mTimerLogin->setSingleShot(true);
    connect(mTimerLogin, &QTimer::timeout, this, &cTelnet::slot_send_login);

    mTimerPass = new QTimer(this);
    mTimerPass->setSingleShot(true);
    connect(mTimerPass, &QTimer::timeout, this, &cTelnet::slot_send_pass);

    mTimerFailedConnectionRetry = new QTimer(this);
    mTimerFailedConnectionRetry->setSingleShot(true);
    connect(mTimerFailedConnectionRetry, &QTimer::timeout, this, &cTelnet::reconnect);

    mTimerConnectionUnanswered = new QTimer(this);
    mTimerConnectionUnanswered->setSingleShot(true);
    connect(mTimerConnectionUnanswered, &QTimer::timeout, this, &cTelnet::reportConnectionStillUnanswered);

    mpReplayChunkTimer = new QTimer(this);
    mpReplayChunkTimer->setSingleShot(true);
    connect(mpReplayChunkTimer, &QTimer::timeout, this, &cTelnet::slot_processReplayChunk);

    // Wired here rather than alongside the per-address-family connections in
    // slot_socketHostFound() because a failure is not particular to either of them:
    connect(&mSocket_ipV4, &QAbstractSocket::errorOccurred, this, &cTelnet::slot_socketError);
    connect(&mSocket_ipV6, &QAbstractSocket::errorOccurred, this, &cTelnet::slot_socketError);

    mpDownloader = new QNetworkAccessManager(this);
    connect(mpDownloader, &QNetworkAccessManager::finished, this, &cTelnet::slot_replyFinished);
}

void cTelnet::reset()
{
    //reset telnet options state
    myOptionState.reset();
    hisOptionState.reset();
    announcedState.reset();
    heAnnouncedState.reset();
    triedToEnable.reset();
    iac = false;
    iac2 = false;
    insb = false;
    mDiscardingOversizedSubnegotiation = false;
    mDeferredReconnect = false;
    // Where the auto-login got to belongs to the connection being reset - a password arriving
    // after this one ended has no prompt of this connection's left to answer:
    mAutoLoginPasswordOutstanding = false;
    mAutoLoginPasswordMaskWithdrawn = false;
    mAutoLoginPasswordOutstandingSince.invalidate();
    mTimerLogin->stop();
    mTimerPass->stop();
    // Stop any pending password mode timeout
    if (mTimerPasswordModeTimeout) {
        mTimerPasswordModeTimeout->stop();
    }
    // Stop any pending character-at-a-time detection
    if (mTimerCharacterModeDetect) {
        mTimerCharacterModeDetect->stop();
    }
    // a pending size belongs to the old connection; mNaws_x/mNaws_y are about to be zeroed
    if (mTimerNawsUpdate) {
        mTimerNawsUpdate->stop();
    }
    // Ensure we do not think that the game server is echoing for us:
    mpHost->setRemoteEchoingActive(false);
    // After ECHO is released, or a disconnect during the auto-login opens a box
    setAutoLoginPending(false);
    mGA_Driver = false;
    mNetworkLatencyFromKernel = false;
    forgetPromptEnd();
    // An outstanding measurement belongs to the connection being reset, so the
    // next connection's first packet must not be taken for its reply
    abandonNetworkLatencyMeasurement();
    command = "";
    mMudData = "";
    mMxpDetectionTail.clear();
    if (auto* pModel = mpHost ? mpHost->mainConsoleModelOrNull() : nullptr) {
        pModel->buffer.resetCustomEscapeState();
    }

    mDeferredInput.clear();

    mServerRequestedSGA = false;
    mCharacterModeDetected = false;
    mEchoToggleCount = 0;
    mEchoAnomalyDetected = false;

    mNegotiationOrder.clear();

    // Negotiated with one game, so none of it may outlive that connection: left standing these
    // claim a protocol the next game never offered, and Mudlet goes on speaking it at that game.
    // Which protocols the player is willing to accept is a different thing entirely, lives on the
    // Host (mpHost->mEnableGMCP and friends), and deliberately does not belong here.
    enableNewEnviron = false;
    enableCHARSET = false;
    enableATCP = false;
    enableGMCP = false;
    enableMSSP = false;
    enableMSDP = false;
    enableMSP = false;
    enableMXP = false;
    enableChannel102 = false;
    // Likewise MCCP, where the cost of a stale flag is that the scan for a compression start
    // sequence stays armed and the next game can trip it with bytes it means as a subnegotiation.
    mMCCP_version_1 = false;
    mMCCP_version_2 = false;

    // Half of an ANSI sequence left over from the previous connection can only
    // ever be completed by bytes that will never arrive, so drop it instead of
    // letting it consume the new connection's output. There is nothing to drop
    // when this runs from the Host constructor, before the profile has a console model:
    if (auto* pModel = mpHost->mainConsoleModelOrNull()) {
        pModel->buffer.resetSequenceParserState();
    }
    // In step with TBuffer, so the new game's first BEL is not taken for the end of the old game's sequence
    mStringSequence.reset();

    // A fresh connection: the player has not interacted yet, so an unsolicited Char.Login.URL must
    // not auto-open the browser until they do (see Host::userSentInputThisConnection()).
    mpHost->setUserSentInputThisConnection(false);

    // Every other place that turns enableMXP off does this too. Without it the processor is left
    // enabled holding a half-built tag from the last game, and TBuffer's tag watchdog answers to
    // the processor alone, so the next escape code spills that tag into the next game's output.
    if (!mpHost->getForceMXPProcessorOn()) {
        mpHost->mMxpProcessor.disable();
    }

    // The secure port a game advertised over MSSP. Left standing it is offered for the next game
    // as though that game had advertised it, and accepting writes the port into the profile.
    mpHost->mMSSPTlsPort = 0;
    mpHost->mMSSPHostName.clear();
}


cTelnet::~cTelnet()
{
    // Otherwise ~QSaveFile() calls cancelWriting(), deleting the recording without producing the .dat.
    if (mRecordReplay && !stopReplayRecording()) {
        qWarning() << "cTelnet::~cTelnet() WARNING - the replay recording could not be saved:" << replayRecordingErrorString();
    }

    // Stop all timers immediately
    if (mTimerLogin) {
        mTimerLogin->stop();
    }
    if (mTimerPass) {
        mTimerPass->stop();
    }
    if (mTimerPasswordModeTimeout) {
        mTimerPasswordModeTimeout->stop();
    }
    if (mTimerFailedConnectionRetry) {
        mTimerFailedConnectionRetry->stop();
    }
    if (mpPostingTimer) {
        mpPostingTimer->stop();
    }

    // Unconditional: freeing a stream that never started or has already ended does nothing
    inflateEnd(&mZstream);

    // Aggressively disconnect the sockets to prevent signals during destruction
    if (mpSocket && mpSocket->state() != QAbstractSocket::UnconnectedState) {
        // Block all signals from the socket first
        mpSocket->blockSignals(true);
        // What was sent last, as from sysExitEvent, waits for the event loop, which may not run again first
        mpSocket->flush();
        mpSocket->disconnectFromHost();
        // Force immediate closure without waiting
        mpSocket->abort();
        // Also take care of the other socket - only one of this pair could
        // possibly be true at a time - as mpSocket can't be non-null and point
        // at both:
        if (mpSocket == &mSocket_ipV4 && mSocket_ipV6.state() != QAbstractSocket::UnconnectedState) {
            mSocket_ipV6.blockSignals(true);
            mSocket_ipV6.disconnectFromHost();
            mSocket_ipV6.abort();
        }
        if (mpSocket == &mSocket_ipV6 && mSocket_ipV4.state() != QAbstractSocket::UnconnectedState) {
            mSocket_ipV4.blockSignals(true);
            mSocket_ipV4.disconnectFromHost();
            mSocket_ipV4.abort();
        }
    }

    if (mpTransport && transportInUse()) {
        mpTransport->close();
    }

    // Disconnect all signal connections to prevent callbacks during destruction
    disconnect();

    if (loadingReplay) {
        // If we are doing a replay we had better abort it so that if we are
        // NOT the "last profile standing" the replay system gets reset for
        // another profile to use:
        qDebug() << "cTelnet::~cTelnet() INFO - A replay was in progress on this profile but has been aborted.";
        // No message: the console is going away along with this profile.
        endReplay(QString());
    }

    if (!messageStack.empty()) {
#if defined(Q_OS_WINDOWS)
        // Windows does not seem to accept line-feeds in these strings:
        qWarning("cTelnet::~cTelnet() Instance being destroyed before it could display some messages,");
        qWarning("messages are:");
        qWarning("------------");
#else
        qWarning("cTelnet::~cTelnet() Instance being destroyed before it could display some messages,\nmessages are:\n------------");
#endif
        for (const auto& message : std::as_const(messageStack)) {
#if defined(Q_OS_WINDOWS)
            qWarning("%s", qPrintable(message));
            qWarning("------------");
#else
            qWarning("%s\n------------", qPrintable(message));
#endif
        }
    }
    if (mpComposer) {
        mpComposer->deleteLater();
    }

#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
    qDebug().noquote() << "cTelnet::~cTelnet() INFO - resetting mpSocket.";
#endif
    mpSocket = nullptr;
}

void cTelnet::cancelLoginTimers()
{
    if (mTimerLogin) {
        mTimerLogin->stop();
    }

    if (mTimerPass) {
        mTimerPass->stop();
    }

    // Something else has taken the login over - GMCP Char.Login does - so the auto-login has no
    // prompt left to answer and a password arriving later must not be typed into that session
    mAutoLoginPasswordOutstanding = false;
    mAutoLoginPasswordOutstandingSince.invalidate();
    setAutoLoginPending(false);
}

void cTelnet::setAutoLoginPending(const bool pending)
{
    mAutoLoginPending = pending;
    if (mpHost) {
        mpHost->recomputePasswordEntryWanted();
    }
}

bool cTelnet::autoLoginTimersRunning() const
{
    return (mTimerLogin && mTimerLogin->isActive()) || (mTimerPass && mTimerPass->isActive());
}

// This configures the encoding for all outgoing data and incoming OutOfBand data
// There is one more encoding for incoming InBand data, set in:
// the (void) TBuffer::encodingChanged(...) method and used in
// the (bool) TBuffer::processXXXSequence(...) methods {where XXX is "UTF8",
// "Big5" or "GB").
void cTelnet::encodingChanged(const QByteArray& requestedEncoding)
{
    // unicode carries information in form of single byte characters
    // and multiple byte character sequences.
    // the encoder and the decoder maintain translation state, i.e. they need to know the preceding
    // chars to make the correct decisions when translating into unicode and vice versa

    // If there is a match in mAcceptableEncodings with an "M_" prefix then we
    // need to add on that prefix:
    QByteArray encoding = mAcceptableEncodings.contains("M_" + requestedEncoding) ? "M_" + requestedEncoding : requestedEncoding;
    if (mEncoding != encoding) {
        mEncoding = encoding;
        mEncodingWarningIssued = false;
        mEncoderFailureNoticeIssued = false;

        if (!mEncoding.isEmpty() && mEncoding != "ASCII") {
            if (TEncodingHelper::isEncodingAvailable(encoding)) {
                qDebug().nospace() << "cTelnet::encodingChanged(" << encoding << ") INFO - Installing encoding for OOB protocols.";
            } else {
                qWarning().nospace() << "cTelnet::encodingChanged(" << encoding << ") WARNING - Unable to locate an encoding that can handle: " << mEncoding;
            }
        }
    }
}

#if !defined(QT_NO_SSL)
QSslCertificate cTelnet::getPeerCertificate()
{
    if (!mpSocket) {
        return mPeerCertificate;
    }
    return mpSocket->peerCertificate();
}

QList<QSslError> cTelnet::getSslErrors()
{
    if (!mpSocket) {
        return mSslErrors;
    }
    return mpSocket->sslHandshakeErrors();
}
#endif

std::optional<QAbstractSocket::SocketError> cTelnet::error() const
{
    if (!mpSocket) {
        return {};
    }

    return mpSocket->error();
}

QString cTelnet::errorString()
{
    if (!mpSocket) {
        return QString{};
    }
    return mpSocket->errorString();
}

// search for leading <LF> but skip leading ANSI control sequences
static void removeLeadingLineFeed(std::string& data)
{
    int j = 0;
    int s = data.size();

    while (j < s) {
        if (data[j] == 0x1B) {
            while (j < s) {
                if (data[j] == 'm') {
                    goto NEXT;
                }
                ++j;
            }
        }

        if (data[j] == '\n') {
            data.erase(j, 1);
            break;
        }
        break;
    NEXT:
        ++j;
    }
}

// Text not yet handed to TBuffer is in the encoding being replaced, and only
// TBuffer can drop a character the change leaves incomplete
void cTelnet::postHeldDataBeforeEncodingChange()
{
    if (mpTextAheadOfSubnegotiation && !mpTextAheadOfSubnegotiation->empty()) {
        std::string textAhead;
        textAhead.swap(*mpTextAheadOfSubnegotiation);
        // It may open a prompt, whose leading <LF> gotPrompt() can then no longer see
        if (mUSE_IRE_DRIVER_BUGFIX && mGA_Driver) {
            removeLeadingLineFeed(textAhead);
            mPromptStartPosted = true;
        }
        gotRest(textAhead);
    }
    if (!mMudData.empty()) {
        postData();
    }
}

// Its handler (a CHARSET request, or a script's for another protocol) can change
// the encoding, which has to post the text ahead of it in the same read first
void cTelnet::processSubnegotiation(const std::string& subnegotiation, std::string& textAhead)
{
    std::string* const outerTextAhead = std::exchange(mpTextAheadOfSubnegotiation, &textAhead);
    processTelnetCommand(subnegotiation);
    mpTextAheadOfSubnegotiation = outerTextAhead;
}

// newEncoding must be EITHER: one of the FIXED non-translatable values in
// cTelnet::csmAcceptableEncodings
// OR "ASCII"
// OR an empty string (which means the same as the ASCII).
// saveValue: if false do not bother to save the setting as a profile setting
// to the filesystem (because we have just read it from there!) otherwise, and
// by default, do save it:
QPair<bool, QString> cTelnet::setEncoding(const QByteArray& newEncoding, const bool saveValue)
{
    QByteArray reportedEncoding = newEncoding;
    bool updateNewEnviron = (mEncoding == "UTF-8" || newEncoding == "UTF-8");

    if (newEncoding.isEmpty() || newEncoding == "ASCII") {
        reportedEncoding = "ASCII";
        if (!mEncoding.isEmpty()) {
            postHeldDataBeforeEncodingChange();
            // This will disable transcoding on:
            // input in TBuffer::translateToPlainText(...)
            // incoming OOB in TLuaInterpreter::encodeBytes(...)
            // output in cTelnet::sendData(...)
            mEncoding.clear();
            if (saveValue) {
                mpHost->writeProfileData(qsl("encoding"), reportedEncoding);
            }
        }
    } else if (!(mAcceptableEncodings.contains(newEncoding) || mAcceptableEncodings.contains("M_" + newEncoding))) {
        // Not in list (even with a "M_" prefix that indicates the relevant
        // QTextCodec is actually one of our own TTextCodecs) - so reject it
        // Since we want to hide the implementation detail that some of the
        // encoding names could have a "M_"  prefix we will need to preprocess
        // the list of encodings.
        // Since the mAcceptableEncodings list is unchanging once it has been
        // populated we only need to do this once and can save the results for
        // reuse - in hindsight this is undoing part of:
        // TBuffer::getEncodingNames() !
        static QByteArrayList fixedUpEncodings;
        if (fixedUpEncodings.isEmpty()) {
            fixedUpEncodings = mAcceptableEncodings;
            QMutableByteArrayListIterator itEncoding(fixedUpEncodings);
            while (itEncoding.hasNext()) {
                auto checkEncoding{itEncoding.next()};
                if (checkEncoding.left(2) == "M_") {
                    itEncoding.setValue(checkEncoding.mid(2));
                }
            }
        }
        return qMakePair(false,
                         QLatin1String(R"(Encoding ")") % newEncoding % QLatin1String("\" does not exist;\nuse one of the following:\n\"ASCII\", \"") % QLatin1String(fixedUpEncodings.join(R"(", ")"))
                                 % QLatin1String(R"(".)"));
    } else if (mEncoding != newEncoding && ("M_" + mEncoding) != newEncoding) {
        postHeldDataBeforeEncodingChange();
        encodingChanged(newEncoding);

        if (saveValue) {
            mpHost->writeProfileData(qsl("encoding"), QLatin1String(mEncoding));
        }
    }

    sendInfoNewEnvironValue(qsl("CHARSET")); // Positioned here so we get ASCII updates too

    if (updateNewEnviron) {
        sendInfoNewEnvironValue(qsl("UTF-8"));
        sendInfoNewEnvironValue(qsl("MTTS"));
    }

    return qMakePair(true, QString());
}

void cTelnet::sendDiscordHello()
{
    if (!enableGMCP) {
        return;
    }

    std::string data;
    data = TN_IAC;
    data += TN_SB;
    data += OPT_GMCP;
    data += "External.Discord.Hello";
    data += TN_IAC;
    data += TN_SE;
    socketOutRaw(data);
}

void cTelnet::sendDiscordGet()
{
    if (!enableGMCP) {
        return;
    }

    std::string data;
    data = TN_IAC;
    data += TN_SB;
    data += OPT_GMCP;
    data += "External.Discord.Get";
    data += TN_IAC;
    data += TN_SE;
    socketOutRaw(data);
}

void cTelnet::sendGMCPSupportsAdd(const QString& package)
{
    if (!enableGMCP) {
        return;
    }

    std::string data;
    data = TN_IAC;
    data += TN_SB;
    data += OPT_GMCP;
    data += std::string(R"(Core.Supports.Add [ ")") + package.toStdString() + std::string(R"(" ])");
    data += TN_IAC;
    data += TN_SE;
    socketOutRaw(data);
}

void cTelnet::sendGMCPSupportsRemove(const QString& package)
{
    if (!enableGMCP) {
        return;
    }

    std::string data;
    data = TN_IAC;
    data += TN_SB;
    data += OPT_GMCP;
    data += std::string(R"(Core.Supports.Remove [ ")") + package.toStdString() + std::string(R"(" ])");
    data += TN_IAC;
    data += TN_SE;
    socketOutRaw(data);
}

// Stops waiting on the name lookup in progress, if there is one. Aborting does
// not always stop a result that is already on its way, so the id is cleared as
// well and slot_socketHostFound() drops anything that does not match it.
void cTelnet::abandonHostLookup()
{
    if (mHostLookupId != -1) {
        QHostInfo::abortHostLookup(mHostLookupId);
        mHostLookupId = -1;
    }
}

void cTelnet::abandonConnectionAttempt()
{
    abandonHostLookup();
    mLookingUpHost = false;
    mTimerFailedConnectionRetry->stop();
    mTimerConnectionUnanswered->stop();
    cancelLoginTimers();
    // Until the connection is made, and under TLS until it is encrypted, mpSocket is not yet the dialling socket
    if (mpSocket != &mSocket_ipV4 && mSocket_ipV4.state() != QAbstractSocket::UnconnectedState) {
        abortLosingSocket(&mSocket_ipV4);
    }
    if (mpSocket != &mSocket_ipV6 && mSocket_ipV6.state() != QAbstractSocket::UnconnectedState) {
        abortLosingSocket(&mSocket_ipV6);
    }
    if (mTransportState == TransportState::Dialling) {
        closeTransport();
    }
}

// cTelnet keeps its own copies of these two Host flags. connectIt() refreshes
// them per connection, so a profile opened offline - which never gets there -
// has to take them when it loads, or it parses telnet on the defaults rather
// than on what the profile saved.
void cTelnet::cacheHostSettings()
{
    if (!mpHost) {
        return;
    }

    mUSE_IRE_DRIVER_BUGFIX = mpHost->mUSE_IRE_DRIVER_BUGFIX;
    mFORCE_GA_OFF = mpHost->mFORCE_GA_OFF;
}

void cTelnet::connectIt(const QString& address, int port)
{
    // Every route to a dial comes here or to slot_socketHostFound(): the game would see a connection, perhaps a
    // login, that the pool's deletion then drops
    if (mpHost && mpHost->deletionPending()) {
        return;
    }
    // The tutorial's game runs inside Mudlet, so there is nothing to dial
    if (port == 0 && mpHost && mpHost->runsMudletTutorial()) {
        return;
    }
    if (mDisconnectionPending) {
        if (mDecompressionRecursionDepth > 0) {
            // A trigger on the last words of the connection that ended: tearing
            // it down from inside their read would reset the parse it is in
            QTimer::singleShot(10ms, this, [this, address, port]() {
                connectIt(address, port);
            });
            return;
        }
        // Finished as a reconnect on a live connection would end it, without the rest of what it sent
        mDisconnectionPending = false;
        finishDisconnection();
    }

    // For a socket the aborts below stop while it is still connecting, which
    // reports no disconnection to clear it
    mLookingUpHost = true;

    mTimerFailedConnectionRetry->stop();
    mTimerConnectionUnanswered->stop();
    // Cleared before the aborts below so that a socket erroring as it is torn
    // down cannot be counted against the attempt being started here:
    mPendingConnectionAttempts = 0;
    // Done before the aborts below so that their reports cannot meet a lookup
    // result for a server this one has already replaced.
    abandonHostLookup();

    if (mpHost) {
        cacheHostSettings();
        mCycleCountMTTS = 0;
        newEnvironVariablesSent.clear();
#if !defined(QT_NO_SSL)
        mSslErrors.clear();
        mPeerCertificate = QSslCertificate();
        mRefusedSslErrors.clear();
        mSslHandshakeFailed = false;
#endif

        if (mpHost->mUseProxy && !mpHost->mProxyAddress.isEmpty() && mpHost->mProxyPort != 0) {
            auto& proxy = mpHost->getConnectionProxy();
            mSocket_ipV4.setProxy(*proxy);
            mSocket_ipV6.setProxy(*proxy);
            mConnectViaProxy = true;
        } else {
            // Since we do not define a default proxy this is equivalent to
            // QNetworkProxy::NoProxy
            mSocket_ipV4.setProxy(QNetworkProxy::DefaultProxy);
            mSocket_ipV6.setProxy(QNetworkProxy::DefaultProxy);
            mConnectViaProxy = false;
        }
    }

    if (connectionUnderway()) {
        // Held so the profile outlives this: each abort reports the connection it ends, and a handler of that
        // may close the profile
        ++mReconnectsOnStack;
        mAbortedAttempt = mConnectAttempts;
        if (mSocket_ipV4.state() != QAbstractSocket::UnconnectedState) {
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
            qDebug().noquote().nospace() << "cTelnet::cTelnet::connectIt(" << address << ", " << port << ") INFO - IPv4 socket not disconnected, aborting exisiting connection.";
#endif
            mSocket_ipV4.abort();
        }
        if (mSocket_ipV6.state() != QAbstractSocket::UnconnectedState) {
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
            qDebug().noquote().nospace() << "cTelnet::cTelnet::connectIt(" << address << ", " << port << ") INFO - IPv6 socket not disconnected, aborting exisiting connection.";
#endif
            mSocket_ipV6.abort();
        }
        closeTransport();
        if (mDisconnectionPending && mDecompressionRecursionDepth == 0) {
            // Input still to be read held the report back; it is finished here, where the close check below covers
            // what its handlers do
            mDisconnectionPending = false;
            finishDisconnection();
        }
        --mReconnectsOnStack;
        if (!mpHost || mpHost->closeStarted() || mpHost->deletionPending()) {
            mLookingUpHost = false;
            return;
        }
        if (connectionUnderway()) {
            // abort() resets a socket at once, but a handler of its report may have dialled again: tried from the
            // event loop rather than by running one here
            QTimer::singleShot(0ms, this, [this, address, port]() {
                if (mpHost && !mpHost->closeStarted() && !mDisconnectRequested) {
                    connectIt(address, port);
                }
            });
            return;
        }
        // Afresh, as the reports of the aborts above may have changed what was set up for this attempt
        connectIt(address, port);
        return;
    }

    // After the aborts above, which report the connection they end: an attempt that never
    // connects must not be timed from one that did, which could set off an automatic reconnect
    mConnectionTimer.invalidate();
    // A Disconnect with no connection to end - offline, waiting to retry, or mid name lookup - is
    // never cleared by a disconnection, and would pass this attempt's failure off as the user's doing
    mDontReconnect = false;
    mDisconnectRequested = false;
    mTypedCommandNotSentReported = false;
    ++mConnectAttempts;

    // mpHost is a QPointer and can in principle be cleared if the Host is
    // destroyed mid-connect; slot authors must null-check before dereferencing.
    emit signal_connecting(mpHost);

    mHostUrl = address;
    mHostPort = port;
    mHostAddressChanged = false;
    if (mpTransport) {
        dialTransport();
        return;
    }
    const QString displayAddress = displayHostAddress();
    /*: %1 is the URL or an IP address (suitably wrapped if it is an IPv6 one)
 of the Game Server (or Proxy); %2 is the port number.*/
    TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                    << tr("Looking up the details of server: %1:%2 ...").arg(displayAddress, QString::number(port)).append(QChar::LineFeed)
            >> mpHost;
    // We can now use a compile-time slot for this as:
    // https://bugreports.qt.io/browse/QTBUG-67646 was (finally) fixed in
    // Qt 5.12.5:
    mHostLookupId = QHostInfo::lookupHost(address, this, &cTelnet::slot_socketHostFound);
    mTimerConnectionUnanswered->start(mConnectionUnansweredNoticeDelay);
}

void cTelnet::reconnect()
{
    // Guarded because this is also what the retry timer calls, and a Host on its way out has no
    // URL to be asked for:
    if (!mpHost || mpHost->isClosingDown()) {
        return;
    }

    // if we've opened the profile offline and wish to connect, the last
    // connection parameters aren't yet set
    if (mHostUrl.isEmpty() || mHostPort == 0 || mHostAddressChanged) {
        connectIt(mpHost->getUrl(), mpHost->getPort());
    } else {
        connectIt(mHostUrl, mHostPort);
    }
}

void cTelnet::disconnectIt()
{
    mDontReconnect = true;
    mDisconnectRequested = true;
    mLookingUpHost = false;
    mTimerFailedConnectionRetry->stop();
    mTimerConnectionUnanswered->stop();
    mFailedConnectionCount = 0;
    mTypedCommandNotSentReported = false;
    const bool lookingUpHost = mHostLookupId != -1 || mTransportState == TransportState::Dialling;
    // There is no socket yet while the name lookup is outstanding, so without
    // this a Disconnect during the lookup is followed by the connection being
    // made anyway when the result arrives.
    abandonHostLookup();
    if (mpSocket) {
        // This will write out any pending data before it disconnects...
        mpSocket->disconnectFromHost();
    }
    closeTransport();
    if (lookingUpHost) {
        emit signal_connectingCalledOff(mpHost);
    }
}

// Only called from terminateConnection() for a "secure" connection:
void cTelnet::abortConnection()
{
    // Clear the DNS-lookup flag here as well as in slot_socketDisconnected so
    // the tab's "Connecting" indicator is dropped immediately rather than
    // lingering until the (asynchronous) disconnect signal arrives.
    mLookingUpHost = false;
    mDontReconnect = true;
    mDisconnectRequested = true;
    mTimerFailedConnectionRetry->stop();
    mTimerConnectionUnanswered->stop();
    mFailedConnectionCount = 0;
    abandonHostLookup();
    if (mpSocket) {
        // One socket is probably active - and has signals connected - but will
        // close immediately, dropping any pending output:
        mpSocket->abort();
    } else {
        // Anything to do here?
    }
    closeTransport();
}

// The OS socket carrying the connection, or null. Through a proxy that is Qt's inner socket to the proxy, as the outer
// socket's descriptor is then none of ours: for SOCKS5 a counter naming whatever file this process has open under it.
static const QAbstractSocket* transportSocket(const QAbstractSocket& socket, const bool viaProxy)
{
    if (!viaProxy && tcpSocketConnectedTo(socket.socketDescriptor(), socket.peerAddress(), socket.peerPort())) {
        return &socket;
    }
    for (const auto* pInner : socket.findChildren<QTcpSocket*>()) {
        if (pInner->proxy().type() == QNetworkProxy::NoProxy && tcpSocketConnectedTo(pInner->socketDescriptor(), pInner->peerAddress(), pInner->peerPort())) {
            return pInner;
        }
    }
    return nullptr;
}

// Natively, as Qt cannot half-close a socket
static void stopSending(const qintptr socketDescriptor)
{
#if defined(Q_OS_WINDOWS)
    ::shutdown(static_cast<SOCKET>(socketDescriptor), SD_SEND);
#else
    ::shutdown(static_cast<int>(socketDescriptor), SHUT_WR);
#endif
}

// Bounded, as there may be no event loop turn before the socket goes
void cTelnet::readWhatIsLeft()
{
    for (int reads = 0; reads < 16 && mpSocket->state() == QAbstractSocket::ConnectedState && (mpSocket->bytesAvailable() > 0 || mpSocket->waitForReadyRead(0)); ++reads) {
        mpSocket->readAll();
    }
}

//The Host class wants us to end the connection (Profile is closing)
void cTelnet::terminateConnection(std::function<void()> ended)
{
#if !defined(QT_NO_SSL)
    if (mCurrent_sslTsl) {
        abortConnection();
        if (ended) {
            ended();
        }
        return;
    }
#endif
    // The reads below re-enter the socket's slots, which return early once the profile is closing down
    Q_ASSERT(!mpHost || mpHost->isClosingDown());
    // ConnectedState only: Qt reads nothing from a closing socket
    if (mpSocket && mpSocket->state() == QAbstractSocket::ConnectedState) {
        // What was sent last, as from sysExitEvent, waits for the event loop, which may not run again first
        mpSocket->flush();
        // Unread incoming data makes our close a reset, as does data the game sends after it, and a Windows
        // peer then discards what it has received but not read, the line just sent included
        if (ended && mpSocket->bytesToWrite() == 0) {
            if (const auto* pTransport = transportSocket(*mpSocket, mConnectViaProxy)) {
                // Qt's socket to a proxy may still hold what was sent, which a half-close would throw away
                if (pTransport->bytesToWrite() == 0) {
                    stopSending(pTransport->socketDescriptor());
                }
                readUntilTheGameCloses(std::move(ended));
                return;
            }
        }
        readWhatIsLeft();
    }
    disconnectIt();
    if (ended) {
        ended();
    }
}

// Bounded, as a game may never stop sending, nor close
void cTelnet::readUntilTheGameCloses(std::function<void()> ended)
{
    // Nothing reconnects meanwhile, as disconnectIt() will not have been called until this ends
    mDontReconnect = true;
    mDisconnectRequested = true;
    mTimerFailedConnectionRetry->stop();
    // The context of every connection below, so they go with it, or with this cTelnet
    auto* pDeadline = new QTimer(this);
    pDeadline->setSingleShot(true);
    auto finished = std::make_shared<bool>(false);
    auto finish = [this, pDeadline, finished, ended = std::move(ended)]() {
        if (std::exchange(*finished, true)) {
            return;
        }
        pDeadline->stop();
        pDeadline->deleteLater();
        if (mpSocket && mpSocket->state() == QAbstractSocket::ConnectedState) {
            readWhatIsLeft();
        }
        disconnectIt();
        ended();
    };
    connect(mpSocket, &QIODevice::readyRead, pDeadline, [this, pDeadline, finish]() {
        if (mpSocket) {
            mpSocket->readAll();
        }
        // Qt's Windows dispatcher serves socket notifiers ahead of timers, so a game that keeps sending holds the timeout off
        if (pDeadline->remainingTime() == 0) {
            finish();
        }
    });
    connect(mpSocket, &QAbstractSocket::stateChanged, pDeadline, [finish](const QAbstractSocket::SocketState state) {
        if (state != QAbstractSocket::ConnectedState) {
            finish();
        }
    });
    connect(pDeadline, &QTimer::timeout, pDeadline, finish);
    pDeadline->start(1s);
    // What arrived before the half-close, which no readyRead may announce again
    mpSocket->readAll();
}

// A connection attempt that never reaches the game - refused, unreachable, or timed out - leaves
// the socket in the unconnected state it started from, and QAbstractSocket::disconnected is only
// emitted for a socket that had connected. So this is the only notice such a failure ever gets.
void cTelnet::slot_socketError()
{
    if (!mpHost || mpHost->isClosingDown()) {
        return;
    }

    auto* pSocket = qobject_cast<QAbstractSocket*>(sender());
#if !defined(QT_NO_SSL)
    if (pSocket && !mpSocket && pSocket->error() == QAbstractSocket::SslHandshakeFailedError) {
        mSslHandshakeFailed = true;
    }
#endif
    if (!pSocket || mpSocket) {
        // A connection that was made and then lost: slot_socketDisconnected() reports that one
        return;
    }

    if (pSocket->state() != QAbstractSocket::UnconnectedState) {
        // The socket did reach the game and is only now on its way down - a secure connection
        // whose handshake failed, say - so the disconnection is still to be signalled and
        // reported. Every error that means the game was never reached arrives in the unconnected
        // state instead, which is what makes this a safe way to tell the two apart.
        return;
    }

    if (mPendingConnectionAttempts <= 0) {
        return;
    }
    if (mConnectErrorString.isEmpty() || pSocket->error() == QAbstractSocket::ConnectionRefusedError) {
        mConnectError = pSocket->error();
        mConnectErrorString = pSocket->errorString();
    }
    if (--mPendingConnectionAttempts > 0) {
        // With both an IPv4 and an IPv6 address to hand only the last one to fail ends the attempt
        return;
    }

    if (mDontReconnect) {
        // The user called this attempt off. Qt gives no way to stop a connection already being
        // made, so it runs to its end regardless, but its failure is not news to anybody.
        handleFailedConnection();
        return;
    }

    const QString displayAddress = displayHostAddress();
    if (mConnectViaProxy) {
        /*: %1 is the URL or the IP address (suitably wrapped if it is an IPv6 one) of the Game
 Server, %2 is the port number and %3 is the reason the connection could not be made,
 as reported by the operating system, e.g. "Connection refused". The connection that
 failed was the one to the proxy rather than to the game itself.*/
        postMessage(tr("[ ERROR ] - Unable to connect to %1:%2 via proxy - %3.\n"
                       "Check the proxy details entered in the profile preferences.")
                            .arg(displayAddress, QString::number(mHostPort), mConnectErrorString));
    } else {
        /*: %1 is the URL or the IP address (suitably wrapped if it is an IPv6 one) of the Game
 Server, %2 is the port number, %3 is the reason the connection could not be made,
 as reported by the operating system, e.g. "Connection refused", and %4 is a sentence
 suggesting what the player can do about it.*/
        postMessage(tr("[ ERROR ] - Unable to connect to %1:%2 - %3.\n%4").arg(displayAddress, QString::number(mHostPort), mConnectErrorString, connectionFailureAdvice(mConnectError)));
    }

    handleFailedConnection();
}

// Shared by every way a connection attempt can end without a connection, the player having
// already been told what went wrong. Nothing was negotiated and no socket was ever adopted, so
// all that is left of what slot_socketDisconnected() does is telling the rest of Mudlet and any
// scripts, and trying again for a profile that asked to reconnect automatically.
void cTelnet::handleFailedConnection()
{
    mPendingConnectionAttempts = 0;
    mTimerConnectionUnanswered->stop();
    ++mFailedConnectionCount;
    mTypedCommandNotSentReported = false;

    if (!mpHost || mpHost->isClosingDown()) {
        return;
    }

    emit signal_disconnected(mpHost);

    // Taken first, as a handler that reconnects clears it for its own attempt
    const bool calledOff = mDontReconnect;
    const quint64 attemptsBefore = mConnectAttempts;
    TEvent event{};
    event.mArgumentList.append(qsl("sysDisconnectionEvent"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mpHost->raiseEvent(event);

    const bool redialled = mConnectAttempts != attemptsBefore;
    const bool retry = mAutoReconnect && !calledOff && !mDontReconnect && !redialled;
    mDontReconnect = false;
    if (!retry) {
        return;
    }

    // Doubling for each failure in a row, because a game that is down tends to stay down for a
    // while and a fixed wait would spend the evening announcing that in the middle of whatever
    // else the player is reading:
    const std::chrono::milliseconds delay = std::min<std::chrono::milliseconds>(mFailedConnectionRetryDelay * (1 << std::min(mFailedConnectionCount - 1, 5)), FAILED_CONNECTION_RETRY_MAX_DELAY);
    //: %n is the number of seconds before Mudlet tries the connection again.
    postMessage(tr("[ INFO ]  - Trying again in %n second(s)...",
                   // Intentional comment to separate arguments
                   "",
                   static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(delay).count())));
    mTimerFailedConnectionRetry->start(delay);
}

void cTelnet::setTransport(TGameTransport* pTransport)
{
    if (mpTransport) {
        disconnect(mpTransport, nullptr, this, nullptr);
    }
    mpTransport = pTransport;
    if (!pTransport) {
        return;
    }
    connect(pTransport, &TGameTransport::connected, this, [this](const quint64 connection) {
        takeUpTransportReport(connection, [this]() {
            transportConnected();
        });
    });
    connect(pTransport, &TGameTransport::received, this, [this](const quint64 connection, const QByteArray& data) {
        takeUpTransportReport(connection, [this, data]() {
            transportReceived(data);
        });
    });
    connect(pTransport, &TGameTransport::closed, this, [this](const quint64 connection, const QString& reason) {
        takeUpTransportReport(connection, [this, reason]() {
            transportClosed(reason);
        });
    });
}

// From the event loop, as a socket's signals come: a report made from inside a write would otherwise land in the
// middle of whatever was writing. Checked then, as the profile may have closed the connection meanwhile.
void cTelnet::takeUpTransportReport(const quint64 connection, std::function<void()> report)
{
    QMetaObject::invokeMethod(
            this,
            [this, connection, report = std::move(report)]() {
                if (connection == mTransportConnection) {
                    report();
                }
            },
            Qt::QueuedConnection);
}

bool cTelnet::transportInUse() const
{
    return mTransportState == TransportState::Dialling || mTransportState == TransportState::Connected;
}

// Dialling or connected, by either a socket or the transport; what connectIt() has to end before it dials
bool cTelnet::connectionUnderway() const
{
    return mSocket_ipV4.state() != QAbstractSocket::UnconnectedState || mSocket_ipV6.state() != QAbstractSocket::UnconnectedState || transportInUse();
}

// In place of the name lookup and the dials it leads to, which are the application's to make
void cTelnet::dialTransport()
{
    mLookingUpHost = false;
    // Never claimed for a connection whose route Mudlet cannot see, so secure-only GMCP tokens are withheld from it
#if !defined(QT_NO_SSL)
    mCurrent_sslTsl = false;
#endif
    const bool tlsRequested = mpHost && (mpHost->mSslTsl || mpHost->mUseTlsThisSession);
    //: %1 is a URL for the Game Server; %2 is the port number.
    postMessage(tr("[ INFO ]  - Attempting an open connection to %1:%2 ...").arg(displayHostAddress(), QString::number(mHostPort)));
    if (tlsRequested) {
        //: Shown when a profile set to connect securely is connected by the application Mudlet runs inside, such as a web page, which alone knows whether its connection to the game is encrypted
        postMessage(tr("[ WARN ]  - This profile is set to connect securely, but the application running Mudlet makes this connection and Mudlet cannot tell whether it is encrypted, so treats it as "
                       "not secure."));
    }
    // Before the dial, as the transport may answer from inside it
    forgetTransportConnection();
    mTransportState = TransportState::Dialling;
    mpTransport->dial(mTransportConnection, mHostUrl, mHostPort, tlsRequested);
}

// A connection that was made is reported ended here and now, as a socket's disconnectFromHost() or abort() reports it
void cTelnet::closeTransport()
{
    if (!transportInUse()) {
        return;
    }
    const bool wasConnected = mTransportState == TransportState::Connected;
    forgetTransportConnection();
    mTransportState = wasConnected ? TransportState::Closed : TransportState::Idle;
    if (mpTransport) {
        mpTransport->close();
    }
    if (wasConnected) {
        slot_socketDisconnected();
    }
}

void cTelnet::forgetTransportConnection()
{
    // Process-wide, so an app's late report about a closed profile's connection cannot pass for the next profile's
    static quint64 lastConnection = 0;
    mTransportConnection = ++lastConnection;
    mTransportInput.clear();
    mTransportInputRead = 0;
    mTransportCloseReason.clear();
}

void cTelnet::transportConnected()
{
    if (mTransportState != TransportState::Dialling || !mpHost || mpHost->isClosingDown()) {
        return;
    }
    mTransportState = TransportState::Connected;
    noteConnectionMade();
    reset();
    //: Shown when the connection made by the application Mudlet runs inside, such as a web page, has reached the game
    postMessage(tr("[  OK  ]  - Connection made."));
    announceConnection();
}

void cTelnet::transportReceived(const QByteArray& data)
{
    if (mTransportState != TransportState::Connected) {
        return;
    }
    mTransportInput.append(data);
    slot_socketReadyToBeRead();
}

void cTelnet::transportClosed(const QString& reason)
{
    if (mTransportState == TransportState::Connected) {
        mTransportState = TransportState::Closed;
        mTransportCloseReason = reason;
        slot_socketDisconnected();
        return;
    }
    if (mTransportState != TransportState::Dialling) {
        return;
    }
    mTransportState = TransportState::Idle;
    if (!mpHost || mpHost->isClosingDown()) {
        return;
    }
    //: The reason given when the application Mudlet runs inside, such as a web page, could not reach the game and did not say why
    const QString why = reason.isEmpty() ? tr("no reason was given") : reason;
    /*: %1 is the URL or the IP address (suitably wrapped if it is an IPv6 one) of the Game
 Server, %2 is the port number and %3 is the reason the connection could not be made,
 as reported by the operating system, e.g. "Connection refused".*/
    postMessage(tr("[ ERROR ] - Unable to connect to %1:%2 - %3.\n"
                   "Check your internet connection and the details entered for the game server.")
                        .arg(displayHostAddress(), QString::number(mHostPort), why));
    handleFailedConnection();
}

void cTelnet::slot_send_login()
{
    if (!mpHost->getLogin().isEmpty()) {
        sendData(mpHost->getLogin());
        // So a password prompt after an Esc-dismissed name prompt gets its box
        mpHost->playerSentLineFromCommandLine();
    }
    const bool passwordStepArmed = mpHost->hasAutoLoginCredentials();
    if (passwordStepArmed) {
        mTimerPass->start(autoLoginDelay(qsl("autoLoginPasswordDelay"), AUTO_LOGIN_PASSWORD_DELAY_MS));
    } else {
        mpHost->reportUnreadableSavedPassword();
    }
    setAutoLoginPending(passwordStepArmed);
}

void cTelnet::slot_send_pass()
{
    // A masked prompt can still be given the keychain's own answer (see sendOutstandingAutoLoginPassword()),
    // and the file's copy may be older than that
    if (!mpHost->isRemoteEchoingActive() || mCharacterModeDetected) {
        mpHost->useEncryptedFilePasswordWhileKeychainIsSilent();
    }
    if (!mpHost->getPass().isEmpty()) {
        qDebug() << "Auto-login: Sending password (timer-based, independent of ECHO mode)";
        // Not a game command, so sendData() does not arm the timeout for this
        // line, and on a slow connection it goes out ahead of the prompt that
        // masks it - hence arming whether or not the game has masked anything
        // yet. A game that never masks costs nothing: the timeout returns
        // without doing anything.
        if (sendData(mpHost->getPass(), false)) {
            restartPasswordMaskTimeout();
            mpHost->autoLoginPasswordSent();
        } else {
            setAutoLoginPending(false);
        }
        return;
    }

    // The login step armed this one because a password was still on its way then (see
    // Host::hasAutoLoginCredentials()), and none has arrived since
    mAutoLoginPasswordOutstanding = true;
    mAutoLoginPasswordMaskWithdrawn = false;
    mAutoLoginPasswordOutstandingSince.start();
    // The box may open for the player; their first character cancels a late send
    setAutoLoginPending(false);
    qDebug() << "Auto-login: reached the password step with no password yet - holding the place for one that arrives later";
    // A lookup still out at the login step may have been refused since
    mpHost->reportUnreadableSavedPassword();
}

// A password that turned up after the auto-login had already passed the password step, which is
// what an unanswered keychain prompt produces. Typing it for the player is only safe while the
// game is provably still waiting for it: sent a moment too late it is echoed on screen in clear
// text and handed to the game as a command, so anything short of proof leaves it to the player.
void cTelnet::sendOutstandingAutoLoginPassword()
{
    if (!mAutoLoginPasswordOutstanding) {
        return;
    }
    // Spent either way: a password that is not safe to send now cannot become safe later, and one
    // that goes out must not go out a second time.
    mAutoLoginPasswordOutstanding = false;

    if (!mpHost || getConnectionState() != QAbstractSocket::ConnectedState) {
        qDebug() << "cTelnet::sendOutstandingAutoLoginPassword() - the connection is gone, so the late password is not sent";
        return;
    }

    if (mpHost->getPass().isEmpty()) {
        qDebug() << "cTelnet::sendOutstandingAutoLoginPassword() - called without a password, nothing to send";
        return;
    }

    const bool withinWindow = mAutoLoginPasswordOutstandingSince.isValid() && mAutoLoginPasswordOutstandingSince.elapsed() < AUTO_LOGIN_LATE_PASSWORD_WINDOW.count();
    // A server that masks input (its WILL ECHO not withdrawn) is the client's own record of a
    // password prompt still being open, and the only proof there is. A server that never
    // negotiates ECHO offers none: "it has printed nothing since" cannot tell a password prompt
    // from any other question it asked before the mark, so those games get the notice instead.
    // Nor does a mask the server has put up again: a WONT ECHO since the password step closed
    // the prompt that was open then, and whatever it is masking now is a different question.
    // A server already recognised as character-at-a-time keeps ECHO on for the whole session
    // and echoes what it is sent, so its mask is no prompt either. One merely suspected is not
    // held against the prompt: a line-mode game that masks its login prompt as well as its
    // password prompt looks exactly like one until a game command has gone out, and refusing
    // it would leave the player at a prompt the game is still holding open.
    const bool stillAtPrompt = mpHost->isRemoteEchoingActive() && !mAutoLoginPasswordMaskWithdrawn && !mCharacterModeDetected;
    if (!withinWindow || !stillAtPrompt) {
        qDebug() << "cTelnet::sendOutstandingAutoLoginPassword() - not sending the late password. Within the window:" << withinWindow << "masking:" << mpHost->isRemoteEchoingActive()
                 << "mask withdrawn since the password step:" << mAutoLoginPasswordMaskWithdrawn << "character-at-a-time detected:" << mCharacterModeDetected;
        //: Shown in the game window when a password fetched from the system keychain arrived after the automatic login had reached its password step, and Mudlet could not be sure the game was still asking for it
        postMessage(tr("[ INFO ]  - The saved password arrived too late for the automatic login, so it was not sent. Please type it in yourself."));
        return;
    }

    qDebug() << "Auto-login: sending the password that arrived after the password step";
    // Late or not, it is the auto-login password, so it starts the safety timeout as
    // slot_send_pass() does, against a game that never releases the mask after it
    if (sendData(mpHost->getPass(), false)) {
        restartPasswordMaskTimeout();
        mpHost->autoLoginPasswordSent();
    }
}

// Helper to disconnect signals and abort the socket that lost the connection race
#if defined(QT_NO_SSL)
void cTelnet::abortLosingSocket(QTcpSocket* losingSocket)
#else
void cTelnet::abortLosingSocket(QSslSocket* losingSocket)
#endif
{
    const QSignalBlocker blocker(losingSocket);
    disconnect(losingSocket, &QIODevice::readyRead, this, &cTelnet::slot_socketReadyToBeRead);
    disconnect(losingSocket, &QAbstractSocket::disconnected, this, &cTelnet::slot_socketDisconnected);
#if !defined(QT_NO_SSL)
    if (mCurrent_sslTsl) {
        disconnect(losingSocket, qOverload<const QList<QSslError>&>(&QSslSocket::sslErrors), this, &cTelnet::slot_socketSslError);
        disconnect(losingSocket, &QSslSocket::encrypted, this, &cTelnet::slot_socketConnected);
    } else {
#endif
        disconnect(losingSocket, &QAbstractSocket::connected, this, &cTelnet::slot_socketConnected);
#if !defined(QT_NO_SSL)
    }
#endif
    losingSocket->abort();
}

void cTelnet::slot_socketConnected()
{
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
    qDebug().noquote() << "cTelnet::slot_socketConnected() INFO - called.";
#endif
    // Check if Host is closing down or null/invalid
    if (!mpHost || mpHost->isClosingDown()) {
        qDebug() << "cTelnet::slot_socketConnected() - Aborting due to Host shutdown in progress or null Host";
        return;
    }

    noteConnectionMade();

    // Which socket is this? Once we know, set mpSocket to point at it and
    // disable the other one from doing anything more
    if (sender() == &mSocket_ipV6) {
        mpSocket = &mSocket_ipV6;
        abortLosingSocket(&mSocket_ipV4);
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
        qDebug().noquote() << "cTelnet::slot_socketConnected() INFO - mpSocket pointed at IPv6 socket.";
#endif
    } else if (sender() == &mSocket_ipV4) {
        mpSocket = &mSocket_ipV4;
        abortLosingSocket(&mSocket_ipV6);
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
        qDebug().noquote() << "cTelnet::slot_socketConnected() INFO - mpSocket pointed at IPv4 socket.";
#endif
    }

    mpSocket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
#if defined(Q_OS_WINDOWS)
    // Windows fixes a socket's receive buffer at 64 KB, so a burst of game text refills it every
    // 64 KB with a notifier round trip each time; other platforms size it themselves.
    mpSocket->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 1024 * 1024);
#endif
    // Leaves what the queued reads have not caught up with in the socket rather than in memory
    mpSocket->setReadBufferSize(1024 * 1024);
    reset();
    if (const auto* pTransport = transportSocket(*mpSocket, mConnectViaProxy)) {
        setKeepAlive(pTransport->socketDescriptor());
    } else {
        // Qt hands this on to its own connection to a proxy, but with the system's timings
        mpSocket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    }
    // A proxied connection's descriptor is not the game's, whether the proxy is the profile's or one set in the
    // system's settings
    mNetworkLatencyFromKernel =
            mKernelNetworkLatencyAllowed && !mConnectViaProxy && tcpSocketConnectedTo(mpSocket->socketDescriptor(), mpSocket->peerAddress(), mpSocket->peerPort()) && readKernelNetworkLatency();
    if (mNetworkLatencyFromKernel) {
        emit signal_networkLatencyKnown();
    }

#if !defined(QT_NO_SSL)
    if (mCurrent_sslTsl) {
        if (&mSocket_ipV6 == mpSocket) {
            postMessage(tr("[  OK  ]  - Secure connection made (IPv6)."));
        } else {
            postMessage(tr("[  OK  ]  - Secure connection made (IPv4)."));
        }
    } else {
        if (&mSocket_ipV6 == mpSocket) {
            postMessage(tr("[  OK  ]  - Open connection made (IPv6)."));
        } else {
            postMessage(tr("[  OK  ]  - Open connection made (IPv4)."));
        }
    }
#else
    if (&mSocket_ipV6 == mpSocket) {
        postMessage(tr("[  OK  ]  - Connection made (IPv6)."));
    } else {
        postMessage(tr("[  OK  ]  - Connection made (IPv4)."));
    }
#endif
    announceConnection();
}

void cTelnet::noteConnectionMade()
{
    mPendingConnectionAttempts = 0;
    mTimerConnectionUnanswered->stop();
    mFailedConnectionCount = 0;
    // A connection has been made, so whatever ended the last one is spent. Left standing from a
    // Disconnect pressed while there was nothing to disconnect, it would inhibit the automatic
    // reconnect after this connection ends and blame that ending on the user.
    mDontReconnect = false;
    mDisconnectRequested = false;
#if !defined(QT_NO_SSL)
    // The other address family's attempt may have failed its handshake first
    mSslHandshakeFailed = false;
#endif
}

void cTelnet::announceConnection()
{
    mTypedCommandNotSentReported = false;
    mpHost->mLuaInterpreter.call(qsl("onConnect"), QString());
    mConnectionTimer.start();
    if (savedLoginIsForThisGame()) {
        mTimerLogin->start(autoLoginDelay(qsl("autoLoginUsernameDelay"), AUTO_LOGIN_USERNAME_DELAY_MS));
        setAutoLoginPending(mpHost->hasAutoLoginCredentials());
    } else if (!mpHost->getLogin().isEmpty()) {
        //: Shown when a script or a link connects a profile to a different game than its own. %1 is the address of the profile's own game and %2 its port
        postMessage(tr("[ INFO ]  - Not logging in automatically, as this profile's login details are for %1:%2.").arg(mpHost->getUrl(), QString::number(mpHost->getPort())));
    }

    emit signal_connected(mpHost);

    TEvent event{};
    event.mArgumentList.append(qsl("sysConnectionEvent"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mpHost->raiseEvent(event);
}

void cTelnet::slot_socketDisconnected()
{
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
    qDebug().noquote() << "cTelnet::slot_socketDisconnected() INFO - called.";
#endif
#if !defined(QT_NO_SSL)
    // A failed handshake would fail the same way on the other address family's attempt to the same
    // game, which would then be reported as a second disconnection; a mere drop may be one path's fault
    if (!mpSocket && mSslHandshakeFailed && mPendingConnectionAttempts > 1) {
        abortLosingSocket(sender() == &mSocket_ipV4 ? &mSocket_ipV6 : &mSocket_ipV4);
    }
#endif
    mLookingUpHost = false;
    mPendingConnectionAttempts = 0;
    // Ahead of the shutdown check below, since the reset() that would otherwise
    // do it is past that return and a beat has no connection left to time
    abandonNetworkLatencyMeasurement();

    // Check if Host is closing down or null/invalid
    if (!mpHost || mpHost->isClosingDown()) {
        qDebug() << "cTelnet::slot_socketDisconnected() - Aborting due to Host shutdown in progress or null Host";
        return;
    }

    // The socket still holds what the game sent before it closed - often its
    // last words, such as a quit message - and no readyRead() will come for it.
    // Seen from a trigger's nested event loop, the rest of that trigger's read
    // is still to come, unless its reconnect() made the close.
    // Not after a Disconnect, when it is not wanted; an abort() leaves nothing.
    const bool triggersReadUnfinished = mDecompressionRecursionDepth > 0 && mReconnectsOnStack == 0;
    if (!mDisconnectRequested && !mDeferredReconnect && connectionAdopted() && (triggersReadUnfinished || !mDeferredInput.isEmpty() || unreadBytes() > 0)) {
        mDisconnectionPending = true;
        QMetaObject::invokeMethod(this, &cTelnet::drainBeforeDisconnection, Qt::QueuedConnection);
        return;
    }
    finishDisconnection();
}

// A read per event-loop turn, as readPendingSocketData() takes a burst, so a
// large one does not hold up every other profile and the display until it is in
void cTelnet::drainBeforeDisconnection()
{
    if (!mDisconnectionPending || !mpHost || mpHost->isClosingDown()) {
        return;
    }
    // A trigger is running a nested event loop: a read now would land in the
    // middle of the one it is part of
    if (mDecompressionRecursionDepth > 0) {
        QTimer::singleShot(10ms, this, &cTelnet::drainBeforeDisconnection);
        return;
    }
    if (!mDisconnectRequested && !mDeferredReconnect && connectionAdopted() && readSocketDataOnce()) {
        QMetaObject::invokeMethod(this, &cTelnet::drainBeforeDisconnection, Qt::QueuedConnection);
        return;
    }
    mDisconnectionPending = false;
    finishDisconnection();
}

void cTelnet::postDisconnectionMessage(const DisconnectionCause cause)
{
    switch (cause) {
    case DisconnectionCause::Requested:
        //: Shown when the connection to the game ended because the player (or one of their scripts) disconnected
        postMessage(tr("[ INFO ]  - Disconnected, as requested."));
        return;
    case DisconnectionCause::GameClosed:
        //: Shown when the game server closed the connection, e.g. after the player typed "quit"
        postMessage(tr("[ ALERT ] - Disconnected - the game closed the connection."));
        return;
    case DisconnectionCause::Unknown:
        //: Shown when the connection to the game ended and there is no reason to give for it
        postMessage(tr("[ ALERT ] - Disconnected from the game."));
        return;
    }
}

// QTime cannot hold 24 hours or more, so whole days are counted apart from it
QString cTelnet::connectionTimeText(const qint64 elapsedMs)
{
    constexpr qint64 msPerDay = 24 * 60 * 60 * 1000;
    const QString clock = QTime(0, 0)
                                  .addMSecs(static_cast<int>(elapsedMs % msPerDay))
                                  /*: This is the format to be used to show the profile connection time, it follows
 the rules of the "QDateTime::toString(...)" function and may need
 modification for some locales, e.g. France, Spain.*/
                                  .toString(tr("hh:mm:ss.zzz"));
    const qint64 days = elapsedMs / msPerDay;
    if (!days) {
        return clock;
    }
    //: Connection time of a day or more. %n is the number of whole days, %1 the rest of the time, in the "hh:mm:ss.zzz" connection time format
    return tr("%n day(s), %1", nullptr, static_cast<int>(days)).arg(clock);
}

void cTelnet::finishDisconnection()
{
    // Rechecked, as a trigger on the last words may have closed the profile
    if (!mpHost || mpHost->isClosingDown()) {
        return;
    }
    TEvent event{};
#if !defined(QT_NO_SSL)
    bool sslerr = false;
#endif
    // Taken before any trigger or handler below runs: one that reconnects starts a dial, which the transport's state
    // then shows instead of the connection that ended, and which invalidates the connection timer
    const bool adopted = connectionAdopted();
    const QString transportCloseReason = mTransportCloseReason;
    const auto timeOffset = mConnectionTimer.isValid() ? mConnectionTimer.elapsed() : 0;
    const quint64 attemptsBefore = mConnectAttempts;
    // The connection a reconnect is aborting, not one a handler dialled since
    const bool abortedByReconnect = reconnectOnStack() && mConnectAttempts == mAbortedAttempt;

    // A drain's deferred input was read before the connection closed, and no
    // later read will come to take it in
    while (!mDeferredInput.isEmpty() && connectionAdopted() && !mpHost->isClosingDown() && !mDeferredReconnect && readSocketDataOnce()) {
    }
    postData();
    // A line held back for server-wrap undoing is complete now that the
    // connection is gone - commit it, in trigger context as for any other
    // line from the game, before the disconnect messages:
    TConsoleModel& model = mpHost->mainConsoleModel();
    const bool wasInTriggerEngineMode = model.mTriggerEngineMode;
    model.mTriggerEngineMode = true;
    model.buffer.flushPendingServerWrapJoin();
    model.mTriggerEngineMode = wasInTriggerEngineMode;

    // Commit now; ~QSaveFile() would cancel the save and delete the temporary file:
    if (mRecordReplay) {
        const QString recordedFileName = replayRecordingFileName();
        if (stopReplayRecording()) {
            //: Message shown when a replay recording is saved because the connection to the game ended. %1 is the file name
            postMessage(tr("[ INFO ]  - Replay recording has been stopped and saved. File: %1").arg(recordedFileName));
        } else {
            //: Message shown when a replay recording could not be saved after the connection to the game ended. %1 is the reason
            postMessage(tr("[ WARN ]  - Replay recording has been stopped, but couldn't be saved: %1").arg(replayRecordingErrorString()));
        }
    }

    if (mpHost && mpHost->mpMedia) {
        mpHost->mpMedia->resetListenerFacing();
    }
    emit signal_disconnected(mpHost);

    // Double-check Host is still valid before raising event
    if (mpHost && !mpHost->isClosingDown()) {
        // A handler that reconnects clears this for its own attempt, but the end being reported was still the user's
        const bool calledOff = mDontReconnect;
        event.mArgumentList.append(qsl("sysDisconnectionEvent"));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mpHost->raiseEvent(event);
        if (calledOff) {
            mDontReconnect = true;
        }
    }

    const QString msg = tr("[ INFO ]  - Connection time: %1.").arg(connectionTimeText(timeOffset));
    inflateEnd(&mZstream);
    mNeedDecompression = false;
    reset();

    // Taken before a refused certificate sets it as well. A reconnect ending a connection was asked for too, and the
    // socket's error is still the one an earlier connection ended with
    const bool requested = mDontReconnect || abortedByReconnect;
    bool announced = false;
    if (!mpHost->isClosingDown()) {
#if !defined(QT_NO_SSL)
        if (mCurrent_sslTsl) {
            announced = true;
            // We were connecting/ed securely - getSslErrors() returns stored
            // errors from slot_socketSslError() when mpSocket is null (i.e.
            // when the SSL handshake failed):
            QList<QSslError> sslErrors = getSslErrors();
            // With no certificate to object to, the likeliest cause is a port that does not speak
            // TLS, though a server rejecting our TLS versions or ciphers looks the same
            const bool handshakeFailedBeforeCertificate = mSslHandshakeFailed && sslErrors.isEmpty();
            mSslHandshakeFailed = false;
            QSslCertificate cert = mpSocket ? mpSocket->peerCertificate() : getPeerCertificate();
            if (mpHost->mSslIgnoreExpired) {
                sslErrors.removeAll(QSslError(QSslError::CertificateExpired, cert));
            }

            if (mpHost->mSslIgnoreSelfSigned) {
                sslErrors.removeAll(QSslError(QSslError::SelfSignedCertificate, cert));
            }

            sslerr = !sslErrors.isEmpty() && !mpHost->mSslIgnoreAll;
            QStringList reasons;
            if (requested) {
                //: A reason why a secure connection to a game server ended, listed with the certificate errors that also ended it
                reasons.append(tr("User Disconnected"));
            } else if (handshakeFailedBeforeCertificate) {
                //: A reason why a connection to a game server ended: the secure (TLS) handshake failed before the game sent a certificate.
                reasons.append(tr("Secure handshake failed; this game may not support secure connections on this port, if so try turning the option off"));
            } else if (!sslerr && timeOffset >= 0 && timeOffset < 5000) {
                // With a certificate refused it was Mudlet, not the game, that ended the connection
                /*: A reason why a connection to a game server ended, could be
 one of several to be listed. This text used in two places,
 ensure the same text is used in both.*/
                reasons.append(tr("Connection/login attempt rejected by server"));
            }

            if (sslerr) {
                // We also have SSL/TLS errors that are not ones we are ignoring
                // so do not auto-reconnect:
                mDontReconnect = true;
                mRefusedSslErrors = sslErrors;

                for (const auto& error : std::as_const(sslErrors)) {
                    reasons.append(error.errorString());
                }
            }

            if (requested && reasons.count() == 1) {
                postDisconnectionMessage(DisconnectionCause::Requested);
            } else if (!reasons.isEmpty()) {
                /*: This message is used when we have been trying to connect or
 we were connected securely, but the connection has been lost.
 It is possible with a secure connection that there is MORE
 than one error message to show, but for English or other
 locales where the singular case (%n==1) is distinct it would
 be perfectly feasible to replace "for %n reason(s)" with
 "because" for that number (1) of errors - however the text
 should then be repeated in the corresponding situation for
 an "open" connection which is different in that it only ever
 has one "reason" to report.*/
                postMessage(tr("[ ALERT ] - Disconnected from the game, for %n reason(s):\n"
                               "%1",
                               // Intentional comment to separate arguments
                               "",
                               reasons.count())
                                    .arg(reasons.join(QChar::LineFeed)));
            } else {
                postDisconnectionMessage(DisconnectionCause::Unknown);
            }

        } else if (adopted) {
#else
        if (adopted) {
#endif
            announced = true;
            // We were not connecting securely
            QString reason;
            if (mpSocket && QAbstractSocket::SslHandshakeFailedError == mpSocket->error()) {
                //: A reason why a connection to a game server ended.
                reason = tr("Secure connections not supported by this game on this port; try turning the option off");
            } else if (!mpSocket && !transportCloseReason.isEmpty()) {
                // Unlike a socket's error string, which says little of an early close, the app's reason says what
                // happened, such as its own fault or its gateway failing to reach the game
                reason = transportCloseReason;
            } else if (timeOffset >= 0 && timeOffset < 5000) {
                /*: A reason why a connection to a game server ended, could be
 one of several to be listed. This text used in two places,
 ensure the same text is used in both.*/
                reason = tr("Connection/login attempt rejected by server");
            } else if (mpSocket) {
                reason = mpSocket->errorString();
            }

            if (requested) {
                postDisconnectionMessage(DisconnectionCause::Requested);
            } else if (mpSocket && mpSocket->error() == QAbstractSocket::RemoteHostClosedError && reason == mpSocket->errorString()) {
                postDisconnectionMessage(DisconnectionCause::GameClosed);
            } else if (reason.isEmpty()) {
                postDisconnectionMessage(DisconnectionCause::Unknown);
            } else {
                /*: This message is used when we have been trying to connect or
 we were connected in an open, insecure manner, but the
 connection has been lost. Unlike the secure connection case
 there is only one error message to show; it would be
 desirable to use the same text for this message as the "one
 reason" (%n==1) situation for locales such as English (with
 a distinct form for the singular) use for the secure type
 of connection.*/
                postMessage(tr("[ ALERT ] - Disconnected from the game, for reason:\n"
                               "%1")
                                    .arg(reason));
            }
        }
    }

    // Always display the connection time:
    postMessage(msg);

    const bool redialled = mConnectAttempts != attemptsBefore;
    const bool reconnecting = mRedialFollows || reconnectOnStack() || redialled || (mAutoReconnect && !mDontReconnect && timeOffset >= 5000);
    if (announced && !reconnecting && !mpHost->isClosingDown()) {
        if (const QString hint = TAppFrontend::instance()->reconnectHint(); !hint.isEmpty()) {
            //: Shown after the connection to the game has ended; %1 is a sentence saying how to connect again, e.g. "Use Games ▸ Reconnect (Alt+R) to connect."
            postMessage(tr("[ INFO ]  - %1").arg(hint));
        }
    }

#if !defined(QT_NO_SSL)
    if (sslerr) {
        // Got a secure connection error that should be shown in the preferences
        // of the profile that raised it, not whichever profile is active
        TAppFrontend::instance()->showOptionsDialog(qsl("tab_connection"), mpHost);
    }
#endif

    // Reset the pointer to the "active" socket, ready for the next connection
    // attempt:
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
    qDebug().noquote() << "cTelnet::slot_socketDisconnected() INFO - resetting mpSocket.";
#endif
    mpSocket = nullptr;
    if (mTransportState == TransportState::Closed) {
        mTransportState = TransportState::Idle;
    }

    // And if the conditions are right start the reconnection attempt straight
    // away, unless a trigger or handler already has - dialling again would abandon its attempt:
    if (mAutoReconnect && !mDontReconnect && !redialled && timeOffset >= 5000) {
        if (mHostAddressChanged && mpHost) {
            connectIt(mpHost->getUrl(), mpHost->getPort());
        } else {
            connectIt(mHostUrl, mHostPort);
        }
    }
    mDontReconnect = false;
    mDisconnectRequested = false;
}

#if !defined(QT_NO_SSL)
// This can/is raised on a socket that we have not received a prior
// QSslSocket::encrypted() signal from (which is wired to our
// "slot_socketConnected()" slot).
void cTelnet::slot_socketSslError(const QList<QSslError>& errors)
{
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
    qDebug().noquote() << "cTelnet::slot_socketSslError(const QList<QSslError>&) INFO - called.";
#endif
    // Check if Host is closing down or null/invalid:
    if (!mpHost || mpHost->isClosingDown()) {
        return;
    }

    // Store the errors so slot_socketDisconnected() can report them even if
    // mpSocket was never assigned (SSL handshake failed before encrypted()):
    mSslErrors = errors;

    // We can't use mpSocket as it likely has not got set to one of the
    // actual sockets yet!
    const auto pSocket = qobject_cast<QSslSocket*>(sender());
    QSslCertificate cert = pSocket->peerCertificate();
    mPeerCertificate = cert;
    QList<QSslError> ignoreErrorList;

    if (mpHost->mSslIgnoreExpired) {
        ignoreErrorList << QSslError(QSslError::CertificateExpired, cert);
    }
    if (mpHost->mSslIgnoreSelfSigned) {
        ignoreErrorList << QSslError(QSslError::SelfSignedCertificate, cert);
    }

    if (mpHost->mSslIgnoreAll) {
        pSocket->ignoreSslErrors(errors);
    } else {
        pSocket->ignoreSslErrors(ignoreErrorList);
    }
}
#endif

// We now need to examing hostInfo to see whether it has IPv4 or IPv6 or both
// types of address - so we know which socket (or both) to try to connect.
void cTelnet::slot_socketHostFound(QHostInfo hostInfo)
{
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
    qDebug().noquote() << "cTelnet::slot_socketHostFound(QHostInfo) INFO - called.";
#endif
    // A result for a connect that has been replaced or called off: its address
    // belongs with a port that has already been overwritten, so acting on it
    // would dial the old host on the new port and leave the wanted connection
    // unmade. mLookingUpHost is deliberately left alone - the lookup that is
    // being waited on is still outstanding.
    if (hostInfo.lookupId() != mHostLookupId) {
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
        qDebug().noquote().nospace() << "cTelnet::slot_socketHostFound(QHostInfo) INFO - ignoring the result of lookup " << hostInfo.lookupId() << " for \"" << hostInfo.hostName()
                                     << "\", waiting on lookup " << mHostLookupId << ".";
#endif
        return;
    }
    mHostLookupId = -1;
    mLookingUpHost = false;
    if (!mpHost || mpHost->isClosingDown() || mpHost->deletionPending()) {
        return;
    }
    QStringList addressList_ipV4;
    QStringList addressList_ipV6;
    for (const QHostAddress& address : hostInfo.addresses()) {
        // Handle (or not) some special cases:
        if (QHostAddress::Null == address || QHostAddress::Broadcast == address || QHostAddress::Any == address || QHostAddress::AnyIPv4 == address || QHostAddress::AnyIPv6 == address) {
            continue;
        }

        if (QHostAddress::LocalHostIPv6 == address) {
            addressList_ipV6.append(qsl("::1"));
            continue;
        }

        if (QHostAddress::LocalHost == address) {
            addressList_ipV4.append(qsl("127.0.0.1"));
            continue;
        }

        switch (address.protocol()) {
        case QAbstractSocket::IPv4Protocol:
            addressList_ipV4.append(address.toString());
            break;
        case QAbstractSocket::IPv6Protocol:
            addressList_ipV6.append(address.toString());
            break;
        case QAbstractSocket::AnyIPProtocol:
            [[fallthrough]];
        case QAbstractSocket::UnknownNetworkLayerProtocol: {
        } // No-op
        }
    }

    bool hasIPv4_address = (addressList_ipV4.count());
    bool hasIPv6_address = (addressList_ipV6.count());

    const bool onlyLocalhost = (addressList_ipV4.isEmpty() || addressList_ipV4 == QStringList{qsl("127.0.0.1")}) && (addressList_ipV6.isEmpty() || addressList_ipV6 == QStringList{qsl("::1")});
    if (onlyLocalhost && hasIPv4_address && hasIPv6_address) {
        hasIPv6_address = false;
    }

    if (!(hasIPv4_address || hasIPv6_address)) {
        /*: This text is used in the (expected) case when the user has provided
 a URL for the Game Server rather than (unusually) an IP address.
 After a DNS lookup however, we have NOT found any IP addresses which
 means that we cannot proceed further to connect to the Game server.*/
        TDebug(QColorConstants::Red, QColorConstants::White, TDebug::Category::Network) << tr("Host name lookup Failure! A connection cannot be established.\n"
                                                                                              "The server name is not correct, or your nameservers are not\n"
                                                                                              "working properly.\n")
                >> mpHost;
        if (hostInfo.error() == QHostInfo::HostNotFound && !mConnectViaProxy) {
            //: %1 is the URL of the Game Server, for which the name lookup found nothing
            postMessage(tr("[ ERROR ] - Unable to connect to \"%1\" - no server by that name could be found.\n"
                           "Check the spelling of the server address, and that you are connected to the internet.")
                                .arg(mHostUrl));
        } else {
            //: %1 is the URL of the Game Server
            postMessage(tr("[ ERROR ] - Unable to connect to \"%1\".\n"
                           "Check your internet connection and the details entered for the game server.")
                                .arg(mHostUrl));
        }
        handleFailedConnection();
        return;
    }

    // One connection attempt is started below per address family found, and only the failure of
    // the last of them to fail is a failure to connect - see slot_socketError():
    mPendingConnectionAttempts = (hasIPv4_address ? 1 : 0) + (hasIPv6_address ? 1 : 0);
    mConnectError = QAbstractSocket::UnknownSocketError;
    mConnectErrorString.clear();

    // Report found IP addresses:
    QStringList addressesToReport;
    for (const auto& address : std::as_const(addressList_ipV6)) {
        /*: Used to add an IPv6 address line to the list displayed during
 connecting to a Host. Some, e.g. Far Eastern locales may require a
 different text here if they do not use spaces, or need "wide" '(' ')'s*/
        addressesToReport << tr("%1 (IPv6)").arg(address);
    }
    for (const auto& address : std::as_const(addressList_ipV4)) {
        /*: Used to add an IPv4 address line to the list displayed during
 connecting to a Host. Some, e.g. Far Eastern locales may require a
 different text here if they do not use spaces, or "wide" '('...')'*/
        addressesToReport << tr("%1 (IPv4)").arg(address);
    }
    if (addressesToReport.count() > 1) {
        std::sort(addressesToReport.begin(), addressesToReport.end());
    }
    bool usingRawIPAddress = false;
    if (isRawIPv4Address(mHostUrl) || isRawIPv6Address(mHostUrl)) {
        // We've been given a raw IP address - so instead of repeating it show
        // what the reverse lookup gave us - but if it is the same thing then
        // there isn't much we can say - we also need to remember it so we
        // can use it rather than what ever the reverse lookup gave us:
        usingRawIPAddress = true;

        if (!mHostUrl.compare(hostInfo.hostName())) {
            /*: This text is used when the user has provided a raw IP address
 for the Game Server rather than a URL. In this case we try to
 perform a "reverse-lookup" to see if we can identify the URL that
 matches it - but nothing useful was found and we've got the original
 address back.*/
            TDebug(QColorConstants::Svg::orange, QColorConstants::White, TDebug::Category::Network) << tr("A host name could not be found for the given IP address.").append(QChar::LineFeed) >> mpHost;
        } else {
            /*: This text is used when the user has provided a raw IP address
 for the Game Server rather than a URL. In this case we try to
 perform a "reverse-lookup" to see if we can identify the URL that
 matches it - and this is used when we have something (%1) to
 show.*/
            TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network) << tr("A host name for the IP address has been found.\n"
                                                                                                   "It is: \"%1\"\n")
                                                                                                        .arg(hostInfo.hostName())
                    >> mpHost;
        }
    } else {
        /*: This text is used in the (expected) case when the user has provided
 a URL (%1) for the Game Server rather than (unusually) an IP address.
 After a DNS lookup we have found at least one but possibly more (%n)
 IP addresses, which will be listed (one per line) immediately
 afterwards.*/
        TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network) << tr("The %n IP address(es) of %1 has/have been found. It/They are:",
                                                                                               // Intentional comment to separate arguments
                                                                                               "",
                                                                                               addressesToReport.count())
                                                                                                    .arg(hostInfo.hostName())
                                                                                                    .append(QChar::LineFeed)
                >> mpHost;
        TDebug(QColorConstants::Green, QColorConstants::White, TDebug::Category::Network) << addressesToReport.join(QChar::LineFeed).prepend(TDebug::csmContinue).append(QChar::LineFeed) >> mpHost;
    }

#if !defined(QT_NO_SSL)
    /* This is the only point where we sample the state of the "use secure
     * connection" setting - so that if it gets changed whilst connected
     * (currently it can be done in the "Profile preferences") it doesn't modify
     * the execution of code in this class until it is safe to do so:
     */
    mCurrent_sslTsl = mpHost->mSslTsl || mpHost->mUseTlsThisSession;
    if (mCurrent_sslTsl) {
        // Left wired by an earlier open connection, the TCP connect would count as the secure
        // connection being made, well before its handshake has had the chance to fail
        disconnect(&mSocket_ipV4, &QAbstractSocket::connected, this, &cTelnet::slot_socketConnected);
        disconnect(&mSocket_ipV6, &QAbstractSocket::connected, this, &cTelnet::slot_socketConnected);
        if (hasIPv4_address && hasIPv6_address) {
            /* Got both types of IP address so do the happy eyeballs stuff.
             * Use Qt::UniqueConnection so that duplicate ones are not made
             * if/when this code is re-run:
             */
            connect(&mSocket_ipV6, &QSslSocket::encrypted, this, &cTelnet::slot_socketConnected, Qt::UniqueConnection);
            connect(&mSocket_ipV4, &QSslSocket::encrypted, this, &cTelnet::slot_socketConnected, Qt::UniqueConnection);
            connect(&mSocket_ipV6, qOverload<const QList<QSslError>&>(&QSslSocket::sslErrors), this, &cTelnet::slot_socketSslError, Qt::UniqueConnection);
            connect(&mSocket_ipV4, qOverload<const QList<QSslError>&>(&QSslSocket::sslErrors), this, &cTelnet::slot_socketSslError, Qt::UniqueConnection);
            connect(&mSocket_ipV6, &QAbstractSocket::disconnected, this, &cTelnet::slot_socketDisconnected, Qt::UniqueConnection);
            connect(&mSocket_ipV4, &QAbstractSocket::disconnected, this, &cTelnet::slot_socketDisconnected, Qt::UniqueConnection);
            connect(&mSocket_ipV6, &QIODevice::readyRead, this, &cTelnet::slot_socketReadyToBeRead, Qt::UniqueConnection);
            connect(&mSocket_ipV4, &QIODevice::readyRead, this, &cTelnet::slot_socketReadyToBeRead, Qt::UniqueConnection);

            if (mConnectViaProxy) {
                /*: Happy-Eyeballs (both IPv4 and IPv6 addresses available)
 case. %1 is the URL for the server and %2 is the port number
 (on BOTH addresses) for the connection.*/
                TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                << tr("Trying secure (IPv4 and IPv6) connections to proxy %1:%2 ...").arg(hostInfo.hostName(), QString::number(mHostPort)).append(QChar::LineFeed)
                        >> mpHost;
                /*: We don't need to worry about %1 being a raw IPv6 address here
 as we prohibit IP addresses for secure connections so it is
 a URL; %2 is the port number.*/
                postMessage(tr("[ INFO ]  - Attempting a secure connection to %1:%2 via proxy...").arg(hostInfo.hostName(), QString::number(mHostPort)));
            } else {
                /*: Happy-Eyeballs (both IPv4 and IPv6 addresses available)
 case. %1 is the URL for the Server and %2 is the port number
 (on BOTH addresses) for the connection.*/
                TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                << tr("Trying secure (IPv4 and IPv6) connections to %1:%2 ...").arg(hostInfo.hostName(), QString::number(mHostPort)).append(QChar::LineFeed)
                        >> mpHost;
                /*: We don't need to worry about %1 being a raw IPv6 address here
 as we prohibit IP addresses for secure connections so it is
 a URL; %2 is the port number.*/
                postMessage(tr("[ INFO ]  - Attempting a secure connection to %1:%2 ...").arg(hostInfo.hostName(), QString::number(mHostPort)));
            }

            mSocket_ipV6.connectToHostEncrypted(hostInfo.hostName(), mHostPort, QIODevice::ReadWrite, QAbstractSocket::IPv6Protocol);
            mSocket_ipV4.connectToHostEncrypted(hostInfo.hostName(), mHostPort, QIODevice::ReadWrite, QAbstractSocket::IPv4Protocol);
        } else {
            // One, but, only one, of these will be true:
            if (hasIPv6_address) {
                connect(&mSocket_ipV6, &QSslSocket::encrypted, this, &cTelnet::slot_socketConnected, Qt::UniqueConnection);
                connect(&mSocket_ipV6, qOverload<const QList<QSslError>&>(&QSslSocket::sslErrors), this, &cTelnet::slot_socketSslError, Qt::UniqueConnection);
                connect(&mSocket_ipV6, &QAbstractSocket::disconnected, this, &cTelnet::slot_socketDisconnected, Qt::UniqueConnection);
                connect(&mSocket_ipV6, &QIODevice::readyRead, this, &cTelnet::slot_socketReadyToBeRead, Qt::UniqueConnection);

                if (mConnectViaProxy) {
                    /*: %1 is the URL for the Server and %2 is the port number
 for the connection.*/
                    TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                    << tr("Trying secure (IPv6) connection to %1:%2 via proxy...").arg(hostInfo.hostName(), QString::number(mHostPort)).append(QChar::LineFeed)
                            >> mpHost;
                    /*: We don't need to worry about %1 being a raw IPv6 address here
 as we prohibit IP addresses for secure connections so it is
 a URL; %2 is the port number.*/
                    postMessage(tr("[ INFO ]  - Attempting a secure connection to %1:%2 via proxy...").arg(hostInfo.hostName(), QString::number(mHostPort)));
                } else {
                    /*: %1 is the URL for the Server and %2 is the port number
 for the connection.*/
                    TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                    << tr("Trying secure (IPv4 and IPv6) connections to %1:%2 ...").arg(hostInfo.hostName(), QString::number(mHostPort)).append(QChar::LineFeed)
                            >> mpHost;
                    /*: We don't need to worry about %1 being a raw IPv6 address here
 as we prohibit IP addresses for secure connections so it is
 a URL; %2 is the port number.*/
                    postMessage(tr("[ INFO ]  - Attempting a secure connection to %1:%2 ...").arg(hostInfo.hostName(), QString::number(mHostPort)));
                }
                mSocket_ipV6.connectToHostEncrypted(hostInfo.hostName(), mHostPort, QIODevice::ReadWrite, QAbstractSocket::IPv6Protocol);
            }
            if (hasIPv4_address) {
                connect(&mSocket_ipV4, &QSslSocket::encrypted, this, &cTelnet::slot_socketConnected, Qt::UniqueConnection);
                connect(&mSocket_ipV4, qOverload<const QList<QSslError>&>(&QSslSocket::sslErrors), this, &cTelnet::slot_socketSslError, Qt::UniqueConnection);
                connect(&mSocket_ipV4, &QAbstractSocket::disconnected, this, &cTelnet::slot_socketDisconnected, Qt::UniqueConnection);
                connect(&mSocket_ipV4, &QIODevice::readyRead, this, &cTelnet::slot_socketReadyToBeRead, Qt::UniqueConnection);

                if (mConnectViaProxy) {
                    /*: %1 is the URL for the Server and %2 is the port number
 for the connection.*/
                    TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                    << tr("Trying secure (IPv4) connection to %1:%2 via proxy...").arg(hostInfo.hostName(), QString::number(mHostPort)).append(QChar::LineFeed)
                            >> mpHost;
                    //: %1 is a URL for the Game Server; %2 is the port number.
                    postMessage(tr("[ INFO ]  - Attempting a secure connection to %1:%2 via proxy...").arg(hostInfo.hostName(), QString::number(mHostPort)));
                } else {
                    /*: %1 is the URL for the Server and %2 is the port number
 for the connection.*/
                    TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                    << tr("Trying secure (IPv4) connection to %1:%2 ...").arg(hostInfo.hostName(), QString::number(mHostPort)).append(QChar::LineFeed)
                            >> mpHost;
                    //: %1 is a URL for the Game Server; %2 is the port number.
                    postMessage(tr("[ INFO ]  - Attempting a secure connection to %1:%2 ...").arg(hostInfo.hostName(), QString::number(mHostPort)));
                }
                mSocket_ipV4.connectToHostEncrypted(hostInfo.hostName(), mHostPort, QIODevice::ReadWrite, QAbstractSocket::IPv4Protocol);
            }
        }

    } else {
#endif
        if (hasIPv4_address && hasIPv6_address) {
            connect(&mSocket_ipV6, &QAbstractSocket::connected, this, &cTelnet::slot_socketConnected, Qt::UniqueConnection);
            connect(&mSocket_ipV4, &QAbstractSocket::connected, this, &cTelnet::slot_socketConnected, Qt::UniqueConnection);
            connect(&mSocket_ipV6, &QAbstractSocket::disconnected, this, &cTelnet::slot_socketDisconnected, Qt::UniqueConnection);
            connect(&mSocket_ipV4, &QAbstractSocket::disconnected, this, &cTelnet::slot_socketDisconnected, Qt::UniqueConnection);
            connect(&mSocket_ipV6, &QIODevice::readyRead, this, &cTelnet::slot_socketReadyToBeRead, Qt::UniqueConnection);
            connect(&mSocket_ipV4, &QIODevice::readyRead, this, &cTelnet::slot_socketReadyToBeRead, Qt::UniqueConnection);

            if (mConnectViaProxy) {
                /*: Happy-Eyeballs (both IPv4 and IPv6 addresses available)
 case. %1 is the URL for the proxy and %2 is the port number
 (on BOTH addresses) for the connection.*/
                TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                << tr("Trying open (IPv4 and IPv6) connections to %1:%2 via proxy...").arg(hostInfo.hostName(), QString::number(mHostPort)).append(QChar::LineFeed)
                        >> mpHost;
                //: %1 is a URL for the Game Server; %2 is the port number.
                postMessage(tr("[ INFO ]  - Attempting an open connection to %1:%2 via proxy...").arg(hostInfo.hostName(), QString::number(mHostPort)));
            } else {
                /*: Happy-Eyeballs (both IPv4 and IPv6 addresses available)
 case. %1 is the URL for the Server and %2 is the port number
 (on BOTH addresses) for the connection.*/
                TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                << tr("Trying open (IPv4 and IPv6) connections to %1:%2 ...").arg(hostInfo.hostName(), QString::number(mHostPort)).append(QChar::LineFeed)
                        >> mpHost;
                //: %1 is a URL for the Game Server; %2 is the port number.
                postMessage(tr("[ INFO ]  - Attempting an open connection to %1:%2 ...").arg(hostInfo.hostName(), QString::number(mHostPort)));
            }

            mSocket_ipV6.connectToHost(hostInfo.hostName(), mHostPort, QIODevice::ReadWrite, QAbstractSocket::IPv6Protocol);
            mSocket_ipV4.connectToHost(hostInfo.hostName(), mHostPort, QIODevice::ReadWrite, QAbstractSocket::IPv4Protocol);

        } else {
            const QString connectToText = usingRawIPAddress ? mHostUrl : hostInfo.hostName();
            if (hasIPv6_address) {
                connect(&mSocket_ipV6, &QAbstractSocket::connected, this, &cTelnet::slot_socketConnected, Qt::UniqueConnection);
                connect(&mSocket_ipV6, &QAbstractSocket::disconnected, this, &cTelnet::slot_socketDisconnected, Qt::UniqueConnection);
                connect(&mSocket_ipV6, &QIODevice::readyRead, this, &cTelnet::slot_socketReadyToBeRead, Qt::UniqueConnection);

                const QString displayAddress = usingRawIPAddress ? tr("[%1]").arg(mHostUrl) : hostInfo.hostName();
                if (mConnectViaProxy) {
                    /*: %1 is the URL or IPv6 address (suitably wrapped) for the
 Game Server and %2 is the port number for the connection.*/
                    TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                    << tr("Trying open (IPv6) connection to %1:%2 via proxy...").arg(displayAddress, QString::number(mHostPort)).append(QChar::LineFeed)
                            >> mpHost;
                    /*: %1 is the URL or IPv6 address (suitably wrapped) for the
 Game Server and %2 is the port number.*/
                    postMessage(tr("[ INFO ]  - Attempting an open connection to %1:%2 via proxy...").arg(displayAddress, QString::number(mHostPort)));
                } else {
                    /*: %1 is the URL or IPv6 address (suitably wrapped) for the
 Game Server and %2 is the port number for the connection.*/
                    TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                    << tr("Trying open (IPv6) connection to %1:%2 ...").arg(displayAddress, QString::number(mHostPort)).append(QChar::LineFeed)
                            >> mpHost;
                    /*: %1 is the URL or IPv6 address (suitably wrapped) for the
 Game Server and %2 is the port number for the connection.*/
                    postMessage(tr("[ INFO ]  - Attempting an open connection to %1:%2 ...").arg(displayAddress, QString::number(mHostPort)));
                }

                mSocket_ipV6.connectToHost(connectToText, mHostPort, QIODevice::ReadWrite, QAbstractSocket::IPv6Protocol);
            }
            if (hasIPv4_address) {
                connect(&mSocket_ipV4, &QAbstractSocket::connected, this, &cTelnet::slot_socketConnected, Qt::UniqueConnection);
                connect(&mSocket_ipV4, &QAbstractSocket::disconnected, this, &cTelnet::slot_socketDisconnected, Qt::UniqueConnection);
                connect(&mSocket_ipV4, &QIODevice::readyRead, this, &cTelnet::slot_socketReadyToBeRead, Qt::UniqueConnection);

                const QString displayAddress = usingRawIPAddress ? mHostUrl : hostInfo.hostName();
                if (mConnectViaProxy) {
                    /*: %1 is the URL or IPv4 address for the Game Server and %2
 is the port number for the connection.*/
                    TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                    << tr("Trying open (IPv4) connection to %1:%2 via proxy...").arg(displayAddress, QString::number(mHostPort)).append(QChar::LineFeed)
                            >> mpHost;
                    /*: %1 is the URL or IPv4 address for the Game Server and %2
 is the port number for the connection.*/
                    postMessage(tr("[ INFO ]  - Attempting an open connection to %1:%2 via proxy...").arg(displayAddress, QString::number(mHostPort)));

                } else {
                    /*: %1 is the URL or IPv4 address for the Game Server and %2
 is the port number for the connection.*/
                    TDebug(QColorConstants::Blue, QColorConstants::White, TDebug::Category::Network)
                                    << tr("Trying open (IPv4) connection to %1:%2 ...").arg(displayAddress, QString::number(mHostPort)).append(QChar::LineFeed)
                            >> mpHost;
                    /*: %1 is the URL or IPv4 address for the Game Server and %2
 is the port number for the connection.*/
                    postMessage(tr("[ INFO ]  - Attempting an open connection to %1:%2 ...").arg(displayAddress, QString::number(mHostPort)));
                }

                mSocket_ipV4.connectToHost(connectToText, mHostPort, QIODevice::ReadWrite, QAbstractSocket::IPv4Protocol);
            }
        }
#if !defined(QT_NO_SSL)
    }
#endif
}

// This uses UTF-16BE encoded data but needs to be converted to the selected
// Mud Server encoding - it should NOT contain any Telnet protocol byte
// sequences:
bool cTelnet::sendData(QString& data, const bool permitDataSendRequestEvent, const bool isGameCommand)
{
    data.remove(QChar::LineFeed);

    bool allowed = true;
    if (Q_LIKELY(permitDataSendRequestEvent)) {
        TEvent event{};
        event.mArgumentList.append(qsl("sysDataSendRequest"));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        event.mArgumentList.append(data);
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        // A deny binds to the command being dispatched: a handler's own send gets a fresh one and must not spend this one
        const bool outerAllowed = std::exchange(mpHost->mAllowToSendCommand, true);
        ++mSendRequestDispatchDepth;
        mpHost->raiseEvent(event);
        --mSendRequestDispatchDepth;
        allowed = std::exchange(mpHost->mAllowToSendCommand, outerAllowed);
    }

    if (allowed) {
        std::string outData;
        // The event is withheld only for passwords
        const auto encodingWarning = [&]() {
            if (permitDataSendRequestEvent) {
                //: Shown when a line typed or sent by a script cannot be encoded for the game; %1 is that line
                return tr("[ WARN ]  - Tried to send '%1' to the game, but it is unlikely to understand it.").arg(data);
            }
            //: Shown instead of quoting the text when the line the game is unlikely to understand was hidden input - a password - so that it never appears on screen
            return tr("[ WARN ]  - Tried to send hidden input to the game, but it is unlikely to understand it.");
        };
        if (!mEncoding.isEmpty()) {
            if (mSendConvertersEncoding != mEncoding) {
                openSendConverters();
            }
            if (mSendEncodingAvailable && mSendEncoder.isValid()) {
                mSendEncoder.resetState();
                const QByteArray encoded = mSendEncoder.encode(data);
                bool encodable = !mSendEncoder.hasError();
                // The round trip catches what the ICU codecs silently replace with '?', as TEncodingHelper::canEncode() does
                if (encodable && !mEncodingWarningIssued) {
                    mSendRoundTripDecoder.resetState();
                    encodable = mSendRoundTripDecoder.isValid() && mSendRoundTripDecoder.decode(encoded) == data;
                }
                if (!encodable && !mEncodingWarningIssued) {
                    postMessage(encodingWarning());
                    mEncodingWarningIssued = true;
                }
                if (mSendEncoder.hasError()) {
                    // resetState() leaves an ICU converter's error count standing
                    mSendEncoder = QStringEncoder(mSendConvertersEncoding.constData());
                }
                // Even if there are bad characters - try to send it anyway...
                outData = encoded.toStdString();
            } else if (mSendEncodingAvailable) {
                if ((!mEncodingWarningIssued) && (!TEncodingHelper::canEncode(data, mEncoding))) {
                    postMessage(encodingWarning());
                    mEncodingWarningIssued = true;
                }
                // Even if there are bad characters - try to send it anyway...
                outData = TEncodingHelper::encode(data, mEncoding).toStdString();
            } else {
                if (!mEncoderFailureNoticeIssued) {
                    postMessage(tr("[ ERROR ] - Internal error, no codec found for current setting of {\"%1\"}\n"
                                   "so Mudlet cannot send data in that format to the Game Server. Please\n"
                                   "check to see if there is an alternative that the MUD and Mudlet can\n"
                                   "use. Mudlet will attempt to send the data using the ASCII encoding\n"
                                   "but will be limited to only unaccented characters of basic English.\n"
                                   "Note: this warning will only be issued once, until the encoding is\n"
                                   "changed.")
                                        .arg(QLatin1String(mEncoding)));
                    mEncoderFailureNoticeIssued = true;
                }
                // Even if there are unusable characters - try to send it as ASCII ...
                outData = data.toStdString();
            }
        } else {
            // Plain, raw ASCII, we hope!
            for (const auto c : std::as_const(data)) {
                if ((!mEncodingWarningIssued) && (c.row() || c.cell() > 127)) {
                    postMessage(encodingWarning());
                    mEncodingWarningIssued = true;
                    break;
                }
            }
            // Even if there are bad characters - try to send it anyway...
            outData = data.toStdString();
        }

        if (!mpHost->mUSE_UNIX_EOL) {
            outData += "\r";
        }
        outData += "\n";

        // outData is using the selected Mud Server encoding here:
        // we need to cook any byte values from the encoding process that are
        // 0xff (assuming that there are no Telnet protocol sequences in here):
        outData = escapeIac(outData);

        if (isGameCommand) {
            // Only here, where the command really goes to the game: one a package turned down with
            // denyCurrentSend() never reached the prompt, so it did not take it over. One that did
            // means whatever the game is now waiting for is the player's input and not a password
            // Mudlet still owes it.
            mAutoLoginPasswordOutstanding = false;
        }

        // Character-at-a-time detection: a genuine character-at-a-time server keeps
        // ECHO (with SGA) active across every submitted line, whereas a server that
        // is only masking a password releases ECHO (WONT ECHO) right after this line.
        // Only a game command (isGameCommand) that is actually written to the server may
        // arm detection: internal protocol replies (e.g. MXP) and the auto-login
        // credentials also route through sendData() and must not arm it. The timer is
        // (re)started on every such command so it always measures from the most recent
        // submission - an earlier command (e.g. a script firing while a password prompt
        // is still open) therefore cannot make it fire while the user is mid-input; the
        // server's WONT ECHO cancels it first.
        const bool armCharacterModeDetection = isGameCommand && !mCharacterModeDetected && mServerRequestedSGA && mpHost->isRemoteEchoingActive();

        const bool sent = socketOutRaw(outData);
        if (!sent && isGameCommand) {
            ++mGameCommandsNotWritten;
        }

        if (sent && armCharacterModeDetection) {
            if (!mTimerCharacterModeDetect) {
                mTimerCharacterModeDetect = new QTimer(this);
                mTimerCharacterModeDetect->setSingleShot(true);
                connect(mTimerCharacterModeDetect, &QTimer::timeout, this, [this]() {
                    checkCharacterModePattern();
                });
            }
            mTimerCharacterModeDetect->start(CHARACTER_MODE_DETECT);
        }

        if (sent && isGameCommand && mpHost->isRemoteEchoingActive()) {
            restartPasswordMaskTimeout();
        }

        return sent;
    }
    return false;
}

void cTelnet::reportTypedCommandNotSent()
{
    if (mTypedCommandNotSentReported) {
        return;
    }
    mTypedCommandNotSentReported = true;
    const auto state = getConnectionState();
    if (state == QAbstractSocket::HostLookupState || state == QAbstractSocket::ConnectingState) {
        //: Shown once when the player types a command while Mudlet is still connecting to the game, so the command was not sent
        postMessage(tr("[ INFO ]  - Still connecting - your command wasn't sent."));
        return;
    }
    const QString hint = TAppFrontend::instance()->reconnectHint();
    if (hint.isEmpty()) {
        //: Shown once when the player types a command while the profile is not connected to a game
        postMessage(tr("[ INFO ]  - Not connected - your command wasn't sent."));
        return;
    }
    //: Shown once when the player types a command while the profile is not connected to a game; %1 is a sentence saying how to connect, e.g. "Use Games ▸ Reconnect (Alt+R) to connect."
    postMessage(tr("[ INFO ]  - Not connected - your command wasn't sent. %1").arg(hint));
}

// Mirrors the order TEncodingHelper::encode() tries things in: Mudlet's own
// codecs come before Qt's, which may know some of the same names
void cTelnet::openSendConverters()
{
    mSendConvertersEncoding = mEncoding;
    mSendEncodingAvailable = TEncodingHelper::isEncodingAvailable(mEncoding);
    if (TEncodingHelper::isCustomEncoding(mEncoding)) {
        mSendEncoder = QStringEncoder();
        mSendRoundTripDecoder = QStringDecoder();
        return;
    }
    mSendEncoder = QStringEncoder(mEncoding.constData());
    mSendRoundTripDecoder = QStringDecoder(mEncoding.constData());
}

// Data is *expected* to be in the required MUD Server encoding on entry,
// of course plain ASCII *is* valid for all encodings including Big-5 and GBK,
// as we do NOT handle the weirdly different EBDIC!!!
bool cTelnet::socketOutRaw(std::string& data)
{
    if (mTransportState == TransportState::Connected) {
        if (!mpTransport) {
            return false;
        }
        mpTransport->write(QByteArray::fromStdString(data));
        if (mGA_Driver && !mWaitingForResponse) {
            beginNetworkLatencyMeasurement();
        }
        return true;
    }
    // We were using mpSocket->iswritable() but it was not clear that that was a
    // suitable way to check for an open, usable connection - whereas isvalid()
    // is true if the socket is valid and ready for use:
    if (!mpSocket || !mpSocket->isValid()) {
        return false;
    }
    std::size_t dataLength = data.length();
    std::size_t written = 0;

    do {
        // Must use the two-argument QAbstractSocket::write(...) because there
        // may be ASCII NUL characters in data and the first of those will
        // terminate the writing of the bytes following it in the single
        // argument method call:
        qint64 chunkWritten = mpSocket->write(data.substr(written).data(), (dataLength - written));

        if (chunkWritten < 0) {
            // -1 is the sentinel (error) value but any other negative value
            // would not make sense and it would break the cast to the
            // (unsigned) std::size_t type in the next code fragment!
            return false;
        }

        written += static_cast<std::size_t>(chunkWritten);
    } while (written < dataLength);

    // A write made while a measurement is already running does not start
    // another: the reading belongs to the first write still waiting on a reply
    if (mGA_Driver && !mNetworkLatencyFromKernel && !mWaitingForResponse) {
        beginNetworkLatencyMeasurement();
    }

    return true;
}

// Starts timing the reply to the write just made - which is not necessarily a
// command the player typed, since everything Mudlet sends the game leaves
// through socketOutRaw().
void cTelnet::beginNetworkLatencyMeasurement()
{
    mWaitingForResponse = true;
    mNetworkLatencyLastBeatNs = 0;
    mNetworkLatencyWorstStallNs = 0;
    networkLatencyTimer.restart();

    if (!mpNetworkLatencyBeatTimer) {
        mpNetworkLatencyBeatTimer = new QTimer(this);
        mpNetworkLatencyBeatTimer->setInterval(NETWORK_LATENCY_BEAT);
        connect(mpNetworkLatencyBeatTimer, &QTimer::timeout, this, &cTelnet::slot_networkLatencyBeat);
    }
    mpNetworkLatencyBeatTimer->start();
}

void cTelnet::slot_networkLatencyBeat()
{
    const qint64 nowNs = networkLatencyTimer.nsecsElapsed();
    mNetworkLatencyWorstStallNs = std::max(mNetworkLatencyWorstStallNs, nowNs - mNetworkLatencyLastBeatNs);
    mNetworkLatencyLastBeatNs = nowNs;

    if (std::chrono::nanoseconds(nowNs) >= mNetworkLatencyTimeout) {
        abandonNetworkLatencyMeasurement();
    }
}

// The reply to the timed write has been read: publish how long it took, but
// only if Mudlet kept up with its event loop for the whole wait. A reading
// taken across a stall cannot say what share of the wait was the network's, and
// the previous - measured - reading is a better answer than one that is mostly
// the stall (#10106).
void cTelnet::finishNetworkLatencyMeasurement()
{
    const qint64 nowNs = networkLatencyTimer.nsecsElapsed();
    const qint64 stallNs = std::max(mNetworkLatencyWorstStallNs, nowNs - mNetworkLatencyLastBeatNs);
    abandonNetworkLatencyMeasurement();

    if (std::chrono::nanoseconds(stallNs) <= NETWORK_LATENCY_MAX_STALL) {
        networkLatencyTime = nowNs / 1'000'000'000.0;
    }
}

void cTelnet::abandonNetworkLatencyMeasurement()
{
    mWaitingForResponse = false;
    if (mpNetworkLatencyBeatTimer) {
        mpNetworkLatencyBeatTimer->stop();
    }
}

// The kernel's figure changes only when data Mudlet sent is acknowledged, and
// every segment from the game holds the acknowledgement of all received by
// then, so a read is when a new figure can be there.
bool cTelnet::readKernelNetworkLatency()
{
    const auto roundTrip = tcpRoundTripTime(mpSocket->socketDescriptor());
    if (roundTrip) {
        networkLatencyTime = std::chrono::duration<double>(*roundTrip).count();
    }
    return roundTrip.has_value();
}

void cTelnet::checkNAWS()
{
    // A resize arrives as a burst (Qt's layout, then Geyser containers re-reserving borders from
    // a timer); the game would wrap its next output to each passing width, so wait for
    // the burst to finish and report the size once.
    if (!mTimerNawsUpdate) {
        mTimerNawsUpdate = new QTimer(this);
        mTimerNawsUpdate->setSingleShot(true);
        connect(mTimerNawsUpdate, &QTimer::timeout, this, &cTelnet::sendCurrentNAWS);
    }
    mTimerNawsUpdate->start(NAWS_SETTLE_TIME);
}

void cTelnet::sendCurrentNAWS()
{
    Host* pHost = mpHost;
    if (!pHost) {
        return;
    }
    // Use the smaller of the screen width or the wrapAt, then subtract the
    // width of the time stamps if they are drawn - with no view they are not.
    // Never below 1: RFC 1073 reads 0 as unknown, and a negative width goes on
    // the wire as a very wide one.
    const bool gutterDrawn = pHost->hasConsoleView() && pHost->mainConsoleShowsTimeStamps();
    const QSize screen = pHost->mGameScreenSize.value_or(QSize(pHost->mScreenWidth, pHost->mScreenHeight));
    int naws_x = std::max(1, std::min(screen.width(), pHost->mWrapAt) - static_cast<int>(gutterDrawn ? TBuffer::smTimeStampFormat.size() : 0));
    int naws_y = screen.height();
    if ((naws_y > 0) && (myOptionState.test(static_cast<size_t>(OPT_NAWS))) && ((mNaws_x != naws_x) || (mNaws_y != naws_y))) {
        sendNAWS(naws_x, naws_y);
        mNaws_x = naws_x;
        mNaws_y = naws_y;
    }
}

// https://www.rfc-editor.org/rfc/rfc1073
void cTelnet::sendNAWS(int width, int height)
{
    if (!mpHost || !mpHost->mEnableNAWS) {
        return;
    }

    std::string message;
    message += TN_IAC;   // Interpret As Command
    message += TN_SB;    // Sub-negotiation begins
    message += OPT_NAWS; // NAWS - Negotiate About Window Size
    char widthHighByte = static_cast<char>(width / 256);
    char widthLowByte = static_cast<char>(width % 256);
    char heightHighByte = static_cast<char>(height / 256);
    char heightLowByte = static_cast<char>(height % 256);
    // Double 0xff (IAC) byte values as required by protocol to prevent confusion with a real IAC
    message += widthHighByte;
    if (widthHighByte == TN_IAC) {
        message += TN_IAC;
    }
    message += widthLowByte;
    if (widthLowByte == TN_IAC) {
        message += TN_IAC;
    }
    message += heightHighByte;
    if (heightHighByte == TN_IAC) {
        message += TN_IAC;
    }
    message += heightLowByte;
    if (heightLowByte == TN_IAC) {
        message += TN_IAC;
    }

    message += TN_IAC; // Interpret As Command
    message += TN_SE;  // Sub-negotiation ends
    socketOutRaw(message);
}

void cTelnet::sendTelnetOption(char type, unsigned char option)
{
    const auto idxOption = static_cast<size_t>(option);
    switch (type) {
    case TN_WILL:
        announcedState.set(idxOption);
        myOptionState.set(idxOption);
        break;
    case TN_WONT:
        announcedState.set(idxOption);
        myOptionState.reset(idxOption);
        break;
    case TN_DO:
        hisOptionState.set(idxOption);
        break;
    case TN_DONT:
        hisOptionState.reset(idxOption);
        break;
    default:
        break;
    }
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 1)
    QString _type;
    switch ((quint8)type) {
    case 251:
        _type = "WILL";
        break;
    case 252:
        _type = "WONT";
        break;
    case 253:
        _type = "DO";
        break;
    case 254:
        _type = "DONT";
        break;
    default:
        _type = "ERROR wrong telnet type";
    }

    qDebug().noquote().nospace() << "WE send telnet IAC " << _type << " " << decodeOption(option);
#endif
    std::string output;
    output += TN_IAC;
    output += type;
    output += option;
    // This will be unaffected by Mud Server encoding:
    socketOutRaw(output);
}


void cTelnet::slot_replyFinished(QNetworkReply* reply)
{
    if (reply != mpPackageDownloadReply) {
        // emitting signal_packageDownloadFinished() for a stale reply would close
        // the active download's dialog, leaving it headless and uncancellable
        qWarning().nospace().noquote() << "cTelnet::slot_replyFinished(QNetworkReply*) ERROR - download finished, but it wasn't the one we are expecting";
        reply->deleteLater();
    } else {
        emit signal_packageDownloadFinished();
        // Queued: the same package offered again aborts this reply on its way to starting its own download
        QMetaObject::invokeMethod(this, &cTelnet::startNextGUIPackageDownload, Qt::QueuedConnection);

        // don't process if download was aborted
        if (reply->error() != QNetworkReply::NoError) {
            // Display error message to user when package download fails
            QString errorMsg;

            if (reply->error() == QNetworkReply::OperationCanceledError) {
                errorMsg = tr("[ INFO ]  - Package download cancelled.");
            } else {
                //: %1 is the URL, %2 is the error message
                errorMsg = tr("[ WARN ]  - Package download failed from '%1', reason: %2").arg(reply->url().toString(), reply->errorString());

                // Provide specific guidance for SSL errors
                if (reply->error() == QNetworkReply::SslHandshakeFailedError) {
                    errorMsg += tr("\nThe package is hosted on a server with an SSL certificate problem. The URL may be using HTTPS when it should use HTTP, or the server's security certificate is "
                                   "not trusted by your system.");
                }
            }

            postMessage(errorMsg);

            packageDownloadFailed(reply);
            return;
        }

        const QByteArray packageData = reply->readAll();
        if (packageData.isEmpty()) {
            //: %1 is the URL the game offered its package from
            postMessage(tr("[ WARN ]  - Package download from '%1' was empty, so there is nothing to install.").arg(reply->url().toString()));
            packageDownloadFailed(reply);
            return;
        }

        QSaveFile file(mServerPackage);

        if (!file.open(QFile::WriteOnly)) {
            //: %1 is the file path, %2 is the error message
            postMessage(tr("[ WARN ]  - Package download failed: could not open file '%1' for writing, reason: %2").arg(mServerPackage, file.errorString()));
            qWarning() << "ctelnet: failed to open file for writing:" << file.errorString();
            packageDownloadFailed(reply);
            return;
        }

        const qint64 written = file.write(packageData);
        // A full disk can cut the write short with no error on the file, and commit() would put the part that landed in place
        if (written != packageData.size() || !file.commit()) {
            QString reason = file.errorString();
            if (file.error() == QFileDevice::NoError) {
                //: The reason in "could not save file, reason: %1" when a package download came up short; %1 is the bytes written, %2 the package size
                reason = tr("only %1 of %2 bytes could be written, is the disk full?").arg(written).arg(packageData.size());
            }
            //: %1 is the error message
            postMessage(tr("[ WARN ]  - Package download failed: could not save file, reason: %1").arg(reason));
            qDebug() << "cTelnet::slot_replyFinished: error downloading package: " << reason;
            packageDownloadFailed(reply);
            return;
        }

        reply->deleteLater();
        mpPackageDownloadReply = nullptr;

        // Copies: installing runs the package's scripts, and an offer handled meanwhile replaces both members
        const QString packagePath = mServerPackage;
        const QString packageVersion = mServerPackageVersion;
        installDownloadedGUIPackage(packagePath, packageVersion);
    }
}

void cTelnet::packageDownloadFailed(QNetworkReply* reply)
{
    reply->deleteLater();
    mpPackageDownloadReply = nullptr;
    // The download taking this one's place keeps the package on its way
    if (!mReplacingPackageDownload) {
        raiseServerGuiInstallFailed(mServerPackage);
    }
}

static QString guiPackageName(const QString& packagePath)
{
    QString packageName = packagePath.section("/", -1);
    packageName.remove(QLatin1String(".zip"), Qt::CaseInsensitive);
    packageName.remove(QLatin1String(".trigger"), Qt::CaseInsensitive);
    packageName.remove(QLatin1String(".xml"), Qt::CaseInsensitive);
    packageName.remove(QLatin1String(".mpackage"), Qt::CaseInsensitive);
    packageName.remove(QLatin1Char('/'));
    packageName.remove(QLatin1Char('\\'));
    return packageName;
}

// Every download announced here is followed by sysServerGuiInstalled or
// sysServerGuiInstallFailed for the same package, however long it takes
void cTelnet::raiseServerGuiDownloadStarted(const QString& packagePath)
{
    TEvent event{};
    event.mArgumentList.append(qsl("sysServerGuiDownloadStarted"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(guiPackageName(packagePath));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mpHost->raiseEvent(event);
}

void cTelnet::raiseServerGuiInstallFailed(const QString& packagePath)
{
    TEvent event{};
    event.mArgumentList.append(qsl("sysServerGuiInstallFailed"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(guiPackageName(packagePath));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(mWaitingGUIPackages.isEmpty() ? qsl("0") : qsl("1"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_BOOLEAN);
    mpHost->raiseEvent(event);
}

void cTelnet::installDownloadedGUIPackage(const QString& packagePath, const QString& packageVersion)
{
    // installPackage() would postpone the install past a running save and answer true at once,
    // so the version would be recorded and the package announced before it was installed, or at all
    if (mpHost->currentlySavingProfile()) {
        mGUIPackageAwaitsInstall = true;
        connect(
                mpHost,
                &Host::profileSaveFinished,
                this,
                [this, packagePath, packageVersion]() {
                    mGUIPackageAwaitsInstall = false;
                    installDownloadedGUIPackage(packagePath, packageVersion);
                    startNextGUIPackageDownload();
                },
                static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));
        return;
    }

    // installPackage() reports the reason to the profile itself
    if (!mpHost->installPackage(packagePath, enums::PackageModuleType::Package).first) {
        raiseServerGuiInstallFailed(packagePath);
        return;
    }
    mpHost->mServerGUI_Package_version = packageVersion;

    const QString packageName = guiPackageName(packagePath);
    mpHost->mServerGUI_Package_name = packageName;

    // Let scripts (e.g. the preinstalled starter UI) react to the game
    // having supplied its own interface:
    TEvent event{};
    event.mArgumentList.append(qsl("sysServerGuiInstalled"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(packageName);
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mpHost->raiseEvent(event);
}

void cTelnet::slot_setDownloadProgress(qint64 got, qint64 tot)
{
    emit signal_packageDownloadProgress(got, tot);
}

bool cTelnet::packageDownloadRunning() const
{
    return mpPackageDownloadReply && !mpPackageDownloadReply->isFinished();
}

void cTelnet::slot_cancelPackageDownload()
{
    // Closing the progress dialog when the download finishes emits canceled() too,
    // and aborting a finished file: reply closes it before its data is read
    if (mpPackageDownloadReply && !mpPackageDownloadReply->isFinished()) {
        mpPackageDownloadReply->abort();
    }
}

// Helper to format short telnet commands for debugging
QString cTelnet::formatShortTelnetCommand(const std::string& telnetCommand, const QString& commandName) const
{
    QByteArray cmdBytes(telnetCommand.data(), telnetCommand.size());
    QString hexStr = cmdBytes.toHex(' ');
    QString decoded = QString(" (IAC %1").arg(commandName);

    if (telnetCommand.size() == 2 && !commandName.isEmpty()) {
        decoded += " <missing option>)";
    } else {
        decoded += ")";
    }

    return QString("hex: %1%2").arg(hexStr, decoded);
}

// Helper to identify which protocol is being negotiated!
QString cTelnet::decodeOption(const unsigned char ch) const
{
    // From http://www.iana.org/assignments/telnet-options/telnet-options.xhtml
    // and other places:
    switch (ch) {
    // Official:
    case 0:
        return QLatin1String("BINARY (0)");
    case 1:
        return QLatin1String("ECHO (1)");
    case 2:
        return QLatin1String("RECONNECTION (2)");
    case 3:
        return QLatin1String("SUPPRESS_GO_AHEAD (3)");
    case 4:
        return QLatin1String("APPROX_MSG_SIZE (4)");
    case 5:
        return QLatin1String("STATUS (5)");
    case 6:
        return QLatin1String("TIMING_MARK (6)");
    case 7:
        return QLatin1String("REMOTE_CTRL_TRANS_AND_ECHO (7)");
    case 8:
        return QLatin1String("OUTPUT_L_WIDTH (8)");
    case 9:
        return QLatin1String("OUTPUT_P_SIZE (9)");
    case 10:
        return QLatin1String("OUTPUT_CR_DISPOSITION (10)");
    case 11:
        return QLatin1String("OUTPUT_HTAB_STOPS (11)");
    case 12:
        return QLatin1String("OUTPUT_HTAB_DISPOSITION (12)");
    case 13:
        return QLatin1String("OUTPUT_FF_DISPOSITION (13)");
    case 14:
        return QLatin1String("OUTPUT_VTAB_STOPS (14)");
    case 15:
        return QLatin1String("OUTPUT_VTAB_DISPOSITION (15)");
    case 16:
        return QLatin1String("OUTPUT_LF_DISPOSITION (16)");
    case 17:
        return QLatin1String("EXTENDED_ASCII (17)");
    case 18:
        return QLatin1String("LOGOUT (18)");
    case 19:
        return QLatin1String("BYTE_MACRO (19)");
    case 20:
        return QLatin1String("DATA_ENTRY_TERMINAL (20)");
    case 21:
        return QLatin1String("SUPDUP (21)");
    case 22:
        return QLatin1String("SUPDUP_OUTPUT (22)");
    case 23:
        return QLatin1String("SEND_LOCATION (23)");
    case 24:
        return QLatin1String("TTYPE (24)");
    case 25:
        return QLatin1String("EOR (25)");
    case 26:
        return QLatin1String("TACACS_USER_ID (26)");
    case 27:
        return QLatin1String("OUTPUT_MARKING (27)");
    case 28:
        return QLatin1String("TERMINAL_LOCATION_NUMBER (28)");
    case 29:
        return QLatin1String("TELNET_3270_REGIME (29)");
    case 30:
        return QLatin1String("X3_PAD (30)");
    case 31:
        return QLatin1String("NAWS (31)");
    case 32:
        return QLatin1String("TERMINAL_SPEED (32)");
    case 33:
        return QLatin1String("REMOTE_FLOW_CONTROL (33)");
    case 34:
        return QLatin1String("LINEMODE (34)");
    case 35:
        return QLatin1String("X_DISPLAY_LOCATION (35)");
    case 36:
        return QLatin1String("ENVIRONMENT_OPTION (36)");
    case 37:
        return QLatin1String("AUTHENTICATION_OPTION (37)");
    case 38:
        return QLatin1String("ENCRYPTION_OPTION (38)");
    case 39:
        return QLatin1String("NEW-ENVIRON (39)");
    case 40:
        return QLatin1String("TN3270E (40)");
    case 41:
        return QLatin1String("XAUTH (41)");
    case 42:
        return QLatin1String("CHARSET (42)");
    case 43:
        return QLatin1String("TELNET_REMOTE_SERIAL_PORT (43)");
    case 44:
        return QLatin1String("COM_PORT_CONTROL_OPTION (44)");
    case 45:
        return QLatin1String("TELNET_SUPPRESS_LOCAL_ECHO (45)");
    case 46:
        return QLatin1String("TELNET_START_TLS (46)");
    case 47:
        return QLatin1String("KERMIT (47)");
    case 48:
        return QLatin1String("SEND_URL (48)");
    case 49:
        return QLatin1String("FORWARD_X (49)");

    // Unofficial:
    case 69:
        return QLatin1String("MSDP (69)");
    case 70:
        return QLatin1String("MSSP (70)");

    case 85:
        return QLatin1String("MCCP (85)");
    case 86:
        return QLatin1String("MCCP2 (86)");
    case 87:
        return QLatin1String("MCCP3 (87)");
    case 88:
        return QLatin1String("MCCP4 (88)");

    case 90:
        return QLatin1String("MSP (90)");
    case 91:
        return QLatin1String("MXP (91)");

    case 93:
        return QLatin1String("ZENITH (93)");

    case 102:
        return QLatin1String("AARDWOLF (102)");

    // Official:
    case 138:
        return QLatin1String("TELOPT_PRAGMA_LOGON (138)");
    case 139:
        return QLatin1String("TELOPT_SSPI_LOGON (139)");
    case 140:
        return QLatin1String("TELOPT_PRAGMA_HEARTBEAT (140)");

    // Unofficial:
    case 200:
        return QLatin1String("ATCP (200)");
    case 201:
        return QLatin1String("GMCP (201)");

    // Official:
    case 255:
        return QLatin1String("EXTENDED_OPTIONS_LIST (255)");
    default:
        return qsl("UNKNOWN (%1)").arg(ch);
    }
}

std::tuple<QString, int, bool> cTelnet::getConnectionInfo() const
{
    // intentionally simplify connection state to a boolean
    const bool connected = (mpSocket && mpSocket->state() == QAbstractSocket::ConnectedState) || mTransportState == TransportState::Connected;

    if (mHostUrl.isEmpty() || mHostPort == 0) {
        return {mpHost->getUrl(), mpHost->getPort(), connected};
    }

    return {mHostUrl, mHostPort, connected};
}

bool cTelnet::dialledProfilesGame() const
{
    const auto [url, port, connected] = getConnectionInfo();
    return url.compare(mpHost->getUrl(), Qt::CaseInsensitive) == 0 && port == mpHost->getPort();
}

bool cTelnet::savedLoginIsForThisGame() const
{
    return mpHost->getUrl().isEmpty() || dialledProfilesGame();
}

// escapes data to be send over NEW ENVIRON and MNES
QByteArray cTelnet::prepareNewEnvironData(const QString& arg)
{
    QString ret = arg;

    ret.replace(TN_IAC, qsl("%1%2").arg(TN_IAC, TN_IAC));
    ret.replace(NEW_ENVIRON_ESC, qsl("%1%2").arg(NEW_ENVIRON_ESC, NEW_ENVIRON_ESC));
    ret.replace(NEW_ENVIRON_VAL, qsl("%1%2").arg(NEW_ENVIRON_ESC, NEW_ENVIRON_VAL));
    ret.replace(NEW_ENVIRON_USERVAR, qsl("%1%2").arg(NEW_ENVIRON_ESC, NEW_ENVIRON_USERVAR));
    ret.replace(NEW_ENVIRON_VAR, qsl("%1%2").arg(NEW_ENVIRON_ESC, NEW_ENVIRON_VAR));

    return ret.toLatin1().constData();
}

QString cTelnet::getNewEnvironValueUser()
{
    return !mpHost->getLogin().isEmpty() ? mpHost->getLogin().trimmed() : QString();
}

QString cTelnet::getNewEnvironValueSystemType()
{
    QString systemType;

    // "SYSTEMTYPE" Inspired by https://www.rfc-editor.org/rfc/rfc1340.txt
    // Ordering redone to follow general format of TLuaInterpreter::getOs()
#if defined(Q_OS_CYGWIN)
    // Try for this one before Q_OS_WINDOWS as both are likely to be defined on
    // a Cygwin platform
    systemType = qsl("CYGWIN");
#elif defined(Q_OS_WINDOWS)
    // This is defined on BOTH Win32 and Win64 hosts - but it reflects
    // the build machine rather than the run-time one and our published
    // builds are actually 32-bit ones that can run on either. If we
    // really wanted to distinguish between the two bit-nesses we'd have
    // to do that at run-time - and we can probably leave off doing that
    // until we officially publish 64 bit builds specifically for Win64
    // machines:
    systemType = qsl("WIN32");
#elif (defined(Q_OS_MACOS))
    systemType = qsl("MACOS");
#elif defined(Q_OS_ANDROID)
    // Before Q_OS_LINUX, which Android also defines
    systemType = qsl("ANDROID");
#elif defined(Q_OS_LINUX)
    systemType = qsl("LINUX");
#elif defined(Q_OS_HURD)
    systemType = qsl("HURD");
#elif (defined(Q_OS_FREEBSD_KERNEL))
    // Defined for BOTH Debian kFreeBSD hybrid with a GNU userland and
    // main FreeBSD so it must be after a Q_OS_FREEBSD check if we needed
    // to tell the different; OTOH only a Debian packager for this, now
    // obsolete hybrid would want to worry about this!
    systemType = qsl("FREEBSD");
#elif defined(Q_OS_NETBSD)
    systemType = qsl("NETBSD");
#elif defined(Q_OS_OPENBSD)
    systemType = qsl("OPENBSD");
#elif defined(Q_OS_BSD4)
    // Generic *nix - must be before unix and after other more specific results
    systemType = qsl("BSD4");
#elif defined(Q_OS_UNIX)
    systemType = qsl("UNIX");
#endif

    return systemType.isEmpty() ? QString() : systemType;
}

QString cTelnet::getNewEnvironCharset()
{
    const QString charsetEncoding = getEncoding();

    return !charsetEncoding.isEmpty() ? charsetEncoding : qsl("ASCII");
}

QString cTelnet::getNewEnvironClientName()
{
    return MudletApp::clientName().toUpper();
}

QString cTelnet::getNewEnvironClientVersion()
{
    QString clientVersion = APP_VERSION;
    static const auto allInvalidCharacters = QRegularExpression(qsl("[^A-Z,0-9,-,\\/]"));
    static const auto multipleHyphens = QRegularExpression(qsl("-{2,}"));

    if (const auto build = MudletApp::buildSuffix(); !build.trimmed().isEmpty()) {
        clientVersion.append(build);
    }

    /*
    * The valid characters for termType are more restricted than being ASCII
    * from https://tools.ietf.org/html/rfc1010 (page 29):
    * "A terminal names may be up to 40 characters taken from the set of uppercase
    * letters, digits, and the two punctuation characters hyphen and slash.  It must
    * start with a letter, and end with a letter or digit."
    */
    clientVersion = clientVersion.toUpper().replace(QChar('.'), QChar('/')).replace(QChar::Space, QChar('-')).replace(allInvalidCharacters, QChar('-')).replace(multipleHyphens, QChar('-')).left(40);

    for (int i = clientVersion.size() - 1; i >= 0; --i) {
        if (clientVersion.at(i).isLetterOrNumber()) {
            clientVersion = clientVersion.left(i + 1);
            break;
        }
    }

    return clientVersion;
}

QString cTelnet::getNewEnvironTerminalType()
{
    return qsl("ANSI-TRUECOLOR");
}

QString cTelnet::getNewEnvironMTTS()
{
    int terminalStandards = MTTS_STD_ANSI | MTTS_STD_256_COLORS | MTTS_STD_OSC_COLOR_PALETTE | MTTS_STD_TRUECOLOR;

    if (getEncoding() == "UTF-8") {
        terminalStandards |= MTTS_STD_UTF_8;
    }

    if (mpHost->mAdvertiseScreenReader) {
        terminalStandards |= MTTS_STD_SCREEN_READER;
    }

    if (mpHost->mEnableMNES && mpHost->mEnableNEWENVIRON) {
        terminalStandards |= MTTS_STD_MNES;
    }

#if !defined(QT_NO_SSL)
    terminalStandards |= MTTS_STD_SSL;
#endif

    return qsl("%1").arg(terminalStandards);
}

QString cTelnet::getNewEnvironANSI()
{
    return qsl("1");
}

QString cTelnet::getNewEnvironVT100()
{
    return qsl("0");
}

QString cTelnet::getNewEnviron256Colors()
{
    return qsl("1");
}

QString cTelnet::getNewEnvironUTF8()
{
    return getEncoding() == "UTF-8" ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCColorPalette()
{
    return qsl("1");
}

QString cTelnet::getNewEnvironOSCHyperlinks()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksSend()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksPrompt()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksStyleBasic()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksStyleStates()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksTooltip()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksMenu()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksCompact()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksPresets()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksVisibility()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksSelection()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksSpoiler()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksDisabled()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksGmcp()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironOSCHyperlinksLocal()
{
    return mpHost->mEnableOSC8Hyperlinks ? qsl("1") : qsl("0");
}

bool cTelnet::oscHyperlinkConfigFeatureEnabled()
{
    return getNewEnvironOSCHyperlinksStyleBasic() == qsl("1") || getNewEnvironOSCHyperlinksStyleStates() == qsl("1") || getNewEnvironOSCHyperlinksTooltip() == qsl("1")
           || getNewEnvironOSCHyperlinksMenu() == qsl("1") || getNewEnvironOSCHyperlinksCompact() == qsl("1") || getNewEnvironOSCHyperlinksVisibility() == qsl("1")
           || getNewEnvironOSCHyperlinksSelection() == qsl("1") || getNewEnvironOSCHyperlinksSpoiler() == qsl("1") || getNewEnvironOSCHyperlinksDisabled() == qsl("1");
}

bool cTelnet::oscHyperlinkPresetsEnabled()
{
    return getNewEnvironOSCHyperlinksPresets() == qsl("1");
}

QString cTelnet::getNewEnvironScreenReader()
{
    return mpHost->mAdvertiseScreenReader ? qsl("1") : qsl("0");
}

QString cTelnet::getNewEnvironTruecolor()
{
    return qsl("1");
}

QString cTelnet::getNewEnvironTLS()
{
#if !defined(QT_NO_SSL)
    return qsl("1");
#else
    return qsl("0");
#endif
}

QString cTelnet::getNewEnvironLanguage()
{
    return MudletApp::getInterfaceLanguage();
}

QString cTelnet::getNewEnvironWordWrap()
{
    return qsl("%1").arg(mpHost->mWrapAt);
}

QMap<QString, QPair<bool, QString>> cTelnet::getNewEnvironDataMap()
{
    QMap<QString, QPair<bool, QString>> newEnvironDataMap;
    const bool isUserVar = true;

    // Per https://tintin.mudhalla.net/protocols/mnes/, the variables are limited to the following only.
    // * These will be be requested with NEW_ENVIRON_VAR for the MNES protocol
    // * "IPADDRESS" Intentionally not implemented by Mudlet Makers
    // * These will be used by NEW_ENVIRON as well and be requested with NEW_ENVIRON_USERVAR
    newEnvironDataMap.insert(qsl("CHARSET"), qMakePair(isUserVar, getNewEnvironCharset()));
    newEnvironDataMap.insert(qsl("CLIENT_NAME"), qMakePair(isUserVar, getNewEnvironClientName()));
    newEnvironDataMap.insert(qsl("CLIENT_VERSION"), qMakePair(isUserVar, getNewEnvironClientVersion()));
    newEnvironDataMap.insert(qsl("MTTS"), qMakePair(isUserVar, getNewEnvironMTTS()));
    newEnvironDataMap.insert(qsl("TERMINAL_TYPE"), qMakePair(isUserVar, getNewEnvironTerminalType()));

    if (mpHost->mEnableMNES) {
        return newEnvironDataMap;
    }

    // Per https://www.rfc-editor.org/rfc/rfc1572.txt, "USER" and "SYSTEMTYPE" are well-known and will be requested with NEW_ENVIRON_VAR
    //newEnvironDataMap.insert(qsl("USER"), qMakePair(!isUserVar, getNewEnvironValueUser())); // Needs an OPT-IN to be enabled, next PR
    //newEnvironDataMap.insert(qsl("SYSTEMTYPE"), qMakePair(!isUserVar, getNewEnvironValueSystemType())); // Needs an OPT-IN to be enabled, next PR

    // Per https://www.rfc-editor.org/rfc/rfc1572.txt, others will be requested with NEW_ENVIRON_USERVAR
    newEnvironDataMap.insert(qsl("ANSI"), qMakePair(isUserVar, getNewEnvironANSI()));
    newEnvironDataMap.insert(qsl("VT100"), qMakePair(isUserVar, getNewEnvironVT100()));
    newEnvironDataMap.insert(qsl("256_COLORS"), qMakePair(isUserVar, getNewEnviron256Colors()));
    newEnvironDataMap.insert(qsl("UTF-8"), qMakePair(isUserVar, getNewEnvironUTF8()));
    newEnvironDataMap.insert(qsl("OSC_COLOR_PALETTE"), qMakePair(isUserVar, getNewEnvironOSCColorPalette()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS"), qMakePair(isUserVar, getNewEnvironOSCHyperlinks()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_SEND"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksSend()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_PROMPT"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksPrompt()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_STYLE_BASIC"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksStyleBasic()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_STYLE_STATES"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksStyleStates()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_TOOLTIP"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksTooltip()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_MENU"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksMenu()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_COMPACT"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksCompact()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_PRESETS"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksPresets()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_VISIBILITY"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksVisibility()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_SELECTION"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksSelection()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_SPOILER"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksSpoiler()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_DISABLED"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksDisabled()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_GMCP"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksGmcp()));
    newEnvironDataMap.insert(qsl("OSC_HYPERLINKS_LOCAL"), qMakePair(isUserVar, getNewEnvironOSCHyperlinksLocal()));
    newEnvironDataMap.insert(qsl("SCREEN_READER"), qMakePair(isUserVar, getNewEnvironScreenReader()));
    newEnvironDataMap.insert(qsl("TRUECOLOR"), qMakePair(isUserVar, getNewEnvironTruecolor()));
    newEnvironDataMap.insert(qsl("TLS"), qMakePair(isUserVar, getNewEnvironTLS()));
    //newEnvironDataMap.insert(qsl("LANGUAGE"), qMakePair(isUserVar, getNewEnvironLanguage())); // Needs an OPT-IN to be enabled, next PR
    newEnvironDataMap.insert(qsl("WORD_WRAP"), qMakePair(isUserVar, getNewEnvironWordWrap()));

    return newEnvironDataMap;
}

// SEND INFO per https://www.rfc-editor.org/rfc/rfc1572
void cTelnet::sendInfoNewEnvironValue(const QString& var)
{
    sendInfoNewEnvironValues(QStringList{var});
}

// RFC 1572 gives INFO the same syntax as IS, so one subnegotiation may carry
// several variables. Preferred when a single preference changes a group of
// them, because the server then sees one consistent change rather than a run of
// partial ones.
void cTelnet::sendInfoNewEnvironValues(const QStringList& vars)
{
    if (!enableNewEnviron || !mpHost->mEnableNEWENVIRON) {
        return;
    }

    const QMap<QString, QPair<bool, QString>> newEnvironDataMap = getNewEnvironDataMap();

    std::string payload;
    for (const auto& var : vars) {
        if (mpHost->mEnableMNES && !isMNESVariable(var)) {
            continue;
        }

        if (!newEnvironVariablesSent.contains(var)) {
            qDebug() << "We did not update NEW_ENVIRON" << var << "because the server did not request it yet";
            continue;
        }

        if (!newEnvironDataMap.contains(var)) {
            continue;
        }

        qDebug() << "We updated NEW_ENVIRON" << var;

        // QPair first: NEW_ENVIRON_USERVAR indicator, second: data
        const QPair<bool, QString> newEnvironData = newEnvironDataMap.value(var);
        const bool isUserVar = !mpHost->mEnableMNES && newEnvironData.first;
        const QString val = newEnvironData.second;

        payload += isUserVar ? NEW_ENVIRON_USERVAR : NEW_ENVIRON_VAR;
        payload += prepareNewEnvironData(var).toStdString();
        payload += NEW_ENVIRON_VAL;

        // RFC 1572: If a VALUE is immediately followed by a "type" or IAC, then the
        // variable is defined, but has no value.
        if (!val.isEmpty()) {
            payload += prepareNewEnvironData(val).toStdString();
        }

        if (mpHost->mEnableMNES) {
            if (!val.isEmpty()) {
                qDebug() << "WE inform NEW_ENVIRON (MNES) VAR" << var << "VAL" << val;
            } else {
                qDebug() << "WE inform NEW_ENVIRON (MNES) VAR" << var << "as an empty VAL";
            }
        } else if (!isUserVar) {
            if (!val.isEmpty()) {
                qDebug() << "WE inform NEW_ENVIRON VAR" << var << "VAL" << val;
            } else {
                qDebug() << "WE inform NEW_ENVIRON VAR" << var << "as an empty VAL";
            }
        } else if (!val.isEmpty()) {
            qDebug() << "WE inform NEW_ENVIRON USERVAR" << var << "VAL" << val;
        } else {
            qDebug() << "WE inform NEW_ENVIRON USERVAR" << var << "as an empty VAL";
        }
    }

    // Every candidate was filtered out, so send nothing rather than an empty
    // INFO subnegotiation.
    if (payload.empty()) {
        return;
    }

    std::string output;
    output += TN_IAC;
    output += TN_SB;
    output += OPT_NEW_ENVIRON;
    output += NEW_ENVIRON_INFO;
    output += payload;
    output += TN_IAC;
    output += TN_SE;
    socketOutRaw(output);
}

void cTelnet::sendInfoNewEnvironOSCHyperlinks()
{
    // Derived from the advertised set rather than a second hand-kept list, so a
    // capability added later is announced without touching this - as long as it
    // keeps the OSC_HYPERLINKS prefix.
    const QMap<QString, QPair<bool, QString>> newEnvironDataMap = getNewEnvironDataMap();

    QStringList vars;
    for (auto it = newEnvironDataMap.cbegin(); it != newEnvironDataMap.cend(); ++it) {
        if (it.key().startsWith(qsl("OSC_HYPERLINKS"))) {
            vars.append(it.key());
        }
    }

    sendInfoNewEnvironValues(vars);
}

void cTelnet::appendAllNewEnvironValues(std::string& output, const bool isUserVar, const QMap<QString, QPair<bool, QString>>& newEnvironDataMap)
{
    for (auto it = newEnvironDataMap.begin(); it != newEnvironDataMap.end(); ++it) {
        // QPair first: NEW_ENVIRON_USERVAR indicator, second: data
        const QPair<bool, QString> newEnvironData = it.value();

        if (isUserVar != newEnvironData.first) {
            continue;
        }

        const QString val = newEnvironData.second;

        output += isUserVar ? NEW_ENVIRON_USERVAR : NEW_ENVIRON_VAR;
        output += prepareNewEnvironData(it.key()).toStdString();
        newEnvironVariablesSent.insert(it.key());
        output += NEW_ENVIRON_VAL;

        // RFC 1572: If a VALUE is immediately followed by a "type" or IAC, then the
        // variable is defined, but has no value.
        if (!val.isEmpty()) {
            output += prepareNewEnvironData(val).toStdString();
        }

        if (!isUserVar) {
            if (!val.isEmpty()) {
                qDebug() << "WE send NEW_ENVIRON VAR" << it.key() << "VAL" << val;
            } else {
                qDebug() << "WE send NEW_ENVIRON VAR" << it.key() << "as an empty VAL";
            }
        } else if (!val.isEmpty()) {
            qDebug() << "WE send NEW_ENVIRON USERVAR" << it.key() << "VAL" << val;
        } else {
            qDebug() << "WE send NEW_ENVIRON USERVAR" << it.key() << "as an empty VAL";
        }
    }
}

void cTelnet::appendNewEnvironValue(std::string& output, const QString& var, const bool isUserVar, const QMap<QString, QPair<bool, QString>>& newEnvironDataMap)
{
    if (newEnvironDataMap.contains(var)) {
        // QPair first: NEW_ENVIRON_USERVAR indicator, second: data
        const QPair<bool, QString> newEnvironData = newEnvironDataMap.value(var);
        const QString val = newEnvironData.second;

        if (newEnvironData.first != isUserVar) {
            // RFC 1572: If a "type" is not followed by a VALUE (e.g., by another VAR,
            // USERVAR, or IAC SE) then that variable is undefined.
            output += isUserVar ? NEW_ENVIRON_USERVAR : NEW_ENVIRON_VAR;
            output += prepareNewEnvironData(var).toStdString();
            newEnvironVariablesSent.insert(var);

            if (!isUserVar) {
                qDebug() << "WE send NEW_ENVIRON VAR" << var << "with no VAL because we don't maintain it as VAR (use USERVAR!)";
            } else {
                qDebug() << "WE send NEW_ENVIRON USERVAR" << var << "with no VAL because we don't maintain it as USERVAR (use VAR!)";
            }
        } else {
            output += isUserVar ? NEW_ENVIRON_USERVAR : NEW_ENVIRON_VAR;
            output += prepareNewEnvironData(var).toStdString();
            newEnvironVariablesSent.insert(var);
            output += NEW_ENVIRON_VAL;

            // RFC 1572: If a VALUE is immediately followed by a "type" or IAC, then the
            // variable is defined, but has no value.
            if (!val.isEmpty()) {
                output += prepareNewEnvironData(val).toStdString();

                if (!isUserVar) {
                    qDebug() << "WE send NEW_ENVIRON VAR" << var << "VAL" << val;
                } else {
                    qDebug() << "WE send NEW_ENVIRON USERVAR" << var << "VAL" << val;
                }
            } else if (!isUserVar) {
                qDebug() << "WE send NEW_ENVIRON VAR" << var << "as an empty VAL";
            } else {
                qDebug() << "WE send NEW_ENVIRON USERVAR" << var << "as an empty VAL";
            }
        }
    } else {
        // RFC 1572: If a "type" is not followed by a VALUE (e.g., by another VAR,
        // USERVAR, or IAC SE) then that variable is undefined.
        output += isUserVar ? NEW_ENVIRON_USERVAR : NEW_ENVIRON_VAR;
        output += prepareNewEnvironData(var).toStdString();

        if (!isUserVar) {
            qDebug() << "WE send NEW_ENVIRON VAR" << var << "with no VAL because we don't maintain it";
        } else {
            qDebug() << "WE send NEW_ENVIRON USERVAR" << var << "with no VAL because we don't maintain it";
        }
    }
}

// SEND IS per https://www.rfc-editor.org/rfc/rfc1572
void cTelnet::sendIsNewEnvironValues(const QByteArray& payload)
{
    const QMap<QString, QPair<bool, QString>> newEnvironDataMap = getNewEnvironDataMap();

    std::string output;
    output += TN_IAC;
    output += TN_SB;
    output += OPT_NEW_ENVIRON;
    output += NEW_ENVIRON_IS;

    bool is_uservar = false;
    bool is_var = false;
    QString var;

    for (int i = 0; i < payload.size(); ++i) {
        if (!i && payload.at(i) == NEW_ENVIRON_SEND) {
            continue;
        }
        if (!i) {
            return; // Invalid response;
        }

        if (payload.at(i) == NEW_ENVIRON_VAR) {
            if (!var.isEmpty()) {
                appendNewEnvironValue(output, var, (is_uservar ? true : false), newEnvironDataMap);
                var = QString();
            } else if (is_var || is_uservar) {
                appendAllNewEnvironValues(output, (is_uservar ? true : false), newEnvironDataMap);
            }

            is_uservar = false;
            is_var = true;
        } else if (payload.at(i) == NEW_ENVIRON_USERVAR) {
            if (!var.isEmpty()) {
                appendNewEnvironValue(output, var, (is_uservar ? true : false), newEnvironDataMap);
                var = QString();
            } else if (is_var || is_uservar) {
                appendAllNewEnvironValues(output, (is_uservar ? true : false), newEnvironDataMap);
            }

            is_var = false;
            is_uservar = true;
        } else {
            var.append(payload.at(i));
        }
    }

    if (!var.isEmpty()) { // Last on the stack variable
        appendNewEnvironValue(output, var, (is_uservar ? true : false), newEnvironDataMap);
    } else if (is_var || is_uservar) { // Last on the stack VAR or USERVAR with no name
        appendAllNewEnvironValues(output, (is_uservar ? true : false), newEnvironDataMap);
    } else { // No list specified, send the entire list of defined VAR and USERVAR variables
        appendAllNewEnvironValues(output, false, newEnvironDataMap);
        appendAllNewEnvironValues(output, true, newEnvironDataMap);
    }

    output += TN_IAC;
    output += TN_SE;
    socketOutRaw(output);
}

bool cTelnet::isMNESVariable(const QString& var)
{
    static const QStringList validValues = {"CHARSET", "CLIENT_NAME", "CLIENT_VERSION", "MTTS", "TERMINAL_TYPE", "IPADDRESS"};

    return validValues.contains(var);
}

void cTelnet::sendAllMNESValues()
{
    if (!mpHost->mEnableMNES) {
        return;
    }

    const QMap<QString, QPair<bool, QString>> newEnvironDataMap = getNewEnvironDataMap();

    std::string output;
    output += TN_IAC;
    output += TN_SB;
    output += OPT_NEW_ENVIRON;
    output += NEW_ENVIRON_IS;

    for (auto it = newEnvironDataMap.begin(); it != newEnvironDataMap.end(); ++it) {
        // QPair first: NEW_ENVIRON_USERVAR indicator, second: data
        const QPair<bool, QString> newEnvironData = it.value();
        const QString val = newEnvironData.second;

        output += NEW_ENVIRON_VAR;
        output += prepareNewEnvironData(it.key()).toStdString();
        newEnvironVariablesSent.insert(it.key());
        output += NEW_ENVIRON_VAL;

        // RFC 1572: If a VALUE is immediately followed by a "type" or IAC, then the
        // variable is defined, but has no value.
        if (!val.isEmpty()) {
            output += prepareNewEnvironData(val).toStdString();
            qDebug() << "WE send NEW_ENVIRON (MNES) VAR" << it.key() << "VAL" << val;
        } else {
            qDebug() << "WE send NEW_ENVIRON (MNES) VAR" << it.key() << "as an empty VAL";
        }
    }

    output += TN_IAC;
    output += TN_SE;
    socketOutRaw(output);
}

void cTelnet::sendMNESValue(const QString& var, const QMap<QString, QPair<bool, QString>>& newEnvironDataMap)
{
    if (!mpHost->mEnableMNES) {
        return;
    }

    if (!isMNESVariable(var)) {
        return;
    }

    std::string output;
    output += TN_IAC;
    output += TN_SB;
    output += OPT_NEW_ENVIRON;
    output += NEW_ENVIRON_IS;
    output += NEW_ENVIRON_VAR;

    if (newEnvironDataMap.contains(var)) {
        // QPair first: NEW_ENVIRON_USERVAR indicator, second: data
        const QPair<bool, QString> newEnvironData = newEnvironDataMap.value(var);
        const QString val = newEnvironData.second;

        output += prepareNewEnvironData(var).toStdString();
        newEnvironVariablesSent.insert(var);
        output += NEW_ENVIRON_VAL;

        // RFC 1572: If a VALUE is immediately followed by a "type" or IAC, then the
        // variable is defined, but has no value.
        if (!val.isEmpty()) {
            output += prepareNewEnvironData(val).toStdString();
            qDebug() << "WE send NEW_ENVIRON (MNES) VAR" << var << "VAL" << val;
        } else {
            qDebug() << "WE send NEW_ENVIRON (MNES) VAR" << var << "as an empty VAL";
        }
    } else {
        // RFC 1572: If a "type" is not followed by a VALUE (e.g., by another VAR,
        // USERVAR, or IAC SE) then that variable is undefined. A VAL with nothing
        // after it would instead say the variable is defined and merely empty.
        output += prepareNewEnvironData(var).toStdString();

        qDebug() << "WE send that we do not maintain NEW_ENVIRON (MNES) VAR" << var;
    }

    output += TN_IAC;
    output += TN_SE;
    socketOutRaw(output);
}

void cTelnet::sendIsMNESValues(const QByteArray& payload)
{
    if (!mpHost->mEnableMNES) {
        return;
    }

    const QMap<QString, QPair<bool, QString>> newEnvironDataMap = getNewEnvironDataMap();

    QString var;

    for (int i = 0; i < payload.size(); ++i) {
        if (!i && payload.at(i) == NEW_ENVIRON_SEND) {
            continue;
        }
        if (!i) {
            return; // Invalid response;
        }

        if (payload.at(i) == NEW_ENVIRON_VAR) {
            if (!var.isEmpty()) {
                sendMNESValue(var, newEnvironDataMap);
                var = QString();
            }

            continue;
        }

        var.append(payload.at(i));
    }

    if (!var.isEmpty()) { // Last variable on the stack
        sendMNESValue(var, newEnvironDataMap);
        return;
    }

    sendAllMNESValues(); // No list specified or only a VAR, send the entire list of defined VAR variables
}

// Track the order of option negotiations for KaVir protocol
void cTelnet::trackKaVirNegotiation(unsigned char option)
{
    if (!mpHost || mpHost->mPromptedForVersionInTTYPE) {
        return;
    }

    mNegotiationOrder.append(option);

    // Only keep as many as needed
    if (mNegotiationOrder.size() > expectedOrderForKaVirHandler.size()) {
        mNegotiationOrder.removeFirst();
    }

    // Check for match
    if (mNegotiationOrder == expectedOrderForKaVirHandler) {
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 1)
        QStringList optList;

        for (unsigned char opt : mNegotiationOrder) {
            optList << QString("%1 (%2)").arg(static_cast<int>(opt)).arg(decodeOption(opt));
        }

        qDebug().nospace() << "Matched KaVir protocol handling negotiation order: [" << optList.join(", ") << "]";
#endif
        autoEnableTTYPEVersion();
    }
}

// Auto-enable TTYPE version compatibility mode when KaVir protocol is detected
void cTelnet::autoEnableTTYPEVersion()
{
    mpHost->mPromptedForVersionInTTYPE = true;
    mpHost->mVersionInTTYPE = true;

    // This is called from the middle of parsing a packet, and reconnecting from
    // here returns into that parse: the remaining bytes of the connection being
    // dropped would be applied to the state the fresh one is about to negotiate
    // with - a CHARSET REQUEST among them is accepted and saved as the profile's
    // encoding. Raise the flag before anything that could turn the event loop,
    // as that is all it takes for more of those bytes to arrive.
    mDeferredReconnect = true;
    QTimer::singleShot(0ms, this, [this]() {
        mDeferredReconnect = false;
        if (!mpHost || mpHost->isClosingDown() || !connectionAdopted()) {
            // Nothing to replace by the time this ran: the player may have
            // disconnected or closed the profile, and a replay or feedTelnet()
            // carrying the pattern was never online to begin with.
            return;
        }
        postMessage(tr("[ INFO ]  - This game appears to use KaVir's protocol handler, which works best when Mudlet reports its version number during connection. Version reporting in terminal type "
                       "has been automatically enabled for improved color support. Reconnecting..."));
        {
            const QScopedValueRollback redialFollows(mRedialFollows, true);
            disconnectIt();
        }
        reconnect();
    });
}

// Each time the game switches MXP on, it starts in open mode (the spec's initial default) over whatever an
// earlier game or autoEnableMXPProcessor() left, though Force MXP keeps its secure default; a mode the game
// locks in after that holds when it repeats the switch-on
void cTelnet::switchMxpOn()
{
    if (!enableMXP || mMxpAutoEnabled) {
        mpHost->mMxpProcessor.setMode(MXP_MODE_CODE_LOCK_OPEN);
    }
    enableMXP = true;
    mMxpAutoEnabled = false;
    mpHost->mMxpProcessor.enable();
}

// Auto-enable MXP processor when indicators are detected
void cTelnet::autoEnableMXPProcessor()
{
    mpHost->mPromptedForMXPProcessorOn = true;

    // Automatically enable MXP processing
    enableMXP = true;
    mMxpAutoEnabled = true;
    mpHost->setForceMXPProcessorOn(true);

    // Games that auto-enable MXP (without telnet negotiation) typically use
    // IRE-style implementation that doesn't send mode switches but uses
    // secure tags. Lock to secure mode for compatibility.
    // Properly-negotiated MXP games will use mode switches as needed.
    mpHost->mMxpProcessor.setMode(MXP_MODE_CODE_LOCK_SECURE);
    postMessage(tr("[ INFO ]  - This game appears to support MXP (Mud eXtension Protocol), but has not turned it on properly. MXP processing has been automatically enabled for clickable links, room "
                   "info, and richer interactions. You can disable this setting in Settings > Special Options."));
}

// Maps a character set offered in an RFC 2066 CHARSET REQUEST, upper-cased by the
// caller, onto the name Mudlet knows it by - which is always one setEncoding()
// accepts - or an empty value if Mudlet cannot use it. The "M_" prefix some of
// Mudlet's own codecs carry is not part of a name a server would offer, so
// encodingChanged() is left to put it back on.
QByteArray cTelnet::encodingForCharacterSet(const QByteArray& characterSet) const
{
    if (mAcceptableEncodings.contains(characterSet) || mAcceptableEncodings.contains("M_" + characterSet)) {
        return characterSet;
    }

    // RFC 2066 has servers offer IANA registered names, and a name may be offered
    // by any of its registered aliases - or by the codec name of the language the
    // server is written in, such as Python's "cp1252" or "latin1":
    static const QHash<QByteArray, QByteArray> aliases = {
            {"UTF8", "UTF-8"},          {"CSUTF8", "UTF-8"},        {"ANSI_X3.4-1968", "ASCII"},
            {"ISO646-US", "ASCII"},     {"LATIN1", "ISO 8859-1"},   {"L1", "ISO 8859-1"},
            {"IBM819", "ISO 8859-1"},   {"CP819", "ISO 8859-1"},    {"LATIN2", "ISO 8859-2"},
            {"L2", "ISO 8859-2"},       {"LATIN3", "ISO 8859-3"},   {"L3", "ISO 8859-3"},
            {"LATIN4", "ISO 8859-4"},   {"L4", "ISO 8859-4"},       {"CYRILLIC", "ISO 8859-5"},
            {"ARABIC", "ISO 8859-6"},   {"GREEK", "ISO 8859-7"},    {"HEBREW", "ISO 8859-8"},
            {"LATIN5", "ISO 8859-9"},   {"L5", "ISO 8859-9"},       {"LATIN6", "ISO 8859-10"},
            {"L6", "ISO 8859-10"},      {"LATIN7", "ISO 8859-13"},  {"L7", "ISO 8859-13"},
            {"LATIN8", "ISO 8859-14"},  {"L8", "ISO 8859-14"},      {"LATIN-9", "ISO 8859-15"},
            {"LATIN9", "ISO 8859-15"},  {"L9", "ISO 8859-15"},      {"LATIN10", "ISO 8859-16"},
            {"L10", "ISO 8859-16"},     {"IBM437", "CP437"},        {"437", "CP437"},
            {"IBM850", "CP850"},        {"850", "CP850"},           {"IBM866", "CP866"},
            {"866", "CP866"},           {"IBM869", "CP869"},        {"869", "CP869"},
            {"CP1250", "WINDOWS-1250"}, {"CP1251", "WINDOWS-1251"}, {"CP1252", "WINDOWS-1252"},
            {"CP1253", "WINDOWS-1253"}, {"CP1254", "WINDOWS-1254"}, {"CP1255", "WINDOWS-1255"},
            {"CP1256", "WINDOWS-1256"}, {"CP1257", "WINDOWS-1257"}, {"CP1258", "WINDOWS-1258"},
            {"MAC", "MACINTOSH"},       {"SHIFT-JIS", "SHIFT_JIS"}, {"SJIS", "SHIFT_JIS"},
            {"MS_KANJI", "SHIFT_JIS"},  {"EUCJP", "EUC-JP"},        {"EUCKR", "EUC-KR"},
            {"CP936", "GBK"},           {"MS936", "GBK"},           {"WINDOWS-936", "GBK"},
            {"BIG-5", "BIG5"},
    };
    if (const auto alias = aliases.constFind(characterSet); alias != aliases.cend()) {
        return encodingForCharacterSet(alias.value());
    }

    if (characterSet.contains("ASCII")) { // Accept variants of ASCII
        return QByteArrayLiteral("ASCII");
    }

    // "ISO ####-#" is the spelling TEncodingTable::csmEncodings is keyed by, so
    // fold the "ISO-####-#" and "ISO####-#" ones a server may use onto it:
    if (characterSet.startsWith("ISO-") && mAcceptableEncodings.contains("ISO " + characterSet.mid(4))) {
        return "ISO " + characterSet.mid(4);
    }

    if (characterSet.startsWith("ISO") && !characterSet.startsWith("ISO ") && mAcceptableEncodings.contains("ISO " + characterSet.mid(3))) {
        return "ISO " + characterSet.mid(3);
    }

    // The IANA name proper, e.g. "ISO_8859-1:1987", with its optional year
    if (characterSet.startsWith("ISO_8859-")) {
        const QByteArray encoding = "ISO " + characterSet.mid(4).split(':').constFirst();
        if (mAcceptableEncodings.contains(encoding)) {
            return encoding;
        }
    }

    return {};
}

void cTelnet::processTelnetCommand(const std::string& telnetCommand)
{
    // Ensure telnetCommand has sufficient length before accessing indices
    if (telnetCommand.size() < 2) {
        QString debugInfo = formatShortTelnetCommand(telnetCommand, QString());
        qDebug() << "WARNING: telnetCommand too short (size:" << telnetCommand.size() << "), ignoring -" << debugInfo;
        return;
    }

    char ch = telnetCommand[1];
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 2)
    QString commandType;
    switch (ch) {
    case TN_EOR:
        commandType = QLatin1String("EOR");
        break;
    case TN_SE:
        commandType = QLatin1String("SE");
        break;
    case TN_NOP:
        commandType = QLatin1String("NOP");
        break;
    case TN_DM: // Data Mark
        commandType = QLatin1String("DM");
        break;
    case TN_BRK: // Break
        commandType = QLatin1String("BRK");
        break;
    case TN_IP: // Interupt Process
        commandType = QLatin1String("IP");
        break;
    case TN_AO: // Abort Output
        commandType = QLatin1String("AO");
        break;
    case TN_AYT:
        commandType = QLatin1String("AYT");
        break;
    case TN_EC: // Erase character
        commandType = QLatin1String("EC");
        break;
    case TN_EL: // Erase line
        commandType = QLatin1String("EL");
        break;
    case TN_GA:
        commandType = QLatin1String("GA");
        break;
    case TN_SB:
        commandType = QLatin1String("SB");
        break;
    case TN_WILL:
        commandType = QLatin1String("WILL");
        break;
    case TN_WONT:
        commandType = QLatin1String("WONT");
        break;
    case TN_DO:
        commandType = QLatin1String("DO");
        break;
    case TN_DONT:
        commandType = QLatin1String("DONT");
        break;
    case TN_IAC:
        // Probably won't be seen as it will be stripped off in order for this
        // method to have been called (it'll be in telnetCommand[0])
        commandType = QLatin1String("IAC");
        break;
    default:
        commandType = QString::number((quint8)ch);
    }
    if (telnetCommand.size() > 2) {
        qDebug() << "SERVER sent telnet (" << telnetCommand.size() << " bytes):" << commandType << " + " << decodeOption(telnetCommand[2]);
    } else {
        qDebug() << "SERVER sent telnet (" << telnetCommand.size() << " bytes):" << commandType;
    }
#endif

    unsigned char option;
    switch (ch) {
    case TN_GA:
    case TN_EOR: {
        // Some games end each prompt with both EOR and GA, which ends it once
        if (mPromptEndedBy == (ch == TN_GA ? TN_EOR : TN_GA)) {
            forgetPromptEnd();
            break;
        }
        mPromptEndedBy = ch;
        recvdGA = true;
        break;
    }
    case TN_AYT: {
        // This will be unaffected by the Mud Server encoding setting:
        std::string output = "YES";
        socketOutRaw(output);
        break;
    }
    case TN_WILL: {
        //server wants to enable some option (or he sends a timing-mark)...
        if (telnetCommand.size() < 3) {
            QString debugInfo = formatShortTelnetCommand(telnetCommand, "WILL");
            qDebug() << "WARNING: TN_WILL command too short (size:" << telnetCommand.size() << "), ignoring -" << debugInfo;
            return;
        }
        option = telnetCommand[2];
        trackKaVirNegotiation(option); // Track for KaVir protocol
        const auto idxOption = static_cast<size_t>(option);
        heAnnouncedState.set(idxOption);
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 1)
        qDebug().nospace().noquote() << "Server sent telnet IAC WILL " << decodeOption(option);
#endif

        if (option == OPT_EOR) {
            //EOR support (END OF RECORD=TN_GA)
            qDebug() << "EOR enabled";
            sendTelnetOption(TN_DO, OPT_EOR);
            break;
        }

        if (option == OPT_NEW_ENVIRON) {
            // NEW_ENVIRON support per https://www.rfc-editor.org/rfc/rfc1572.txt
            if (!mpHost->mEnableNEWENVIRON) { // We DONT welcome the WILL
                sendTelnetOption(TN_DONT, option);

                if (enableNewEnviron) {
                    raiseProtocolEvent("sysProtocolDisabled", "NEW_ENVIRON");
                }

                enableNewEnviron = false;
            } else {
                sendTelnetOption(TN_DO, OPT_NEW_ENVIRON);
                enableNewEnviron = true; // We negotiated, the game server is welcome to SEND now
                qDebug() << "NEW_ENVIRON enabled";
                raiseProtocolEvent("sysProtocolEnabled", "NEW_ENVIRON");
            }

            break;
        }

        if (option == OPT_CHARSET) {
            // CHARSET support per https://tools.ietf.org/html/rfc2066
            if (!mpHost->mEnableCHARSET) { // We DONT welcome the WILL
                sendTelnetOption(TN_DONT, option);

                if (enableCHARSET) {
                    raiseProtocolEvent("sysProtocolDisabled", "CHARSET");
                }

                enableCHARSET = false;
            } else {
                sendTelnetOption(TN_DO, OPT_CHARSET);
                enableCHARSET = true; // We negotiated, the game server is welcome to REQUEST now
                qDebug() << "CHARSET enabled";
                raiseProtocolEvent("sysProtocolEnabled", "CHARSET");
            }

            break;
        }

        if (option == OPT_MSDP) {
            //MSDP support
            if (!mpHost->mEnableMSDP) {
                sendTelnetOption(TN_DONT, OPT_MSDP);

                if (enableMSDP) {
                    raiseProtocolEvent("sysProtocolDisabled", "MSDP");
                }

                enableMSDP = false;
                break;
            }
            std::string output;

            enableMSDP = true;
            sendTelnetOption(TN_DO, OPT_MSDP);
            //need to send MSDP start sequence: IAC   SB MSDP MSDP_VAR "LIST" MSDP_VAL "COMMANDS" IAC SE
            //NOTE: MSDP does not need quotes for string/vals
            output += TN_IAC;
            output += TN_SB;
            output += OPT_MSDP;
            output += MSDP_VAR;
            output += "LIST";
            output += MSDP_VAL;
            output += "COMMANDS";
            output += TN_IAC;
            output += TN_SE;
            // This will be unaffected by Mud Server encoding:
            socketOutRaw(output);

            // send client configurable variables e.g.
            // IAC SB MSDP MSDP_VAR "CLIENT_NAME" MSDP_VAL "Mudlet" MSDP_VAR "CLIENT_VERSION" MSDP_VAL "4.19" IAC SE
            output = TN_IAC;
            output += TN_SB;
            output += OPT_MSDP;
            output += MSDP_VAR;
            output += "CLIENT_NAME";
            output += MSDP_VAL;
            output += MudletApp::clientName().toStdString();
            output += MSDP_VAR;
            output += "CLIENT_VERSION";
            output += MSDP_VAL;
            output += encodeAndCookBytes(std::string(APP_VERSION) + MudletApp::buildSuffix().toUtf8().constData());
            output += TN_IAC;
            output += TN_SE;
            socketOutRaw(output);
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 1)
            qDebug() << "WE send telnet IAC DO MSDP";
#endif
            raiseProtocolEvent("sysProtocolEnabled", "MSDP");
            break;
        }

        if (option == OPT_ATCP) {
            // ATCP support
            if (mpHost->mEnableGMCP) {
                sendTelnetOption(TN_DONT, OPT_ATCP);

                if (enableATCP) {
                    raiseProtocolEvent("sysProtocolDisabled", "ATCP");
                }

                enableATCP = false;
                break;
            }

            qDebug() << "ATCP enabled";
            enableATCP = true;
            sendTelnetOption(TN_DO, OPT_ATCP);

            std::string output;
            output += TN_IAC;
            output += TN_SB;
            output += OPT_ATCP;
            std::string atcpOptions = std::string("hello ") + MudletApp::clientName().toStdString() + " " + APP_VERSION + MudletApp::buildSuffix().toUtf8().constData()
                                      + "\ncomposer 1\nchar_vitals 1\nroom_brief 1\nroom_exits 1\nmap_display 1\n";
            output += encodeAndCookBytes(atcpOptions);
            output += TN_IAC;
            output += TN_SE;
            socketOutRaw(output);

            raiseProtocolEvent("sysProtocolEnabled", "ATCP");
            break;
        }

        if (option == OPT_GMCP) {
            if (!mpHost->mEnableGMCP) {
                sendTelnetOption(TN_DONT, OPT_GMCP);

                if (enableGMCP) {
                    raiseProtocolEvent("sysProtocolDisabled", "GMCP");
                }

                enableGMCP = false;
                break;
            }

            enableGMCP = true;
            sendTelnetOption(TN_DO, OPT_GMCP);
            qDebug() << "GMCP enabled";

            std::string output;
            output = TN_IAC;
            output += TN_SB;
            output += OPT_GMCP;
            output += coreHelloMessage(MudletApp::buildSuffix());
            output += TN_IAC;
            output += TN_SE;
            socketOutRaw(output);

            output = TN_IAC;
            output += TN_SB;
            output += OPT_GMCP;
            {
                std::string supportsList = R"(Core.Supports.Set [ "Char 1", "Char.Skills 1", "Char.Items 1", "Room 1", "IRE.Rift 1", "IRE.Composer 1")";
                if (mpHost->mDiscordMode == Host::DiscordShowGameDetails && Discord::self()->libraryLoaded()) {
                    supportsList += R"(, "External.Discord 1")";
                }
                supportsList += R"(, "Client.Media 2", "Char.Login 2"])";
                output += supportsList;
            }
            output += TN_IAC;
            output += TN_SE;
            socketOutRaw(output);

            if (mpHost->mDiscordMode == Host::DiscordShowGameDetails && Discord::self()->libraryLoaded()) {
                sendDiscordHello();
                sendDiscordGet();
            }

            raiseProtocolEvent("sysProtocolEnabled", "GMCP");
            break;
        }

        if (option == OPT_MSSP) {
            if (!mpHost->mEnableMSSP) {
                sendTelnetOption(TN_DONT, OPT_MSSP);

                if (enableMSSP) {
                    raiseProtocolEvent("sysProtocolDisabled", "MSSP");
                }

                enableMSSP = false;
                break;
            }

            enableMSSP = true;
            sendTelnetOption(TN_DO, OPT_MSSP);
            qDebug() << "MSSP enabled";
            raiseProtocolEvent("sysProtocolEnabled", "MSSP");
            break;
        }

        if (option == OPT_MSP) {
            if (!mpHost->mEnableMSP) {
                sendTelnetOption(TN_DONT, OPT_MSP);

                if (enableMSP) {
                    raiseProtocolEvent("sysProtocolDisabled", "MSP");
                }

                enableMSP = false;
                break;
            }

            enableMSP = true;
            sendTelnetOption(TN_DO, OPT_MSP);
            qDebug() << "MSP enabled";
            raiseProtocolEvent("sysProtocolEnabled", "MSP");
            break;
        }

        if (option == OPT_MXP) {
            if (!mpHost->mEnableMXP) {
                sendTelnetOption(TN_DONT, OPT_MXP);

                if (!mpHost->getForceMXPProcessorOn()) {
                    mpHost->mMxpProcessor.disable();
                }

                if (enableMXP) {
                    raiseProtocolEvent("sysProtocolDisabled", "MXP");
                }

                enableMXP = false;
                break;
            }

            switchMxpOn();
            sendTelnetOption(TN_DO, OPT_MXP);

            qDebug() << "MXP enabled";
            raiseProtocolEvent("sysProtocolEnabled", "MXP");
            break;
        }

        if (option == OPT_102) {
            // Aardwulf channel 102 support
            qDebug() << "Aardwulf channel 102 support enabled";
            enableChannel102 = true;
            sendTelnetOption(TN_DO, OPT_102);
            raiseProtocolEvent("sysProtocolEnabled", "channel102");
            break;
        }

        if (option == OPT_SUPPRESS_GO_AHEAD) {
            sendTelnetOption(TN_DONT, option);
            hisOptionState[idxOption] = false;
            mServerRequestedSGA = true;
            qDebug() << "SUPPRESS-GO-AHEAD: Rejected (Mudlet operates in line mode only)";
            raiseProtocolEvent("sysProtocolRejected", "SUPPRESS_GO_AHEAD");
            break;
        }

        if (option == OPT_LINEMODE) {
            sendTelnetOption(TN_DONT, option);
            hisOptionState[idxOption] = false;
            qDebug() << "LINEMODE: Server's WILL rejected (Mudlet operates in line mode only)";
            raiseProtocolEvent("sysProtocolRejected", "LINEMODE");
            break;
        }

        heAnnouncedState[idxOption] = true;
        if (triedToEnable[idxOption]) {
            hisOptionState[idxOption] = true;
            triedToEnable[idxOption] = false;
        } else {
            if (!hisOptionState.test(idxOption)) {
                //only if this is not set; if it's set, something's wrong with the server
                //(according to telnet specification, option announcement may not be
                //unless explicitly requested)

                if (option == OPT_ECHO) {
                    // Counted, never refused: refusing ECHO is what keeps the password box shut
                    checkEchoAnomalyPattern();
                    sendTelnetOption(TN_DO, option);
                    hisOptionState[idxOption] = true;
                    mpHost->setRemoteEchoingActive(true);
                    qDebug() << "ECHO: Server requesting password mode - enabling content preservation";

                    // The safety timeout against a game that never sends WONT ECHO is
                    // started by the masked line the player sends, not by this prompt -
                    // see restartPasswordMaskTimeout().
                } else if (option == OPT_STATUS || option == OPT_TERMINAL_TYPE) {
                    sendTelnetOption(TN_DO, option);
                    hisOptionState.set(idxOption);
                } else if (option == OPT_NAWS) {
                    if (mpHost->mEnableNAWS) {
                        sendTelnetOption(TN_DO, option);
                        hisOptionState.set(idxOption);
                        qDebug() << "NAWS enabled";
                        raiseProtocolEvent("sysProtocolEnabled", "NAWS");
                    } else {
                        sendTelnetOption(TN_DONT, option);
                        hisOptionState.reset(idxOption);
                        raiseProtocolEvent("sysProtocolDisabled", "NAWS");
                    }
                } else if ((option == OPT_COMPRESS) || (option == OPT_COMPRESS2)) {
                    //these are handled separately, as they're a bit special
                    if (mpHost->mFORCE_NO_COMPRESSION) {
                        sendTelnetOption(TN_DONT, option);
                        hisOptionState.reset(idxOption);
                        qDebug().nospace().noquote() << "Rejecting MCCP v" << (option == OPT_COMPRESS ? "1" : "2") << ", because the 'Force compression off' option is enabled.";
                    } else if ((option == OPT_COMPRESS) && (hisOptionState.test(static_cast<size_t>(OPT_COMPRESS2)))) {
                        //protocol says: reject MCCP v1 if you have previously accepted MCCP v2...
                        sendTelnetOption(TN_DONT, option);
                        hisOptionState.reset(idxOption);
                        qDebug() << "Rejecting MCCP v1, because v2 has already been negotiated.";
                    } else {
                        sendTelnetOption(TN_DO, option);
                        hisOptionState.set(idxOption);
                        //inform MCCP object about the change
                        if (option == OPT_COMPRESS) {
                            mMCCP_version_1 = true;
                            qDebug() << "MCCP v1 negotiated.";
                        } else {
                            mMCCP_version_2 = true;
                            qDebug() << "MCCP v2 negotiated!";
                        }
                    }
                } else if (supportedTelnetOptions.contains(option)) {
                    sendTelnetOption(TN_DO, option);
                    hisOptionState.set(idxOption);
                } else {
                    sendTelnetOption(TN_DONT, option);
                    hisOptionState.reset(idxOption);
                }
            }
        }
        break;
    }

    case TN_WONT: {
        //server refuses to enable some option
        if (telnetCommand.size() < 3) {
            QString debugInfo = formatShortTelnetCommand(telnetCommand, "WONT");
            qDebug() << "WARNING: TN_WONT command too short (size:" << telnetCommand.size() << "), ignoring -" << debugInfo;
            return;
        }
        option = telnetCommand[2];
        const auto idxOption = static_cast<size_t>(option);
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 1)
        qDebug().nospace().noquote() << "Server sent telnet IAC WONT " << decodeOption(option);
#endif
        if (triedToEnable.test(idxOption)) {
            hisOptionState.reset(idxOption);
            triedToEnable.reset(idxOption);
            heAnnouncedState.set(idxOption);
        } else {
            if (option == OPT_NEW_ENVIRON) {
                // NEW_ENVIRON got turned off
                enableNewEnviron = false;
                raiseProtocolEvent("sysProtocolDisabled", "NEW_ENVIRON");
            }

            if (option == OPT_CHARSET) {
                // CHARSET got turned off per https://tools.ietf.org/html/rfc2066
                enableCHARSET = false;
                raiseProtocolEvent("sysProtocolDisabled", "CHARSET");
            }

            if (option == OPT_MSDP) {
                // MSDP got turned off
                enableMSDP = false;
                raiseProtocolEvent("sysProtocolDisabled", "MSDP");
            }

            if (option == OPT_ATCP) {
                // ATCP got turned off
                enableATCP = false;
                raiseProtocolEvent("sysProtocolDisabled", "ATCP");
            }

            if (option == OPT_GMCP) {
                // GMCP got turned off
                enableGMCP = false;
                raiseProtocolEvent("sysProtocolDisabled", "GMCP");
            }

            if (option == OPT_MSSP) {
                // MSSP got turned off
                enableMSSP = false;
                raiseProtocolEvent("sysProtocolDisabled", "MSSP");
            }

            if (option == OPT_MSP) {
                // MSP got turned off
                enableMSP = false;
                raiseProtocolEvent("sysProtocolDisabled", "MSP");
            }

            if (option == OPT_MXP) {
                // MXP got turned off
                enableMXP = false;

                if (!mpHost->getForceMXPProcessorOn()) {
                    mpHost->mMxpProcessor.disable();
                }

                raiseProtocolEvent("sysProtocolDisabled", "MXP");
            }

            if (option == OPT_102) {
                // channel 102 support
                enableChannel102 = false;
                raiseProtocolEvent("sysProtocolDisabled", "channel102");
            }

            //send DONT if needed (see RFC 854 for details)
            if (hisOptionState.test(idxOption) || (heAnnouncedState.test(idxOption))) {
                sendTelnetOption(TN_DONT, option);
                hisOptionState.reset(idxOption);

                if (option == OPT_ECHO) {
                    // Whatever prompt the auto-login's password step found masked is over with
                    // this - see sendOutstandingAutoLoginPassword()
                    mAutoLoginPasswordMaskWithdrawn = true;
                    checkEchoAnomalyPattern();
                    // Cancel any pending password mode timeout since we got the proper WONT ECHO
                    if (mTimerPasswordModeTimeout) {
                        mTimerPasswordModeTimeout->stop();
                    }
                    // The server released ECHO right after the masked line, so this was a
                    // transient password prompt, not character-at-a-time mode: cancel detection.
                    if (mTimerCharacterModeDetect) {
                        mTimerCharacterModeDetect->stop();
                    }
                    mpHost->gameReleasedRemoteEcho();
                    qDebug() << "ECHO: Server ending password mode - restoring normal operation and preserved content";
                }

                if (option == OPT_COMPRESS) {
                    mMCCP_version_1 = false;
                    qDebug() << "MCCP v1 disabled !";
                }
                if (option == OPT_COMPRESS2) {
                    mMCCP_version_2 = false;
                    qDebug() << "MCCP v2 disabled !";
                }
            }
            heAnnouncedState.set(idxOption);
        }
        break;
    }

    case TN_DO: {
        //server wants us to enable some option
        if (telnetCommand.size() < 3) {
            QString debugInfo = formatShortTelnetCommand(telnetCommand, "DO");
            qDebug() << "WARNING: TN_DO command too short (size:" << telnetCommand.size() << "), ignoring -" << debugInfo;
            return;
        }
        option = telnetCommand[2];
        trackKaVirNegotiation(option); // Track for KaVir protocol
        const auto idxOption = static_cast<size_t>(option);
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 1)
        qDebug().nospace().noquote() << "Server sent telnet IAC DO " << decodeOption(option);
#endif

        if (option == OPT_NEW_ENVIRON) {
            // NEW_ENVIRON support per https://www.rfc-editor.org/rfc/rfc1572.txt
            if (!mpHost->mEnableNEWENVIRON) { // We WONT welcome the DO
                sendTelnetOption(TN_WONT, option);

                if (enableNewEnviron) {
                    raiseProtocolEvent("sysProtocolDisabled", "NEW_ENVIRON");
                }

                enableNewEnviron = false;
            } else { // We have already negotiated the use of the option by us (We WILL welcome the DO)
                sendTelnetOption(TN_WILL, OPT_NEW_ENVIRON);
                enableNewEnviron = true; // We negotiated, the game server is welcome to SEND now
                qDebug() << "NEW_ENVIRON enabled";
                raiseProtocolEvent("sysProtocolEnabled", "NEW_ENVIRON");
            }

            break;
        }

        if (option == OPT_LINEMODE) {
            sendTelnetOption(TN_WONT, option);
            myOptionState[idxOption] = false;
            announcedState[idxOption] = true;
            qDebug() << "LINEMODE: Rejected (Mudlet operates in line mode only)";
            raiseProtocolEvent("sysProtocolRejected", "LINEMODE");
            break;
        }

        if (option == OPT_CHARSET) {
            // CHARSET support per https://tools.ietf.org/html/rfc2066
            if (!mpHost->mEnableCHARSET) { // We WONT welcome the DO
                sendTelnetOption(TN_WONT, option);

                if (enableCHARSET) {
                    raiseProtocolEvent("sysProtocolDisabled", "CHARSET");
                }

                enableCHARSET = false;
            } else { // We have already negotiated the use of the option by us (We WILL welcome the DO)
                sendTelnetOption(TN_WILL, OPT_CHARSET);
                enableCHARSET = true; // We negotiated, the game server is welcome to REQUEST now
                qDebug() << "CHARSET enabled";
                raiseProtocolEvent("sysProtocolEnabled", "CHARSET");
            }

            break;
        }

        if (option == OPT_MSDP) {
            if (mpHost->mEnableMSDP) {
                enableMSDP = true;
                sendTelnetOption(TN_WILL, OPT_MSDP);
                raiseProtocolEvent("sysProtocolEnabled", "MSDP");
            } else {
                sendTelnetOption(TN_WONT, OPT_MSDP);

                if (enableMSDP) {
                    raiseProtocolEvent("sysProtocolDisabled", "MSDP");
                }

                enableMSDP = false;
            }
            break;
        }

        if (option == OPT_ATCP) {
            if (!mpHost->mEnableGMCP) {
                enableATCP = true;
                sendTelnetOption(TN_WILL, OPT_ATCP);
                raiseProtocolEvent("sysProtocolEnabled", "ATCP");
            } else {
                sendTelnetOption(TN_WONT, OPT_ATCP);

                if (enableATCP) {
                    raiseProtocolEvent("sysProtocolDisabled", "ATCP");
                }

                enableATCP = false;
            }
            break;
        }

        if (option == OPT_GMCP) {
            if (mpHost->mEnableGMCP) {
                enableGMCP = true;
                sendTelnetOption(TN_WILL, OPT_GMCP);
                raiseProtocolEvent("sysProtocolEnabled", "GMCP");
            } else {
                sendTelnetOption(TN_WONT, OPT_GMCP);

                if (enableGMCP) {
                    raiseProtocolEvent("sysProtocolDisabled", "GMCP");
                }

                enableGMCP = false;
            }
            break;
        }

        if (option == OPT_MSSP) {
            if (mpHost->mEnableMSSP) {
                enableMSSP = true;
                sendTelnetOption(TN_WILL, OPT_MSSP);
                raiseProtocolEvent("sysProtocolEnabled", "MSSP");
            } else {
                sendTelnetOption(TN_WONT, OPT_MSSP);

                if (enableMSSP) {
                    raiseProtocolEvent("sysProtocolDisabled", "MSSP");
                }

                enableMSSP = false;
            }
            break;
        }

        if (option == OPT_MSP) {
            if (mpHost->mEnableMSP) {
                enableMSP = true;
                sendTelnetOption(TN_WILL, OPT_MSP);
                raiseProtocolEvent("sysProtocolEnabled", "MSP");
            } else {
                sendTelnetOption(TN_WONT, OPT_MSP);

                if (enableMSP) {
                    raiseProtocolEvent("sysProtocolDisabled", "MSP");
                }

                enableMSP = false;
            }
            break;
        }

        if (option == OPT_MXP) {
            if (mpHost->mEnableMXP) {
                switchMxpOn();
                sendTelnetOption(TN_WILL, OPT_MXP);
                raiseProtocolEvent("sysProtocolEnabled", "MXP");
            } else {
                sendTelnetOption(TN_WONT, OPT_MXP);

                if (!mpHost->getForceMXPProcessorOn()) {
                    mpHost->mMxpProcessor.disable();
                }

                if (enableMXP) {
                    raiseProtocolEvent("sysProtocolDisabled", "MXP");
                }

                enableMXP = false;
            }
            break;
        }

        if (option == OPT_102) {
            // channel 102 support
            enableChannel102 = true;
            sendTelnetOption(TN_WILL, OPT_102);
            raiseProtocolEvent("sysProtocolEnabled", "channel102");
            break;
        }

        if (option == OPT_TIMING_MARK) {
            // See https://www.rfc-editor.org/rfc/rfc860.txt
            qDebug() << "We have received a DO TIMING_MARK request, sending a WONT as we do not actually do anything with it but even that can be useful to the sender.";
            sendTelnetOption(TN_WONT, option);
        } else if (!myOptionState.test(idxOption)) {
            // only if the option is currently disabled

            if (option == OPT_STATUS || option == OPT_TERMINAL_TYPE || (option == OPT_NAWS && mpHost->mEnableNAWS)) {
                if (option == OPT_STATUS) {
                    qDebug() << "We ARE willing to enable telnet option STATUS";
                }

                if (option == OPT_TERMINAL_TYPE) {
                    qDebug() << "TERMINAL_TYPE enabled";
                }

                if (option == OPT_NAWS) {
                    qDebug() << "NAWS enabled";
                    raiseProtocolEvent("sysProtocolEnabled", "NAWS");
                }

                sendTelnetOption(TN_WILL, option);
                myOptionState.set(idxOption);
            } else if (option == OPT_NAWS && !mpHost->mEnableNAWS) {
                qDebug() << "NAWS disabled (user preference)";
                sendTelnetOption(TN_WONT, option);
                myOptionState.reset(idxOption);
                raiseProtocolEvent("sysProtocolDisabled", "NAWS");
            } else {
                qDebug() << "We are NOT WILLING to enable this telnet option.";
                sendTelnetOption(TN_WONT, option);
                myOptionState.reset(idxOption);
            }
            announcedState.set(idxOption);
        }
        if (option == OPT_NAWS) {
            //NAWS
            // Ensure that the stored copies of the screen dimensions have been
            // reset before we do this so that they are different from real,
            // used values:
            mNaws_x = 0;
            mNaws_y = 0;
            // Answer the negotiation itself rather than going through the
            // resize debounce: the game asked for the size now, and games that
            // draw their login screen from it get one chance to be told.
            sendCurrentNAWS();
        }
        break;
    }
    case TN_DONT: {
        //only respond if value changed or if this option has not been announced yet
        if (telnetCommand.size() < 3) {
            QString debugInfo = formatShortTelnetCommand(telnetCommand, "DONT");
            qDebug() << "WARNING: TN_DONT command too short (size:" << telnetCommand.size() << "), ignoring -" << debugInfo;
            return;
        }
        option = telnetCommand[2];
        const auto idxOption = static_cast<size_t>(option);
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 1)
        qDebug().nospace().noquote() << "Server sent telnet IAC DONT " << decodeOption(option);
#endif

        if (option == OPT_NEW_ENVIRON) {
            // NEW_ENVIRON got turned off
            enableNewEnviron = false;
            raiseProtocolEvent("sysProtocolDisabled", "NEW_ENVIRON");
        }

        if (option == OPT_CHARSET) {
            // CHARSET got turned off per https://tools.ietf.org/html/rfc2066
            enableCHARSET = false;
            raiseProtocolEvent("sysProtocolDisabled", "CHARSET");
        }

        if (option == OPT_MSDP) {
            // MSDP got turned off
            enableMSDP = false;
            raiseProtocolEvent("sysProtocolDisabled", "MSDP");
        }

        if (option == OPT_ATCP) {
            // ATCP got turned off
            enableATCP = false;
            raiseProtocolEvent("sysProtocolDisabled", "ATCP");
        }

        if (option == OPT_GMCP) {
            // GMCP got turned off
            enableGMCP = false;
            raiseProtocolEvent("sysProtocolDisabled", "GMCP");
        }

        if (option == OPT_MSSP) {
            // MSSP got turned off
            enableMSSP = false;
            raiseProtocolEvent("sysProtocolDisabled", "MSSP");
        }

        if (option == OPT_MSP) {
            // MSP got turned off
            enableMSP = false;
            raiseProtocolEvent("sysProtocolDisabled", "MSP");
        }

        if (option == OPT_MXP) {
            // MXP got turned off
            enableMXP = false;

            if (!mpHost->getForceMXPProcessorOn()) {
                mpHost->mMxpProcessor.disable();
            }

            raiseProtocolEvent("sysProtocolDisabled", "MXP");
        }

        if (option == OPT_102) {
            // channel 102 support
            enableChannel102 = false;
            raiseProtocolEvent("sysProtocolDisabled", "channel102");
        }

        // MTTS: a game sends DONT then DO TTYPE around a copyover to restart the
        // cycle, and its first SEND after that expects the client name again
        if (option == OPT_TERMINAL_TYPE) {
            mCycleCountMTTS = 0;
        }

        if (myOptionState.test(idxOption) || (!announcedState.test(idxOption))) {
            sendTelnetOption(TN_WONT, option);
            announcedState.set(idxOption);
        }
        myOptionState.reset(idxOption);
        break;
    }

    case TN_SB: {
        if (telnetCommand.size() < 3) {
            qDebug() << "WARNING: TN_SB command too short (size:" << telnetCommand.size() << "), ignoring";
            return;
        }
        option = telnetCommand[2];

        // NEW_ENVIRON. The negotiated flag alone is not enough: turning the
        // preference off mid-session leaves the option negotiated, and answering
        // a SEND then hands the game the variables the player just withheld. The
        // INFO path gates on the same pair, so both halves stop together.
        if (option == OPT_NEW_ENVIRON && enableNewEnviron && mpHost->mEnableNEWENVIRON) {
            QByteArray payload = QByteArray::fromRawData(telnetCommand.c_str(), telnetCommand.size());

            if (telnetCommand.size() < 6) {
                return; // Invalid NEW_ENVIRON syntax
            }

            // Trim off the Telnet suboption bytes from beginning (3) and end (2)
            payload = payload.mid(3, static_cast<int>(payload.size()) - 5);

            if (mpHost->mEnableMNES) {
                sendIsMNESValues(payload);
                return;
            }

            sendIsNewEnvironValues(payload);
            return;
        }

        // CHARSET
        if (option == OPT_CHARSET && enableCHARSET) {
            QByteArray payload = telnetCommand.c_str();

            if (payload.size() < 6) {
                return;
            }

            // Trim off the Telnet suboption bytes from beginning (3) and end (2)
            payload = payload.mid(3, static_cast<int>(payload.size()) - 5);

            // CHARSET support per https://tools.ietf.org/html/rfc2066
            if (telnetCommand[3] == CHARSET_REQUEST) {
                // No translate table support, so skip "[TTABLE]" and the version octet after it,
                // which follow the REQUEST byte still at the front of the payload
                if (payload.sliced(1).startsWith("[TTABLE]")) {
                    payload.remove(1, 9);
                }

                // A request is the separator character followed by at least one
                // character set name; anything shorter has nothing on offer, and
                // reading a separator out of it would be past the end of it.
                const auto characterSetList = payload.size() >= 2 ? payload.split(payload[1]) : QList<QByteArray>{};
                // An acceptance has to name a character set from the request, so
                // keep the offer verbatim alongside the name Mudlet knows it by:
                QByteArray acceptedCharacterSet;
                QByteArray acceptedEncoding;
                // An empty mEncoding is how ASCII is held, and Mudlet's own codecs
                // carry an "M_" prefix that no server spells out:
                const QByteArray currentEncoding = mEncoding.isEmpty() ? QByteArrayLiteral("ASCII") : (mEncoding.startsWith("M_") ? mEncoding.mid(2) : mEncoding);

                // RFC 2066 leaves the choice from the offered list to us, so keep the
                // encoding in use when it is on offer and only fall back to the first
                // name recognised. Taking that first name outright lets a game that
                // lists e.g. ASCII ahead of UTF-8 downgrade a UTF-8 profile: that is
                // saved to the profile, drops the UTF-8 bit from the MTTS bitvector -
                // so games stop sending anything outside ASCII - and renders what they
                // do send as mojibake.
                for (const QByteArray& offer : characterSetList) {
                    const QByteArray encoding = encodingForCharacterSet(offer.toUpper());

                    if (encoding.isEmpty()) {
                        continue;
                    }

                    if (acceptedCharacterSet.isEmpty()) {
                        acceptedCharacterSet = offer;
                        acceptedEncoding = encoding;
                    }

                    if (encoding == currentEncoding) {
                        acceptedCharacterSet = offer;
                        acceptedEncoding = encoding;
                        break;
                    }
                }

                std::string output;
                output += TN_IAC;
                output += TN_SB;
                output += OPT_CHARSET;

                if (!acceptedCharacterSet.isEmpty()) {
                    setEncoding(acceptedEncoding, true);
                    qDebug() << "Game changed encoding to" << acceptedEncoding;

                    output += CHARSET_ACCEPTED;
                    output += encodeAndCookBytes(acceptedCharacterSet.toStdString());
                } else {
                    output += CHARSET_REJECTED;
                }

                output += TN_IAC;
                output += TN_SE;
                socketOutRaw(output);
            } else if (telnetCommand[3] == CHARSET_ACCEPTED) {
                // Case unlikely.  Mudlet does not initiate negotiations yet.  Do nothing.
            } else if (telnetCommand[3] == CHARSET_REJECTED) {
                // Case unlikely.  Mudlet does not initiate negotiations yet.  Do nothing.
            } else if (telnetCommand[3] == CHARSET_TTABLE_IS) {
                // Mudlet does not support translate tables
                // Required to respond per the specification
                std::string output;
                output += TN_IAC;
                output += TN_SB;
                output += OPT_CHARSET;
                output += CHARSET_TTABLE_REJECTED;
                output += TN_IAC;
                output += TN_SE;
                socketOutRaw(output);
            }

            return;
        }

        // MSDP
        if (option == OPT_MSDP) {
            // Using a QByteArray means there is no consideration of encoding
            // used - it is just bytes...
            QByteArray rawData = telnetCommand.c_str();

            if (telnetCommand.size() < 6) {
                return;
            }

            // rawData is in the Mud Server's encoding, trim off the Telnet suboption
            // bytes from beginning (3) and end (2):
            rawData = rawData.mid(3, static_cast<int>(rawData.size()) - 5);
            mpHost->mLuaInterpreter.msdp2Lua(rawData.constData());
            return;
        }

        // ATCP
        if (option == OPT_ATCP) {
            QByteArray payload = telnetCommand.c_str();
            if (payload.size() < 6) {
                return;
            }
            // payload is in the Mud Server's encoding, trim off the Telnet
            // suboption bytes from beginning (3) and end (2):
            payload = payload.mid(3, static_cast<int>(payload.size()) - 5);
            setATCPVariables(payload);

            if (payload.startsWith(QByteArray("Auth.Request"))) {
                std::string output;
                output += TN_IAC;
                output += TN_SB;
                output += OPT_ATCP;
                // MudletApp::buildSuffix() *could* be a non-ASCII UTF-8 string:
                std::string atcpOptions = std::string("hello ") + MudletApp::clientName().toStdString() + " " + APP_VERSION + MudletApp::buildSuffix().toUtf8().constData()
                                          + "\ncomposer 1\nchar_vitals 1\nroom_brief 1\nroom_exits 1\nmap_display 1\n";
                output += encodeAndCookBytes(atcpOptions);
                output += TN_IAC;
                output += TN_SE;
                socketOutRaw(output);
            } else if (payload.toLower().startsWith(QByteArray("client.gui"))) {
                if (!mpHost->mAcceptServerGUI) {
                    return;
                }

                // payload is still in MUD server encoding at this point, this
                // will not be a problem for the previous string tests as those
                // both use ASCII characters that will not change if the
                // encoding is wrong.
                QString msg = decodeBytes(payload);
                QString version = msg.section(QChar::LineFeed, 0);
                version.remove(qsl("Client.GUI "), Qt::CaseInsensitive);
                version.replace(QChar::LineFeed, QChar::Space);
                version = version.section(QChar::Space, 0, 0);

                QString url = msg.section(QChar::LineFeed, 1);
                QString packageName = url.section(QLatin1Char('/'), -1);
                QString fileName = packageName;
                // As this is a file name it must be handled case insensitively to allow
                // for platforms which may not be case sensitive (MacOs!):
                packageName.remove(qsl(".zip"), Qt::CaseInsensitive);
                packageName.remove(qsl(".trigger"), Qt::CaseInsensitive);
                packageName.remove(qsl(".xml"), Qt::CaseInsensitive);
                packageName.remove(qsl(".mpackage"), Qt::CaseInsensitive);
                packageName.remove(QLatin1Char('/'));
                packageName.remove(QLatin1Char('\\'));
                packageName.remove(QLatin1Char('.'));

                handleGUIPackageOffer({packageName, fileName, url, version});
            }
            return;
        }

        // Original fix by CR, second revision by MH - To take out normal MCCP version 1 option and 2, no need for this. -MH
        // TODO: Remove these comments. Old boolean taken out for MCCP, and other options which were un-needed code. Rev.3 -MH //

        // GMCP
        if (option == OPT_GMCP) {
            // Measured from c_str(): a NUL ends the message
            const QByteArrayView payload(telnetCommand.c_str());
            if (payload.size() < 6) {
                return;
            }
            // strip <IAC><SB><201> from the front and <IAC><TN_SE> from the end
            setGMCPVariables(payload.sliced(3, payload.size() - 5));
            return;
        }

        // MSSP
        if (option == OPT_MSSP) {
            QByteArray payload = telnetCommand.c_str();
            if (payload.size() < 6) {
                return;
            }
            // payload is in the Mud Server's encoding, trim off the Telnet suboption
            // bytes from beginning (3) and end (2):
            payload = payload.mid(3, static_cast<int>(payload.size()) - 5);

            // strip first 3 characters to get rid of <IAC><SB><70>
            // and strip the last 2 characters to get rid of <IAC><TN_SE>
            setMSSPVariables(payload);
            return;
        }

        // MSP
        if (option == OPT_MSP) {
            QByteArray payload = telnetCommand.c_str();
            if (payload.size() < 6) {
                return;
            }
            // payload is in the Mud Server's encoding, trim off the Telnet suboption
            // bytes from beginning (3) and end (2):
            payload = payload.mid(3, static_cast<int>(payload.size()) - 5);

            // strip first 3 characters to get rid of <IAC><SB><90>
            // and strip the last 2 characters to get rid of <IAC><TN_SE>
            setMSPVariables(payload);
            return;
        }

        // Some servers require this subnegotiation before processing MXP escape sequences
        if (option == OPT_MXP) {
            if (mpHost->mEnableMXP) {
                switchMxpOn();
                qDebug() << "MXP enabled via subnegotiation";
                raiseProtocolEvent("sysProtocolEnabled", "MXP");
            }
            return;
        }

        if (option == OPT_102) {
            QByteArray payload = telnetCommand.c_str();
            if (payload.size() < 6) {
                return;
            }
            // payload is in the Mud Server's encoding, trim off the Telnet suboption
            // bytes from beginning (3) and end (2):
            payload = payload.mid(3, static_cast<int>(payload.size()) - 5);

            setChannel102Variables(payload);
            return;
        }

        switch (option) { //switch 2
        case OPT_STATUS: {
            if (telnetCommand.length() >= 6 && telnetCommand[3] == TNSB_SEND && telnetCommand[4] == TN_IAC && telnetCommand[5] == TN_SE) {
                //request to send all enabled commands; if server sends his
                //own list of commands, we just ignore it (well, he shouldn't
                //send anything, as we do not request anything, but there are
                //so many servers out there, that you can never be sure...)
                // FIXME: This is damaged at the moment as we do not properly take care of the bits for the protocols that we manage ourselves e.g. ATCP/GMCP/MSDP/MXP etc...
                std::string cmd;
                cmd += TN_IAC;
                cmd += TN_SB;
                cmd += OPT_STATUS;
                cmd += TNSB_IS;
                for (size_t i = 0; i < 256; ++i) {
                    if (myOptionState.test(i)) {
                        cmd += TN_WILL;
                        cmd += i;
                        if (i == static_cast<unsigned char>(TN_SE)) {
                            // Handle corner case where sub-option value is the same as TN_SE (240)
                            cmd += i;
                        }
                    }
                    if (hisOptionState.test(i)) {
                        cmd += TN_DO;
                        cmd += i;
                        if (i == static_cast<unsigned char>(TN_SE)) {
                            // Handle corner case where byte value is TN_SE
                            cmd += i;
                        }
                    }
                }
                cmd += TN_IAC;
                cmd += TN_SE;
                // This works as handling the status is exempt from the need to
                // escape values that would themselves be interpreted as Telnet
                // protocol bytes themselves - except for the corner case when
                // the sub-option is 240 as described in: RFC 859
                // https://tools.ietf.org/html/rfc859 :
                socketOutRaw(cmd);
            }
            break;
        }

        case OPT_TERMINAL_TYPE: {
            if (telnetCommand.length() >= 6 && telnetCommand[3] == TNSB_SEND && telnetCommand[4] == TN_IAC && telnetCommand[5] == TN_SE) {
                if (myOptionState.test(static_cast<size_t>(OPT_TERMINAL_TYPE))) {
                    std::string cmd;
                    cmd += TN_IAC;
                    cmd += TN_SB;
                    cmd += OPT_TERMINAL_TYPE;
                    cmd += TNSB_IS;

                    switch (mCycleCountMTTS) {
                    case 0: {
                        QString terminalType = getNewEnvironClientName();

                        // Some servers use KaVir’s protocol snippet, which expects the client to provide both its name and a decimal
                        // version number during Telnet TTYPE negotiation. However, including a version number is not in accordance with
                        // the relevant RFCs as the period character is not permitted therein; so since 2024, Mudlet has stopped sending
                        // it by default. As a result, servers that rely on this information may assume Mudlet is version 1.0 or earlier,
                        // and consequently restrict color support to 16 colors instead of enabling 256-color mode. Hence, users can add
                        // the version number to the terminal type via a setting in Special Options.
                        if (mpHost->mVersionInTTYPE) {
                            terminalType += qsl(" %1").arg(APP_VERSION);
                        }

                        cmd += terminalType.toStdString();

                        if (mpHost->mEnableMTTS) { // If we don't MTTS, remainder of the cases do not execute.
                            mCycleCountMTTS++;
                            qDebug() << "MTTS enabled";
                            qDebug() << "WE send TERMINAL_TYPE (MTTS) terminal type is" << terminalType;
                        } else {
                            qDebug() << "WE send TERMINAL_TYPE is" << terminalType;
                        }

                        break;
                    }

                    case 1: {
                        const QString mttsTerminalType = getNewEnvironTerminalType();
                        cmd += mttsTerminalType.toStdString(); // Example: ANSI-TRUECOLOR
                        mCycleCountMTTS++;
                        qDebug() << "WE send TERMINAL_TYPE (MTTS) terminal type is" << mttsTerminalType;
                        break;
                    }

                    default: {
                        const QString mttsTerminalStandards = getNewEnvironMTTS();
                        cmd += qsl("MTTS %1").arg(mttsTerminalStandards).toStdString(); // Example: MTTS 2349

                        if (mCycleCountMTTS == 2) {
                            mCycleCountMTTS++;
                            qDebug() << "WE send TERMINAL_TYPE (MTTS) bitvector is" << mttsTerminalStandards;
                        } else {
                            mCycleCountMTTS = 0; // Send the bitvector twice, then reset (0) to finish MTTS negotiation
                            qDebug() << "WE send TERMINAL_TYPE (MTTS) bitvector is" << mttsTerminalStandards << "(repeated)";
                        }
                    }
                    }

                    cmd += TN_IAC;
                    cmd += TN_SE;
                    socketOutRaw(cmd);
                }
            }
        }
            //other cmds should not arrive, as they were not negotiated.
            //if they do, they are merely ignored
        } //end switch 2
        //other commands are simply ignored (NOP and such, see .h file for list)
    }
    } //end switch 1

    // raise sysTelnetEvent for all unhandled protocols
    // EXCEPT TN_GA / TN_EOR, which come at the end of every transmission, for performance reasons
    if (telnetCommand.size() >= 2) {
        const char* data = telnetCommand.data();
        if (data[1] != TN_GA && data[1] != TN_EOR) {
            const auto type = static_cast<unsigned char>(data[1]);
            // Only access telnetCommand[2] if it exists
            const auto telnetOption = telnetCommand.size() > 2 ? static_cast<unsigned char>(data[2]) : 0;
            // A subnegotiation can carry any bytes at all, so its payload (unescaped, without the
            // IAC SB <option> and IAC SE framing) goes over byte for byte; other commands go whole
            QByteArray payload;
            if (type == static_cast<unsigned char>(TN_SB)) {
                if (telnetCommand.size() >= 5) {
                    payload = QByteArray(data + 3, static_cast<qsizetype>(telnetCommand.size() - 5));
                }
            } else {
                payload = QByteArray(data, static_cast<qsizetype>(telnetCommand.size()));
            }

            TEvent event{};
            event.mArgumentList.append(qsl("sysTelnetEvent"));
            event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            event.mArgumentList.append(QString::number(type));
            event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
            event.mArgumentList.append(QString::number(telnetOption));
            event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
            event.mArgumentList.append(QString::fromLatin1(payload));
            event.mArgumentTypeList.append(ARGUMENT_TYPE_BYTES);
            mpHost->raiseEvent(event);
        }
    }
}

// msg is in the Mud Server encoding
void cTelnet::setATCPVariables(const QByteArray& msg)
{
    QString transcodedMsg;
    if (!mEncoding.isEmpty() && mEncoding != "ASCII") {
        // Message is encoded
        transcodedMsg = TEncodingHelper::decode(msg, mEncoding);
    } else {
        // Message is in ASCII (though this can handle Utf-8):
        transcodedMsg = msg;
    }

    QString var;
    QString arg;
    bool single = true;
    if (transcodedMsg.indexOf('\n') > -1) {
        var = transcodedMsg.section(QChar::LineFeed, 0, 0);
        arg = transcodedMsg.section(QChar::LineFeed, 1);
        single = false;
    } else {
        var = transcodedMsg.section(QChar::Space, 0, 0);
        arg = transcodedMsg.section(QChar::Space, 1);
    }

    if (var.startsWith(QLatin1String("Client.Compose"))) {
        QString title;
        if (!single) {
            title = var.section(QChar::Space, 1);
        } else {
            title = arg;
            arg.clear();
        }

        if (mpComposer) {
            // If we already have the composer out then bail out:
            return;
        }

        //FIXME
        if (arg.startsWith(QChar::Space)) {
            arg.remove(0, 1);
        }

        mpComposer = TAppFrontend::instance()->openComposer(mpHost, title, arg);
        return;
    }

    var.remove(QLatin1Char('.'));
    arg.remove(QChar::LineFeed);
    int space = var.indexOf(' ');
    if (space > -1) {
        arg.prepend(QChar::Space);
        arg = arg.prepend(var.section(QChar::Space, 1));
        var = var.section(QChar::Space, 0, 0);
    }

    mpHost->mLuaInterpreter.setAtcpTable(var, arg);
    if (var.startsWith(QLatin1String("RoomNum"))) {
        if (mpHost->mpMap) {
            const int roomId = arg.toInt();
            mpHost->mpMap->mRoomIdHash[mProfileName] = roomId;
            if (auto* pR = mpHost->mpMap->mpRoomDB->getRoom(roomId)) {
                mpHost->mpMap->updatePlayerArea(pR->getArea());
            } else {
                mpHost->mpMap->updatePlayerArea(-1);
            }
        }
    }
}

// Helper function to parse the GUI version from JSON
QString cTelnet::parseGUIVersionFromJSON(const QJsonObject& json)
{
    QString version;
    auto versionJSON = json.value(qsl("version"));

    if (versionJSON != QJsonValue::Undefined && versionJSON.isString() && !versionJSON.toString().isEmpty()) {
        version = versionJSON.toString();
    } else if (versionJSON != QJsonValue::Undefined && versionJSON.isDouble()) {
        version = qsl("%1").arg(versionJSON.toInt());
    }

    return version;
}

// Helper function to parse the GUI URL from JSON
QString cTelnet::parseGUIUrlFromJSON(const QJsonObject& json)
{
    QString url;
    auto urlJSON = json.value(qsl("url"));

    if (urlJSON != QJsonValue::Undefined && !urlJSON.toString().isEmpty()) {
        url = urlJSON.toString();
    }

    return url;
}

// A game that brings its own interface can tell Mudlet up front not to activate
// the built-in starter UI, with Client.GUI {"baseui": false} - useful when that
// interface is not delivered as a Client.GUI package, or to keep the starter UI
// down without waiting for the package download. The string "false" is taken
// too, for the same reason the version field above takes a number: some games'
// GMCP serializers can only spell values as strings.
bool cTelnet::parseGUIBaseUiDeclinedFromJSON(const QJsonObject& json)
{
    const auto baseUiJSON = json.value(qsl("baseui"));

    if (baseUiJSON.isBool()) {
        return !baseUiJSON.toBool();
    }

    return baseUiJSON.isString() && !baseUiJSON.toString().trimmed().compare(qsl("false"), Qt::CaseInsensitive);
}

// A game whose package keeps itself up to date from Lua offers it with
// Client.GUI {"upgrade": false}, to have it installed when it is missing and left
// alone otherwise: the package's own update resets the recorded version, so the
// next offer would replace the updated copy. The string "false" is taken too, as
// for "baseui" above.
bool cTelnet::parseGUIUpgradeDeclinedFromJSON(const QJsonObject& json)
{
    const auto upgradeJSON = json.value(qsl("upgrade"));

    if (upgradeJSON.isBool()) {
        return !upgradeJSON.toBool();
    }

    return upgradeJSON.isString() && !upgradeJSON.toString().trimmed().compare(qsl("false"), Qt::CaseInsensitive);
}

void cTelnet::handleGUIPackageOffer(const GUIPackageOffer& offer)
{
    // Whatever the game offered before for this package, the latest offer stands
    mWaitingGUIPackages.removeIf([&offer](const GUIPackageOffer& waiting) {
        return waiting.fileName == offer.fileName;
    });

    if (mpHost->mInstalledPackages.contains(offer.packageName) && (offer.upgradeDeclined || mpHost->mServerGUI_Package_version == offer.version)) {
        return;
    }

    if (mpPackageDownloadReply && mServerPackage == MudletApp::getMudletPath(enums::profileDataItemPath, mProfileName, offer.fileName)) {
        downloadAndInstallGUIPackage(offer);
        return;
    }
    // A game may offer several packages at once, say its interface and a mapper
    mWaitingGUIPackages.append(offer);
    startNextGUIPackageDownload();
}

void cTelnet::downloadAndInstallGUIPackage(const GUIPackageOffer& offer)
{
    const auto& [packageName, fileName, url, version, upgradeDeclined] = offer;
    if (mpHost->mInstalledPackages.contains(packageName)) {
        postMessage(tr("[ INFO ]  - Upgrading the GUI to new version '%1' from version '%2'\n"
                       "(url='%3').")
                            .arg(version, mpHost->mServerGUI_Package_version, url));

        // The installed copy of the offered package is what has to go: removing any other leaves this
        // one in place, and installing over it fails as "already installed" at every offer
        if (!mpHost->uninstallPackage(packageName, enums::PackageModuleType::Package)) {
            //: %1 is the name of the GUI package the game offered to upgrade
            postMessage(tr("[ WARN ]  - Could not remove \"%1\" to upgrade it while the profile is being saved. The game will offer the upgrade again.").arg(packageName));
            return;
        }
    }

    postMessage(tr("[ INFO ]  - Downloading and installing package '%1'\n"
                   "(url='%2').")
                        .arg(packageName, url));

    mServerPackage = MudletApp::getMudletPath(enums::profileDataItemPath, mProfileName, fileName);
    mServerPackageVersion = version;
    mpHost->updateProxySettings(mpDownloader);

    // Abort any in-flight predecessor while mpPackageDownloadReply still points
    // at it, so it tears down via its own finished() path. Aborting after the
    // reassignment below would instead cancel the new reply, and the stale
    // reply's progress would otherwise keep driving the replacement dialog.
    if (mpPackageDownloadReply) {
        const QScopedValueRollback replacing(mReplacingPackageDownload, true);
        mpPackageDownloadReply->abort();
    }

    auto request = QNetworkRequest(QUrl(url));
    MudletApp::setNetworkRequestDefaults(url, request);
    mpPackageDownloadReply = mpDownloader->get(request);

    connect(mpPackageDownloadReply, &QNetworkReply::downloadProgress, this, &cTelnet::slot_setDownloadProgress);
    // The progress dialog is a widget owned by the frontend (see
    // TMainConsole::showPackageDownloadProgress); it wires its Cancel button
    // back to slot_cancelPackageDownload(). Keeping the strings here preserves
    // their existing translation context.
    emit signal_packageDownloadStarted(tr("Downloading game GUI from server..."), tr("Cancel"));
    raiseServerGuiDownloadStarted(mServerPackage);
}

void cTelnet::startNextGUIPackageDownload()
{
    if (!mpHost->mAcceptServerGUI || mpHost->closeStarted()) {
        mWaitingGUIPackages.clear();
    }
    while (!mpPackageDownloadReply && !mGUIPackageAwaitsInstall && !mWaitingGUIPackages.isEmpty()) {
        const bool upgrade = mpHost->mInstalledPackages.contains(mWaitingGUIPackages.constFirst().packageName);
        // The old copy of an upgraded package cannot be removed while the profile is being saved, as it is after an install
        if (upgrade && mpHost->currentlySavingProfile()) {
            connect(mpHost, &Host::profileSaveFinished, this, &cTelnet::startNextGUIPackageDownload, static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));
            return;
        }
        const GUIPackageOffer next = mWaitingGUIPackages.takeFirst();
        // It may have been installed some other way while it waited
        if (!upgrade || !next.upgradeDeclined) {
            downloadAndInstallGUIPackage(next);
        }
    }
}

// Main logic for handling GUI package installation and upgrades
void cTelnet::handleGUIPackageInstallationAndUpgrade(QJsonDocument document)
{
    // Parse the JSON response
    auto json = document.object();
    if (json.isEmpty()) {
        return;
    }

    // Extract version and URL from JSON
    QString version = parseGUIVersionFromJSON(json);
    QString url = parseGUIUrlFromJSON(json);

    if (version.isEmpty() || url.isEmpty()) {
        return; // Exit if version or URL is missing
    }

    // Clean up package name from URL
    QString packageName = url.section(QLatin1Char('/'), -1);
    QString fileName = packageName;

    packageName.remove(qsl(".zip"), Qt::CaseInsensitive);
    packageName.remove(qsl(".trigger"), Qt::CaseInsensitive);
    packageName.remove(qsl(".xml"), Qt::CaseInsensitive);
    packageName.remove(qsl(".mpackage"), Qt::CaseInsensitive);
    packageName.remove(QLatin1Char('/'));
    packageName.remove(QLatin1Char('\\'));
    packageName.remove(QLatin1Char('.'));

    handleGUIPackageOffer({packageName, fileName, url, version, parseGUIUpgradeDeclinedFromJSON(json)});
}

// Decodes as QString::fromUtf8() does, except that a leading BOM is kept as the
// character a QString it was cut from would have held there
static QString fromUtf8KeepingBom(QByteArrayView utf8)
{
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless | QStringDecoder::Flag::ConvertInitialBom);
    return decoder.decode(utf8);
}

static bool onlyWhitespace(QByteArrayView utf8)
{
    for (const char ch : utf8) {
        if (ch == ' ' || (ch >= '\t' && ch <= '\r')) {
            continue;
        }
        if (static_cast<unsigned char>(ch) < 0x80) {
            return false;
        }
        // Unicode has spaces of its own, which QString::trimmed() knows
        return fromUtf8KeepingBom(utf8).trimmed().isEmpty();
    }
    return true;
}

void cTelnet::setGMCPVariables(QByteArrayView msg)
{
    // JSON (and thus the GMCP data) is always utf8. Lua must get the bytes
    // QString::fromUtf8() would leave: invalid sequences replaced, a leading BOM dropped
    QByteArray normalisedMsg;
    if (!msg.isValidUtf8() || msg.startsWith("\xEF\xBB\xBF")) {
        normalisedMsg = QString::fromUtf8(msg).toUtf8();
        msg = normalisedMsg;
    }

    // A package name holds no whitespace; a CR left on the name of "Package\r\n{...}"
    // would file the data under a name no script asks for
    const auto separatorAt = std::ranges::find_if(msg, [](const char ch) {
        return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r';
    });
    const qsizetype nameLength = separatorAt - msg.begin();
    QString packageMessage = fromUtf8KeepingBom(msg.first(nameLength));
    QByteArray data = separatorAt == msg.end() ? QByteArray() : msg.sliced(nameLength + 1).toByteArray();

    if (onlyWhitespace(data)) { // Example: Core.Ping
        QString emptyObject = qsl("{}");
        // A bare Client.Media.Stop or Pause means all of the game's media, so TMedia gets the empty object too
        const bool allMedia = !packageMessage.compare(qsl("Client.Media.Stop"), Qt::CaseInsensitive) || !packageMessage.compare(qsl("Client.Media.Pause"), Qt::CaseInsensitive);
        if (mpHost->mAcceptServerMedia && allMedia) {
            mpHost->mpMedia->parseGMCP(packageMessage, emptyObject);
        }
        // Pass empty table/object to Lua
        mpHost->mLuaInterpreter.setGMCPTable(packageMessage, QByteArrayLiteral("{}"));
        return;
    }

    // The package name holds no separator, so these match it exactly when they would the whole message
    bool serverDeclinedBaseUi = false;
    if (packageMessage.startsWith(qsl("Client.GUI"), Qt::CaseInsensitive)) {
        if (!mpHost->mAcceptServerGUI) {
            return;
        }

        // Mudlet supports two formats for parsing data associated with
        // Client.GUI package:
        //
        // JSON:       Client.GUI {"version": "39", "url": "https://www.example.com/example.mpackage"}
        // Raw Telnet: Client.GUI <version>\n<url>
        //
        // If the data does not parse as JSON, we'll try Raw telnet.

        auto document = QJsonDocument::fromJson(data);
        bool rawTelnet = false;

        if (!document.isObject()) {
            // Raw Telnet fallback
            QStringList lines = fromUtf8KeepingBom(msg).split(QChar::LineFeed);
            if (lines.size() < 2) {
                return;
            }

            QString version = lines[0].remove(QLatin1String("Client.GUI "), Qt::CaseInsensitive).trimmed();
            QString url = lines[1].trimmed();

            if (version.isEmpty() || url.isEmpty()) {
                return;
            }

            rawTelnet = true;
            document = QJsonDocument(QJsonObject{{"version", version}, {"url", url}});
        }

        // Raw Telnet carries a version and a url and nothing else, so only the
        // JSON form can decline; the event itself is raised at the end of this
        // function, once setGMCPTable() has run, so a handler reading
        // gmcp.Client.GUI sees the decline it is being told about.
        serverDeclinedBaseUi = !rawTelnet && parseGUIBaseUiDeclinedFromJSON(document.object());

        handleGUIPackageInstallationAndUpgrade(document);

        if (rawTelnet) {
            // The raw form is not JSON, so gmcp.Client.GUI gets the version and url as JSON would carry them
            data = document.toJson(QJsonDocument::Compact);
        }
    } else if (packageMessage.startsWith(QLatin1String("Client.Map"), Qt::CaseInsensitive)) {
        mpHost->setMmpMapLocation(fromUtf8KeepingBom(data));
        mpHost->downloadOfferedMapOnce();
    }
    // remove newlines and \r's from the data, as yajl doesn't like them
    data.removeIf([](const char ch) {
        return ch == '\n' || ch == '\r';
    });
    // replace ANSI escape character with escaped version, to handle improperly passed ANSI codes;
    // contains() first, as replace() builds a QByteArrayMatcher even when nothing matches
    if (data.contains('\x1B')) {
        data.replace('\x1B', QByteArrayView("\\u001B"));
    }

    const bool forDiscord =
            packageMessage.startsWith(QLatin1String("External.Discord.Status"), Qt::CaseInsensitive) || packageMessage.startsWith(QLatin1String("External.Discord.Info"), Qt::CaseInsensitive);
    const bool forMedia = mpHost->mAcceptServerMedia && packageMessage.startsWith(qsl("Client.Media"), Qt::CaseInsensitive);
    const bool forLogin = packageMessage.startsWith(qsl("Char.Login"), Qt::CaseInsensitive);
    // A reconnect token signs in without the password, so gmcp gets none of this message
    const bool loginToken = !packageMessage.compare(qsl("Char.Login.Token"), Qt::CaseInsensitive);
    if (forDiscord || forMedia || forLogin) {
        QString dataText = fromUtf8KeepingBom(data);
        if (forDiscord) {
            mpHost->processDiscordGMCP(packageMessage, dataText);
        }
        if (forMedia) {
            mpHost->mpMedia->parseGMCP(packageMessage, dataText);
        }
        if (forLogin) {
            mpHost->mpAuth->handleAuthGMCP(packageMessage, dataText);
        }
    }

    mpHost->mLuaInterpreter.setGMCPTable(packageMessage, loginToken ? QByteArrayLiteral("{}") : data);

    // A game that brings its own interface can decline the built-in starter UI
    // up front with Client.GUI {"baseui": false}. The same event an installed
    // interface package raises is used, with no package named: the decline is
    // the game claiming the screen space for its own interface, which is
    // exactly the statement that event already makes. Raised only now, after
    // setGMCPTable() above, so handlers read the gmcp table this message built
    // - the package-install path fires it after the table update too.
    //
    // The starter UI builds its dock on the first game data it recognises
    // rather than on install, so a decline arriving before that data leaves
    // the dock never built - which is why a game wanting none of it should
    // send this ahead of its first vitals.
    if (serverDeclinedBaseUi) {
        TEvent event{};
        event.mArgumentList.append(qsl("sysServerGuiInstalled"));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mpHost->raiseEvent(event);
    }
}

void cTelnet::setMSSPVariables(const QByteArray& msg)
{
    QString transcodedMsg;

    if (!mEncoding.isEmpty() && mEncoding != "ASCII") {
        // Message is encoded
        transcodedMsg = TEncodingHelper::decode(msg, mEncoding);
    } else {
        // Message is in ASCII (though this can handle Utf-8):
        transcodedMsg = msg;
    }

    // A multi-line value such as DESCRIPTION arrives with telnet's CR LF line ends
    transcodedMsg.remove(QChar::CarriageReturn);

    mpHost->mLuaInterpreter.setMSSPTable(transcodedMsg);

#if !defined(QT_NO_SSL)
    promptTlsConnectionAvailable();
#endif
}

// Documentation: https://wiki.mudlet.org/w/Manual:Supported_Protocols#MSP
void cTelnet::setMSPVariables(const QByteArray& msg)
{
    QString transcodedMsg;

    if (!mEncoding.isEmpty() && mEncoding != "ASCII") {
        // Message is encoded
        transcodedMsg = TEncodingHelper::decode(msg, mEncoding);
    } else {
        // Message is in ASCII (though this can handle Utf-8):
        transcodedMsg = msg;
    }

    // MSP specification: https://www.zuggsoft.com/zmud/msp.htm#MSP%20Specification

    // remove \r and \n from the data.  They are part of the standard, but not needed.
    transcodedMsg.remove(QChar::CarriageReturn);
    transcodedMsg.remove(QChar::LineFeed);
    // replace ANSI escape character with escaped version, to handle improperly passed ANSI codes
    transcodedMsg.replace(QLatin1String("\u001B"), QLatin1String("\\u001B"));

    if (!transcodedMsg.endsWith(qsl(")"))) {
        return;
    }
    // Met the MSP standard so far. Remove this last right parenthesis.
    transcodedMsg.chop(1);

    TMediaData mediaData{};

    mediaData.setMediaProtocol(TMediaData::MediaProtocolMSP);

    if (transcodedMsg.startsWith(qsl("!!SOUND("))) {
        mediaData.setMediaType(TMediaData::MediaTypeSound);
        transcodedMsg.remove(qsl("!!SOUND("));
    } else if (transcodedMsg.startsWith(qsl("!!MUSIC("))) {
        mediaData.setMediaType(TMediaData::MediaTypeMusic);
        transcodedMsg.remove(qsl("!!MUSIC("));
    } else {
        // Does not meet the MSP standard.
        return;
    }

    if (transcodedMsg == "Off") {
        mpHost->mpMedia->stopMedia(mediaData);
        return;
    }

    // The spec's volume for a request with no V=. Priority stays unset: a default
    // of fifty would refuse every sound without P= while another one plays.
    mediaData.setMediaVolume(TMediaData::MediaVolumeMax);

    // The spec separates parameters by "one or more spaces"
    const QStringList argumentList = transcodedMsg.split(QChar::Space, Qt::SkipEmptyParts);

    if (!argumentList.isEmpty()) {
        for (int i = 0; i < argumentList.size(); ++i) {
            if (i < 1) {
                mediaData.setMediaFileName(argumentList[i]);
            } else {
                // Only the first '=' separates: a U= url may have more in its query
                const qsizetype separator = argumentList[i].indexOf(QLatin1Char('='));

                if (separator < 0) {
                    return; // Invalid MSP.
                }

                const QString mspVAR = argumentList[i].left(separator);
                QString mspVAL = argumentList[i].mid(separator + 1);

                if (mspVAR != QLatin1String("U") && mspVAL.contains(QLatin1Char('='))) {
                    return; // Invalid MSP.
                }

                if (mspVAR == "V") {
                    mediaData.setMediaVolume(mspVAL.toInt());
                } else if (mspVAR == "L") {
                    mediaData.setMediaLoops(mspVAL.toInt());

                    if (mediaData.mediaLoops() < TMediaData::MediaLoopsRepeat || mediaData.mediaLoops() == 0) {
                        mediaData.setMediaLoops(TMediaData::MediaLoopsDefault);
                    }
                } else if (mspVAR == "P") {
                    mediaData.setMediaPriority(mspVAL.toInt());

                    if (mediaData.mediaPriority() > TMediaData::MediaPriorityMax) {
                        mediaData.setMediaPriority(TMediaData::MediaPriorityMax);
                    } else if (mediaData.mediaPriority() < TMediaData::MediaPriorityMin) {
                        mediaData.setMediaPriority(TMediaData::MediaPriorityMin);
                    }
                } else if (mspVAR == "C") {
                    if (mspVAL.toInt() == 0) {
                        mediaData.setMediaContinue(TMediaData::MediaContinueRestart);
                    } else {
                        mediaData.setMediaContinue(TMediaData::MediaContinueDefault);
                    }
                } else if (mspVAR == "T") {
                    mediaData.setMediaTag(mspVAL.toLower()); // To provide case insensitivity of MSP spec
                } else if (mspVAR == "U") {
                    // The spec lets the url be enclosed in quotes
                    if (mspVAL.size() >= 2 && mspVAL.startsWith(QLatin1Char('"')) && mspVAL.endsWith(QLatin1Char('"'))) {
                        mspVAL = mspVAL.mid(1, mspVAL.size() - 2);
                    }
                    mediaData.setMediaUrl(mspVAL);
                } else {
                    qDebug() << "MSP: tag" << mspVAR << "isn't one we understand";
                    continue; // robustness principle: ignore anything we don't understand
                }
            }
        }
    }

    mpHost->mpMedia->playMedia(mediaData);
}

// Does the arg look like a (numeric) IP address?
bool cTelnet::isIPAddress(const QString& arg)
{
    QHostAddress address(arg);
    if (QAbstractSocket::IPv4Protocol == address.protocol()) {
        return true;
    }
    if (QAbstractSocket::IPv6Protocol == address.protocol()) {
        return true;
    }
    return false;
}

#if !defined(QT_NO_SSL)
void cTelnet::promptTlsConnectionAvailable()
{
    if (!mpSocket) {
        return;
    }

    // If an SSL port is detected by MSSP and we're not using it, prompt to use
    // on future connections; note that it is unlikely that a literal IP address
    // will be included in a TLS/SSL cert so we can include that in the tests:
    if (mpHost->mMSSPTlsPort && QSslSocket::UnencryptedMode == mpSocket->mode() && mpHost->mAskTlsAvailable && !isIPAddress(mHostUrl)
        && (mpHost->mMSSPHostName.isEmpty() || mpHost->mMSSPHostName.compare(mHostUrl, Qt::CaseInsensitive) == 0) && !mTlsUpgradePromptInFlight) {
        postMessage(tr("[ INFO ]  - A more secure connection on port %1 is available.").arg(QString::number(mpHost->mMSSPTlsPort)));

        // The modal Yes/No question is a widget and is shown by the frontend
        // (see mudlet::addConsoleForNewHost) via a queued connection; it calls
        // back slot_tlsUpgradeResponse() with the user's answer. Keeping the
        // strings here preserves their existing translation context. Latch now so
        // a further advertisement arriving while the prompt is pending or open
        // cannot emit again and stack another dialog.
        mTlsUpgradePromptInFlight = true;
        emit signal_promptTlsAvailable(tr("For data transfer protection and privacy, this connection advertises a secure port."),
                                       tr("Update to port %1 and connect with encryption?").arg(QString::number(mpHost->mMSSPTlsPort)));
    }
}

void cTelnet::slot_tlsUpgradeResponse(const bool accepted)
{
    // The question is now closed regardless of the answer or the current
    // connection state, so let a later advertisement prompt again.
    mTlsUpgradePromptInFlight = false;

    // The frontend delivers the dialog through a queued connection and it spins a
    // nested event loop, so the answer can arrive well after the advertisement -
    // by which point the profile may have gone or the connection may have dropped,
    // reconnected, or already upgraded. Only act while the very unencrypted
    // connection that raised the prompt is still live; otherwise the answer no
    // longer describes reality. Warn rather than silently discard.
    if (!mpHost) {
        qWarning() << "cTelnet::slot_tlsUpgradeResponse() WARNING - the profile went away while the TLS upgrade prompt was open; discarding the user's answer.";
        return;
    }
    if (!mpSocket || mpSocket->state() != QAbstractSocket::ConnectedState || QSslSocket::UnencryptedMode != mpSocket->mode()) {
        qWarning() << "cTelnet::slot_tlsUpgradeResponse() WARNING - the unencrypted connection that advertised a secure port is gone or already upgraded; discarding the user's answer.";
        return;
    }

    if (accepted) {
        // Read before disconnecting: a socket with nothing pending can emit disconnected() from
        // inside disconnectFromHost(), and reset() drops the advertised port.
        const int securePort = mpHost->mMSSPTlsPort;
        // The socket test above passes for a connection made *after* the one that advertised, so
        // it does not catch an answer that outlived its offer - but the port is forgotten with the
        // connection, and moving the profile to a port this game never mentioned is worse than
        // ignoring the click.
        if (securePort <= 0) {
            qWarning() << "cTelnet::slot_tlsUpgradeResponse() WARNING - the connection that advertised a secure port has been replaced, so there is no port to move to; discarding the user's answer.";
            return;
        }
        const bool profilesOwnGame = dialledProfilesGame();
        {
            const QScopedValueRollback redialFollows(mRedialFollows, true);
            disconnectIt();
        }
        mHostPort = securePort;
        if (profilesOwnGame) {
            mpHost->setPort(mHostPort);
            mpHost->mSslTsl = true;
            mpHost->writeProfileData(QLatin1String("port"), QString::number(mHostPort));
            mpHost->writeProfileData(QLatin1String("ssl_tsl"), QString::number(Qt::Checked));
        } else {
            mpHost->mUseTlsThisSession = true;
        }
        connectIt(mHostUrl, mHostPort);
    } else {
        {
            const QScopedValueRollback redialFollows(mRedialFollows, true);
            disconnectIt();
        }
        mpHost->mAskTlsAvailable = false; // Don't ask next time
        reconnect();                      // A no-op (;) is desired, but read buffer does not flush
    }
}
#endif

std::pair<bool, QString> cTelnet::purgeMediaCache()
{
    return mpHost->mpMedia->purgeMediaCache();
}

void cTelnet::setChannel102Variables(const QString& msg)
{
    // messages consist of 2 bytes only
    if (msg.size() < 2) {
        qDebug() << "ERROR: channel 102 message size != 2 bytes msg<" << msg << ">";
        return;
    }
    int _m = msg.at(0).toLatin1();
    int _a = msg.at(1).toLatin1();
    mpHost->mLuaInterpreter.setChannel102Table(_m, _a);
}

void cTelnet::setAutoReconnect(bool status)
{
    mAutoReconnect = status;
    // A retry already waiting after a failed connection would otherwise still run
    if (!status) {
        mTimerFailedConnectionRetry->stop();
    }
}

void cTelnet::atcpComposerCancel()
{
    if (!mpComposer) {
        return;
    }
    TAppFrontend::instance()->closeComposer(mpComposer);
    mpComposer = nullptr;
    // This will be unaffected by Mud Server encoding:
    std::string output = "*q\nno\n";
    socketOutRaw(output);
}

void cTelnet::atcpComposerSave(QString txt)
{
    if (!mpHost->mEnableGMCP) {
        if (enableATCP) {
            //olesetbuf \n <text>
            std::string output;
            output += TN_IAC;
            output += TN_SB;
            output += OPT_ATCP;
            output += "olesetbuf \n ";
            output += encodeAndCookBytes(txt.toStdString());
            output += '\n';
            output += TN_IAC;
            output += TN_SE;
            socketOutRaw(output);

            output = "*s\n";
            socketOutRaw(output);
        }

    } else if (enableGMCP) {
        std::string output;
        output += TN_IAC;
        output += TN_SB;
        output += OPT_GMCP;
        output += "IRE.Composer.SetBuffer";
        if (!txt.isEmpty()) {
            // Escape the text for the GMCP message that we will send to the game, put the result inside of quotes.
            // Backslashes are escaped first because they are contained in the others, then quotes and new lines.
            output += " \"";
            output += escapeIac(txt.replace('\\', QLatin1String(R"(\\)")).replace('\"', QLatin1String(R"(\")")).replace('\n', QLatin1String(R"(\n)")).toStdString());
            output += "\"";
        }
        output += TN_IAC;
        output += TN_SE;
        socketOutRaw(output);

        output = "*s\n";
        socketOutRaw(output);
    }

    if (!mpComposer) {
        return;
    }

    TAppFrontend::instance()->closeComposer(mpComposer);
    mpComposer = nullptr;
}

// Revamped to take additional [ WARN ], [ ALERT ] and [ INFO ] prefixes and to indent
// additional lines (ending with '\n') to last space character after "-"
// following prefix.
// Prefixes are made uppercase.
// Stores messages posted while the Host is still being built, and in the app
// until its TConsole exists, then pumps them out in order of arrival with the
// next message posted after that. A profile with no main window never gets a
// TConsole, so it prints them to the main console's model instead.
void cTelnet::postMessage(QString msg)
{
    messageStack.append(msg);

    // The main console's model is made at the end of Host's constructor
    if (!mpHost || mpHost->isClosingDown() || !mpHost->mainConsoleModelOrNull() || (!mpHost->hasConsoleView() && TAppFrontend::hasView())) {
        return;
    }

    while (!messageStack.empty()) {
        while (messageStack.first().endsWith('\n')) { // Must strip off final line feeds as use that character for split() - will replace it later
            messageStack.first().chop(1);
        }

        QStringList body = messageStack.first().split(QChar('\n'));

        const QString firstLine = body.at(0);
        const qsizetype openBraceIndex = firstLine.indexOf(QLatin1String("["));
        const qsizetype closeBraceIndex = firstLine.indexOf(QLatin1String("]"));
        const qsizetype hyphenIndex = firstLine.indexOf(QLatin1String("- "));
        if (openBraceIndex >= 0 && closeBraceIndex > 0 && closeBraceIndex < hyphenIndex) {
            qsizetype prefixLength = hyphenIndex + 1;
            // The first line can end in the separator, as when an MMCP peer's name starts with a newline
            while (prefixLength < firstLine.size() && firstLine.at(prefixLength) == ' ') {
                ++prefixLength;
            }

            QString prefix = firstLine.left(prefixLength).toUpper();
            QString firstLineTail = firstLine.mid(prefixLength);
            body.removeFirst();
            //: Keep the capitalisation, the translated text at 7 letters max so it aligns nicely
            if (prefix.contains(tr("ERROR")) || prefix.contains(QLatin1String("ERROR"))) {
                mpHost->printToMainConsole(prefix, Qt::red, mpHost->mBgColor);                                  // Bright Red
                mpHost->printToMainConsole(firstLineTail.append('\n'), QColor(255, 255, 50), mpHost->mBgColor); // Bright Yellow
                for (int _i = 0; _i < body.size(); ++_i) {
                    QString temp = body.at(_i);
                    temp.replace('\t', QLatin1String("        "));
                    // Fix for lua using tabs for indentation which was messing up justification:
                    body[_i] = temp.rightJustified(temp.length() + prefixLength);
                }
                if (!body.empty()) {
                    mpHost->printToMainConsole(body.join('\n').append('\n'), QColor(255, 255, 50), mpHost->mBgColor); // Bright Yellow
                }
                //: Keep the capisalisation, the translated text at 7 letters max so it aligns nicely
            } else if (prefix.contains(tr("LUA")) || prefix.contains(QLatin1String("LUA"))) {
                mpHost->printToMainConsole(prefix, QColor(80, 160, 255), mpHost->mBgColor);                    // Light blue
                mpHost->printToMainConsole(firstLineTail.append('\n'), QColor(50, 200, 50), mpHost->mBgColor); // Light green
                for (int _i = 0; _i < body.size(); ++_i) {
                    QString temp = body.at(_i);
                    temp.replace('\t', QLatin1String("        "));
                    body[_i] = temp.rightJustified(temp.length() + prefixLength);
                }
                if (!body.empty()) {
                    mpHost->printToMainConsole(body.join('\n').append('\n'), QColor(200, 50, 50), mpHost->mBgColor); // Red
                }
                //: Keep the capisalisation, the translated text at 7 letters max so it aligns nicely
            } else if (prefix.contains(tr("WARN")) || prefix.contains(QLatin1String("WARN"))) {
                mpHost->printToMainConsole(prefix, QColor(0, 150, 190), mpHost->mBgColor);                     // Cyan
                mpHost->printToMainConsole(firstLineTail.append('\n'), QColor(190, 150, 0), mpHost->mBgColor); // Orange
                for (int _i = 0; _i < body.size(); ++_i) {
                    QString temp = body.at(_i);
                    temp.replace('\t', QLatin1String("        "));
                    body[_i] = temp.rightJustified(temp.length() + prefixLength);
                }
                if (!body.empty()) {
                    mpHost->printToMainConsole(body.join('\n').append('\n'), QColor(190, 150, 0), mpHost->mBgColor);
                }
                //: Keep the capisalisation, the translated text at 7 letters max so it aligns nicely
            } else if (prefix.contains(tr("ALERT")) || prefix.contains(QLatin1String("ALERT"))) {
                mpHost->printToMainConsole(prefix, QColor(190, 100, 50), mpHost->mBgColor);                     // Orange-ish
                mpHost->printToMainConsole(firstLineTail.append('\n'), QColor(190, 190, 50), mpHost->mBgColor); // Yellow
                for (int _i = 0; _i < body.size(); ++_i) {
                    QString temp = body.at(_i);
                    temp.replace('\t', QLatin1String("        "));
                    body[_i] = temp.rightJustified(temp.length() + prefixLength);
                }
                if (!body.empty()) {
                    mpHost->printToMainConsole(body.join('\n').append('\n'), QColor(190, 190, 50), mpHost->mBgColor); // Yellow
                }
                //: Keep the capisalisation, the translated text at 7 letters max so it aligns nicely
            } else if (prefix.contains(tr("INFO")) || prefix.contains(QLatin1String("INFO"))) {
                mpHost->printToMainConsole(prefix, QColor(0, 150, 190), mpHost->mBgColor);                   // Cyan
                mpHost->printToMainConsole(firstLineTail.append('\n'), QColor(0, 160, 0), mpHost->mBgColor); // Light Green
                for (int _i = 0; _i < body.size(); ++_i) {
                    QString temp = body.at(_i);
                    temp.replace('\t', QLatin1String("        "));
                    body[_i] = temp.rightJustified(temp.length() + prefixLength);
                }
                if (!body.empty()) {
                    mpHost->printToMainConsole(body.join('\n').append('\n'), QColor(0, 160, 0), mpHost->mBgColor); // Light Green
                }
                //: Keep the capisalisation, the translated text at 7 letters max so it aligns nicely
            } else if (prefix.contains(tr("OK")) || prefix.contains(QLatin1String("OK"))) {
                mpHost->printToMainConsole(prefix, QColor(0, 160, 0), mpHost->mBgColor);                        // Light Green
                mpHost->printToMainConsole(firstLineTail.append('\n'), QColor(190, 100, 50), mpHost->mBgColor); // Orange-ish
                for (int _i = 0; _i < body.size(); ++_i) {
                    QString temp = body.at(_i);
                    temp.replace('\t', QLatin1String("        "));
                    body[_i] = temp.rightJustified(temp.length() + prefixLength);
                }
                if (!body.empty()) {
                    mpHost->printToMainConsole(body.join('\n').append('\n'), QColor(190, 100, 50), mpHost->mBgColor); // Orange-ish
                }
            } else if (prefix.contains(tr("CHAT")) || prefix.contains(QLatin1String("CHAT"))) {
                mpHost->printToMainConsole(prefix, QColor(255, 255, 50), mpHost->mBgColor);                  // Bright yellow
                mpHost->printToMainConsole(firstLineTail.append('\n'), QColor(0, 160, 0), mpHost->mBgColor); // Light Green
                for (int _i = 0; _i < body.size(); ++_i) {
                    QString temp = body.at(_i);
                    temp.replace('\t', QLatin1String("        "));
                    body[_i] = temp.rightJustified(temp.length() + prefixLength);
                }
                if (!body.empty()) {
                    mpHost->printToMainConsole(body.join('\n').append('\n'), QColor(255, 50, 50), mpHost->mBgColor); // Red-ish
                }
            } else {                                                                                          // Unrecognised but still in a "[ something ] -  message..." format
                mpHost->printToMainConsole(prefix, QColor(190, 50, 50), mpHost->mBgColor);                    // Foreground red, background bright grey
                mpHost->printToMainConsole(firstLineTail.append('\n'), QColor(50, 50, 50), mpHost->mBgColor); //Foreground dark grey, background bright grey
                for (int _i = 0; _i < body.size(); ++_i) {
                    QString temp = body.at(_i);
                    temp.replace('\t', QLatin1String("        "));
                    body[_i] = temp.rightJustified(temp.length() + prefixLength);
                }
                if (!body.empty()) {
                    mpHost->printToMainConsole(body.join('\n').append('\n'), QColor(50, 50, 50), mpHost->mBgColor); //Foreground dark grey, background bright grey
                }
            }
        } else {                                                                                               // No prefix found
            mpHost->printToMainConsole(body.join('\n').append('\n'), QColor(190, 190, 190), mpHost->mBgColor); //Foreground bright grey
        }
        messageStack.removeFirst();
    }
}

//forward data for further processing
void cTelnet::gotPrompt(std::string& mud_data)
{
    mpPostingTimer->stop();

    if (mpPostingTimer->interval() != mTimeOut) {
        mpPostingTimer->setInterval(mTimeOut);
    }

    mMudData += mud_data;

    // Scanned as gotRest() scans, or a forced processor misses a re-initialisation that arrives with a prompt
    if (mpHost->getForceMXPProcessorOn() || (!mpHost->mPromptedForMXPProcessorOn && !isMXPEnabled())) {
        trackMXPElementDetection(mud_data);
    } else {
        // gotRest() may scan again once that changes, and must not join its next read to one this read came between
        mMxpDetectionTail.clear();
    }

    // Patch for servers that need GA/EOR for prompt fixups
    if (mUSE_IRE_DRIVER_BUGFIX && mGA_Driver && !mPromptStartPosted) {
        removeLeadingLineFeed(mMudData);
    }
    mPromptStartPosted = false;

    postData(true);
    mMudData = "";
    mIsTimerPosting = false;
}

// Only the ESC[#z mode switch is safe to detect MXP by: players can fake text tags like <version>
// (e.g. IRE illusions) but cannot type ESC. The MXP spec uses it so "tags are difficult to send by MUD players".
// Valid modes: 0=open, 1=secure, 2=locked, 3=reset, 4=temp secure,
//              5=lock open, 6=lock secure, 7=lock locked
static bool containsMxpModeSwitch(const std::string& data)
{
    // Anchored on the closing 'z' rather than the ESC: every SGR colour code
    // opens with an ESC, so a scan from those stops at each one of them.
    for (size_t pos = data.find('z', 3); pos != std::string::npos; pos = data.find('z', pos + 1)) {
        if (data[pos - 3] == '\x1B' && data[pos - 2] == '[' && data[pos - 1] >= '0' && data[pos - 1] <= '7') {
            return true;
        }
    }
    return false;
}

void cTelnet::trackMXPElementDetection(const std::string& line)
{
    if (!mpHost) {
        return;
    }

    // If we've already prompted for MXP and it's not force-enabled, don't auto-detect again
    // But if force MXP is enabled, continue to detect re-initialization
    if (mpHost->mPromptedForMXPProcessorOn && !mpHost->getForceMXPProcessorOn()) {
        return;
    }

    // ESC[#z is four bytes, so three carried over from the last read are enough to complete one
    constexpr size_t tailLength = 3;
    const bool found = containsMxpModeSwitch(line) || (!mMxpDetectionTail.empty() && containsMxpModeSwitch(mMxpDetectionTail + line.substr(0, tailLength)));
    if (line.size() >= tailLength) {
        mMxpDetectionTail.assign(line, line.size() - tailLength, tailLength);
    } else {
        mMxpDetectionTail += line;
        mMxpDetectionTail.erase(0, mMxpDetectionTail.size() > tailLength ? mMxpDetectionTail.size() - tailLength : 0);
    }
    if (!found) {
        return;
    }

    // If force MXP is already enabled, this is a re-initialization (e.g., after "config mxp on")
    // Re-apply secure mode without showing the auto-enable message
    if (mpHost->getForceMXPProcessorOn() && mpHost->mPromptedForMXPProcessorOn) {
        mpHost->mMxpProcessor.setMode(MXP_MODE_CODE_LOCK_SECURE);
        return;
    }
    // Otherwise, this is the first time we're seeing MXP, so auto-enable it
    autoEnableMXPProcessor();
}

void cTelnet::gotRest(std::string& mud_data)
{
    // An escape this read leaves unfinished is joined to the next read (in mMudData, or by TBuffer once mGA_Driver is set),
    // not to what a trigger feedTelnet()s while this read is posted, so that must neither be joined to this read's tail nor replace it
    const auto postKeepingDetectionTail = [this]() {
        const std::string tail = std::exchange(mMxpDetectionTail, std::string());
        postData();
        mMxpDetectionTail = tail;
    };

    if (mud_data.empty()) {
        return;
    }

    // MXP detection scan
    // Always scan when force MXP is enabled to detect re-initialization (e.g., after "config mxp on")
    // Otherwise, only scan if MXP hasn't been prompted for and isn't telnet-negotiated
    if (mpHost->getForceMXPProcessorOn() || (!mpHost->mPromptedForMXPProcessorOn && !isMXPEnabled())) {
        trackMXPElementDetection(mud_data);
    } else {
        // As in gotPrompt(): the next scanned read must not be joined to one from before this one
        mMxpDetectionTail.clear();
    }

    if (!mGA_Driver) {
        size_t i = mud_data.rfind('\n');

        if (i != std::string::npos) {
            mMudData.append(mud_data, 0, i + 1);
            postKeepingDetectionTail();

            if (mpPostingTimer->interval() != mTimeOut) {
                mpPostingTimer->setInterval(mTimeOut);
            }

            mpPostingTimer->start();
            mIsTimerPosting = true;

            // Appended, as a feedTelnet() from a trigger in that post can have left a partial line ahead of this
            mMudData.append(mud_data, i + 1, std::string::npos);
            mPartialLineHeldSince.start();
        } else {
            if (mMudData.empty()) {
                mPartialLineHeldSince.start();
            }
            mMudData += mud_data;

            if (mpPostingTimer->interval() != mTimeOut) {
                mpPostingTimer->setInterval(mTimeOut);
            }

            // Restarted by every read, not just the first: the timeout is how long the game has to fall quiet, so a
            // line trickling in, in pieces each sooner than that but slower overall, must not be broken up mid-way.
            // Capped, so a game that streams text without a newline still has it shown.
            if (!mpPostingTimer->isActive() || mPartialLineHeldSince.elapsed() < partialLineHoldCap(mTimeOut)) {
                mpPostingTimer->start();
            }
            mIsTimerPosting = true;
        }
    } else {
        mMudData += mud_data;
        postKeepingDetectionTail();
        mMudData = "";
    }
}

void cTelnet::slot_timerPosting()
{
    if (!mIsTimerPosting) {
        return;
    }
    // The flush marker would commit a line held for server-wrap joining just as
    // the flush itself does, so it waits out the pause too:
    if (mpHost && mpHost->serverWrapLineHeldForClose()) {
        mpPostingTimer->start();
        return;
    }
    // A stall between two reads of a flood can let this run ahead of the read already queued with the
    // rest of the line, splitting it - on every dispatcher but Windows', which serves that read first
    if (mReadPending && (!mDeferredInput.isEmpty() || unreadBytes() > 0) && mPartialLineHeldSince.elapsed() < partialLineHoldCap(mTimeOut)) {
        mpPostingTimer->start();
        return;
    }

    // Not scanned for MXP: gotRest() saw these bytes as they came in, and scanning them again with the
    // flush marker would put that, not the read's last bytes, in the tail the next read is joined to
    mMudData += "\r";

    // Ahead of the post, with mMudData left alone after it: during a trigger on this line, a read
    // in its nested event loop or a feedTelnet() can leave a partial line of its own for this timer
    mIsTimerPosting = false;
    postData();
    if (mpHost) {
        mpHost->finalizeMainConsole();
    }
}

void cTelnet::postData(const bool endsWithPromptMarker)
{
    if (!mpHost || mpHost->isClosingDown()) {
        return;
    }

    // Detach the pending data first: a trigger fired inside printOnDisplay() can
    // call feedTelnet(), re-entering here - it must not post this data again.
    std::string data;
    data.swap(mMudData);

    // translateToPlainText() parses its argument in place, so anyone snooping
    // the stream gets a copy of the original bytes:
    std::string original;
    const bool snooped = mpHost->mMMCPServer != nullptr;
    if (snooped) {
        original = data;
    }

    // All data goes through main console's printOnDisplay which calls
    // translateToPlainText - MXP DEST routing happens inside that process.
    // What a trigger feedTelnet()s from in here is not this stream's text, so it must not part this
    // stream's EOR from the GA that follows it
    const char promptEndedBy = std::exchange(mPromptEndedBy, 0);
    if (auto* pModel = mpHost->mainConsoleModelOrNull()) {
        pModel->buffer.setNextChunkEndsWithPromptMarker(endsWithPromptMarker);
    }
    mpHost->printOnDisplay(data, true);
    mPromptEndedBy = promptEndedBy;
    if (mpHost->mMMCPServer && !mpHost->mIsRemoteEchoingActive) {
        mpHost->mMMCPServer->receiveFromPlayer(snooped ? original : data, endsWithPromptMarker);
    }

    // Hand the capacity back so the next packet appends without a malloc. A
    // re-entrant feed may have left a tail of its own behind; that stays.
    if (mMudData.empty()) {
        data.clear();
        mMudData.swap(data);
    }
}

void cTelnet::initStreamDecompressor()
{
    // A stream can still be allocated here - overwriting it would leak it
    // (#10410). inflateEnd() leaves one never initialised (mZstream starts out
    // zeroed) or already ended alone.
    inflateEnd(&mZstream);

    mZstream.zalloc = Z_NULL;
    mZstream.zfree = Z_NULL;
    mZstream.opaque = Z_NULL;
    mZstream.avail_in = 0;
    mZstream.next_in = Z_NULL;
    mUninflatedInput.clear();
    mUninflatedInputComplete = true;

    inflateInit(&mZstream);
}

void cTelnet::refuseCompressedStream()
{
    sendTelnetOption(TN_DONT, mCompressionOption);
    hisOptionState.reset(static_cast<size_t>(mCompressionOption));
    if (mCompressionOption == OPT_COMPRESS) {
        mMCCP_version_1 = false;
    } else {
        mMCCP_version_2 = false;
    }
    mNeedDecompression = false;
    mUninflatedInput.clear();
    // the next start sequence initialises a stream of its own
    inflateEnd(&mZstream);
}

int cTelnet::decompressBuffer(char*& in_buffer, int& length, char* out_buffer)
{
    char* const inputStart = in_buffer;
    const int inputLength = length;

    mZstream.avail_in = length;
    mZstream.next_in = reinterpret_cast<Bytef*>(in_buffer);

    mZstream.avail_out = BUFFER_SIZE;
    mZstream.next_out = reinterpret_cast<Bytef*>(out_buffer);

    int zval = inflate(&mZstream, Z_SYNC_FLUSH);
    int outSize = BUFFER_SIZE - mZstream.avail_out;

    length = mZstream.avail_in;
    in_buffer = reinterpret_cast<char*>(mZstream.next_in);

    // Drop the borrowed caller-buffer pointers now that inflate() is done with
    // them: mZstream is a member, so leaving them set would keep it referencing
    // the caller's stack buffer after we return - a dangling pointer. mZstream
    // should only reference them for the duration of the inflate() call above.
    mZstream.next_in = Z_NULL;
    mZstream.next_out = Z_NULL;

    const auto consumed = static_cast<size_t>(inputLength - length);
    // Nothing has come out of the stream yet and every byte inflate() took is
    // still at hand - this read's, plus the few earlier ones kept for this.
    // Not judged by total_in: zlib leaves it at 0 when it stops for a preset
    // dictionary, six bytes in.
    const bool allInputAtHand = mZstream.total_out == 0 && mUninflatedInputComplete;

    if (zval == Z_NEED_DICT || zval == Z_DATA_ERROR || zval == Z_STREAM_ERROR || zval == Z_MEM_ERROR) {
        // The compressed stream is broken (e.g. the server announced
        // compression but sent uncompressed data). Only Z_STREAM_END used to be
        // handled, so a failed inflate() silently ate all further input and the
        // connection looked dead. Warn, drop compression, and let the caller
        // reprocess the unconsumed input as plain data.
        qWarning() << "cTelnet::decompressBuffer() ERROR - inflate() failed:" << zError(zval) << (mZstream.msg ? mZstream.msg : "") << "- disabling compression";
        //: %1 is the decompression error description. Shown when the server sends a corrupt MCCP (compressed) data stream.
        postMessage(tr("[ WARN  ]  - MCCP decompression error (%1), compression disabled.\n"
                       "If the display looks garbled, please reconnect to the game.")
                            .arg(QString::fromUtf8(zError(zval))));
        // Refuse the version the broken stream was using - with both negotiated,
        // refusing the other one leaves the game compressing - and stop taking
        // its start sequence as one until the game offers it again.
        // A stream that breaks before producing any output was most likely
        // never compressed at all (a game announcing compression and then not
        // using it), so hand back the bytes inflate() took for its header too
        // rather than cutting them off the text.
        if (allInputAtHand) {
            outSize = static_cast<int>(mUninflatedInput.copy(out_buffer, mUninflatedInput.size()));
            in_buffer = inputStart;
            length = inputLength;
        }
        refuseCompressedStream();
        return outSize;
    }

    if (allInputAtHand && zval != Z_STREAM_END && mUninflatedInput.size() + consumed <= scmMaxUninflatedInput) {
        mUninflatedInput.append(inputStart, consumed);
    } else {
        mUninflatedInput.clear();
        mUninflatedInputComplete = false;
    }

    if (zval == Z_STREAM_END) {
        qDebug() << "recv Z_STREAM_END, ending compression";
        this->mNeedDecompression = false;

        hisOptionState.reset(static_cast<size_t>(OPT_COMPRESS));
        hisOptionState.reset(static_cast<size_t>(OPT_COMPRESS2));

        inflateEnd(&mZstream);
        qDebug() << "Listening for new compression sequences";

        // We shouldn't return -1 or an error here, as that prevents any text
        // or any telnet negotiation strings from being properly interpreted
        // by Mudlet, and shown to the user.
        // Returning outSize ensures anything sent before the Z_STREAM_END is
        // shown to the user.
    }
    return outSize;
}


// The offset of the first MCCP v1 or v2 start sequence in data, in either of
// the forms processSocketData() accepts for both versions, or -1
static int findCompressionStart(const char* data, const int length)
{
    for (const char* iac = static_cast<const char*>(std::memchr(data, TN_IAC, length)); iac; iac = static_cast<const char*>(std::memchr(iac + 1, TN_IAC, data + length - iac - 1))) {
        const auto i = static_cast<int>(iac - data);
        if (i + 4 >= length) {
            break;
        }
        if (data[i + 1] == TN_SB && (data[i + 2] == OPT_COMPRESS || data[i + 2] == OPT_COMPRESS2) && (data[i + 3] == TN_WILL || data[i + 3] == TN_IAC) && data[i + 4] == TN_SE) {
            return i;
        }
    }
    return -1;
}

void cTelnet::recordReplayChunk(const qint32 interval, const char* data, const qint32 length)
{
    ++mRecordingChunkCount;
    QDataStream replayStream(mpReplayFile.get());
    replayStream.setVersion(QDataStream::Qt_5_12);
    replayStream << interval; // 4 bytes
    replayStream << length;   // 4 bytes
    replayStream.writeRawData(data, length);
#if defined(DEBUG_RECORDING)
    qDebug().noquote().nospace() << "cTelnet::recordReplayChunk(...) INFO - recording chunk: " << mRecordingChunkCount << " is " << length << " bytes and has an interval of: " << interval
                                 << " mSecond since the previous chunk.";
#endif
}

// A reconnect token signs in without the password and replays get shared, so a Char.Login.Token is
// recorded as its name alone. A name that could still be one is held back, as a message can be split across reads.
QByteArray cTelnet::redactedForReplay(const char* data, const qint32 length)
{
    static constexpr QLatin1StringView loginToken("Char.Login.Token");
    // setGMCPVariables() drops a leading BOM, so a token named after one still reaches the authenticator
    static constexpr QByteArrayView bom("\xEF\xBB\xBF");
    QByteArray recorded;
    recorded.reserve(length);
    for (const char ch : QByteArrayView(data, length)) {
        switch (mReplayRedaction) {
        case ReplayRedaction::Text:
            recorded += ch;
            if (ch == TN_IAC) {
                mReplayRedaction = ReplayRedaction::Iac;
            }
            break;
        case ReplayRedaction::WithheldIac:
            if (ch == TN_IAC) {
                mReplayRedaction = ReplayRedaction::Withheld;
                break;
            }
            // Any IAC but IAC IAC ends what is withheld, as processSocketData() takes it for a missing SE
            recorded += TN_IAC;
            [[fallthrough]];
        case ReplayRedaction::Iac:
            recorded += ch;
            if (ch == TN_SB) {
                mReplayRedaction = ReplayRedaction::SubnegotiationOption;
            } else if (ch == TN_WILL || ch == TN_WONT || ch == TN_DO || ch == TN_DONT) {
                mReplayRedaction = ReplayRedaction::NegotiatedOption;
            } else {
                mReplayRedaction = ReplayRedaction::Text;
            }
            break;
        case ReplayRedaction::NegotiatedOption:
            // The option, even an IAC, as processSocketData() takes it
            recorded += ch;
            mReplayRedaction = ReplayRedaction::Text;
            break;
        case ReplayRedaction::SubnegotiationOption:
            recorded += ch;
            if (static_cast<unsigned char>(ch) == OPT_GMCP) {
                mReplayGmcpName.clear();
                mReplayRedaction = ReplayRedaction::GmcpName;
            } else if (ch == TN_IAC) {
                mReplayRedaction = ReplayRedaction::Iac;
            } else {
                mReplayRedaction = ReplayRedaction::Text;
            }
            break;
        case ReplayRedaction::GmcpName: {
            const bool nameEnds = ch == TN_IAC || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\0';
            if (!nameEnds) {
                mReplayGmcpName += ch;
            }
            QByteArrayView name(mReplayGmcpName);
            if (name.startsWith(bom)) {
                name = name.sliced(bom.size());
            }
            if (!nameEnds) {
                if (!bom.startsWith(mReplayGmcpName) && !loginToken.startsWith(QLatin1StringView(name), Qt::CaseInsensitive)) {
                    recorded += mReplayGmcpName;
                    mReplayRedaction = ReplayRedaction::Text;
                }
                break;
            }
            recorded += mReplayGmcpName;
            if (!loginToken.compare(QLatin1StringView(name), Qt::CaseInsensitive)) {
                mReplayRedaction = ch == TN_IAC ? ReplayRedaction::WithheldIac : ReplayRedaction::Withheld;
            } else {
                recorded += ch;
                mReplayRedaction = ch == TN_IAC ? ReplayRedaction::Iac : ReplayRedaction::Text;
            }
            break;
        }
        case ReplayRedaction::Withheld:
            if (ch == TN_IAC) {
                mReplayRedaction = ReplayRedaction::WithheldIac;
            }
            break;
        }
    }
    return recorded;
}

bool cTelnet::startReplayRecording(const QString& fileName)
{
    if (mRecordReplay) {
        return false;
    }
    mpReplayFile = std::make_unique<QSaveFile>(fileName);
    if (!mpReplayFile->open(QIODevice::WriteOnly)) {
        return false;
    }
    mRecordLastChunkMSecTimeOffset = 0;
    mRecordingChunkTimer.start();
    mRecordingChunkCount = 0;
    mReplayRedactionUnseeded = true;
    mRecordReplay = true;
    return true;
}

bool cTelnet::stopReplayRecording()
{
    mRecordReplay = false;
    return mpReplayFile && mpReplayFile->commit();
}

QString cTelnet::replayRecordingFileName() const
{
    return mpReplayFile ? mpReplayFile->fileName() : QString();
}

QString cTelnet::replayRecordingErrorString() const
{
    return mpReplayFile ? mpReplayFile->errorString() : QString();
}

// Kept in TConsole's context, where the translations already are
bool cTelnet::toggleReplayRecording()
{
    if (!recordingReplay()) {
        const QString directoryLogFile = MudletApp::getMudletPath(enums::profileReplayAndLogFilesPath, mpHost->getName());
        const QString startTime = QDateTime::currentDateTime().toString(qsl("yyyy-MM-dd#HH-mm-ss"));
        QString mLogFileName = qsl("%1/%2.dat").arg(directoryLogFile, startTime);
        // The commit would replace an earlier recording started in the same second
        for (int copy = 2; QFileInfo::exists(mLogFileName); ++copy) {
            mLogFileName = qsl("%1/%2-%3.dat").arg(directoryLogFile, startTime, QString::number(copy));
        }
        const QDir dirLogFile;
        if (!dirLogFile.exists(directoryLogFile)) {
            dirLogFile.mkpath(directoryLogFile);
        }
        if (!startReplayRecording(mLogFileName)) {
            qWarning() << "TConsole: failed to open replay file for writing:" << replayRecordingErrorString();
            //: Informational message displayed when replay recording file could not be opened. %1 is the reason
            mpHost->printSystemMessage(QCoreApplication::translate("TConsole", "Failed to open replay recording file for writing: %1").arg(replayRecordingErrorString()) % QChar::LineFeed);
            return false;
        }
        mpHost->printSystemMessage(QCoreApplication::translate("TConsole", "Replay recording has started. File: %1").arg(replayRecordingFileName()) % QChar::LineFeed);
        return true;
    }
    if (!stopReplayRecording()) {
        qWarning() << "TConsole::slot_toggleReplayRecording: error saving replay: " << replayRecordingErrorString();
        //: Informational message displayed when replay recording is stopped but could not be saved. %1 is the reason
        mpHost->printSystemMessage(QCoreApplication::translate("TConsole", "Replay recording has been stopped, but couldn't be saved: %1").arg(replayRecordingErrorString()) % QChar::LineFeed);
        return false;
    }
    //: Informational message displayed when replay recording is stopped
    mpHost->printSystemMessage(QCoreApplication::translate("TConsole", "Replay recording has been stopped. File: %1").arg(replayRecordingFileName()) % QChar::LineFeed);
    return true;
}

bool cTelnet::loadReplay(const QString& name, QString* pErrMsg)
{
    replayFile.setFileName(name);
    if (replayFile.open(QIODevice::ReadOnly)) {
        if (!pErrMsg) {
            // Only post an information menu if initiated from GUI controls
            postMessage(tr("[ INFO ]  - Loading replay file:\n"
                           "\"%1\".")
                                .arg(name));
            mIsReplayRunFromLua = false;
        } else {
            mIsReplayRunFromLua = true;
        }
        replayStream.setDevice(&replayFile);
        replayStream.setVersion(QDataStream::Qt_5_12);
        loadingReplay = true;
        mReplayPaused = false;
        mReplayChunkPending = false;
        mReplayChunkOwedMsec = 0;
        if (auto* replay = MudletReplay::self(); replay && replay->start(mpHost)) {
            connect(replay, &MudletReplay::signal_replaySpeedChanged, this, &cTelnet::slot_replaySpeedChanged, Qt::UniqueConnection);
            auto [ok, modifiedFormat] = testReadReplayFile();
            if (Q_LIKELY(ok)) {
                mReplayHasFaultyFormat = modifiedFormat;
                replay->announce();
                // This initiates the replay chunk reading/processing cycle:
                loadReplayChunk();
            } else {
                if (pErrMsg) {
                    // Called from lua case:
                    *pErrMsg = tr("Cannot replay file \"%1\", error message was: \"replay file seems to be corrupt\".").arg(name);
                }
                endReplay(pErrMsg ? QString() : tr("[ WARN ]  - The replay has been aborted as the file seems to be corrupt."));
                return false;
            }

        } else {
            loadingReplay = false;
            replayFile.close();
            if (pErrMsg) {
                *pErrMsg = tr("Cannot perform replay, another one may already be in progress. Try again when it has finished.");
            } else {
                postMessage(tr("[ WARN ]  - Cannot perform replay, another one may already be in progress.\n"
                               "Try again when it has finished."));
            }
            return false;
        }
    } else {
        if (pErrMsg) {
            // Call from lua case:
            *pErrMsg = tr("Cannot read file \"%1\", error message was: \"%2\".").arg(name, replayFile.errorString());
        } else {
            postMessage(tr("[ ERROR ] - Cannot read file \"%1\",\n"
                           "error message was: \"%2\".")
                                .arg(name, replayFile.errorString()));
        }
        return false;
    }

    return true;
}

// TODO: https://github.com/Mudlet/Mudlet/issues/5779 - consider enhancing replay system, possibly using the QTimeLine class
void cTelnet::loadReplayChunk()
{
    if (!replayStream.atEnd()) {
        // testReadReplayFile() can leave the status of a short final payload behind
        replayStream.resetStatus();
        qint32 amount = 0;
        qint32 offset = 0;
        if (mReplayHasFaultyFormat) {
            qint64 temp = 0;
            replayStream >> temp;
            // 2^30 milliseconds is over 12 days so that sort of delay between
            // steps is not likely - and only using a 32 bit integer type is
            // going to be okay:
            offset = static_cast<qint32>(temp);
        } else {
            replayStream >> offset;
        }

        replayStream >> amount;

        // testReadReplayFile() vetted the file before playback, but the file can
        // still change or stop being readable while it plays
        const bool headerUsable = replayStream.status() == QDataStream::Ok && offset >= 0 && amount >= 0 && amount <= static_cast<qint32>(BUFFER_SIZE);
        loadedBytes = headerUsable ? replayStream.readRawData(loadBuffer, amount) : -1;
        if (loadedBytes < 0) {
            loadedBytes = 0;
            //: Console message when a replay stops because its file could not be read. The [ WARN ] prefix is column padding shared with Mudlet's other console messages, keep it as it is
            endReplay(tr("[ WARN ]  - The replay has been aborted as the file seems to be corrupt."));
            return;
        }
        // Previous use of loadedBytes + 1 caused a spurious character at end of
        // string display by a qDebug of the loadBuffer contents
        loadBuffer[loadedBytes] = '\0';
        if (auto* replay = MudletReplay::self()) {
            replay->advance(offset);
        }
        mReplayChunkOwedMsec = offset;
        mReplayChunkPending = true;
        if (!mReplayPaused) {
            armReplayChunkTimer();
        }
    } else {
        endReplay(mIsReplayRunFromLua ? QString() : tr("[  OK  ]  - The replay has ended."));
    }
}

void cTelnet::pauseReplay()
{
    if (!loadingReplay || mReplayPaused) {
        return;
    }

    mReplayPaused = true;
    // Banks what is left of the wait rather than the whole gap, so that resuming
    // does not serve the part of it that had already elapsed all over again
    stopReplayChunkTimer();
}

void cTelnet::resumeReplay()
{
    if (!loadingReplay || !mReplayPaused) {
        return;
    }

    mReplayPaused = false;
    // loadReplayChunk() won't arm the timer while paused, so re-arm here. With no chunk pending, the
    // next loadReplayChunk() arms it, and at the end of the file
    // arming it would push the chunk just played through a second time.
    if (mReplayChunkPending) {
        armReplayChunkTimer();
    }
}

// A paused wait is rescaled when it resumes, so only a running one needs re-arming here
void cTelnet::slot_replaySpeedChanged()
{
    if (!loadingReplay || !mReplayChunkPending || mReplayPaused || !mpReplayChunkTimer->isActive()) {
        return;
    }

    stopReplayChunkTimer();
    armReplayChunkTimer();
}

void cTelnet::armReplayChunkTimer()
{
    auto* replay = MudletReplay::self();
    mReplayChunkSpeed = replay ? replay->speed() : 1;
    mpReplayChunkTimer->start(static_cast<int>(mReplayChunkOwedMsec / mReplayChunkSpeed));
    mReplayChunkArmedAt.start();
}

void cTelnet::stopReplayChunkTimer()
{
    if (!mpReplayChunkTimer->isActive()) {
        return;
    }

    mpReplayChunkTimer->stop();
    // Nanoseconds, as at 1024x every real millisecond is a second of the recording
    const qint64 playedMsec = mReplayChunkArmedAt.nsecsElapsed() * mReplayChunkSpeed / 1'000'000;
    mReplayChunkOwedMsec = qMax(qint64{0}, mReplayChunkOwedMsec - playedMsec);
}

void cTelnet::stopReplay()
{
    if (!loadingReplay) {
        return;
    }

    // Reported even for a Lua-started replay, as the user pressed the button:
    //: Console message when the user ends a replay early with the replay toolbar's Stop button. The [  OK  ] prefix is column padding shared with Mudlet's other console messages, keep it as it is
    endReplay(tr("[  OK  ]  - The replay has been stopped."));
}

// The one way out of a replay, however it ends. An empty message says nothing to
// the console, which is what the abort paths want.
void cTelnet::endReplay(const QString& message)
{
    mpReplayChunkTimer->stop();
    mReplayChunkPending = false;
    mReplayPaused = false;
    loadingReplay = false;
    replayFile.close();
    if (!message.isEmpty()) {
        postMessage(message);
    }
    if (mpHost && !mpHost->isClosingDown()) {
        emit signal_replayEnded();
    }
    if (auto* replay = MudletReplay::self()) {
        replay->over();
    }
}

void cTelnet::slot_processReplayChunk()
{
    mReplayChunkPending = false;
    // Counted as processSocketData() counts: a read in a trigger's nested event loop
    // would land ahead of the rest of the chunk
    ++mDecompressionRecursionDepth;
    int datalen = loadedBytes;
    std::string cleandata = "";
    recvdGA = false;
    int forcedOffPrompts = 0;
    for (int i = 0; i < datalen; ++i) {
        char ch = loadBuffer[i];
        if (iac || iac2 || insb || (ch == TN_IAC)) {
            if (!(iac || iac2 || insb) && (ch == TN_IAC)) {
                iac = true;
                command += ch;
            } else if (iac && (ch == TN_IAC) && (!insb)) {
                //2. seq. of two IACs
                iac = false;
                cleandata += ch;
                mStringSequence.feed(ch);
                forgetPromptEnd();
                command = "";
            } else if (iac && (!insb) && ((ch == TN_WILL) || (ch == TN_WONT) || (ch == TN_DO) || (ch == TN_DONT))) {
                //3. IAC DO/DONT/WILL/WONT
                iac = false;
                iac2 = true;
                command += ch;
            } else if (iac2) {
                //4. IAC DO/DONT/WILL/WONT <command code>
                iac2 = false;
                command += ch;
                processTelnetCommand(command);
                command = "";
            } else if (iac && (!insb) && (ch == TN_SB)) {
                //5. IAC SB
                iac = false;
                insb = true;
                command += ch;
            } else if (iac && (!insb) && (ch == TN_SE)) {
                //6. IAC SE without IAC SB - error - ignored
                command = "";
                iac = false;
            } else if (insb) {
                //7. inside IAC SB
                command += ch;
                if (iac && (ch == TN_SE)) { //IAC SE - end of subcommand
                    std::string subnegotiation;
                    subnegotiation.swap(command);
                    iac = false;
                    insb = false;
                    processSubnegotiation(subnegotiation, cleandata);
                } else if (iac) {
                    if (ch == TN_IAC) { // escaped TN_IAC, as the socket path unescapes it
                        command.pop_back();
                    }
                    iac = false;
                } else if (ch == TN_IAC) {
                    iac = true;
                }
            } else {
                //8. IAC fol. by something else than IAC, SB, SE, DO, DONT, WILL, WONT
                iac = false;
                command += ch;
                processTelnetCommand(command);
                //this could have set receivedGA to true; we'll handle that later
                command = "";
            }
        } else if (ch == TN_BELL) {
            // Not rung, unlike the socket path, but needs its own branch: textRunEnd() stops at a
            // bell, so the run branch would measure an empty run and put the loop
            // back on the same byte for ever.
            cleandata += ch;
            mStringSequence.feed(ch);
            forgetPromptEnd();
        } else if (ch != '\r' && ch != '\0') {
            // Nearly all of a chunk is text that goes straight through, so it
            // goes across a run at a time rather than a byte at a time:
            const int runEnd = textRunEnd(loadBuffer, i, datalen);
            cleandata.append(loadBuffer + i, runEnd - i);
            mStringSequence.feed(loadBuffer + i, static_cast<size_t>(runEnd - i));
            i = runEnd - 1;
            forgetPromptEnd();
        }

        if (recvdGA) {
            recvdGA = false;
            if (!mFORCE_GA_OFF) {
                mGA_Driver = true;
                // '\xff' marks the line as a prompt for isPrompt() and prompt triggers, as on the socket path
                cleandata.push_back('\xff');
                mStringSequence.feed('\xff');
                gotPrompt(cleandata);
                cleandata = "";
                emit signal_promptReceived();
            } else {
                cleandata.push_back('\n');
                mStringSequence.feed('\n');
                ++forcedOffPrompts;
            }
        }
    } //for

    if (!cleandata.empty()) {
        gotRest(cleandata);
    }
    mPromptStartPosted = false;
    for (int prompt = 0; prompt < forcedOffPrompts; ++prompt) {
        emit signal_promptReceived();
    }

    if (mpHost) {
        mpHost->finalizeMainConsole();
    }
    --mDecompressionRecursionDepth;
    if (loadingReplay) {
        loadReplayChunk();
    }
}

void cTelnet::slot_socketReadyToBeRead()
{
#if defined(DEBUG_TELNET) && (DEBUG_TELNET & 4)
    qDebug().noquote() << "cTelnet::slot_socketReadyToBeRead() INFO - called.";
#endif
    // Anything arriving after the KaVir handshake pattern was spotted belongs to
    // the connection autoEnableTTYPEVersion() is about to drop, so leave it unread
    // rather than negotiate with it:
    if (!mpHost || mpHost->isClosingDown() || !connectionAdopted() || mDeferredReconnect) {
        return;
    }

    if (mNetworkLatencyFromKernel && mpSocket) {
        readKernelNetworkLatency();
    } else if (mWaitingForResponse) {
        finishNetworkLatencyMeasurement();
    }

    // One read to an event-loop turn however long a flood lasts, or input, timers and painting wait for
    // them all. The pending read takes it from here; Qt's Windows dispatcher serves this ahead of every timer.
    if (mReadPending) {
        return;
    }
    readPendingSocketData();
    // Queued even with nothing left to read: QSslSocket emits readyRead() for each record it decrypts,
    // many in one turn, and those after this one have to wait for the next turn
    if (!mReadPending) {
        mReadPending = true;
        QMetaObject::invokeMethod(this, &cTelnet::readPendingSocketData, Qt::QueuedConnection);
    }
}

// Requeues itself for what is left after one BUFFER_SIZE read, or deferred by a drain: readyRead()
// fires only on fresh bytes, so the rest of a burst would sit unseen until the server sent again. Not drained via
// slot_socketReadyToBeRead(): the leftovers predate any command a trigger has since sent, so treating
// them as that command's reply would report a latency of nearly nothing.
void cTelnet::readPendingSocketData()
{
    mReadPending = false;
    // drainBeforeDisconnection() does the reading once the close is noticed
    if (!mpHost || mpHost->isClosingDown() || !connectionAdopted() || mDeferredReconnect || mDisconnectionPending) {
        return;
    }
    // A trigger is running a nested event loop: a read now, from a socket or a transport, would land
    // in the middle of the one it is part of. mReadPending keeps it to one retry at a time
    if (mDecompressionRecursionDepth > 0) {
        mReadPending = true;
        QTimer::singleShot(10ms, this, &cTelnet::readPendingSocketData);
        return;
    }

    // A trigger's nested event loop can have postponed one during that read
    if (readSocketDataOnce() && !mReadPending) {
        mReadPending = true;
        QMetaObject::invokeMethod(this, &cTelnet::readPendingSocketData, Qt::QueuedConnection);
    }
}

// Processes one read's worth and answers whether more is waiting.
bool cTelnet::readSocketDataOnce()
{
    int amount = 0;
    if (!mDeferredInput.isEmpty()) {
        QByteArray deferred;
        deferred.swap(mDeferredInput);
        amount = static_cast<int>(deferred.size());
        processSocketData(deferred.data(), amount);
    } else if (mpSocket) {
        std::array<char, BUFFER_SIZE + 10> in_buffer;

        amount = static_cast<int>(mpSocket->read(in_buffer.data(), BUFFER_SIZE));
        // The read queued behind every readyRead() finds nothing once a burst is in, and inside a
        // trigger's nested event loop at the depth cap that would warn of lost data
        if (amount > 0) {
            processSocketData(in_buffer.data(), amount);
        }
    } else if (unreadBytes() > 0) {
        std::array<char, BUFFER_SIZE + 10> in_buffer;

        amount = static_cast<int>(std::min<qint64>(unreadBytes(), BUFFER_SIZE));
        std::memcpy(in_buffer.data(), mTransportInput.constData() + mTransportInputRead, static_cast<size_t>(amount));
        mTransportInputRead += amount;
        if (mTransportInputRead == mTransportInput.size()) {
            mTransportInput.clear();
            mTransportInputRead = 0;
        }
        processSocketData(in_buffer.data(), amount);
    }

    // amount > 0 as well as bytesAvailable(): a read that yields nothing while the
    // socket still reports bytes would otherwise requeue forever, spinning a core
    // for as long as the connection stayed in that state.
    return amount > 0 && (!mDeferredInput.isEmpty() || unreadBytes() > 0);
}

// mpSocket's counterpart: from the connection being made until finishDisconnection() lets it go
bool cTelnet::connectionAdopted() const
{
    return mpSocket || mTransportState == TransportState::Connected || mTransportState == TransportState::Closed;
}

qint64 cTelnet::unreadBytes() const
{
    if (mpSocket) {
        return mpSocket->bytesAvailable();
    }
    return mTransportInput.size() - mTransportInputRead;
}

void cTelnet::loopbackTest(QByteArray& data)
{
    ++mLoopbackProcessingDepth;
    const auto loopbackGuard = qScopeGuard([this] {
        --mLoopbackProcessingDepth;
    });
    // A connection's leftover input is not this feed's to process
    QByteArray connectionInput;
    connectionInput.swap(mDeferredInput);
    processSocketData(data.data(), static_cast<int>(data.size()), true);
    // There is no later read for fed data to wait for
    while (!mDeferredInput.isEmpty()) {
        QByteArray deferred;
        deferred.swap(mDeferredInput);
        processSocketData(deferred.data(), static_cast<int>(deferred.size()), true);
    }
    mDeferredInput.swap(connectionInput);
}

void cTelnet::processSocketData(char* in_buffer, int amount, const bool loopbackTesting)
{
    // The depth count (see scmMaxDecompressionRecursion) is per-connection, so one profile's drain or a
    // re-entrant feedTelnet() can't spend another connection's budget.
    // Being a member, a level leaked by an early return would be permanent:
    // scmMaxDecompressionRecursion of them and the connection refuses all further
    // data, so the count comes off in a guard rather than at each return.
    ++mDecompressionRecursionDepth;
    const auto recursionGuard = qScopeGuard([this] {
        --mDecompressionRecursionDepth;
        // A second decrement reinstated on any of the exits below would drive
        // the count negative and quietly disable the cap altogether:
        Q_ASSERT(mDecompressionRecursionDepth >= 0);
    });

    if (mDecompressionRecursionDepth > scmMaxDecompressionRecursion) {
        qWarning() << "cTelnet::processSocketData(...) WARNING - recursion depth exceeded, dropping remaining data";
        if (mNeedDecompression) {
            // A drain defers its input rather than going this deep, so this is
            // processing nested inside one, such as a feedTelnet() from a trigger
            // at its deepest level. zlib cannot pick a stream up again past what
            // is dropped here, so refuse the stream and have the game fall back
            // to plain text.
            //: Shown when data is processed nested too deeply to do safely (e.g. feedTelnet() called from a trigger while a large compressed read is being shown) while MCCP compression is on.
            postMessage(tr("[ WARN  ]  - Too much compressed data to process at once, some was lost - compression disabled.\n"
                           "If the display looks garbled, please reconnect to the game."));
            refuseCompressedStream();
            return;
        }
        //: Shown when data is processed nested too deeply to do safely (e.g. feedTelnet() called from a trigger while a large compressed read is being shown).
        postMessage(tr("[ WARN  ]  - Too much data to process at once, some may have been lost."));
        return;
    }

    // On the heap: the drain at the end re-enters this function once per
    // output buffer, and nine 100 KB frames do not fit in the 1 MB main-thread
    // stack Windows builds get. The frame is reserved in the prologue, so even
    // the level the cap refuses pays for one.
    const std::unique_ptr<char[]> out_buffer(new char[BUFFER_SIZE + 10]);

    // read() reports -1 on error and 0 when nothing was available; loopbackTest()
    // narrows a qsizetype into this int, so treat every non-positive value the
    // same rather than testing for -1 exactly. Terminating before this point is
    // what wrote a NUL outside the caller's buffer - see issue #1065.
    if (amount <= 0) {
        return;
    }
    // Negotiation and out-of-band data alone answer nothing. Reported after the
    // read is parsed, so a WONT in it ends the hold instead.
    bool gameSpoke = false;
    const auto dataArrivedGuard = qScopeGuard([this, &gameSpoke] {
        if (mpHost && gameSpoke) {
            mpHost->gameDataArrived();
        }
    });
    // Restates the input contract for decompressBuffer() below, which may swap
    // `buffer` over to out_buffer before the terminator is written again.
    in_buffer[amount] = '\0';

    std::string cleandata;
    int forcedOffPrompts = 0;
    qint32 datalen = 0;
    datalen = amount;
    char* buffer = in_buffer;

    char* remainingData = nullptr;
    int remainingAmount = 0;

    if (mNeedDecompression) {
        datalen = decompressBuffer(in_buffer, amount, out_buffer.get());
        buffer = out_buffer.get();
        // decompressBuffer() only fills one output buffer per call and drops
        // out of compression on stream end or a broken stream. Anything it did
        // not consume - more compressed data, or plain data past the stream -
        // must still be processed, so queue it (see the re-entry at the end).
        if (amount > 0) {
            remainingData = in_buffer;
            remainingAmount = amount;
        }
    }
    // TODO: https://github.com/Mudlet/Mudlet/issues/5780 (4 of 7) - investigate switching from using `char[]` to `std::array<char>`
    buffer[static_cast<size_t>(datalen)] = '\0';

    // About what stripping telnet leaves of the read (decompression already
    // went through out_buffer above):
    cleandata.reserve(static_cast<size_t>(datalen));

    // A read can come to nothing once inflated, or once redacted below. Older Mudlets
    // refuse a replay holding an empty chunk, so its wait carries over to the next chunk.
    const bool recordingThisRead = !loopbackTesting && mRecordReplay && datalen > 0;
    // Replays play back without a decompressor, so what follows an MCCP start
    // sequence in a plain read is held back until parsing shows whether
    // compression really starts there. Looked for whatever has been negotiated,
    // as the game's WILL can come in the same read.
    const int compressionStartAt = (recordingThisRead && !mNeedDecompression) ? findCompressionStart(buffer, datalen) : -1;
    const char* const heldBackToRecord = compressionStartAt >= 0 ? buffer + compressionStartAt : nullptr;
    const qint32 heldBackLength = compressionStartAt >= 0 ? datalen - compressionStartAt : 0;
    bool heldBackRecorded = false;
    // Until a chunk carries it, this read's wait carries over to the next one.
    // QElapsedTimer::elapsed() returns a qint64, it replaces a
    // previous QTime::elapsed() which returns a int (effectively a
    // qint32):
    qint32 waitToRecord = recordingThisRead ? static_cast<qint32>(mRecordingChunkTimer.elapsed()) - mRecordLastChunkMSecTimeOffset : 0;
    bool waitRecorded = false;
    const auto recordPart = [this, &waitToRecord, &waitRecorded](const char* data, const qint32 length) {
        // Processing can end the recording, e.g. a script disconnecting
        if (length > 0 && mRecordReplay) {
            const QByteArray recorded = redactedForReplay(data, length);
            // What redaction held back from the read before can take this past the most playback accepts in a chunk
            for (qsizetype from = 0; from < recorded.size(); from += static_cast<qsizetype>(BUFFER_SIZE)) {
                const auto size = std::min(static_cast<qsizetype>(BUFFER_SIZE), recorded.size() - from);
                recordReplayChunk(waitToRecord, recorded.constData() + from, static_cast<qint32>(size));
                waitToRecord = 0;
                waitRecorded = true;
            }
        }
    };
    if (recordingThisRead) {
        if (mReplayRedactionUnseeded) {
            // Seeded here rather than when recording starts: that can be partway through a read, or before connecting resets the parser.
            // Started inside a subnegotiation, the recording would play its rest back as text, and it could be a token.
            if (insb) {
                mReplayRedaction = iac ? ReplayRedaction::WithheldIac : ReplayRedaction::Withheld;
            } else if (iac2) {
                mReplayRedaction = ReplayRedaction::NegotiatedOption;
            } else {
                mReplayRedaction = iac ? ReplayRedaction::Iac : ReplayRedaction::Text;
            }
            mReplayRedactionUnseeded = false;
        }
        recordPart(buffer, heldBackToRecord ? compressionStartAt : datalen);
    }

    recvdGA = false;

    for (int i = 0; i < datalen; ++i) {
        char ch = buffer[i];

        if (iac || iac2 || insb || (ch == TN_IAC)) {
            if (!(iac || iac2 || insb) && (ch == TN_IAC)) {
                iac = true;
                command += ch;
            } else if (iac && (ch == TN_IAC) && (!insb)) {
                //2. seq. of two IACs
                iac = false;
                cleandata += ch;
                mStringSequence.feed(ch);
                forgetPromptEnd();
                command = "";
            } else if (iac && (!insb) && ((ch == TN_WILL) || (ch == TN_WONT) || (ch == TN_DO) || (ch == TN_DONT))) {
                //3. IAC DO/DONT/WILL/WONT
                iac = false;
                iac2 = true;
                command += ch;
            } else if (iac2) {
                //4. IAC DO/DONT/WILL/WONT <command code>
                iac2 = false;
                command += ch;
                processTelnetCommand(command);
                command = "";
                if (mDeferredReconnect && !loopbackTesting) {
                    // That announcement completed the KaVir handshake pattern (see
                    // autoEnableTTYPEVersion()), so this connection is about to be
                    // replaced: no further negotiation in it may be acted on. Only
                    // this branch needs the check - the pattern is built from option
                    // announcements, which nothing else dispatches. Text received
                    // before it is still shown, and the half-parsed state the break
                    // leaves behind is cleared by reset() on the next connection.
                    // Data fed in by a script is nobody's connection, so it is not
                    // the doomed one's and must not be cut short.
                    break;
                }
            } else if (iac && (!insb) && (ch == TN_SB)) {
                //5. IAC SB
                iac = false;
                insb = true;
                command += ch;
            } else if (iac && (!insb) && (ch == TN_SE)) {
                //6. IAC SE without IAC SB - error - ignored
                command = "";
                iac = false;
            } else if (insb) {
                if (mDiscardingOversizedSubnegotiation) {
                    // Past the size cap for this subnegotiation: drop the rest
                    // of it (do not buffer, interpret or display it) until the
                    // closing IAC SE arrives, then resume normal processing.
                    if (iac) {
                        if (ch == TN_SE) {
                            mDiscardingOversizedSubnegotiation = false;
                            insb = false;
                        }
                        // IAC SE ends it; an escaped IAC IAC (or any other IAC
                        // pair) is just more discarded payload - either way stop
                        // tracking this IAC.
                        iac = false;
                    } else if (ch == TN_IAC) {
                        iac = true;
                    }
                    continue;
                }

                // IAC SB COMPRESS WILL SE for MCCP v1 (unterminated invalid telnet sequence)
                // IAC SB COMPRESS2 IAC SE for MCCP v2
                if ((mMCCP_version_1 || mMCCP_version_2) && (!mNeedDecompression)) {
                    // TODO this code looks ahead instead of using the state machine.
                    // This is not a good idea.
                    char _ch = buffer[i];
                    if (((_ch == OPT_COMPRESS) && mMCCP_version_1) || ((_ch == OPT_COMPRESS2) && mMCCP_version_2)) {
                        bool _compress = false;

                        if ((i > 1) && (i + 2 < datalen)) {
                            if ((buffer[i - 2] == TN_IAC) && (buffer[i - 1] == TN_SB) && (buffer[i + 1] == TN_WILL) && (buffer[i + 2] == TN_SE)) {
                                qDebug() << "MCCP version 1 starting sequence";
                                _compress = true;
                            }

                            if ((buffer[i - 2] == TN_IAC) && (buffer[i - 1] == TN_SB) && (buffer[i + 1] == TN_IAC) && (buffer[i + 2] == TN_SE)) {
                                qDebug() << "MCCP version 2 starting sequence";
                                _compress = true;
                            }
                        }

                        if (_compress && buffer == out_buffer.get()) {
                            // Inflating the rest of out_buffer back into out_buffer overlaps source and
                            // destination, and a server has no reason to nest a compressed stream in its own
                            // decompressed output, so the start sequence is skipped whole: MCCP1's has no
                            // IAC before its SE and would otherwise leave the parser inside a subnegotiation.
                            qWarning() << "cTelnet::processSocketData(...) WARNING - ignoring an MCCP start sequence found inside decompressed data";
                            i += 2;
                            iac = false;
                            insb = false;
                            command = "";
                            goto MAIN_LOOP_END;
                        }

                        if (_compress) {
                            mNeedDecompression = true;
                            mCompressionOption = _ch;
                            // from this position in stream onwards, data will be compressed by zlib
                            gameSpoke = gameSpoke || !cleandata.empty();
                            gotRest(cleandata);
                            cleandata = "";
                            initStreamDecompressor();
                            if (heldBackToRecord && !heldBackRecorded) {
                                // The start sequence is left out: playback has no MCCP handling, and
                                // MCCP1's has no IAC before its SE, so it would swallow what follows
                                recordPart(heldBackToRecord, static_cast<qint32>(buffer + i - 2 - heldBackToRecord));
                                heldBackRecorded = true;
                            }
                            // The parser starts the compressed stream clean, and the start sequence that got it there is not recorded
                            const bool gmcpNameHeld = mReplayRedaction == ReplayRedaction::GmcpName;
                            mReplayRedaction = ReplayRedaction::Text;
                            if (heldBackToRecord && gmcpNameHeld) {
                                // Even a whole token name has no data with it here, as the parser ended its subnegotiation
                                const QByteArray name = std::exchange(mReplayGmcpName, {});
                                recordPart(name.constData(), static_cast<qint32>(name.size()));
                            }
                            buffer += i + 3; //bugfix: BenH
                            int restLength = datalen - i - 3;

                            if (restLength > 0) {
                                datalen = decompressBuffer(buffer, restLength, out_buffer.get());
                                if (heldBackRecorded) {
                                    recordPart(out_buffer.get(), datalen);
                                }
                                // queue input left over past this compressed chunk
                                // (decompressBuffer() advanced 'buffer' to it) for
                                // reprocessing at the end of this pass
                                if (restLength > 0) {
                                    remainingData = buffer;
                                    remainingAmount = restLength;
                                }
                                buffer = out_buffer.get();
                                i = -1; // start processing buffer from the beginning.
                            } else {
                                datalen = 0;
                                i = -1; // end the loop, this will make i and datalen the same.
                            }
                            // compressed data starts in clean state
                            iac = false;
                            insb = false;
                            command = "";
                            goto MAIN_LOOP_END;
                        }
                    }
                }

                //7. inside IAC SB
                int runEnd = i + 1;
                // A payload byte brings the rest of its run up to the next IAC along with it,
                // unless an MCCP start could still follow, which the check above looks for a
                // byte at a time; the run stops at the cap so that trips on the same byte
                if (!iac && ch != TN_IAC && !((mMCCP_version_1 || mMCCP_version_2) && !mNeedDecompression)) {
                    const auto* nextIac = static_cast<const char*>(std::memchr(buffer + runEnd, TN_IAC, datalen - runEnd));
                    runEnd = nextIac ? static_cast<int>(nextIac - buffer) : datalen;
                    runEnd = static_cast<int>(std::min<size_t>(runEnd, i + 1 + MAX_TELNET_SUBNEGOTIATION_LENGTH - command.size()));
                }
                command.append(buffer + i, runEnd - i);
                i = runEnd - 1;

                if (command.size() > MAX_TELNET_SUBNEGOTIATION_LENGTH) {
                    // The server opened an IAC SB but is flooding its payload
                    // with no IAC SE: stop buffering (to bound memory) and drop
                    // the rest of the subnegotiation until IAC SE, rather than
                    // resuming normal processing and leaking the unterminated
                    // payload into the display/command stream.
                    qWarning().nospace() << "cTelnet::processSocketData(...) WARNING - telnet subnegotiation exceeded " << MAX_TELNET_SUBNEGOTIATION_LENGTH
                                         << " bytes without an IAC SE terminator, dropping the rest until IAC SE.";
                    command = "";
                    mDiscardingOversizedSubnegotiation = true;
                    iac = false;
                    continue;
                }

                if (iac && (ch == TN_SE)) { //IAC SE - end of subcommand
                    // The parser is reset first: what the handler posts can run
                    // triggers that feedTelnet() back in here
                    std::string subnegotiation;
                    subnegotiation.swap(command);
                    iac = false;
                    insb = false;
                    processSubnegotiation(subnegotiation, cleandata);
                } else if (iac && (ch == TN_IAC)) { // escaped TN_IAC
                    command.pop_back();
                    iac = false;
                } else if (iac) {
                    // Telnet options within a subcommand are not supported.
                    // We assume that the SE went missing, possibly due to a
                    // server bug, and try to recover.
                    // Cf. https://github.com/Mudlet/Mudlet/issues/4385
                    command.pop_back();
                    command += TN_SE;
                    std::string subnegotiation;
                    subnegotiation.swap(command);
                    iac = false;
                    insb = false;
                    processSubnegotiation(subnegotiation, cleandata);

                    if (!mIncompleteSB) {
                        mIncompleteSB = true;
                        qWarning(R"("TELNET: the server did not properly complete a subnegotiation (code %02x).
Some data loss is likely - please mention this problem to the game admins.)",
                                 subnegotiation[2]);
                    }

                    // Re-enter the state machine.
                    command = TN_IAC;
                    iac = true;
                    insb = false;
                    i -= 1;
                } else if (ch == TN_IAC) {
                    iac = true;
                }
            } else {
                //8. IAC fol. by something else than IAC, SB, SE, DO, DONT, WILL, WONT
                iac = false;
                command += ch;
                processTelnetCommand(command);
                //this could have set receivedGA to true; we'll handle that later
                command = "";
            }
        } else if (ch == TN_BELL) {
            // detected here rather than in TTextEdit so it fires once per
            // received bell, not on every screen refresh; the one that ends a
            // string sequence is that sequence's terminator, not a bell
            if (!mStringSequence.open()) {
                emit signal_bell();
            }
            mStringSequence.feed(ch);
            cleandata += ch;
            forgetPromptEnd();
        } else if (ch != '\r' && ch != '\0') {
            // Nearly all of a read is text that goes straight through, so it
            // goes across a run at a time rather than a byte at a time:
            const int runEnd = textRunEnd(buffer, i, datalen);
            cleandata.append(buffer + i, runEnd - i);
            mStringSequence.feed(buffer + i, static_cast<size_t>(runEnd - i));
            i = runEnd - 1;
            forgetPromptEnd();
        }
    MAIN_LOOP_END:
        if (recvdGA) {
            if (!mFORCE_GA_OFF) {
                mGA_Driver = true;

                cleandata.push_back('\xff');
                mStringSequence.feed('\xff');
                recvdGA = false;
                gameSpoke = true;
                gotPrompt(cleandata);
                cleandata = "";
                // After the text is posted, so a link in it has been registered by the time its own prompt counts
                emit signal_promptReceived();
            } else {
                // Not posted here: a script's trigger for this text has to see this read's GMCP, as it runs after that
                cleandata.push_back('\n');
                mStringSequence.feed('\n');
                recvdGA = false;
                ++forcedOffPrompts;
            }
        }
    } //for

    if (!cleandata.empty()) {
        gameSpoke = true;
        gotRest(cleandata);
    }
    mPromptStartPosted = false;
    for (int prompt = 0; prompt < forcedOffPrompts; ++prompt) {
        emit signal_promptReceived();
    }

    if (heldBackToRecord && !heldBackRecorded) {
        recordPart(heldBackToRecord, heldBackLength);
    }

    // Reprocess data left over after this decompression pass (more compressed
    // data than fit in one output buffer, or plain data past the end of the
    // compressed stream). finalize() runs only at the deepest level. A pending
    // reconnect makes this leftover the dropped connection's, same as the bytes
    // the loop above stopped at.
    if (remainingData && remainingAmount > 0 && !(mDeferredReconnect && !loopbackTesting)) {
        // the leftover arrived in the same read, so it has no wait of its own;
        // a part deferred below is recorded with the wait for its turn
        if (waitRecorded) {
            mRecordLastChunkMSecTimeOffset = static_cast<qint32>(mRecordingChunkTimer.elapsed());
        }
        if (mDecompressionRecursionDepth < scmMaxDecompressionRecursion) {
            processSocketData(remainingData, remainingAmount, loopbackTesting);
            return;
        }
        // Another level would be refused, and losing the rest of a compressed
        // stream garbles everything after it, so leave it for the next
        // event-loop turn (loopbackTest() takes it in straight away)
        mDeferredInput.append(remainingData, remainingAmount);
    }

    if (mpHost) {
        mpHost->finalizeMainConsole();
    }

    if (waitRecorded) {
        mRecordLastChunkMSecTimeOffset = static_cast<qint32>(mRecordingChunkTimer.elapsed());
    }
}

void cTelnet::raiseProtocolEvent(const QString& name, const QString& protocol)
{
    TEvent event{};
    event.mArgumentList.append(name);
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(protocol);
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mpHost->raiseEvent(event);
}

// credit: https://github.com/qflow/websockets
// Also see: https://stackoverflow.com/a/5435430/4805858
// particularly the comment: "Note that keepalive won't detect a failure until
// at least the configured keepalive_time + (keepalive_intrvl*keepalive_probes).
// I think by default if you don't change the settings this can default to over
// an hour!" – bdk Mar 25 '11 at 17:50
void cTelnet::setKeepAlive(int socketHandle)
{
    // Switch the keep-alive option on:
    int on = 1;
    // allow 75 seconds to set up connection {*nix-like OS default}:
    int init = 75;
    // send keepalive after 2 minutes of inactivity (after the init period)
    // {2 hours is default}:
    constexpr int timeout = 2 * 60;
    // send a keepalive packet every 75 seconds {*nix-like 0S default}:
    int interval = 75;
    // send up to 10 keepalive packets out - then disconnect if no response:
    int count = 10;
#if defined(Q_OS_WINDOWS)
    // Both Windows 32 and 64 bit despite the "32"

    // Windows is hardwired to use 10 for the count value (TCP_KEEPCNT) in Vista
    // and later.
    // https://msdn.microsoft.com/en-us/library/windows/desktop/dd877220(v=vs.85).aspx
    Q_UNUSED(count)
    Q_UNUSED(init)
    struct tcp_keepalive
    {
        u_long onoff;             // off = 0; on = not 0; default off
        u_long keepalivetime;     // milliseconds, default = 7,200,000 = 2 hours
        u_long keepaliveinterval; // milliseconds, default = 1000 = 1 second
    } alive;
    alive.onoff = on;
    alive.keepalivetime = timeout * 1000;
    alive.keepaliveinterval = interval * 1000;
    DWORD dwBytesRet = 0;
    WSAIoctl(socketHandle, SIO_KEEPALIVE_VALS, &alive, sizeof(alive), NULL, 0, &dwBytesRet, NULL, NULL);

#else // For OSes other than Windows:

#if defined(Q_OS_LINUX) || defined(Q_OS_DARWIN) || defined(Q_OS_OPENBSD)
    setsockopt(socketHandle, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
#else
    // FreeBSD always has the Keep-alive option enabled, so the above is not
    // usable
    Q_UNUSED(on)
#endif

    // The effect is that (on FreeBSD) "init" seconds is allowed to set up the
    // connection, then after (all OSes) "timeout" seconds with no traffic a
    // keep-alive is sent - which should wake up the far end, if it does not
    // another one is sent after a further "interval" seconds and if NO response
    // is received after "count" of those keep alives then Mudlet will close the
    // socket itself - declaring the remote end dead... we are hoping that that
    // does not happen so that the FIRST keep-alive does what it is supposed to!

    // Time to establish connection on new, unconnected sockets, in seconds
#if defined(Q_OS_FREEBSD)
    // Only an option on FreeBSD:
    setsockopt(socketHandle, IPPROTO_TCP, TCP_KEEPINIT, &init, sizeof(init));
#else
    Q_UNUSED(init)
#endif

    // Start keepalives after this interval of idleness, in seconds:
#if defined(Q_OS_DARWIN)
    // TCP_KEEPIDLE is TCP_KEEPALIVE on macOS and iOS
    setsockopt(socketHandle, IPPROTO_TCP, TCP_KEEPALIVE, &timeout, sizeof(timeout));
#elif defined(Q_OS_OPENBSD)
    // There does not appear to be a per-socket option for TCP_KEEPALIVE on OpenBSD
    // only a system wide one
#else
    setsockopt(socketHandle, IPPROTO_TCP, TCP_KEEPIDLE, &timeout, sizeof(timeout));
#endif

#if !defined(Q_OS_OPENBSD)
    // There does not appear to be a per-socket options for these on OpenBSD
    // only system wide one:

    // Interval between keep-alives, in seconds:
    setsockopt(socketHandle, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
    // Number of failed keep alives before forcing a close:
    setsockopt(socketHandle, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof(count));
#endif // !defined(Q_OS_OPENBSD)
#endif // !defined(Q_OS_WINDOWS)
}

// Used to convert a collection of Bytes in the current MUD Server encoding
// to the UTF-16BE encoding used for QString and then back to a series of bytes
// as a QByteArray - note that it does NOT retain states between calls as it
// assumes each call is a complete separate chunk of text - should this not
// prove to be the case in practice it will be necessary to fork-off separate
// instances of this method for each OOB protocol that uses this DECODER:
QByteArray cTelnet::decodeBytes(const char* bytes)
{
    if (!mEncoding.isEmpty() && mEncoding != "ASCII") {
        // Convert from given encoding to QString UTF-16BE Unicode form, then to UTF-8:
        return TEncodingHelper::decode(QByteArray(bytes), mEncoding).toUtf8();
    }
    return QByteArray(bytes);
}

// Converts a Unicode (UTF-8) encoded std::string into the current Mud Server
// encoding and cooks any 0xff bytes by doubling them to get them through Telnet
// protocol handling in the Server - this is needed, at least, for the following
//  characters in the following encodings which WILL become the 0xff value:
// 'ÿ' {U+00FF Latin small letter y with diaeresis} ==> ISO 8859-1/9/14/15/16
// '˙' {U+02D9 Dot above}                          ==> ISO 8859-2/3/4
// 'џ' {U+045F Cyrillic small letter dzhe}         ==> ISO 8859-5
// 'ĸ' {U+0138 Latin small letter kra}             ==> ISO 8859-10
// '’' {U+2019 Right single quotation mark}        ==> ISO 8859-13
// '<nbsp>' {U+00A0 Non-breaking space}            ==> CP-850
std::string cTelnet::encodeAndCookBytes(const std::string& data)
{
    if (!mEncoding.isEmpty() && mEncoding != "ASCII") {
        // Convert from UTF8 std::string to QString, then encode to Mud Server encoding
        return escapeIac(TEncodingHelper::encode(QString::fromStdString(data), mEncoding).toStdString());
    }
    return escapeIac(data);
}

// GMCP is UTF-8 whatever the game's encoding, and a packager's MUDLET_VERSION_BUILD can make the suffix non-ASCII
std::string cTelnet::coreHelloMessage(const QString& buildSuffix)
{
    return escapeIac(std::string(R"(Core.Hello { "client": ")") + MudletApp::clientName().toStdString() + R"(", "version": ")" + APP_VERSION + buildSuffix.toUtf8().constData() + R"("})");
}

// A lone 0xff byte in outbound data would be read as the start of a telnet
// command by the Server, so each one has to be sent doubled:
std::string cTelnet::escapeIac(std::string data)
{
    auto position = data.find(TN_IAC);
    while (position != std::string::npos) {
        data.insert(position, 1, TN_IAC);
        position = data.find(TN_IAC, position + 2);
    }
    return data;
}

std::string cTelnet::buildChannel102Message(const std::string& payload)
{
    std::string message;
    message += TN_IAC;
    message += TN_SB;
    message += OPT_102;
    // Only the payload is escaped. Doubling the framing IAC bytes as well would
    // make the server read a literal 0xFF data byte followed by the rest of the
    // subnegotiation as raw text, rather than a 102 subnegotiation at all.
    message += escapeIac(payload);
    message += TN_IAC;
    message += TN_SE;
    return message;
}

void cTelnet::setPostingTimeout(const int timeout)
{
    if (mTimeOut != timeout) {
        mTimeOut = timeout;
    }
}

// Tries reading the replay in two different manners depending on whether the
// the first integer value in the chunk data uses 4 (original) or 8 (modified)
// bytes - as an unintended side effect of https://github.com/Mudlet/Mudlet/pull/4400
// - returns two booleans, the first is true if the file can be read and the
// second true if it is in the modified format:
/*static*/ std::pair<bool, bool> cTelnet::testReadReplayFile()
{
    // TODO: https://github.com/Mudlet/Mudlet/issues/5780 (5 of 7) - investigate switching from using `char[]` to `std::array<char>`
    char replayBuffer[BUFFER_SIZE + 1];

    quint64 totalElapsed = 0;
    int replayChunks = 0;
    qint64 replayBytes = 0;
    bool readableAsOriginalFormat = true;
    // Don't set this until we try it:
    bool readableAsModifiedFormat = false;
    // replayStream is reused across loads and keeps a failed read's status
    replayStream.resetStatus();
    {
        // Try with both numbers being 4 byte signed integers
        // (first was int type prior to that PR):
        qint32 offset = 0;
        qint32 amount = 0;
        while (readableAsOriginalFormat && !replayStream.atEnd()) {
            replayStream >> offset;
            replayStream >> amount;
            if (replayStream.status() != QDataStream::Ok || amount < 0 || offset < 0 || amount > static_cast<qint32>(BUFFER_SIZE)) {
                readableAsOriginalFormat = false;
            } else {
                int replayloadedBytes = replayStream.readRawData(replayBuffer, amount);
                if (replayloadedBytes > -1) {
                    ++replayChunks;
                    replayBytes += replayloadedBytes;
                    // TODO: https://github.com/Mudlet/Mudlet/issues/5780 (6 of 7) - investigate switching from using `char[]` to `std::array<char>`
                    replayBuffer[replayloadedBytes] = '\0';
                    totalElapsed += static_cast<quint64>(offset);
                }
            }
        }
    }

    // rewind the data to the start as if we haven't just read some/all of it
    replayStream.device()->seek(0);
    replayStream.resetStatus();

    if (!readableAsOriginalFormat) {
        readableAsModifiedFormat = true;
        totalElapsed = 0;
        replayChunks = 0;
        replayBytes = 0;
        // Try with first number being an 8 byte signed integer
        // (was int type prior to that PR):
        qint64 offset = 0;
        qint32 amount = 0;
        while (readableAsModifiedFormat && !replayStream.atEnd()) {
            replayStream >> offset;
            replayStream >> amount;
            if (replayStream.status() != QDataStream::Ok || amount < 0 || offset < 0 || amount > static_cast<qint32>(BUFFER_SIZE) || offset > INT32_MAX) {
                readableAsModifiedFormat = false;
            } else {
                int replayloadedBytes = replayStream.readRawData(replayBuffer, amount);
                if (replayloadedBytes > -1) {
                    ++replayChunks;
                    replayBytes += replayloadedBytes;
                    // TODO: https://github.com/Mudlet/Mudlet/issues/5780 (7 of 7) - investigate switching from using `char[]` to `std::array<char>`
                    replayBuffer[replayloadedBytes] = '\0';
                    totalElapsed += static_cast<quint64>(offset);
                }
            }
        }

        replayStream.device()->seek(0);
    }

    // a file zeroed by a crash reads as nothing but empty chunks
    if (replayChunks > 0 && replayBytes == 0) {
        return {false, false};
    }

    if (readableAsOriginalFormat | readableAsModifiedFormat) {
        qDebug().nospace().noquote() << "cTelnet::testReadReplayFile() INFO - The " << (readableAsOriginalFormat ? "original" : "modified") << " format replay has: " << replayChunks
                                     << " chunks and covers a period of: " << QTime(0, 0).addMSecs(static_cast<int>(totalElapsed)).toString(qsl("hh:mm:ss.zzz")) << " (hh:mm:ss).";

        return {true, readableAsModifiedFormat};
    }

    return {false, false};
}

QAbstractSocket::SocketState cTelnet::getConnectionState() const
{
    if (mpSocket) {
        return mpSocket->state();
    }
    switch (mTransportState) {
    case TransportState::Dialling:
        return QAbstractSocket::ConnectingState;
    case TransportState::Connected:
        return QAbstractSocket::ConnectedState;
    case TransportState::Closed:
        return QAbstractSocket::UnconnectedState;
    case TransportState::Idle:
        break;
    }

    // Fall back to considering the "best" state of the underlying sockets:
    if (mSocket_ipV4.state() == QAbstractSocket::ConnectedState || mSocket_ipV6.state() == QAbstractSocket::ConnectedState) {
        return QAbstractSocket::ConnectedState;
    }
    if (mSocket_ipV4.state() == QAbstractSocket::ConnectingState || mSocket_ipV6.state() == QAbstractSocket::ConnectingState) {
        return QAbstractSocket::ConnectingState;
    }
    if (mSocket_ipV4.state() == QAbstractSocket::HostLookupState || mSocket_ipV6.state() == QAbstractSocket::HostLookupState) {
        return QAbstractSocket::HostLookupState;
    }
    // connectIt() has been called but QHostInfo::lookupHost has not yet
    // returned, so neither socket has been told to connect.
    if (mLookingUpHost) {
        return QAbstractSocket::HostLookupState;
    }
    if (mSocket_ipV4.state() == QAbstractSocket::ClosingState || mSocket_ipV6.state() == QAbstractSocket::ClosingState) {
        return QAbstractSocket::ClosingState;
    }

    // These two other states should not be possible!
    Q_ASSERT_X(mSocket_ipV4.state() != QAbstractSocket::ListeningState && mSocket_ipV4.state() != QAbstractSocket::BoundState,
               "cTelnet::getConnectionState()",
               "The IPv4 socket is not in an expected state.");
    Q_ASSERT_X(mSocket_ipV6.state() != QAbstractSocket::ListeningState && mSocket_ipV6.state() != QAbstractSocket::BoundState,
               "cTelnet::getConnectionState()",
               "The IPv6 socket is not in an expected state.");

    return QAbstractSocket::UnconnectedState;
}

/*static*/ bool cTelnet::isRawIPv4Address(const QString& text)
{
    // From: https://stackoverflow.com/a/36760050/4805858
    // Is the "address" entirely composed of 4 dot separated groups of digits
    // and colons with each number being in range 0 - 255 with no leading zeros:
    static const QRegularExpression isRawIPv4AddressRegExp(qsl("^((25[0-5]|(2[0-4]|1\\d|[1-9]|)\\d)\\.?\\b){4}$"));

    return isRawIPv4AddressRegExp.match(text).hasMatch();
}

/*static*/ bool cTelnet::isRawIPv6Address(const QString& text)
{
    // Is the "address" entirely composed of (lower-case) hex-digits and colons:
    static const QRegularExpression isRawIPv6AddressRegExp(qsl("^[0-9a-f:]+$"));

    return isRawIPv6AddressRegExp.match(text).hasMatch();
}

QString cTelnet::displayHostAddress() const
{
    /*: For an IPv6 address (which is composed of hex-digits and colons) if we
 want to show it with a port number appended (as a colon and then an
 integer between 1 and 65535) we need to wrap it with '['...']' to
 separate the latter from the former, however some Far-East locales may
 expect to use the wide versions of these character here.*/
    return isRawIPv6Address(mHostUrl) ? tr("[%1]").arg(mHostUrl) : mHostUrl;
}

QString cTelnet::connectionFailureAdvice(const QAbstractSocket::SocketError error) const
{
    switch (error) {
    case QAbstractSocket::ConnectionRefusedError:
        /*: Shown after a connection to a game was refused. %1 is the URL or the IP address
 (suitably wrapped if it is an IPv6 one) of the Game Server and %2 is the port number.*/
        return tr("%1 isn't accepting connections on port %2. The game may be down, or the port may be wrong.").arg(displayHostAddress(), QString::number(mHostPort));
    case QAbstractSocket::HostNotFoundError:
        //: Shown after a connection to a game failed because %1, the server address the player entered, does not exist.
        return tr("No server called %1 could be found. Check the spelling of the server address, and that you are connected to the internet.").arg(mHostUrl);
    case QAbstractSocket::SocketTimeoutError:
    case QAbstractSocket::NetworkError:
        //: Shown after a connection to a game timed out, or the network to it could not be reached.
        return tr("Check your internet connection. If it is working, the game may be down or the server address may be wrong.");
    default:
        //: Shown after a connection to a game failed for a reason with no more specific advice.
        return tr("Check your internet connection and the details entered for the game server.");
    }
}

void cTelnet::reportConnectionStillUnanswered()
{
    // The other address family can still be dialling after this one's drop has cleared the count
    const bool stillDialling =
            mHostLookupId != -1 || mPendingConnectionAttempts > 0 || mSocket_ipV4.state() != QAbstractSocket::UnconnectedState || mSocket_ipV6.state() != QAbstractSocket::UnconnectedState;
    if (!mpHost || mpHost->isClosingDown() || mpSocket || !stillDialling || mDontReconnect) {
        return;
    }
    // The game is up and only the secure handshake is outstanding, which nothing times out
    if (mSocket_ipV4.state() == QAbstractSocket::ConnectedState || mSocket_ipV6.state() == QAbstractSocket::ConnectedState) {
        /*: Shown once while a secure connection to a game is taking a long time. %1 is the URL of
 the Game Server and %2 is the port number.*/
        postMessage(tr("[ INFO ]  - %1:%2 answered, but the secure connection has not been set up yet. "
                       "Check that this port is the game's port for secure connections.")
                            .arg(displayHostAddress(), QString::number(mHostPort)));
        return;
    }
    /*: Shown once while a connection to a game is taking a long time. %1 is the URL or the IP
 address (suitably wrapped if it is an IPv6 one) of the Game Server and %2 is the port number.*/
    postMessage(tr("[ INFO ]  - Still waiting for %1:%2 to answer... A game that is down can take a couple of minutes to time out.").arg(displayHostAddress(), QString::number(mHostPort)));
}

QString cTelnet::assembleTelnetOptionsReport() const
{
    QStringList lines;
    for (size_t i = 0; i < heAnnouncedState.size(); ++i) {
        const bool serverAnnounced = heAnnouncedState.test(i);
        const bool clientAnnounced = announcedState.test(i);
        if (!serverAnnounced && !clientAnnounced) {
            continue;
        }
        const QString optionName = decodeOption(static_cast<unsigned char>(i));
        QStringList sides;
        if (serverAnnounced) {
            //: Telnet options report: server side of an option, %1 is "enabled" or "disabled"
            sides << tr("server %1").arg(hisOptionState.test(i) ? tr("enabled") : tr("disabled"));
        }
        if (clientAnnounced) {
            //: Telnet options report: client side of an option, %1 is "enabled" or "disabled"
            sides << tr("client %1").arg(myOptionState.test(i) ? tr("enabled") : tr("disabled"));
        }
        //: Telnet option line: %1 is the option name (e.g. "NAWS (31)"), %2 is one or both sides
        lines << tr("  %1: %2").arg(optionName, sides.join(QLatin1String(", ")));
    }
    if (lines.isEmpty()) {
        //: Shown in the Telnet options statistics report when no options have been negotiated yet
        return tr("  (none negotiated yet)\n");
    }
    return lines.join(QLatin1Char('\n')).append(QLatin1Char('\n'));
}

void cTelnet::checkCharacterModePattern()
{
    // Called when the character-at-a-time detection timer elapses (armed in
    // sendData() when a line is submitted while ECHO+SGA are active). The same
    // ECHO+SGA negotiation is produced both by a genuine character-at-a-time
    // server and by an ordinary line-mode server masking a password. The two are
    // told apart by behaviour: a password mask releases ECHO (WONT ECHO) right
    // after the masked line, which stops this timer before it fires. So if
    // ECHO+SGA are still active here, a full input line has been submitted
    // without the server releasing ECHO - which a password prompt never does.
    //
    // Accepted limitation: this cannot distinguish genuine character-at-a-time
    // from the rarer cases where a server keeps ECHO active for other reasons - a
    // buggy password prompt that never sends WONT ECHO (mTimerPasswordModeTimeout
    // is the safety net for that), or an unusual line-mode server using persistent
    // server-side echo. Mudlet stays in line mode regardless and this message is
    // only advisory, so the ambiguity is accepted rather than chased.
    if (mCharacterModeDetected || !mServerRequestedSGA || !mpHost || !mpHost->isRemoteEchoingActive()) {
        return;
    }

    mCharacterModeDetected = true;

    raiseProtocolEvent("sysCharacterModeDetected", "");
    qDebug() << "Character-at-a-time mode pattern detected (ECHO + SGA persisted past a submitted line)";

    emit signal_characterModeDetected();
}

void cTelnet::postCharacterModeWarning()
{
    //: Warning shown when server uses character-at-a-time mode which Mudlet doesn't support
    postMessage(tr("[ WARN ]  - This game appears to use character-at-a-time mode, "
                   "which Mudlet does not support. Input may not work as expected. "
                   "Consider using keybindings for immediate key response instead."));
}

bool cTelnet::checkEchoAnomalyPattern()
{
    if (mEchoAnomalyDetected) {
        return true;
    }

    if (mEchoToggleTimer.isValid() && mEchoToggleTimer.elapsed() < ECHO_ANOMALY_WINDOW_MS) {
        mEchoToggleCount++;

        if (mEchoToggleCount >= ECHO_ANOMALY_THRESHOLD) {
            mEchoAnomalyDetected = true;

            raiseProtocolEvent("sysEchoAnomalyDetected", "");
            qWarning() << "ECHO anomaly pattern detected - the game is toggling ECHO rapidly; still honoring it so passwords stay hidden";
            return true;
        }
    } else {
        mEchoToggleCount = 1;
    }
    mEchoToggleTimer.restart();
    return false;
}

// Called for every line that goes out to the game while it has ECHO on, and for
// the auto-login password whether or not it does, so that the masking a game
// forgets to release is cleared a minute after the last such line was sent -
// never while the player is still typing one, which arming at the prompt would
// do. A character-at-a-time server holds ECHO across every line legitimately,
// so it gets no timeout. Only during the login phase of a connection: a
// password prompt an admin command raises later in the session is left to the
// game.
void cTelnet::restartPasswordMaskTimeout()
{
    // A line the guards below turn away must not leave an earlier deadline live,
    // to fire while the player is typing the next one:
    if (mTimerPasswordModeTimeout) {
        mTimerPasswordModeTimeout->stop();
    }
    if (!mpHost || mpHost->disablePasswordMasking() || mCharacterModeDetected) {
        return;
    }
    if (!mConnectionTimer.isValid() || mConnectionTimer.durationElapsed() >= PASSWORD_MASK_LOGIN_PHASE) {
        return;
    }
    if (!mTimerPasswordModeTimeout) {
        mTimerPasswordModeTimeout = new QTimer(this);
        mTimerPasswordModeTimeout->setSingleShot(true);
        connect(mTimerPasswordModeTimeout, &QTimer::timeout, this, &cTelnet::slot_passwordMaskTimeout);
    }
    mTimerPasswordModeTimeout->start(PASSWORD_MASK_TIMEOUT);
}

void cTelnet::slot_passwordMaskTimeout()
{
    if (!mpHost || !mpHost->isRemoteEchoingActive() || mCharacterModeDetected) {
        return;
    }
    qWarning() << "ECHO: Password mode timeout - server never sent WONT ECHO, clearing masking";
    if (mpHost->passwordEntryWanted()) {
        //: Shown when the game has hidden input for a minute after the last line without saying it had stopped, so Mudlet stops hiding input itself and closes the hidden-input box
        postMessage(tr("[ WARN ]  - The game did not say it had stopped hiding input, so Mudlet stopped hiding it. Anything left in the hidden-input box was dropped."));
    } else {
        //: Shown when the game has hidden input for a minute after the last line without saying it had stopped, so Mudlet stops hiding input itself
        postMessage(tr("[ WARN ]  - The game did not say it had stopped hiding input, so Mudlet stopped hiding it."));
    }
    // Told to the game as well, so that its next WILL ECHO is a fresh request
    // and not a repeat of one Mudlet still has on the books:
    sendTelnetOption(TN_DONT, OPT_ECHO);
    // sendTelnetOption() clears only hisOptionState; with the announced flag left
    // set, the game's reply WONT would take the withdrawal branch again - a second
    // DONT on the wire and one of the five ECHO anomaly toggles spent:
    heAnnouncedState.reset(static_cast<size_t>(OPT_ECHO));
    mpHost->setRemoteEchoingActive(false);
}

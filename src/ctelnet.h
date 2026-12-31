#ifndef MUDLET_CTELNET_H
#define MUDLET_CTELNET_H

/***************************************************************************
 *   Copyright (C) 2002-2005 by Tomas Mecir - kmuddy@kmuddy.com            *
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014-2017 by Ahmed Charles - acharles@outlook.com       *
 *   Copyright (C) 2014-2015 by Florian Scheel - keneanung@googlemail.com  *
 *   Copyright (C) 2015, 2017-2019, 2021-2022, 2025-2026 by Stephen Lyons  *
 *                                                        - slysven1@pm.me *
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

// (1 of 2) This must be included before any Qt library tries to include
// windows.h which pulls in winsock.h to avoid (multiple):
// "#warning Please include winsock2.h before windows.h [-Wcpp]" warnings
#if defined(INCLUDE_WINSOCK2)
#include <winsock2.h>
#endif

#include <QElapsedTimer>
#include <QHostAddress>
#include <QHostInfo>
#include <QPointer>
#include <QStringConverter>
#include <QStringList>
#if defined(QT_NO_SSL)
#include <QTcpSocket>
#else
#include <QSslSocket>
#endif
#include <QTime>
#include <QVector>

#include <zlib.h>

#include <bitset>
#include <chrono>
#include <functional>
#include <iostream>
#include <memory>
#include <queue>
#include <string>
#include <utility>

#if defined(Q_OS_WINDOWS)
#include <ws2tcpip.h>
#include "mstcpip.h"
#else
#include <sys/socket.h>
/*
 * The Linux documentation for setsockopt(2), indicates that "sys/types.h" is
 * optional for that OS but is suggested for portability with other OSes also
 * derived from BSD code - it is included in the corresponding FreeBSD manpage!
 */
#include <sys/types.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

#endif

class QJsonDocument;
class QSaveFile;
class QJsonObject;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

class Host;
class TGameTransport;


const char TN_BELL = static_cast<char>(7);

const char TN_EOR = static_cast<char>(239);
const char TN_SE = static_cast<char>(240);
const char TN_NOP = static_cast<char>(241);
const char TN_DM = static_cast<char>(242);
const char TN_BRK = static_cast<char>(243);
const char TN_IP = static_cast<char>(244);
const char TN_AO = static_cast<char>(245);
const char TN_AYT = static_cast<char>(246);
const char TN_EC = static_cast<char>(247);
const char TN_EL = static_cast<char>(248);
const char TN_GA = static_cast<char>(249);
const char TN_SB = static_cast<char>(250);
const char TN_WILL = static_cast<char>(251);
const char TN_WONT = static_cast<char>(252);
const char TN_DO = static_cast<char>(253);
const char TN_DONT = static_cast<char>(254);
const char TN_IAC = static_cast<char>(255);

const char TNSB_IS = 0;
const char TNSB_SEND = 1;


const char OPT_ECHO = 1;
const char OPT_SUPPRESS_GO_AHEAD = 3;
const char OPT_STATUS = 5;
const char OPT_TIMING_MARK = 6;
const char OPT_TERMINAL_TYPE = 24;
const char OPT_LINEMODE = 34;
const char OPT_EOR = 25;
const char OPT_NAWS = 31;
// https://www.rfc-editor.org/rfc/rfc1572.txt && https://tintin.mudhalla.net/protocols/mnes/
const char OPT_NEW_ENVIRON = 39;
const char OPT_CHARSET = 42;
const char OPT_MSDP = 69;                    // https://tintin.mudhalla.net/protocols/msdp/
const char OPT_MSSP = static_cast<char>(70); // https://tintin.mudhalla.net/protocols/mssp/
const char OPT_COMPRESS = 85;
const char OPT_COMPRESS2 = 86;
const char OPT_MSP = 90;
const char OPT_MXP = 91;
const char OPT_102 = 102;
const auto OPT_ATCP = static_cast<unsigned char>(200);
const auto OPT_GMCP = static_cast<unsigned char>(201);

const char CHARSET_REQUEST = 1;
const char CHARSET_ACCEPTED = 2;
const char CHARSET_REJECTED = 3;
const char CHARSET_TTABLE_IS = 4;
const char CHARSET_TTABLE_REJECTED = 5;
const char CHARSET_TTABLE_ACK = 6;
const char CHARSET_TTABLE_NAK = 7;

const char MSSP_VAR = 1;
const char MSSP_VAL = 2;

const char MSDP_VAR = 1;
const char MSDP_VAL = 2;
const char MSDP_TABLE_OPEN = 3;
const char MSDP_TABLE_CLOSE = 4;
const char MSDP_ARRAY_OPEN = 5;
const char MSDP_ARRAY_CLOSE = 6;

// https://tintin.mudhalla.net/protocols/mtts/
const int MTTS_STD_ANSI = 1;               // Client supports all common ANSI color codes.
const int MTTS_STD_VT100 = 2;              // Client supports all common VT100 codes.
const int MTTS_STD_UTF_8 = 4;              // Client is using UTF-8 character encoding.
const int MTTS_STD_256_COLORS = 8;         // Client supports all 256 color codes.
const int MTTS_STD_MOUSE_TRACKING = 16;    // Client supports xterm mouse tracking.
const int MTTS_STD_OSC_COLOR_PALETTE = 32; // Client supports the OSC color palette.
const int MTTS_STD_SCREEN_READER = 64;     // Client is using a screen reader.
const int MTTS_STD_PROXY = 128;            // Client is a proxy allowing different users to connect from the same IP address.
const int MTTS_STD_TRUECOLOR = 256;        // Client supports truecolor codes using semicolon notation.
const int MTTS_STD_MNES = 512;             // Client supports the Mud New Environment Standard for information exchange.
const int MTTS_STD_MSLP = 1024;            // Client supports the Mud Server Link Protocol for clickable link handling.
const int MTTS_STD_SSL = 2048;             // Client supports SSL for data encryption, preferably TLS 1.3 or higher.

// https://www.rfc-editor.org/rfc/rfc1572.txt && https://tintin.mudhalla.net/protocols/mnes/
const char NEW_ENVIRON_IS = 0;
const char NEW_ENVIRON_SEND = 1;
const char NEW_ENVIRON_INFO = 2;
const char NEW_ENVIRON_VAR = 0;
const char NEW_ENVIRON_VAL = 1;
const char NEW_ENVIRON_ESC = 2;
const char NEW_ENVIRON_USERVAR = 3;

class cTelnet : public QObject
{
    Q_OBJECT

public:
    Q_DISABLE_COPY(cTelnet)
    cTelnet(Host* pH, const QString&);
    ~cTelnet();
    void connectIt(const QString& address, int port);
    void reconnect();
    void disconnectIt();
    void abortConnection();
    // Connections are then made through pTransport, which stays its owner's, instead of the sockets;
    // set before connecting, and nullptr goes back to the sockets
    void setTransport(TGameTransport* pTransport);
    // Second argument needs to be set false when sending password to prevent
    // it being sniffed by scripts/packages. Third argument marks game commands
    // (whether typed at the command line or sent by a script) as opposed to
    // internal protocol replies that also route through here (e.g. MXP) or the
    // auto-login credentials, so only game commands can arm character-at-a-time
    // detection:
    bool sendData(QString& data, bool permitDataSendRequestEvent = true, bool isGameCommand = false);
    bool dispatchingSendRequest() const { return mSendRequestDispatchDepth > 0; }
    QMap<QString, QPair<bool, QString>> getNewEnvironDataMap();
    bool isMNESVariable(const QString&);
    void sendInfoNewEnvironValue(const QString&);
    void sendInfoNewEnvironValues(const QStringList&);
    void sendInfoNewEnvironOSCHyperlinks();
    void setATCPVariables(const QByteArray&);
    void setGMCPVariables(QByteArrayView);
    void setMSSPVariables(const QByteArray&);
    void setMSPVariables(const QByteArray&);
    bool isIPAddress(const QString&);
    std::pair<bool, QString> purgeMediaCache();
    void atcpComposerCancel();
    void atcpComposerSave(QString);
    void checkNAWS();
    void setAutoReconnect(bool status);
    void set_USE_IRE_DRIVER_BUGFIX(bool b) { mUSE_IRE_DRIVER_BUGFIX = b; }
    void cacheHostSettings();
    void setDontReconnect(bool b) { mDontReconnect = b; }
    bool recordingReplay() const { return mRecordReplay; }
    bool startReplayRecording(const QString& fileName);
    bool stopReplayRecording();
    QString replayRecordingFileName() const;
    QString replayRecordingErrorString() const;
    // The main console's replay recording button: starts a recording in the profile's log folder, or stops the one
    // under way, saying how it went in the main console. False if it could not start, or could not be saved.
    bool toggleReplayRecording();
    bool loadReplay(const QString&, QString* pErrMsg = nullptr);
    void loadReplayChunk();
    bool isReplaying() { return loadingReplay; }
    bool replayPaused() const { return mReplayPaused; }
    void pauseReplay();
    void resumeReplay();
    void stopReplay();
    void endReplay(const QString& message);
    void setChannel102Variables(const QString&);
    bool socketOutRaw(std::string& data);
    const QByteArray& getEncoding() const { return mEncoding; }
    QPair<bool, QString> setEncoding(const QByteArray&, bool saveValue = true);
    void postMessage(QString);
    void postCharacterModeWarning();
    const QByteArrayList& getEncodingsList() const { return mAcceptableEncodings; }
    std::optional<QAbstractSocket::SocketError> error() const;
    QString errorString();
    bool oscHyperlinkConfigFeatureEnabled();
    bool oscHyperlinkPresetsEnabled();
#if !defined(QT_NO_SSL)
    QSslCertificate getPeerCertificate();
    QList<QSslError> getSslErrors();
    // The errors the last secure connection ended for, those the profile does not let past; empty when it did not
    // end for its certificate. Kept until the next connection is made.
    QList<QSslError> refusedSslErrors() const { return mRefusedSslErrors; }
#endif
    QByteArray decodeBytes(const char*);
    std::string encodeAndCookBytes(const std::string&);
    static std::string escapeIac(std::string data);
    static std::string coreHelloMessage(const QString& buildSuffix);

    // Wraps a two-byte Aardwolf 102 subchannel payload in its subnegotiation
    static std::string buildChannel102Message(const std::string& payload);
    bool isNewEnvironEnabled() const { return enableNewEnviron; }
    bool isCHARSETEnabled() const { return enableCHARSET; }
    bool isATCPEnabled() const { return enableATCP; }
    bool isGMCPEnabled() const { return enableGMCP; }
    bool isMSSPEnabled() const { return enableMSSP; }
    bool isMSDPEnabled() const { return enableMSDP; }
    bool isMSPEnabled() const { return enableMSP; }
    bool isMXPEnabled() const { return enableMXP; }
    bool isChannel102Enabled() const { return enableChannel102; }
    void trackMXPElementDetection(const std::string&);
    void sendDiscordHello();
    void sendDiscordGet();
    void sendGMCPSupportsAdd(const QString& package);
    void sendGMCPSupportsRemove(const QString& package);
    QString decodeOption(const unsigned char) const;
    QString formatShortTelnetCommand(const std::string& telnetCommand, const QString& commandName) const;
    QAbstractSocket::SocketState getConnectionState() const;
    // Game commands sendData() could not write, as with no connection, over the profile's life
    int gameCommandsNotWritten() const { return mGameCommandsNotWritten; }
    void reportTypedCommandNotSent();
    std::tuple<QString, int, bool> getConnectionInfo() const;
    // connectToServer() or a game's link can have dialled another game than the profile's, even one on the same host
    bool dialledProfilesGame() const;
    // A profile without an address leaves connecting to its scripts, so its login is for wherever they go
    bool savedLoginIsForThisGame() const;
    void setPostingTimeout(const int);
    int getPostingTimeout() const { return mTimeOut; }
    void loopbackTest(QByteArray& data);
    int loopbackProcessingDepth() const { return mLoopbackProcessingDepth; }
    // Every feedTelnet() level nests inside processSocketData(), so it also
    // counts against scmMaxDecompressionRecursion; keep this below it, or a
    // runaway loop reports as dropped data instead of the trigger-named Lua error.
    inline static const int scmMaxLoopbackProcessingDepth = 5;
    // How deep processSocketData() may nest (the outermost call counts as one)
    // while draining data left over after a decompression pass (compressed input that did not fit in one
    // output buffer, or plain data following the compressed stream). Each level
    // inflates at most one output buffer; what is left at the deepest level waits
    // in mDeferredInput, so a socket's decompression bomb is worked through
    // ~scmMaxDecompressionRecursion * BUFFER_SIZE per event-loop turn.
    inline static const int scmMaxDecompressionRecursion = 8;
    void cancelLoginTimers();
    // A flag rather than a timer query, so every transition makes the Host
    // recompute its hidden-input policy
    bool autoLoginPending() const { return mAutoLoginPending; }
    bool autoLoginTimersRunning() const;
    // Called when a password turns up after the auto-login already reached the password step -
    // a keychain read the user only answered by then. Sends it only while the game is provably
    // still waiting at that prompt, see the definition.
    void sendOutstandingAutoLoginPassword();
    // With ended, the game's last data is read from the event loop until it closes too, or a second has passed,
    // and ended then runs: only a profile with no window, whose close nobody sees, waits that long
    void terminateConnection(std::function<void()> ended = {});
    bool reconnectOnStack() const { return mReconnectsOnStack > 0; }
    bool packageDownloadRunning() const;
    bool currentlySecure() const
    {
#if defined(QT_NO_SSL)
        return false;
#else
        return mCurrent_sslTsl;
#endif
    }
    static bool isRawIPv4Address(const QString&);
    static bool isRawIPv6Address(const QString&);
    static QString connectionTimeText(qint64 elapsedMs);
    QString assembleTelnetOptionsReport() const;
    // Whether networkLatencyTime has a source on this connection: the operating system has a round-trip time for it, or
    // its prompts end with GA or EOR, so that a command can be timed to its reply
    bool networkLatencyKnown() const { return mNetworkLatencyFromKernel || mGA_Driver; }


    QMap<int, bool> supportedTelnetOptions;
    bool mResponseProcessed = true;
    // The operating system's smoothed round trip as of the last read, or where it
    // has none the last command-to-reply time that could be measured - a reading
    // taken while Mudlet was too busy to notice the reply arriving is dropped
    // rather than published, so this can be older than the last command sent.
    // See NETWORK_LATENCY_BEAT in ctelnet.cpp:
    double networkLatencyTime = 0.0;
    QElapsedTimer networkLatencyTimer;
    bool mGA_Driver = false;
    bool mFORCE_GA_OFF = false;
    QPointer<QObject> mpComposer;
    QNetworkAccessManager* mpDownloader = nullptr;
    QString mServerPackage;
    // recorded as Host::mServerGUI_Package_version only once the download installs
    QString mServerPackageVersion;
    struct GUIPackageOffer
    {
        QString packageName;
        QString fileName;
        QString url;
        QString version;
        bool upgradeDeclined = false;
    };
    // offers made while another package was downloading or waiting to install, so they install in the order offered
    QList<GUIPackageOffer> mWaitingGUIPackages;
    // downloaded, but held back by a running profile save
    bool mGUIPackageAwaitsInstall = false;
    QString mProfileName;


public slots:
    void slot_setDownloadProgress(qint64, qint64);
    void slot_cancelPackageDownload();
    void slot_replyFinished(QNetworkReply*);
#if !defined(QT_NO_SSL)
    void slot_tlsUpgradeResponse(const bool accepted);
#endif
    void slot_processReplayChunk();
    void slot_socketHostFound(QHostInfo);
    void slot_socketConnected();
    void slot_socketDisconnected();
    void slot_socketReadyToBeRead();
    void slot_socketError();
#if !defined(QT_NO_SSL)
    void slot_socketSslError(const QList<QSslError>&);
#endif
    void slot_timerPosting();
    void slot_send_login();
    void slot_send_pass();

signals:
    // Intended to signal status changes for other parts of application
    void signal_connecting(Host*);
    void signal_connected(Host*);
    void signal_disconnected(Host*);
    // A connect called off while its address was being looked up: neither of the two above follows its signal_connecting
    void signal_connectingCalledOff(Host*);
    // Signal when GA (Go Ahead) or EOR (End of Record) telnet codes are received
    // Used by hyperlink visibility manager to trigger expire actions
    void signal_promptReceived();
    // However a replay ends; the latency readout shows timings while one plays and nothing else refreshes it afterwards
    void signal_replayEnded();
    // The operating system had a round-trip time for the connection just made, so the latency
    // outputs have a figure to show before any text arrives
    void signal_networkLatencyKnown();

    void signal_bell();
    // Whether this player still needs telling is the frontend's call; it answers
    // through postCharacterModeWarning()
    void signal_characterModeDetected();

    void signal_packageDownloadStarted(const QString& title, const QString& cancelText);
    void signal_packageDownloadProgress(qint64 got, qint64 total);
    void signal_packageDownloadFinished();

#if !defined(QT_NO_SSL)
    // The frontend must answer this modal question by calling back slot_tlsUpgradeResponse()
    void signal_promptTlsAvailable(const QString& text, const QString& informativeText);
#endif


private:
    cTelnet() = default;

    // Lets the functional test drive the real download entry point and inspect
    // the in-flight reply, reproducing the dialog-swap cancellation cascade.
    friend class TelnetTlsPromptTest;
    friend class HeadlessSessionTest;

    // Waits for the auto-login's password step to mark a password as owed, and
    // checks that a game's greeting asked for SGA and that a late password
    // starts the password-mask safety timeout.
    friend class TelnetLatePasswordTest;

    // Needs to call processSocketData() with a buffer it laid out itself, which
    // the public loopbackTest() cannot express - see issue #1065 - and to seed
    // mDecompressionRecursionDepth so the over-limit refusal, which a drain
    // never reaches itself, can be tested.
    friend class cTelnetBufferTest;

    // Reads the password-mode safety timer, the connection clock and the
    // character-at-a-time detection timer and flags, which have no public face,
    // and fires those timers early rather than waiting them out.
    friend class TelnetPasswordMaskTimeoutTest;
    friend class PasswordEntryPolicyTest;
    friend class PasswordEntryTest;

    // Wait on the posting and NAWS settle timers rather than sleeping past them
    friend class MirrorToStdOutTest;
    friend class NawsWidthReportTest;

    // Reads mAutoReconnect and the failed-connection retry timer, which have no public face
    friend class ConnectionDialogOpenProfileTest;

    // Shorten mFailedConnectionRetryDelay, mConnectionUnansweredNoticeDelay and mNetworkLatencyTimeout rather than sitting them out
    friend class TelnetConnectFailureTest;
    friend class TelnetLatencyMeasurementTest;
    // Clears mKernelNetworkLatencyAllowed, as TelnetLatencyMeasurementTest does too
    friend class HeadlessSessionOutputTest;

    // Reads a proxy's reply into the dialling socket's proxy engine without running the event loop
    friend class HeadlessSessionTest;

    // Reads how much text Qt holds of a flood, and holds the reads of a game's last words off until the game has closed
    friend class TelnetLargeBurstTest;

    // Host calls reset(), not cTelnet's constructor: it clears Host members declared after
    // cTelnet, which don't exist yet while cTelnet is constructed.
    friend class Host;

#if defined(QT_NO_SSL)
    void abortLosingSocket(QTcpSocket* losingSocket);
#else
    void abortLosingSocket(QSslSocket* losingSocket);
#endif

    void abandonHostLookup();
    void readWhatIsLeft();
    void readUntilTheGameCloses(std::function<void()> ended);
    // Calls off a lookup, dial or login still to come; a live connection stays, for the exit handlers
    void abandonConnectionAttempt();

    // loopbackTesting is for internal testing whilst OFF-LINE using the
    // feedTelnet(...) Lua function.
    void processSocketData(char* data, int size, const bool loopbackTesting = false);
    void recordReplayChunk(qint32 interval, const char* data, qint32 length);
    QByteArray redactedForReplay(const char* data, qint32 length);
    void initStreamDecompressor();
    int decompressBuffer(char*& in_buffer, int& length, char* out_buffer);
    // Sends DONT for the running MCCP stream and stops decompressing it, for a
    // stream that can no longer be followed.
    void refuseCompressedStream();
    void reset();
    void handleFailedConnection();
    void sendLoginAndPass();

    QByteArray prepareNewEnvironData(const QString&);
    QString getNewEnvironValueUser();
    QString getNewEnvironValueSystemType();
    QString getNewEnvironCharset();
    QString getNewEnvironClientName();
    QString getNewEnvironClientVersion();
    QString getNewEnvironTerminalType();
    QString getNewEnvironMTTS();
    QString getNewEnvironANSI();
    QString getNewEnvironVT100();
    QString getNewEnviron256Colors();
    QString getNewEnvironUTF8();
    QString getNewEnvironOSCColorPalette();
    QString getNewEnvironOSCHyperlinks();
    QString getNewEnvironOSCHyperlinksSend();
    QString getNewEnvironOSCHyperlinksPrompt();
    QString getNewEnvironOSCHyperlinksStyleBasic();
    QString getNewEnvironOSCHyperlinksStyleStates();
    QString getNewEnvironOSCHyperlinksTooltip();
    QString getNewEnvironOSCHyperlinksMenu();
    QString getNewEnvironOSCHyperlinksCompact();
    QString getNewEnvironOSCHyperlinksPresets();
    QString getNewEnvironOSCHyperlinksVisibility();
    QString getNewEnvironOSCHyperlinksSelection();
    QString getNewEnvironOSCHyperlinksSpoiler();
    QString getNewEnvironOSCHyperlinksDisabled();
    QString getNewEnvironOSCHyperlinksGmcp();
    QString getNewEnvironOSCHyperlinksLocal();
    QString getNewEnvironScreenReader();
    QString getNewEnvironTruecolor();
    QString getNewEnvironTLS();
    QString getNewEnvironLanguage();
    QString getNewEnvironFont();
    QString getNewEnvironFontSize();
    QString getNewEnvironWordWrap();
    void appendAllNewEnvironValues(std::string&, const bool, const QMap<QString, QPair<bool, QString>>&);
    void appendNewEnvironValue(std::string&, const QString&, const bool, const QMap<QString, QPair<bool, QString>>&);
    void sendIsNewEnvironValues(const QByteArray&);
    void sendAllMNESValues();
    void sendMNESValue(const QString&, const QMap<QString, QPair<bool, QString>>&);
    void sendIsMNESValues(const QByteArray&);

    void processTelnetCommand(const std::string& telnetCommand);
    void forgetPromptEnd() { mPromptEndedBy = 0; }
    void sendTelnetOption(char type, unsigned char option);
    void gotRest(std::string&);
    void gotPrompt(std::string&);
    void postData(bool endsWithPromptMarker = false);
    void postHeldDataBeforeEncodingChange();
    void processSubnegotiation(const std::string& subnegotiation, std::string& textAhead);
    void encodingChanged(const QByteArray&);
    void openSendConverters();
    void raiseProtocolEvent(const QString& name, const QString& protocol);
    void beginNetworkLatencyMeasurement();
    void finishNetworkLatencyMeasurement();
    void abandonNetworkLatencyMeasurement();
    bool readKernelNetworkLatency();
    void setKeepAlive(int socketHandle);
    void processChunks();

private slots:
    void slot_networkLatencyBeat();
    void slot_replaySpeedChanged();
    void slot_passwordMaskTimeout();

private:
#if !defined(QT_NO_SSL)
    void promptTlsConnectionAvailable();
#endif
    void armReplayChunkTimer();
    void stopReplayChunkTimer();
    void sendNAWS(int width, int height);
    void sendCurrentNAWS();
    void readPendingSocketData();
    bool readSocketDataOnce();
    bool connectionAdopted() const;
    qint64 unreadBytes() const;
    QString displayHostAddress() const;
    QString connectionFailureAdvice(QAbstractSocket::SocketError error) const;
    void reportConnectionStillUnanswered();
    bool transportInUse() const;
    bool connectionUnderway() const;
    void noteConnectionMade();
    void announceConnection();
    void dialTransport();
    void closeTransport();
    void forgetTransportConnection();
    void takeUpTransportReport(quint64 connection, std::function<void()> report);
    void transportConnected();
    void transportReceived(const QByteArray& data);
    void transportClosed(const QString& reason);
    void drainBeforeDisconnection();
    enum class DisconnectionCause { Requested, GameClosed, Unknown };
    void postDisconnectionMessage(DisconnectionCause);
    void finishDisconnection();
    QString parseGUIVersionFromJSON(const QJsonObject& json);
    QString parseGUIUrlFromJSON(const QJsonObject& json);
    bool parseGUIBaseUiDeclinedFromJSON(const QJsonObject& json);
    bool parseGUIUpgradeDeclinedFromJSON(const QJsonObject& json);
    void handleGUIPackageOffer(const GUIPackageOffer& offer);
    void downloadAndInstallGUIPackage(const GUIPackageOffer& offer);
    void startNextGUIPackageDownload();
    void installDownloadedGUIPackage(const QString& packagePath, const QString& packageVersion);
    void packageDownloadFailed(QNetworkReply* reply);
    void raiseServerGuiDownloadStarted(const QString& packagePath);
    void raiseServerGuiInstallFailed(const QString& packagePath);
    void handleGUIPackageInstallationAndUpgrade(QJsonDocument document);

    static std::pair<bool, bool> testReadReplayFile();

    void trackKaVirNegotiation(unsigned char option);
    void autoEnableMXPProcessor();
    void switchMxpOn();
    void autoEnableTTYPEVersion();
    QByteArray encodingForCharacterSet(const QByteArray& characterSet) const;

    QPointer<Host> mpHost;
    // The first one will point to one of the two instances following one of
    // them having been connected - or will be a nullptr otherwise
#if defined(QT_NO_SSL)
    QTcpSocket* mpSocket = nullptr;
    QTcpSocket mSocket_ipV4;
    QTcpSocket mSocket_ipV6;
#else
    QSslSocket* mpSocket = nullptr;
    QSslSocket mSocket_ipV4;
    QSslSocket mSocket_ipV6;
    // This copies the state of Host::mSslTsl at the point that connection(s)
    // is/are attempted but at no other time so that the signals/slots
    // interconnections are not switched between the different patterns until
    // it is safe to do so:
    bool mCurrent_sslTsl = false;
    // Stores SSL errors received in slot_socketSslError() so they can be
    // reported in slot_socketDisconnected() even when mpSocket is null
    // (which happens when the SSL handshake fails before mpSocket is assigned):
    QList<QSslError> mSslErrors;
    // Stores the peer certificate from slot_socketSslError() so it can be
    // used by getPeerCertificate() when mpSocket is null:
    QSslCertificate mPeerCertificate;
    QList<QSslError> mRefusedSslErrors;
    // Set by slot_socketError(), as a handshake that fails leaves mpSocket null
    // and so no socket for finishDisconnection() to ask about it
    bool mSslHandshakeFailed = false;
    // Latched true while a TLS-upgrade question is pending or open in the
    // frontend. The dialog is delivered via a queued connection and so outlives
    // the emit; this stops a hostile server stacking further prompts by
    // re-advertising its secure MSSP port while the modal is up. Cleared when the
    // user answers (slot_tlsUpgradeResponse()).
    bool mTlsUpgradePromptInFlight = false;
#endif
    enum class TransportState { Idle, Dialling, Connected, Closed };
    QPointer<TGameTransport> mpTransport;
    // Closed: the connection has ended but finishDisconnection() is still to run, as for mpSocket
    TransportState mTransportState = TransportState::Idle;
    // The id dial() gave the connection last dialled; a close moves it on too, so a report carrying any other is dropped
    quint64 mTransportConnection = 0;
    // What the transport has delivered and processSocketData() not yet taken, as a socket buffers it
    QByteArray mTransportInput;
    qsizetype mTransportInputRead = 0;
    QString mTransportCloseReason;
    // Could be a URL ("www.game.com") or an IPv4 address ("192.168.1.1") or an
    // IPv6 address ("2001:db8::1"):
    QString mHostUrl;
    int mHostPort = 0;
    // The profile's own address was changed since the last dial, so reconnect() and the automatic reconnect go to
    // it instead of where that dial went
    bool mHostAddressChanged = false;
    bool mWaitingForResponse = false;
    // True between connectIt() and slot_socketHostFound, so
    // getConnectionState() reports HostLookupState during DNS lookup.
    bool mLookingUpHost = false;
    int mReconnectsOnStack = 0;
    // The attempt whose connection the innermost reconnect is aborting
    quint64 mAbortedAttempt = 0;
    // How many of the connection attempts started for the current connect - one per address
    // family the lookup turned up - have yet to succeed or fail.
    int mPendingConnectionAttempts = 0;
    // The failure the current connect is reported with: a refusal by either address family
    // outranks the other's failing later, which is only how its route went
    QAbstractSocket::SocketError mConnectError = QAbstractSocket::UnknownSocketError;
    QString mConnectErrorString;
    // Connects that failed in a row, which is how long the wait before the next automatic retry
    // is. Reset by a connection being made and by the user connecting or disconnecting.
    int mFailedConnectionCount = 0;
    // The lookup connectIt() is waiting on, or -1. mHostUrl and mHostPort move
    // on with every connectIt(), so a callback from a lookup a later call
    // superseded would pair its own host name with the newer port.
    int mHostLookupId = -1;
    // Counted so that the end of a connection or attempt can tell when a trigger or handler has already dialled again
    quint64 mConnectAttempts = 0;
    int mLoopbackProcessingDepth = 0;
    std::queue<int> mCommandQueue;

    z_stream mZstream = {};

    bool mNeedDecompression = false;
    // The MCCP version whose start sequence began the stream being inflated
    char mCompressionOption = OPT_COMPRESS2;
    // Input of earlier reads inflate() took without producing any output yet -
    // a stream header, or the first bytes of text a game sent instead of the
    // stream it announced, to give back if it turns out to be the latter.
    std::string mUninflatedInput;
    // Real text fails the header check within two bytes; past this many the
    // stream is taken to be compressed and nothing is kept.
    inline static const size_t scmMaxUninflatedInput = 32;
    // Whether mUninflatedInput still holds every byte the stream has taken
    bool mUninflatedInputComplete = true;
    // Re-entry depth of processSocketData() while draining leftover
    // (de)compressed data; bounds stack use. A replay chunk counts too, as above
    // zero is what puts off whatever must not land in a trigger's nested event loop.
    int mDecompressionRecursionDepth = 0;
    // Input left over once a drain reached scmMaxDecompressionRecursion, processed
    // ahead of anything read after it
    QByteArray mDeferredInput;
    std::string command;
    // The text of the read being parsed that is still ahead of the subnegotiation being handled
    std::string* mpTextAheadOfSubnegotiation = nullptr;
    // Whether the start of the prompt being received was posted ahead of an encoding change
    bool mPromptStartPosted = false;
    bool iac = false;
    bool iac2 = false;
    bool insb = false;
    // Whether the text for TBuffer is inside an ANSI string sequence (OSC, DCS, SOS, PM or APC), by
    // TBuffer::translateToPlainText()'s rules: the BEL that ends one is its terminator and not a bell.
    // Fed every byte cTelnet puts into cleandata, a replay's too, as both reach the same TBuffer state; the
    // carriage return slot_timerPosting() adds is left out, as it ends nothing (endsStringSequence()).
    class StringSequenceTracker
    {
    public:
        void feed(const char* bytes, size_t length);
        void feed(const char byte) { feed(&byte, 1); }
        bool open() const { return mOpen; }
        void reset()
        {
            mOpen = false;
            mEscapePending = false;
        }

    private:
        bool mOpen = false;
        // The last byte fed was an ESC, which the next one can make an introducer or, inside a sequence, a String Terminator
        bool mEscapePending = false;
    };
    StringSequenceTracker mStringSequence;
    // Set once a subnegotiation passes the size cap: drop the rest of it until
    // IAC SE instead of buffering or leaking the unterminated payload.
    bool mDiscardingOversizedSubnegotiation = false;
    // Set between the KaVir handshake pattern being spotted and the reconnect it
    // schedules: no more data from the connection being dropped may be acted on,
    // as it would land on the connection replacing it.
    bool mDeferredReconnect = false;
    // Set if we have negotiated the use of the option by us:
    std::bitset<256> myOptionState;
    // Set if he has negotiated the use of the option by him:
    std::bitset<256> hisOptionState;
    // Set if we have tried to negotiate the use of the option by us:
    std::bitset<256> announcedState;
    // Set if the Server tried to negotiate the use of the option by him:
    std::bitset<256> heAnnouncedState;
    // BUG: never set to be true - but seems to hold our intention to want to
    // enable our use of the option!
    std::bitset<256> triedToEnable;
    bool recvdGA = false;
    // The GA or EOR that ended the last prompt, until game text follows it
    char mPromptEndedBy = 0;

    QString termType;
    QByteArray mEncoding;
    // Opened once per encoding, as each ICU converter takes most of a microsecond to open
    QByteArray mSendConvertersEncoding;
    bool mSendEncodingAvailable = false;
    QStringEncoder mSendEncoder;
    QStringDecoder mSendRoundTripDecoder;
    QTimer* mpPostingTimer = nullptr;
    // We do not directly adjust the interval for the above because doing so
    // while it is active changes the timerId which might have unforeseen
    // effects - so instead we change the following and the revised value is
    // then used the next time the timer is stopped and then started:
    int mTimeOut = 300;
    bool mUSE_IRE_DRIVER_BUGFIX = false;

    QNetworkReply* mpPackageDownloadReply = nullptr;
    // set while a download is aborted for a new one of the same package
    bool mReplacingPackageDownload = false;

    bool mMCCP_version_1 = false;
    bool mMCCP_version_2 = false;


    std::string mMudData;
    bool mIsTimerPosting = false;
    QElapsedTimer mPartialLineHeldSince;
    // The last bytes trackMXPElementDetection() saw, so an ESC[#z split between two reads is found
    std::string mMxpDetectionTail;
    // networkLatencyTime is the operating system's figure for this connection,
    // so no command is timed to its reply
    bool mNetworkLatencyFromKernel = false;
    // Cleared by tests to time commands to their replies over loopback, where
    // the operating system always has a figure
    bool mKernelNetworkLatencyAllowed = true;
    // Beats while a write waits on its reply - see NETWORK_LATENCY_BEAT in
    // ctelnet.cpp:
    QTimer* mpNetworkLatencyBeatTimer = nullptr;
    qint64 mNetworkLatencyLastBeatNs = 0;
    // The worst single gap between beats in the measurement running now, not
    // the stall time accumulated across it:
    qint64 mNetworkLatencyWorstStallNs = 0;

    QTimer* mTimerLogin = nullptr;
    QTimer* mTimerPass = nullptr;
    bool mAutoLoginPending = false;
    void setAutoLoginPending(const bool pending);
    // Set when the auto-login reached the password step with no password in hand, which is where
    // an unanswered keychain prompt leaves it. It is the record of the game sitting at its
    // password prompt that sendOutstandingAutoLoginPassword() needs to decide whether a password
    // arriving later may still be typed for the player. Per-connection, so reset() clears it.
    bool mAutoLoginPasswordOutstanding = false;
    QElapsedTimer mAutoLoginPasswordOutstandingSince;
    // Set by a WONT ECHO and cleared when the password step marks the prompt above: the mask the
    // password was owed under has ended, so a mask a later WILL ECHO puts up belongs to another
    // question and proves nothing about that prompt.
    bool mAutoLoginPasswordMaskWithdrawn = false;
    QTimer* mTimerPasswordModeTimeout = nullptr;
    QTimer* mTimerFailedConnectionRetry = nullptr;
    // How long to leave a game alone after a connection attempt to it failed, before
    // trying again for a profile that reconnects automatically. A refused connection
    // comes back at once, so without a wait here the retries are a tight loop. The
    // wait doubles with each failure in a row up to FAILED_CONNECTION_RETRY_MAX_DELAY.
    std::chrono::milliseconds mFailedConnectionRetryDelay = std::chrono::seconds(5);
    // A host that drops connection attempts leaves the OS to time them out, which can take minutes
    QTimer* mTimerConnectionUnanswered = nullptr;
    std::chrono::milliseconds mConnectionUnansweredNoticeDelay = std::chrono::seconds(15);
    // A command the game never answers would otherwise leave the next unrelated
    // line it sends - minutes later - being timed as that command's reply, so a
    // measurement unanswered this long is abandoned and nothing is published for
    // it. Set well past any wait still worth calling a ping rather than tight, so
    // that a game which is merely lagging badly still has its lag reported.
    std::chrono::milliseconds mNetworkLatencyTimeout = std::chrono::seconds(10);
    QElapsedTimer mRecordingChunkTimer;
    QElapsedTimer mConnectionTimer;
    qint32 mRecordLastChunkMSecTimeOffset = 0;
    int mRecordingChunkCount = 0;
    std::unique_ptr<QSaveFile> mpReplayFile;
    bool mRecordReplay = false;
    // Where redactedForReplay() has got to, kept between reads as a message can be split across them
    enum class ReplayRedaction { Text, Iac, NegotiatedOption, SubnegotiationOption, GmcpName, Withheld, WithheldIac };
    ReplayRedaction mReplayRedaction = ReplayRedaction::Text;
    bool mReplayRedactionUnseeded = false;
    QByteArray mReplayGmcpName;
    int mCycleCountMTTS = 0;
    QSet<QString> newEnvironVariablesSent;
    bool mReplayHasFaultyFormat = false;
    // Negotiated afresh with each game, so anything added here also has to be cleared in reset():
    bool enableNewEnviron = false;
    bool enableCHARSET = false;
    bool enableATCP = false;
    bool enableGMCP = false;
    bool enableMSSP = false;
    bool enableMSDP = false;
    bool enableMSP = false;
    bool enableMXP = false;
    // enableMXP was set by autoEnableMXPProcessor() rather than by the game switching MXP on
    bool mMxpAutoEnabled = false;
    bool enableChannel102 = false;
    // Inhibit mAutoReconnect from taking effect for one connection cycle,
    // either because the user wanted to disconnect or an SSL/TLS error occurred:
    bool mDontReconnect = false;
    // Set by disconnectIt() and abortConnection(): what the game sent after that
    // is not wanted. Unlike mDontReconnect, nothing else sets it while connected.
    bool mDisconnectRequested = false;
    // Set while what the game sent before closing is still being taken in, one
    // read per event-loop turn; the disconnect is finished once it is all in.
    bool mDisconnectionPending = false;
    // A readPendingSocketData() is queued or postponed for the rest of a burst, and does the reading until it is in
    bool mReadPending = false;
    bool mAutoReconnect = false;
    QStringList messageStack;
    // True if THIS profile is playing a replay, does not know about any OTHER
    // active profile...
    bool loadingReplay = false;
    // While set, no chunk is parsed and no chunk timer runs.
    bool mReplayPaused = false;
    // A chunk is in ctelnet.cpp's global buffer but not yet parsed. Defensive: stops resumeReplay()
    // re-arming when a pause AND resume land inside one chunk's processing via a nested event loop.
    bool mReplayChunkPending = false;
    // What is left of the recorded gap before the pending chunk, in the recording's own
    // milliseconds: a wait scaled to one speed and rescaled to another loses to truncation.
    qint64 mReplayChunkOwedMsec = 0;
    // The speed the running wait was armed at, and when.
    int mReplayChunkSpeed = 1;
    QElapsedTimer mReplayChunkArmedAt;
    // Not QTimer::singleShot, so pausing can stop it and keep the remaining time.
    QTimer* mpReplayChunkTimer = nullptr;
    // Used to disable the TConsole ending messages if run from lua:
    bool mIsReplayRunFromLua = false;
    QByteArrayList mAcceptableEncodings;
    int mSendRequestDispatchDepth = 0;
    // Used to prevent more than one warning being shown in the event of a bad
    // encoding (when the user wants to use characters that cannot be encoded in
    // the current Server Encoding) - gets reset when the encoding is changed:
    bool mEncodingWarningIssued = false;
    // Same sort of thing if an encoder fails to be found/loaded:
    bool mEncoderFailureNoticeIssued = false;
    int mGameCommandsNotWritten = 0;
    // Until the player next connects, tries to or disconnects, so a player typing on is told once
    bool mTypedCommandNotSentReported = false;
    // Set while disconnecting only to connect again straight after, so the player is not told how to reconnect
    bool mRedialFollows = false;

    // Set if the current connection is via a proxy
    bool mConnectViaProxy = false;

    // server problem w/ not terminating IAC SB: only warn once
    bool mIncompleteSB = false;

    // Need to track the current width and height of the TMainConsole so that
    // we can send NAWS data when it changes:
    int mNaws_x = 0;
    int mNaws_y = 0;

    bool mServerRequestedSGA = false;
    QElapsedTimer mEchoToggleTimer;
    int mEchoToggleCount = 0;
    bool mEchoAnomalyDetected = false;
    static constexpr int ECHO_ANOMALY_THRESHOLD = 5;
    static constexpr int ECHO_ANOMALY_WINDOW_MS = 5000;

    // Character-at-a-time (ECHO + SGA) detection. A server that only masks a
    // password produces the exact same negotiation, so we do not conclude
    // character-at-a-time until ECHO+SGA has outlived a submitted input line:
    // a password mask releases ECHO (WONT ECHO) right after the masked line and
    // stops the timer before it fires, whereas a real character-at-a-time server
    // never releases it. See cTelnet::checkCharacterModePattern().
    bool mCharacterModeDetected = false;
    QTimer* mTimerCharacterModeDetect = nullptr;
    QTimer* mTimerNawsUpdate = nullptr;

    // KaVir protocol negotiation tracking
    QVector<unsigned char> mNegotiationOrder;

    void checkCharacterModePattern();
    bool checkEchoAnomalyPattern();
    void restartPasswordMaskTimeout();
};

#endif // MUDLET_CTELNET_H

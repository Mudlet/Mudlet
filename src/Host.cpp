/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2015-2026 by Stephen Lyons - slysven1@pm.me             *
 *   Copyright (C) 2016 by Ian Adkins - ieadkins@gmail.com                 *
 *   Copyright (C) 2018 by Huadong Qi - novload@outlook.com                *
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


#include "Host.h"

#include "discord.h"
#include "MudletApp.h"
#include "EditorCommand.h"
#include "EventNames.h"
#include "FontManager.h"
#include "GifTracker.h"
#include "GMCPAuthenticator.h"
#include "HostManager.h"
#include "LuaInterface.h"
#include "mapInfoContributorManager.h"
#include "MapStyle.h"
#include "MMCP.h"
#include "MMCPServer.h"
#include "TAction.h"
#include "TAlias.h"
#include "TAppFrontend.h"
#include "TBackgroundTask.h"
#include "TConsoleFrontend.h"
#include "TConsoleModel.h"
#include "TDebug.h"
#include "TEvent.h"
#include "TGameDetails.h"
#include "TIrcClient.h"
#include "TKey.h"
#include "TLabelModel.h"
#include "TMap.h"
#include "TMapViewFrontend.h"
#include "TMapViewsFrontend.h"
#include "TMedia.h"
#include "TNullConsoleFrontend.h"
#include "TRoomDB.h"
#include "TScript.h"
#include "TTimer.h"
#include "TTrigger.h"
#include "utils.h"
#include "VarUnit.h"
#include "XMLexport.h"
#include "XMLimport.h"
#include "CredentialManager.h"
#include "SecureStringUtils.h"
#include "ShortcutsManager.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <limits>
#include <QCoreApplication>
#include <QDataStream>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QFontInfo>
#include <QFontMetrics>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryFile>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <zip.h>
#include <algorithm>
#include <bit>
#include <memory>
#include <ranges>

// We are now using code that won't work with really old versions of libzip;
// some of the error handling was improved in 1.0 . Unfortunately libzip 1.7.0
// (and one or two other recent versions) forgot to include the version defines
// and thus broke a test depending on them:
#if defined(LIBZIP_VERSION_MAJOR) && (LIBZIP_VERSION_MAJOR < 1)
#error Mudlet requires a version of libzip of at least 1.0
#endif

// Both deferring handlers start a save of their own and profileSaveFinished is emitted synchronously,
// so a direct connection re-enters them once per waiting operation (or per poll during a save).
// Queued keeps each at the bottom of the stack; single-shot stops a later emit re-running a done one.
static constexpr auto deferredSaveHandlerConnection = static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection);

using namespace std::chrono;

stopWatch::stopWatch()
: mIsInitialised(false)
, mIsRunning(false)
, mIsPersistent(false)
, mEffectiveStartDateTime()
, mElapsedTime()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    mEffectiveStartDateTime.setTimeZone(QTimeZone::UTC);
#else
    mEffectiveStartDateTime.setTimeSpec(Qt::UTC);
#endif
}

bool stopWatch::start()
{
    if (!mIsInitialised) {
        mIsInitialised = true;
        mEffectiveStartDateTime = QDateTime::currentDateTimeUtc();
        mIsRunning = true;
        return true;
    }

    if (mIsRunning) {
        // Nothing to do, already running
        return false;
    }

    // Is stopped, so subtract elapsed time from current and set that to be the
    // effective start time:
    mEffectiveStartDateTime = QDateTime::currentDateTimeUtc().addMSecs(-mElapsedTime);
    mIsRunning = true;
    return true;
}

bool stopWatch::stop()
{
    if (!mIsInitialised) {
        // Nothing to do, never started
        return false;
    }

    if (!mIsRunning) {
        // Nothing to do, already stopped
        return false;
    }

    // Note the time while it still counts as running:
    mElapsedTime = getElapsedMilliSeconds();
    mIsRunning = false;
    return true;
}

bool stopWatch::reset()
{
    if (!mIsInitialised) {
        // Nothing to do, never started
        return false;
    }

    if (!mIsRunning) {
        // Not running, so reset elapsed time:
        mElapsedTime = 0;
        // And reset initialised flag:
        mIsInitialised = false;
        return true;
    }

    // Is running so reset effective start time - BUT THIS DOES NOT stop the
    // stopwatch:
    mEffectiveStartDateTime = QDateTime::currentDateTimeUtc();
    return true;
}

qint64 stopWatch::clampToRange(const qint64 milliSeconds)
{
    return qBound(-csmMaximumMilliSeconds, milliSeconds, csmMaximumMilliSeconds);
}

void stopWatch::adjustMilliSeconds(const qint64 adjustment)
{
    if (!mIsInitialised) {
        // We can initialise things in this case by setting the flag and falling
        // through into the is not running situation - with the elapsed time
        // being zero up to now we just have to add on the adjustment:
        mIsInitialised = true;
    }

    if (!mIsRunning) {
        // Not running so adjust stored elapsed time:
        mElapsedTime = clampToRange(mElapsedTime + adjustment);
        return;
    }

    // Is running so adjust effective start time - to increase the effective
    // elapsed time we must subtract the adjustment from the effective start
    // time. Going via the total elapsed time puts the clamp at the end of the
    // range, where shifting the start time would overshoot it. Both inputs are
    // bounded, so their sum can't overflow before it is clamped:
    const qint64 nowMSecs = QDateTime::currentMSecsSinceEpoch();
    const qint64 elapsed = clampToRange(clampToRange(nowMSecs - mEffectiveStartDateTime.toMSecsSinceEpoch()) + adjustment);
    mEffectiveStartDateTime.setMSecsSinceEpoch(nowMSecs - elapsed);
}

qint64 stopWatch::getElapsedMilliSeconds() const
{
    if (!mIsInitialised) {
        // Never started so no elapsed time:
        return 0;
    }

    if (!mIsRunning) {
        // Not running - so return elapsed time:
        return mElapsedTime;
    }

    // Clamped: a stopwatch adjusted near the end of the range runs past it as time passes:
    return clampToRange(mEffectiveStartDateTime.msecsTo(QDateTime::currentDateTimeUtc()));
}

QString stopWatch::getElapsedDayTimeString() const
{
    if (!mIsInitialised) {
        return qsl("+:0:0:0:0:000");
    }

    milliseconds remainder{getElapsedMilliSeconds()};

    bool isNegative = false;
    if (remainder < 0ms) {
        isNegative = true;
        remainder = -remainder;
    }

    const auto wholeDays = duration_cast<days>(remainder);
    remainder -= wholeDays;
    const auto wholeHours = duration_cast<hours>(remainder);
    remainder -= wholeHours;
    const auto wholeMinutes = duration_cast<minutes>(remainder);
    remainder -= wholeMinutes;
    const auto wholeSeconds = duration_cast<seconds>(remainder);
    remainder -= wholeSeconds;
    return qsl("%1:%2:%3:%4:%5:%6")
            .arg((isNegative ? QLatin1String("-") : QLatin1String("+")),
                 QString::number(wholeDays.count()),
                 QString::number(wholeHours.count()),
                 QString::number(wholeMinutes.count()),
                 QString::number(wholeSeconds.count()),
                 QString::number(remainder.count()));
}

Host::Host(int port, const QString& hostname, const QString& login, const QString& pass, int id)
: mpNullConsoleFrontend(std::make_unique<TNullConsoleFrontend>(this))
, mTelnet(this, hostname)
, mLuaInterpreter(this, hostname, id)
, mMxpClient(this)
, mMxpProcessor(&mMxpClient)
, mMxpFrameManager(this)
, mpMap(new TMap(this, hostname))
, mpMedia(new TMedia(this, hostname))
, mpAuth(new GMCPAuthenticator(this))
, mTimerDebugOutputSuppressionInterval(QTime())
, mSearchOptions(enums::EditorSearchOptionNone)
, mBufferSearchOptions(enums::BufferSearchOptionNone)
, mpDlgIRC(nullptr)
, mMMCPServer(nullptr)
, mMMCPChatName(csDefaultMMCPChatName)
, mMMCPChatPort(csDefaultMMCPHostPort)
, mMMCPChatPrefix(csDefaultChatPrefix)
, mMMCPAutostartServer(false)
, mMMCPAllowPeekRequests(false)
, mMMCPPrefixEmotes(false)
, mMMCPAddChatMessageNewline(true)
, mMMCPAutoAcceptCalls(true)
, mMMCPShowSnoopInMainConsole(true)
, mLuaInterface(nullptr)
, mTriggerUnit(this)
, mTimerUnit(this)
, mScriptUnit(this)
, mAliasUnit(this)
, mActionUnit(this)
, mKeyUnit(this)
, mGifTracker()
, mHostID(id)
, mHostName(hostname)
, mLogin(login)
, mPass(pass)
, mPort(port)
{
    Q_ASSERT_X(MudletApp::configRootSettled(), "Host::Host", "a profile was made before the config root was settled, so it has no Mudlet.ini to read");
    mpMapStyle = &MapStyle::findOrDefault(MapStyle::defaultId());
    // mTelnet is declared ahead of the members reset() clears (mMxpProcessor and friends),
    // so its own constructor can't do this.
    mTelnet.reset();

    // Not in TMap's constructor: mpMap is declared ahead of the colours this copies
    mpMap->restore16ColorSet();

    TDebug::addHost(this, mHostName);
    // Discord keys its data by this pointer, which a later profile can be given. destroyed() comes after every
    // member, the Lua state and connection included, so none of them can add more after the clear
    if (auto* discord = Discord::self()) {
        connect(this, &QObject::destroyed, discord, [discord, this]() {
            discord->resetData(this);
        });
    }
    setDisplayFont(QFont(scmDefaultFontFamily, 14, QFont::Normal));

    mLuaInterface.reset(new LuaInterface(this->getLuaInterpreter()->getLuaGlobalState(), getLuaInterpreter()));

    // Copy across the details needed for the "color_table":
    mLuaInterpreter.updateAnsi16ColorsInTable();
    mLuaInterpreter.updateExtendedAnsiColorsInTable();

    const QString directoryLogFile = MudletApp::getMudletPath(enums::profileDataItemPath, mHostName, qsl("log"));
    const QString logFileName = qsl("%1/errors.txt").arg(directoryLogFile);
    const QDir dirLogFile;
    if (!dirLogFile.exists(directoryLogFile)) {
        if (!dirLogFile.mkpath(directoryLogFile)) {
            qWarning() << "Host: failed to create error log directory:" << directoryLogFile;
        }
    }
    mErrorLogFile.setFileName(logFileName);
    if (!mErrorLogFile.open(QIODevice::Append)) {
        qWarning() << "Host: failed to open error log file for appending:" << mErrorLogFile.errorString();
    }
    /*
     * Mudlet will log messages in ASCII, but force a universal (UTF-8) encoding
     * since user-content can contain anything and someone else reviewing
     * such logs need not have the same default encoding which would be used
     * otherwise - note that this must be done AFTER setDevice(...):
     */
    mErrorLogStream.setDevice(&mErrorLogFile);

    mGMCP_merge_table_keys.append("Char.Status");
    mDoubleClickIgnore.insert('"');
    mDoubleClickIgnore.insert('\'');

    // search engine load entries
    // clang-format off
    mSearchEngineData = QMap<QString, QString>(
        {
            {"Bing",       "https://www.bing.com/search?q="},
            {"DuckDuckGo", "https://duckduckgo.com/?q="},
            {"Google",     "https://www.google.com/search?q="}
        });
    // clang-format on

    // These details are filled in by the dlgConnectionProfile class when that
    // is used to select a profile however when the profile is auto-loaded or
    // selected from a command line argument that does not happen and they need
    // to be populated ASAP from the stored details in the profile's settings.
    mUrl = readProfileData(qsl("url"));
    const QString host_port = readProfileData(qsl("port"));
    if (bool isOk = false; !host_port.isEmpty() && host_port.toInt(&isOk) && isOk) {
        mPort = host_port.toInt();
    }
    mLogin = readProfileData(qsl("login"));

    const QString sslVal = readProfileData(qsl("ssl_tsl"));
    if (!sslVal.isEmpty() && sslVal.toInt() == Qt::Checked) {
        mSslTsl = true;
    }

    const QString val = readProfileData(qsl("autoreconnect"));
    setAutoReconnect(!val.isEmpty() && val.toInt() == Qt::Checked);

    // This settings also need to be configured, note that the only time not to
    // save the setting is on profile loading. Only override the default UTF-8
    // encoding if a saved encoding exists:
    const QByteArray savedEncoding = readProfileData(qsl("encoding")).toUtf8();
    if (!savedEncoding.isEmpty()) {
        mTelnet.setEncoding(savedEncoding, false);
    }

    auto modeStr = readProfileData(qsl("discordmode"));
    if (!modeStr.isEmpty()) {
        const int modeInt = modeStr.toInt();
        if (modeInt >= DiscordDisabled && modeInt <= DiscordShowGameDetails) {
            mDiscordMode = static_cast<DiscordMode>(modeInt);
        }
    } else {
        // Migrate old profiles: if the user had opted out of server-side
        // Discord, respect that choice by using ShowMudletOnly
        auto oldOptin = readProfileData(qsl("discordserveroptin"));
        if (!oldOptin.isEmpty() && oldOptin.toInt() != Qt::Checked) {
            mDiscordMode = DiscordShowMudletOnly;
        }
    }

    loadStoredPassword();

    if (MudletApp::publicTest()) {
        thankForUsingPTB();
    }

    connect(&mTelnet, &cTelnet::signal_disconnected, this, [this]() {
        purgeTimer.start(1min);

        if (getForceMXPProcessorOn()) {
            mMxpProcessor.disable();
        }

        // A game defines its OSC 8 presets again on each connection
        mpMainConsoleModel->mHyperlinkCompactManager.clearPresets();
    });
    connect(&mTelnet, &cTelnet::signal_connected, this, [this]() {
        purgeTimer.stop();

        // Reset MXP frames on reconnect - per user feedback, frames shouldn't persist
        // between sessions as the server should send new FRAME commands
        mMxpFrameManager.resetAllFrames();

        if (getForceMXPProcessorOn()) {
            mMxpProcessor.enable();
            // When force-enabling MXP (typically for games like IRE MUDs that don't
            // negotiate properly), lock to secure mode for compatibility
            mMxpProcessor.setMode(MXP_MODE_CODE_LOCK_SECURE);
            qDebug() << "MXP enabled (forced)";
        }
    });
    connect(&purgeTimer, &QTimer::timeout, this, &Host::slot_purgeTemps);
    mDeferredSaveTimer.setSingleShot(true);
    connect(&mDeferredSaveTimer, &QTimer::timeout, this, &Host::slot_saveProfileAfterPackageChange);
    mSaveEndWatchdog.setInterval(50ms);
    connect(&mSaveEndWatchdog, &QTimer::timeout, this, &Host::checkSaveEndWatchdog);
    // Queued, so a continuation never runs inside the save's own end, where a new save it starts would be retired
    // by the rest of that end
    connect(
            this,
            &Host::profileSaveFinished,
            this,
            [this]() {
                if (!currentlySavingProfile() && !mSaveEndContinuationsHeld) {
                    runSaveEndContinuations();
                }
            },
            Qt::QueuedConnection);
    // After the queued one above, so the configSaved this asks for queues behind the continuations writing profile.ini
    connect(this, &Host::profileSaveFinished, this, []() {
        TAppFrontend::instance()->configWritten();
    });
    connect(this, &Host::signal_forceMXPProcessorOnChanged, this, [this](bool enabled) {
        if (enabled) {
            if (!mMxpProcessor.isEnabled()) {
                mMxpProcessor.enable();
                // When force-enabling MXP (typically for games like IRE MUDs that don't
                // negotiate properly), lock to secure mode for compatibility with games
                // that use secure tags without sending mode switches
                mMxpProcessor.setMode(MXP_MODE_CODE_LOCK_SECURE);
                qDebug() << "MXP enabled (forced)";
            }
        } else if (mMxpProcessor.isEnabled() && !mTelnet.isMXPEnabled()) {
            mMxpProcessor.disable();
            qDebug() << "MXP disabled (forced)";
        }
    });

    // enable by default in case of offline connection; if the profile connects - timer will be disabled
    purgeTimer.start(1min);

    if (auto* shortcuts = ShortcutsManager::self()) {
        auto i = shortcuts->iterator();
        while (i.hasNext()) {
            auto entry = i.next();
            profileShortcuts[entry] = std::make_unique<QKeySequence>(*shortcuts->getSequence(entry));
        }
    }

    const QSettings& settings = *MudletApp::getQSettings();
    startMapAutosave(settings.value(qsl("autosaveIntervalMinutes"), 2).toInt());

    mMapperCenterSmallAreas = settings.value(qsl("mapCenterSmallAreas"), false).toBool();

    // Built here, at the end of the constructor, rather than on first use: the
    // model's buffer snapshots this Host's colours, so every one of them has to
    // be initialised first. The view subscribes to the model's notifier when
    // it attaches (TConsole::TConsole) and unsubscribes when it goes away, and
    // TConsole::changeColors() refreshes the snapshot as it does so.
    mpMainConsoleModel = std::make_unique<TConsoleModel>(this);
    mpMainConsoleModel->mConsoleName = qsl("main");
    mpMainConsoleModel->mScriptAddressable = true;
    // As TConsole::showNewLines() follows a write that says it added lines, whatever text is under way
    connect(&mpMainConsoleModel->mNotifier, &TConsoleModelNotifier::newLinesWritten, this, [this]() {
        mpNullConsoleFrontend->followNewLines();
    });
    connect(&mpMainConsoleModel->mNotifier, &TConsoleModelNotifier::bufferCleared, this, [this]() {
        mpNullConsoleFrontend->holdNewLinesAfterClear();
    });
    refreshMainConsoleColors();

    mServerWrapFlushTimer.setSingleShot(true);
    mServerWrapFlushTimer.setInterval(TBuffer::csmServerWrapFlushDelayMs);
    connect(&mpMainConsoleModel->mNotifier, &TConsoleModelNotifier::serverWrapLineHeld, &mServerWrapFlushTimer, qOverload<>(&QTimer::start));
    connect(&mServerWrapFlushTimer, &QTimer::timeout, this, [this]() {
        // closeChildren() has emergency-stopped the triggers, and a line held
        // after it re-arms this timer:
        if (mIsClosingDown) {
            return;
        }
        if (mServerWrapFlushPaused) {
            return;
        }
        // Mimic Host::printOnDisplay() so that trigger-context
        // functions behave the same as for any other committed line:
        mpMainConsoleModel->mTriggerEngineMode = true;
        mpMainConsoleModel->buffer.flushPendingServerWrapJoin();
        mpMainConsoleModel->mTriggerEngineMode = false;
        finalizeMainConsole();
    });
    // Applied to the model rather than by the view, so that a profile loaded
    // with no view starts with them too
    mpMainConsoleModel->mShowTimeStamps = QFile::exists(MudletApp::getMudletPath(enums::profileDataItemPath, mHostName, qsl("autotimestamp")));
    mpClipboard = std::make_unique<TBuffer>(this);
    // a view does this in TConsole::changeColors(), but a profile need never get one
    mpMainConsoleModel->setWrapAt(mWrapAt);
    mpMainConsoleModel->setIndentCount(mWrapIndentCount);
    mpMainConsoleModel->setHangingIndentCount(mWrapHangingIndentCount);
    mpNullConsoleFrontend->makeMainCommandLine(std::get<1>(getCmdLineSettings(enums::MainCommandLine, QString())));
}

Host::~Host()
{
    // So that the profile opened again next loads the newest map
    mMapAutosave.waitForFinished();
    Q_ASSERT_X(mpConsole.isNull(), "Host::~Host()", "the main console view would outlive the model it refers to");
    // Mark the host as closing down to prevent keybinding processing during destruction
    mIsClosingDown = true;

    // closeChildren() normally does this, but a Host whose console has already
    // gone never gets there - and a package save left to fire from a Host that
    // is being taken apart runs against freed members (#9653):
    mDeferredSaveTimer.stop();

    emit signal_destroyProfileDialogs();

    consoleFrontend()->deleteActionToolBars();
    mpNullConsoleFrontend->dropWindows();
    mpNullConsoleFrontend->releaseRetired();

    mStopWatchMap.clear();

    // No line will now arrive to let out the one log() holds back, nor appendLog() text queued behind it
    if (mpMainConsoleModel && mpMainConsoleModel->mLogToLogFile) {
        mpMainConsoleModel->closeLogFile();
        mpMainConsoleModel->mLogToLogFile = false;
    }

    mErrorLogStream.flush();
    mErrorLogFile.close();
    // Since this is a destructor, it's risky to rely on member variables within the destructor itself.
    // To avoid this, we can pass the profile name as an argument instead of accessing it
    // directly as a member variable. This ensures the destructor doesn't depend on the
    // object's state being valid.

    // Don't pass 'this' pointer during destruction - it's unsafe as the Host is being destroyed
    TDebug::removeHost(nullptr, mHostName);
}

void Host::forceClose()
{
    if (!hasConsoleView()) {
        // The main console has gone away so we must already be dying
        return;
    }

    markClosingForced();

    // Because we have set the mForcedClose flag above a requestClose()
    // afterwards WILL succeed
}

// Returns true if we are closing down
bool Host::requestClose()
{
    if (!hasConsoleView()) {
        // The main console has gone away so we must already be dying
        return true;
    }

    // This call ends up at the (void) TMainConsole::closeEvent(...) and causes
    // the requestClose() method called here to return a true if the event was
    // accepted:
    if (!consoleFrontend()->requestClose()) {
        // Nope the user doesn't want this to close - and it won't have set its
        // mEnableClose flag:
        return false;
    }

    // The above will have initiated a save of the profile (and its map) if it
    // got a true returned from the TMainConsole::requestClose() call.

    // Get rid of any dialogs we might have open:
    closeChildren();

    // This time this will succeed as mEnableClose is set:
    consoleFrontend()->requestClose();
    return true;
}

void Host::pauseServerWrapFlush()
{
    mServerWrapFlushPaused = true;
    mServerWrapFlushTimer.stop();
}

void Host::resumeServerWrapFlush()
{
    mServerWrapFlushPaused = false;
    if (mpMainConsoleModel->buffer.holdsServerWrapLine()) {
        mServerWrapFlushTimer.start();
    }
}

bool Host::serverWrapLineHeldForClose() const
{
    return mServerWrapFlushPaused && mpMainConsoleModel->buffer.holdsServerWrapLine();
}

void Host::raiseExitEventIfOwed()
{
    if (!mExitEventOwed) {
        return;
    }
    mExitEventOwed = false;
    // As in TMainConsole::closeEvent(): a reset from a handler that pumps events would lua_close() under it
    mLuaInterpreter.enterNestedEventLoop();
    TEvent event{};
    event.mArgumentList.append(qsl("sysExitEvent"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    raiseEvent(event);
    mLuaInterpreter.leaveNestedEventLoop();
}

void Host::markClosingForced()
{
    mForcedClose = true;
    //: Shown on a profile's main console as Mudlet closes, or a script's closeMudlet() closes, every profile
    postMessage(tr("[ ALERT ] - This profile will now save and close."));
}

bool Host::closeWithNoView(std::function<void()> closed)
{
    if (closeStarted()) {
        return false;
    }
    mClosingWithNoView = true;
    // As in TMainConsole::closeEvent(): the handlers can run the event loop, where a close or reset of this profile
    // would delete it under this call
    mLuaInterpreter.enterNestedEventLoop();
    raiseExitEventIfOwed();
    mLuaInterpreter.leaveNestedEventLoop();
    // Until the save is written and the connection has ended, as deletionWouldWait() answers by it
    mCloseSaveInFlight = true;
    auto finish = [this, closed = std::move(closed)]() {
        mCloseSaveInFlight = false;
        if (closed) {
            closed();
        }
        const QList<std::function<void()>> continuations = std::exchange(mCloseEndContinuations, {});
        for (const auto& continuation : continuations) {
            continuation();
        }
    };
    // Not one whose save did not load, nor one still loading, which only a close that does not wait for the load
    // reaches: either would write what it holds over its last good save and map, and keeping those is no failure
    if (!mLoadedOk || mIsProfileLoadingSequence) {
        closeChildren(finish);
        return true;
    }
    // A save still running is waited out first, so the close's own save is taken before the profile is taken apart;
    // with none, all but the writes and the game's own close happen in this call
    whenProfileSaveEnds([this, finish = std::move(finish)]() {
        // Ends once both the save and the connection have, in whichever order they do
        auto stillToEnd = std::make_shared<int>(2);
        auto oneEnded = [stillToEnd, finish]() {
            if (--*stillToEnd == 0) {
                finish();
            }
        };
        // Saved even with "Auto save on exit" off: nobody can answer the GUI's "Save profile?" here, and the maintainer chose Yes
        saveForClose([this, oneEnded](const bool saved) {
            // profile.ini even when that failed, as the Host's deletion would otherwise write it with no one to tell
            const bool iniSynced = syncProfileIni();
            if (!iniSynced) {
                qWarning().nospace().noquote() << "Host::closeWithNoView() WARNING - the profile.ini of \"" << getName() << "\" could not be written.";
            }
            if (!(saved && iniSynced)) {
                qWarning().nospace().noquote() << "Host::closeWithNoView() WARNING - \"" << getName() << "\" could not be saved.";
                emit closeSaveFailed();
            }
            oneEnded();
        });
        closeChildren(oneEnded);
    });
    return true;
}

bool Host::deletionMustWait()
{
    if (mpMap && mpMap->mapOperationInProgress()) {
        if (!mpMap->mapOperationAbortRequested()) {
            qDebug().nospace().noquote() << "Host::deletionMustWait() INFO - a map operation of \"" << getName() << "\" is still running, so the profile will be deleted once it has stopped.";
        }
        mpMap->requestMapOperationAbort();
    }
    return deletionWouldWait();
}

void Host::markDeletionPending()
{
    mDeletionPending = true;
    mTelnet.abandonConnectionAttempt();
}

bool Host::deletionWouldWait() const
{
    return busyRunning() || mTelnet.reconnectOnStack() || mCloseSaveInFlight;
}

void Host::whenCloseSaveEnds(std::function<void()> then)
{
    if (!mCloseSaveInFlight) {
        then();
        return;
    }
    mCloseEndContinuations.append(std::move(then));
}

bool Host::busyRunning() const
{
    return (mpMap && mpMap->mapOperationInProgress()) || mLuaInterpreter.pumpingEvents() || mLuaInterpreter.luaOnStack() || waitingForProfileSave();
}

void Host::saveForClose(std::function<void(bool)> done)
{
    // saveProfile() refuses it, and its scripts run before its map is loaded, so until then the map it holds may not be the player's
    if (mIsProfileLoadingSequence && !mLoadedMap) {
        qWarning().nospace().noquote() << "Host::saveForClose() WARNING - \"" << getName() << "\" is not saved, as it is still loading.";
        done(false);
        return;
    }
    modulesToWrite.clear();
    // A save still running would turn this one away, and it may predate the session's last changes
    whenProfileSaveEnds([this, done = std::move(done)]() mutable {
        // Refused when the wait gave up on a save, which may predate the session's last changes, so the close fails
        const bool xmlStarted = saveProfileReportingFailure();
        // Taken now, as a writer leaves pendingXmlSaves() once it has written
        const QList<TBackgroundResult> xmlWrites = pendingXmlSaves();
        const TBackgroundResult moduleWrite = mModuleWrite;
        // Other profiles can keep Mudlet running long after this one closes
        if (auto* frontend = TAppFrontend::instance()) {
            frontend->writeSettings();
        }
        // A loaded map is saved even with no rooms in it
        const bool mapSaved = !mpMap || !mpMap->mpRoomDB || saveMapFile(QString());
        whenProfileSaveEnds([this, xmlStarted, xmlWrites, moduleWrite, mapSaved, done = std::move(done)]() {
            const bool xmlWritten = xmlStarted && std::ranges::all_of(xmlWrites, &TBackgroundResult::succeeded);
            // Only reached when this save started, so the module write is its own
            const bool profileWritten = xmlWritten && moduleWrite.succeeded();
            if (!profileWritten) {
                qWarning().nospace().noquote() << "Host::saveForClose() WARNING - the profile \"" << getName() << "\" or its modules could not be written.";
            }
            if (!mapSaved) {
                qWarning().nospace().noquote() << "Host::saveForClose() WARNING - the map of \"" << getName() << "\" could not be written.";
            }
            done(profileWritten && mapSaved);
        });
    });
}

bool Host::saveForClose()
{
    std::optional<bool> saved;
    saveForClose([&saved](const bool written) {
        saved = written;
    });
    while (!saved.has_value()) {
        // Each step runs here, after the wait, not from inside the wait's own pump
        ++mSaveEndContinuationsHeld;
        waitForProfileSave();
        --mSaveEndContinuationsHeld;
        // Queued behind the save's end, or the wait above has given up on the save
        runSaveEndContinuations();
    }
    return *saved;
}

bool Host::loadProfileSave(const QString& saveFileName)
{
    getLuaInterface()->getVars(true);

    const QString profileName = getName();
    const auto it = TGameDetails::findGame(profileName);
    if (it != TGameDetails::scmDefaultGames.end()) {
        // Saved details are the player's own, which the connection dialog keeps over the catalog's too;
        // the constructor has already read them, and a telnet:// link chose this profile by them
        if (MudletApp::readProfileData(profileName, qsl("url")).isEmpty()) {
            setUrl((*it).hostUrl);
        }
        if (!MudletApp::gamePortUsable(MudletApp::readProfileData(profileName, qsl("port")).toInt())) {
            setPort((*it).port);
        }
        if (MudletApp::readProfileData(profileName, qsl("ssl_tsl")).isEmpty()) {
            mSslTsl = (*it).tlsEnabled;
        }
    }

    const QString folder = MudletApp::getMudletPath(enums::profileXmlFilesPath, profileName);
    QDir dir(folder);
    dir.setSorting(QDir::Time);
    // Only consider profile saves (*.xml): a crash during a save can leave behind
    // an empty QSaveFile temporary (e.g. "2026-01-01#12-00-00.xml.AbCdEf") as the
    // newest file, and loading that instead of the newest real save presents the
    // profile with all of its triggers/scripts seemingly wiped out
    QStringList entries = dir.entryList(QStringList{qsl("*.xml")}, QDir::Files, QDir::Time);
    // pre-install packages when loading this profile for the first time
    bool preInstallPackages = false;
    // NB: an explicitly requested saveFileName is honored even when no *.xml
    // is present - failing to open it then reports a proper load error rather
    // than silently starting a fresh profile:
    if (entries.isEmpty() && saveFileName.isEmpty()) {
        if (!dir.entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty()) {
            qWarning().nospace().noquote() << "Host::loadProfileSave(" << profileName << ", ...) WARNING - profile directory \"" << folder
                                           << "\" contains files but no completed (*.xml) save; treating the profile as new. An interrupted save may have left "
                                              "a recoverable QSaveFile temporary behind.";
        }
        preInstallPackages = true;
        mLoadedOk = true;
        mMapInfoContributors.insert(qsl("Short"));
    } else {
        QFile file(qsl("%1%2").arg(folder, saveFileName.isEmpty() ? entries.at(0) : saveFileName));
        // Not QFile::Text: on read it deletes every carriage return, where the XML reader turns a raw one into a line feed
        if (!file.open(QFile::ReadOnly)) {
            mProfileLoadError = QCoreApplication::translate("mudlet", "Could not open profile file: %1").arg(file.errorString());
            qWarning() << "mudlet: failed to open profile file for reading:" << file.fileName() << file.errorString();
        }
        XMLimport importer(this);

        qDebug() << "[LOADING PROFILE]:" << file.fileName();
        if (auto [success, message] = importer.importPackage(&file); !success) {
            mProfileLoadError = message;
            //: %1 is the path and file name (i.e. the location) of the problem fil
            postMessage(QCoreApplication::translate("mudlet",
                                                    "[ ERROR ] - Something went wrong loading your Mudlet profile and it could not be loaded.\n"
                                                    "Try loading an older version in 'Connect - Options - Profile history' or double-check that %1 looks correct.")
                                .arg(file.fileName()));

            qDebug().nospace().noquote() << "Host::loadProfileSave(" << profileName << ") ERROR - loading \"" << file.fileName() << "\" failed, reason: \"" << message << "\".";
        } else {
            mLoadedOk = true;
        }

        refreshPackageFonts();
        restoreMissingDisplayFonts();

        // Is this a new profile created through 'copy profile (settings only)'? install default packages into it
        if (entries.size() == 1 && entries.first() == QLatin1String("Copied profile (settings only).xml")) {
            preInstallPackages = true;
        }
    }

    if (preInstallPackages) {
        setupIreDriverBugfix();
    }

    startSavedLogging();
    return preInstallPackages;
}

void Host::startProfileScripts()
{
    // enable script compilation (which is off by default)
    mBlockScriptCompile = false;
    if (!hasConsoleView() && (!mBorders.isNull() || mMainAreaCells || mMainAreaPixels)) {
        layOutMainAreaWithNoView(MainAreaChange::load);
    }
    // This uses the external LuaGlobal.lua file to load all the other external
    // lua files, including the condenseMapLoad() function needed by the
    // TMap::audit() method:
    mLuaInterpreter.loadGlobal();
    hideMudletsVariables();
    mAnnouncedMainWindowInfo = mainWindowInfo();

    // Before any script runs, as one may ask where a module is; and kept, so that the next save lists each where it was found
    const QString profileHome = MudletApp::getMudletPath(enums::profileHomePath, getName());
    for (auto [module, entry] : mInstalledModules.asKeyValueRange()) {
        entry[0] = locateModuleFile(profileHome, module, entry[0]);
    }

    //do modules here
    QMapIterator<QString, int> it(mModulePriorities);
    QMap<int, QStringList> moduleOrder;
    while (it.hasNext()) {
        it.next();
        QStringList moduleEntry = moduleOrder[it.value()];
        moduleEntry << it.key();
        moduleOrder[it.value()] = moduleEntry;
    }

    std::vector<int> profileRootScriptIds;
    for (auto* pScript : getScriptUnit()->getScriptRootNodeList()) {
        profileRootScriptIds.push_back(pScript->getID());
    }

    //First load modules with negative number priority
    QMapIterator<int, QStringList> it2(moduleOrder);
    while (it2.hasNext() && it2.peekNext().key() < 0) {
        it2.next();
        installModulesList(it2.value());
    }
    // The profile's own scripts were read in before these modules, but run after them
    getScriptUnit()->moveRootNodesToEnd(profileRootScriptIds);

    mBlockStopWatchCreation = false;
    // This will build all the scripts in the collection of script items (but
    // not triggers/aliases/etc) - presumably so that the event handlers
    // are ready for use.
    getScriptUnit()->compileAll(true);
    reportScriptsThatFailedToLoad();
    updateAnsi16ColorsInTable();
    updateExtendedAnsiColorsInTable();

    //Load rest of modules after scripts
    while (it2.hasNext()) {
        it2.next();
        const QStringList modules = it2.value();
        installModulesList(modules);
    }
}

void Host::installModulesList(const QStringList& modules)
{
    for (const auto& module : modules) {
        const QStringList entry = mInstalledModules[module];
        if (!installPackage(entry[0], enums::PackageModuleType::ModuleFromUI).first) {
            qWarning() << "Host::installModulesList() WARNING - failed to load module" << module;
        }
        //we repeat this step here b/c we use the same installPackage method for initial loading,
        //where we overwrite the globalSave flag.  This restores saved and loaded packages to their proper flag
        mInstalledModules[module] = entry;
    }
}

QString Host::locateModuleFile(const QString& profileHome, const QString& module, const QString& filePath)
{
    const QFileInfo stored(filePath);
    if (filePath.isEmpty() || (stored.isAbsolute() && stored.exists())) {
        return filePath;
    }
    // Mudlet Web lists a module by its place inside the profile, and another
    // computer by a path that only exists there - either way the file came along
    const QString portable = QString(filePath).replace(QLatin1Char('\\'), QLatin1Char('/'));
    QStringList candidates;
    if (stored.isRelative()) {
        candidates.append(qsl("%1/%2").arg(profileHome, portable));
    }
    candidates.append(qsl("%1/%2/%3").arg(profileHome, module, portable.section(QLatin1Char('/'), -1)));
    // A module kept inside the profile travels at its place there, which is some tail of the old path
    const QStringList segments = portable.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (qsizetype i = 1; i < segments.size(); ++i) {
        candidates.append(qsl("%1/%2").arg(profileHome, segments.mid(i).join(QLatin1Char('/'))));
    }
    for (const auto& candidate : std::as_const(candidates)) {
        if (QFileInfo(candidate).isFile()) {
            return QDir::cleanPath(candidate);
        }
    }
    return filePath;
}

bool Host::runsMudletTutorial() const
{
    return mHostName == qsl("Mudlet Tutorial") && mUrl.compare(qsl("localhost"), Qt::CaseInsensitive) == 0 && mPort == 0;
}

void Host::loadMapAndConnect(const bool connect)
{
    // Only now are the fonts of the modules and the default packages registered
    // too, so a family the profile names can be told apart from one that is
    // merely not loaded yet - and in the GUI the real console exists, so the stand-in
    // this may pick lands on it and the warning reaches the player.
    mDisplayFontCheckReached = true;
    substituteMissingDisplayFont();

    // Now load the default (latest stored) map file:
    loadMap();
    mLoadedMap = true;

    //NOTE: this is a potential problem if users connect by hand quickly
    //      and one host has a slower response time as the other one, but
    //      the worst that can happen is that they have to login manually.

    const bool tutorial = runsMudletTutorial();
    if (connect && !tutorial) {
        mTelnet.connectIt(getUrl(), getPort());
        return;
    }
    // no connectIt() on this path, so the telnet parser would otherwise run
    // on the defaults rather than on the profile's own settings
    mTelnet.cacheHostSettings();

    if (!mLoadedOk) {
        //: Shown after the error saying the profile's save could not be loaded
        postMessage(QCoreApplication::translate("mudlet", "[ WARN ]  - Profile \"%1\" opened in offline mode, but its profile save could not be loaded.").arg(getName()));
        return;
    }
    if (connect && tutorial) {
        // The player asked to play, not for offline mode, and the tutorial introduces itself
        return;
    }
    const QString infoMsg = QCoreApplication::translate("mudlet", "[  OK  ]  - Profile \"%1\" loaded in offline mode.").arg(getName());
    postMessage(infoMsg);
}

void Host::finishProfileLoad()
{
    // Now check if we should auto-start the MMCP server, and do so
    if (getMMCPAutoStartServer()) {
        if (!mMMCPServer) {
            initMMCPServer();
        }

        quint16 port = getMMCPPort();

        const QString infoMsg = QCoreApplication::translate("mudlet", "[ CHAT ]  - Auto-starting MMCP Server on port %1.").arg(port);
        postMessage(infoMsg);

        mMMCPServer->startServer(port);
    }

    TEvent event{};
    event.mArgumentList.append(QLatin1String("sysLoadEvent"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    // A non-zero value is how we send a "true" value - which indicates that
    // this is for a freshly loaded profile (and NOT one after a resetProfile()):
    event.mArgumentList.append(QString::number(1));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_BOOLEAN);
    raiseEvent(event);
    mIsProfileLoadingSequence = false;
}

void Host::closeChildren(std::function<void()> connectionEnded)
{
    mIsClosingDown = true;
    // Drop the profile save a package install/uninstall put off: the close path
    // has already saved the profile with that change in it (or the user declined
    // to save at all), and a save that outlives the profile runs on a destroyed
    // Host (#9653).
    if (mDeferredSaveTimer.isActive()) {
        qDebug().nospace().noquote() << "Host::closeChildren() INFO - dropping the profile save that a package change owed \"" << getName() << "\": the close saves the profile itself.";
        mDeferredSaveTimer.stop();
    }
    // A held line is dropped with the profile, as the connection's teardown
    // does not commit it while closing either:
    mServerWrapFlushTimer.stop();
    // disconnect before removing objects from memory as sysDisconnectionEvent needs that stuff.
    mTelnet.terminateConnection(std::move(connectionEnded));

    if (mMMCPServer) {
        // The peers have to go while the Host is still whole, as their slots
        // report through it. The server itself is left alone: it dies with the
        // Host through the QObject parent chain, whereas deleting it here would
        // let a Lua handler further down this function lazily make another one
        // on a profile that is on its way out.
        mMMCPServer->disconnectAll();
    }

    stopAllTriggers();

    emit signal_closeProfileDialogs();

    // A snapshot: closing one removes it (and a user window's dock) from the registry.
    for (const QString& consoleName : mWindowRegistry.subConsoleNames()) {
        consoleFrontend()->closeSubConsole(consoleName);
    }

    consoleFrontend()->deleteActionToolBarsLater();
}

void Host::loadMap()
{
    qDebug() << "Host::loadMap() - restore map case 4.";
    if (mpMap->restore(QString())) {
        mpMap->audit();
        consoleFrontend()->showLoadedMap();
        mpMap->raiseMapLoaded();
    }
}

namespace {
// QDataStream writes a map a few bytes at a time, and each of those writes costs QSaveFile more than
// serialising it does, so this hands the file 256 KiB at a time instead
class ChunkedWriter final : public QIODevice
{
public:
    explicit ChunkedWriter(QIODevice* target)
    : mpTarget(target)
    , mBuffer(std::make_unique<char[]>(scmChunkSize))
    {
        open(QIODevice::WriteOnly | QIODevice::Unbuffered);
    }
    bool isSequential() const override { return true; }
    // False once any write has failed. That has to be remembered here: a full disk cuts a write short
    // without setting an error on the QSaveFile, which would then commit what it got.
    bool flushChunk()
    {
        if (mUsed > 0 && mpTarget->write(mBuffer.get(), mUsed) != mUsed) {
            mFailed = true;
        }
        mUsed = 0;
        return !mFailed;
    }

protected:
    qint64 readData(char*, qint64) override { return -1; }
    qint64 writeData(const char* data, qint64 len) override
    {
        if (mUsed + len > scmChunkSize && !flushChunk()) {
            return -1;
        }
        if (len >= scmChunkSize) {
            if (mpTarget->write(data, len) != len) {
                mFailed = true;
                return -1;
            }
            return len;
        }
        std::memcpy(mBuffer.get() + mUsed, data, static_cast<size_t>(len));
        mUsed += len;
        return len;
    }

private:
    static constexpr qint64 scmChunkSize = 256 * 1024;
    QIODevice* mpTarget;
    std::unique_ptr<char[]> mBuffer;
    qint64 mUsed = 0;
    bool mFailed = false;
};

// Runs on a pool thread, so it is given everything it needs and must reach nothing else. Returns why the
// write failed, or nothing if it did not.
QString writeFileAtomically(const QString& path, const QByteArray& bytes)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return file.errorString();
    }
    if (file.write(bytes) != bytes.size()) {
        return file.error() == QFileDevice::NoError ? qsl("the write was cut short") : file.errorString();
    }
    return file.commit() ? QString() : file.errorString();
}
} // namespace

// The three methods below might be better off on TMap, which is what they all
// end up talking to.
bool Host::saveMapFile(const QString& location, int saveVersion)
{
    waitForMapAutosave();
    QString filename_map = location;
    if (filename_map.isEmpty()) {
        filename_map = MudletApp::getMudletPath(enums::profileDateTimeStampedMapPathFileName, mHostName, QDateTime::currentDateTime().toString(qsl("yyyy-MM-dd#HH-mm-ss")));
    } else if (const QFileInfo fileInfo(location); fileInfo.isRelative()) {
        // Resolve the name relative to the profile home directory the way
        // Host::importMapFile does, rather than against whatever directory
        // Mudlet happens to have been started in:
        filename_map = QDir::cleanPath(MudletApp::getMudletPath(enums::profileDataItemPath, mHostName, fileInfo.filePath()));
    }

    const QDir dir_map(MudletApp::getMudletPath(enums::profileMapsPath, mHostName));
    if (!dir_map.exists() && !dir_map.mkpath(dir_map.path())) {
        qDebug().noquote() << "Error saving map: could not make the profile's map directory" << dir_map.path();
        return false;
    }

    QSaveFile file_map(filename_map);
    if (!file_map.open(QIODevice::WriteOnly)) {
        // Naming the file matters more than usual: a relative location is not
        // the path the caller typed
        qDebug().noquote() << "Error saving map to" << filename_map << ":" << file_map.errorString();
        return false;
    }

    ChunkedWriter sink(&file_map);
    QDataStream out(&sink);
    out.setVersion(QDataStream::Qt_5_12);

    bool saved = mpMap->serialize(out, saveVersion);
    if (saved && !sink.flushChunk()) {
        qDebug().noquote() << "Error saving map to" << filename_map << ": a write to it was cut short" << (file_map.error() == QFileDevice::NoError ? QString() : file_map.errorString());
        saved = false;
    }
    if (saved && !file_map.commit()) {
        qDebug() << "Error saving map: " << (file_map.error() == QFile::NoError ? "issue with serializing" : file_map.errorString());
        saved = false;
    }

    if (saved) {
        mpMap->resetUnsaved();
        mpMap->setSaveError(false);
        TAppFrontend::instance()->configWritten();
    } else {
        mpMap->setSaveError(true);
    }

    return saved;
}

bool Host::prepareMapperForMapLoad()
{
    if (!mpMap || !hasMapper()) {
        // Not the default map: the caller loads the one it was asked for
        showHideOrCreateMapper(false);
    }
    return mpMap && hasMapper();
}

// With no view nothing draws the map, so a mapper the null view has recorded stands for one that would
bool Host::hasMapper() const
{
    return hasConsoleView() ? mpMap->mapViewFrontend() != nullptr : mpNullConsoleFrontend->hasMapper();
}

bool Host::loadMapFile(const QString& location)
{
    if (!prepareMapperForMapLoad()) {
        return false;
    }

    // The same resolution saveMapFile and importMapFile use, so that a map
    // written under a bare name is looked for where it was written:
    QString filePathName = location;
    if (const QFileInfo fileInfo(location); !location.isEmpty() && fileInfo.isRelative()) {
        filePathName = QDir::cleanPath(MudletApp::getMudletPath(enums::profileDataItemPath, mHostName, fileInfo.filePath()));
    }

    qDebug() << "Host::loadMapFile() - restore map case 1.";
    mpMap->pushErrorMessagesToFile(tr("Pre-Map loading(1) report"), true);
    const QDateTime now(QDateTime::currentDateTime());

    bool result = false;
    if (mpMap->restore(filePathName)) {
        mpMap->audit();
        consoleFrontend()->showLoadedMap();
        result = true;
    } else {
        consoleFrontend()->showMapAfterFailedLoad();
    }

    if (filePathName.isEmpty()) {
        mpMap->pushErrorMessagesToFile(tr("Loading map(1) at %1 report").arg(now.toString(Qt::ISODate)), true);
    } else {
        mpMap->pushErrorMessagesToFile(tr(R"(Loading map(1) "%1" at %2 report)").arg(filePathName, now.toString(Qt::ISODate)), true);
    }

    mpMap->updateArea(-1);

    if (result) {
        mpMap->raiseMapLoaded();
    }
    return result;
}

// Used by TLuaInterpreter::loadMap() and dlgProfilePreferences for import/load
// of files ending in ".xml"
// The TLuaInterpreter::loadMap() supplies a pointer to an error Message which
// it requires in the event of an error (it should be written in a structure
// to match "loadMap: XXXXX." format) - the presence of a non-null pointer here
// should be used to suppress the writing of error messages direct to the
// console - if possible!
bool Host::importMapFile(const QString& location, QString* errMsg)
{
    if (!prepareMapperForMapLoad()) {
        if (errMsg) {
            *errMsg = qsl("loadMap: unable to initialise mapper {in Host::importMapFile(...)} - something is wrong!");
        }
        return false;
    }

    // Dump any outstanding map errors from past activities that had not yet
    // been logged...
    qDebug() << "Host::importMapFile() - importing map case 1.";
    mpMap->pushErrorMessagesToFile(tr("Pre-Map importing(1) report"), true);
    const QDateTime now(QDateTime::currentDateTime());

    bool result = false;

    const QFileInfo fileInfo(location);
    QString filePathNameString;
    if (!fileInfo.filePath().isEmpty()) {
        if (fileInfo.isRelative()) {
            // Resolve the name relative to the profile home directory:
            filePathNameString = QDir::cleanPath(MudletApp::getMudletPath(enums::profileDataItemPath, mHostName, fileInfo.filePath()));
        } else {
            if (fileInfo.exists()) {
                filePathNameString = fileInfo.canonicalFilePath(); // Cannot use canonical path if file doesn't exist!
            } else {
                filePathNameString = fileInfo.absoluteFilePath();
            }
        }
    }

    QFile file(filePathNameString);
    if (!file.exists()) {
        if (!errMsg) {
            const QString infoMsg = tr("[ ERROR ]  - Map file not found, path and name used was:\n"
                                       "%1.")
                                            .arg(filePathNameString);
            postMessage(infoMsg);
        } else {
            // error message for lua loadMap()
            *errMsg = tr("loadMap: bad argument #1 value (filename used: \"%1\" was not found).").arg(filePathNameString);
        }
        return false;
    }

    if (file.open(QFile::ReadOnly | QFile::Text)) {
        if (!errMsg) {
            const QString infoMsg = tr("[ INFO ]  - Map file located and opened, now parsing it...");
            postMessage(infoMsg);
        }

        result = mpMap->importMap(file, errMsg);

        file.close();
        mpMap->pushErrorMessagesToFile(tr(R"(Importing map(1) "%1" at %2 report)").arg(location, now.toString(Qt::ISODate)));
    } else {
        if (!errMsg) {
            const QString infoMsg = tr(R"([ INFO ]  - Map file located but it could not opened, please check permissions on:"%1".)").arg(filePathNameString);
            postMessage(infoMsg);
        } else {
            *errMsg = tr("loadMap: bad argument #1 value (filename used: \"%1\" could not be opened for reading).").arg(filePathNameString);
        }
        return false;
    }

    mpMap->updateArea(-1);

    if (result) {
        mpMap->raiseMapLoaded();
    }
    return result;
}

void Host::startMapAutosave(const int interval)
{
    if (interval > 0) {
        startTimer(interval * 1min);
    }
}

void Host::timerEvent(QTimerEvent* event)
{
    Q_UNUSED(event)

    autoSaveMap();
}

void Host::autoSaveMap()
{
    // A map import, export or download pumps events while the map may be only part built; the map stays unsaved,
    // so the next autosave writes the whole of it
    if (mpMap->isUnsaved() && !mpMap->mapOperationInProgress()) {
#if defined(DEBUG_MAPAUTOSAVE)
        QString nowString = QDateTime::currentDateTimeUtc().toString("HH:mm:ss.zzz");
#endif
        if (!mIsProfileLoadingSequence) {
#if defined(DEBUG_MAPAUTOSAVE)
            qDebug().nospace().noquote() << "Host::autoSaveMap() INFO - map auto save initiated at:" << nowString << ".";
#endif
            autoSaveMapInBackground(MudletApp::getMudletPath(enums::profileMapPathFileName, mHostName, qsl("autosave.dat")));
#if defined(DEBUG_MAPAUTOSAVE)
        } else {
            qDebug().nospace().noquote() << "Host::autoSaveMap() INFO - map auto save requested at:" << nowString << " but declined whilst \"Host::mIsProfileLoadingSequence\" flag set.";
#endif
        }
    }
}

// Serialising reads the map, so only the file write and its fsync leave the main thread
void Host::autoSaveMapInBackground(const QString& path)
{
    // Not queued behind it: the map stays unsaved, so the next autosave writes it
    if (!mMapAutosave.isFinished()) {
        return;
    }
    waitForMapAutosave();

    const QDir dir_map(MudletApp::getMudletPath(enums::profileMapsPath, mHostName));
    if (!dir_map.exists() && !dir_map.mkpath(dir_map.path())) {
        qDebug().noquote() << "Error autosaving map: could not make the profile's map directory" << dir_map.path();
        mpMap->setSaveError(true);
        return;
    }

    QByteArray bytes;
    {
        QDataStream out(&bytes, QIODevice::WriteOnly);
        out.setVersion(QDataStream::Qt_5_12);
        if (!mpMap->serialize(out, 0)) {
            mpMap->setSaveError(true);
            return;
        }
    }
    // Before the write rather than after it, so that a change made meanwhile is saved by the next autosave
    mpMap->resetUnsaved();

    mMapAutosaveResultPending = true;
    mMapAutosave = TBackgroundTask::runForReason([path, bytes = std::move(bytes)]() {
        return writeFileAtomically(path, bytes);
    });
    mMapAutosave.whenFinished(this, QString(), [this]() {
        // Otherwise a later autosave's write is still running, and its own watcher reports it
        if (mMapAutosave.isFinished()) {
            waitForMapAutosave();
        }
    });
}

void Host::waitForMapAutosave()
{
    if (!mMapAutosaveResultPending) {
        return;
    }
    mMapAutosave.waitForFinished();
    mMapAutosaveResultPending = false;
    const QString failure = mMapAutosave.reason();
    if (failure.isEmpty()) {
        TAppFrontend::instance()->configWritten();
    } else {
        qDebug().noquote() << "Error autosaving map to" << MudletApp::getMudletPath(enums::profileMapPathFileName, mHostName, qsl("autosave.dat")) << ":" << failure;
        mpMap->setUnsavedKeepingRevisions(__func__);
    }
    mpMap->setSaveError(!failure.isEmpty());
}

void Host::loadPackageInfo()
{
    for (const auto& package : std::as_const(mInstalledPackages)) {
        const QDir dir(MudletApp::getMudletPath(enums::profilePackagePath, getName(), package));
        if (dir.exists(qsl("config.lua"))) {
            getPackageConfig(dir.absoluteFilePath(qsl("config.lua")));
        }
    }
}

void Host::createModuleBackup(const QString& filename, const QString& saveName)
{
    const QString time = QDateTime::currentDateTime().toString("yyyy-MM-dd#HH-mm-ss");
    QFile::copy(filename, saveName + time);
}

QList<TBackgroundResult> Host::pendingXmlSaves() const
{
    QList<TBackgroundResult> saves;
    for (const auto& writer : writers) {
        saves += writer->saveResults;
    }
    return saves;
}

void Host::waitForAsyncXmlSave()
{
    // Snapshot on the main thread - see pendingXmlSaves()
    for (const auto& save : pendingXmlSaves()) {
        save.waitForFinished();
    }
}

QList<Host::ModuleWriteJob> Host::prepareModuleSaves(bool backup)
{
    // Runs on the main thread so it can safely read the live trigger/timer/... lists
    // (via writeModuleXML) and mutate the `writers`/`mModulesToSync`/`modulesToWrite`
    // bookkeeping. The returned jobs carry everything writeModuleFiles() needs - the
    // document and every path - so the background task touches neither that shared
    // state nor the Host, which may well be destroyed before the task even starts.
    QList<ModuleWriteJob> jobs;
    mModulesToSync.clear();
    const QString backupPath = backup ? MudletApp::getMudletPath(enums::moduleBackupsPath) : QString();
    QMapIterator<QString, QStringList> it(modulesToWrite);
    while (it.hasNext()) {
        it.next();
        const QStringList entry = it.value();
        const QString moduleName = it.key();
        const QString filename = entry.at(0);

        if (!mModulesLoadedOk.contains(moduleName)) {
            continue;
        }

        QString xmlFilename = filename;
        if (filename.endsWith(qsl("mpackage"), Qt::CaseInsensitive) || filename.endsWith(qsl("zip"), Qt::CaseInsensitive)) {
            xmlFilename = MudletApp::getMudletPath(enums::profilePackagePathFileName, mHostName, moduleName);
            // The write below goes into this folder, so it has to exist before the
            // write and not - as it used to - after it: a module whose unpacked folder
            // the user has removed would otherwise fail to write, and then have its
            // now-stale XML dropped from its archive without a replacement going in.
            const QString packagePath = MudletApp::getMudletPath(enums::profilePackagePath, mHostName, moduleName);
            if (auto packageDir = QDir(packagePath); !packageDir.exists()) {
                packageDir.mkpath(packagePath);
            }
        }

        auto writer = std::make_shared<XMLexport>(this);
        writer->writeModuleXML(moduleName);
        // The writer stays in `writers` purely as the save-in-progress token that
        // xmlSaved() retires on the main thread, so the XMLexport - a QObject with
        // main-thread affinity - is only ever destroyed there.
        writers.insert(xmlFilename, writer);
        jobs.append({writer->takeExportDocument(), moduleName, filename, xmlFilename, backup ? backupPath + moduleName : QString()});

        if (entry.at(1).toInt()) {
            mModulesToSync << moduleName;
        }
    }
    modulesToWrite.clear();
    if (!backupPath.isEmpty() && !jobs.isEmpty()) {
        auto backupDir = QDir(backupPath);
        if (!backupDir.exists()) {
            backupDir.mkpath(backupPath);
        }
    }
    return jobs;
}

bool Host::writeModuleFiles(const QList<ModuleWriteJob>& jobs, QStringList& failures)
{
    // Pure file I/O over self-contained jobs, usually on a thread pool thread. It is
    // static because a close that answers "No" to "Save profile?", and one that finds
    // the main console already gone, wait for nothing: the Host that ordered these
    // writes can be, and regularly is, destroyed while they are still queued.
    bool allWritten = true;
    for (const auto& job : jobs) {
        auto fail = [&](const QString& fileName, const QString& reason) {
            //: %1 is the name of a module, %2 the file it was being saved to, %3 the reason it could not be
            failures << tr("[ ERROR ] - The module \"%1\" could not be saved to \"%2\": %3").arg(job.moduleName, fileName, reason);
            allWritten = false;
        };
        if (!job.backupName.isEmpty()) {
            createModuleBackup(job.filename, job.backupName);
        }
        if (QString reason; !XMLexport::saveXmlDocToFile(job.xmlFilename, *job.document, &reason)) {
            qWarning().noquote().nospace() << "Host::writeModuleFiles() WARNING - failed to write module \"" << job.moduleName << "\" to \"" << job.xmlFilename << "\".";
            fail(job.xmlFilename, reason);
            // The archive would only be rebuilt from the older unpacked copy, on a disk that just refused a write
            continue;
        }
        if (QString reason; !updateModuleZip(job, reason)) {
            fail(job.filename, reason);
        }
    }
    return allWritten;
}

void Host::reloadModules()
{
    //synchronize modules across sessions
    for (auto otherHost : *HostManager::self()) {
        if (otherHost == this || !otherHost->hasConsoleView()) {
            continue;
        }
        const QMap<QString, int>& modulePri = otherHost->mModulePriorities;
        QMap<int, QStringList> moduleOrder;

        auto modulePrioritiesIt = modulePri.constBegin();
        while (modulePrioritiesIt != modulePri.constEnd()) {
            moduleOrder[modulePrioritiesIt.value()].append(modulePrioritiesIt.key());
            ++modulePrioritiesIt;
        }

        QMapIterator<int, QStringList> it(moduleOrder);
        while (it.hasNext()) {
            it.next();
            const QStringList moduleList = it.value();
            for (const auto& moduleName : moduleList) {
                if (mModulesToSync.contains(moduleName)) {
                    otherHost->reloadModule(moduleName, mHostName);
                }
            }
        }
    }
    mModulesToSync.clear();
}

bool Host::updateModuleZip(const ModuleWriteJob& job, QString& reason)
{
    // Static for the same reason writeModuleFiles() is: every path it needs was
    // resolved, and every folder it needs created, on the main thread beforehand.
    const QString zipName = job.filename;
    const QString moduleName = job.moduleName;
    if (!(zipName.endsWith(qsl("mpackage"), Qt::CaseInsensitive) || zipName.endsWith(qsl("zip"), Qt::CaseInsensitive))) {
        return true;
    }
    zip* zipFile = nullptr;
    const QString filename_xml = job.xmlFilename;
    int err = 0;
    zipFile = zip_open(zipName.toStdString().c_str(), ZIP_CREATE, &err);
    if (!zipFile) {
        zip_error_t zipError;
        zip_error_init_with_code(&zipError, err);
        /*: This zipError message is shown when the libzip library code is unable
 to open the file that was to be the end result of the export process.
 As this may be an existing file anywhere in the computer's
 file-system(s) it is possible that permissions on the directory or an
 existing file that is to be overwritten may be a source of problems
 here.
        */
        qWarning().noquote().nospace() << "Host::updateModuleZip(\"" << zipName << "\", \"" << moduleName << "\") WARNING - failed to open module to update it, error: \""
                                       << zip_error_strerror(&zipError) << "\"";
        reason = QString::fromUtf8(zip_error_strerror(&zipError));
        zip_error_fini(&zipError);
        return false;
    }
    const int xmlIndex = zip_name_locate(zipFile, qsl("%1.xml").arg(moduleName).toUtf8().constData(), ZIP_FL_ENC_GUESS);
    zip_delete(zipFile, xmlIndex);
    struct zip_source* s = zip_source_file(zipFile, filename_xml.toUtf8().constData(), 0, -1);
    if (s == nullptr) {
        reason = QString::fromUtf8(zip_strerror(zipFile));
        // Not TDebug: this runs on a worker thread, which must not touch a profile's console.
        qWarning().noquote().nospace() << "Host::updateModuleZip(\"" << zipName << "\", \"" << moduleName << "\") WARNING - failed to open xml file \"" << filename_xml
                                       << "\" inside the module to update it, error: \"" << zip_strerror(zipFile) << "\"";
    }
    err = zip_file_add(zipFile, qsl("%1.xml").arg(moduleName).toUtf8().constData(), s, ZIP_FL_ENC_UTF_8 | ZIP_FL_OVERWRITE);
    const bool added = s && err >= 0;
    if (s && !added) {
        reason = QString::fromUtf8(zip_strerror(zipFile));
    }

    if (zipFile) {
        // This is the point at which the data is written out to the archive,
        // might take a bit of time:
        err = zip_close(zipFile);
    }

    if (err == -1) {
        qWarning().noquote().nospace() << "Host::updateModuleZip(\"" << zipName << "\", \"" << moduleName << "\") WARNING - failed to save the module, error: \"" << zip_strerror(zipFile) << "\"";
        reason = QString::fromUtf8(zip_strerror(zipFile));
        // Properly dispose of things after failing to zip_close(...) the
        // archive:
        zip_discard(zipFile);
        return false;
    }
    return added;
}

std::pair<bool, QString> Host::reloadModule(const QString& syncModuleName, const QString& syncingFromHost)
{
    if (!mInstalledModules.contains(syncModuleName)) {
        return {false, qsl("module doesn't exist")};
    }
    const QString moduleLocation = mInstalledModules.value(syncModuleName).value(0);
    const bool fromTheOtherProfile = !syncingFromHost.isEmpty() && (moduleLocation.endsWith(qsl(".zip"), Qt::CaseInsensitive) || moduleLocation.endsWith(qsl(".mpackage"), Qt::CaseInsensitive));
    const QString fileName = fromTheOtherProfile ? MudletApp::getMudletPath(enums::profilePackagePathFileName, syncingFromHost, syncModuleName) : moduleLocation;
    // Before the uninstall below empties the module, and before a reload is put off, so a script is answered now.
    // Only logged: a sync from another profile would repeat it on every save there.
    if (const QFileInfo moduleFile(fileName); !moduleFile.isFile() || !moduleFile.isReadable()) {
        qWarning().noquote().nospace() << "Host::reloadModule() WARNING - not reloading module \"" << syncModuleName << "\" as its file \"" << fileName << "\" cannot be read.";
        return {false, qsl("module file '%1' cannot be read").arg(fileName)};
    }
    //Wait till profile is finished saving
    if (syncingFromHost.isEmpty() && currentlySavingProfile()) {
        //create a dummy object to singleshot connect (disconnect/delete after execution)
        QObject* obj = new QObject(this);
        connect(
                this,
                &Host::profileSaveFinished,
                obj,
                [=, this]() {
                    // The script was answered before this ran, so only the console is left to tell
                    if (auto [reloaded, reason] = reloadModule(syncModuleName); !reloaded) {
                        //: %1 is the name of the module, %2 is the reason the reload that was waiting for a profile save to finish failed
                        postMessage(tr("[ WARN ]  - Module \"%1\" could not be reloaded: %2").arg(syncModuleName, reason));
                    } else if (!reason.isEmpty()) {
                        //: %1 is the name of the module, %2 is what went wrong in the parts of it that do not work, after a reload that was waiting for a profile save to finish
                        postMessage(tr("[ WARN ]  - Module \"%1\" was reloaded, but parts of it are not working: %2").arg(syncModuleName, reason));
                    }
                    obj->deleteLater();
                },
                deferredSaveHandlerConnection);
        return {true, QString()};
    }
    QString failure;
    QString itemErrors;
    bool installedUnderAnotherName = false;
    QMap<QString, QStringList> installedModules = mInstalledModules;
    QMapIterator<QString, QStringList> moduleIterator(installedModules);
    while (moduleIterator.hasNext()) {
        moduleIterator.next();
        const auto& moduleName = moduleIterator.key();
        if (moduleName == syncModuleName) {
            const bool loadedBefore = mModulesLoadedOk.contains(moduleName);
            const bool uninstalled = uninstallPackage(moduleName, enums::PackageModuleType::ModuleSync);
            // A config.lua can rename the module, so whether anything loaded is told by this set, not the name
            const QSet<QString> loadedAfterUninstall = mModulesLoadedOk;
            if (auto [installed, reason] = installPackage(fileName, enums::PackageModuleType::ModuleSync); !installed) {
                // A refused uninstall left the module's items in place
                failure = uninstalled ? qsl("%1, so the module is now empty").arg(reason) : reason;
                // installPackage() is silent for a module sync, and a sync from another profile has no script to
                // answer. Only when this one emptied a loaded module: that sync repeats on every save there.
                if (!syncingFromHost.isEmpty() && uninstalled && loadedBefore) {
                    //: %1 is the name of the module, %2 is the reason it could not be installed again
                    postMessage(tr("[ WARN ]  - Module \"%1\" could not be reloaded and is now empty: %2").arg(moduleName, reason));
                }
            } else if (uninstalled && mModulesLoadedOk == loadedAfterUninstall) {
                // installPackage() has put the XML error on the console
                failure = qsl("module '%1' could not be loaded from '%2'").arg(moduleName, fileName);
            } else {
                itemErrors = reason;
                installedUnderAnotherName = uninstalled && !mInstalledModules.contains(moduleName);
            }
        }
    }
    //iterate through mInstalledModules again and reset the entry flag to be correct.
    //both the installedModules and mInstalled should be in the same order now as well
    moduleIterator.toFront();
    while (moduleIterator.hasNext()) {
        moduleIterator.next();
        // Putting the old name back would list a module with nothing in it beside the one now holding its archive
        if (installedUnderAnotherName && moduleIterator.key() == syncModuleName) {
            removePackageInfo(syncModuleName, true);
            continue;
        }
        const QStringList entry = installedModules[moduleIterator.key()];
        mInstalledModules[moduleIterator.key()] = entry;
    }
    if (!failure.isEmpty()) {
        return {false, failure};
    }
    return {true, itemErrors};
}

std::pair<bool, QString> Host::changeModuleSync(const QString& moduleName, const QLatin1String& value)
{
    if (moduleName.isEmpty()) {
        return {false, qsl("module name cannot be an empty string")};
    }

    if (mInstalledModules.contains(moduleName)) {
        QStringList moduleStringList = mInstalledModules[moduleName];
        moduleStringList[1] = value;
        mInstalledModules[moduleName] = moduleStringList;
        return {true, QString()};
    }
    return {false, qsl("module name '%1' not found").arg(moduleName)};
}

std::pair<bool, QString> Host::getModuleSync(const QString& moduleName)
{
    if (moduleName.isEmpty()) {
        return {false, qsl("module name cannot be an empty string")};
    }

    if (mInstalledModules.contains(moduleName)) {
        QStringList moduleStringList = mInstalledModules[moduleName];
        return {true, moduleStringList[1]};
    }
    return {false, qsl("module name '%1' not found").arg(moduleName)};
}

bool Host::moduleSavesBack(const QString& moduleName) const
{
    return mInstalledModules.value(moduleName).value(1).toInt() && mModulesLoadedOk.contains(moduleName);
}

bool Host::resetProfile_phase1()
{
    if (mResetProfile) {
        qWarning() << "Host::resetProfile_phase1() called while reset is already in progress, ignoring";
        return false;
    }

    // Phase 2 lua_close()s the very state the pump is running Lua code on, so
    // refuse rather than reset into a use-after-free.
    if (mLuaInterpreter.pumpingEvents()) {
        qWarning() << "Host::resetProfile_phase1() called while a nested event loop is running, ignoring";
        return false;
    }

    mAliasUnit.stopAllTriggers();
    mTriggerUnit.stopAllTriggers();
    mTimerUnit.stopAllTriggers();
    mKeyUnit.stopAllTriggers();
    mResetProfile = true;
    mBlockStopWatchCreation = true;

    QTimer::singleShot(0ms, this, [this]() {
        resetProfile_phase2();
    });
    return true;
}

// The same choice as XMLexport::writeVariable(), so a reset keeps what a save and reload would
static void copySavedVariable(TVar* pVar, VarUnit* pUnit, TVar* pCopyParent, const bool insideSavedTable, const bool rideAlongAllowed)
{
    if (!pUnit->saveWrites(pVar, insideSavedTable, rideAlongAllowed)) {
        return;
    }
    auto pCopy = new TVar(pCopyParent, pVar->getName(), pVar->getKeyType(), pVar->getValue(), pVar->getValueType());
    pCopyParent->addChild(pCopy);
    if (pVar->getValueType() == LUA_TTABLE) {
        for (TVar* pChild : pVar->getChildren(false)) {
            copySavedVariable(pChild, pUnit, pCopy, true, rideAlongAllowed);
        }
    }
}

// The values a profile save would write, held apart from the lua_State they were read from
static std::unique_ptr<TVar> copySavedVariables(LuaInterface& liveInterface)
{
    auto pCopies = std::make_unique<TVar>();
    pCopies->setName(qsl("_G"), LUA_TSTRING);
    LuaInterface readInterface(liveInterface.getState());
    readInterface.getSavedVarsOf(*liveInterface.getVarUnit());
    VarUnit* pReadUnit = readInterface.getVarUnit();
    if (TVar* pBase = pReadUnit->getBase()) {
        const QSet<QString> unsaveableRoots = readInterface.savedRootsHoldingUnsaveableValues();
        for (TVar* pVariable : pBase->getChildren(false)) {
            copySavedVariable(pVariable, pReadUnit, pCopies.get(), false, !unsaveableRoots.contains(pVariable->getName()));
        }
    }
    readInterface.releaseVariableReferences();
    return pCopies;
}

// Parents before children, and each one marked saved, as XMLimport::readVariable() does at
// profile load: hideMudletsVariables() hides any member without its own savedVars entry
static void restoreSavedVariable(TVar* pVar, LuaInterface& liveInterface)
{
    liveInterface.getVarUnit()->addSavedVar(pVar);
    liveInterface.setValue(pVar);
    for (TVar* pChild : pVar->getChildren(false)) {
        restoreSavedVariable(pChild, liveInterface);
    }
}

void Host::resetProfile_phase2()
{
    // A close that has come in meanwhile makes the reset moot. With no main window
    // nothing asks to save first, so the close can come before this.
    if (closeStarted()) {
        return;
    }
    // A Lua API that spins a nested event loop delivers this while the script
    // that asked for the reset is still running on the state closed below, and
    // a save wait while its caller still uses the units reset below.
    if (mLuaInterpreter.luaOnStack() || waitingForProfileSave()) {
        QTimer::singleShot(50ms, this, [this]() {
            resetProfile_phase2();
        });
        return;
    }

    mLabelTilesetCache.clear();
    mLabelTilesetOrder.clear();

    // The Lua state goes with the reset, taking every id a package was holding
    // with it, so the commands those ids named have to go too - otherwise a
    // package that places its command from a script adds another on every
    // reset and can never remove the ones before.
    emit signal_profileResetting();

    getAliasUnit()->removeAllTempAliases();
    getTimerUnit()->removeAllTempTimers();
    getTriggerUnit()->removeAllTempTriggers();
    getKeyUnit()->removeAllTempKeys();
    removeAllNonPersistentStopWatches();
    mpMedia->stopAllMediaPlayers();

    mAliasUnit.doCleanup();
    mTimerUnit.doCleanup();
    mTriggerUnit.doCleanup();
    mKeyUnit.doCleanup();
    mActionUnit.doCleanup();
    consoleFrontend()->resetMainConsole();
    // Drain queued DeferredDelete events so old labels' models run their
    // luaL_unref against the still-live Lua state. Without this, those unrefs
    // execute after initLuaGlobals() has swapped in a new state and corrupt
    // freshly-issued registry indices in the new state, which surfaces as
    // "attempt to call a number value" when label callbacks fire.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    // Lua map info contributors cannot cross that swap either: each holds a
    // reference in the state initLuaGlobals() closes below, and a callback that
    // captures it. Left registered, the registering script's own re-run in
    // compileAll() further down unrefs against the closed state, and one that
    // nothing re-registers is called on it by every later map redraw. The
    // scripts that registered them put them back against the new state.
    mpMap->mMapInfoContributorManager->removeLuaContributors();
    // Map labels outlive the swap too, so the callbacks scripts gave them go the same way
    mpMap->dropLabelScripts();
    mEventHandlerMap.clear();
    mAnonymousEventHandlerFunctions.clear();
    mEventMap.clear();
    // The scripts that run again below declare it again, as they did at load
    const bool wasAdaptive = adaptiveLayout();
    mAdaptiveLayoutOwners.clear();
    // Likewise the map button's mode, as a script that took the button lost its handler with the old state
    mMapperButtonMode = MapperButtonMode::Default;
    TAppFrontend::instance()->updateMapActionAvailability();
    mLuaInterpreter.abortAllDownloads();
    // Read before initLuaGlobals() closes the state they live in: as at a profile
    // load, the saved variables are back before any of the profile's Lua runs
    const std::unique_ptr<TVar> savedValues = copySavedVariables(*mLuaInterface);
    mLuaInterpreter.initLuaGlobals();
    mainConsoleModel().buffer.setSilenceIncomingLines(false);
    clearCustomEscapeDelimiters();
    // initLuaGlobals() closed the old lua_State, so the LuaInterface (and its
    // VarUnit tree of registry references) must be rebuilt against the new one.
    // The VarUnit's name-keyed saved/hidden bookkeeping does not depend on the
    // lua_State though, so carry it over: the values restored below put back
    // their own savedVars entries, but the user's left-out and hidden choices,
    // and saved names that hold no value right now, exist only in these sets:
    const QSet<QString> savedVars = mLuaInterface->getVarUnit()->savedVars;
    const QSet<QString> leftOutVars = mLuaInterface->getVarUnit()->leftOutVars;
    const QSet<QString> hiddenByUserVars = mLuaInterface->getVarUnit()->hiddenByUser;
    mLuaInterface.reset(new LuaInterface(mLuaInterpreter.getLuaGlobalState(), &mLuaInterpreter));
    mLuaInterface->getVarUnit()->savedVars = savedVars;
    mLuaInterface->getVarUnit()->leftOutVars = leftOutVars;
    mLuaInterface->getVarUnit()->hiddenByUser = hiddenByUserVars;
    for (TVar* pVariable : savedValues->getChildren(false)) {
        restoreSavedVariable(pVariable, *mLuaInterface);
    }
    mLuaInterpreter.loadGlobal();
    // Profile load hides Mudlet's own Lua API right after loadGlobal() (see
    // mudlet::slot_connectionDialogueFinished()); do the same here so the
    // Variables view keeps showing only the user's variables after a reset:
    hideMudletsVariables();

    // Have to recopy the values into the Lua "color_table"
    mLuaInterpreter.updateAnsi16ColorsInTable();
    mLuaInterpreter.updateExtendedAnsiColorsInTable();

    mBlockScriptCompile = false;
    // Not before now: the teardown above can still run handlers on the old Lua state
    mBlockStopWatchCreation = false;

    mAliasUnit.reenableAllTriggers();
    mTimerUnit.reenableAllTriggers();
    mTriggerUnit.reenableAllTriggers();
    mKeyUnit.reenableAllTriggers();

    // This is where the scripts for the profile get compiled (which confirms
    // that they are valid) and all the Lua code outside of functions gets run:
    getTimerUnit()->compileAll();
    getTriggerUnit()->compileAll();
    getAliasUnit()->compileAll();
    getActionUnit()->compileAll();
    getKeyUnit()->compileAll();
    getScriptUnit()->compileAll(true);
    reportScriptsThatFailedToLoad();

    mResetProfile = false;
    if (adaptiveLayout() != wasAdaptive) {
        emit signal_adaptiveLayoutChanged(adaptiveLayout());
    }

    TEvent event{};
    event.mArgumentList.append(QLatin1String("sysLoadEvent"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);

    // A zero value is how we send a "false" value - which indicates that
    // this is for a reset profile and NOT a freshly loaded one:
    event.mArgumentList.append(QString::number(0));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_BOOLEAN);

    raiseEvent(event);
    qDebug() << "resetProfile() DONE";
}

// The write runs on a pool thread after the caller has been answered, so a target it could not open would
// only be found out there. Opened the way XMLexport opens it; the temporary file is discarded unwritten.
static QString whyAFileCannotBeSavedTo(const QString& fileName)
{
    QSaveFile probe(fileName);
    if (!probe.open(QIODevice::WriteOnly)) {
        return probe.errorString();
    }
    return QString();
}

// Saves profile to disk - does not save items dirty in the editor, however.
// Empty saveFolder/saveName mean the profile's save directory and a timestamped name (given without
// ".xml"). Returns {ok, pathFileName, error}; a failure fills pathFileName too, unless another save is running.
std::tuple<bool, QString, QString> Host::saveProfile(const QString& saveFolder, const QString& saveName, bool syncModules)
{
    QString directory_xml;
    if (saveFolder.isEmpty()) {
        directory_xml = MudletApp::getMudletPath(enums::profileXmlFilesPath, getName());
    } else {
        directory_xml = saveFolder;
    }

    // profileXmlFilesPath already ends in a separator, so appending would double it. QDir joins with one
    // and, unlike normalising, leaves "." and ".." for the kernel to resolve, so XMLexport writes where asked.
    const QDir dir_xml(directory_xml);
    const QString saveBaseName = saveName.isEmpty() ? QDateTime::currentDateTime().toString(qsl("yyyy-MM-dd#HH-mm-ss")) : saveName;
    const QString filename_xml = dir_xml.filePath(saveBaseName + qsl(".xml"));

    if (!mLoadedOk) {
        return {false, filename_xml, qsl("profile was not loaded correctly to begin with")};
    }

    if (mIsProfileLoadingSequence) {
        // If we're inside of profile loading sequence modules might not be loaded yet, thus we can accidentally clear their contents
        return {false, filename_xml, qsl("profile loading is in progress")};
    }

    // dir_xml, not the raw argument, so the directory made is the one written to
    if (!dir_xml.exists()) {
        QDir().mkpath(dir_xml.path());
    }

    if (currentlySavingProfile()) {
        return {false, QString(), qsl("a save is already in progress")};
    }

    if (saveFolder.isEmpty() && saveName.isEmpty()) {
        // This is likely to be the save as the profile is closed
        qDebug().noquote().nospace() << "Host::saveProfile(...) INFO - called with no saveFolder or saveName arguments for profile '" << mHostName
                                     << "' so assuming it is an end of session save and the TCommandLines' histories need saving...";
        emit signal_saveCommandLinesHistory();
    }
    // The event loop flushes profile.ini, so a failed write there only shows up at the next save:
    if (mpProfileIni && mpProfileIni->status() == QSettings::AccessError) {
        qWarning().nospace().noquote()
                << "Host::saveProfile(...) ERROR - the profile's \"profile.ini\" file could not be written, the command lines' history settings and the notepad's window state may be lost.";
    }

    // After the histories: they are not written to this file, so they are saved even when it cannot be
    if (const QString reason = whyAFileCannotBeSavedTo(filename_xml); !reason.isEmpty()) {
        return {false, filename_xml, reason};
    }

    auto writer = std::make_shared<XMLexport>(this);
    writers.insert(qsl("profile"), writer);
    if (!writer->exportHost(filename_xml)) {
        writers.remove(qsl("profile"));
        return {false, filename_xml, tr("the profile is no longer available")};
    }

    // Build the module XML documents and register their writers here, on the main
    // thread, while the live profile data is quiescent: the background task below then
    // only serializes the prepared documents and never touches `writers`,
    // `modulesToWrite` or `mModulesToSync` (doing so from a pool thread was a
    // heap-corrupting data race).
    const bool backupModules = saveName != qsl("autosave");
    const QList<ModuleWriteJob> moduleJobs = prepareModuleSaves(backupModules);

    // Nothing between here and whenFinished() below may pump the event loop: the
    // save is marked as started, but the watcher that retires that mark does not exist
    // yet, so a waitForProfileSave() reached from a pump waits for an end it can never
    // be told about, then lets its caller carry on - into a teardown that destroys the
    // profile the rest of this function goes on to use (#9807).
    mWritingHostAndModules = true;

    // emit signal to notify the UI that the save button should get disabled momentarily
    // this needs to run after `writers` and `mWritingHostAndModules` have been set
    // so that the currentlySavingProfile() check can run properly
    emit profileSaveStarted();

    // Snapshot the pending profile saves on the main thread - see
    // pendingXmlSaves(): the background task must not read `writers`/`saveResults`
    // itself, as the main thread mutates them whenever a save starts or finishes.
    const QList<TBackgroundResult> xmlSaves = pendingXmlSaves();
    // Filled by the task before its future finishes, read only after it has
    auto moduleFailures = std::make_shared<QStringList>();
    // Captures values only, never `this`: no wait for this task is guaranteed, so the
    // Host can be destroyed while it is still queued or running.
    // After the host xml is written
    mModuleWrite = TBackgroundTask::runAfter(xmlSaves, [moduleJobs, moduleFailures]() {
        return Host::writeModuleFiles(moduleJobs, *moduleFailures);
    });
    // Only the names: holding the whole jobs would keep every module's document in
    // memory until this runs, and all it needs is what to retire from `writers`.
    QStringList savedModuleXmlNames;
    savedModuleXmlNames.reserve(moduleJobs.size());
    for (const auto& job : moduleJobs) {
        savedModuleXmlNames << job.xmlFilename;
    }
    mModuleWrite.whenFinished(this, scmProfileSaveWatcherName, [this, savedModuleXmlNames, syncModules, moduleFailures]() {
        for (const auto& failure : std::as_const(*moduleFailures)) {
            postMessage(failure);
        }
        // Finish on the main thread: the module writes are done. Consume
        // mModulesToSync via reloadModules() *before* the xmlSaved() loop below empties
        // `writers` and emits profileSaveFinished(): that signal fires synchronously,
        // and a deferred handler (e.g. a queued package install) could start another
        // save that clears/replaces mModulesToSync, making this save skip the module
        // sync it owes to other profiles.
        if (syncModules) {
            mSyncingModulesAfterSave = true;
            reloadModules();
            mSyncingModulesAfterSave = false;
        }
        mWritingHostAndModules = false;
        // Drop each module writer from `writers`; the last removal emits
        // profileSaveFinished() once the profile writer is gone too.
        for (const auto& xmlFilename : savedModuleXmlNames) {
            xmlSaved(xmlFilename);
        }
        // With no module writers to retire, nothing above can have emitted it,
        // and the profile's writer retired while the flag above was still set
        if (savedModuleXmlNames.isEmpty() && !currentlySavingProfile()) {
            emit profileSaveFinished();
        }
    });
    return {true, filename_xml, QString()};
}

// For callers with nowhere to show a failure, such as the editor's autosave; on a close only the warning outlives
// the console. A save turned away because one is running, or because the profile never loaded, is only logged.
bool Host::saveProfileReportingFailure(const QString& saveName)
{
    auto [ok, filename, error] = saveProfile(QString(), saveName);
    if (ok) {
        return true;
    }
    qWarning().noquote().nospace() << "Host::saveProfileReportingFailure() WARNING - could not save the profile to \"" << filename << "\": " << error;
    if (!filename.isEmpty() && mLoadedOk && !mIsProfileLoadingSequence) {
        //: %1 is the file the profile was being saved to, %2 is the reason it could not be
        postMessage(tr("[ ERROR ] - The profile could not be saved to \"%1\": %2").arg(filename, error));
    }
    return false;
}

// exports without the host settings for some reason
std::tuple<bool, QString, QString> Host::saveProfileAs(const QString& file)
{
    if (currentlySavingProfile()) {
        return {false, QString(), qsl("a save is already in progress")};
    }

    if (const QString reason = whyAFileCannotBeSavedTo(file); !reason.isEmpty()) {
        return {false, file, reason};
    }

    auto writer = std::make_shared<XMLexport>(this);
    writers.insert(qsl("profile"), writer);
    // Registered before the signal so currentlySavingProfile() answers correctly for
    // whatever that reaches, and only emitted for a save this call really makes: the
    // matching profileSaveFinished() only ever comes from xmlSaved().
    emit profileSaveStarted();
    writer->exportProfile(file);
    return {true, file, QString()};
}

void Host::xmlSaved(const QString& xmlName)
{
    if (writers.contains(xmlName)) {
        writers.remove(xmlName);
    }

    // An empty writers list is not the end of the save: the module write runs
    // after the profile's own writer has retired, so announcing a finish here
    // while mWritingHostAndModules is still set tells anything waiting on it -
    // a deferred package install, say - that a save is still running, so it
    // defers again and waits for a signal that has already gone by.
    if (!currentlySavingProfile()) {
        emit profileSaveFinished();
    }
}

bool Host::currentlySavingProfile()
{
    return (mWritingHostAndModules || !writers.empty());
}

void Host::waitForProfileSave(const bool onlyTheSavesOwnEvents)
{
    if (!currentlySavingProfile()) {
        return;
    }

    // Not a nested event loop for pumpingEvents(), whose guards refuse a reset or a close outright: this
    // wait ends on its own, so a close is retried after it and only a reset's second phase waits for it.
    ++mProfileSaveWaitDepth;
    const auto waitDepthGuard = qScopeGuard([this] {
        --mProfileSaveWaitDepth;
    });

    // Only the notification below is on a clock - in wall-clock time, because a cap on
    // event loop passes is no wait at all on a fast machine (#9807) - and only because
    // a save that has written everything and still says it is running cannot be waited
    // out.
    // A script's wait delivers the save's completions itself, and those are already queued once its writes are
    // done, so one still running a moment later never finishes - and nothing repaints while it waits.
    const std::chrono::milliseconds notificationTimeout = onlyTheSavesOwnEvents ? std::chrono::milliseconds(1s) : mProfileSaveNotificationTimeout;
    QElapsedTimer waitedForNotification;
    // A QEventLoop's processEvents() rather than QCoreApplication's only for its "did anything
    // happen" answer - nothing is exec()ed here. No user input either: all it is here to
    // deliver is that notification.
    QEventLoop pump;
    while (currentlySavingProfile()) {
        // Every pass rather than once up front: a save that starts while this is
        // waiting brings background work of its own that nothing has waited for yet.
        // Unbounded, deliberately - how long a write takes is the disk's business.
        waitForAsyncXmlSave();
        if (mModuleWrite.isRunning()) {
            mModuleWrite.waitForFinished();
        }
        if (!currentlySavingProfile()) {
            break;
        }
        if (!waitedForNotification.isValid()) {
            waitedForNotification.start();
        }
        if (onlyTheSavesOwnEvents) {
            // Every write's end reaches the main thread as a posted FutureCallOut to its watcher. Only this
            // save's: an unzipAsync() or another profile's save has a watcher too, and theirs run Lua.
            const auto watchers = findChildren<QObject*>(scmProfileSaveWatcherName, Qt::FindDirectChildrenOnly);
            for (const QPointer<QObject> watcher : watchers) {
                if (watcher) {
                    QCoreApplication::sendPostedEvents(watcher, QEvent::FutureCallOut);
                }
            }
            if (currentlySavingProfile()) {
                QThread::sleep(1ms);
            }
        } else {
            // Sent here, as an event loop pass run from a posted call, such as the close closeMudlet() posts, need
            // not deliver what was posted before that call ran: glib's dispatcher sees nothing new to send
            QCoreApplication::sendPostedEvents(nullptr, QEvent::FutureCallOut);
            if (!currentlySavingProfile()) {
                break;
            }
            if (!pump.processEvents(QEventLoop::ExcludeUserInputEvents)) {
                QThread::sleep(1ms);
            }
        }
        if (currentlySavingProfile() && waitedForNotification.durationElapsed() > notificationTimeout) {
            qWarning().nospace() << "Host::waitForProfileSave() WARNING - the save of \"" << getName() << "\" has not reported itself finished within " << notificationTimeout.count()
                                 << " ms of its writes completing, so giving up on it. State: mWritingHostAndModules=" << mWritingHostAndModules << ", writers pending=" << writers.size()
                                 << ", module write still running=" << mModuleWrite.isRunning() << ".";
            break;
        }
    }
}

void Host::whenProfileSaveEnds(std::function<void()> then)
{
    if (!currentlySavingProfile()) {
        then();
        return;
    }
    mSaveEndContinuations.append(std::move(then));
    if (!mSaveEndWatchdog.isActive()) {
        mSaveWritesEndedAt.reset();
        mSaveEndWatchdog.start();
    }
}

// Taken first: a continuation can start a save and wait for its end in turn
void Host::runSaveEndContinuations()
{
    mSaveEndWatchdog.stop();
    const QList<std::function<void()>> continuations = std::exchange(mSaveEndContinuations, {});
    for (const auto& continuation : continuations) {
        continuation();
    }
}

void Host::checkSaveEndWatchdog()
{
    if (mSaveEndContinuationsHeld) {
        return;
    }
    if (!currentlySavingProfile()) {
        runSaveEndContinuations();
        return;
    }
    const bool writing = mModuleWrite.isRunning() || !std::ranges::all_of(pendingXmlSaves(), &TBackgroundResult::isFinished);
    // How long a write takes is the disk's business, and a save started meanwhile brings writes of its own
    if (writing) {
        mSaveWritesEndedAt.reset();
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (!mSaveWritesEndedAt) {
        mSaveWritesEndedAt = now;
        return;
    }
    if (now - *mSaveWritesEndedAt <= mProfileSaveNotificationTimeout) {
        return;
    }
    qWarning().nospace() << "Host::whenProfileSaveEnds() WARNING - the save of \"" << getName() << "\" has not reported itself finished within " << mProfileSaveNotificationTimeout.count()
                         << " ms of its writes completing, so giving up on it. State: mWritingHostAndModules=" << mWritingHostAndModules << ", writers pending=" << writers.size() << ".";
    runSaveEndContinuations();
}

void Host::setMmpMapLocation(const QString& data)
{
    auto document = QJsonDocument::fromJson(data.toUtf8());
    if (!document.isObject()) {
        return;
    }
    auto json = document.object();
    if (json.isEmpty()) {
        return;
    }

    auto urlValue = json.value(qsl("url"));
    if (urlValue == QJsonValue::Undefined) {
        return;
    }
    auto url = QUrl(urlValue.toString());
    if (!url.isValid()) {
        return;
    }
    if (TMap::mmpMapUrl(urlValue.toString()).isEmpty()) {
        //: Shown in the main console when a game offers its map at an address that is not a web one, such as a file on the player's computer
        postMessage(tr("[ WARN ]  - The game offered a map that is not at a web (http or https) address, so it is not offered for download."));
        return;
    }

    mpMap->setMmpMapLocation(urlValue.toString());
}

QString Host::getMmpMapLocation() const
{
    return mpMap->getMmpMapLocation();
}

void Host::downloadOfferedMapOnce()
{
    static const QString decidedItem = qsl("offeredMapDecided");
    if (!hasConsoleView() || getMmpMapLocation().isEmpty() || mOfferedMapDecided || !readProfileData(decidedItem).isEmpty()) {
        return;
    }
    // Left undecided, for a later offer, rather than have downloadMap() warn of the clash
    if (mpMap->importRunning() || mpMap->mapOperationInProgress() || mpMap->hasActiveTransferProgress()) {
        return;
    }
    if (mpMap->mpRoomDB->isEmpty() && !mpMap->downloadMap()) {
        return;
    }
    mOfferedMapDecided = true;
    if (const auto [saved, error] = writeProfileData(decidedItem, qsl("true")); !saved) {
        qWarning() << "Host::downloadOfferedMapOnce() WARNING - could not record the decision for" << getName() << ":" << error;
    }
}

// error and debug consoles inherit font of the main console
void Host::updateConsolesFont()
{
    if (!hasConsoleView()) {
        qWarning().nospace().noquote() << "Host::updateConsolesFont() WARNING - no TMainConsole to deal with font related operations.";
        return;
    }

    consoleFrontend()->refreshView();

    TEvent event{};
    event.mArgumentList.append(qsl("sysSettingChanged"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(qsl("main window font"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(consoleFrontend()->displayFont().family());
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(QString::number(consoleFrontend()->displayFont().pointSize()));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    raiseEvent(event);

    emit signal_consoleFontChanged(consoleFrontend()->displayFont());
    reportDisplayFontChangeToEditor();
}

void Host::reportDisplayFontChangeToEditor()
{
    if (mEditorFontFollowsDisplay) {
        raiseEditorFontChange();
    }
}

// Shaped as the "main window font" one above
void Host::raiseEditorFontChange()
{
    if (mEditorFontReportHeld) {
        mEditorFontReportPending = true;
        return;
    }

    // As in raiseSettingChangedEvent(): a value read from the profile's own file is not a change
    if (!TAppFrontend::hasView() || hasConsoleView()) {
        const QFont font = getEditorFont();
        TEvent event{};
        event.mArgumentList.append(qsl("sysSettingChanged"));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        event.mArgumentList.append(qsl("editor font"));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        event.mArgumentList.append(font.family());
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        event.mArgumentList.append(QString::number(font.pointSize()));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
        raiseEvent(event);
    }

    // Read afresh: a handler of the event may have changed it again
    const QFont reported = getEditorFont();
    mEditorFontReported = TFontAttributes(reported);
    emit signal_editorFontChanged(reported);
}

Host::EditorFontReportHold::EditorFontReportHold(Host* pHost)
{
    if (pHost && !pHost->mEditorFontReportHeld) {
        mpHost = pHost;
        mpHost->mEditorFontReportHeld = true;
    }
}

Host::EditorFontReportHold::~EditorFontReportHold()
{
    release();
}

void Host::EditorFontReportHold::release()
{
    if (!mpHost) {
        return;
    }
    Host* pHost = std::exchange(mpHost, nullptr);
    pHost->mEditorFontReportHeld = false;
    if (std::exchange(pHost->mEditorFontReportPending, false)) {
        pHost->raiseEditorFontChange();
    }
}

// a little message to make the player feel special for helping us find bugs
void Host::thankForUsingPTB()
{
    const QStringList happyIcons{"😀", "😃", "😄", "😁", "🙂", "🙃", "🤩", "🎉", "🚀", "🤟", "✌️", "👊"};
    const auto randomIcon = happyIcons.at(QRandomGenerator::global()->bounded(happyIcons.size()));
    postMessage(tr(R"([  OK  ]  - %1 Thanks a lot for using the Public Test Build!)", "%1 will be a random happy emoji").arg(randomIcon));
    postMessage(tr(R"([  OK  ]  - %1 Help us make Mudlet better by reporting any problems.)", "%1 will be a random happy emoji").arg(randomIcon));
}

void Host::setMediaLocationGMCP(const QString& mediaUrl)
{
    const QUrl url = QUrl(mediaUrl);

    if (!url.isValid()) {
        return;
    }

    mMediaLocationGMCP = mediaUrl;
}

QString Host::mediaLocationGMCP() const
{
    return mMediaLocationGMCP;
}

void Host::setMediaLocationMSP(const QString& mediaUrl)
{
    const QUrl url = QUrl(mediaUrl);

    if (!url.isValid()) {
        return;
    }

    mMediaLocationMSP = mediaUrl;
}

QString Host::mediaLocationMSP() const
{
    return mMediaLocationMSP;
}

// Completely specifies the font for use in the main console and elsewhere:
std::pair<bool, QString> Host::setDisplayFont(const QFont& font, const DisplayFontChange change)
{
    const QFontMetrics metrics(font);
    if (metrics.averageCharWidth() == 0) {
        return {false, qsl("specified font is invalid (its letters have 0 width)")};
    }

    // Only an explicit new choice of family retires the stand-in, never a size or
    // antialiasing tweak. The family cannot decide that for itself: while the
    // stand-in is up the family on show IS the stand-in, so a user picking that
    // very family and the preferences re-sending it because only the size or the
    // antialiasing changed look exactly alike.
    if (change == DisplayFontChange::UserChoice) {
        mMissingDisplayFontFamily.clear();
    }

    if (hasConsoleView()) {
        if (consoleFrontend()->displayFont() != font) {
            consoleFrontend()->setFont(font);

            updateConsolesFont();
        }
        return {true, QString()};
    }

    qDebug().noquote().nospace() << "Host::setDisplayFont(...) INFO - No TMainConsole to set font for - faking it";

    // Not displayFontWithNoView(), which would add the bundled fonts before anything draws in them
    const TFontAttributes before(mTempDisplayFont.value_or(TFontAttributes(!mNoAntiAlias).makeFont()));
    mTempDisplayFontAttributes = TFontAttributes(font);
    mTempDisplayFont = mTempDisplayFontAttributes.value().makeFont();
    if (TFontAttributes(mTempDisplayFont.value()) != before) {
        emit signal_consoleFontChanged(mTempDisplayFont.value());
        layOutMainAreaWithNoView(MainAreaChange::font);
    }

    return {true, QString()};
}

void Host::setDisplayFontFromString(const QString& fontData)
{
    QFont font;
    // A description fromString() will not read leaves the font as constructed, which
    // is the application's proportional UI font rather than a record of what the
    // profile asked for. It rejects one that names no family, so that is covered too.
    if (!font.fromString(fontData)) {
        qWarning().nospace().noquote() << "Host::setDisplayFontFromString(...) WARNING - \"" << fontData << "\" is not a font description, so the font in use is kept.";
        return;
    }
    // A save, older or hand-edited, can hold a size past the limit, where Qt drops the family
    if (font.pointSize() > scmMaxFontSize || font.pixelSize() > scmMaxFontSize) {
        const QFont current = getDisplayFont();
        // A font in use given in pixels has no point size, so take the one Qt shows it at
        const int currentSize = current.pointSize() > 0 ? current.pointSize() : QFontInfo(current).pointSize();
        const int size = currentSize > 0 ? std::min(currentSize, scmMaxFontSize) : TFontAttributes().mPointSize;
        qWarning().nospace().noquote() << "Host::setDisplayFontFromString(...) WARNING - \"" << fontData << "\" is larger than " << scmMaxFontSize << (font.pointSize() > 0 ? "pt" : "px")
                                       << ", so its family is kept at a size of " << size << "pt.";
        font.setPointSize(size);
    }

    // <mDisplayFont> is written only by a profile's own save, and so reaches here
    // twice: reading that save, before the one-shot check that stands a default in
    // for a missing font, and again if such a save is installed as a package, which
    // can be long after it. The second is a choice of family rather than an
    // adjustment, so it retires the stand-in and becomes what gets saved. A family
    // that is not installed retires nothing though - the check does not run a second
    // time, so nothing would notice this one is missing too and the family the
    // profile asked for would be forgotten in favour of one nobody has.
    const auto resolved = resolveFontFamily(font.family());
    const auto change = resolved.available ? DisplayFontChange::UserChoice : DisplayFontChange::Adjustment;
    if (const auto [applied, error] = setDisplayFont(font, change); !applied) {
        qWarning().nospace().noquote() << "Host::setDisplayFontFromString(...) WARNING - \"" << fontData << "\" was refused: " << error;
    }
}

void Host::setDisplayFontSize(int size)
{
    if (hasConsoleView()) {
        if (consoleFrontend()->displayFont().pointSize() != size) {
            consoleFrontend()->setFontSize(size);
            updateConsolesFont();
        }

        return;
    }

    qDebug().noquote().nospace() << "Host::setDisplayFontSize(...) INFO - No TMainConsole to set font for - faking it";
    if (!mTempDisplayFontAttributes.has_value()) {
        mTempDisplayFontAttributes = TFontAttributes(!mNoAntiAlias);
    }

    // Not displayFontWithNoView(), which would add the bundled fonts before anything draws in them
    const TFontAttributes before(mTempDisplayFont.value_or(TFontAttributes(!mNoAntiAlias).makeFont()));
    mTempDisplayFontAttributes.value().mPointSize = size;
    mTempDisplayFont = mTempDisplayFontAttributes.value().makeFont();
    if (TFontAttributes(mTempDisplayFont.value()) != before) {
        emit signal_consoleFontChanged(mTempDisplayFont.value());
        layOutMainAreaWithNoView(MainAreaChange::font);
    }
}

// Helper function to create a QFont with proper antialiasing settings
// This ensures fonts created from a name string inherit the host's antialiasing preference
QFont Host::createFontWithSettings(const QString& fontName, int pointSize) const
{
    TFontAttributes attrs(fontsAntiAlias());
    attrs.mName = fontName;
    attrs.mPointSize = pointSize;
    return attrs.makeFont();
}

// Helper function to parse font names that may include style information
// Returns a pair of (base family name, weight) for backward compatibility with static fonts
// Examples: "EB Garamond SemiBold" -> ("EB Garamond", QFont::DemiBold)
//           "Arial Bold" -> ("Arial", QFont::Bold)
std::pair<QString, QFont::Weight> Host::parseFontNameAndStyle(const QString& fontName) const
{
    // Map of style keywords to QFont::Weight values
    static const QMap<QString, QFont::Weight> styleWeightMap = {{qsl("thin"), QFont::Thin},
                                                                {qsl("extralight"), QFont::ExtraLight},
                                                                {qsl("ultralight"), QFont::ExtraLight},
                                                                {qsl("light"), QFont::Light},
                                                                {qsl("normal"), QFont::Normal},
                                                                {qsl("regular"), QFont::Normal},
                                                                {qsl("medium"), QFont::Medium},
                                                                {qsl("demibold"), QFont::DemiBold},
                                                                {qsl("semibold"), QFont::DemiBold},
                                                                {qsl("bold"), QFont::Bold},
                                                                {qsl("extrabold"), QFont::ExtraBold},
                                                                {qsl("ultrabold"), QFont::ExtraBold},
                                                                {qsl("black"), QFont::Black},
                                                                {qsl("heavy"), QFont::Black}};

    // Try each possible split point from the end of the font name
    const QStringList words = fontName.split(' ', Qt::SkipEmptyParts);

    if (words.size() < 2) {
        return {fontName, QFont::Normal};
    }

    // Try matching the last word(s) as a style
    for (int i = words.size() - 1; i > 0; --i) {
        QString possibleStyle = words.mid(i).join(' ').toLower();

        if (styleWeightMap.contains(possibleStyle)) {
            QString baseName = words.mid(0, i).join(' ');
            return {baseName, styleWeightMap.value(possibleStyle)};
        }
    }

    return {fontName, QFont::Normal};
}

// setFamilies() rather than QFont(name), which reads the name as a comma separated,
// quoted list: "No Such Font," or "'" then names no family at all and gets the
// default font, which is not the stand-in platformResolvesFontFamily() compares against
static QString familyDrawnFor(const QString& name)
{
    QFont font;
    font.setFamilies({name});
    return QFontInfo(font).family();
}

// Whether the platform makes a font of the name itself: the font database lists only installed families,
// but fontconfig resolves "Helvetica", "Times" or "monospace" and Windows has a substitution table. Qt
// answers a meaningless name with one fixed stand-in, so landing elsewhere means recognised; an alias
// resolving to that stand-in ("sans-serif" on most GNU/Linux) can't be told apart and counts as missing.
static bool platformResolvesFontFamily(const QString& requested)
{
    if (requested.isEmpty()) {
        return false;
    }

    // A UUID so that no machine can have a font by that name and make every unknown family look resolved
    static const QString unrecognisedName = QUuid::createUuid().toString();
    static const QString unrecognisedFamily = familyDrawnFor(unrecognisedName);

    static const bool nameResolutionIsReadable = []() {
        if (unrecognisedFamily.compare(unrecognisedName, Qt::CaseInsensitive) == 0) {
            qWarning().nospace().noquote() << "Host: this platform hands an unrecognised font family name back unchanged instead of naming the family it drew "
                                              "in its place, so a name it resolves for itself cannot be told from a font nobody has - every name the font "
                                              "database does not list will be reported as missing.";
            return false;
        }

        return true;
    }();

    if (!nameResolutionIsReadable) {
        return false;
    }

    return familyDrawnFor(requested) != unrecognisedFamily;
}

// The font database's spelling, not the typed one: getFont() reports it and the Geyser wrappers remember it
static QString installedFamily(const QStringList& availableFonts, const QString& name)
{
    for (const QString& family : availableFonts) {
        if (family.compare(name, Qt::CaseInsensitive) == 0) {
            return family;
        }
    }

    return QString();
}

Host::FontFamilyResolution Host::resolveFontFamily(const QString& requested) const
{
    const QStringList availableFonts = FontManager::availableFonts();

    if (const QString installed = installedFamily(availableFonts, requested); !installed.isEmpty()) {
        return {installed, QFont::Normal, true};
    }

    const auto [baseName, weight] = parseFontNameAndStyle(requested);
    const bool carriesAStyleSuffix = baseName != requested;

    if (carriesAStyleSuffix) {
        if (const QString installed = installedFamily(availableFonts, baseName); !installed.isEmpty()) {
            return {installed, weight, true};
        }
    }

    // Keep the requested name, not what it resolves to: the name is saved, and pinning this machine's
    // idea of "Helvetica" would carry it to every machine the profile is opened on
    if (platformResolvesFontFamily(requested)) {
        return {requested, QFont::Normal, true};
    }

    if (carriesAStyleSuffix && platformResolvesFontFamily(baseName)) {
        return {baseName, weight, true};
    }

    return {requested, QFont::Normal, false};
}

bool Host::substituteMissingDisplayFont()
{
    const QFont current = getDisplayFont();
    const QString requestedFamily = current.family();
    const auto resolved = resolveFontFamily(requestedFamily);

    if (resolved.available && resolved.family.compare(requestedFamily, Qt::CaseInsensitive) == 0) {
        return false;
    }

    QFont font = current;
    if (resolved.available) {
        font.setFamily(resolved.family);
        font.setWeight(resolved.weight);
        setDisplayFont(font);
        return true;
    }

    // Nothing stands in for the bundled default itself: on an installation where
    // it failed to register there is no better font to move the profile to, and
    // "missing, using itself instead" would only mislead
    if (requestedFamily.compare(scmDefaultFontFamily, Qt::CaseInsensitive) == 0) {
        qWarning().nospace().noquote() << "Host::substituteMissingDisplayFont() WARNING - the bundled default font \"" << scmDefaultFontFamily
                                       << "\" is not registered, so nothing can stand in for it.";
        return false;
    }

    font.setFamily(scmDefaultFontFamily);
    setDisplayFont(font);
    // Only this branch remembers anything: a "Family Style" name resolves to a
    // base family that IS installed, so saving that name is no loss.
    mMissingDisplayFontFamily = requestedFamily;
    // Lost anew, so an unusable copy coming back is news again
    mRefusedDisplayFontFamily.clear();

    qWarning().nospace().noquote() << "Host::substituteMissingDisplayFont() WARNING - the font \"" << requestedFamily << "\" this profile asks for is not installed, using \"" << scmDefaultFontFamily
                                   << "\" instead.";
    //: %1 is the font family the profile asked for, %2 is the font Mudlet ships with and is using instead
    postMessage(tr("[ WARN ]  - The font \"%1\" that this profile uses is not installed on this computer, so "
                   "the default \"%2\" is being used instead. Install that font, or pick another one in the "
                   "preferences, to stop this message.")
                        .arg(requestedFamily, scmDefaultFontFamily));
    return true;
}

qint64 Host::assemblePath()
{
    qint64 totalWeight = 0;
    QStringList pathList;
    for (const int i : std::as_const(mpMap->mPathList)) {
        const QString n = QString::number(i);
        pathList.append(n);
    }
    QStringList directionList = mpMap->mDirList;
    QStringList weightList;
    for (const int stepWeight : std::as_const(mpMap->mWeightList)) {
        totalWeight += stepWeight;
        const QString n = QString::number(stepWeight);
        weightList.append(n);
    }
    QString tableName = qsl("speedWalkPath");
    mLuaInterpreter.set_lua_table(tableName, pathList);
    tableName = qsl("speedWalkDir");
    mLuaInterpreter.set_lua_table(tableName, directionList);
    tableName = qsl("speedWalkWeight");
    mLuaInterpreter.set_lua_table(tableName, weightList);
    return totalWeight;
}

bool Host::checkForMappingScript()
{
    // the mapper script reminder is only shown once
    // because it is too difficult and error prone (->proper script sequence)
    // to disable this message
    const bool ret = (mLuaInterpreter.check_for_mappingscript() || mHaveMapperScript);
    mHaveMapperScript = true;
    return ret;
}

void Host::check_for_mappingscript()
{
    if (!checkForMappingScript()) {
        emit signal_showMapperScriptReminder();
    }
}

bool Host::checkForCustomSpeedwalk()
{
    const bool ret = mLuaInterpreter.check_for_custom_speedwalk();
    return ret;
}

void Host::startSpeedWalk()
{
    assemblePath();
    const QString f = qsl("doSpeedWalk");
    const QString n = QString();
    mLuaInterpreter.call(f, n);
}

void Host::startSpeedWalk(int sourceRoom, int targetRoom)
{
    const QString sourceName = qsl("speedWalkFrom");
    mLuaInterpreter.set_lua_integer(sourceName, sourceRoom);
    const QString targetName = qsl("speedWalkTo");
    mLuaInterpreter.set_lua_integer(targetName, targetRoom);
    const QString f = qsl("doSpeedWalk");
    const QString n = QString();
    mLuaInterpreter.call(f, n);
}

void Host::updateDisplayDimensions()
{
    mTelnet.checkNAWS();
}

void Host::stopAllTriggers()
{
    mEmergencyStop = true;
    mTriggerUnit.stopAllTriggers();
    mAliasUnit.stopAllTriggers();
    mTimerUnit.stopAllTriggers();
    mKeyUnit.stopAllTriggers();
    // Closing stops everything too, as the windows that would show it are being let go
    if (!mIsClosingDown) {
        emit signal_emergencyStopChanged(true);
        //: Announced to screen readers when the emergency stop is switched on, halting all triggers, aliases, timers and keys
        announceEmergencyStop(tr("Emergency stop engaged."));
    }
}

void Host::reenableAllTriggers()
{
    mEmergencyStop = false;
    mTriggerUnit.reenableAllTriggers();
    mAliasUnit.reenableAllTriggers();
    mTimerUnit.reenableAllTriggers();
    mKeyUnit.reenableAllTriggers();
    emit signal_emergencyStopChanged(false);
    //: Announced to screen readers when the emergency stop is switched off, letting triggers, aliases, timers and keys run again
    announceEmergencyStop(tr("Emergency stop disengaged."));
}

void Host::announceEmergencyStop(const QString& text)
{
    const QString processing = qsl("importantmostrecent");
    TAppFrontend::instance()->announce(text, processing, true);
    emit signal_announcementRequested(text, processing);
}

QPair<QString, QString> Host::getSearchEngine()
{
    if (mSearchEngineData.contains(mSearchEngineName)) {
        return qMakePair(mSearchEngineName, mSearchEngineData.value(mSearchEngineName));
    }
    return qMakePair(qsl("Google"), mSearchEngineData.value(qsl("Google")));
}

// cmd is UTF-16BE encoded here, but will be transcoded to Server's one by
// cTelnet::sendData(...) call:
void Host::send(QString cmd, bool wantPrint, bool dontExpandAliases)
{
    // Record that the player (or a script acting for them) has interacted this connection; a later
    // unsolicited GMCP Char.Login.URL may then auto-open the browser (see GMCPAuthenticator).
    mUserSentInputThisConnection = true;

    // Determine if we should print the command based on the echo mode
    bool shouldPrint = false;
    switch (mCommandEchoMode) {
    case CommandEchoMode::Never:
        shouldPrint = false;
        break;
    case CommandEchoMode::Always:
        shouldPrint = true;
        break;
    case CommandEchoMode::ScriptControl:
        shouldPrint = wantPrint;
        break;
    }

    if (shouldPrint && !mIsRemoteEchoingActive) {
        if (!cmd.isEmpty() || !mUSE_IRE_DRIVER_BUGFIX || mUSE_FORCE_LF_AFTER_PROMPT) {
            // used to print the terminal <LF> that terminates a telnet command
            // this is important to get the cursor position right
            const TConsoleModel::CommandEcho echo = mpMainConsoleModel->printCommand(cmd);
            consoleFrontend()->showCommandEcho(echo);
        }

        consoleFrontend()->requestRepaintAfterCommand();
    }

    QStringList commandList;

    if (!mCommandSeparator.isEmpty()) {
        commandList = cmd.split(QString(mCommandSeparator), Qt::SkipEmptyParts);
    } else if (!cmd.isEmpty()) {
        // don't split command if the command separator is blank
        commandList << cmd;
    }

    // allow sending blank commands
    if (commandList.empty()) {
        QString payload(QChar::LineFeed);
        mTelnet.sendData(payload, true, true);
        return;
    }

    for (QString& command : commandList) {
        if (command.isEmpty()) {
            continue;
        }
        command.remove(QChar::LineFeed);
        if (dontExpandAliases) {
            mTelnet.sendData(command, true, true);
            continue;
        }

        if (!mAliasUnit.processDataStream(command)) {
            mTelnet.sendData(command, true, true);
        }
    }
}

QPair<int, QString> Host::createStopWatch(const QString& name)
{
    if (mBlockStopWatchCreation) {
        // Not before the saved ones are loaded, nor while a reset is still tearing the profile down
        return qMakePair(0, qsl("unable to create a stopwatch at this time"));
    }

    if (!mStopWatchMap.empty() && !name.isEmpty()) {
        for (auto it = mStopWatchMap.cbegin(); it != mStopWatchMap.cend(); ++it) {
            if (it->second->name() == name) {
                return qMakePair(0, qsl("stopwatch with id %1 called '%2' already exists").arg(QString::number(it->first), name));
            }
        }
    }
    // Ids go to the lowest free one, so while they run 1..n without a gap that is n + 1
    int newWatchId = 1;
    if (!mStopWatchMap.empty() && mStopWatchMap.cbegin()->first == 1 && mStopWatchMap.crbegin()->first == static_cast<int>(mStopWatchMap.size())) {
        newWatchId = static_cast<int>(mStopWatchMap.size()) + 1;
    } else {
        for (const auto& [watchId, pWatch] : mStopWatchMap) {
            if (watchId > newWatchId) {
                break;
            }
            if (watchId == newWatchId) {
                ++newWatchId;
            }
        }
    }

    auto pStopWatch = std::make_unique<stopWatch>();
    if (!name.isEmpty()) {
        pStopWatch->setName(name);
    }

    mStopWatchMap[newWatchId] = std::move(pStopWatch);
    return qMakePair(newWatchId, QString());
}

bool Host::destroyStopWatch(const int id)
{
    auto it = mStopWatchMap.find(id);
    if (it == mStopWatchMap.end()) {
        return false;
    }

    mStopWatchMap.erase(it);
    return true;
}

bool Host::adjustStopWatch(const int id, const qint64 milliSeconds)
{
    auto pStopWatch = getStopWatch(id);
    if (pStopWatch) {
        pStopWatch->adjustMilliSeconds(milliSeconds);
        return true;
    }

    return false;
}

// Find the first (lowest ID) stopwatch with the given name and return its id,
// returns 0 (not a valid id) if the name is not found. It WILL return the first
// unnamed one if a blank string is given:
int Host::findStopWatchId(const QString& name) const
{
    // Scan through existing names, in ascending id order (std::map is sorted)
    for (auto it = mStopWatchMap.cbegin(); it != mStopWatchMap.cend(); ++it) {
        if (it->second->name() == name) {
            return it->first;
        }
    }
    return 0;
}

QPair<bool, double> Host::getStopWatchTime(const int id) const
{
    auto pStopWatch = getStopWatch(id);
    if (pStopWatch) {
        return qMakePair(true, pStopWatch->getElapsedMilliSeconds() / 1000.0);
    }
    return qMakePair(false, 0.0);
}

QPair<bool, QString> Host::getBrokenDownStopWatchTime(const int id) const
{
    auto pStopWatch = getStopWatch(id);
    if (pStopWatch) {
        return qMakePair(true, pStopWatch->getElapsedDayTimeString());
    }
    return qMakePair(false, qsl("stopwatch with id %1 not found").arg(id));
}

QPair<bool, QString> Host::startStopWatch(const QString& name)
{
    auto watchId = findStopWatchId(name);
    if (!watchId) {
        if (name.isEmpty()) {
            return qMakePair(false, QLatin1String("no unnamed stopwatches found"));
        }
        return qMakePair(false, qsl("stopwatch with name '%1' not found").arg(name));
    }

    auto pStopWatch = getStopWatch(watchId);
    if (Q_LIKELY(pStopWatch)) {
        if (pStopWatch->start()) {
            return qMakePair(true, QString());
        }

        return qMakePair(false, qsl("stopwatch with name '%1' (id:%2) was already running").arg(name, QString::number(watchId)));
    }

    // This should, indeed, be:
    Q_UNREACHABLE();
    return qMakePair(false, qsl("stopwatch with name '%1' (id:%2) not found").arg(name, QString::number(watchId)));
}

QPair<bool, QString> Host::startStopWatch(int id)
{
    auto pStopWatch = getStopWatch(id);
    if (pStopWatch) {
        if (pStopWatch->start()) {
            return qMakePair(true, QString());
        }

        return qMakePair(false, qsl("stopwatch with id %1 was already running").arg(id));
    }

    return qMakePair(false, qsl("stopwatch with id %1 not found").arg(id));
}

QPair<bool, QString> Host::stopStopWatch(const QString& name)
{
    auto watchId = findStopWatchId(name);
    if (!watchId) {
        if (name.isEmpty()) {
            return qMakePair(false, QLatin1String("no unnamed stopwatches found"));
        }
        return qMakePair(false, qsl("stopwatch with name '%1' not found").arg(name));
    }

    auto pStopWatch = getStopWatch(watchId);
    if (Q_LIKELY(pStopWatch)) {
        if (pStopWatch->stop()) {
            return qMakePair(true, QString());
        }

        return qMakePair(false, qsl("stopwatch with name '%1' (id:%2) was already stopped").arg(name, QString::number(watchId)));
    }

    // This should, indeed, be:
    Q_UNREACHABLE();
    return qMakePair(false, qsl("stopwatch with name '%1' (id:%2) not found").arg(name, QString::number(watchId)));
}

QPair<bool, QString> Host::stopStopWatch(const int id)
{
    auto pStopWatch = getStopWatch(id);
    if (pStopWatch) {
        if (pStopWatch->stop()) {
            return qMakePair(true, QString());
        }

        return qMakePair(false, qsl("stopwatch with id %1 was already stopped").arg(id));
    }

    return qMakePair(false, qsl("stopwatch with id %1 not found").arg(id));
}

QPair<bool, QString> Host::resetStopWatch(const QString& name)
{
    auto watchId = findStopWatchId(name);
    if (!watchId) {
        if (name.isEmpty()) {
            return qMakePair(false, QLatin1String("no unnamed stopwatches found"));
        }
        return qMakePair(false, qsl("stopwatch with name '%1' not found").arg(name));
    }

    auto pStopWatch = getStopWatch(watchId);
    if (Q_LIKELY(pStopWatch)) {
        if (pStopWatch->reset()) {
            return qMakePair(true, QString());
        }

        if (name.isEmpty()) {
            return qMakePair(false, qsl("the first unnamed stopwatch (id:%1) was already reset").arg(watchId));
        }
        return qMakePair(false, qsl("stopwatch with name '%1' (id:%2) was already reset").arg(name, QString::number(watchId)));
    }

    // This should, indeed, be:
    Q_UNREACHABLE();
    return qMakePair(false, qsl("stopwatch with name '%1' (id:%2) not found").arg(name, QString::number(watchId)));
}

QPair<bool, QString> Host::resetStopWatch(const int id)
{
    auto pStopWatch = getStopWatch(id);
    if (pStopWatch) {
        if (pStopWatch->reset()) {
            return qMakePair(true, QString());
        }

        return qMakePair(false, qsl("stopwatch with id %1 was already reset").arg(id));
    }

    return qMakePair(false, qsl("stopwatch with id %1 not found").arg(id));
}

// Used when emulating past behavior for startStopWatch - there is only one
// which takes a numeric argument as that is what old scripts will be using and
// not a text name:
QPair<bool, QString> Host::resetAndRestartStopWatch(const int id)
{
    auto pStopWatch = getStopWatch(id);
    if (pStopWatch) {
        pStopWatch->stop();
        pStopWatch->reset();
        pStopWatch->start();
        return qMakePair(true, QString());
    }

    return qMakePair(false, qsl("stopwatch with id %1 not found").arg(id));
}

bool Host::makeStopWatchPersistent(const int id, const bool state)
{
    auto pStopWatch = getStopWatch(id);
    if (pStopWatch) {
        pStopWatch->setPersistent(state);
        return true;
    }

    return false;
}

QPair<bool, QString> Host::setStopWatchName(const int id, const QString& newName)
{
    stopWatch* pStopWatch = nullptr;
    if (!newName.isEmpty()) {
        // Scan through existing names
        for (auto it = mStopWatchMap.cbegin(); it != mStopWatchMap.cend(); ++it) {
            if (it->second->name() == newName) {
                if (it->first != id) {
                    return qMakePair(false, qsl("the name '%1' is already in use for another stopwatch (id:%2)").arg(newName, QString::number(it->first)));
                }
                // Trivial case - the stopwatch is already called by the NEW name:
                return qMakePair(true, QString());
            }
        }
    }

    pStopWatch = getStopWatch(id);
    if (pStopWatch) {
        // Okay found the one we want:
        pStopWatch->setName(newName);
        return qMakePair(true, QString());
    }

    return qMakePair(false, qsl("stopwatch with id %1 not found").arg(id));
}

QPair<bool, QString> Host::setStopWatchName(const QString& currentName, const QString& newName)
{
    stopWatch* pStopWatch = nullptr;
    int id = 0;
    // Although it would be quicker code to return immediately if we detect the
    // newName is in use the run-time error about it being used will mask a
    // failure to find the current one (perhaps because it has already been set
    // to the new value) - so don't moan about that until we have (or have not)
    // found the current name:
    bool isAlreadyUsed = false;
    int alreadyUsedId = 0;
    // we are looking BOTH for the current name and checking that any other
    // ones WITH names do not match the new name (std::map is sorted by key):
    for (auto it = mStopWatchMap.cbegin(); it != mStopWatchMap.cend(); ++it) {
        const int currentId = it->first;
        stopWatch* pCurrentStopWatch = it->second.get();
        // This will also pick up the FIRST (lowest id) currently unnamed
        // stopwatch:
        if (!id && pCurrentStopWatch->name() == currentName) {
            pStopWatch = pCurrentStopWatch;
            id = currentId;
        }
        // As zero is never used as an Id it okay to use it here before it
        // is set to the value of the wanted entry:
        if (!newName.isEmpty() && currentId != id && pCurrentStopWatch->name() == newName) {
            isAlreadyUsed = true;
            alreadyUsedId = currentId;
        }
    }

    // if pStopWatch is nullptr then the currentName was not found:
    if (!pStopWatch) {
        if (currentName.isEmpty()) {
            return qMakePair(false, QLatin1String("no unnamed stopwatches found"));
        }
        return qMakePair(false, qsl("stopwatch with name '%1' not found").arg(currentName));
    }

    if (isAlreadyUsed) {
        return qMakePair(false, qsl("the name '%1' is already in use for another stopwatch (id:%2)").arg(newName, QString::number(alreadyUsedId)));
    }

    if (currentName == newName) {
        // Trivial case that always succeeds
        return qMakePair(true, QString());
    }

    pStopWatch->setName(newName);
    return qMakePair(true, QString());
}

QList<int> Host::getStopWatchIds() const
{
    QList<int> ids;
    ids.reserve(static_cast<int>(mStopWatchMap.size()));
    for (auto it = mStopWatchMap.cbegin(); it != mStopWatchMap.cend(); ++it) {
        ids.append(it->first);
    }
    return ids;
}

TConsoleFrontend* Host::consoleFrontend() const
{
    return mpConsole.isNull() ? mpNullConsoleFrontend.get() : mpConsoleFrontend;
}

bool Host::hasConsoleView() const
{
    return !mpConsole.isNull();
}

bool Host::mapOpen() const
{
    return mpMap && (mapViewFrontend() || (!hasConsoleView() && mpNullConsoleFrontend->mAppMapOpened));
}

TMapViewFrontend* Host::mapViewFrontend() const
{
    if (!hasConsoleView()) {
        if (TMapViewFrontend* pView = mpNullConsoleFrontend->mapView()) {
            return pView;
        }
    }
    return mpMap->mapViewFrontend();
}

void Host::setF3SearchEnabled(const bool enabled)
{
    mF3SearchEnabled = enabled;
    consoleFrontend()->setF3SearchEnabled(enabled);
}

void Host::deselectMainConsole()
{
    mpMainConsoleModel->deselect();
}

bool Host::selectMainConsoleSection(int from, int length)
{
    return mpMainConsoleModel->selectSection(from, length);
}

void Host::setMainConsoleFgColor(const QColor& color)
{
    if (mpMainConsoleModel->setSelectionFgColor(color)) {
        consoleFrontend()->markSelectionDirty();
    }
}

void Host::setMainConsoleBgColor(const QColor& color)
{
    if (mpMainConsoleModel->setSelectionBgColor(color)) {
        consoleFrontend()->markSelectionDirty();
    }
}

void Host::resetMainConsoleFormat()
{
    mpMainConsoleModel->resetFormat();
}

static bool namesMainConsole(const QString& name)
{
    return name.isEmpty() || name == QLatin1String("main");
}

TConsoleModel* Host::consoleModelNamed(const QString& name) const
{
    if (namesMainConsole(name)) {
        return mpMainConsoleModel.get();
    }
    return mWindowRegistry.subConsoleModel(name);
}

void Host::markSelectionDirty(TConsoleModel& model)
{
    emit model.mNotifier.linesChanged(std::min(model.P_begin.y(), model.P_end.y()), std::max(model.P_begin.y(), model.P_end.y()));
}

bool Host::setWindowFgColor(const QString& name, const QColor& color)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return false;
    }
    if (pModel->setSelectionFgColor(color)) {
        markSelectionDirty(*pModel);
    }
    return true;
}

bool Host::setWindowBgColor(const QString& name, const QColor& color)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return false;
    }
    if (pModel->setSelectionBgColor(color)) {
        markSelectionDirty(*pModel);
    }
    return true;
}

bool Host::setWindowDisplayAttributes(const QString& name, const TChar::AttributeFlags attributes, const bool enabled)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return false;
    }
    if (pModel->setSelectionDisplayAttributes(attributes, enabled)) {
        markSelectionDirty(*pModel);
    }
    return true;
}

std::optional<bool> Host::getWindowTimeStamps(const QString& name)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return {};
    }
    return {pModel->mShowTimeStamps};
}

// The "autotimestamp" sentinel file makes the profile load with the main
// console's timestamps on.
static void saveMainConsoleTimeStamps(const QString& hostName, const bool shown)
{
    const auto filePath = MudletApp::getMudletPath(enums::profileDataItemPath, hostName, qsl("autotimestamp"));
    if (!shown) {
        if (QFile::remove(filePath)) {
            TAppFrontend::instance()->configWritten();
        }
        return;
    }
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        qWarning() << "Host: failed to open autotimestamp file for writing:" << file.errorString();
        return;
    }
    if (!file.commit()) {
        qWarning() << "Host: error saving timestamp state:" << file.errorString();
        return;
    }
    TAppFrontend::instance()->configWritten();
}

std::optional<bool> Host::setWindowTimeStamps(const QString& name, const bool shown)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return {};
    }
    const bool wasShown = pModel->mShowTimeStamps;
    if (wasShown != shown) {
        pModel->mShowTimeStamps = shown;
        if (pModel == mpMainConsoleModel.get()) {
            saveMainConsoleTimeStamps(mHostName, shown);
        }
        emit pModel->mNotifier.timeStampsToggled();
    }
    return {wasShown};
}

bool Host::copyToClipboard(const QString& name)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return false;
    }
    pModel->buffer.copyInto(pModel->P_begin, pModel->P_end, *mpClipboard);
    return true;
}

bool Host::cutToClipboard(const QString& name)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return false;
    }
    pModel->buffer.cutInto(pModel->P_begin, pModel->P_end, *mpClipboard);
    markSelectionDirty(*pModel);
    return true;
}

namespace {
// paste() and appendBuffer() reach --mirror the way the console's other writes do
void writeClipboardInto(TConsoleModel& model, const TBuffer& clipboard, const bool inPlace)
{
    TConsoleModel::MirrorMark mirrorMark;
    if (model.mTriggerEngineMode) {
        mirrorMark = inPlace ? model.markTriggerWriteForMirror(model.mUserCursor) : model.markTriggerAppendForMirror();
    }
    if (inPlace) {
        model.buffer.paste(model.mUserCursor, clipboard);
    } else {
        model.buffer.appendBuffer(clipboard);
    }
    if (model.mTriggerEngineMode) {
        model.holdTriggerWriteForMirror(mirrorMark);
    } else if (!inPlace && !clipboard.buffer.empty() && !clipboard.lineBuffer.isEmpty()) {
        // TBuffer::appendBuffer() ends the line it writes
        model.mirrorToStdOut(clipboard.lineBuffer.constFirst() + QChar::LineFeed, clipboard.buffer.front());
    }
}
} // namespace

bool Host::pasteClipboard(const QString& name)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return false;
    }
    pasteClipboardInto(*pModel);
    return true;
}

void Host::pasteClipboardInto(TConsoleModel& model)
{
    const int line = model.mUserCursor.y();
    const bool inPlace = model.buffer.size() - 1 > line;
    writeClipboardInto(model, *mpClipboard, inPlace);
    if (inPlace) {
        emit model.mNotifier.linesChanged(line, line);
    }
    emit model.mNotifier.newLinesWritten();
}

bool Host::appendClipboard(const QString& name)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return false;
    }
    writeClipboardInto(*pModel, *mpClipboard, false);
    emit pModel->mNotifier.newLinesWritten();
    return true;
}

void Host::setMainConsoleBufferSize(int linesLimit, int batchDeleteSize, bool useMaximum)
{
    TBuffer& buffer = mpMainConsoleModel->buffer;
    mUseMaxConsoleBufferSize = useMaximum;
    if (useMaximum) {
        // Left as the size to return to once the maximum is no longer used
        buffer.setBufferSize(buffer.getMaxBufferSize(), batchDeleteSize);
        return;
    }
    buffer.setBufferSize(linesLimit, batchDeleteSize);
    mConsoleBufferSize = linesLimit;
}

void Host::applyConsoleBufferSize()
{
    TBuffer& buffer = mpMainConsoleModel->buffer;
    const int linesLimit = mUseMaxConsoleBufferSize ? buffer.getMaxBufferSize() : mConsoleBufferSize;
    buffer.setBufferSize(linesLimit, std::max(100, linesLimit / 5));
}

// Hot: the trigger engine reads the model for every character of a colour
// pattern, so this hands back a reference rather than a shared_ptr copy - the
// latter costs an atomic increment and decrement per call.
TConsoleModel& Host::mainConsoleModel()
{
    return *mpMainConsoleModel;
}

// A colour trigger matching "the default colour" compares against the model's
// pair, so it has to carry the profile's colours whether or not a console was
// ever built to copy them over. Seeding them in the model's constructor would
// not do - this Host still holds the built-in defaults at that point.
void Host::refreshMainConsoleColors()
{
    mpMainConsoleModel->mFgColor = mFgColor;
    mpMainConsoleModel->mBgColor = mBgColor;
    mpMainConsoleModel->mCommandFgColor = mCommandFgColor;
    mpMainConsoleModel->mCommandBgColor = mCommandBgColor;
    mpMainConsoleModel->mFormatCurrent.setColors(mFgColor, mBgColor);
    mpMainConsoleModel->buffer.updateColors();
    mTriggerUnit.refreshColorPatterns();
    emit mpMainConsoleModel->mNotifier.colorsChanged();
}

void Host::applyMainConsoleColors()
{
    if (hasConsoleView()) {
        consoleFrontend()->changeColors();
    } else {
        refreshMainConsoleColors();
    }
}

void Host::printToMainConsole(const QString& msg)
{
    mpMainConsoleModel->print(msg);
    consoleFrontend()->showNewLines();
}

void Host::printToMainConsole(const QString& msg, QColor fgColor, QColor bgColor)
{
    mpMainConsoleModel->print(msg, fgColor, bgColor);
    consoleFrontend()->showNewLines();
}

void Host::addUnreadError()
{
    emit signal_unreadErrorsChanged(++mUnreadErrorCount);
}

void Host::markErrorsRead()
{
    if (std::exchange(mUnreadErrorCount, 0)) {
        emit signal_unreadErrorsChanged(0);
    }
}

void Host::printSystemMessage(const QString& msg)
{
    mpMainConsoleModel->printSystemMessage(msg);
    consoleFrontend()->showNewLines();
}

void Host::echoMainConsole(QString text)
{
    // A sysBufferShrinkEvent handler the echo runs can change the current format
    const TChar format = mpMainConsoleModel->mFormatCurrent;
    if (!mpMainConsoleModel->echo(text)) {
        return;
    }
    emit mpMainConsoleModel->mNotifier.newLinesWritten();
    mpMainConsoleModel->mirrorToStdOut(text, format);
}

void Host::printOnDisplay(std::string& data, const bool isFromServer)
{
    // The view only times the pass, flashes the taskbar and marks the profile's
    // tab; the text is processed whether or not there is one.
    const bool alertWanted = consoleFrontend()->startIncomingText() && isFromServer;
    // cTelnet::slot_timerPosting() posts a bare "\r" when nothing followed the
    // game's last newline. Read before translateToPlainText() parses data away.
    const bool carriesText = !(data.size() == 1 && data.front() == '\r');
    TConsoleModel& model = *mpMainConsoleModel;
    TBuffer& buffer = model.buffer;

    // Notify visibility manager of incoming data (for output gap detection). A disconnect posts
    // nothing, and a prompt with no text before it posts only its marker or, unread as a prompt, a newline.
    if (isFromServer && data.find_first_not_of("\r\n\xff") != std::string::npos) {
        model.mHyperlinkVisibilityManager.onDataReceived();
    }

    // feedTriggers() lands here, so this runs nested inside an outer pass that
    // is itself mid-translate; clearing the flag outright would take trigger
    // context away from the rest of that pass.
    const bool wasInTriggerEngineMode = model.mTriggerEngineMode;
    model.mTriggerEngineMode = true;
    const int beforeTranslateLastLineNumber = buffer.getLastLineNumber();
    const QString beforeTranslateLastLine = alertWanted ? buffer.line(beforeTranslateLastLineNumber - 1) : QString();
    buffer.translateToPlainText(data, isFromServer);
    model.mTriggerEngineMode = wasInTriggerEngineMode;

    if (alertWanted) {
        const int lastLineNumber = buffer.getLastLineNumber();
        if (lastLineNumber != beforeTranslateLastLineNumber || buffer.line(lastLineNumber - 1) != beforeTranslateLastLine) {
            consoleFrontend()->alertNewData();
        }
    }

    // dequeues MXP events and raise them through the LuaInterpreter
    auto& mxpEventQueue = mMxpClient.mMxpEvents;
    while (!mxpEventQueue.isEmpty()) {
        const auto& event = mxpEventQueue.dequeue();
        mLuaInterpreter.signalMXPEvent(event.name, event.attrs, event.actions, event.caption);
    }

    consoleFrontend()->finishIncomingText(carriesText);
}

void Host::finalizeMainConsole()
{
    consoleFrontend()->finalize();
}

bool Host::mainConsoleShowsTimeStamps() const
{
    return mpMainConsoleModel->mShowTimeStamps;
}

QString Host::loggingAnnouncementText(const bool isLogging, const QString& logFileName)
{
    return isLogging ? QCoreApplication::translate("TMainConsole", "Logging has started. Log file is %1").arg(logFileName)
                     : QCoreApplication::translate("TMainConsole", "Logging has been stopped. Log file is %1").arg(logFileName);
}

void Host::raiseLoggingAnnouncement(const bool isLogging, const QString& logFileName)
{
    if (!hasConsoleView()) {
        // As TMainConsole::slot_loggingAnnouncement() prints it, so that a view built later, and an app, shows it
        mpMainConsoleModel->printSystemMessage(qsl("%1\n").arg(loggingAnnouncementText(isLogging, logFileName)));
    }
    emit signal_loggingAnnouncement(isLogging, logFileName);
}

void Host::raiseLoggingStateChanged(const bool isLogging)
{
    emit signal_loggingStateChanged(isLogging);
}

void Host::startSavedLogging()
{
    // The "autolog" sentinel file controls whether logging the game's text as
    // plain text or HTML is immediately resumed on profile loading. Do not
    // confuse it with the "autologin" item, which controls whether the profile
    // is automatically started when the Mudlet application is run!
    if (mpMainConsoleModel->mLogToLogFile || !QFile::exists(MudletApp::getMudletPath(enums::profileDataItemPath, mHostName, qsl("autolog")))) {
        return;
    }
    mpMainConsoleModel->toggleLogging(true);
}

// The per-line trigger orchestration used to live on the main-console widget
// (TMainConsole::runTriggers). It drives model state only, so it runs here
// against the core model and needs no view (#8681).
void Host::runTriggers(int line)
{
    TConsoleModel& consoleModel = mainConsoleModel();
    // Relocating this made it a public API anyone can hand any index to, and QT_NO_DEBUG is set in every build we produce, so QList::at() would read out of bounds silently:
    if (line < 0 || line >= consoleModel.buffer.promptBuffer.size()) {
        return;
    }

    // A trigger script can feed text back through the pipeline, re-entering this
    // function; the rest of this pass would otherwise inherit whatever the nested
    // one left behind and act on the fed line instead of its own.
    const bool nested = getTriggerUnit()->processingDepth() > 0;
    const QPoint previousUserCursor = consoleModel.mUserCursor;
    const int previousEngineCursor = consoleModel.mEngineCursor;
    const bool previousIsPromptLine = consoleModel.mIsPromptLine;
    QString previousLine;
    if (nested) {
        previousLine = consoleModel.mCurrentLine;
    }

    consoleModel.mUserCursor.setY(line);
    consoleModel.mIsPromptLine = consoleModel.buffer.promptBuffer.at(line);
    consoleModel.mEngineCursor = line;
    consoleModel.mUserCursor.setX(0);
    consoleModel.mCurrentLine = consoleModel.buffer.line(line);
    getLuaInterpreter()->setLineGlobal(consoleModel.mCurrentLine);
    // The matchers take the haystack by reference all the way down, so it must be
    // a local: a nested pass reassigns mCurrentLine under them. The buffer is moved out of
    // the Host to reuse its capacity; a nested pass finds the member empty and grows its
    // own, rather than resizing the one an outer pass is matching on.
    QString haystack = std::move(mTriggerHaystack);
    const auto haystackGuard = qScopeGuard([this, &haystack] {
        if (haystack.capacity() > scmMaxRetainedHaystack) {
            haystack = QString();
        }
        mTriggerHaystack = std::move(haystack);
    });
    const qsizetype lineLength = consoleModel.mCurrentLine.size();
    haystack.resize(lineLength + 1);
    QChar* const haystackData = haystack.data();
    memcpy(haystackData, consoleModel.mCurrentLine.constData(), lineLength * sizeof(QChar));
    haystackData[lineLength] = u'\n';

    if (TDebug::wants(TDebug::Category::GameLine)) {
        TDebug(Qt::darkGreen, Qt::black, TDebug::Category::GameLine) << "new line arrived:" >> this;
        // haystack already ends in a newline:
        TDebug(Qt::lightGray, Qt::black, TDebug::Category::GameLine) << TDebug::csmContinue << haystack >> this;
    }
    incomingStreamProcessor(haystack, line);

    if (nested) {
        // Only a nested pass restores: at the top level a script's moveCursor()
        // is meant to outlive the line. shrinkBuffer() cannot adjust the saved
        // copies, so a saved index can by now point past the end.
        const int lastLine = consoleModel.buffer.getLastLineNumber();
        consoleModel.mUserCursor = QPoint(previousUserCursor.x(), qMin(previousUserCursor.y(), lastLine));
        consoleModel.mEngineCursor = qMin(previousEngineCursor, lastLine);
        consoleModel.mIsPromptLine = previousIsPromptLine;
        consoleModel.mCurrentLine = previousLine;
        getLuaInterpreter()->setLineGlobal(previousLine);
    } else {
        consoleModel.mIsPromptLine = false;
    }

    //FIXME: rewrite: if lines above the current line get deleted -> redraw clean slice
    //       otherwise just delete
}

void Host::incomingStreamProcessor(const QString& data, int line)
{
    mTriggerUnit.processDataStream(data, line);

    // Every unit's doCleanup() starts by asking this, and on nearly every line
    // all six answer no; asking here keeps the six calls off the per-line path.
    // ScriptUnit defers deletes too (a package script uninstalling its own package
    // mid-compile or mid-event-dispatch), so flush it here alongside the others:
    if (mAliasUnit.hasPendingDeletes()) {
        mAliasUnit.doCleanup();
    }
    if (mTimerUnit.hasPendingDeletes()) {
        mTimerUnit.doCleanup();
    }
    if (mTriggerUnit.hasPendingDeletes()) {
        mTriggerUnit.doCleanup();
    }
    if (mKeyUnit.hasPendingDeletes()) {
        mKeyUnit.doCleanup();
    }
    if (mActionUnit.hasPendingDeletes()) {
        mActionUnit.doCleanup();
    }
    if (mScriptUnit.hasPendingDeletes()) {
        mScriptUnit.doCleanup();
    }
}

void Host::slot_timerFires()
{
    QTimer* pQT = qobject_cast<QTimer*>(sender());
    if (Q_UNLIKELY(!pQT)) {
        return;
    }
    mTimerUnit.timerFired(pQT);
}

// When Mudlet is running in online mode, deleted temp* objects are cleaned up in bulk
// on every new line. When in offline mode, new lines don't come - so they are
// cleaned up in bulk periodically.
void Host::slot_purgeTemps()
{
    mAliasUnit.doCleanup();
    mTimerUnit.doCleanup();
    mTriggerUnit.doCleanup();
    mKeyUnit.doCleanup();
    mActionUnit.doCleanup();
    mScriptUnit.doCleanup();
}

// The profile save that installPackage()/uninstallPackage() put off to the next
// event loop pass - see mDeferredSaveTimer.
void Host::slot_saveProfileAfterPackageChange()
{
    if (currentlySavingProfile() || mPackageInstallsInProgress > 0) {
        // saveProfile() would refuse outright during a save, and one started
        // under an install would hold up that install's scripts. This is the only
        // save the package change has coming: ask again once either is out of
        // the way rather than leaving the change unwritten until something else
        // happens to save. The profile close stops this timer, so the retries
        // cannot outlive the profile.
        mDeferredSaveTimer.start(100ms);
        return;
    }
    // If a package's own script uninstalled it mid-compile (from a script
    // reached outside the compileAll()/editor/raiseEvent flush points, e.g. a
    // permScript() run from an alias or key), the script deletes were deferred
    // and are still registered. Flush them now, at depth 0, before saving so
    // the save below does not serialize the just-uninstalled scripts back in:
    mScriptUnit.doCleanup();
    saveProfileReportingFailure();
}

void Host::registerEventHandler(const QString& name, TScript* pScript)
{
    if (mEventHandlerMap.contains(name)) {
        if (!mEventHandlerMap[name].contains(pScript)) {
            mEventHandlerMap[name].append(pScript);
        }
    } else {
        QList<TScript*> scriptList;
        scriptList.append(pScript);
        mEventHandlerMap.insert(name, scriptList);
    }
}
void Host::registerAnonymousEventHandler(const QString& name, const QString& fun)
{
    if (mAnonymousEventHandlerFunctions.contains(name)) {
        if (!mAnonymousEventHandlerFunctions[name].contains(fun)) {
            mAnonymousEventHandlerFunctions[name].push_back(fun);
        }
    } else {
        QStringList newList;
        newList << fun;
        mAnonymousEventHandlerFunctions[name] = newList;
    }
}

void Host::unregisterEventHandler(const QString& name, TScript* pScript)
{
    if (mEventHandlerMap.contains(name)) {
        mEventHandlerMap[name].removeAll(pScript);
    }
}

void Host::raiseWindowMouseEvent(const QString& window, const QMouseEvent& event, const bool press)
{
    TEvent mudletEvent{};
    mudletEvent.mArgumentList.append(press ? qsl("sysWindowMousePressEvent") : qsl("sysWindowMouseReleaseEvent"));
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    // Qt gives each button a bit, from Qt::LeftButton up, and scripts number them 1 (left) to 27 (Qt::ExtraButton24)
    const auto button = static_cast<quint32>(event.button());
    const int number = button && button <= Qt::MaxMouseButton ? std::countr_zero(button) + 1 : 0;
    const QPoint position = event.position().toPoint();
    for (const int value : {number, position.x(), position.y()}) {
        mudletEvent.mArgumentList.append(QString::number(value));
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    }
    mudletEvent.mArgumentList.append(window);
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    raiseEvent(mudletEvent);
}

// Handlers run on this profile's shared lua_State, but each unwinds it back to
// the level it found, so a C function raising an event mid-flight keeps its own
// arguments and any return values it has already pushed
static const QSet<QString>& raisedByMudlet()
{
    static const QSet<QString> names = []() {
        const QStringList system = eventNames::systemEvents();
        return QSet<QString>(system.constBegin(), system.constEnd());
    }();
    return names;
}

void Host::rememberEventName(const QString& name)
{
    if (name.isEmpty()) {
        return;
    }
    if (eventNames::fromGame(name)) {
        if (mGameEventNamesSeen.size() < scmGameEventNamesLimit) {
            mGameEventNamesSeen.insert(name);
        }
        return;
    }
    // Offered from their own list already
    if (raisedByMudlet().contains(name)) {
        return;
    }

    mScriptEventNamesSeen.insert(name, ++mScriptEventNameTick);
    if (mScriptEventNamesSeen.size() < scmScriptEventNamesLimit + scmScriptEventNamesSlack) {
        return;
    }
    QList<quint64> ticks = mScriptEventNamesSeen.values();
    const auto oldestKept = ticks.begin() + (ticks.size() - scmScriptEventNamesLimit);
    std::nth_element(ticks.begin(), oldestKept, ticks.end());
    const quint64 keepFrom = *oldestKept;
    mScriptEventNamesSeen.removeIf([keepFrom](const QHash<QString, quint64>::iterator& entry) {
        return entry.value() < keepFrom;
    });
}

void Host::raiseEvent(const TEvent& pE)
{
    if (Q_UNLIKELY(mEmergencyStop)) {
        return;
    }

    if (pE.mArgumentList.isEmpty()) {
        return;
    }

    // Handled or not: one nobody listens for is the one the editor has no other way to learn of
    rememberEventName(pE.mArgumentList.at(0));

    static const QString star = qsl("*");

    // A handler can uninstall its own package mid-dispatch (a common package
    // auto-updater pattern): whilst this frame is on the stack
    // ScriptUnit::uninstall() defers its deletes so neither the executing
    // handler nor the other TScript pointers in the lists copied below get
    // freed under us; the deferred deletes are flushed once the outermost
    // dispatch finishes:
    mScriptUnit.beginProcessing();
    const auto processingGuard = qScopeGuard([this] {
        mScriptUnit.endProcessing();
        mScriptUnit.doCleanup();
    });

    // Each list is copied before it runs, as a handler can register or kill
    // handlers and so change the map under it
    const QString& name = pE.mArgumentList.at(0);
    if (const auto it = mEventHandlerMap.constFind(name); it != mEventHandlerMap.cend()) {
        const QList<TScript*> scriptList = it.value();
        for (auto* script : scriptList) {
            script->callEventHandler(pE);
        }
    }
    if (const auto it = mEventHandlerMap.constFind(star); it != mEventHandlerMap.cend()) {
        const QList<TScript*> scriptList = it.value();
        for (auto* script : scriptList) {
            script->callEventHandler(pE);
        }
    }

    if (const auto it = mAnonymousEventHandlerFunctions.constFind(name); it != mAnonymousEventHandlerFunctions.cend()) {
        const QStringList functionsList = it.value();
        for (const QString& function : functionsList) {
            mLuaInterpreter.callEventHandler(function, pE);
        }
    }
    if (const auto it = mAnonymousEventHandlerFunctions.constFind(star); it != mAnonymousEventHandlerFunctions.cend()) {
        const QStringList functionsList = it.value();
        for (const QString& function : functionsList) {
            mLuaInterpreter.callEventHandler(function, pE);
        }
    }

    // Let any test-mode waitForEvent() call blocked on this event capture its
    // arguments and unblock. Cheap (an empty-list check) when nothing is waiting.
    mLuaInterpreter.captureEventForWaits(pE);

    // After the event has been raised but before 'event' goes out of scope,
    // we need to safely dereference the members of 'event' that point to
    // values in the Lua registry
    mLuaInterpreter.freeAllInLuaRegistry(pE);
}

// Standard event names, each with the older name scripts already listen for. Only Mudlet's own raises go out
// under both: an event a script raises keeps the one name it was given, so a script that re-raises one name as
// the other, for older Mudlet versions, cannot set off a loop.
static const QHash<QString, QString>& oldEventNames()
{
    static const QHash<QString, QString> names{
            {qsl("sysMapDownloaded"), qsl("sysMapDownloadEvent")},
            {qsl("sysMapLocationSet"), qsl("sysManualLocationSetEvent")},
            {qsl("sysMapModeChanged"), qsl("mapModeChangeEvent")},
            {qsl("sysMapWindowMousePressed"), qsl("sysMapWindowMousePressEvent")},
            {qsl("sysMapWindowOpened"), qsl("mapOpenEvent")},
    };
    return names;
}

void Host::raiseEventWithOldName(const TEvent& event)
{
    if (event.mArgumentList.isEmpty()) {
        return;
    }
    if (const QString oldName = oldEventNames().value(event.mArgumentList.constFirst()); !oldName.isEmpty()) {
        TEvent oldEvent = event;
        oldEvent.mArgumentList.first() = oldName;
        raiseEvent(oldEvent);
    }
    raiseEvent(event);
}

void Host::postIrcMessage(const QString& a, const QString& b, const QString& c)
{
    TEvent event{};
    event.mArgumentList << QLatin1String("sysIrcMessage");
    event.mArgumentList << a << b << c;
    event.mArgumentTypeList << ARGUMENT_TYPE_STRING << ARGUMENT_TYPE_STRING << ARGUMENT_TYPE_STRING << ARGUMENT_TYPE_STRING;
    raiseEvent(event);
}

TIrcClient* Host::getOrCreateIrcClient()
{
    if (!mpIrcClient) {
        mpIrcClient = new TIrcClient(this);
    }
    return mpIrcClient;
}

void Host::showIrcClient()
{
    QPointer<TIrcClient> client = getOrCreateIrcClient();
    // A window starts the session as it is shown, so it sees it connect. Whoever else is
    // listening, or nobody at all, the session still starts: start() does nothing twice.
    emit signal_showIrcClient();
    if (client) {
        client->start();
    }
}

void Host::enableTimer(const QString& name)
{
    mTimerUnit.enableTimer(name);
}

void Host::disableTimer(const QString& name)
{
    mTimerUnit.disableTimer(name);
}

bool Host::killTimer(const QString& name)
{
    return mTimerUnit.killTimer(name);
}

void Host::enableKey(const QString& name)
{
    mKeyUnit.enableKey(name);
}

void Host::disableKey(const QString& name)
{
    mKeyUnit.disableKey(name);
}


void Host::enableTrigger(const QString& name)
{
    mTriggerUnit.enableTrigger(name);
}

void Host::disableTrigger(const QString& name)
{
    mTriggerUnit.disableTrigger(name);
}

bool Host::killTrigger(const QString& name)
{
    return mTriggerUnit.killTrigger(name);
}

static bool packageUnpacksAFolder(const QString& fileName)
{
    return fileName.endsWith(qsl(".zip"), Qt::CaseInsensitive) || fileName.endsWith(qsl(".mpackage"), Qt::CaseInsensitive);
}

// Module scripts are left out: a module of positive priority runs its scripts only after this, at
// open, so reporting the negative-priority ones would make the report depend on a module's priority.
void Host::reportScriptsThatFailedToLoad()
{
    QStringList names;
    for (auto* pScript : mScriptUnit.getScriptList()) {
        if (pScript->getLoadingError() && pScript->shouldBeActive() && !pScript->moduleMember()) {
            names << pScript->getName();
        }
    }
    if (names.isEmpty()) {
        return;
    }
    //: %1 is the names of the scripts, separated by ", " and each already in its own pair of quotes
    postMessage(tr("[ WARN ]  - These scripts failed to run when the profile loaded: \"%1\". Open them in the editor to see why.").arg(names.join(qsl("\", \""))));
}

void Host::reportScriptsThatFailedToRun(const QStringList& names)
{
    //: %1 is the names of the scripts, separated by ", " and each already in its own pair of quotes
    postMessage(tr("[ WARN ]  - These scripts failed to run when switched on or moved into a switched on group: \"%1\". Open them in the editor to see why.").arg(names.join(qsl("\", \""))));
}

// sanitizePackageName() strips folders and extensions wherever they appear, so a name of nothing else
// comes back as "." or ".." ("...mpackage" gives ".."), and the archive is unpacked straight into
// whatever this settles on - ".." being the folder holding every profile.
static bool nameIsAStepOutOfTheProfile(const QString& name)
{
    return name.isEmpty() || name == QLatin1String(".") || name == QLatin1String("..") || name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\'));
}

// Whether the file system takes both names for one folder
static bool namesShareAFolder(QString first, QString second)
{
#if defined(Q_OS_WINDOWS)
    // Windows drops trailing dots and spaces from a path, so "media." is the "media" folder too
    for (QString* name : {&first, &second}) {
        while (name->endsWith(QLatin1Char('.')) || name->endsWith(QLatin1Char(' '))) {
            name->chop(1);
        }
    }
#endif
#if defined(Q_OS_WINDOWS) || defined(Q_OS_MACOS)
    // The file system ignores case, so "Log" is the profile's "log" folder
    return !first.compare(second, Qt::CaseInsensitive);
#else
    return first == second;
#endif
}

// Package folders sit beside the profile's own, so a package of one of these names would share that folder.
static bool theProfileKeepsItsOwnDataIn(const QString& name)
{
    for (const auto ownFolder : {QLatin1String("map"), QLatin1String("log"), QLatin1String("current"), QLatin1String("media")}) {
        if (namesShareAFolder(name, ownFolder)) {
            return true;
        }
    }
    return false;
}

// Quoted rather than the exporter's [[...]], which cannot hold a "]]" or end in a "]"
static QString luaStringLiteral(const QString& text)
{
    QString literal{QLatin1Char('"')};
    for (const QChar character : text) {
        const char16_t code = character.unicode();
        if (code == u'\\' || code == u'"') {
            literal.append(QLatin1Char('\\')).append(character);
        } else if (code == u'\n') {
            literal.append(QLatin1String("\\n"));
        } else if (code < 0x20 || code == 0x7f) {
            // Three digits, as Lua reads up to three and a digit could follow
            literal.append(qsl("\\%1").arg(static_cast<int>(code), 3, 10, QLatin1Char('0')));
        } else {
            literal.append(character);
        }
    }
    return literal.append(QLatin1Char('"'));
}

static bool isLuaName(const QString& text)
{
    // Anchored: "$" would also match before a final newline, letting "end\n" pass for a name
    static const QRegularExpression name(QRegularExpression::anchoredPattern(qsl("[A-Za-z_][A-Za-z0-9_]*")));
    static const QStringList keywords{qsl("and"),   qsl("break"), qsl("do"),  qsl("else"), qsl("elseif"), qsl("end"),    qsl("false"), qsl("for"),  qsl("function"), qsl("if"),   qsl("in"),
                                      qsl("local"), qsl("nil"),   qsl("not"), qsl("or"),   qsl("repeat"), qsl("return"), qsl("then"),  qsl("true"), qsl("until"),    qsl("while")};
    return name.match(text).hasMatch() && !keywords.contains(text);
}

// An empty string, or why config.lua could not be written, with nothing left behind
static QString writePackageConfig(const QString& folder, const QMap<QString, QString>& details)
{
    const bool folderWasThere = QDir(folder).exists();
    if (!QDir().mkpath(folder)) {
        return qsl("could not make the folder '%1'").arg(folder);
    }

    QString config;
    for (auto it = details.cbegin(); it != details.cend(); ++it) {
        // Last, as it replaces the table the lines through _G[...] set the other details in
        if (it.key() == QLatin1String("_G")) {
            continue;
        }
        if (isLuaName(it.key())) {
            config.append(qsl("%1 = %2\n").arg(it.key(), luaStringLiteral(it.value())));
        } else {
            config.append(qsl("_G[%1] = %2\n").arg(luaStringLiteral(it.key()), luaStringLiteral(it.value())));
        }
    }
    if (details.contains(qsl("_G"))) {
        config.append(qsl("_G = %1\n").arg(luaStringLiteral(details.value(qsl("_G")))));
    }

    QSaveFile configFile(QDir(folder).filePath(qsl("config.lua")));
    QString error;
    if (configFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&configFile);
        out << config;
        out.flush();
        if (!configFile.commit()) {
            error = qsl("could not write '%1': %2").arg(configFile.fileName(), configFile.errorString());
        }
    } else {
        error = qsl("could not write '%1': %2").arg(configFile.fileName(), configFile.errorString());
    }
    if (!error.isEmpty() && !folderWasThere) {
        QDir().rmdir(folder);
    }
    return error;
}

QString Host::setPackageInfo(const QString& packageName, const QString& info, const QString& value)
{
    QMap<QString, QString> details = mPackageInfo.value(packageName);
    if (details.contains(info) && details.value(info) == value) {
        return {};
    }
    details[info] = value;
    // With no folder of its own to save to, such a package's details stay what they always were: for the session.
    // Only a profile from before installs refused the profile's own folder names can have one of those, but a
    // package and a module whose names differ only in case share a folder where the file system ignores case.
    const auto sharesItsFolder = [&packageName](const QString& other) {
        return other != packageName && namesShareAFolder(other, packageName);
    };
    if (nameIsAStepOutOfTheProfile(packageName) || theProfileKeepsItsOwnDataIn(packageName) || std::any_of(mInstalledPackages.cbegin(), mInstalledPackages.cend(), sharesItsFolder)
        || std::any_of(mInstalledModules.keyBegin(), mInstalledModules.keyEnd(), sharesItsFolder)) {
        mPackageInfo[packageName] = details;
        emit signal_packageUiChanged();
        return {};
    }

    // getPackageConfig() files the details under this name, and ignores a config.lua without one
    if (!details.contains(qsl("mpackage"))) {
        details.insert(qsl("mpackage"), packageName);
    }
    if (const QString error = writePackageConfig(MudletApp::getMudletPath(enums::profilePackagePath, getName(), packageName), details); !error.isEmpty()) {
        return qsl("could not save the details of package '%1', so nothing was changed: %2").arg(packageName, error);
    }
    TAppFrontend::instance()->configWritten();
    mPackageInfo[packageName] = details;
    emit signal_packageUiChanged();
    return {};
}

// Left in each folder installPackage() unpacks into until the archive is put in place, so that one a crash left
// behind can be told from a package's own folder and removed
static const QLatin1String scmUnpackingMarker(".mudlet-unpacking");
// Left in a folder holding what an archive moved into a folder that was already there replaced. Never cleared away
// after a crash, as it may be all that is left of the user's files: the next install says where they are instead.
static const QLatin1String scmReplacedMarker(".mudlet-replaced");

// A folder of its own beside the profile's package folders, holding marker. mkdir() refuses a name that is already
// taken, so this can never be a folder something else owns, and it gets the umask's permissions as any package
// folder does - it may become one. Ends in a separator, as utils::unzip() expects; empty if none was made.
static QString aFreshFolderToUnpackInto(const QString& profileHome, const QLatin1String marker = scmUnpackingMarker)
{
    const QDir home(profileHome);
    for (int attempt = 0; attempt < 16; ++attempt) {
        const QString name = qsl("mudlet-installing-%1").arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
        if (!home.mkdir(name)) {
            continue;
        }
        const QString folder = home.absoluteFilePath(name);
        QFile markerFile(folder + QLatin1Char('/') + marker);
        if (!markerFile.open(QIODevice::WriteOnly)) {
            home.rmdir(name);
            return QString();
        }
        return folder + QLatin1Char('/');
    }
    return QString();
}

namespace {
// One entry of an archive moved into a folder that was already there, and where what it replaced went
struct MovedArchiveEntry
{
    QString unpackedAt;
    QString movedTo;
    QString replacedMovedTo;
    bool madeFolder = false;
};
} // namespace

// Puts what an archive unpacked into a folder that was already there, as unzipping into it would have, but by renames
// alone: nothing is copied, and the folder's own files, folders and links stay as they are unless the archive has its
// own copy. Those are moved into replacedFolder rather than deleted, so undoMovingTheArchiveIn() can put them back.
static bool moveTheArchiveInto(const QString& unpackedFolder, const QString& existingFolder, const QString& replacedFolder, QList<MovedArchiveEntry>& moved)
{
    const QDir from(unpackedFolder);
    for (const QFileInfo& entry : from.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
        // Stays with the unpacking folder, so a crash before the install is done leaves that to be cleared away
        if (entry.fileName() == scmUnpackingMarker) {
            continue;
        }
        const QString target = existingFolder + QLatin1Char('/') + entry.fileName();
        const QFileInfo inTheWay(target);
        // Merged into rather than replaced, so what was put in it beside the archive's own files is kept
        if (entry.isDir() && !entry.isSymLink() && inTheWay.isDir() && !inTheWay.isSymLink() && !inTheWay.isJunction()) {
            if (!moveTheArchiveInto(entry.absoluteFilePath(), target, replacedFolder + QLatin1Char('/') + entry.fileName(), moved)) {
                return false;
            }
            continue;
        }
        // Unzipping could not put a file where a folder is, or the other way round, and moving that aside would
        // delete it with whatever else the archive replaced once the install succeeds
        if (inTheWay.exists() && !inTheWay.isSymLink() && !inTheWay.isJunction() && inTheWay.isDir() != entry.isDir()) {
            return false;
        }
        MovedArchiveEntry step{entry.absoluteFilePath(), target, QString()};
        if (inTheWay.exists() || inTheWay.isSymLink()) {
            step.replacedMovedTo = replacedFolder + QLatin1Char('/') + entry.fileName();
            if (!QDir().mkpath(replacedFolder) || !QDir().rename(target, step.replacedMovedTo)) {
                return false;
            }
        }
        if (!QDir().rename(step.unpackedAt, target)) {
            // QDir::rename() copies a file it cannot rename, as onto another filesystem through a folder in the way
            // that is a link, but not a folder: that one is made in place and filled entry by entry
            if (entry.isDir() && !entry.isSymLink() && step.replacedMovedTo.isEmpty() && QDir().mkdir(target)) {
                moved.append({step.unpackedAt, target, QString(), true});
                if (!moveTheArchiveInto(step.unpackedAt, target, replacedFolder + QLatin1Char('/') + entry.fileName(), moved)) {
                    return false;
                }
                continue;
            }
            if (!step.replacedMovedTo.isEmpty() && !QDir().rename(step.replacedMovedTo, target)) {
                qWarning() << "Host::installPackage() WARNING - could not put" << target << "back from" << step.replacedMovedTo;
            }
            return false;
        }
        moved.append(step);
    }
    return true;
}

// Hands back what of the archive is still in the folder, as it could not be taken back out
static QStringList undoMovingTheArchiveIn(const QList<MovedArchiveEntry>& moved)
{
    QStringList leftIn;
    // In reverse, so each replaced entry goes back once the archive's has made way for it, and a folder made for the
    // archive's files has been emptied again by the time it is reached
    for (const MovedArchiveEntry& step : std::views::reverse(moved)) {
        if (step.madeFolder) {
            QDir().rmdir(step.movedTo);
            continue;
        }
        if (!QDir().rename(step.movedTo, step.unpackedAt)) {
            qWarning() << "Host::installPackage() WARNING - could not take" << step.movedTo << "back out again";
            leftIn << step.movedTo;
            continue;
        }
        if (!step.replacedMovedTo.isEmpty() && !QDir().rename(step.replacedMovedTo, step.movedTo)) {
            qWarning() << "Host::installPackage() WARNING - could not put" << step.movedTo << "back from" << step.replacedMovedTo;
        }
    }
    return leftIn;
}

// Whether anything but empty folders and its own marker is left below folder, without following links out of it
static bool holdsAnythingButFolders(const QString& folder)
{
    QDirIterator entries(folder, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (entries.hasNext()) {
        const QFileInfo entry = entries.nextFileInfo();
        if (entry.fileName() == scmReplacedMarker && entry.absolutePath() == QDir(folder).absolutePath()) {
            continue;
        }
        if (!entry.isDir() || entry.isSymLink() || entry.isJunction()) {
            return true;
        }
    }
    return false;
}

// The package files at the top of an archive, which are all an install of it reads in: the folder it is unpacked
// into can hold others from before, as a module's own folder does when a sync or profile loading unzips into it
static QStringList packageFilesInTheArchive(const QString& archivePath)
{
    QStringList names;
    int err = 0;
    zip* archive = zip_open(archivePath.toUtf8().constData(), 0, &err);
    if (!archive) {
        return names;
    }
    for (zip_int64_t i = 0, total = zip_get_num_entries(archive, 0); i < total; ++i) {
        const char* name = zip_get_name(archive, static_cast<zip_uint64_t>(i), ZIP_FL_ENC_GUESS);
        if (!name) {
            continue;
        }
        const QString entry(name);
        if (!entry.contains(QLatin1Char('/')) && (entry.endsWith(qsl(".xml"), Qt::CaseInsensitive) || entry.endsWith(qsl(".trigger"), Qt::CaseInsensitive))) {
            names << entry;
        }
    }
    zip_close(archive);
    return names;
}

std::pair<bool, QString> Host::installPackage(const QString& fileName, enums::PackageModuleType thing, bool quiet, QStringList* problems)
{
    // Wait for profile save to complete before installing package
    // to prevent Lua state corruption during concurrent operations
    if (currentlySavingProfile()) {
        // Auto-retry installation after save completes
        QObject* obj = new QObject(this);
        connect(
                this,
                &Host::profileSaveFinished,
                obj,
                [=, this]() {
                    auto [ok, msg] = installPackage(fileName, thing, quiet);
                    if (ok && thing == enums::PackageModuleType::ModuleFromScript) {
                        // installModule() announced the change when it was put off, before there was anything to list
                        emit signal_moduleListChangedByScript();
                    }
                    if (!ok) {
                        qWarning() << "Host::installPackage() deferred install of" << fileName << "failed:" << msg;
                        // A non-quiet install has already been reported by fail() inside the
                        // call above. A quiet one has not, and cannot be: quiet's bargain is
                        // that the caller gets the reason as a return value instead of a
                        // console line, and this caller was handed {true, ""} long before the
                        // failure happened. Nobody else can say it, so say it here.
                        if (quiet) {
                            postMessage(tr("[ ERROR ] - Package install failed for \"%1\": %2").arg(fileName, msg));
                        }
                    }
                    obj->deleteLater();
                },
                deferredSaveHandlerConnection);
        return {true, QString()};
    }

    // The unpacking dialog pumps the event loop, where the save an earlier install
    // owes would otherwise start and leave this one's scripts loading under it
    ++mPackageInstallsInProgress;
    const auto installsInProgressGuard = qScopeGuard([this] {
        --mPackageInstallsInProgress;
    });

    // Every failure below returns a reason, and default-package installs ignore it,
    // so say it here too. Script installs pass quiet and get the reason back as a
    // return value, so they are left to report it themselves.
    // Not for a module sync: it reinstalls the same archive on every save and reloadModule(),
    // so an unreadable source would repeat the message forever.
    auto fail = [this, &fileName, quiet, thing](const QString& reason) -> std::pair<bool, QString> {
        qWarning() << "Host::installPackage() failed for" << fileName << ":" << reason;
        if (!quiet && thing != enums::PackageModuleType::ModuleSync) {
            //: %1 is the package or module file the user tried to install, %2 is the reason it could not be
            postMessage(tr("[ ERROR ] - Package install failed for \"%1\": %2").arg(fileName, reason));
        }
        return {false, reason};
    };

    bool showedUnpackingDialog = false;

    QString actualFileName = fileName;
    std::unique_ptr<QTemporaryFile> tempFile;

    const bool bundledPackage = fileName.startsWith(QStringLiteral(":/")) || fileName.startsWith(QStringLiteral("qrc:/"));
    if (bundledPackage && packageUnpacksAFolder(fileName)) {
        tempFile = std::make_unique<QTemporaryFile>();
        if (!tempFile->open()) {
            return fail(qsl("failed to create a temporary file for the resource package: %1").arg(tempFile->errorString()));
        }

        QFile resourceFile(fileName);
        if (!resourceFile.open(QIODevice::ReadOnly)) {
            return fail(qsl("failed to open the resource package file: %1").arg(resourceFile.errorString()));
        }

        if (tempFile->write(resourceFile.readAll()) == -1) {
            return fail(qsl("failed to write the resource package to a temporary file: %1").arg(tempFile->errorString()));
        }

        tempFile->close();
        actualFileName = tempFile->fileName();
    }

    //     Module notes:
    //     For the module install, a module flag of 0 is a package,
    // a flag of 1 means the module is being installed for the first time via the UI,
    // a flag of 2 means the module is being synced (so it's "installed" already),
    // a flag of 3 means the module is being installed from a script.
    //     This separation is necessary to be able to reuse code while avoiding infinite loops from script installations.

    if (actualFileName.isEmpty()) {
        return fail(qsl("no package file was actually given"));
    }

    QFile file(actualFileName);
    if (!file.open(QFile::ReadOnly | QFile::Text)) {
        return fail(qsl("could not open file '%1'").arg(actualFileName));
    }

    // Asks the six units an uninstall clears, not a listing: a module whose file is on an absent share
    // still runs its items, and one whose XML stopped part-way never reaches mModulesLoadedOk yet has live
    // items. Both are unlisted, so the next install under the name would inherit, and uninstall, those items.
    auto anythingIsInstalledUnder = [this](const QString& packageName) -> bool {
        for (auto* item : mTriggerUnit.getTriggerRootNodeList()) {
            if (item->mPackageName == packageName) {
                return true;
            }
        }
        for (auto* item : mTimerUnit.getTimerRootNodeList()) {
            if (item->mPackageName == packageName) {
                return true;
            }
        }
        for (auto* item : mAliasUnit.getAliasRootNodeList()) {
            if (item->mPackageName == packageName) {
                return true;
            }
        }
        for (auto* item : mActionUnit.getActionRootNodeList()) {
            if (item->mPackageName == packageName) {
                return true;
            }
        }
        for (auto* item : mScriptUnit.getScriptRootNodeList()) {
            if (item->mPackageName == packageName) {
                return true;
            }
        }
        for (auto* item : mKeyUnit.getKeyRootNodeList()) {
            if (item->mPackageName == packageName) {
                return true;
            }
        }
        return false;
    };

    // installModulesList() re-lists a module whether its load worked or not, so one whose file is gone
    // keeps a name with no items behind it. That is cleared rather than held against the next asker - a
    // package too, hence not inside the module-only refusal below. Items are filed under the bare name, so
    // this can't tell a package's from a module's: callers settle whether a package holds the name first.
    auto aModuleIsUsingTheName = [this, &anythingIsInstalledUnder](const QString& packageName) -> bool {
        if (!mInstalledModules.contains(packageName) && !mActiveModules.contains(packageName)) {
            return false;
        }
        // A loaded module holds its name even with all six units empty: one of only variables, fonts,
        // images or a map leaves them so, as XMLimport deletes the master folder of each unmentioned unit.
        if (mModulesLoadedOk.contains(packageName) || anythingIsInstalledUnder(packageName)) {
            return true;
        }
        mInstalledModules.remove(packageName);
        mActiveModules.removeAll(packageName);
        mModulesLoadedOk.remove(packageName);
        return false;
    };

    // Asked twice, as config.lua can rename the install: of the archive's file name, then of the
    // manifest's name. Empty means carry on.
    auto refusalFromAModuleUsingTheName = [this, thing, &aModuleIsUsingTheName](const QString& packageName) -> QString {
        // during profile loading the modules are expected to be listed already
        if ((thing == enums::PackageModuleType::ModuleFromUI) && !mIsProfileLoadingSequence && aModuleIsUsingTheName(packageName)) {
            //: %1 is the name of the module that is already installed
            return tr("Module \"%1\" is already installed. Please uninstall it first or choose a different name.").arg(packageName);
        }
        if ((thing == enums::PackageModuleType::ModuleFromScript) && (mActiveModules.contains(packageName))) {
            return qsl("module %1 is already installed").arg(packageName);
        }
        return QString();
    };

    // A package's scripts run while it is being read in and can ask to install it again (a self-reloading
    // module does, via the sync's reinstall); importing on top would duplicate every item, round after
    // round. Asked twice like the question above, and must be: reloadModule() reinstalls from the original
    // file, so a self-renamed module is re-read under a name its file name never mentions.
    auto refusalFromAnInstallStillReadingTheName = [this](const QString& packageName) -> QString {
        if (mPackagesBeingInstalled.contains(packageName)) {
            //: %1 is the name of the package or module that is already part-way through being installed
            return tr("\"%1\" is still being installed, so it cannot be installed again until that has finished.").arg(packageName);
        }
        return QString();
    };

    QString packageName = sanitizePackageName(fileName);
    if (nameIsAStepOutOfTheProfile(packageName)) {
        //: %1 is the file the user tried to install, which has no name of its own left once the folders it sits in and its extension are taken off
        return fail(tr("\"%1\" leaves no name to install it under. Please rename the file and try again.").arg(fileName));
    }
    if (const QString refusal = refusalFromAnInstallStillReadingTheName(packageName); !refusal.isEmpty()) {
        return fail(refusal);
    }
    // config.lua can rename the archive to anything, so a clash on its file name may not be real. An
    // archive that unpacks a folder is asked again once its manifest is read, and meanwhile unpacks beside
    // the clashing folder; a bare XML file has no manifest, so its answer here is final.
    const bool aManifestCouldStillRenameThis = packageUnpacksAFolder(fileName);
    QString crossKindRefusalOnTheFileName;
    if (thing != enums::PackageModuleType::Package) {
        // Uninstall removes items by name alone, so a name installed both ways loses both halves' items.
        // Only fresh installs are refused, as older saved profiles may hold the combination and must load.
        // Asked before the module question below, which reads the same items and can't tell whose they are.
        if (thing != enums::PackageModuleType::ModuleSync && !mIsProfileLoadingSequence && mInstalledPackages.contains(packageName)) {
            //: %1 is the name of the package that is already installed
            const QString refusal = tr("A package called \"%1\" is already installed. Please uninstall it first or choose a different name.").arg(packageName);
            if (!aManifestCouldStillRenameThis) {
                return fail(refusal);
            }
            crossKindRefusalOnTheFileName = refusal;
        }
        if ((thing == enums::PackageModuleType::ModuleSync) && (mActiveModules.contains(packageName))) {
            uninstallPackage(packageName, enums::PackageModuleType::ModuleSync);
        } else if (const QString refusal = refusalFromAModuleUsingTheName(packageName); !refusal.isEmpty()) {
            return fail(refusal);
        }
    } else {
        if (mInstalledPackages.contains(packageName)) {
            return fail(packageAlreadyInstalledReason(packageName));
        }
        if (!mIsProfileLoadingSequence && aModuleIsUsingTheName(packageName)) {
            //: %1 is the name of the module that is already installed
            const QString refusal = tr("A module called \"%1\" is already installed. Please uninstall it first or choose a different name.").arg(packageName);
            if (!aManifestCouldStillRenameThis) {
                return fail(refusal);
            }
            crossKindRefusalOnTheFileName = refusal;
        }
    }
    //the extra module check is needed here to prevent infinite loops from script loaded modules
    if (thing != enums::PackageModuleType::ModuleFromScript) {
        emit signal_editorCleanResetRequested();
    }
    QFile file2;
    auto noPackageFoundReason = [&fileName]() {
        return qsl("no package found in %1 - no Mudlet package file in it could be read").arg(fileName);
    };
    // Filled per XML file by the archive branch, reported once both branches are done.
    QStringList itemsWithErrors;
    QStringList itemsWithErrorNames;
    // Each file of it that did not load in full, with the reason, for the return value and install events
    QStringList loadErrors;
    // Asked of the reader, not the units: items another install filed under the name are not this one's
    bool anythingWasRead = false;
    bool fontsWereLoaded = false;
    // A package file that broke before anything could be read out of it would be listed, and saved into the
    // profile, with nothing in it. As nothing of it was applied, taking it back leaves nothing behind. One that
    // got as far as an item, a variable or a setting stays installed and is warned about, as that is in use.
    auto takeBackAPackageNothingWasReadFrom = [this](const QString& packageName) {
        mInstalledPackages.removeAll(packageName);
        // No item folders to take away: XMLimport removes the empty ones it made, and nothing filled any
        if (auto* fonts = FontManager::self()) {
            fonts->unloadFonts(getName(), packageName);
        }
        emit signal_editorCleanResetRequested();
        emit signal_packageListChanged();
    };
    auto nothingCouldBeReadReason = [](const QString& packageName, const QString& errorMsg) {
        //: %1 is the package name, %2 is the reason its contents could not be read
        return tr("the contents of package \"%1\" could not be read: %2").arg(packageName, errorMsg);
    };
    if (packageUnpacksAFolder(fileName)) {
        const QString _home = MudletApp::getMudletPath(enums::profileHomePath, getName());
        // A crash part-way through an install leaves the folder it unpacked into. Not while another install is under
        // way in this profile (the unpacking dialog pumps events), as the folder could be that one's.
        if (mPackageInstallsInProgress == 1) {
            for (const QFileInfo& unpackedBefore : QDir(_home).entryInfoList({qsl("mudlet-installing-*")}, QDir::Dirs | QDir::NoDotAndDotDot)) {
                // A package may be called this too, and its archive ship a marker of its own
                if (unpackedBefore.isSymLink() || mInstalledPackages.contains(unpackedBefore.fileName()) || mInstalledModules.contains(unpackedBefore.fileName())) {
                    continue;
                }
                const QString folder = unpackedBefore.absoluteFilePath();
                if (QFileInfo::exists(folder + QLatin1Char('/') + scmUnpackingMarker)) {
                    if (!removeDir(folder, folder)) {
                        // removeDir() may have taken the marker before it stopped, and the next install is to try again
                        QFile marker(folder + QLatin1Char('/') + scmUnpackingMarker);
                        if (!marker.open(QIODevice::WriteOnly)) {
                            qWarning() << "Host::installPackage() WARNING - could not mark" << folder << "to be cleared away again";
                        }
                        qWarning() << "Host::installPackage() WARNING - could not clear away" << folder << ", which an install that did not finish was unpacking into";
                    }
                } else if (thing != enums::PackageModuleType::ModuleSync && !mIsProfileLoadingSequence && QFileInfo::exists(folder + QLatin1Char('/') + scmReplacedMarker)) {
                    // Said when the user installs something, not for every package and module a profile loads
                    //: %1 is a folder in the profile holding files of the user's that could not be put back where they were after a package install was refused
                    postMessage(tr("[ WARN ]  - Some files that were in the way of a package could not be put back, and are in \"%1\".").arg(folder));
                }
            }
        }
        // A module sync and a profile load reinstall what the profile already has, which may predate this refusal
        const bool refuseTheProfilesOwnFolders = thing != enums::PackageModuleType::ModuleSync && !mIsProfileLoadingSequence;
        // Unpacking into a folder the other kind, or the profile itself, owns would overwrite its files, and the
        // rename below would carry it off - on a sync too. Such an archive unpacks beside it, moving in once its
        // manifest's name proves free. So does one whose folder is already there for any other reason - one an
        // uninstall left, say - or a refusal would leave the archive's files mixed into it. A sync and profile
        // loading reuse the module's own folder on purpose.
        const QString theFolderNamedAfterTheFile = MudletApp::getMudletPath(enums::profilePackagePath, getName(), packageName);
        const bool aFolderIsNamedAfterTheFile = refuseTheProfilesOwnFolders && QDir(theFolderNamedAfterTheFile).exists();
        const bool unpackBesideTheFolder = !crossKindRefusalOnTheFileName.isEmpty() || theProfileKeepsItsOwnDataIn(packageName) || aFolderIsNamedAfterTheFile;
        const QString _dest = unpackBesideTheFolder ? aFreshFolderToUnpackInto(_home) : theFolderNamedAfterTheFile;
        if (_dest.isEmpty()) {
            //: %1 is the folder of the profile in which a new folder to unpack the package into could not be made
            return fail(tr("could not make a folder in %1 to unpack the package into").arg(_home));
        }
        // home directory for the PROFILE
        const QDir _tmpDir(_home);
        // A sync or profile loading unpacks into the module's folder even when it is already there, and a refusal may
        // only take away a folder this install made, so this is asked before mkpath() below makes it
        const bool destinationAlreadyExisted = !unpackBesideTheFolder && QDir(_dest).exists();
        const bool mkpathSuccessful = _tmpDir.mkpath(_dest);
        if (!mkpathSuccessful) {
            return fail(qsl("could not create destination folder"));
        }
        QString folderThisInstallMade = destinationAlreadyExisted ? QString() : QDir(_dest).absolutePath();
        // Only ever remove the folder this install made: an archive can unpack straight into a folder that was
        // already here, such as an orphaned package's, and removeDir() takes everything below. The path check
        // is a backstop; sanitizePackageName() keeps the name to one path section today.
        auto discardTheFolderThisInstallMade = [this, &folderThisInstallMade, &_home]() {
            const QString profileHome = QDir(_home).absolutePath();
            if (folderThisInstallMade.isEmpty() || !folderThisInstallMade.startsWith(profileHome + QLatin1Char('/'))) {
                return false;
            }
            removeDir(folderThisInstallMade, folderThisInstallMade);
            return true;
        };
        const QStringList packageFileFilter{qsl("*.xml"), qsl("*.trigger")};
        // Opened as the import below opens them, so an archive that passes this is not then refused for want of one
        auto aPackageFileCanBeReadIn = [&packageFileFilter](const QDir& folder) {
            for (const QFileInfo& candidate : folder.entryInfoList(packageFileFilter, QDir::Files)) {
                QFile packageFile(candidate.absoluteFilePath());
                if (packageFile.open(QFile::ReadOnly | QFile::Text)) {
                    return true;
                }
            }
            return false;
        };
        bool movedIntoTheFolderInTheWay = false;
        QList<MovedArchiveEntry> archiveEntriesMovedIn;
        QString replacedFolder;
        auto putTheFolderInTheWayBack = [this, &movedIntoTheFolderInTheWay, &archiveEntriesMovedIn, &replacedFolder, &theFolderNamedAfterTheFile]() {
            const QStringList leftIn = undoMovingTheArchiveIn(archiveEntriesMovedIn);
            archiveEntriesMovedIn.clear();
            movedIntoTheFolderInTheWay = false;
            if (!leftIn.isEmpty()) {
                //: %1 is a folder that was already in the profile, %2 lists the files of a refused package that could not be taken back out of it
                postMessage(tr("[ WARN ]  - Some files of a refused package could not be taken back out of \"%1\": %2").arg(QDir(theFolderNamedAfterTheFile).absolutePath(), leftIn.join(qsl(", "))));
            }
            if (holdsAnythingButFolders(replacedFolder)) {
                qWarning() << "Host::installPackage() WARNING - keeping" << replacedFolder << ": it holds files that could not be put back where they were";
                //: %1 is a folder in the profile holding files of the user's that could not be put back where they were after a package install was refused
                postMessage(tr("[ WARN ]  - Some files that were in the way of a package could not be put back, and are in \"%1\".").arg(replacedFolder));
            } else {
                removeDir(replacedFolder, replacedFolder);
            }
        };

        // Not for script installs (quiet): the dialog steals window-manager focus from the
        // user's other applications (#9170). Nor for bundled or small archives, which
        // unzip in less time than the dialog takes to build and paint.
        if (thing != enums::PackageModuleType::ModuleFromUI && !quiet && !bundledPackage && QFileInfo(actualFileName).size() >= scmArchiveSizeWorthAnUnpackingDialog) {
            const QString message =
                    (thing != enums::PackageModuleType::Package) ? tr("Unpacking module:\n\"%1\"\nplease wait...").arg(packageName) : tr("Unpacking package:\n\"%1\"\nplease wait...").arg(packageName);
            emit signal_showUnpackingProgress(message, tr("Unpacking"));
            showedUnpackingDialog = true;
        }

        auto unzipSuccessful = utils::unzip(actualFileName, _dest, _tmpDir);

        if (showedUnpackingDialog) {
            emit signal_hideUnpackingProgress();
        }
        if (!unzipSuccessful) {
            discardTheFolderThisInstallMade();
            return fail(qsl("could not unzip package"));
        }

        // requirements for zip packages:
        // - packages must be compressed in zip format
        // - file extension should be .mpackage (though .zip is accepted)
        // - there can only be a single xml file per package
        // - the xml file must be located in the root directory of the zip package. example: myPack.zip contains: the folder images and the file myPack.xml

        QDir _dir(_dest);
        // readPackageConfig() files the archive's details under the name it reads, so a refused install must
        // restore them: otherwise the refusing package describes the rejected one, and an unreadable archive
        // leaves a never-installed name answering getPackageInfo() and listed in the package manager.
        const QMap<QString, QMap<QString, QString>> packageInfoBeforeConfig = mPackageInfo;
        const QMap<QString, QMap<QString, QString>> moduleInfoBeforeConfig = mModuleInfo;
        auto takeBackWhatTheManifestOverwrote = [&, this]() {
            mPackageInfo = packageInfoBeforeConfig;
            mModuleInfo = moduleInfoBeforeConfig;
            emit signal_packageUiChanged();
        };
        // before we start importing xmls in, see if the config.lua manifest file exists
        // - if it does, update the packageName from it
        auto refuseTheRenamedInstall = [&, this](const QString& reason) {
            takeBackWhatTheManifestOverwrote();
            discardTheFolderThisInstallMade();
            return fail(reason);
        };
        if (_dir.exists(qsl("config.lua"))) {
            // read in the new packageName from Lua. Should be expanded in future to whatever else config.lua will have
            QString whyTheManifestWasNotRead;
            readPackageConfig(_dir.absoluteFilePath(qsl("config.lua")), packageName, thing != enums::PackageModuleType::Package, &whyTheManifestWasNotRead);
            if (!whyTheManifestWasNotRead.isEmpty()) {
                // Carry on - the contents still work - but it lands under its file name with no author, version
                // or description, so name-based uninstall, repository updates and dependants stop matching it.
                qWarning() << "Host::installPackage() could not read the manifest of" << fileName << ":" << whyTheManifestWasNotRead;
                // Said even to a quiet caller, as the install succeeds and the return value does not carry it. Not
                // for a module sync, which reinstalls on every save and reloadModule() and would repeat it forever.
                if (problems) {
                    //: Part of an error saying what of an installed package does not work; %1 is the error its config.lua gave
                    problems->append(tr("its config.lua could not be read, so it was installed under its file's name: %1").arg(whyTheManifestWasNotRead));
                }
                if (thing != enums::PackageModuleType::ModuleSync) {
                    //: %1 is the name the package is being installed under, %2 is the error its config.lua gave
                    postMessage(tr("[ WARN ]  - The config.lua of \"%1\" could not be read, so it is being installed under that name with no details: %2").arg(packageName, whyTheManifestWasNotRead));
                }
            }
        }
        if (nameIsAStepOutOfTheProfile(packageName)) {
            //: %1 is the name the package's config.lua asked to be installed under
            return refuseTheRenamedInstall(tr("The config.lua of this package asks to be installed as \"%1\", which is not a name a package can have.").arg(packageName));
        }
        // Refused even while the profile has no such folder yet: map, current and media are only made when first
        // needed, and a package let in first would share the folder from then on - uninstallPackage() leaves it
        // be, so the package could never be installed again, and purgeMediaCache() would empty it.
        if (refuseTheProfilesOwnFolders && theProfileKeepsItsOwnDataIn(packageName)) {
            // Renaming the archive only helps when the name came from its file name and not its config.lua
            const QString manifest = _dir.absoluteFilePath(qsl("config.lua"));
            if (QFileInfo::exists(manifest) && !getPackageConfig(manifest, thing != enums::PackageModuleType::Package).isEmpty()) {
                //: %1 is the name the package's config.lua asks to be installed under, which is also the name of a folder Mudlet keeps the profile's own files in, such as its maps or logs
                return refuseTheRenamedInstall(tr("The config.lua of this package asks to be installed as \"%1\", but the profile keeps its own files in the folder of that name.").arg(packageName));
            }
            //: %1 is the name the package would be installed under, which is also the name of a folder Mudlet keeps the profile's own files in, such as its maps or logs
            return refuseTheRenamedInstall(
                    tr("A package cannot be installed as \"%1\", as the profile keeps its own files in the folder of that name. Please rename it and try again.").arg(packageName));
        }
        // The name is settled now and config.lua may have changed it, so clashes are answered here (an
        // archive with no manifest gets the same answer as above). Before the per-kind checks and before
        // anything is made: a name still being read in has an importer holding items the sync below removes.
        if (const QString refusal = refusalFromAnInstallStillReadingTheName(packageName); !refusal.isEmpty()) {
            return refuseTheRenamedInstall(refusal);
        }
        if (thing != enums::PackageModuleType::Package) {
            if (thing != enums::PackageModuleType::ModuleSync && !mIsProfileLoadingSequence && mInstalledPackages.contains(packageName)) {
                //: %1 is the name of the package that is already installed
                return refuseTheRenamedInstall(tr("A package called \"%1\" is already installed. Please uninstall it first or choose a different name.").arg(packageName));
            }
            // Before the sync below, which removes the module using the name by name alone, so refusing
            // afterwards would leave that module empty.
            if (const QString refusal = refusalFromAModuleUsingTheName(packageName); !refusal.isEmpty()) {
                return refuseTheRenamedInstall(refusal);
            }
            if (mActiveModules.contains(packageName)) {
                uninstallPackage(packageName, enums::PackageModuleType::ModuleSync);
            }
        } else {
            if (mInstalledPackages.contains(packageName)) {
                // cleanup and quit if already installed
                return refuseTheRenamedInstall(packageAlreadyInstalledReason(packageName));
            }
            if (!mIsProfileLoadingSequence && aModuleIsUsingTheName(packageName)) {
                //: %1 is the name of the module that is already installed
                return refuseTheRenamedInstall(tr("A module called \"%1\" is already installed. Please uninstall it first or choose a different name.").arg(packageName));
            }
        }
        // continuing, so update the folder name on disk
        const QString newpath(qsl("%1/%2").arg(_home, packageName));
        if (unpackBesideTheFolder) {
            QFile::remove(_dir.absoluteFilePath(scmUnpackingMarker));
        }
        // Nothing to move, and renaming a folder onto itself fails and would trip the check below
        if (QDir(newpath).absolutePath() != _dir.absolutePath()) {
            bool movedIntoPlace = _dir.rename(_dir.absolutePath(), newpath);
            // An imported profile keeps a module's archive in the folder the module unpacks into, so replacing
            // that folder would delete the archive along with it
            const bool reloadingFromAnArchiveInItsFolder =
                    thing == enums::PackageModuleType::ModuleSync && QFileInfo(actualFileName).canonicalFilePath().startsWith(QDir(newpath).canonicalPath() + QLatin1Char('/'));
            if (!movedIntoPlace && !reloadingFromAnArchiveInItsFolder && thing == enums::PackageModuleType::ModuleSync && moduleInfoBeforeConfig.contains(packageName)) {
                // A sync's uninstall leaves the module's folder for the reinstall to overwrite, but a self-renamed
                // module unpacks under its file name and last time's folder blocks its rename: the old folder
                // would be imported, the new files left behind for good, and updates never taken up. Checked
                // against mModuleInfo from before config.lua, so only a folder the profile already knew as this
                // module's is replaced - a freshly requested name could be the profile's own "map" or "log".
                const QString theModulesFolderFromLastTime = QDir(newpath).absolutePath();
                if (theModulesFolderFromLastTime.startsWith(QDir(_home).absolutePath() + QLatin1Char('/')) && !theProfileKeepsItsOwnDataIn(packageName)) {
                    removeDir(theModulesFolderFromLastTime, theModulesFolderFromLastTime);
                    movedIntoPlace = _dir.rename(_dir.absolutePath(), newpath);
                }
            }
            // A folder named after the archive's file that nothing installed owns is left over - a crash before the
            // profile was saved, an uninstall that could not remove every file - and the archive is moved into it as
            // unzipping into it would have, but only once it has proved to hold a package, so a refusal leaves the
            // folder as it was. Moved rather than swapped in: on Windows a folder with a file still open cannot be
            // renamed, and that open file is the usual reason an uninstall left the folder.
            const bool aFolderNamedAfterTheFileIsInTheWay =
                    !movedIntoPlace && aFolderIsNamedAfterTheFile && crossKindRefusalOnTheFileName.isEmpty() && QDir(newpath).absolutePath() == QDir(theFolderNamedAfterTheFile).absolutePath();
            if (aFolderNamedAfterTheFileIsInTheWay) {
                if (!aPackageFileCanBeReadIn(_dir)) {
                    return refuseTheRenamedInstall(noPackageFoundReason());
                }
                replacedFolder = aFreshFolderToUnpackInto(_home, scmReplacedMarker);
                if (replacedFolder.isEmpty()) {
                    //: %1 is the folder of the profile in which a new folder to unpack the package into could not be made
                    return refuseTheRenamedInstall(tr("could not make a folder in %1 to unpack the package into").arg(_home));
                }
                // Marked again, so a crash before the install is done leaves the unpacking folder to be cleared away
                QFile marker(_dir.absoluteFilePath(scmUnpackingMarker));
                if (!marker.open(QIODevice::WriteOnly)) {
                    qWarning() << "Host::installPackage() WARNING - could not mark" << _dir.absolutePath() << "as being unpacked into";
                }
                // Windows cannot delete a file that is still open, and a refusal below removes this folder
                marker.close();
                movedIntoTheFolderInTheWay = true;
                if (!moveTheArchiveInto(_dir.absolutePath(), QDir(theFolderNamedAfterTheFile).absolutePath(), QDir(replacedFolder).absolutePath(), archiveEntriesMovedIn)) {
                    putTheFolderInTheWayBack();
                    //: %1 is the name of the package, which could not be moved into the folder of the same name that was already in the profile
                    return refuseTheRenamedInstall(tr("could not move the files of package \"%1\" into the folder of that name already in the profile").arg(packageName));
                }
            }
            if (movedIntoPlace) {
                if (!folderThisInstallMade.isEmpty()) {
                    folderThisInstallMade = QDir(newpath).absolutePath();
                }
            } else if (movedIntoTheFolderInTheWay) {
                // folderThisInstallMade stays the emptied unpacking folder: the one the archive is now in was there before
            } else if (thing != enums::PackageModuleType::ModuleSync && !mIsProfileLoadingSequence) {
                // A folder already at the name config.lua asks for makes the rename fail, and going on would import
                // its XML under this package's name and report success - a stranger's package passing as this one.
                //: %1 is the name the package's config.lua asks to be installed under
                return refuseTheRenamedInstall(
                        tr("A folder called \"%1\" is already in the profile, so the package could not be put in place. Please remove or rename that folder first.").arg(packageName));
            } else {
                // Going on reads the folder in the way, so the one just unpacked would be orphaned
                discardTheFolderThisInstallMade();
                // Only a module an older Mudlet let in under the name of a profile folder gets here with that name.
                // Its files have always been unpacked straight into that folder, so that is where it is brought up
                // to date - left alone, it would never take up a newer archive. The same goes for reloading a
                // module whose archive is in its folder.
                if ((theProfileKeepsItsOwnDataIn(packageName) || reloadingFromAnArchiveInItsFolder) && !utils::unzip(actualFileName, newpath + QLatin1Char('/'), _tmpDir)) {
                    qWarning() << "Host::installPackage() WARNING - could not unpack" << actualFileName << "over the files of" << packageName << "in" << newpath;
                }
            }
        }
        _dir = QDir(newpath);
        // make any fonts in the package available to Mudlet for use - before the
        // XML below is imported, because the scripts in it run as they are read
        // in and one of them may well want to use a font the package brought.
        // A module sync too: the archive it unpacks can be a newer version with
        // fonts of its own. Its old fonts are dropped first, as a file already
        // registered is skipped by its path even when the unzip rewrote it with
        // another font.
        if (thing == enums::PackageModuleType::ModuleSync) {
            if (auto* fonts = FontManager::self()) {
                fonts->unloadFonts(getName(), packageName);
            }
        }
        fontsWereLoaded = installPackageFonts(packageName);
        const QFileInfoList entries = _dir.entryInfoList(packageFileFilter, QDir::Files);
        // Case aside, as a file system that ignores it keeps the name of a file the archive overwrote
        const QStringList theArchivesOwnPackageFiles = packageFilesInTheArchive(actualFileName);
        bool registeredFromArchive = false;
        bool aPackageFileWasReadWhole = false;
        QStringList packageFileErrors;
        for (auto& entry : entries) {
            if (!theArchivesOwnPackageFiles.contains(entry.fileName(), Qt::CaseInsensitive)) {
                // Another package's file left in the folder would otherwise be read in as part of this one
                qWarning() << "Host::installPackage() WARNING - not reading in" << entry.absoluteFilePath() << "as part of" << packageName << ": it is not in the archive";
                continue;
            }
            file2.setFileName(entry.absoluteFilePath());
            if (!file2.open(QFile::ReadOnly)) {
                qWarning() << "Host: failed to open file for reading:" << entry.absoluteFilePath() << file2.errorString();
                continue;
            }
            registeredFromArchive = true;
            XMLimport reader(this);
            if (thing != enums::PackageModuleType::Package) {
                QStringList moduleEntry;
                moduleEntry << fileName;
                moduleEntry << qsl("0");
                mInstalledModules[packageName] = moduleEntry;
                mActiveModules.append(packageName);
            } else {
                mInstalledPackages.append(packageName);
            }
            mPackagesBeingInstalled.push(packageName);
            auto [success, errorMsg] = reader.importPackage(&file2, packageName, static_cast<int>(thing));
            mPackagesBeingInstalled.pop();
            anythingWasRead = anythingWasRead || reader.readAnything();
            itemsWithErrors << reader.itemsWithErrors();
            itemsWithErrorNames << reader.itemsWithErrorNames();
            if (thing != enums::PackageModuleType::Package) {
                if (success) {
                    mModulesLoadedOk.insert(packageName);
                } else {
                    if (problems) {
                        //: Part of an error saying what of an installed package or module does not work; %1 is why a file of it could not be read through
                        problems->append(tr("not all of it could be read: %1").arg(errorMsg));
                    }
                    qWarning() << "Host::installPackage() WARNING - failed to load module" << packageName << ":" << errorMsg;
                    postMessage(tr("[ WARN ]  - Failed to load module \"%1\": %2").arg(packageName, errorMsg));
                    loadErrors << qsl("%1/%2: %3").arg(packageName, entry.fileName(), errorMsg);
                }
            } else if (!success) {
                packageFileErrors << errorMsg;
                loadErrors << qsl("%1/%2: %3").arg(packageName, entry.fileName(), errorMsg);
            } else {
                aPackageFileWasReadWhole = true;
            }
            file2.close();
        }
        // Decided once every file has been tried: they are read in the order of their names, so a stray file
        // that cannot be read would otherwise turn the package away or not depending on what it is called. A file
        // read through without a fault is the package, even when it holds nothing.
        if (!packageFileErrors.isEmpty() && !anythingWasRead && !aPackageFileWasReadWhole) {
            takeBackAPackageNothingWasReadFrom(packageName);
            takeBackWhatTheManifestOverwrote();
            if (!discardTheFolderThisInstallMade()) {
                qWarning() << "Host::installPackage() WARNING - refused" << fileName << "as package" << packageName << "but leaving" << _dir.absolutePath() << "alone: this install did not make it";
            }
            return fail(nothingCouldBeReadReason(packageName, packageFileErrors.constFirst()));
        }
        // What was read out of its files is already running, so the package stays installed
        for (const QString& errorMsg : std::as_const(packageFileErrors)) {
            if (problems) {
                //: Part of an error saying what of an installed package or module does not work; %1 is why a file of it could not be read through
                problems->append(tr("not all of it could be read: %1").arg(errorMsg));
            }
            qWarning() << "Host::installPackage() WARNING - failed to load package" << packageName << ":" << errorMsg;
            //: %1 is the package name, %2 is the reason its contents could not be read
            postMessage(tr("[ WARN ]  - Failed to load package \"%1\": %2").arg(packageName, errorMsg));
        }

        // Registering the package is this loop's job, so an archive that holds no
        // package XML that could be read is not installed anywhere: it would be
        // missing from getPackages()/getModules(), uninstallPackage() would refuse
        // it, and the folder it was just unpacked into would stay in the profile
        // for good (#9654). Take that folder away again and say so. Asking the
        // loop whether it registered anything, rather than asking
        // mInstalledPackages/mInstalledModules afterwards, is what makes this hold
        // for a module whose name is already in mInstalledModules on the way in
        // (profile loading, and installModule() over a stale entry, both do that).
        if (!registeredFromArchive) {
            // the fonts were registered up front for the scripts' sake, and nothing
            // got installed that could own them - take them back out again
            if (auto* fonts = FontManager::self()) {
                fonts->unloadFonts(getName(), packageName);
            }
            takeBackWhatTheManifestOverwrote();
            if (movedIntoTheFolderInTheWay) {
                putTheFolderInTheWayBack();
            }
            if (!discardTheFolderThisInstallMade()) {
                qWarning() << "Host::installPackage() WARNING - refused" << fileName << "as package" << packageName << "but leaving" << _dir.absolutePath() << "alone: this install did not make it";
            }
            return fail(noPackageFoundReason());
        }
        if (movedIntoTheFolderInTheWay) {
            for (const QString& emptied : {folderThisInstallMade, replacedFolder}) {
                if (!removeDir(emptied, emptied)) {
                    qWarning() << "Host::installPackage() WARNING - could not remove" << emptied << "after installing" << packageName;
                }
            }
        }
    } else {
        file2.setFileName(fileName);
        if (!file2.open(QFile::ReadOnly)) {
            return fail(qsl("could not open the package file: %1").arg(file2.errorString()));
        }
        XMLimport reader(this);
        if (thing != enums::PackageModuleType::Package) {
            QStringList moduleEntry;
            moduleEntry << fileName;
            moduleEntry << qsl("0");
            mInstalledModules[packageName] = moduleEntry;
            mActiveModules.append(packageName);
        } else {
            mInstalledPackages.append(packageName);
        }
        mPackagesBeingInstalled.push(packageName);
        auto [success, errorMsg] = reader.importPackage(&file2, packageName, static_cast<int>(thing));
        mPackagesBeingInstalled.pop();
        anythingWasRead = reader.readAnything();
        itemsWithErrors << reader.itemsWithErrors();
        itemsWithErrorNames << reader.itemsWithErrorNames();
        if (thing != enums::PackageModuleType::Package) {
            if (success) {
                mModulesLoadedOk.insert(packageName);
            } else {
                if (problems) {
                    //: Part of an error saying what of an installed package or module does not work; %1 is why a file of it could not be read through
                    problems->append(tr("not all of it could be read: %1").arg(errorMsg));
                }
                qWarning() << "Host::installPackage() WARNING - failed to load module" << packageName << ":" << errorMsg;
                postMessage(tr("[ WARN ]  - Failed to load module \"%1\": %2").arg(packageName, errorMsg));
                loadErrors << qsl("%1: %2").arg(packageName, errorMsg);
            }
        } else if (!success && !anythingWasRead) {
            file2.close();
            takeBackAPackageNothingWasReadFrom(packageName);
            return fail(nothingCouldBeReadReason(packageName, errorMsg));
        } else if (!success) {
            if (problems) {
                //: Part of an error saying what of an installed package or module does not work; %1 is why a file of it could not be read through
                problems->append(tr("not all of it could be read: %1").arg(errorMsg));
            }
            qWarning() << "Host::installPackage() WARNING - failed to load package" << packageName << ":" << errorMsg;
            //: %1 is the package name, %2 is the reason its contents could not be read
            postMessage(tr("[ WARN ]  - Failed to load package \"%1\": %2").arg(packageName, errorMsg));
            loadErrors << qsl("%1: %2").arg(packageName, errorMsg);
        }
        file2.close();
    }
    // An item whose Lua or pattern fails is kept for fixing in the editor and the install goes on. importPackage()
    // only answers for the XML, so without this a broken package looks healthy to the player, the caller
    // and install-event handlers.
    const QString itemErrors = itemsWithErrors.join(qsl("; "));
    if (!itemErrors.isEmpty()) {
        qWarning() << "Host::installPackage() WARNING - parts of" << packageName << "did not work:" << itemErrors;
        // Only for an install a person asked for and is watching, as with fail(), and never while a profile
        // opens: installModulesList() reinstalls every module then, so it would repeat every launch at someone
        // who may not own the module. Quiet callers get the reason in the return value and the install event.
        const bool sayItOnTheConsole = !quiet && !mIsProfileLoadingSequence;
        // Only the names: the errors are for the item's author, and are shown in the editor, the return
        // value and the install event.
        const QString itemNames = itemsWithErrorNames.join(qsl("\", \""));
        switch (thing) {
        case enums::PackageModuleType::Package:
            if (sayItOnTheConsole) {
                //: %1 is the package name; %2 is the names of the parts of it that are not working, separated by ", " and each already in its own pair of quotes
                postMessage(tr("[ WARN ]  - Package \"%1\" was installed, but these parts of it are not working: \"%2\". Open them in the editor to see why.").arg(packageName, itemNames));
            }
            break;
        case enums::PackageModuleType::ModuleFromUI:
        case enums::PackageModuleType::ModuleFromScript:
            if (sayItOnTheConsole) {
                //: %1 is the module name; %2 is the names of the parts of it that are not working, separated by ", " and each already in its own pair of quotes
                postMessage(tr("[ WARN ]  - Module \"%1\" was installed, but these parts of it are not working: \"%2\". Open them in the editor to see why.").arg(packageName, itemNames));
            }
            break;
        case enums::PackageModuleType::ModuleSync:
            // Silent, as in fail(): a sync reinstalls on every save and reloadModule(). The return value
            // and install event still carry the reason.
            break;
        }
    }
    emit signal_editorCleanResetRequested();
    // reorder permanent and temporary triggers: perm first, temp second
    mTriggerUnit.reorderTriggersAfterPackageImport();

    // A module whose XML stopped part-way still runs what was read before the break, and the fonts it
    // brought, so its handlers hear of it, with the load errors alongside any item's. Only one that brought
    // in nothing goes unannounced.
    const bool moduleLoadedNothing = thing != enums::PackageModuleType::Package && !mModulesLoadedOk.contains(packageName) && !anythingWasRead && !fontsWereLoaded;
    QStringList allErrors;
    if (!itemErrors.isEmpty()) {
        allErrors << itemErrors;
    }
    allErrors << loadErrors;
    const QString eventErrors = allErrors.join(qsl("; "));
    // An install undone before its events went out is not announced, as its errors are stale by then. A
    // ModuleSync removal is half of a reload that puts the same module straight back, so it does not count.
    const quint64 removalsBeforeThisInstall = mRemovalsOf.value(packageName);

    // Defer raising install events until the next event loop iteration
    // This ensures all package installation is complete (including variable loading)
    // before event handlers execute, preventing Lua state corruption. Kept queued
    // for the ordering the deferred-uninstall drain below depends on, too.
    QTimer::singleShot(0ms, this, [this, guard = QPointer<Host>(this), thing, packageName, fileName, moduleLoadedNothing, eventErrors, removalsBeforeThisInstall]() {
        // The queued call can still be delivered once this Host has been
        // destroyed - the profile save queued the same way was #9653 - and the
        // isClosingDown() check below would then be read off freed memory. The
        // guard lives in the queued call rather than in the Host, so it is safe
        // to ask and is null by then:
        if (!guard) {
            return;
        }
        // Don't raise events if Host is shutting down to avoid handlers executing during teardown
        if (isClosingDown()) {
            return;
        }

        // A script may have uninstalled it again before this was delivered, or a handler of the first event
        auto stillInstalled = [this, thing, packageName, removalsBeforeThisInstall]() {
            const bool listed = thing == enums::PackageModuleType::Package ? mInstalledPackages.contains(packageName) : mInstalledModules.contains(packageName);
            return listed && mRemovalsOf.value(packageName) == removalsBeforeThisInstall;
        };
        if (moduleLoadedNothing || !stillInstalled()) {
            return;
        }

        // raise 2 events - a generic one and a more detailed one to serve both
        // a simple need ("I just want the install event") and a more specific need
        // ("I specifically need to know when the module was synced")
        TEvent genericInstallEvent{};
        genericInstallEvent.mArgumentList.append(QLatin1String("sysInstall"));
        genericInstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        genericInstallEvent.mArgumentList.append(packageName);
        genericInstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        // Only added when there are errors, so handlers declaring the usual arguments are unaffected
        if (!eventErrors.isEmpty()) {
            genericInstallEvent.mArgumentList.append(eventErrors);
            genericInstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        }
        raiseEvent(genericInstallEvent);
        if (!stillInstalled()) {
            return;
        }

        TEvent detailedInstallEvent{};
        switch (thing) {
        case enums::PackageModuleType::Package:
            detailedInstallEvent.mArgumentList.append(QLatin1String("sysInstallPackage"));
            break;
        case enums::PackageModuleType::ModuleFromUI:
            detailedInstallEvent.mArgumentList.append(QLatin1String("sysInstallModule"));
            break;
        case enums::PackageModuleType::ModuleSync:
            detailedInstallEvent.mArgumentList.append(QLatin1String("sysSyncInstallModule"));
            break;
        case enums::PackageModuleType::ModuleFromScript:
            detailedInstallEvent.mArgumentList.append(QLatin1String("sysLuaInstallModule"));
            break;
        }
        detailedInstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        detailedInstallEvent.mArgumentList.append(packageName);
        detailedInstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        detailedInstallEvent.mArgumentList.append(fileName);
        detailedInstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        if (!eventErrors.isEmpty()) {
            detailedInstallEvent.mArgumentList.append(eventErrors);
            detailedInstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        }
        raiseEvent(detailedInstallEvent);
    });

    // Queued behind the install events, the outermost install's included: putting a font back runs every
    // profile's sysSettingChanged handlers, which must not hear of it before sysInstall. A sync brings no fonts.
    if (thing != enums::PackageModuleType::ModuleSync) {
        mDisplayFontRestoreOwed = true;
    }
    if (mPackagesBeingInstalled.isEmpty() && std::exchange(mDisplayFontRestoreOwed, false)) {
        // Not this Host as the context: the restore is for every profile, and this one may close first
        QTimer::singleShot(0ms, QCoreApplication::instance(), []() {
            restoreMissingDisplayFonts();
        });
    }

    // An install's script asked to remove the package being read in. Queued after the install events so
    // handlers hear sysInstall before sysUninstall: zero timers fire in registration order, which Qt does
    // but doesn't promise, so Package_spec.lua pins it. Only once the install stack is empty, or a nested
    // install would run a removal owed to the outer one before its sysInstall. The snapshot keeps a drain
    // from carrying a later one's work.
    if (mPackagesBeingInstalled.isEmpty() && !mUninstallsDeferredByAnInstall.isEmpty()) {
        const auto deferred = mUninstallsDeferredByAnInstall;
        mUninstallsDeferredByAnInstall.clear();
        QTimer::singleShot(0ms, this, [this, guard = QPointer<Host>(this), deferred]() {
            // As above: the queued call can arrive after this Host is destroyed.
            if (!guard) {
                return;
            }
            runUninstallsDeferredByAnInstall(deferred);
        });
    }

    emit signal_packageListChanged();

    // Save profile to ensure modules persist and appear in module manager
    if (thing != enums::PackageModuleType::Package) {
        // Use a timer to save profile after module installation completes
        mDeferredSaveTimer.start(100ms);
    } else if (!mIsProfileLoadingSequence) {
        // Not saved on the spot: a save in flight puts the next install off until
        // it finishes, so a batch of installs would queue behind one save each
        mDeferredSaveTimer.start(0ms);
    }

    return {true, eventErrors};
}


QString Host::sanitizePackageName(const QString packageName) const
{
    // Removing an ending can expose another (".x.zipml" loses ".zip" to become ".xml"), so repeat until a
    // pass finds nothing. This runs at several levels of an install, and the install name and details
    // name must agree or the details are left where no uninstall looks. Each pass shortens, so it ends.
    QString tempName = packageName;
    QString beforeThisPass;
    while (tempName != beforeThisPass) {
        beforeThisPass = tempName;
        tempName = tempName.section(qsl("/"), -1);
        tempName.remove(qsl(".trigger"), Qt::CaseInsensitive);
        tempName.remove(qsl(".xml"), Qt::CaseInsensitive);
        tempName.remove(qsl(".zip"), Qt::CaseInsensitive);
        tempName.remove(qsl(".mpackage"), Qt::CaseInsensitive);
        tempName.remove(QLatin1Char('\\'));
    }
    return tempName;
}

// credit: http://john.nachtimwald.com/2010/06/08/qt-remove-directory-and-its-contents/
bool Host::removeDir(const QString& dirName, const QString& originalPath)
{
    bool result = true;
    const QDir dir(dirName);
    if (dir.exists(dirName)) {
        for (QFileInfo const& info : dir.entryInfoList(QDir::NoDotAndDotDot | QDir::System | QDir::Hidden | QDir::AllDirs | QDir::Files, QDir::DirsFirst)) {
            // prevent recursion outside of the original branch - a link to a folder is removed, never followed
            if (info.isDir() && !info.isSymLink() && !info.isJunction() && info.absoluteFilePath().startsWith(originalPath)) {
                result = removeDir(info.absoluteFilePath(), originalPath);
            } else {
                // Windows removes a link to a folder as a folder
                result = QFile::remove(info.absoluteFilePath()) || ((info.isSymLink() || info.isJunction()) && dir.rmdir(info.absoluteFilePath()));
            }

            if (!result) {
                return result;
            }
        }
        result = dir.rmdir(dirName);
    }

    return result;
}

QSet<QString> Host::packagesOwningChunk(const QString& chunkName)
{
    // A file loaded with dofile() or require() is named "@" and its path
    if (chunkName.startsWith(QLatin1Char('@'))) {
        const QString package = packageOwningFile(chunkName.mid(1));
        return package.isEmpty() ? QSet<QString>() : QSet<QString>{package};
    }

    QSet<QString> owners;
    for (const ChunkItem& item : itemsOfChunk(chunkName)) {
        owners.insert(item.package);
    }
    return owners;
}

std::optional<Host::ChunkItem> Host::itemOfChunk(const QString& chunkName, const QStringList& packages)
{
    const QList<ChunkItem> items = itemsOfChunk(chunkName);
    const auto found = std::find_if(items.cbegin(), items.cend(), [&packages](const ChunkItem& item) {
        return packages.isEmpty() ? item.package.isEmpty() : packages.contains(item.package);
    });
    if (found != items.cend()) {
        return *found;
    }
    // Dragged into or out of a package since its code ran
    return items.size() == 1 ? std::optional<ChunkItem>(items.constFirst()) : std::nullopt;
}

QList<Host::ChunkItem> Host::itemsOfChunk(const QString& chunkName)
{
    // A file's "@" and path never make one of the kinds below
    const qsizetype separator = chunkName.indexOf(qsl(": "));
    if (separator < 0) {
        return {};
    }
    const QStringView kind = QStringView(chunkName).left(separator);
    const QString name = chunkName.mid(separator + 2);

    QList<ChunkItem> items;
    // Disabled items count: their code may already have run, and permScript()
    // makes them disabled. Items with no code, like a package's folder, do not.
    auto addItem = [&items](const EditorViewType view, auto* item) {
        if (!item || item->isTemporary() || item->getScript().isEmpty()) {
            return;
        }
        auto* root = item;
        while (root->getParent()) {
            root = root->getParent();
        }
        items.append({view, item->getID(), root->mPackageName});
    };

    if (kind == u"Script") {
        for (const int id : mScriptUnit.findItems(name)) {
            addItem(EditorViewType::cmScriptView, mScriptUnit.getScript(id));
        }
    } else if (kind == u"Trigger") {
        for (const int id : mTriggerUnit.findItems(name)) {
            addItem(EditorViewType::cmTriggerView, mTriggerUnit.getTrigger(id));
        }
    } else if (kind == u"Alias") {
        for (const int id : mAliasUnit.findItems(name, true, true)) {
            addItem(EditorViewType::cmAliasView, mAliasUnit.getAlias(id));
        }
    } else if (kind == u"Timer") {
        for (const int id : mTimerUnit.findItems(name)) {
            addItem(EditorViewType::cmTimerView, mTimerUnit.getTimer(id));
        }
    } else if (kind == u"Key") {
        for (const int id : mKeyUnit.findItems(name, true, true)) {
            addItem(EditorViewType::cmKeysView, mKeyUnit.getKey(id));
        }
    } else if (kind == u"Button") {
        for (const int id : mActionUnit.findItems(name)) {
            addItem(EditorViewType::cmActionView, mActionUnit.getAction(id));
        }
    }
    return items;
}

static QMap<QString, QString> packageOrModuleInfo(const Host& host, const QString& name)
{
    // As the package exporter reads them for a name that is both
    return host.mPackageInfo.contains(name) ? host.mPackageInfo.value(name) : host.mModuleInfo.value(name);
}

bool Host::packageDeclaresMobile(const QString& name) const
{
    const QString value = packageOrModuleInfo(*this, name).value(qsl("mobile")).trimmed();
    return !value.compare(qsl("yes"), Qt::CaseInsensitive) || !value.compare(qsl("true"), Qt::CaseInsensitive);
}

QStringList Host::packageDependencies(const QString& name) const
{
    QStringList dependencies;
    // The package exporter joins them with commas
    for (const QString& dependency : packageOrModuleInfo(*this, name).value(qsl("dependencies")).split(QLatin1Char(','))) {
        if (const QString trimmed = dependency.trimmed(); !trimmed.isEmpty()) {
            dependencies << trimmed;
        }
    }
    return dependencies;
}

QString Host::packageOwningFile(const QString& fileName)
{
    // Only the folder Mudlet unpacked a package into: a module file can sit
    // anywhere, and the folder around it may hold the player's own Lua
#if defined(Q_OS_WINDOWS) || defined(Q_OS_MACOS)
    const Qt::CaseSensitivity caseSensitivity = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity caseSensitivity = Qt::CaseSensitive;
#endif
    auto canonical = [](const QString& path) {
        const QString resolved = QFileInfo(path).canonicalFilePath();
        return resolved.isEmpty() ? QDir::cleanPath(QDir(path).absolutePath()) : resolved;
    };
    const QString path = canonical(QDir::fromNativeSeparators(fileName));
    const QString profileHome = canonical(MudletApp::getMudletPath(enums::profileHomePath, getName())) + QLatin1Char('/');
    if (!path.startsWith(profileHome, caseSensitivity)) {
        return {};
    }
    const QString folder = path.mid(profileHome.size()).section(QLatin1Char('/'), 0, 0);
    QStringList candidates = mInstalledPackages;
    candidates << mInstalledModules.keys();
    for (const QString& name : candidates) {
        if (!name.compare(folder, caseSensitivity)) {
            return name;
        }
    }
    return {};
}

void Host::removePackageInfo(const QString& packageName, const bool isModule)
{
    if (isModule) {
        mModuleInfo.remove(packageName);
    } else {
        mPackageInfo.remove(packageName);
    }
    emit signal_packageUiChanged();
}

// This may be called by installPackage(...) in that case however it will have
// module == 2 and in THAT situation it will NOT RE-invoke installPackage(...)
// again - Slysven
bool Host::uninstallPackage(const QString& packageName, enums::PackageModuleType thing, const bool waitOutASave)
{
    //     As with the installPackage, the module codes are:
    //     0=package, 1=uninstall from dialog, 2=uninstall due to module syncing,
    //     3=uninstall from a script

    bool isModule = thing != enums::PackageModuleType::Package;
    const auto installed = [&] {
        return isModule ? mInstalledModules.contains(packageName) : mInstalledPackages.contains(packageName);
    };
    if (!installed()) {
        return false;
    }

    // The user's own items carry no package name, so the units below would remove every one of them. Only a
    // hand-edited or old profile save can list a nameless package, so it is just forgotten.
    if (packageName.isEmpty()) {
        if (currentlySavingProfile()) {
            return false;
        }
        if (isModule) {
            mInstalledModules.remove(packageName);
            mModulesLoadedOk.remove(packageName);
            mActiveModules.removeAll(packageName);
        } else {
            mInstalledPackages.removeAll(packageName);
        }
        mDeferredSaveTimer.start(0ms);
        emit signal_packageListChanged();
        return true;
    }

    // A package's scripts run while it is being read in and may ask to uninstall it. Removing its items now
    // would free ones the importer still holds, so note the request and carry it out after the install.
    // Before the save guard: noting touches nothing a save reads, and the drain waits any save out itself.
    if (mPackagesBeingInstalled.contains(packageName)) {
        // A sync removal is half of a take-apart-and-reinstall that runs straight away and ignores the
        // answer, so deferring it would remove the fresh copy. Refusing frees nothing of the module.
        if (thing == enums::PackageModuleType::ModuleSync) {
            qWarning() << "Host::uninstallPackage() WARNING - refusing to sync-remove" << packageName << "while its own install is still reading it in.";
            return false;
        }
        const DeferredUninstall request{packageName, thing};
        // One removal per request. Keyed on the pair: a profile saved before installPackage() refused it can
        // hold a name as both package and module.
        if (!mUninstallsDeferredByAnInstall.contains(request)) {
            mUninstallsDeferredByAnInstall.append(request);
        }
        qDebug().nospace() << "Host::uninstallPackage() INFO - holding the removal of \"" << packageName << "\" over until the install that is still reading it in has finished.";
        return true;
    }

    // Don't remove items from under a running profile save
    if (currentlySavingProfile()) {
        // Not from the save's own module sync, which cannot finish until this returns, nor from a close,
        // whose final save would then keep what this removes from disk
        if (!waitOutASave || syncingModulesAfterSave() || closeStarted()) {
            return false;
        }
        waitForProfileSave(true);
        // As the save ends, another profile's module reload can raise an event whose handler removes it first
        if (!installed()) {
            return true;
        }
        if (currentlySavingProfile()) {
            return false;
        }
    }

    //PackageModuleType::ModuleSync seems to be only used for reloading/syncing
    //No need to remove package info as it can cause the info to be lost
    // raise 2 events - a generic one and a more detailed one to serve both
    // a simple need ("I just want the uninstall event") and a more specific need
    // ("I specifically need to know when the module was uninstalled via Lua")
    TEvent genericUninstallEvent{};
    genericUninstallEvent.mArgumentList.append(QLatin1String("sysUninstall"));
    genericUninstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    genericUninstallEvent.mArgumentList.append(packageName);
    genericUninstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    raiseEvent(genericUninstallEvent);

    TEvent detailedUninstallEvent{};
    switch (thing) {
    case enums::PackageModuleType::Package:
        detailedUninstallEvent.mArgumentList.append(QLatin1String("sysUninstallPackage"));
        break;
    case enums::PackageModuleType::ModuleFromUI:
        detailedUninstallEvent.mArgumentList.append(QLatin1String("sysUninstallModule"));
        break;
    case enums::PackageModuleType::ModuleSync:
        detailedUninstallEvent.mArgumentList.append(QLatin1String("sysSyncUninstallModule"));
        break;
    case enums::PackageModuleType::ModuleFromScript:
        detailedUninstallEvent.mArgumentList.append(QLatin1String("sysLuaUninstallModule"));
        break;
    }
    detailedUninstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    detailedUninstallEvent.mArgumentList.append(packageName);
    detailedUninstallEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    raiseEvent(detailedUninstallEvent);

    // A handler of the events above may have started a save the top guard couldn't see. Refusing is too
    // late - handlers were told, and packages dismantle themselves on hearing it (generic_mapper kills all
    // its event handlers) - so wait the save out, delivering only its own ends, as callers want the answer now.
    if (currentlySavingProfile()) {
        waitForProfileSave(true);
    }

    // The save's end reloads synced modules in the other profiles, whose handlers may have removed it already.
    // That's success: a refusal would make callers replacing the package skip the replacement.
    if (!installed()) {
        return true;
    }

    // still saving after the wait: don't destroy items under it
    if (currentlySavingProfile()) {
        return false;
    }

    if (thing != enums::PackageModuleType::ModuleSync) {
        removePackageInfo(packageName, isModule);
        ++mRemovalsOf[packageName];
    }

    // A profile saved before installPackage() refused it can hold a name as both package and module, and
    // the units below remove items by name alone, so both halves lose their items.
    const bool installedBothWays = mInstalledModules.contains(packageName) && mInstalledPackages.contains(packageName);

    //we check for ModuleFromScript because if we reset the editor, we will re-execute the
    //module uninstall, thus creating an infinite loop.
    if (thing != enums::PackageModuleType::ModuleFromScript) {
        emit signal_editorCleanResetRequested();
    }

    mTriggerUnit.uninstall(packageName);
    mTimerUnit.uninstall(packageName);
    mAliasUnit.uninstall(packageName);
    mActionUnit.uninstall(packageName);
    mScriptUnit.uninstall(packageName);
    mKeyUnit.uninstall(packageName);
    // Not for a ModuleSync, which brings the module back with its Lua state and
    // ids - unless the name is also a package's, which a sync removes for good.
    // The same goes for its fonts: a sync from another profile reinstalls from
    // that profile's XML alone, which registers none.
    if (thing != enums::PackageModuleType::ModuleSync || installedBothWays) {
        emit signal_packageRemoved(packageName);
        if (auto* fonts = FontManager::self()) {
            fonts->unloadFonts(getName(), packageName);
        }
    }
    if (isModule) {
        mInstalledModules.remove(packageName);
        mModulesLoadedOk.remove(packageName);
        mActiveModules.removeAll(packageName);
    } else {
        mInstalledPackages.removeAll(packageName);
        // The recorded version is the installed copy's, and an offer at that version is taken as already installed
        if (packageName == mServerGUI_Package_name) {
            mServerGUI_Package_name = qsl("nothing");
            mServerGUI_Package_version = qsl("-1");
        }
    }

    // Before the ModuleSync exit: a sync empties both halves too, and leaving the other listed would show
    // the user an empty package with no explanation.
    if (installedBothWays) {
        mInstalledPackages.removeAll(packageName);
        mInstalledModules.remove(packageName);
        mModulesLoadedOk.remove(packageName);
        mActiveModules.removeAll(packageName);
        removePackageInfo(packageName, !isModule);
        //: %1 is the name that was installed as both a package and a module
        postMessage(tr("[ ALERT ] - \"%1\" was installed as both a package and a module, so removing it has removed both.").arg(packageName));
    }

    // a ModuleSync uninstall is temporary, for the reload
    if (isModule && thing == enums::PackageModuleType::ModuleSync) {
        return true;
    }

    if (thing != enums::PackageModuleType::ModuleFromScript) {
        emit signal_editorCleanResetRequested();
    }

    getActionUnit()->updateAllToolbars();

    // The name comes from the profile save, which can be hand-edited or older than the install-time checks,
    // and a profile folder of that name holds the profile's own data, not just the package's files.
    if (nameIsAStepOutOfTheProfile(packageName) || theProfileKeepsItsOwnDataIn(packageName)) {
        qWarning().noquote().nospace() << "Host::uninstallPackage() WARNING - not removing the folder of \"" << packageName << "\" as it is not a folder of the package's own.";
    } else {
        const QString dest = MudletApp::getMudletPath(enums::profilePackagePath, getName(), packageName);
        removeDir(dest, dest);
    }

    // Past the module reinstall above, which can put this package's fonts straight back, and past
    // removeDir(), as changing the font runs every open profile's sysSettingChanged handlers
    substituteMissingDisplayFonts();

    // save the profile on the next Qt main loop cycle in order for the asyncronous save mechanism
    // not to try to write to disk a package/module that just got uninstalled and removed from memory
    mDeferredSaveTimer.start(0ms);

    //NOW we reset if we're uninstalling a module
    if (thing == enums::PackageModuleType::ModuleFromScript) {
        emit signal_editorCleanResetRequested();
    }
    // Refresh the Module Manager: a script may have removed this behind its back, and a stale row offers a
    // removal that can only be refused
    emit signal_packageListChanged();
    return true;
}

// The requests come by value: uninstallPackage() raises events whose handlers may install and remove
// packages again.
void Host::runUninstallsDeferredByAnInstall(const QList<DeferredUninstall>& deferred, const bool waitedForASave)
{
    const auto names = [](const QList<DeferredUninstall>& requests) {
        QStringList packageNames;
        for (const auto& request : requests) {
            packageNames << request.packageName;
        }
        return packageNames;
    };

    // uninstallPackage() refuses during a save, so wait out any that is running. An install's own save
    // starts on a later event loop pass than this was queued for, so it is not one of them. Not while
    // closing: the close has its own save to finish.
    if (currentlySavingProfile() && !closeStarted() && !waitedForASave) {
        whenProfileSaveEnds([this, deferred]() {
            runUninstallsDeferredByAnInstall(deferred, true);
        });
        return;
    }

    // Closing already, as from a close asked for while the save ran: its save keeps them. The script was told
    // these removals were happening, so name what is left behind rather than let it silently return next
    // session.
    if (closeStarted()) {
        qWarning() << "Host::runUninstallsDeferredByAnInstall() WARNING - the profile is closing down, so" << names(deferred)
                   << "were left installed although their own install scripts asked for them to be removed.";
        return;
    }

    QList<DeferredUninstall> refused;
    for (const auto& request : deferred) {
        // A save can still refuse it: whenProfileSaveEnds() gives up on one that never finishes, and
        // uninstallPackage() re-checks after its events. Any other refusal means it is gone already.
        if (!uninstallPackage(request.packageName, request.thing) && currentlySavingProfile()) {
            refused.append(request);
        }
    }
    if (refused.isEmpty()) {
        return;
    }

    // Nothing else will ask again, so retry when the blocking save finishes.
    qWarning() << "Host::runUninstallsDeferredByAnInstall() WARNING - a profile save is still running, so" << names(refused)
               << "could not yet be removed although their own install scripts asked for it; trying again when the save has finished.";
    QObject* obj = new QObject(this);
    connect(
            this,
            &Host::profileSaveFinished,
            obj,
            [this, refused, obj]() {
                runUninstallsDeferredByAnInstall(refused);
                obj->deleteLater();
            },
            deferredSaveHandlerConnection);
}

void Host::readPackageConfig(const QString& luaConfig, QString& packageName, bool isModule, QString* whyNotRead)
{
    const QString newName = getPackageConfig(luaConfig, isModule, whyNotRead);
    if (!newName.isEmpty()) {
        packageName = sanitizePackageName(newName);
    }
}

void Host::setupSandboxedLuaState(lua_State* L)
{
    // Load only safe libraries
    luaopen_base(L);
    luaopen_table(L);
    luaopen_string(L);
    luaopen_math(L);

    // Remove dangerous functions
    const char* dangerousFunctions[] = {// File operations
                                        "dofile",
                                        "loadfile",
                                        "load",
                                        "loadstring",
                                        // Module system
                                        "require",
                                        "module",
                                        // Library access
                                        "io",
                                        "os",
                                        "debug",
                                        // Environment manipulation
                                        "getfenv",
                                        "setfenv",
                                        // Raw memory access
                                        "collectgarbage"};

    for (const auto& function : dangerousFunctions) {
        lua_pushnil(L);
        lua_setglobal(L, function);
    }

    // Remove package system entirely to prevent require() restoration
    lua_pushnil(L);
    lua_setglobal(L, "package");

    // Remove potentially dangerous base functions
    lua_getglobal(L, "_G");
    if (lua_istable(L, -1)) {
        const char* removedBaseFunctions[] = {"rawget", "rawset", "rawequal", "rawlen"};

        for (const auto& function : removedBaseFunctions) {
            lua_pushnil(L);
            lua_setfield(L, -2, function);
        }
    }
    lua_pop(L, 1); // pop _G
}

QString Host::getPackageConfig(const QString& luaConfig, bool isModule, QString* whyNotRead)
{
    auto noManifest = [whyNotRead](const QString& reason) {
        if (whyNotRead) {
            *whyNotRead = reason;
        }
        return QString();
    };

    QString packageName;
    // We don't use luaL_loadfile here because that breaks on Windows as it won't work if there are accented characters in the path or file name -
    // QFile which can work with whatever local8Bit encoding is used for file names - the luaL_loadfile(...) uses std::iostream which doesn't...
    QFile configFile(luaConfig);
    QStringList strings;
    if (!configFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        // an empty script would run and name no package, silently keeping the file's own name
        return noManifest(configFile.errorString());
    }
    QTextStream in(&configFile);

    while (!in.atEnd()) {
        strings += in.readLine();
    }
    configFile.close();

    lua_State* L = luaL_newstate();
    setupSandboxedLuaState(L);
    // Lua's own version string is no detail of the package, but cleared before the manifest runs
    // rather than after, so a detail of that name that setPackageInfo() saved is still read back
    lua_pushnil(L);
    lua_setglobal(L, "_VERSION");

    int error = luaL_loadstring(L, strings.join("\n").toUtf8().constData());

    if (!error) {
        // This runs on the main thread, so a manifest that never ends would hang Mudlet for good. A real
        // one is a few assignments, far inside this budget.
        lua_sethook(
                L,
                [](lua_State* L, lua_Debug*) {
                    // From then on every instruction raises, so a pcall() in the manifest cannot swallow it
                    lua_sethook(L, lua_gethook(L), LUA_MASKCOUNT, 1);
                    luaL_error(L, "it ran for too long and was stopped");
                },
                LUA_MASKCOUNT,
                10'000'000);
        error = lua_pcall(L, 0, 0, 0);
    }
    if (!error) {
        // Raw access throughout: this runs outside lua_pcall, so a metamethod or a non-string key
        // that config.lua left behind would raise an unprotected error and abort Mudlet
        lua_pushstring(L, "mpackage");
        lua_rawget(L, LUA_GLOBALSINDEX);
        QString theNameItAsksFor;
        if (lua_isstring(L, -1)) {
            theNameItAsksFor = QString(lua_tostring(L, -1));
            // trimmed like the install name, or the details are filed where no uninstall looks,
            // outliving the package and written back out on every save
            packageName = sanitizePackageName(theNameItAsksFor);
        }
        lua_pop(L, -1);
        if (!theNameItAsksFor.isEmpty() && packageName.isEmpty()) {
            // Trimming can leave nothing ("MyPackage/", ".mpackage"); say so rather than silently fall
            // back to the archive's file name with no details.
            lua_close(L);
            return noManifest(qsl("the name \"%1\" its config.lua asks for has nothing left in it once the endings a package file is named by are taken off").arg(theNameItAsksFor));
        }
        if (!packageName.isEmpty()) {
            lua_pushvalue(L, LUA_GLOBALSINDEX);
            QMap<QString, QString> packageInfo;
            lua_pushnil(L);
            while (lua_next(L, -2) != 0) {
                // lua_tostring() would turn a number key into a string in place, which lua_next() rejects
                if (lua_isstring(L, -1) && lua_type(L, -2) == LUA_TSTRING) {
                    packageInfo[lua_tostring(L, -2)] = lua_tostring(L, -1);
                } else if (lua_type(L, -1) == LUA_TBOOLEAN && lua_type(L, -2) == LUA_TSTRING) {
                    // So that mobile = true declares as mobile = [[true]] does
                    packageInfo[lua_tostring(L, -2)] = lua_toboolean(L, -1) ? qsl("true") : qsl("false");
                }
                lua_pop(L, 1);
            }

            if (isModule) {
                mModuleInfo[packageName] = packageInfo;
            } else {
                mPackageInfo[packageName] = packageInfo;
            }
            emit signal_packageUiChanged();
        }
        lua_close(L);
        return packageName;
    }

    // error() can raise any value or none, and for anything but a string or a number this is null
    const char* errorText = lua_tostring(L, -1);
    std::string e = errorText ? errorText : "";
    if (e.empty()) {
        e = "no error message available from Lua";
    }

    std::string reason;
    switch (error) {
    case 4:
        reason = "Out of memory";
        break;
    case 3:
        reason = "Syntax error";
        break;
    case 2:
        reason = "Runtime error";
        break;
    case 1:
        reason = "Yield error";
        break;
    default:
        reason = "Unknown error";
        break;
    }

    if (TDebug::wants(TDebug::Category::Error)) {
        TDebug(QColor(Qt::white), QColor(Qt::red), TDebug::Category::Error) << "LUA: " << reason.c_str() << " in " << luaConfig << " ERROR:" << e.c_str() << "\n" >> this;
    }

    lua_pop(L, -1);
    lua_close(L);
    // the whole manifest is lost with the error, so this can't be left to the debug console alone
    return noManifest(qsl("%1: %2").arg(QString::fromStdString(reason), QString::fromStdString(e)));
}

// Holds the command lines' history settings and the notepad's window state.
QSettings& Host::profileIni()
{
    if (!mpProfileIni) {
        mpProfileIni = new QSettings(MudletApp::getMudletPath(enums::profileDataItemPath, getName(), qsl("profile.ini")), QSettings::IniFormat, this);
        // status() only sees damage in sections already parsed, and each is parsed lazily, so parse them all
        static_cast<void>(mpProfileIni->allKeys());
        if (mpProfileIni->status() == QSettings::FormatError) {
            qWarning().nospace().noquote() << "Host::profileIni() ERROR - the \"profile.ini\" file of profile \"" << getName() << "\" (" << mpProfileIni->fileName()
                                           << ") could not be parsed, the settings it held will be replaced.";
        }
    }
    return *mpProfileIni;
}

void Host::writeProfileIniData(const QString& item, const QString& what)
{
    profileIni().setValue(item, what);
}

QString Host::readProfileIniData(const QString& item)
{
    return profileIni().value(item).toString();
}

void Host::removeProfileIniData(const QString& item)
{
    profileIni().remove(item);
}

bool Host::syncProfileIni()
{
    if (!mpProfileIni) {
        return true;
    }
    // status() keeps its first error for the object's life, a parse error too, so only a fresh one can judge this write
    if (mpProfileIni->status() != QSettings::NoError) {
        QHash<QString, QVariant> values;
        for (const auto& key : mpProfileIni->allKeys()) {
            values.insert(key, mpProfileIni->value(key));
        }
        delete mpProfileIni;
        mpProfileIni = nullptr;
        QSettings& fresh = profileIni();
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
            fresh.setValue(it.key(), it.value());
        }
    }
    mpProfileIni->sync();
    return mpProfileIni->status() == QSettings::NoError;
}

// This function retrieves command line history settings based on the given
// command line type and name. It reads the saveCommands setting from the
// profile.ini file, which is intended to replace all other single data item
// files in the profile's home directory. For the main command line, a
// predefined file name is used, while for any other command line, the function
// first looks for a mapping from a number-suffixed file to a command line
// name. If the mapping is not found, a new file name and default setting for
// saveCommands is created, stored, and returned.
// Because '/' and '\\' are used by the QSettings class in key names for
// special purposes we MUST filter them out in the name, we'll replace them
// with '_'s:
std::tuple<QString, bool> Host::getCmdLineSettings(const enums::CommandLineType type, const QString& name)
{
    if (type == enums::MainCommandLine) {
        // This one does not need the name to be kept in a QSettings but we
        // still need to retrieve the other setting:
        auto saveCommands = static_cast<bool>(readProfileIniData(qsl("CommandLines/SaveHistory/main")).compare(qsl("false"), Qt::CaseInsensitive));
        return {qsl("command_history_main"), saveCommands};
    }
    QString localName{name};
    localName.replace(QRegularExpression(qsl("[\\/]")), qsl("_"));
    // We use a '/' in the name as that denotes a grouping (section) within the
    // QSetting's (INI) format with the left-most side of the first '/' as a
    // section header. They actually get converted to `\\` (a single backslash)
    // inside the actual file but are accessed correctly only if given as a
    // forward slash in the code:
    auto fileName = readProfileIniData(qsl("CommandLines/NameMapping/%1").arg(localName));
    // We want this to default to true if the setting doesn't exist, so we will
    // compare it to the opposite (which will be zero for a match) and convert
    // it to a boolean - so that a missing value will give a non-zero value
    // which becomes a true:
    auto saveCommands = static_cast<bool>(readProfileIniData(qsl("CommandLines/SaveHistory/%1").arg(localName)).compare(qsl("false"), Qt::CaseInsensitive));
    if (!fileName.isEmpty()) {
        // Ah, we've used this name before, so return the details:
        return {fileName, saveCommands};
    }

    // Else the name is not in the settings so we will have to create one, from an index that
    // neither another command line nor a history file left in the profile already has:
    QSet<int> mappedIndexes;
    int highestMappedIndex = 0;
    QSettings& settings = profileIni();
    settings.beginGroup(qsl("CommandLines/NameMapping"));
    for (const auto& key : settings.childKeys()) {
        const QString mappedFile = settings.value(key).toString();
        if (!mappedFile.startsWith(qsl("command_history_"))) {
            continue;
        }
        bool parsed = false;
        const int mappedIndex = mappedFile.mid(qsl("command_history_").size()).toInt(&parsed);
        if (parsed && mappedIndex > 0) {
            mappedIndexes.insert(mappedIndex);
            highestMappedIndex = std::max(highestMappedIndex, mappedIndex);
        }
    }
    settings.endGroup();
    // The last index handed out, which after a wrap is not the highest one in use:
    bool isOk = false;
    const QString storedIndex = readProfileIniData(qsl("CommandLines/UsedIndexes"));
    auto usedIndex = storedIndex.toInt(&isOk);
    // A counter that is gone while command lines it numbered remain has been lost, not never written
    const bool damagedIndex = storedIndex.isEmpty() ? !mappedIndexes.isEmpty() : (!isOk || usedIndex <= 0);
    if (!isOk || usedIndex <= 0 || usedIndex == std::numeric_limits<int>::max()) {
        // Missing, damaged or unable to be incremented, so carry on from the highest index a
        // command line in profile.ini has:
        usedIndex = highestMappedIndex;
    }
    const auto historyFileFor = [this](const int index) {
        return MudletApp::getMudletPath(enums::profileDataItemPath, getName(), qsl("command_history_%1").arg(index, 2, 10, QLatin1Char('0')));
    };
    // Past the largest index carry on from the start, where some indexes may still be taken
    do {
        usedIndex = usedIndex < std::numeric_limits<int>::max() ? usedIndex + 1 : 1;
    } while (mappedIndexes.contains(usedIndex) || QFile::exists(historyFileFor(usedIndex)));
    writeProfileIniData(qsl("CommandLines/UsedIndexes"), QString::number(usedIndex));
    // Generate the name
    fileName = qsl("command_history_%1").arg(usedIndex, 2, 10, QLatin1Char('0'));
    if (damagedIndex) {
        qWarning().nospace().noquote() << "Host::getCmdLineSettings() WARNING - the command line index \"" << storedIndex << "\" of profile \"" << getName()
                                       << "\" cannot be used, the new command line gets \"" << fileName << "\" instead.";
    }
    // Save it:
    writeProfileIniData(qsl("CommandLines/NameMapping/%1").arg(localName), fileName);
    // And a default setting:
    writeProfileIniData(qsl("CommandLines/SaveHistory/%1").arg(localName), saveCommands ? qsl("true") : qsl("false"));
    // And return it - with the defaulted other setting:
    return {fileName, saveCommands};
}

void Host::setCmdLineSettings(const enums::CommandLineType type, const bool saveCommands, const QString& name)
{
    if (type == enums::MainCommandLine) {
        writeProfileIniData(qsl("CommandLines/SaveHistory/main"), saveCommands ? qsl("true") : qsl("false"));
        return;
    }
    QString localName{name};
    localName.replace(QRegularExpression(qsl("[\\/]")), qsl("_"));
    // We use a '/' in the name as that donotes a grouping (section) within the
    // QSetting's (INI) format with the left-most side of the first '/' as a
    // section header. They actually get converted to `\\` (a single backslash)
    // inside the actual file but are accessed correctly only if given as a
    // forward slash in the code:
    writeProfileIniData(qsl("CommandLines/SaveHistory/%1").arg(localName), saveCommands ? qsl("true") : qsl("false"));
}

QPair<bool, QString> Host::writeProfileData(const QString& item, const QString& what)
{
    return MudletApp::writeProfileData(getName(), item, what);
}

QString Host::readProfileData(const QString& item)
{
    return MudletApp::readProfileData(getName(), item);
}

// makes fonts in a given package/module be available for Mudlet scripting
// does not install font system-wide
bool Host::installPackageFonts(const QString& packageName)
{
    auto* fonts = FontManager::self();
    if (!fonts) {
        return false;
    }
    auto packagePath = MudletApp::getMudletPath(enums::profilePackagePath, getName(), packageName);

    QDirIterator it(packagePath, QDirIterator::Subdirectories);
    bool loadedAny = false;
    while (it.hasNext()) {
        auto filePath = it.next();

        if (filePath.endsWith(QLatin1String(".otf"), Qt::CaseInsensitive) || filePath.endsWith(QLatin1String(".ttf"), Qt::CaseInsensitive)
            || filePath.endsWith(QLatin1String(".ttc"), Qt::CaseInsensitive) || filePath.endsWith(QLatin1String(".otc"), Qt::CaseInsensitive)) {
            fonts->loadFont(filePath, getName(), packageName);
            loadedAny = loadedAny || fonts->loadedFontId(filePath, getName()) != -1;
        }
    }
    return loadedAny;
}

// ensures fonts from all installed packages are loaded in Mudlet
void Host::refreshPackageFonts()
{
    for (const auto& package : std::as_const(mInstalledPackages)) {
        installPackageFonts(package);
    }
}

void Host::substituteMissingDisplayFonts()
{
    if (auto* hosts = HostManager::self()) {
        for (const auto& pHost : hosts->hostList()) {
            if (pHost && !pHost->isClosingDown() && pHost->mDisplayFontCheckReached) {
                pHost->substituteMissingDisplayFont();
                pHost->refreshEditorFont();
            }
        }
    }
}

void Host::restoreMissingDisplayFonts()
{
    if (auto* hosts = HostManager::self()) {
        for (const auto& pHost : hosts->hostList()) {
            if (pHost && !pHost->isClosingDown()) {
                pHost->restoreMissingDisplayFont();
                pHost->refreshEditorFont();
            }
        }
    }
}

bool Host::restoreMissingDisplayFont()
{
    if (mMissingDisplayFontFamily.isEmpty()) {
        return false;
    }

    const auto resolved = resolveFontFamily(mMissingDisplayFontFamily);
    if (!resolved.available) {
        return false;
    }

    QFont font = getDisplayFont();
    font.setFamily(resolved.family);
    // An exact match resolves to a Normal weight, which is no reason to drop the saved one
    if (resolved.family.compare(mMissingDisplayFontFamily, Qt::CaseInsensitive) != 0) {
        font.setWeight(resolved.weight);
    }
    // Retired first: the change runs the sysSettingChanged handlers, and one that takes
    // the package away again leaves the family missing anew rather than forgotten
    const QString family = mMissingDisplayFontFamily;
    mMissingDisplayFontFamily.clear();
    if (const auto [applied, error] = setDisplayFont(font); !applied) {
        mMissingDisplayFontFamily = family;
        if (mRefusedDisplayFontFamily != family) {
            mRefusedDisplayFontFamily = family;
            qWarning().nospace().noquote() << "Host::restoreMissingDisplayFont() WARNING - the font \"" << family << "\" is available now but was refused: " << error;
            //: %1 is the font family the profile asked for, which had been missing and has now been made available but cannot be drawn; %2 is the font Mudlet ships with and is still using instead
            postMessage(tr("[ WARN ]  - The font \"%1\" that this profile uses is available now, but it cannot be used, so the default \"%2\" is still being used instead.")
                                .arg(family, scmDefaultFontFamily));
        }
        return false;
    }
    mRefusedDisplayFontFamily.clear();
    // A handler may have taken the font away again, or chosen another one
    if (getDisplayFont().family() != resolved.family) {
        return true;
    }

    mTelnet.sendInfoNewEnvironValue(qsl("FONT"));
    //: %1 is the font family the profile asked for, which had been missing and has now been made available, by a package or module that this or another profile installed or opened
    postMessage(tr("[ INFO ]  - The font \"%1\" that this profile uses is now available, so it is being used instead of the default.").arg(family));
    return true;
}

void Host::refreshEditorFont()
{
    // A display font that moves already re-reports an editor following it
    if (mEditorFontFollowsDisplay || !mEditorFont.has_value()) {
        return;
    }

    const TFontAttributes current(getEditorFont());
    if (!mEditorFontReported.has_value()) {
        mEditorFontReported = current;
        return;
    }
    if (current != mEditorFontReported.value()) {
        raiseEditorFontChange();
    }
}

void Host::setEnableBlinkText(const bool enable)
{
    if (mEnableBlinkText != enable) {
        mEnableBlinkText = enable;
        emit signal_changeEnableBlinkText(enable);
    }
}

void Host::setWideAmbiguousEAsianGlyphs(const Qt::CheckState state)
{
    bool localState = false;
    bool needToEmit = false;
    const QByteArray encoding(mTelnet.getEncoding());

    if (state == Qt::PartiallyChecked) {
        // Set things automatically
        mAutoAmbigousWidthGlyphsSetting = true;

        if (encoding == "GBK" || encoding == "GB18030" || encoding == "BIG5" || encoding == "BIG5-HKSCS" || encoding == "EUC-KR" || encoding == "SHIFT_JIS" || encoding == "EUC-JP") {
            // Need to use wide width for ambiguous characters
            if (!mWideAmbigousWidthGlyphs) {
                // But the last setting was narrow - so we need to change
                mWideAmbigousWidthGlyphs = true;
                localState = true;
                needToEmit = true;
            }

        } else {
            // Need to use narrow width for ambiguous characters
            if (mWideAmbigousWidthGlyphs) {
                // But the last setting was wide - so we need to change
                mWideAmbigousWidthGlyphs = false;
                localState = false;
                needToEmit = true;
            }
        }

    } else {
        // Set things manually:
        mAutoAmbigousWidthGlyphsSetting = false;
        if (mWideAmbigousWidthGlyphs != (state == Qt::Checked)) {
            // The last setting is the opposite to what we want:

            mWideAmbigousWidthGlyphs = (state == Qt::Checked);
            localState = (state == Qt::Checked);
            needToEmit = true;
        }
    }

    if (needToEmit) {
        emit signal_changeIsAmbigousWidthGlyphsToBeWide(localState);
    }
}

QColor Host::getAnsiColor(const int ansiCode, const bool isBackground) const
{
    // clang-format off
    switch (ansiCode) {
    case 0:         return mBlack;
    case 1:         return mRed;
    case 2:         return mGreen;
    case 3:         return mYellow;
    case 4:         return mBlue;
    case 5:         return mMagenta;
    case 6:         return mCyan;
    case 7:         return mWhite;
    case 8:         return mLightBlack;
    case 9:         return mLightRed;
    case 10:        return mLightGreen;
    case 11:        return mLightYellow;
    case 12:        return mLightBlue;
    case 13:        return mLightMagenta;
    case 14:        return mLightCyan;
    case 15:        return mLightWhite;
    default:
        if (ansiCode == TTrigger::scmIgnored) {
            // No-op - corresponds to no setting or ignoring this aspect
            return QColor();
        } else if (ansiCode == TTrigger::scmDefault) {
            return isBackground ? mBgColor : mFgColor;
        } else if (ansiCode >= 16 && ansiCode <= 231) {
            // because color 1-15 behave like normal ANSI colors we need to subtract 16
            // 6x6 RGB color space
            const int r = (ansiCode - 16) / 36;
            const int g = (ansiCode - 16 - (r * 36)) / 6;
            const int b = (ansiCode - 16 - (r * 36)) - (g * 6);
            // Values are scaled according to the standard Xterm color palette
            // http://jonasjacek.github.io/colors/
            return QColor(r == 0 ? 0 : (r - 1) * 40 + 95,
                          g == 0 ? 0 : (g - 1) * 40 + 95,
                          b == 0 ? 0 : (b - 1) * 40 + 95);
        } else if (ansiCode >= 232 && ansiCode < 256) {
            const int k = (ansiCode - 232) * 10 + 8;
            return QColor(k, k, k);
        } else {
            return QColor(); // No-op
        }
    }
    // clang-format on
}

// handles out of band (OOB) GMCP/MSDP data for Discord - called whenever GMCP
// Telnet sub-option comes in and starts with "External.Discord.(Status|Info)"
void Host::processDiscordGMCP(const QString& packageMessage, const QString& data)
{
    auto document = QJsonDocument::fromJson(data.toUtf8());
    if (!document.isObject()) {
        return;
    }

    auto json = document.object();
    if (json.isEmpty()) {
        return;
    }

    // GMCP package names are case-insensitive, as cTelnet's routing here already treats them
    if (!packageMessage.compare(QLatin1String("External.Discord.Status"), Qt::CaseInsensitive)) {
        processGMCPDiscordStatus(json);
    } else if (!packageMessage.compare(QLatin1String("External.Discord.Info"), Qt::CaseInsensitive)) {
        processGMCPDiscordInfo(json);
    }
}

void Host::processGMCPDiscordInfo(const QJsonObject& discordInfo)
{
    if (mDiscordMode != DiscordShowGameDetails) {
        return;
    }

    bool hasInvite = false;
    auto inviteUrl = discordInfo.value(qsl("inviteurl"));
    // Will be of form: "https://discord.gg/#####"
    if (inviteUrl != QJsonValue::Undefined && !inviteUrl.toString().isEmpty() && inviteUrl.toString() != qsl("0")) {
        setDiscordInviteURL(inviteUrl.toString());
        emit signal_discordGameChanged();
        hasInvite = true;
    }

    bool hasApplicationId = false;
    bool hasCustomAppID = false;
    auto appID = discordInfo.value(qsl("applicationid"));
    if (appID != QJsonValue::Undefined) {
        hasApplicationId = true;
        if (appID.toString() == Discord::mMudletApplicationId) {
            Discord::self()->setApplicationID(this, QString());
        } else {
            hasCustomAppID = true;
            Discord::self()->setApplicationID(this, appID.toString());
            auto image = Discord::self()->getLargeImage(this);

            if (image.isEmpty() || image == QLatin1String("mudlet")) {
                Discord::self()->setServerOrigin(this, DiscordSetLargeIcon);
                Discord::self()->setLargeImage(this, qsl("server-icon"));
            }
        }
    }

    if (hasInvite) {
        if (hasCustomAppID) {
            qDebug() << "Game using a custom Discord server. Invite URL:" << inviteUrl.toString();
        } else if (hasApplicationId) {
            qDebug() << "Game using Mudlet's Discord server. Invite URL:" << inviteUrl.toString();
        } else {
            qDebug() << "Discord invite URL: " << inviteUrl.toString();
        }
    } else {
        if (hasCustomAppID) {
            qDebug() << "Game is using custom server Discord application ID";
        } else if (hasApplicationId) {
            qDebug() << "Game is using Mudlet's Discord application ID";
        }
    }
}

void Host::processGMCPDiscordStatus(const QJsonObject& discordInfo)
{
    if (mDiscordMode != DiscordShowGameDetails) {
        return;
    }

    auto gameName = discordInfo.value(qsl("game"));
    if (gameName != QJsonValue::Undefined) {
        setDiscordGameName(gameName.toString());
        emit signal_discordGameChanged();
        // A script's connectToServer() without saving leaves mUrl stale or empty
        const auto [serverUrl, serverPort, connected] = mTelnet.getConnectionInfo();
        Q_UNUSED(connected)
        QPair<bool, QString> const richPresenceSupported = Discord::self()->gameIntegrationSupported(serverUrl);
        if (richPresenceSupported.first && Discord::self()->usingMudletsDiscordID(this)) {
            Discord::self()->setServerOrigin(this, DiscordSetDetail);
            Discord::self()->setDetailText(this, tr("Playing %1").arg(richPresenceSupported.second));
            Discord::self()->setServerOrigin(this, DiscordSetLargeIcon);
            Discord::self()->setLargeImage(this, richPresenceSupported.second);
            Discord::self()->setServerOrigin(this, DiscordSetLargeIconText);
            //: %1 is the game name and %2:%3 is game server address like: mudlet.org:23
            Discord::self()->setLargeImageText(this, tr("%1 at %2:%3").arg(gameName.toString(), serverUrl, QString::number(serverPort)));
        } else {
            // We are using a custom application id, so the top line is
            // likely to be saying "Playing MudName"
            if (richPresenceSupported.first) {
                Discord::self()->setServerOrigin(this, DiscordSetDetail);
                Discord::self()->setDetailText(this, QString());
                Discord::self()->setServerOrigin(this, DiscordSetLargeIconText);
                //: %1 is the game name and %2:%3 is game server address like: mudlet.org:23
                Discord::self()->setLargeImageText(this, tr("%1 at %2:%3").arg(gameName.toString(), serverUrl, QString::number(serverPort)));
                Discord::self()->setServerOrigin(this, DiscordSetLargeIcon);
                Discord::self()->setLargeImage(this, qsl("server-icon"));
            }
        }
    }

    auto details = discordInfo.value(qsl("details"));
    if (details != QJsonValue::Undefined) {
        Discord::self()->setServerOrigin(this, DiscordSetDetail);
        Discord::self()->setDetailText(this, details.toString());
    }

    auto state = discordInfo.value(qsl("state"));
    if (state != QJsonValue::Undefined) {
        Discord::self()->setServerOrigin(this, DiscordSetState);
        Discord::self()->setStateText(this, state.toString());
    }

    // The standard sends an icon key as a one-element array, but a bare string is taken too
    const auto iconKey = [&discordInfo](const QString& field) -> QJsonValue {
        const auto value = discordInfo.value(field);
        if (value.isArray()) {
            return value.toArray().first();
        }
        return value.isString() ? value : QJsonValue(QJsonValue::Undefined);
    };

    const auto largeImage = iconKey(qsl("largeimage"));
    if (largeImage != QJsonValue::Undefined) {
        Discord::self()->setServerOrigin(this, DiscordSetLargeIcon);
        Discord::self()->setLargeImage(this, largeImage.toString());
    }

    auto largeImageText = discordInfo.value(qsl("largeimagetext"));
    if (largeImageText != QJsonValue::Undefined) {
        Discord::self()->setServerOrigin(this, DiscordSetLargeIconText);
        Discord::self()->setLargeImageText(this, largeImageText.toString());
    }

    const auto smallImage = iconKey(qsl("smallimage"));
    if (smallImage != QJsonValue::Undefined) {
        Discord::self()->setServerOrigin(this, DiscordSetSmallIcon);
        Discord::self()->setSmallImage(this, smallImage.toString());
    }

    auto smallImageText = discordInfo.value(qsl("smallimagetext"));
    if ((smallImageText != QJsonValue::Undefined)) {
        Discord::self()->setServerOrigin(this, DiscordSetSmallIconText);
        Discord::self()->setSmallImageText(this, smallImageText.toString());
    }

    int64_t timeStamp = -1;
    auto endTimeStamp = discordInfo.value(qsl("endtime"));
    if (endTimeStamp.isDouble()) {
        timeStamp = static_cast<int64_t>(endTimeStamp.toDouble());
        Discord::self()->setServerOrigin(this, DiscordSetTimeInfo);
        Discord::self()->setEndTimeStamp(this, timeStamp);
    } else if (endTimeStamp.isString()) {
        timeStamp = endTimeStamp.toString().toLongLong();
        Discord::self()->setServerOrigin(this, DiscordSetTimeInfo);
        Discord::self()->setEndTimeStamp(this, timeStamp);
    } else {
        auto startTimeStamp = discordInfo.value(qsl("starttime"));
        if (startTimeStamp.isDouble()) {
            timeStamp = static_cast<int64_t>(startTimeStamp.toDouble());
            Discord::self()->setServerOrigin(this, DiscordSetTimeInfo);
            Discord::self()->setStartTimeStamp(this, timeStamp);
        } else if (startTimeStamp.isString()) {
            timeStamp = startTimeStamp.toString().toLongLong();
            Discord::self()->setServerOrigin(this, DiscordSetTimeInfo);
            Discord::self()->setStartTimeStamp(this, timeStamp);
        }
    }

    auto partyMax = discordInfo.value(qsl("partymax"));
    auto partySize = discordInfo.value(qsl("partysize"));
    // Only a number changes the party, so a payload about something else, or a party value that
    // is not a number, cannot wipe a party a script set; null with no number beside it clears it
    if (partyMax.isDouble()) {
        Discord::self()->setServerOrigin(this, DiscordSetPartyInfo);
        const int partySizeValue = partySize.isDouble() ? static_cast<int>(partySize.toDouble()) : Discord::self()->getParty(this).first;
        Discord::self()->setParty(this, partySizeValue, static_cast<int>(partyMax.toDouble()));
    } else if (partySize.isDouble()) {
        Discord::self()->setServerOrigin(this, DiscordSetPartyInfo);
        Discord::self()->setParty(this, static_cast<int>(partySize.toDouble()));
    } else if (partyMax.isNull() || partySize.isNull()) {
        Discord::self()->setServerOrigin(this, DiscordSetPartyInfo);
        Discord::self()->setParty(this, 0, 0);
    }
}

void Host::clearDiscordData()
{
    Discord::self()->setDetailText(this, QString());
    Discord::self()->setStateText(this, QString());
    Discord::self()->setLargeImage(this, QString());
    Discord::self()->setLargeImageText(this, QString());
    Discord::self()->setSmallImage(this, QString());
    Discord::self()->setSmallImageText(this, QString());
    Discord::self()->setStartTimeStamp(this, 0);
    Discord::self()->setParty(this, 0, 0);
}

void Host::setDiscordMode(DiscordMode mode)
{
    const DiscordMode oldMode = mDiscordMode;
    mDiscordMode = mode;

    writeProfileData(qsl("discordmode"), QString::number(static_cast<int>(mode)));

    if (mode == DiscordShowGameDetails && oldMode != DiscordShowGameDetails) {
        // Switching to full integration - advertise Discord support to server.
        // Per spec: Hello triggers Info (app ID, invite URL),
        // Get triggers Status (rich presence fields).
        if (mTelnet.isGMCPEnabled()) {
            mTelnet.sendGMCPSupportsAdd(qsl("External.Discord 1"));
            mTelnet.sendDiscordHello();
            mTelnet.sendDiscordGet();
        }
    } else if (mode != DiscordShowGameDetails && oldMode == DiscordShowGameDetails) {
        // Switching away from full integration - retract Discord support
        // and reset all Discord data including server-origin flags and custom app ID
        if (mTelnet.isGMCPEnabled()) {
            mTelnet.sendGMCPSupportsRemove(qsl("External.Discord 1"));
        }
        Discord::self()->resetData(this);
        return;
    }

    Discord::self()->UpdatePresence();
}


void Host::processDiscordMSDP(const QString& variable, QString value)
{
    if (mDiscordMode != DiscordShowGameDetails) {
        return;
    }

    Q_UNUSED(variable)
    Q_UNUSED(value)
    // TODO:
    //    if (!(variable == QLatin1String("SERVER_ID") || variable == QLatin1String("AREA_NAME"))) {
    //        return;
    //    }

    //    // MSDP value comes padded with quotes - strip them (from the local copy of
    //    // the supplied argument):
    //    if (value.startsWith(QLatin1String("\""))) {
    //        value = value.mid(1);
    //    }

    //    if (value.endsWith(QLatin1String("\""))) {
    //        value.chop(1);
    //    }

    //    if (variable == QLatin1String("SERVER_ID")) {
    //        Discord::self()->setGame(this, value);
    //    } else if (variable == QLatin1String("AREA_NAME")) {
    //        Discord::self()->setArea(this, value);
    //    }
}

void Host::setDiscordApplicationID(const QString& s)
{
    mDiscordApplicationID = s;
    writeProfileData(qsl("discordApplicationId"), s);
}

const QString& Host::getDiscordApplicationID()
{
    return mDiscordApplicationID;
}

void Host::setDiscordInviteURL(const QString& s)
{
    mDiscordInviteURL = s;
    writeProfileData(qsl("discordInviteURL"), s);
}

// Returns false if the profile is restricted to a specific Discord username
// and the currently logged-in Discord user doesn't match.
bool Host::discordUserIdMatch(const QString& userName) const
{
    if (!userName.isEmpty() && !mRequiredDiscordUserName.isEmpty() && userName.toLower() != mRequiredDiscordUserName.toLower()) {
        return false;
    }
    return true;
}

void Host::initMMCPServer()
{
    if (mMMCPServer) {
        return;
    }

    mMMCPServer = new MMCPServer(this);
}


// Return the MMCP chat name for this host, fall back to the default name if empty.
const QString& Host::getMMCPChatName() const
{
    return mMMCPChatName.isEmpty() ? csDefaultMMCPChatName : mMMCPChatName;
}

// Validate and set the MMCP chat name, notify connected peers, and update GUI.
// Returns false if the name is invalid (contains ~ or ,).
bool Host::setMMCPChatName(const QString& name)
{
    static const QRegularExpression rx(qsl("~|,"));
    if (rx.match(name).hasMatch()) {
        return false;
    }

    // Clearing the name in the preferences set value back to default
    const QString newName = name.isEmpty() ? csDefaultMMCPChatName : name;

    // If the name is unchanged, no need to update or emit signals
    if (mMMCPChatName == newName) {
        return true;
    }

    mMMCPChatName = newName;

    if (mMMCPServer) {
        mMMCPServer->chatName(newName);
    }

    emit mmcpChatNameChanged(newName);
    return true;
}

quint16 Host::getMMCPPort()
{
    return mMMCPChatPort;
}

const QString& Host::getMMCPChatPrefix() const
{
    return mMMCPChatPrefix;
}

bool Host::getMMCPAutoStartServer()
{
    return mMMCPAutostartServer;
}

bool Host::getMMCPAllowPeekRequests()
{
    return mMMCPAllowPeekRequests;
}

bool Host::getMMCPPrefixEmotes()
{
    return mMMCPPrefixEmotes;
}

bool Host::getMMCPAddChatMessageNewline()
{
    return mMMCPAddChatMessageNewline;
}

bool Host::getMMCPAutoAcceptCalls()
{
    return mMMCPAutoAcceptCalls;
}

bool Host::getMMCPShowSnoopInMainConsole()
{
    return mMMCPShowSnoopInMainConsole;
}

void Host::setMMCPChatPrefix(const QString& prefix)
{
    mMMCPChatPrefix = prefix;
}

void Host::setMMCPPort(const quint16 port)
{
    mMMCPChatPort = port;
}

void Host::setMMCPPrefixEmotes(const bool prefixEmotes)
{
    mMMCPPrefixEmotes = prefixEmotes;
}

void Host::setMMCPAddChatMessageNewline(const bool addNewline)
{
    mMMCPAddChatMessageNewline = addNewline;
}

void Host::setMMCPShowSnoopInMainConsole(const bool showSnoop)
{
    mMMCPShowSnoopInMainConsole = showSnoop;
}

QString Host::getSpellDic() const
{
    return mSpellDic.isEmpty() ? startingSpellDic() : mSpellDic;
}

QString Host::startingSpellDic()
{
#if defined(Q_OS_OPENBSD)
    // OpenBSD does not ship a USA dictionary so we will have to use
    // a different starting one to try and locate system ones
    return (qsl("en-GB"));
#else
    return (qsl("en_US"));
#endif
}

void Host::setSpellDic(const QString& newDict)
{
    // The same name again is a retry when it could not be found the last time
    if (newDict.isEmpty() || (mSpellDic == newDict && !mSpellChecker.systemDictionaryMissing())) {
        return;
    }
    mSpellDic = newDict;
    mSpellChecker.setSystemDictionary(newDict);
    recheckCommandLineSpelling();
}

void Host::setEnableSpellCheck(const bool enable)
{
    if (mEnableSpellCheck == enable) {
        return;
    }
    mEnableSpellCheck = enable;
    // The load-end warm skips a profile with spell check off, so this is when the dictionary is first
    // wanted. Not during a load: it is warmed once at the end, after the profile's own settings are read.
    if (enable && !mIsProfileLoadingSequence) {
        emit signal_spellCheckEnabled();
    }
    recheckCommandLineSpelling();
}

// Words already in the input line keep the marks they were given until checked again
void Host::recheckCommandLineSpelling()
{
    if (!mIsProfileLoadingSequence) {
        consoleFrontend()->updateCommandLineSpellCheck(mEnableSpellCheck);
    }
}

// When called from dlgProfilePreferences the second flag will only be changed
// if necessary:
// DISABLED: - Prevent "None" option for user dictionary - modified to prevent original useDictionary argument from being false:
void Host::setUserDictionaryOptions(const bool _useDictionary, const bool useShared)
{
    Q_UNUSED(_useDictionary)
    const bool useDictionary = true;
    bool dictionaryChanged{};
    // Copy the value while we have the lock:
    const bool isSpellCheckingEnabled = mEnableSpellCheck;
    if (mEnableUserDictionary != useDictionary) {
        mEnableUserDictionary = useDictionary;
        dictionaryChanged = true;
    }

    if (mUseSharedDictionary != useShared) {
        mUseSharedDictionary = useShared;
        dictionaryChanged = true;
    }

    if (dictionaryChanged) {
        mSpellChecker.applyUserDictionaryOptions();
    }

    // This also needs to handle the spell checking against the system/mudlet
    // bundled dictionary being switched on or off. Given that if it has
    // been disabled the spell checking code won't run we need to clear any
    // highlights in the TCommandLine instance that may have been present when
    // spell checking is turned on or off:
    consoleFrontend()->updateCommandLineSpellCheck(isSpellCheckingEnabled);
}

// This does not take care of any QMaps or other containers that the mudlet
// and HostManager classes have that use the name of this profile as a key,
// however it should ensure that other classes get updated:
void Host::setName(const QString& name)
{
    if (mHostName == name) {
        return;
    }

    TDebug::changeHostName(this, name);
    int currentPlayerRoom = 0;
    if (mpMap) {
        currentPlayerRoom = mpMap->mRoomIdHash.take(mHostName);
    }

    mHostName = name;

    if (mpProfileIni) {
        // Flushes on the way out; the next use reopens it under the new name:
        delete mpProfileIni;
        mpProfileIni = nullptr;
    }

    mTelnet.mProfileName = name;
    mpMainConsoleModel->mProfileName = name;
    if (mpMap) {
        mpMap->mProfileName = name;
        if (currentPlayerRoom) {
            mpMap->mRoomIdHash.insert(name, currentPlayerRoom);
        }
    }

    consoleFrontend()->setProfileName(name);
}

// The items keep their function flag: 0 is never a function's registry slot, so they report it
// as not found, as they would looking it up in a state that never had it
void Host::forgetLuaFunctionRefs()
{
    for (auto* pTrigger : mTriggerUnit.getTriggerRootNodeList()) {
        pTrigger->mLuaFunctionRef = 0;
    }
    for (auto* pAlias : mAliasUnit.getAliasRootNodeList()) {
        pAlias->mLuaFunctionRef = 0;
    }
    for (auto* pTimer : mTimerUnit.getTimerRootNodeList()) {
        pTimer->mLuaFunctionRef = 0;
    }
    for (auto* pKey : mKeyUnit.getKeyRootNodeList()) {
        pKey->mLuaFunctionRef = 0;
    }
}

void Host::removeAllNonPersistentStopWatches()
{
    auto it = mStopWatchMap.begin();
    while (it != mStopWatchMap.end()) {
        if (!it->second || it->second->persistent()) {
            ++it;
            continue;
        }
        it = mStopWatchMap.erase(it);
    }
}

void Host::updateProxySettings(QNetworkAccessManager* manager)
{
    if (mUseProxy && !mProxyAddress.isEmpty() && mProxyPort != 0) {
        auto& proxy = getConnectionProxy();
        manager->setProxy(*proxy);
    } else {
        manager->setProxy(QNetworkProxy::DefaultProxy);
    }
}

std::unique_ptr<QNetworkProxy>& Host::getConnectionProxy()
{
    if (!mpConnectionProxy) {
        mpConnectionProxy = std::make_unique<QNetworkProxy>(QNetworkProxy::Socks5Proxy);
    }
    auto& proxy = mpConnectionProxy;
    proxy->setHostName(mProxyAddress);
    proxy->setPort(mProxyPort);
    // Unconditionally, as the proxy is kept between connections: credentials the player has since
    // cleared would otherwise still be offered, to whichever proxy is now set
    proxy->setUser(mProxyUsername);
    proxy->setPassword(mProxyPassword);

    return mpConnectionProxy;
}

void Host::setProxyPassword(const QString& password)
{
    // The saved profile never holds it, so loading reads secure storage, which would hand back a cleared one. Only
    // when one was there to clear: an empty field can also be a password that could not be read at load.
    if (password.isEmpty() && !mProxyPassword.isEmpty() && !CredentialManager::removeCredential(getName(), qsl("proxy"))) {
        //: Shown in the profile's main window when the player cleared the proxy password but the saved copy of it could not be deleted
        postMessage(tr("[ WARN ]  - The saved proxy password could not be deleted, so the next time this profile is loaded it will have that password again."));
    }
    mProxyPassword = password;
}

void Host::loadStoredPassword()
{
    if (MudletApp::storingPasswordsSecurely()) {
        loadSecuredPassword();
        return;
    }
    QString password{readProfileData(qsl("password"))};
    if (!password.isEmpty()) {
        setPass(password);
        password.clear();
    }
}

void Host::changeAddress(const QString& url, const int port, const bool tls)
{
    mUrl = url;
    mPort = port;
    mSslTsl = tls;
    // Even when it is the profile's address: connectToServer() and a telnets:// link dial elsewhere without changing it
    mUseTlsThisSession = false;
    mTelnet.mHostAddressChanged = true;
}

void Host::changeLogin(const QString& login)
{
    if (login == mLogin) {
        return;
    }
    mLogin = login;
    mTelnet.setAutoLoginPending(hasAutoLoginCredentials() && mTelnet.autoLoginTimersRunning());
}

void Host::changeGivenPass(const QString& password)
{
    if (password.isEmpty() && !mPassGiven) {
        return;
    }
    SecureStringUtils::secureStringClear(mPass);
    mPassGiven = false;
    if (password.isEmpty()) {
        loadStoredPassword();
    } else {
        givePass(password);
    }
    mTelnet.setAutoLoginPending(hasAutoLoginCredentials() && mTelnet.autoLoginTimersRunning());
}

void Host::changeGivenProxyPass(const QString& password)
{
    if (password.isEmpty() && !mProxyPassGiven) {
        return;
    }
    SecureStringUtils::secureStringClear(mProxyPassword);
    mProxyPassGiven = false;
    if (password.isEmpty()) {
        mProxyPassword = CredentialManager::retrieveCredential(getName(), "proxy");
    } else {
        giveProxyPass(password);
    }
}

void Host::loadSecuredPassword()
{
    // Use async API for QtKeychain integration with file fallback
    lookUpSecuredPassword(new CredentialManager(this));
}

void Host::lookUpSecuredPassword(CredentialManager* credManager)
{
    // From here until the lookup answers there is a password on its way, which is what keeps the
    // auto-login arming its password step for it
    mSecuredPasswordPending = true;
    mPassTakenFromFileAheadOfKeychain = false;

    credManager->retrievePassword(
            getName(),
            "character",
            [this, credManager](bool success, const QString& password, const QString& errorMessage, CredentialManager::ReadOutcome outcome) {
                securedPasswordAnswered(success, password, errorMessage, outcome == CredentialManager::ReadOutcome::TimedOut);
#if defined(Q_OS_ANDROID)
                // Not a timeout, as a timed-out read can still be answered late. Unavailable too: on Android that is
                // not the desktop's missing service but a KeyStore error, such as an entry whose key is gone or that
                // would not decrypt.
                mSecuredPasswordUnreadable = outcome == CredentialManager::ReadOutcome::Unreadable || outcome == CredentialManager::ReadOutcome::Unavailable;
#else
                // Only a refusal: a timed-out read can still be answered late. Not for Unavailable: a desktop
                // with no keychain service says so on every load, password or not.
                mSecuredPasswordUnreadable = outcome == CredentialManager::ReadOutcome::Unreadable;
#endif

                // Clean up the credential manager
                credManager->deleteLater();
            },
            this,
            [this](bool success, const QString& password, const QString& errorMessage) {
                securedPasswordAnswered(success, password, errorMessage, false);
            });
}

void Host::reportUnreadableSavedPassword()
{
    // Once per load, as a reconnect has no more of a password than the first connection had
    if (!mSecuredPasswordUnreadable || mLogin.isEmpty() || !mPass.isEmpty() || mPassGiven) {
        return;
    }
    mSecuredPasswordUnreadable = false;
    // A refusal does not say a password is there, so the message doesn't either
#if defined(Q_OS_ANDROID)
    // The KeyStore has nothing to unlock, so there is no unlock advice
    //: Shown in the profile's console when the automatic login reaches its password step and Mudlet could not check for a saved character password, in Android's KeyStore or its encrypted file, so none is sent
    postMessage(tr("[ WARN ]  - Could not check for a saved password, so none will be sent automatically. Type your password when the game asks for it."));
#else
    //: Shown in the profile's console when the automatic login reaches its password step and Mudlet could not check for a saved character password, e.g. because the computer's password manager is locked, so none is sent
    postMessage(tr("[ WARN ]  - Could not check for a saved password, so none will be sent automatically. "
                   "If your computer's password manager is locked, unlock it and reopen the profile; otherwise type your password when the game asks for it."));
#endif
}

void Host::useEncryptedFilePasswordWhileKeychainIsSilent()
{
    if (!mSecuredPasswordPending || mPassGiven || !mPass.isEmpty()) {
        return;
    }
    QString password = CredentialManager::retrieveCredential(getName(), qsl("character"));
    if (password.isEmpty()) {
        return;
    }
    qWarning() << "Host::useEncryptedFilePasswordWhileKeychainIsSilent() - the keychain has not answered by the auto-login's password step, so the encrypted file's copy is sent";
    mPass = std::move(password);
    mPassTakenFromFileAheadOfKeychain = true;
}

void Host::securedPasswordAnswered(bool success, const QString& password, const QString& errorMessage, bool timedOut)
{
    // A lookup that gave up waiting on the keychain is the one failure that is not final: the
    // user can still answer the prompt it was waiting behind, so the password step stays armed
    mSecuredPasswordPending = !success && timedOut;

    if (success && !password.isEmpty()) {
        mPassFilledInByDialog.clear();
        // A later answer replaces an earlier one, as the keychain's does the encrypted file's at a deadline,
        // but not one given for the run or typed in the connection dialog
        if (!mPassGiven) {
            const bool sentAnOlderCopy = mPassTakenFromFileAheadOfKeychain && password != mPass;
            setPass(password);
            if (sentAnOlderCopy) {
                mPassTakenFromFileAheadOfKeychain = false;
                //: Shown in the game window when the computer's password manager (keychain) was slow to answer, so the automatic login sent the copy of the password saved in Mudlet's own encrypted file, and the password manager later answered with a different password
                postMessage(tr("[ WARN ]  - Your computer's password manager answered after the automatic login had sent the copy of this password saved by Mudlet, and its password is different. "
                               "If the game refused the password, reconnect to use the newer one."));
            }
        }
        // The auto-login is timer based, so a password this slow (the user answering the
        // keychain prompt after the game had reached its password prompt) has already missed
        // its turn. The telnet side knows whether the game is still waiting for it:
        mTelnet.sendOutstandingAutoLoginPassword();
        QString passwordCopy = password; // Make a copy for secure clearing
        SecureStringUtils::secureStringClear(passwordCopy);
    } else {
        if (!success && !errorMessage.isEmpty()) {
            qDebug() << "Host::loadSecuredPassword() - Failed to retrieve password:" << errorMessage;
        }
        if (!mSecuredPasswordPending && !mPassFilledInByDialog.isEmpty()) {
            setPassFilledInByDialog(mPassFilledInByDialog);
            mPassFilledInByDialog.clear();
            mTelnet.sendOutstandingAutoLoginPassword();
        }
    }
    // A refused or empty keychain must not go on holding the hidden-input box back
    mTelnet.setAutoLoginPending(hasAutoLoginCredentials() && mTelnet.autoLoginTimersRunning());
}

// Only needed for places outside of this class:
void Host::updateAnsi16ColorsInTable()
{
    mLuaInterpreter.updateAnsi16ColorsInTable();
}

void Host::updateExtendedAnsiColorsInTable()
{
    mLuaInterpreter.updateExtendedAnsiColorsInTable();
}

void Host::setPlayerRoomStyleDetails(const quint8 styleCode, const quint8 outerDiameter, const quint8 innerDiameter, const QColor& outerColor, const QColor& innerColor)
{
    mPlayerRoomStyle = styleCode;
    mPlayerRoomOuterDiameterPercentage = outerDiameter;
    mPlayerRoomInnerDiameterPercentage = innerDiameter;
    mPlayerRoomOuterColor = outerColor;
    mPlayerRoomInnerColor = innerColor;
}

void Host::getPlayerRoomStyleDetails(quint8& styleCode, quint8& outerDiameter, quint8& innerDiameter, QColor& primaryColor, QColor& secondaryColor)
{
    styleCode = mPlayerRoomStyle;
    outerDiameter = mPlayerRoomOuterDiameterPercentage;
    innerDiameter = mPlayerRoomInnerDiameterPercentage;
    primaryColor = mPlayerRoomOuterColor;
    secondaryColor = mPlayerRoomInnerColor;
}

// Used to set the searchOptions here and the one in the editor if present, for
// use by the XMLimporter class:
void Host::setSearchOptions(const enums::EditorSearchOptions optionsState)
{
    mSearchOptions = optionsState;
    emit signal_editorSearchOptionsChanged(optionsState);
}

void Host::setBufferSearchOptions(const enums::BufferSearchOptions optionsState)
{
    mBufferSearchOptions = optionsState;
}

void Host::setShowIdsInEditor(const bool isShown)
{
    mShowIDsInEditor = isShown;
    emit signal_showIdsInEditorChanged(isShown);
}

void Host::setFolderViewInEditor(const bool enabled)
{
    if (mFolderViewInEditor != enabled) {
        mFolderViewInEditor = enabled;
        emit signal_folderViewInEditorChanged(enabled);
    }
}

// Hands TMap::mpMapper back to this profile's own mapper. The map dock and the
// detached windows borrow it while they show a map of their own, and every one
// of them gives it back through here.
void Host::restoreOwnMapper()
{
    if (!mpMap) {
        return;
    }

    consoleFrontend()->restoreOwnMapper();
}

std::pair<bool, QString> Host::setMapperTitle(const QString& title)
{
    const QString newTitle = title.isEmpty() ? tr("Map - %1").arg(mHostName) : title;
    if (!consoleFrontend()->setMapWidgetTitle(newTitle)) {
        return {false, qsl("no floating/dockable type map window found")};
    }

    return {true, QString()};
}

std::optional<QString> Host::getMapperTitle() const
{
    return consoleFrontend()->mapWidgetTitle();
}

std::pair<int, QString> Host::createMapView(int areaId)
{
    if (!mpMap) {
        return {0, qsl("no map present or loaded")};
    }

    return mpMap->mapViewsFrontend()->createView(areaId);
}

std::pair<bool, QString> Host::closeMapView(int viewId)
{
    if (!mpMap) {
        return {false, qsl("no map present or loaded")};
    }

    return mpMap->mapViewsFrontend()->closeView(viewId);
}

std::pair<int, QString> Host::closeAllMapViews()
{
    if (!mpMap) {
        return {0, qsl("no map present or loaded")};
    }

    return {mpMap->mapViewsFrontend()->closeAllViews(), QString()};
}

QList<int> Host::getMapViewIds() const
{
    if (!mpMap) {
        qWarning() << "Host::getMapViewIds() - no map present or loaded";
        return {};
    }

    return mpMap->mapViewsFrontend()->getViewIds();
}

void Host::setDebugShowAllProblemCodepoints(const bool state)
{
    if (mDebugShowAllProblemCodepoints != state) {
        mDebugShowAllProblemCodepoints = state;
        emit signal_changeDebugShowAllProblemCodepoints(state);
    }
}

void Host::raiseSettingChangedEvent(const QString& settingName, const bool value)
{
    // The main window reads the profile's own file before it makes the console, so a value arriving from it is not
    // a change to report. With no main window there is never a console, and every change is reported.
    if (TAppFrontend::hasView() && !hasConsoleView()) {
        return;
    }

    TEvent event{};
    event.mArgumentList.append(qsl("sysSettingChanged"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(settingName);
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(value ? qsl("1") : qsl("0"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_BOOLEAN);
    raiseEvent(event);
}

void Host::changeSetting(bool& setting, const bool state, const QString& settingName)
{
    if (setting == state) {
        return;
    }
    setting = state;
    raiseSettingChangedEvent(settingName, state);
}

void Host::setEnableClosedCaption(const bool state)
{
    changeSetting(mEnableClosedCaption, state, qsl("enableClosedCaption"));
}

void Host::setAccessibleLabels(const bool state)
{
    if (mAccessibleLabels == state) {
        return;
    }
    mAccessibleLabels = state;
    for (const TLabelModel* pModel : mWindowRegistry.labelModels()) {
        pModel->accessibilityChanged(TLabelModel::AccessibilityChange::KeyboardAccess);
    }
    raiseSettingChangedEvent(qsl("accessibleLabels"), state);
}

void Host::setAdvertiseScreenReader(const bool state)
{
    if (mAdvertiseScreenReader == state) {
        return;
    }
    mAdvertiseScreenReader = state;
    // The game hears about it before the scripts do, so a handler that writes
    // the value back leaves it informed of the final value by the nested call
    // rather than of a value that no longer holds:
    mTelnet.sendInfoNewEnvironValue(qsl("SCREEN_READER"));
    mTelnet.sendInfoNewEnvironValue(qsl("MTTS"));
    raiseSettingChangedEvent(qsl("advertiseScreenReader"), state);
}

void Host::setAnnounceIncomingText(const bool state)
{
    changeSetting(mAnnounceIncomingText, state, qsl("announceIncomingText"));
}

void Host::setMapperPanelVisible(const bool state)
{
    consoleFrontend()->setMapperPanelVisible(state);
    changeSetting(mShowPanel, state, qsl("mapperPanelVisible"));
}

void Host::setCompactInputLine(const bool state)
{
    if (mCompactInputLine != state) {
        mCompactInputLine = state;
        // While the profile's XML is read there is no console view yet, so the
        // console's constructor applies the setting read:
        consoleFrontend()->setCompactInputLine(state);
        raiseSettingChangedEvent(qsl("compactInputLine"), state);
    }
}

QPair<bool, QStringList> Host::getLines(const QString& windowName, const int lineFrom, const int lineTo)
{
    auto pModel = consoleModelNamed(windowName);
    if (!pModel) {
        QStringList failMessage;
        failMessage << qsl("mini console, user window or buffer '%1' not found").arg(windowName);
        return qMakePair(false, failMessage);
    }
    return qMakePair(true, pModel->lines(lineFrom, lineTo));
}

// Hands the view the cue for what a console model write did: new lines to show, or lines to repaint.
static void showConsoleWrite(TConsoleModel& model, const TConsoleModel::WriteResult& result)
{
    if (result.appended) {
        emit model.mNotifier.newLinesWritten();
    } else if (result.firstLine >= 0) {
        emit model.mNotifier.linesChanged(result.firstLine, result.lastLine);
    }
}

void Host::echoWindowLink(TConsoleModel& model, const QString& text, QStringList commands, QStringList hints, const bool useCurrentFormat, const QVector<int>& luaReferences)
{
    model.echoLink(text, commands, hints, useCurrentFormat, luaReferences);
    emit model.mNotifier.newLinesWritten();
}

bool Host::insertWindowLink(TConsoleModel& model, const QString& text, QStringList commands, QStringList hints, const bool useCurrentFormat, const QVector<int>& luaReferences)
{
    const TConsoleModel::WriteResult result = model.insertLink(text, commands, hints, useCurrentFormat, luaReferences);
    showConsoleWrite(model, result);
    return !result.linkDropped;
}

bool Host::setWindowLink(TConsoleModel& model, const QStringList& commands, const QStringList& hints, const QVector<int>& luaReferences)
{
    if (!model.setLink(commands, hints, luaReferences)) {
        return false;
    }
    markSelectionDirty(model);
    return true;
}

bool Host::insertWindowText(const QString& name, const QString& text)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return false;
    }
    showConsoleWrite(*pModel, pModel->insertText(text));
    return true;
}

bool Host::replaceWindowText(const QString& name, const QString& text, const bool keepColor)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return false;
    }
    pModel->replace(text, keepColor);
    markSelectionDirty(*pModel);
    return true;
}

std::pair<bool, QString> Host::openWindow(const QString& name, bool loadLayout, bool autoDock, const QString& area)
{
    if (name.isEmpty()) {
        return {false, QLatin1String("an userwindow cannot have an empty string as its name")};
    }

    //Dont create Userwindow if there is a Label with the same name already. It breaks the UserWindow
    if (mWindowRegistry.hasLabel(name)) {
        return {false, qsl("label with the name '%1' already exists").arg(name)};
    }

    // A user window holds a console and a dock under its name, so a name holding
    // only one of them belongs to something else, such as a miniconsole or buffer
    const bool hasConsole = mWindowRegistry.hasSubConsole(name);
    if (hasConsole != mWindowRegistry.hasDockWidget(name)) {
        return {false, qsl("userwindow '%1' already exists").arg(name)};
    }
    Q_ASSERT_X(!hasConsole || mWindowRegistry.subConsoleKind(name) == TWindowRegistry::SubConsoleKind::UserWindow,
               "Host::openWindow(...)",
               "An existing console with a dock was expected to be a User Window but it isn't");

    // An unknown area still opens the window, just where it already was
    // A handler this call runs, as the window is made, as the layout loads or as it shows, can delete it or put another in
    // its place: either way, the window this call opened is gone
    if (!consoleFrontend()->openUserWindow(name, loadLayout, autoDock, area) || mWindowRegistry.subConsoleKind(name) != TWindowRegistry::SubConsoleKind::UserWindow) {
        return {false, qsl("userwindow '%1' was deleted while it was being opened").arg(name)};
    }
    static const QStringList knownAreas{qsl("f"), qsl("floating"), qsl("r"), qsl("right"), qsl("l"), qsl("left"), qsl("t"), qsl("top"), qsl("b"), qsl("bottom")};
    if (!area.isEmpty() && !knownAreas.contains(area)) {
        return {false, qsl(R"(docking option "%1" not available. available docking options are "t" top, "b" bottom, "r" right, "l" left and "f" floating)").arg(area)};
    }
    return {true, QString()};
}

// Must refuse up front: the views put an element with an unresolvable parent into the main console,
// over the game text.
// "main" is matched case-insensitively, as Host::setWindow() does.
bool Host::parentWindowMissing(const QString& windowname) const
{
    if (windowname.isEmpty() || !windowname.compare(QLatin1String("main"), Qt::CaseInsensitive)) {
        return false;
    }
    return !mWindowRegistry.hasDockWidget(windowname) && !mWindowRegistry.hasScrollBox(windowname);
}

std::pair<bool, QString> Host::createMiniConsole(const QString& windowname, const QString& name, int x, int y, int width, int height)
{
    // Nothing could delete it: deleteMiniConsole() refuses the empty name
    if (name.isEmpty()) {
        return {false, QLatin1String("a miniconsole cannot have an empty string as its name")};
    }
    if (parentWindowMissing(windowname)) {
        return {false, qsl("window '%1' not found").arg(windowname)};
    }

    if (mWindowRegistry.hasLabel(name)) {
        return {false, qsl("label with the name '%1' already exists").arg(name)};
    }

    if (!mWindowRegistry.hasSubConsole(name)) {
        // The null view would make it in its main window, as it has no record of a detached view's windows
        if (!hasConsoleView() && !mpNullConsoleFrontend->ownsContainer(windowname)) {
            return TNullConsoleFrontend::noView();
        }
        consoleFrontend()->addMiniConsole(windowname, name, x, y, width, height);
        return {true, QString()};
    }
    if (!mWindowRegistry.hasDockWidget(name)) {
        // CHECK: The absence of an explicit return statement in this block means that
        // reusing an existing mini console causes the lua function to seem to
        // fail - is this as per Wiki?
        // This part was causing problems with UserWindows
        consoleFrontend()->resizeSubConsole(name, width, height);
        consoleFrontend()->moveSubConsole(name, x, y);
        return {false, qsl("miniconsole '%1' already exists, moving/resizing '%1'").arg(name)};
    }
    return {false, qsl("miniconsole/userwindow '%1' already exists").arg(name)};
}

std::pair<bool, QString> Host::createScrollBox(const QString& windowname, const QString& name, int x, int y, int width, int height) const
{
    if (name.isEmpty()) {
        return {false, QLatin1String("a scrollbox cannot have an empty string as its name")};
    }
    if (parentWindowMissing(windowname)) {
        return {false, qsl("window '%1' not found").arg(windowname)};
    }

    if (mWindowRegistry.hasLabel(name)) {
        return {false, qsl("label with the name '%1' already exists").arg(name)};
    }

    if (!mWindowRegistry.hasScrollBox(name)) {
        if (!hasConsoleView() && !mpNullConsoleFrontend->ownsContainer(windowname)) {
            return TNullConsoleFrontend::noView();
        }
        if (consoleFrontend()->createScrollBox(windowname, name, x, y, width, height)) {
            return {true, QString()};
        }
    } else {
        consoleFrontend()->resizePlainWindow(name, width, height);
        consoleFrontend()->movePlainWindow(name, x, y);
        return {false, qsl("scrollBox '%1' already exists, moving/resizing '%1'").arg(name)};
    }
    return {false, qsl("scrollBox '%1' already exists").arg(name)};
}

std::pair<bool, QString> Host::createLabel(const QString& windowname, const QString& name, int x, int y, int width, int height, bool fillBg, bool clickthrough)
{
    // Nothing could delete it: deleteLabel() refuses the empty name
    if (name.isEmpty()) {
        return {false, QLatin1String("a label cannot have an empty string as its name")};
    }
    if (parentWindowMissing(windowname)) {
        return {false, qsl("window '%1' not found").arg(windowname)};
    }

    if (mWindowRegistry.hasLabel(name)) {
        return {false, qsl("label '%1' already exists").arg(name)};
    }
    if (mWindowRegistry.hasSubConsole(name)) {
        return {false, qsl("a miniconsole/userwindow with the name '%1' already exists").arg(name)};
    }
    if (mWindowRegistry.hasPlainWindow(name)) {
        return {false, qsl("a scroll box, command line or text edit with the name '%1' already exists").arg(name)};
    }
    if (!hasConsoleView() && !mpNullConsoleFrontend->ownsContainer(windowname)) {
        return TNullConsoleFrontend::noView();
    }
    consoleFrontend()->createLabel(windowname, name, x, y, width, height, fillBg, clickthrough);
    return {true, QString()};
}

std::pair<bool, QString> Host::deleteLabel(const QString& name)
{
    if (name.isEmpty()) {
        return {false, QLatin1String("a label cannot have an empty string as its name")};
    }
    if (!mWindowRegistry.hasLabel(name)) {
        // Message is of the form needed for a Lua API function call run-time error
        return {false, qsl("label name '%1' not found").arg(name)};
    }

    consoleFrontend()->deleteLabel(name);
    if (mWindowRegistry.hasLabel(name)) {
        // One the current view has no record of, such as a detached view's
        return {false, qsl("label name '%1' could not be deleted").arg(name)};
    }
    // The view may only have scheduled the label's deletion by now
    TEvent mudletEvent{};
    mudletEvent.mArgumentList.append(QLatin1String("sysLabelDeleted"));
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mudletEvent.mArgumentList.append(name);
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    raiseEvent(mudletEvent);
    return {true, QString()};
}

std::pair<bool, QString> Host::deleteMiniConsole(const QString& name)
{
    if (name.isEmpty()) {
        return {false, QLatin1String("a miniconsole cannot have an empty string as its name")};
    }
    if (!mWindowRegistry.hasSubConsole(name)) {
        // Message is of the form needed for a Lua API function call run-time error
        return {false, qsl("miniconsole name '%1' not found").arg(name)};
    }

    consoleFrontend()->deleteMiniConsole(name);
    if (mWindowRegistry.hasSubConsole(name)) {
        // One the current view has no record of, such as a detached view's
        return {false, qsl("miniconsole name '%1' could not be deleted").arg(name)};
    }
    // The view may only have scheduled the console's deletion by now
    TEvent mudletEvent{};
    mudletEvent.mArgumentList.append(QLatin1String("sysMiniConsoleDeleted"));
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mudletEvent.mArgumentList.append(name);
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    raiseEvent(mudletEvent);
    return {true, QString()};
}

bool Host::setClickthrough(const QString& name, bool clickthrough)
{
    return consoleFrontend()->setLabelClickThrough(name, clickthrough);
}

bool Host::setLabelStyleSheet(const QString& name, const QString& styleSheet)
{
    return consoleFrontend()->setLabelStyleSheet(name, styleSheet).first;
}

bool Host::setLinkStyle(const QString& name, const QString& linkColor, const QString& linkVisitedColor, bool underline)
{
    return consoleFrontend()->setLabelLinkStyle(name, linkColor, linkVisitedColor, underline);
}

bool Host::resetLinkStyle(const QString& name)
{
    return consoleFrontend()->resetLabelLinkStyle(name);
}

bool Host::clearVisitedLinks(const QString& name)
{
    return consoleFrontend()->clearLabelVisitedLinks(name);
}

void Host::hideMudletsVariables()
{
    auto varUnit = getLuaInterface()->getVarUnit();

    // remember which users' saved variables shouldn't be hidden: every one not
    // hidden as Mudlet's own, the ones the user hid included
    QVector<QString> unhideSavedVars;
    for (const auto& savedVariable : std::as_const(varUnit->savedVars)) {
        const QString variable = VarUnit::shortPathOfSavedPath(savedVariable);
        if (!varUnit->hidden.contains(variable)) {
            unhideSavedVars.append(variable);
        }
    }

    // mark all currently loaded Lua variables as hidden
    // this covers entirety of Mudlets API (good!) and but unfortunately
    // user's saved variables as well
    LuaInterface* lI = getLuaInterface();
    lI->getVars(true);

    // unhide user's saved variables. One the user hid stays hidden by the user
    // alone, so like any member the user hid it goes into a save with its table
    // and unticking it leaves it out (VarUnit::ridesAlong())
    for (const auto& variable : std::as_const(unhideSavedVars)) {
        const bool hiddenByUser = varUnit->hiddenByUser.contains(variable);
        varUnit->removeHidden(variable);
        if (hiddenByUser) {
            varUnit->addHidden(variable);
        }
    }
}

bool Host::createBuffer(const QString& name)
{
    if (mWindowRegistry.hasSubConsole(name) || mWindowRegistry.hasLabel(name)) {
        return false;
    }
    consoleFrontend()->createBuffer(name);
    return true;
}

// Doesn't work on the errors or central debug consoles:
bool Host::clearWindow(const QString& name)
{
    auto pModel = consoleModelNamed(name);
    if (!pModel) {
        return false;
    }
    pModel->clear();
    emit pModel->mNotifier.bufferCleared();
    return true;
}

bool Host::showWindow(const QString& name)
{
    // check labels first as they are shown/hidden more often
    if (mWindowRegistry.hasLabel(name)) {
        return consoleFrontend()->showLabel(name);
    }

    if (mWindowRegistry.hasSubConsole(name)) {
        return consoleFrontend()->showSubConsole(name);
    }

    if (mWindowRegistry.hasPlainWindow(name)) {
        return consoleFrontend()->showPlainWindow(name);
    }

    return false;
}

bool Host::hideWindow(const QString& name)
{
    // check labels first as they are shown/hidden more often
    if (mWindowRegistry.hasLabel(name)) {
        return consoleFrontend()->hideLabel(name);
    }

    if (mWindowRegistry.hasSubConsole(name)) {
        return consoleFrontend()->hideSubConsole(name);
    }

    if (mWindowRegistry.hasPlainWindow(name)) {
        return consoleFrontend()->hidePlainWindow(name);
    }

    return false;
}

bool Host::resizeWindow(const QString& name, int x1, int y1)
{
    if (mWindowRegistry.hasLabel(name)) {
        return consoleFrontend()->resizeLabel(name, x1, y1);
    }

    if (mWindowRegistry.hasSubConsole(name)) {
        return consoleFrontend()->resizeSubConsole(name, x1, y1);
    }

    if (mWindowRegistry.hasPlainWindow(name)) {
        return consoleFrontend()->resizePlainWindow(name, x1, y1);
    }

    return false;
}

bool Host::moveWindow(const QString& name, int x1, int y1)
{
    if (mWindowRegistry.hasLabel(name)) {
        return consoleFrontend()->moveLabel(name, x1, y1);
    }

    if (mWindowRegistry.hasSubConsole(name)) {
        return consoleFrontend()->moveSubConsole(name, x1, y1);
    }

    if (mWindowRegistry.hasPlainWindow(name)) {
        return consoleFrontend()->movePlainWindow(name, x1, y1);
    }

    return false;
}

std::pair<bool, QString> Host::setWindow(const QString& windowname, const QString& name, int x1, int y1, bool show)
{
    //checks - for reasons why the indicated thing might not be moved to the indicated destination
    if (mWindowRegistry.hasDockWidget(name)) {
        return {false, qsl("element '%1' is the base of a floating/dockable user window and may not be moved").arg(name)};
    }
    if (consoleFrontend()->mapWidgetCreated()) {
        if (!name.compare(QLatin1String("mapper"), Qt::CaseInsensitive)) {
            return {false, qsl("element '%1' is the map in a floating/dockable window and may not be moved").arg(name)};
        }
        if (!windowname.compare(QLatin1String("mapper"), Qt::CaseInsensitive)) {
            return {false, qsl("window '%1' is the map in a floating/dockable window and may not receive other elements").arg(windowname)};
        }
    }

    if (!mWindowRegistry.hasScrollBox(windowname) && !mWindowRegistry.hasDockWidget(windowname) && windowname.compare(QLatin1String("main"), Qt::CaseInsensitive)) {
        // Third argument is non-zero (i.e. true) if the window name is NOT
        // the given string:
        return {false, qsl("window '%1' not found").arg(windowname)};
    }

    if (mWindowRegistry.hasLabel(name)) {
        if (consoleFrontend()->reparentLabel(windowname, name, x1, y1, show)) {
            return {true, QString()};
        }
        if (!hasConsoleView()) {
            // A detached view's, which only that view can move
            return TNullConsoleFrontend::noView();
        }
        return {false, qsl("element '%1' not found").arg(name)};
    }

    return consoleFrontend()->reparentWindow(windowname, name, x1, y1, show);
}

std::pair<bool, QString> Host::openMapWidget(const QString& area, int x, int y, int width, int height)
{
    if (!consoleFrontend()->mapWidgetCreated() && !hasMapper()) {
        showHideOrCreateMapper(true);
    }

    return consoleFrontend()->placeMapWidget(area, x, y, width, height);
}

// The inverse of moveMapWidget()/resizeMapWidget(), which reach the dock widget
// through openMapWidget().
std::optional<QRect> Host::mapWidgetGeometry() const
{
    return consoleFrontend()->mapWidgetGeometry();
}

void Host::refreshColours()
{
    if (!hasConsoleView()) {
        return;
    }

    consoleFrontend()->changeColors();
    mpMap->refreshMapperColours();
    for (const QString& subConsoleName : windowRegistry().subConsoleNames()) {
        consoleFrontend()->changeSubConsoleColors(subConsoleName);
    }
}

std::pair<bool, QString> Host::closeMapWidget()
{
    // Checked first so a profile that never made a widget is told apart from one that hid it.
    // createMapper() nulls the widget when it takes a hidden one over, so that also answers never-made.
    if (!consoleFrontend()->mapWidgetCreated()) {
        return {false, qsl("no map widget found to close")};
    }
    if (!consoleFrontend()->hideMapWidget()) {
        return {false, qsl("map widget already closed")};
    }
    return {true, QString()};
}

bool Host::closeWindow(const QString& name)
{
    // Unlike hideWindow() this one is deaf to labels, scroll boxes, command
    // lines and text boxes - only a sub-console can be closed by name
    if (mWindowRegistry.hasSubConsole(name)) {
        return consoleFrontend()->hideSubConsole(name);
    }
    return false;
}

bool Host::echoWindow(const QString& name, const QString& text)
{
    // Not consoleModelNamed(): echoUserWindow() does not take "main" or "" for the main console.
    if (auto pModel = mWindowRegistry.subConsoleModel(name)) {
        // A copy: a sysBufferShrinkEvent handler the append runs can change the current format
        const TChar format = pModel->mFormatCurrent;
        pModel->buffer.append(text, 0, text.size(), format.foreground(), format.background(), format.allDisplayAttributes());
        emit pModel->mNotifier.newLinesWritten();
        pModel->mirrorToStdOut(text, format);
        return true;
    }
    return consoleFrontend()->setLabelText(name, text);
}

bool Host::pasteWindow(const QString& name)
{
    // unlike paste(), never the main console
    auto pModel = mWindowRegistry.subConsoleModel(name);
    if (!pModel) {
        return false;
    }
    pasteClipboardInto(*pModel);
    return true;
}

bool Host::setCmdLineAction(const QString& name, const int func)
{
    return consoleFrontend()->setCommandLineAction(name, func);
}

bool Host::resetCmdLineAction(const QString& name)
{
    return consoleFrontend()->resetCommandLineAction(name);
}

bool Host::setLabelClickCallback(const QString& name, const int func)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setClick(func);
        return true;
    }
    return false;
}

bool Host::setLabelLiveRegion(const QString& name, TLabelLiveRegion liveRegion)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setLiveRegion(liveRegion);
        return true;
    }
    return false;
}

bool Host::setLabelAccessibleValue(const QString& name, std::optional<TLabelAccessibleValue> value)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setAccessibleValue(value);
        return true;
    }
    return false;
}

bool Host::setLabelAccessibleName(const QString& name, const QString& accessibleName)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setAccessibleName(accessibleName);
        return true;
    }
    return false;
}

bool Host::setLabelAccessibleButton(const QString& name, std::optional<bool> button)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setAccessibleButton(button);
        return true;
    }
    return false;
}

bool Host::setLabelDoubleClickCallback(const QString& name, const int func)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setDoubleClick(func);
        return true;
    }
    return false;
}

bool Host::setLabelReleaseCallback(const QString& name, const int func)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setRelease(func);
        return true;
    }
    return false;
}

bool Host::setLabelMoveCallback(const QString& name, const int func)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setMove(func);
        return true;
    }
    return false;
}

bool Host::setLabelWheelCallback(const QString& name, const int func)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setWheel(func);
        return true;
    }
    return false;
}

bool Host::setLabelOnEnter(const QString& name, const int func)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setEnter(func);
        return true;
    }
    return false;
}

bool Host::setLabelOnLeave(const QString& name, const int func)
{
    auto* pModel = mWindowRegistry.labelModel(name);
    if (pModel) {
        pModel->setLeave(func);
        return true;
    }
    return false;
}

std::pair<bool, QString> Host::setMovie(const QString& name, const QString& moviePath)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return {false, qsl("label '%1' does not exist").arg(name)};
    }

    return consoleFrontend()->setLabelMovie(name, moviePath);
}

QSize Host::calcFontSize(const QString& windowName)
{
    return consoleFrontend()->consoleFontSize(windowName).value_or(QSize(-1, -1));
}

int Host::calcColumnWidth(const QString& windowName)
{
    if (!consoleFrontend()) {
        return -1;
    }

    return consoleFrontend()->consoleColumnWidth(windowName).value_or(-1);
}

bool Host::setProfileStyleSheet(const QString& styleSheet)
{
    mProfileStyleSheet = styleSheet;
    consoleFrontend()->setProfileStyleSheet(styleSheet);
    emit signal_profileStyleSheetChanged(styleSheet);
    return true;
}


bool Host::setBackgroundColor(const QString& name, int r, int g, int b, int alpha)
{
    if (consoleFrontend()->setSubConsoleBackgroundColor(name, QColor(r, g, b, alpha))) {
        return true;
    }

    return consoleFrontend()->setLabelBackgroundColor(name, QColor(r, g, b, alpha));
}

std::optional<QColor> Host::getBackgroundColor(const QString& name) const
{
    if (auto pModel = mWindowRegistry.subConsoleModel(name)) {
        return {pModel->mBgColor};
    }

    return consoleFrontend()->getLabelBackgroundColor(name);
}

static QString withoutSurroundingQuotes(const QString& path)
{
    const bool quoted = path.size() > 1 && path.front() == path.back() && (path.front() == QLatin1Char('"') || path.front() == QLatin1Char('\''));
    return quoted ? path.sliced(1, path.size() - 2) : path;
}

bool Host::setBackgroundImage(const QString& name, QString& imgPath, int mode, bool fullWindow)
{
    // Mode 4 ('style') is a raw QSS fragment (e.g. a gradient), not a literal file
    // path - normalising separators would corrupt any url()/gradient syntax in it:
    if (mode != 4) {
        if (QDir::homePath().contains('\\')) {
            imgPath.replace('/', R"(\)");
        } else {
            imgPath.replace('\\', "/");
        }
    }

    const bool mainConsole = name.isEmpty() || name.compare(qsl("main"), Qt::CaseSensitive) == 0;
    const bool label = !fullWindow && !mainConsole && mWindowRegistry.hasLabel(name);

    // Modes 1-3 hand the path to a style sheet url(), which shows nothing and
    // reports nothing for a missing file, a folder or a non-image, so check it
    // here, without the quotes that url() accepts around it. A label loads the
    // file itself and reports a failure already. An empty path is how scripts
    // cleared the image, so it is let through.
    if (!label && mode >= 1 && mode <= 3) {
        const QString filePath = withoutSurroundingQuotes(imgPath);
        if (!filePath.isEmpty() && !QImageReader(filePath).canRead()) {
            return false;
        }
    }

    if (fullWindow) {
        return consoleFrontend()->setWindowBackgroundImage(imgPath, mode);
    }

    if (mainConsole) {
        return consoleFrontend()->setConsoleBackgroundImage(imgPath, mode);
    }

    if (label) {
        return consoleFrontend()->setLabelBackgroundImage(name, imgPath);
    }

    return consoleFrontend()->setSubConsoleBackgroundImage(name, imgPath, mode);
}

bool Host::resetBackgroundImage(const QString& name, bool fullWindow)
{
    if (fullWindow) {
        return consoleFrontend()->resetWindowBackgroundImage();
    }

    if (name.isEmpty() || name.compare(qsl("main"), Qt::CaseSensitive) == 0) {
        consoleFrontend()->resetConsoleBackgroundImage();
        return true;
    }

    if (mWindowRegistry.hasLabel(name)) {
        return consoleFrontend()->resetLabelBackgroundImage(name);
    }

    return consoleFrontend()->resetSubConsoleBackgroundImage(name);
}

bool Host::setSvgTint(const QString& name, const QColor& color)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }

    return consoleFrontend()->setLabelSvgTint(name, color);
}

bool Host::resetSvgTint(const QString& name)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }

    return consoleFrontend()->resetLabelSvgTint(name);
}

bool Host::setSvgRotation(const QString& name, double angle)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }

    return consoleFrontend()->setLabelSvgRotation(name, angle);
}

bool Host::resetSvgRotation(const QString& name)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }

    return consoleFrontend()->resetLabelSvgRotation(name);
}

bool Host::setSvgShear(const QString& name, double shearX, double shearY)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }

    return consoleFrontend()->setLabelSvgShear(name, shearX, shearY);
}

bool Host::resetSvgShear(const QString& name)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }

    return consoleFrontend()->resetLabelSvgShear(name);
}

bool Host::resetSvgTransform(const QString& name)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }

    return consoleFrontend()->resetLabelSvgTransform(name);
}

bool Host::setLabelCanvas(const QString& name, int width, int height)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }
    return consoleFrontend()->setLabelCanvas(name, width, height);
}

bool Host::setLabelCanvasFromImage(const QString& name, const QString& path)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }
    return consoleFrontend()->setLabelCanvasFromImage(name, path);
}

bool Host::blitLabelTile(const QString& name, int destX, int destY, const QString& tilesetPath, int srcX, int srcY, int width, int height)
{
    if (!mWindowRegistry.hasLabel(name) || width <= 0 || height <= 0) {
        return false;
    }

    auto it = mLabelTilesetCache.find(tilesetPath);
    bool needsReload = (it == mLabelTilesetCache.end());
    QDateTime modified;

    if (!needsReload && it->lastChecked.elapsed() >= 2000) {
        it->lastChecked.restart();
        modified = QFileInfo(tilesetPath).lastModified();
        if (it->lastModified != modified) {
            needsReload = true;
        }
    }

    if (needsReload) {
        if (!modified.isValid()) {
            modified = QFileInfo(tilesetPath).lastModified();
        }
        QImage loaded(tilesetPath);
        if (loaded.isNull()) {
            return false;
        }
        if (loaded.format() != QImage::Format_ARGB32_Premultiplied) {
            loaded = std::move(loaded).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        }
        if (it == mLabelTilesetCache.end()) {
            constexpr int maxCachedTilesets = 16;
            while (mLabelTilesetOrder.size() >= maxCachedTilesets) {
                mLabelTilesetCache.remove(mLabelTilesetOrder.takeFirst());
            }
            mLabelTilesetOrder.append(tilesetPath);
        }
        QElapsedTimer timer;
        timer.start();
        it = mLabelTilesetCache.insert(tilesetPath, CachedTileset{std::move(loaded), modified, timer});
    }

    return consoleFrontend()->blitLabelTile(name, destX, destY, it->image, QRect(srcX, srcY, width, height));
}

bool Host::setLabelCanvasView(const QString& name, double centerX, double centerY, double zoom)
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }
    return consoleFrontend()->setLabelCanvasView(name, centerX, centerY, zoom);
}

std::optional<QPointF> Host::getLabelCanvasCoord(const QString& name, double labelX, double labelY) const
{
    if (!mWindowRegistry.hasLabel(name)) {
        return std::nullopt;
    }
    return consoleFrontend()->getLabelCanvasCoord(name, labelX, labelY);
}

bool Host::saveLabelCanvas(const QString& name, const QString& filePath) const
{
    if (!mWindowRegistry.hasLabel(name)) {
        return false;
    }
    return consoleFrontend()->saveLabelCanvas(name, filePath);
}

bool Host::setCommandBackgroundColor(const QString& name, int r, int g, int b, int alpha)
{
    return consoleFrontend()->setSubConsoleCommandBackgroundColor(name, QColor(r, g, b, alpha));
}

bool Host::setCommandForegroundColor(const QString& name, int r, int g, int b, int alpha)
{
    return consoleFrontend()->setSubConsoleCommandForegroundColor(name, QColor(r, g, b, alpha));
}

void Host::setProfileBackgroundColor(const QColor& color)
{
    mBgColor = color;
    // Host outlives its main console; with no view, the buffer's colours must still follow:
    if (hasConsoleView()) {
        consoleFrontend()->setConsoleBgColor(color.red(), color.green(), color.blue(), color.alpha());
    } else {
        refreshMainConsoleColors();
    }
}

void Host::setProfileCommandBackgroundColor(const QColor& color)
{
    mCommandBgColor = color;
    // The main console's view reads this from the model, which exists with no view too:
    mpMainConsoleModel->mCommandBgColor = color;
}

void Host::setProfileCommandForegroundColor(const QColor& color)
{
    mCommandFgColor = color;
    // The main console's view reads this from the model, which exists with no view too:
    mpMainConsoleModel->mCommandFgColor = color;
}

// Returns true when a script has claimed the built-in map buttons for this
// profile via setConfig("mapperButton", ...): "disabled" swallows the request
// outright, "scripted" turns it into a sysMapButtonActivated event so the
// profile's UI package can show or hide its own map window instead.
bool Host::interceptMapperButton()
{
    if (mMapperButtonMode == MapperButtonMode::Disabled) {
        return true;
    }
    if (mMapperButtonMode == MapperButtonMode::Scripted) {
        TEvent event{};
        event.mArgumentList.append(QLatin1String("sysMapButtonActivated"));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        raiseEvent(event);
        return true;
    }
    return false;
}

// Needed to extract into a separate method from mudlet::slot_mapper() so that
// we can use it WITHOUT loading a file - at least for the
// Host::importMapFile(...) case that may need to create a map widget before it
// loads/imports a non-default (last saved map in profile's map directory).
void Host::showHideOrCreateMapper(const bool loadDefaultMap)
{
    if (hasMapper()) {
        toggleMapperVisibility();
        return;
    }

    createMapper(loadDefaultMap);
}

// Whether the profile's mapper currently counts as on screen - the same
// reading that toggleMapperVisibility() bases its decision on, shared so a
// menu label saying what the next activation will do cannot disagree with it.
bool Host::mapperShown() const
{
    if (!mpMap) {
        return false;
    }
    return consoleFrontend()->mapperShown();
}

void Host::toggleMapperVisibility()
{
    consoleFrontend()->setMapperShown(!mapperShown());
}

Host::NewMapperLoad Host::loadMapForNewMapper(const bool embedded)
{
    // Past closeChildren() with its view gone, the close is all that is left, so there is no map to show, and its
    // error log is not written to again
    if ((mIsClosingDown && !hasConsoleView()) || !mpMap->mpRoomDB->isEmpty()) {
        return NewMapperLoad::Skipped;
    }
    // Numbered as the GUI numbers them: case 2 is TMainConsole::createMapper()'s, case 3 the map widget's
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    QString preLoadTitle;
    QString loadTitle;
    if (embedded) {
        //: Heading in the map error log, written before an embedded mapper loads the profile's last saved map
        preLoadTitle = QCoreApplication::translate("TMainConsole", "Pre-Map loading(2) report");
        //: Heading in the map error log, written after an embedded mapper loaded the profile's last saved map; %1 is the time
        loadTitle = QCoreApplication::translate("TMainConsole", "Loading map(2) at %1 report").arg(now);
    } else {
        //: Heading in the map error log, written before the map window loads the profile's last saved map
        preLoadTitle = tr("Pre-Map loading(3) report");
        //: Heading in the map error log, written after the map window loaded the profile's last saved map; %1 is the time
        loadTitle = tr("Loading map(3) at %1 report").arg(now);
    }
    qDebug() << "Host::loadMapForNewMapper() - restore map case" << (embedded ? 2 : 3);
    mpMap->pushErrorMessagesToFile(preLoadTitle, true);
    const bool loaded = mpMap->restore(QString());
    if (loaded) {
        mpMap->audit();
        consoleFrontend()->showLoadedMap();
    }

    mpMap->pushErrorMessagesToFile(loadTitle, true);
    return loaded ? NewMapperLoad::Loaded : NewMapperLoad::Failed;
}

void Host::createMapper(const bool loadDefaultMap)
{
    auto hostName(getName());
    consoleFrontend()->createMapperDock(tr("Map - %1").arg(hostName), qsl("dockMap_%1").arg(hostName));

    const NewMapperLoad load = loadDefaultMap ? loadMapForNewMapper(false) : NewMapperLoad::Skipped;
    if (load == NewMapperLoad::Skipped) {
        // Needed to set the area selector widget to right area when map is
        // loaded by clicking on Map main toolbar button:
        consoleFrontend()->showMapAtPlayerArea();
    }
    consoleFrontend()->showNewMapperDock();
    if (load == NewMapperLoad::Loaded) {
        mpMap->raiseMapLoaded();
    }

    check_for_mappingscript();
    TEvent mapOpenedEvent{};
    mapOpenedEvent.mArgumentList.append(QLatin1String("sysMapWindowOpened"));
    mapOpenedEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    raiseEventWithOldName(mapOpenedEvent);
}

void Host::setDockLayoutUpdated(const QString& name)
{
    if (!hasConsoleView()) {
        return;
    }

    if (Q_LIKELY(mWindowRegistry.hasDockWidget(name)) && !mDockLayoutChanges.contains(name)) {
        consoleFrontend()->setDockLayoutChanged(name);
        mDockLayoutChanges.append(name);
    }
}

bool Host::commitLayoutUpdates(bool flush)
{
    bool updated = false;
    if (!flush) {
        // commit changes (or rather clear the layout changed flags) for dockwidget
        // consoles (user windows)
        for (const auto& dockedConsoleName : std::as_const(mDockLayoutChanges)) {
            if (consoleFrontend()->clearDockLayoutChanged(dockedConsoleName)) {
                updated = true;
            }
        }
    }
    mDockLayoutChanges.clear();

    if (flush) {
        consoleFrontend()->discardToolBarLayoutChanges();
    } else if (consoleFrontend()->commitToolBarLayoutChanges()) {
        updated = true;
    }
    return updated;
}

void Host::setupIreDriverBugfix()
{
    // IRE games suffer from unnecessary linebreaks across split packets
    // but other games implementing GA don't. Thus, only enable the workaround
    // for the former only

    // A catalog game is judged by the game, not by another address the player saved for it
    const auto game = TGameDetails::findGame(getName());
    const QString url = game != TGameDetails::scmDefaultGames.end() ? (*game).hostUrl : getUrl();
    const QStringList ireGameUrls{"achaea.com", "lusternia.com", "imperian.com", "aetolia.com", "starmourn.com"};
    if (ireGameUrls.contains(url, Qt::CaseInsensitive)) {
        set_USE_IRE_DRIVER_BUGFIX(true);
    }
}

void Host::setControlCharacterMode(const ControlCharacterMode mode)
{
    if (Q_UNLIKELY(!(mode == ControlCharacterMode::AsIs || mode == ControlCharacterMode::Picture || mode == ControlCharacterMode::OEM))) {
        return;
    }

    if (mControlCharacter != mode) {
        mControlCharacter = mode;
        emit signal_controlCharacterHandlingChanged(mode);
    }
}

bool Host::windowOutOfReach(const QString& name) const
{
    return TAppFrontend::hasView() && !hasConsoleView() && windowType(name) && !mpNullConsoleFrontend->holdsWindow(name);
}

std::optional<QString> Host::windowType(const QString& name) const
{
    if (Q_UNLIKELY(name == QLatin1String("main"))) {
        return {QLatin1String("main")};
    }

    if (mWindowRegistry.hasLabel(name)) {
        return {qsl("label")};
    }

    if (const auto kind = mWindowRegistry.subConsoleKind(name)) {
        switch (*kind) {
        case TWindowRegistry::SubConsoleKind::UserWindow:
            return {qsl("userwindow")};
        case TWindowRegistry::SubConsoleKind::Buffer:
            return {qsl("buffer")};
        case TWindowRegistry::SubConsoleKind::MiniConsole:
            return {qsl("miniconsole")};
        case TWindowRegistry::SubConsoleKind::Other:
            Q_UNREACHABLE();
            return {};
        }
    }

    if (mWindowRegistry.hasScrollBox(name)) {
        return {qsl("scrollbox")};
    }

    if (mWindowRegistry.hasCommandLine(name)) {
        return {qsl("commandline")};
    }

    if (mWindowRegistry.hasTextBox(name)) {
        return {qsl("textedit")};
    }

    return {};
}

std::optional<QString> Host::labelStyleSheet(const QString& name) const
{
    if (const TLabelModel* pLabel = mWindowRegistry.labelModel(name)) {
        return pLabel->mStyleSheet;
    }
    return {};
}

std::optional<QString> Host::labelToolTip(const QString& name) const
{
    if (const TLabelModel* pLabel = mWindowRegistry.labelModel(name)) {
        return pLabel->mToolTip;
    }
    return {};
}

std::optional<QString> Host::labelAccessibleName(const QString& name) const
{
    if (const TLabelModel* pLabel = mWindowRegistry.labelModel(name)) {
        return pLabel->effectiveAccessibleName();
    }
    return {};
}

std::optional<TLabelLiveRegion> Host::labelLiveRegion(const QString& name) const
{
    if (const TLabelModel* pLabel = mWindowRegistry.labelModel(name)) {
        return pLabel->mLiveRegion;
    }
    return {};
}

std::optional<std::optional<TLabelAccessibleValue>> Host::labelAccessibleValue(const QString& name) const
{
    if (const TLabelModel* pLabel = mWindowRegistry.labelModel(name)) {
        return pLabel->mAccessibleValue;
    }
    return {};
}

std::optional<QString> Host::labelAccessibleRole(const QString& name) const
{
    const TLabelModel* pLabel = mWindowRegistry.labelModel(name);
    if (!pLabel) {
        return {};
    }
    if (pLabel->actsAsButton()) {
        return qsl("button");
    }
    if (pLabel->mAccessibleValue) {
        return qsl("progressbar");
    }
    switch (pLabel->mShownContent) {
    case TLabelModel::ShownContent::Graphic:
        return qsl("graphic");
    case TLabelModel::ShownContent::Animation:
        return qsl("animation");
    case TLabelModel::ShownContent::Text:
        break;
    }
    return qsl("text");
}

std::optional<QFont> Host::labelFont(const QString& name) const
{
    if (const TLabelModel* pLabel = mWindowRegistry.labelModel(name)) {
        return pLabel->mFont;
    }
    return {};
}

std::optional<QString> Host::labelText(const QString& name) const
{
    if (const TLabelModel* pLabel = mWindowRegistry.labelModel(name)) {
        return pLabel->mText;
    }
    return {};
}

// Checks in the order setUserWindowTitle() does, so a miniconsole of that name is not reported as missing.
std::pair<bool, QString> Host::userWindowTitle(const QString& name) const
{
    if (name.isEmpty()) {
        return {false, qsl("a user window cannot have an empty string as its name")};
    }
    const auto kind = mWindowRegistry.subConsoleKind(name);
    if (!kind) {
        return {false, qsl("user window name '%1' not found").arg(name)};
    }
    if (*kind != TWindowRegistry::SubConsoleKind::UserWindow) {
        return {false, qsl("\"%1\" is not a user window").arg(name)};
    }
    const auto title = mWindowRegistry.userWindowTitle(name);
    if (!title) {
        return {false, qsl("internal error: TConsole \"%1\" is marked as a user window but does not have a TDockWidget to contain it").arg(name)};
    }
    return {true, *title};
}

std::optional<QString> Host::userWindowStyleSheet(const QString& name) const
{
    return mWindowRegistry.userWindowStyleSheet(name);
}

// Returns the position and size of a window element as the view last reported it
// (see TMainConsole::reportGeometry()), so this needs no widget.
std::optional<QRect> Host::windowGeometry(const QString& name) const
{
    if (name.isEmpty() || name == QLatin1String("main")) {
        // 0,0 rather than the console's pos(), which under multi-view is an
        // offset within the split; the size is mainWindowSize()'s so the two
        // functions cannot disagree.
        return {QRect(QPoint(0, 0), mainWindowSize().value_or(QSize()))};
    }
    if (const TLabelModel* pLabel = mWindowRegistry.labelModel(name)) {
        return pLabel->mGeometry;
    }
    if (mWindowRegistry.hasSubConsole(name)) {
        return mWindowRegistry.subConsoleGeometry(name);
    }
    if (mWindowRegistry.hasPlainWindow(name)) {
        return mWindowRegistry.plainWindowGeometry(name);
    }

    return {};
}

// As the view last reported it (see TMainConsole::reportMainWindowSize()).
std::optional<QSize> Host::mainWindowSize() const
{
    if (!hasConsoleView()) {
        if (mMainAreaPixels) {
            return mMainAreaPixels;
        }
        const QFontMetrics metrics(consoleFrontend()->mainTextFont());
        const QSize cells = mainAreaCells();
        return {QSize(cells.width() * metrics.averageCharWidth(), cells.height() * metrics.height())};
    }
    return {mWindowRegistry.mainWindowSize()};
}

std::optional<TMainWindowInfo> Host::mainWindowInfo() const
{
    const auto size = mainWindowSize();
    if (!size) {
        return {};
    }
    TMainWindowInfo info;
    if (mGivenMainWindowDevice) {
        info.device = *mGivenMainWindowDevice;
    } else {
        info.device.devicePixelRatio = consoleFrontend()->mainWindowPixelRatio();
    }
    info.size = QSizeF(*size) / info.device.pixelScale;
    return info;
}

void Host::setMainWindowDevice(const TMainWindowInfo::Device& device)
{
    mGivenMainWindowDevice = device;
    checkMainWindowClasses();
}

void Host::checkMainWindowClasses()
{
    // Till the scripts start there is no one to tell; startProfileScripts() takes what they start with
    if (!mAnnouncedMainWindowInfo || closeStarted()) {
        return;
    }
    const auto info = mainWindowInfo();
    if (!info) {
        return;
    }
    const bool changed = !info->sameClasses(*mAnnouncedMainWindowInfo);
    mAnnouncedMainWindowInfo = info;
    if (!changed) {
        return;
    }
    TEvent event{};
    event.mArgumentList.append(qsl("sysMainWindowClassChanged"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    raiseEvent(event);
}

void Host::setAdaptiveLayout(const QString& owner, const bool adaptive)
{
    const bool wasAdaptive = adaptiveLayout();
    if (adaptive) {
        mAdaptiveLayoutOwners.insert(owner);
    } else {
        mAdaptiveLayoutOwners.remove(owner);
    }
    // A reset tells the frontend once its scripts have all declared it again
    if (!mResetProfile && adaptiveLayout() != wasAdaptive) {
        emit signal_adaptiveLayoutChanged(adaptiveLayout());
    }
}

std::optional<QSize> Host::windowGridSize(const QString& name) const
{
    const TConsoleModel* pModel = consoleModelNamed(name);
    if (!pModel) {
        return {};
    }
    if (pModel == mpMainConsoleModel.get() && !hasConsoleView()) {
        return {QSize(mScreenWidth, mScreenHeight)};
    }
    return {pModel->mGridSize};
}

std::optional<int> Host::windowScroll(const QString& name) const
{
    TConsoleModel* pModel = consoleModelNamed(name);
    if (!pModel) {
        return {};
    }
    const int lastLine = pModel->buffer.getLastLineNumber();
    // Not mUpperPaneCursorY: that is only a copy taken at the last paint, and a pane
    // scrolled back may not paint again before a trim moves the line under it
    const std::optional<int> heldAt = (pModel == mpMainConsoleModel.get()) ? mpNullConsoleFrontend->newLinesHeldAt() : std::nullopt;
    const int line = hasConsoleView() ? pModel->buffer.mCursorY : pModel->mScrolledBackTo.value_or(heldAt.value_or(lastLine));
    return {std::max(std::min(line, lastLine), 0)};
}

std::optional<bool> Host::windowScrolling(const QString& name) const
{
    const TConsoleModel* pModel = consoleModelNamed(name);
    if (!pModel) {
        return {};
    }
    return {pModel->mScrollingEnabled};
}

std::optional<bool> Host::windowScrollBarVisible(const QString& name) const
{
    const TConsoleModel* pModel = consoleModelNamed(name);
    if (!pModel) {
        return {};
    }
    return {pModel->mScrollBarEnabled};
}

std::optional<QFont> Host::windowFont(const QString& name) const
{
    const TConsoleModel* pModel = consoleModelNamed(name);
    if (!pModel) {
        return {};
    }
    if (pModel == mpMainConsoleModel.get()) {
        return {consoleFrontend()->displayFont()};
    }
    return {pModel->mUpperPaneFont};
}

std::optional<int> Host::windowFontSize(const QString& name) const
{
    const TConsoleModel* pModel = consoleModelNamed(name);
    if (!pModel) {
        return {};
    }
    if (pModel == mpMainConsoleModel.get() && !hasConsoleView()) {
        return {consoleFrontend()->mainTextFont().pointSize()};
    }
    return {pModel->mUpperPaneFont.pointSize()};
}

std::optional<QString> Host::commandLineText(const QString& name) const
{
    return mWindowRegistry.commandLineText(name);
}

std::optional<QString> Host::commandLineStyleSheet(const QString& name) const
{
    return mWindowRegistry.commandLineStyleSheet(name);
}

std::optional<QString> Host::commandLinePlaceholder(const QString& name) const
{
    return mWindowRegistry.commandLinePlaceholder(name);
}

QString Host::defaultCommandLinePlaceholder()
{
    //: Placeholder shown in the empty main input line, only while Mudlet runs for the first time
    return MudletApp::firstLaunch() ? tr("Text to send to the game") : QString();
}

std::optional<bool> Host::commandLineSavesHistory(const QString& name) const
{
    return mWindowRegistry.commandLineSavesHistory(name);
}

std::optional<QString> Host::textBoxText(const QString& name) const
{
    return mWindowRegistry.textBoxText(name);
}

std::optional<QFont> Host::textBoxFont(const QString& name) const
{
    return mWindowRegistry.textBoxFont(name);
}

std::optional<QColor> Host::borderColor() const
{
    return {mpMainConsoleModel->mBorderColor};
}

std::optional<QSize> Host::userWindowSize(const QString& name) const
{
    if (auto size = mWindowRegistry.userWindowSize(name)) {
        return size;
    }
    return mainWindowSize();
}

// Returns whether a window element is currently visible, mirroring the widget
// dispatch of hideWindow()/showWindow() - user windows report their dock's
// visibility, which is what those toggle. Answered relative to the profile's
// own console: a child of a hidden user window still reads hidden, but a
// profile that is merely not the front tab does not. Read from what the view
// last reported (see TMainConsole::reportVisibility()), so this needs no widget.
std::optional<bool> Host::windowVisible(const QString& name) const
{
    if (name.isEmpty() || name == QLatin1String("main")) {
        // only the tab machinery hides the main console, and that is the hiding
        // this function looks past
        return {true};
    }
    if (const TLabelModel* pLabel = mWindowRegistry.labelModel(name)) {
        return pLabel->mVisible;
    }
    if (mWindowRegistry.hasSubConsole(name)) {
        return mWindowRegistry.subConsoleVisible(name);
    }
    if (mWindowRegistry.hasPlainWindow(name)) {
        return mWindowRegistry.plainWindowVisible(name);
    }

    return {};
}

void Host::setLargeAreaExitArrows(const bool state)
{
    if (mLargeAreaExitArrows != state) {
        mLargeAreaExitArrows = state;
        if (mpMap) {
            consoleFrontend()->setMapLargeAreaExitArrows(state);
            mpMap->requestMapRepaint();
        }
    }
}

const QString& Host::mapStyle() const
{
    return mpMapStyle->id;
}

bool Host::setMapStyle(const QString& id)
{
    const MapStyle* style = MapStyle::find(id);
    if (!style) {
        return false;
    }
    if (mpMapStyle != style) {
        mpMapStyle = style;
        if (mpMap) {
            mpMap->announceMapperSettingChanged(TMap::MapperSetting::Style);
        }
    }
    return true;
}

void Host::setEditorShowBidi(const bool state)
{
    if (mEditorShowBidi != state) {
        mEditorShowBidi = state;
        emit signal_editorShowBidiChanged(state);
    }
}

bool Host::caretEnabled() const
{
    return mCaretEnabled;
}

void Host::setCaretEnabled(bool enabled)
{
    mCaretEnabled = enabled;
    if (enabled) {
        // Stands down any hand-off to the command line still queued or retrying
        mFocusHandOffPending = false;
        ++mKeyboardHandOffs;
    }
    consoleFrontend()->setCaretMode(enabled);
}

#if defined(Q_OS_MACOS)
// The Ctrl key arrives as Qt::MetaModifier on macOS, where Qt::ControlModifier is Command
static constexpr Qt::KeyboardModifier caretControlKey = Qt::MetaModifier;
#else
static constexpr Qt::KeyboardModifier caretControlKey = Qt::ControlModifier;
#endif

// Whether this key press is the one selected in the accessibility preferences
// to toggle caret mode - such a press must reach the caret-toggling key
// handlers instead of being swallowed by an application-wide QShortcut,
// which the user could have remapped onto any of these keys:
bool Host::caretShortcutMatches(const QKeyEvent* ke) const
{
    return caretShortcutMatches(mCaretShortcut, ke->keyCombination());
}

bool Host::caretShortcutMatches(const CaretShortcut shortcut, const QKeyCombination combination)
{
    constexpr Qt::KeyboardModifiers allModifiers = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier | Qt::KeypadModifier | Qt::GroupSwitchModifier;
    constexpr Qt::KeyboardModifier controlKey = caretControlKey;
    const Qt::Key key = combination.key();
    const Qt::KeyboardModifiers modifiers = combination.keyboardModifiers();
    // A Shift+Tab press arrives as Key_Backtab, so a shortcut spelt with Shift and Tab is never the caret key's
    const bool tab = key == Qt::Key_Tab && !(modifiers & Qt::ShiftModifier);
    switch (shortcut) {
    case CaretShortcut::None:
        return false;
    case CaretShortcut::Tab:
        return tab && !(modifiers & controlKey);
    case CaretShortcut::CtrlTab:
        return tab && (modifiers & controlKey);
    case CaretShortcut::F6:
        return key == Qt::Key_F6 && (modifiers & allModifiers) == Qt::NoModifier;
    }
    return false;
}

QKeyCombination Host::caretShortcutCombination(const CaretShortcut shortcut)
{
    switch (shortcut) {
    case CaretShortcut::None:
        return QKeyCombination::fromCombined(0);
    case CaretShortcut::Tab:
        return QKeyCombination(Qt::Key_Tab);
    case CaretShortcut::CtrlTab:
        return QKeyCombination(caretControlKey, Qt::Key_Tab);
    case CaretShortcut::F6:
        return QKeyCombination(Qt::Key_F6);
    }
    return QKeyCombination::fromCombined(0);
}

void Host::setFocusOnHostActiveCommandLine()
{
    if (std::exchange(mFocusHandOffPending, true)) {
        return;
    }

    QTimer::singleShot(0ms, this, [this]() {
        if (mFocusHandOffPending) {
            consoleFrontend()->focusActiveCommandLine();
            mFocusHandOffPending = false;
        }
    });
}

void Host::setBorders(QMargins borders)
{
    auto original = mBorders;
    if (borders == original) {
        return;
    }
    mBorders = borders;
    consoleFrontend()->applyBorders();
}

void Host::setUserBorders(const QMargins borders)
{
    // A profile or package saved by an older build can carry any int here
    const auto bounded = [](const int size) {
        return qBound(-scmMaxBorderSize, size, scmMaxBorderSize);
    };
    mUserBorders = QMargins(bounded(borders.left()), bounded(borders.top()), bounded(borders.right()), bounded(borders.bottom()));
    if (mUserBorders != borders) {
        qWarning().nospace().noquote() << "Host::setUserBorders(" << borders << ") WARNING - a border is outside of the supported range of " << -scmMaxBorderSize << " to " << scmMaxBorderSize
                                       << ", using " << mUserBorders << " instead.";
    }
    setBorders(mUserBorders + mMxpBorders);
}

void Host::setMxpBorders(const QMargins borders)
{
    mMxpBorders = borders;
    setBorders(mUserBorders + mMxpBorders);
}

// Never of negative size, as Qt holds the GUI's text widget to no less than nothing however wide the borders are
QRect Host::mainTextRectWithNoView() const
{
    const QSize area = mainWindowSize().value_or(QSize());
    return {mBorders.left(), mBorders.top(), std::max(0, area.width() - mBorders.left() - mBorders.right()), std::max(0, area.height() - mBorders.top() - mBorders.bottom())};
}

void Host::layOutMainAreaWithNoView(const MainAreaChange change)
{
    // Till then the save is loading: the GUI makes its main console only after that, and the load may still change
    // the font, so startProfileScripts() lays out what the save left
    if (mBlockScriptCompile) {
        return;
    }
    // Till then the area is the grid, which a font change keeps; measuring it would add the bundled fonts before
    // anything draws in them
    if (change == MainAreaChange::font && !mMainAreaCells) {
        emit signal_mainAreaLaidOut();
        checkMainWindowClasses();
        return;
    }
    if (!mMainAreaCells) {
        mMainAreaCells = QSize(mScreenWidth, mScreenHeight);
    }
    const QSize textArea = mainTextRectWithNoView().size();
    const QFontMetrics metrics(consoleFrontend()->mainTextFont());
    // As TTextEdit::updateScreenView() counts it, and NAWS carries no more than 16 bits
    const int columns = std::clamp(textArea.width() / std::max(1, metrics.averageCharWidth()), 40, 65535);
    const int rows = std::clamp(textArea.height() / std::max(1, metrics.height()), 1, 65535);
    if (columns != mScreenWidth || rows != mScreenHeight) {
        setScreenDimensions(columns, rows);
        updateDisplayDimensions();
    }
    emit signal_mainAreaLaidOut();
    if (change == MainAreaChange::font || change == MainAreaChange::load) {
        // In characters the main window's pixels follow the font
        checkMainWindowClasses();
        return;
    }

    // As TConsole::resizeEvent() and TMainConsole::applyBorders() tell scripts, with no command line to take off
    if (change == MainAreaChange::area) {
        mLuaInterpreter.call(qsl("handleWindowResizeEvent"), qsl("WindowResizeEvent"));
        if (closeStarted()) {
            return;
        }
    }
    // Measured now, as TConsole::raiseMudletSysWindowResizeEvent() takes off the borders the handler may have set
    const QSize reported = mainTextRectWithNoView().size();
    TEvent event{};
    event.mArgumentList.append(qsl("sysWindowResizeEvent"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(QString::number(reported.width()));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    event.mArgumentList.append(QString::number(reported.height()));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    event.mArgumentList.append(qsl("main"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    raiseEvent(event);
    checkMainWindowClasses();
}

std::pair<bool, QString> Host::resizeMainWindowWithNoView(const QSize& pixels)
{
    const QFontMetrics metrics(consoleFrontend()->mainTextFont());
    const qint64 columns = pixels.width() / std::max(1, metrics.averageCharWidth());
    const qint64 rows = pixels.height() / std::max(1, metrics.height());
    if (columns < 1 || columns > 65535 || rows < 1 || rows > 65535) {
        return {false,
                qsl("a main window of %1 by %2 pixels holds %3 columns by %4 rows of the main console's font, and each must be from 1 to 65535")
                        .arg(pixels.width())
                        .arg(pixels.height())
                        .arg(columns)
                        .arg(rows)};
    }
    if (mAnsweredMainWindowRequest == pixels) {
        return {true, QString()};
    }
    // An answer to what was asked before must not stand for this
    mAnsweredMainWindowRequest.reset();
    mUnansweredMainWindowRequest = pixels;
    emit signal_mainWindowResizeRequested(pixels, ++mMainWindowRequests);
    // As a resize of the GUI's main window, which tells nothing for the size the window has
    if (mMainAreaPixels == pixels) {
        return {true, QString()};
    }
    mMainAreaPixels = pixels;
    layOutMainAreaWithNoView(MainAreaChange::area);
    return {true, QString()};
}

bool Host::noteMainAreaGiven(const std::optional<std::pair<QSize, quint64>>& answering)
{
    if (!answering) {
        mAnsweredMainWindowRequest = std::exchange(mUnansweredMainWindowRequest, std::nullopt);
        return true;
    }
    if (answering->second != mMainWindowRequests) {
        return false;
    }
    mAnsweredMainWindowRequest = answering->first;
    mUnansweredMainWindowRequest.reset();
    return true;
}

void Host::noteMainWindowRequestUnheard(const quint64 request)
{
    if (request == mMainWindowRequests) {
        mUnansweredMainWindowRequest.reset();
    }
}

void Host::setCommandLineHistorySaveSize(const int lines)
{
    if (lines >= 0 && lines <= scmMaxCommandLineHistorySaveSize) {
        mCommandLineHistorySaveSize = lines;
        return;
    }
    // Only a profile file can hold such a size. A negative one maps to the
    // maximum rather than to 0, which would turn saving the history off:
    mCommandLineHistorySaveSize = scmMaxCommandLineHistorySaveSize;
    qWarning().nospace().noquote() << "Host::setCommandLineHistorySaveSize(" << lines << ") WARNING - outside of the supported range of 0 to " << scmMaxCommandLineHistorySaveSize << ", using "
                                   << mCommandLineHistorySaveSize << " instead.";
}

void Host::storedEditorTheme(QString& themeName, QString& themeFile) const
{
    if (MudletApp::darkMode() && !mEditorThemeDark.isEmpty() && !mEditorThemeFileDark.isEmpty()) {
        themeName = mEditorThemeDark;
        themeFile = mEditorThemeFileDark;
        return;
    }
    if (MudletApp::darkMode() && mEditorThemeDark.isEmpty() && mEditorThemeFile == MudletApp::scmEditorThemeFileLight) {
        themeName = MudletApp::scmEditorThemeNameDark;
        themeFile = MudletApp::scmEditorThemeFileDark;
        return;
    }
    themeName = mEditorTheme;
    themeFile = mEditorThemeFile;
}

QString Host::getEditorTheme() const
{
    QString themeName;
    QString themeFile;
    storedEditorTheme(themeName, themeFile);
    if (MudletApp::editorThemeResolves(themeFile)) {
        return themeName;
    }
    return MudletApp::darkMode() ? QString(MudletApp::scmEditorThemeNameDark) : QString(MudletApp::scmEditorThemeNameLight);
}

QString Host::getEditorThemeFile() const
{
    QString themeName;
    QString themeFile;
    storedEditorTheme(themeName, themeFile);
    if (MudletApp::editorThemeResolves(themeFile)) {
        return themeFile;
    }
    return MudletApp::darkMode() ? QString(MudletApp::scmEditorThemeFileDark) : QString(MudletApp::scmEditorThemeFileLight);
}

void Host::editorThemeChanged()
{
    emit signal_editorThemeChanged();
}

void Host::sendCmdLine(const QString& cmd)
{
    consoleFrontend()->setCommandLineText(cmd);
}

void Host::setRemoteEchoingActive(bool active)
{
    if (!active) {
        mPasswordEntrySuppressed = false;
        mPasswordEntryDismissed = false;
        mPasswordEntryDismissedOnce = false;
        mPasswordEntryDismissalEnding = false;
    }
    mIsRemoteEchoingActive = active;
    mPasswordEntryOpensWithThePrompt = active;
    recomputePasswordEntryWanted();
    mPasswordEntryOpensWithThePrompt = false;
}

void Host::gameReleasedRemoteEcho()
{
    mPasswordEntryClosedByTheGame = true;
    setRemoteEchoingActive(false);
    mPasswordEntryClosedByTheGame = false;
}

void Host::recomputePasswordEntryWanted()
{
    const bool wanted = mIsRemoteEchoingActive && !mDisablePasswordMasking && !mPasswordEntrySuppressed && !mPasswordEntryDismissed && !mTelnet.autoLoginPending();
    if (wanted == mPasswordEntryWanted) {
        return;
    }
    mPasswordEntryWanted = wanted;
    emit signal_passwordEntryWantedChanged(wanted);
}

void Host::setDisablePasswordMasking(const bool disable)
{
    mDisablePasswordMasking = disable;
    recomputePasswordEntryWanted();
}

void Host::dismissPasswordEntry()
{
    if (mPasswordEntryDismissedOnce) {
        mPasswordEntrySuppressed = true;
    } else {
        mPasswordEntryDismissed = true;
        mPasswordEntryDismissedOnce = true;
    }
    mPasswordEntryDismissalEnding = false;
    recomputePasswordEntryWanted();
}

void Host::playerSentLineFromCommandLine()
{
    emit signal_playerSentLine();
    if (mPasswordEntryDismissed) {
        mPasswordEntryDismissalEnding = true;
    }
}

void Host::gameDataArrived()
{
    emit signal_gameDataArrived();
    // Not on Enter itself: the box would flicker up, eat what is typed meanwhile
    // and be closed by the WONT that follows an accepted password
    if (!mPasswordEntryDismissalEnding) {
        return;
    }
    mPasswordEntryDismissalEnding = false;
    mPasswordEntryDismissed = false;
    recomputePasswordEntryWanted();
}

void Host::autoLoginPasswordSent()
{
    // Only under a mask: with ECHO off there is no answer to wait for, and a
    // prompt an hour later must still get its box
    if (mIsRemoteEchoingActive) {
        mPasswordEntryDismissed = true;
        mPasswordEntryDismissalEnding = true;
    }
    // Before the pending flag falls, as that recomputes: the other way round
    // would open a box for an instant
    mTelnet.setAutoLoginPending(false);
}

void Host::passwordEntryEdited()
{
    mTelnet.cancelLoginTimers();
}

bool Host::sendPasswordEntry(QString&& text)
{
    QString line = std::move(text);
    // For the GMCP sign-in path, as send() does
    mUserSentInputThisConnection = true;
    // A game command, so it arms character-at-a-time detection and the mask
    // safety timeout as a command line's line does
    const bool sent = mTelnet.sendData(line, false, true);
    mTelnet.cancelLoginTimers();
    if (sent) {
        emit signal_playerSentLine();
    }
    // Best effort: the encoder and the socket have made their own copies
    line.fill(QChar());
    return sent;
}

QFont Host::getDisplayFont()
{
    if (hasConsoleView()) {
        return consoleFrontend()->displayFont();
    }

    qDebug().noquote().nospace() << "Host::getDisplayFont() INFO - No TMainConsole to get font from - faking it";

    if (!mTempDisplayFontAttributes.has_value() || !mTempDisplayFont.has_value()) {
        mTempDisplayFontAttributes = TFontAttributes(!mNoAntiAlias);
        mTempDisplayFont = mTempDisplayFontAttributes.value().makeFont();
    }

    return mTempDisplayFont.value();
}

QFont Host::displayFontWithNoView() const
{
    FontManager::ensureFontsAdded();
    if (mTempDisplayFont.has_value()) {
        return mTempDisplayFont.value();
    }
    return TFontAttributes(!mNoAntiAlias).makeFont();
}

QFont Host::getDisplayFontForSaving()
{
    QFont font = getDisplayFont();
    if (!mMissingDisplayFontFamily.isEmpty()) {
        font.setFamily(mMissingDisplayFontFamily);
    }
    return font;
}

QFont Host::getEditorFont()
{
    if (mEditorFontFollowsDisplay || !mEditorFont.has_value()) {
        return getDisplayFont();
    }

    // Stood in for here rather than when chosen, so the save keeps the family asked for
    const auto resolved = resolveFontFamily(mEditorFont->family());
    QFont font = createFontWithSettings(resolved.available ? resolved.family : scmDefaultFontFamily, mEditorFont->pointSize());
    if (resolved.available && resolved.weight != QFont::Normal) {
        font.setWeight(resolved.weight);
    }
    // The editor's readers divide by the letters' width, which is what setDisplayFont() refuses such a font for
    if (resolved.available && QFontMetrics(font).averageCharWidth() == 0) {
        return createFontWithSettings(scmDefaultFontFamily, mEditorFont->pointSize());
    }
    return font;
}

QFont Host::editorFontBase()
{
    if (mEditorFontFollowsDisplay || !mEditorFont.has_value()) {
        return getEditorFont();
    }
    return mEditorFont.value();
}

void Host::setEditorFont(const QFont& font)
{
    int pointSize = font.pointSize();
    if (pointSize <= 0) {
        // Given in pixels, so the size Qt shows it at
        pointSize = QFontInfo(font).pointSize();
    }

    const QFont before = getEditorFont();
    mEditorFont = createFontWithSettings(font.family(), std::clamp(pointSize, 1, scmMaxFontSize));
    if (!mEditorFontFollowsDisplay && TFontAttributes(getEditorFont()) != TFontAttributes(before)) {
        raiseEditorFontChange();
    }
}

void Host::setEditorFontFromString(const QString& fontData)
{
    QFont font;
    if (!font.fromString(fontData)) {
        qWarning().nospace().noquote() << "Host::setEditorFontFromString(...) WARNING - \"" << fontData << "\" is not a font description, so the editor font is kept.";
        return;
    }
    setEditorFont(font);
}

void Host::setEditorFontFollowsDisplay(const bool follows, const EditorFontStart start)
{
    if (mEditorFontFollowsDisplay == follows) {
        return;
    }
    if (!follows && (start == EditorFontStart::FontOnShow || !mEditorFont.has_value())) {
        setEditorFont(getDisplayFontForSaving());
    }
    mEditorFontFollowsDisplay = follows;
    raiseSettingChangedEvent(qsl("editorFontFollowsDisplay"), follows);
    raiseEditorFontChange();
}

void Host::setFontsAntiAlias(const bool antiAlias)
{
    if (fontsAntiAlias() == antiAlias) {
        return;
    }
    mNoAntiAlias = !antiAlias;
    // The display font carries the strategy to a following editor. Not refreshEditorFont(): straight
    // after a load that only records the font, so the first toggle would never reach the editor
    if (!mEditorFontFollowsDisplay && mEditorFont.has_value()) {
        raiseEditorFontChange();
    }
}

QFont Host::getAndClearTempDisplayFont()
{
    if (!mTempDisplayFontAttributes.has_value() || !mTempDisplayFont.has_value()) {
        qWarning() << "Host::getAndClearTempDisplayFont() WARNING - no temp font was set, using default";
        mTempDisplayFontAttributes = TFontAttributes(!mNoAntiAlias);
        mTempDisplayFont = mTempDisplayFontAttributes.value().makeFont();
    }

    QFont tempFont = mTempDisplayFont.value();
    mTempDisplayFont.reset();
    mTempDisplayFontAttributes.reset();
    return tempFont;
}

// Static whitelist of valid experiments
const QSet<QString> Host::mValidExperiments = {qsl("experiment.rendering.originalish"),
                                               qsl("experiment.rendering.more-transparent"),
                                               qsl("experiment.3dmap.modernmapper"),
                                               qsl("experiment.render-in-out-exits"),
                                               qsl("experiment.3d-player-icon")};

bool Host::experimentEnabled(const QString& experimentKey) const
{
    return mExperiments.value(experimentKey, false);
}

std::pair<bool, QString> Host::setExperimentEnabled(const QString& experimentKey, bool enabled)
{
    // Validate experiment key against whitelist
    if (!mValidExperiments.contains(experimentKey)) {
        return {false, qsl("Invalid experiment name: %1").arg(experimentKey)};
    }

    if (enabled) {
        if (const QString group = experimentGroup(experimentKey); !group.isEmpty()) {
            for (auto it = mExperiments.begin(); it != mExperiments.end(); ++it) {
                if (it.key() != experimentKey && experimentGroup(it.key()) == group) {
                    it.value() = false;
                }
            }
        }
        mExperiments[experimentKey] = true;
    } else {
        mExperiments[experimentKey] = false;
    }

#if defined(INCLUDE_3DMAPPER)
    // Refresh maps if any experiments changed the 3D map
    if (mpMap) {
        consoleFrontend()->requestMapRepaint();
        if (experimentKey == qsl("experiment.3dmap.modernmapper")) {
            // A no-op unless the 3D view exists and is the other renderer
            if (mpMap->mapViewFrontend()) {
                mpMap->mapViewFrontend()->recreate3DView();
            }
            // Map windows can only show 3D with the modern renderer
            mpMap->mapViewsFrontend()->update3DViewAvailability();
        }
    }
#endif

    return {true, QString()};
}

QString Host::experimentGroup(const QString& experimentKey)
{
    // "experiment.rendering.originalish" is in "experiment.rendering"; "experiment.3d-player-icon" is in none
    if (experimentKey.count(QLatin1Char('.')) < 2) {
        return QString();
    }
    return experimentKey.section(QLatin1Char('.'), 0, 1);
}

QString Host::getActiveExperimentInGroup(const QString& group) const
{
    QString groupPrefix = group + ".";
    for (auto it = mExperiments.constBegin(); it != mExperiments.constEnd(); ++it) {
        if (it.key().startsWith(groupPrefix) && it.value()) {
            // Return just the experiment name without the group prefix
            return it.key().mid(groupPrefix.length());
        }
    }
    return QString(); // No active experiment in this group
}

QStringList Host::getAllExperiments() const
{
    QStringList result;
    for (auto it = mExperiments.constBegin(); it != mExperiments.constEnd(); ++it) {
        if (it.value()) {
            result << it.key();
        }
    }
    return result;
}

QStringList Host::getValidExperiments()
{
    QStringList experiments(mValidExperiments.constBegin(), mValidExperiments.constEnd());
    experiments.sort();
    return experiments;
}

bool Host::shouldStripOscHyperlinkConfigParam()
{
    return mTelnet.oscHyperlinkConfigFeatureEnabled();
}

bool Host::shouldStripOscHyperlinkPresetParam()
{
    return mTelnet.oscHyperlinkPresetsEnabled();
}

QList<eventNames::Entry> Host::knownEventNames()
{
    QSet<QString> found;
    auto add = [&found](const QStringList& names) {
        for (const QString& name : names) {
            if (!name.isEmpty()) {
                found.insert(name);
            }
        }
    };

    add(eventNames::systemEvents());
    for (TScript* pScript : mScriptUnit.getScriptList()) {
        add(pScript->getEventHandlerList());
        add(eventNames::namesInCode(pScript->getScript()));
    }
    for (TTrigger* pTrigger : mTriggerUnit.getTriggerList()) {
        add(eventNames::namesInCode(pTrigger->getScript()));
    }
    for (TAlias* pAlias : mAliasUnit.getAliasList()) {
        add(eventNames::namesInCode(pAlias->getScript()));
    }
    for (TTimer* pTimer : mTimerUnit.getTimerList()) {
        add(eventNames::namesInCode(pTimer->getScript()));
    }
    for (TKey* pKey : mKeyUnit.getKeyList()) {
        add(eventNames::namesInCode(pKey->getScript()));
    }
    for (TAction* pAction : mActionUnit.getActionList()) {
        add(eventNames::namesInCode(pAction->getScript()));
    }
    for (const QString& name : std::as_const(mGameEventNamesSeen)) {
        found.insert(name);
    }
    for (auto it = mScriptEventNamesSeen.cbegin(); it != mScriptEventNamesSeen.cend(); ++it) {
        found.insert(it.key());
    }


    return eventNameEntries(QStringList(found.cbegin(), found.cend()));
}

QList<eventNames::Entry> Host::eventNameEntries(const QStringList& names)
{
    QList<eventNames::Entry> entries;
    entries.reserve(names.size());
    for (const QString& name : names) {
        eventNames::Source source = eventNames::Source::Script;
        if (raisedByMudlet().contains(name)) {
            source = eventNames::Source::Mudlet;
        } else if (eventNames::fromGame(name)) {
            source = eventNames::Source::Game;
        }
        entries.append({name, source});
    }
    std::sort(entries.begin(), entries.end(), [](const eventNames::Entry& left, const eventNames::Entry& right) {
        return QString::compare(left.name, right.name, Qt::CaseInsensitive) < 0;
    });
    return entries;
}

void Host::setCustomEscapeDelimiters(const QString& openSeq, const QString& closeSeq, const QString& argSep, const TBuffer::CustomVisualCodes& visualCodes)
{
    if (openSeq.isEmpty() || closeSeq.isEmpty()) {
        clearCustomEscapeDelimiters();
        return;
    }

    if (auto* pModel = mainConsoleModelOrNull()) {
        pModel->buffer.resetCustomEscapeState();
    }

    mCustomEscapeOpen = openSeq;
    mCustomEscapeClose = closeSeq;
    mCustomEscapeArgSep = argSep;
    mCustomVisualCodes = visualCodes;
    mCustomEscapeEnabled = true;
}

void Host::clearCustomEscapeDelimiters()
{
    if (auto* pModel = mainConsoleModelOrNull()) {
        pModel->buffer.resetCustomEscapeState();
    }

    mCustomEscapeEnabled = false;
    mCustomEscapeOpen.clear();
    mCustomEscapeClose.clear();
    mCustomEscapeArgSep.clear();
    mCustomVisualCodes = TBuffer::CustomVisualCodes{};
}

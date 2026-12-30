#ifndef MUDLET_HOST_H
#define MUDLET_HOST_H

/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2015-2020, 2022-2023, 2025 by Stephen Lyons             *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2016 by Ian Adkins - ieadkins@gmail.com                 *
 *   Copyright (C) 2018 by Huadong Qi - novload@outlook.com                *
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


#include "ActionUnit.h"
#include "AliasUnit.h"
#include "EventNames.h"
#include "KeyUnit.h"
#include "ScriptUnit.h"
#include "GifTracker.h"
#include "TBackgroundTask.h"
#include "TConsoleModel.h"
#include "TLuaInterpreter.h"
#include "TMainWindowInfo.h"
#include "TimerUnit.h"
#include "TSpellChecker.h"
#include "TWindowRegistry.h"
#include "TriggerUnit.h"
#include "ctelnet.h"
#include "enums.h"

#include <QColor>
#include <QDateTime>
#include <QFile>
#include <QFont>
#include <QList>
#include <QMargins>
#include <QPointer>
#include <QRect>
#include <QSet>
#include <QStack>
#include <QTextStream>
#include <QTimer>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "TMxpMudlet.h"
#include "TMxpProcessor.h"
#include "TMxpFrameManager.h"

namespace pugi {
class xml_document;
}

class QJsonObject;
class QKeyEvent;
class QMouseEvent;
class QSettings;

class TEvent;
class TArea;
enum class TLabelLiveRegion : int;
struct TLabelAccessibleValue;
class LuaInterface;
class XMLexport;
class TMedia;
class GMCPAuthenticator;
class CredentialManager;
class TRoom;
class TConsole;
class TConsoleFrontend;
class TNullConsoleFrontend;
class TMainConsole;
struct TConsoleModel;
struct MapStyle;
class TMap;
class TMapViewFrontend;
class MMCPServer;
class dlgIRC;
class TIrcClient;
class cTelnet;

// Forward-declared: EditorCommand.h, which defines it, pulls in the undo stack.
namespace EditorViewTypes {
enum class EditorViewType : int;
}
using EditorViewTypes::EditorViewType;

class stopWatch
{
    friend class XMLimport;

public:
    // Bound, in either direction, on a stopwatch's elapsed ms and on its effective start time's offset
    // from now (~31,700 years), leaving qint64 headroom so no arithmetic on them can wrap sign. Time
    // reaching it is clamped; a script asking for more than the whole range gets an error:
    static constexpr qint64 csmMaximumMilliSeconds = 1'000'000'000'000'000;

    stopWatch();

    bool start();
    bool stop();
    bool reset();
    bool running() const { return mIsRunning; }
    void adjustMilliSeconds(const qint64);
    qint64 getElapsedMilliSeconds() const;
    static qint64 clampToRange(const qint64);
    QString getElapsedDayTimeString() const;
    void setPersistent(const bool state) { mIsPersistent = state; }
    bool persistent() const { return mIsPersistent; }
    void setName(const QString& name) { mName = name; }
    const QString& name() const { return mName; }

#ifndef QT_NO_DEBUG_STREAM
    // Only used for debugging:
    bool initialised() const { return mIsInitialised; }
    qint64 elapsed() const { return mElapsedTime; }
    QDateTime effectiveStartDateTime() const { return mEffectiveStartDateTime; }
#endif // QT_NO_DEBUG_STREAM

private:
    // true once started the first time - but provides some code short cuts if
    // prior to that:
    bool mIsInitialised;
    // true when RUNNING, false when STOPPED:
    bool mIsRunning;
    // If true this stopwatch is saved with the profile and reloaded - if it is
    // running when saved it will seem to continue to run - so can be used to
    // track real time events outside of the profile, it is intended that the
    // parent Host class that makes use of it will save and restore the id
    // number that that class assigns the stopwatch:
    bool mIsPersistent;
    // When RUNNING this contains the effective point in time when the stop
    // watch was started - so that taking a difference between then and
    // "now" gives the total elapsed time:
    QDateTime mEffectiveStartDateTime;
    // When STOPPED this contains the cumulative elasped time in milliSeconds:
    qint64 mElapsedTime;
    // As the id is generated according to what other ones have been created but
    // persists between saves it is useful for the user or script writer to be
    // able to name a particular stop watch for identification later:
    QString mName;
};

#ifndef QT_NO_DEBUG_STREAM
inline QDebug& operator<<(QDebug& debug, const stopWatch& stopwatch)
{
    const QDebugStateSaver saver(debug);
    Q_UNUSED(saver)
    debug.nospace() << qsl("stopwatch(mIsRunning: %1 mInitialised: %2 mIsPersistent: %3 mEffectiveStartDateTime: %4 mElapsedTime: %5)")
                               .arg((stopwatch.running() ? QLatin1String("true") : QLatin1String("false")),
                                    (stopwatch.initialised() ? QLatin1String("true") : QLatin1String("false")),
                                    (stopwatch.persistent() ? QLatin1String("true") : QLatin1String("false")),
                                    stopwatch.effectiveStartDateTime().toString(),
                                    QString::number(stopwatch.elapsed()));
    return debug;
}
#endif // QT_NO_DEBUG_STREAM

class Host : public QObject
{
    Q_OBJECT

    friend class XMLexport;
    friend class XMLimport;
    // Allows the functional test to call closeChildren() on its own:
    friend class HostWidgetDecouplingTest;
    // Allows the functional test to answer the keychain lookup in place of a keychain:
    friend class TelnetLatePasswordTest;
    friend class PasswordEntryPolicyTest;
    friend class PasswordEntryTest;
    friend class ConnectionDialogOpenProfileTest;
    friend class HeadlessSessionTest;
    // Allows the functional test to size its archives past the unpacking dialog's threshold:
    friend class PackageRemovalSaveTeardownTest;
    // Allows the functional test to put a recording view in place of the null one:
    friend class FrontendRoutingContractTest;
    // Only callers that hold the profile alive through its handlers may close it with no view:
    friend class HostManager;
    // Allows the functional test to close a profile with no view, and to hold a save open past a shortened wait:
    friend class HeadlessHostSmokeTest;
    // Allows the functional test to run a map autosave without waiting minutes for its timer:
    friend class MapAutosaveTest;
    // Allows the functional test to offer a map to a profile that has decided on one:
    friend class MapDownloadTest;

public:
    Host(int port, const QString& mHostName, const QString& login, const QString& pass, int host_id);
    ~Host();

    enum DiscordOptionFlag {
        DiscordNoOption = 0x0,
        DiscordSetDetail = 0x01,
        DiscordSetState = 0x02,
        DiscordSetLargeIcon = 0x04,
        DiscordSetLargeIconText = 0x08,
        DiscordSetSmallIcon = 0x10,
        DiscordSetSmallIconText = 0x20,
        DiscordSetPartyInfo = 0x80,
        DiscordSetTimeInfo = 0x100,
        DiscordSetSubMask = 0x3ff,
        // Kept for backward compatibility with saved profiles but no longer checked:
        DiscordLuaAccessEnabled = 0x800
    };
    Q_DECLARE_FLAGS(DiscordOptionFlags, DiscordOptionFlag)

    enum DiscordMode { DiscordDisabled = 0, DiscordShowMudletOnly = 1, DiscordShowGameDetails = 2 };


    QString getName() { return mHostName; }
    QString getCommandSeparator() { return mCommandSeparator; }
    void setName(const QString& name);
    QString getUrl() { return mUrl; }
    void setUrl(const QString& url) { mUrl = url; }
    QString getDiscordGameName() { return mDiscordGameName; }
    void setDiscordGameName(const QString& name) { mDiscordGameName = name; }
    int getPort() { return mPort; }
    void setPort(const int port) { mPort = port; }
    // The tutorial's game is played inside Mudlet, so this profile has no server to connect to
    bool runsMudletTutorial() const;
    void setAutoReconnect(const bool reconnect) { mTelnet.setAutoReconnect(reconnect); }
    // The server and whether it is reached securely, changed while the profile runs: the next connect, reconnect
    // or automatic reconnect goes there, and a connection that is open stays where it is
    void changeAddress(const QString& url, int port, bool tls);
    QString& getLogin() { return mLogin; }
    void setLogin(const QString& login) { mLogin = login; }
    // The login name, changed while the profile runs: the automatic login reads it at its login step, so it is for
    // the next connection unless this one's login is still to come
    void changeLogin(const QString& login);
    QString& getPass() { return mPass; }
    void setPass(const QString& password) { mPass = password; }
    // One given for this run, as a headless frontend's option is, which the stored one does not replace; an
    // empty one is none. Copied whole, as the caller's secureStringClear() zeroes its own only while nothing
    // shares it.
    void givePass(const QString& password)
    {
        if (password.isEmpty()) {
            return;
        }
        mPass = QString(password.constData(), password.size());
        mPassGiven = true;
        mPassFilledInByDialog.clear();
    }
    // The one given for this run, changed while the profile runs: an empty one withdraws it, and the stored one,
    // if any, is read again as at the load. The automatic login reads it at its password step, so it is for the
    // next connection unless this one's password step is still to come.
    void changeGivenPass(const QString& password);
    // The proxy's password given for this run, as givePass() gives the game's: the load does not replace it
    // with the stored one and a save does not store it. An empty one is none.
    void giveProxyPass(const QString& password)
    {
        if (password.isEmpty()) {
            return;
        }
        mProxyPassword = QString(password.constData(), password.size());
        mProxyPassGiven = true;
    }
    bool proxyPassGiven() const { return mProxyPassGiven; }
    // As changeGivenPass(), for the proxy's: it is used from the next connection.
    void changeGivenProxyPass(const QString& password);
    // One the player typed for this profile while it is open, which the stored one does not replace either; an
    // empty one is the player's choice of none
    void setPassTypedByPlayer(const QString& password)
    {
        mPass = password;
        mPassGiven = true;
        mPassFilledInByDialog.clear();
    }
    // One the connection dialog read from the store while this profile is open, which can be an older copy than the
    // profile holds or is still looking up, so it only stands in for none: held back while a lookup is pending, for
    // when that brings none
    void setPassFilledInByDialog(const QString& password)
    {
        if (!mPass.isEmpty()) {
            return;
        }
        if (mSecuredPasswordPending) {
            mPassFilledInByDialog = password;
            return;
        }
        mPass = password;
    }
    // A password still being fetched from the keychain counts, unless the player erased it in the connection dialog: the
    // auto-login is timer based, so the password step has to be armed before the read that answers it comes back,
    // or there is no prompt left for a late answer to be typed at.
    bool hasAutoLoginCredentials() const { return !mLogin.isEmpty() && (!mPass.isEmpty() || (mSecuredPasswordPending && !mPassGiven)); }
    // At the auto-login's password step, by when the connection dialog has handed over any password typed into it
    void reportUnreadableSavedPassword();
    // At the auto-login's password step, while the keychain lookup is still out, for a game a later password cannot be
    // typed at: takes the encrypted file's copy now, which the lookup itself only falls back to at its deadline
    void useEncryptedFilePasswordWhileKeychainIsSilent();
    // True once the user has sent any command to the game on the current connection. It gates whether
    // an unsolicited GMCP sign-in address may auto-open the browser: one that arrives only after the
    // player acted (e.g. chose a provider on the game's own sign-in screen) is a consequence of their
    // input, whereas one at an untouched connection is not and must not silently launch a browser.
    // GMCPAuthenticator clears it again when it auto-opens, so one player action can launch at most
    // one browser hand-off however many sign-in addresses the game pushes.
    bool userSentInputThisConnection() const { return mUserSentInputThisConnection; }
    void setUserSentInputThisConnection(const bool b) { mUserSentInputThisConnection = b; }
    int getRetries() { return mRetries; }
    void setRetries(const int retries) { mRetries = retries; }
    int getTimeout() { return mTimeout; }
    void setTimeout(const int seconds) { mTimeout = seconds; }
    bool wideAmbiguousEAsianGlyphs() { return mWideAmbigousWidthGlyphs; }
    // Uses PartiallyChecked to set the automatic mode, otherwise Checked/Unchecked means use wide/narrow ambiguous glyphs
    void setWideAmbiguousEAsianGlyphs(Qt::CheckState state);
    // Is used to set preference dialog control directly:
    Qt::CheckState getWideAmbiguousEAsianGlyphsControlState() { return mAutoAmbigousWidthGlyphsSetting ? Qt::PartiallyChecked : (mWideAmbigousWidthGlyphs ? Qt::Checked : Qt::Unchecked); }
    bool getEnableBlinkText() const { return mEnableBlinkText; }
    void setEnableBlinkText(bool enable);
    void setHaveColorSpaceId(const bool state) { mSGRCodeHasColSpaceId = state; }
    bool getHaveColorSpaceId() { return mSGRCodeHasColSpaceId; }
    void setMayRedefineColors(const bool state) { mServerMayRedefineColors = state; }
    bool getMayRedefineColors() { return mServerMayRedefineColors; }
    bool shouldStripOscHyperlinkConfigParam();
    bool shouldStripOscHyperlinkPresetParam();
    void setDiscordApplicationID(const QString& s);
    const QString& getDiscordApplicationID();
    void setDiscordInviteURL(const QString& s);
    const QString& getDiscordInviteURL() const { return mDiscordInviteURL; }
    const QString& getRequiredDiscordUserName() const { return mRequiredDiscordUserName; }
    void setRequiredDiscordUserName(const QString& userName) { mRequiredDiscordUserName = userName; }
    void setSpellDic(const QString&);
    void setEnableSpellCheck(const bool enable);
    bool getEnableSpellCheck() const { return mEnableSpellCheck; }
    QString getSpellDic() const;
    static QString startingSpellDic();
    TSpellChecker& spellChecker() { return mSpellChecker; }
    void setUserDictionaryOptions(const bool useDictionary, const bool useShared);
    void getUserDictionaryOptions(bool& useDictionary, bool& useShared)
    {
        useDictionary = mEnableUserDictionary;
        useShared = mUseSharedDictionary;
    }
    void setControlCharacterMode(const ControlCharacterMode mode);
    ControlCharacterMode getControlCharacterMode() const { return mControlCharacter; }
    bool getLargeAreaExitArrows() const { return mLargeAreaExitArrows; }
    void setLargeAreaExitArrows(const bool);
    // As setConfig("mapStyle") takes it
    const QString& mapStyle() const;
    const MapStyle& mapStylePreset() const { return *mpMapStyle; }
    // False, changing nothing, when no style has that id
    bool setMapStyle(const QString& id);
    bool getUseModern3DMapper() const { return experimentEnabled(qsl("experiment.3dmap.modernmapper")); }

    // Experiment system methods
    bool experimentEnabled(const QString& experimentKey) const;
    std::pair<bool, QString> setExperimentEnabled(const QString& experimentKey, bool enabled);
    QString getActiveExperimentInGroup(const QString& group) const;
    QStringList getAllExperiments() const;
    // Sorted, so the members of a group are listed together
    static QStringList getValidExperiments();
    // Experiments sharing a group are mutually exclusive; empty for one in no group
    static QString experimentGroup(const QString& experimentKey);

    void forceClose();
    // closeMudlet()'s mark: the close that follows saves, whatever save on exit says
    void markClosingForced();
    bool profileResetInProgress() const { return mResetProfile; }
    bool isClosingDown() const { return mIsClosingDown; }
    // Also true while a close with no view runs sysExitEvent and its save, before isClosingDown()
    bool closeStarted() const { return mIsClosingDown || mClosingWithNoView; }
    // For a profile whose deletion is decided but waits, as a deleted session's pool does, so that it does not
    // dial the game meanwhile; a dial already under way is called off with it
    void markDeletionPending();
    bool deletionPending() const { return mDeletionPending; }
    bool isClosingForced() const { return mForcedClose; }
    bool requestClose();
    // A main console raises sysExitEvent as it closes; a profile that never had one gets it from this.
    void raiseExitEventIfOwed();
    // The save a close makes without asking: the profile, Mudlet's settings and the map; done is told false if the
    // profile or the map failed, or, writing nothing, if the profile is still loading and its map has not loaded yet.
    // It waits for no save: done runs once they are written, or at once when nothing is written.
    void saveForClose(std::function<void(bool saved)> done);
    // The same, waited for in waitForProfileSave(), for the desktop GUI's close, which must answer at once
    bool saveForClose();
    // Whether deleting the profile now would pull its Lua state or map from under code still running
    // on them; asks a map operation to stop, so the wait ends.
    bool deletionMustWait();
    // What deletionMustWait() answers, without asking anything to stop
    bool deletionWouldWait() const;
    // Whether a close with no main window has run sysExitEvent and is still writing its save
    bool closeSaveInFlight() const { return mCloseSaveInFlight; }
    // Runs then once that save is written and the close is done: now if none is under way. Never once the Host is gone.
    void whenCloseSaveEnds(std::function<void()> then);
    // A script, nested event loop, map operation or profile save: what deletionWouldWait() waits for, bar a
    // reconnect on the stack, which only a deletion must outwait
    bool busyRunning() const;

    // The profile load, in this order, as the GUI and HostManager::openProfile() run it, the GUI doing its
    // window work between the steps. The first returns true when the profile has no save of its own yet,
    // so the default packages are added.
    bool loadProfileSave(const QString& saveFileName);
    void startProfileScripts();
    void loadMapAndConnect(bool connect);
    void finishProfileLoad();

    qint64 assemblePath();
    bool checkForMappingScript();
    bool checkForCustomSpeedwalk();

    TriggerUnit* getTriggerUnit() { return &mTriggerUnit; }
    TimerUnit* getTimerUnit() { return &mTimerUnit; }
    AliasUnit* getAliasUnit() { return &mAliasUnit; }
    ActionUnit* getActionUnit() { return &mActionUnit; }
    KeyUnit* getKeyUnit() { return &mKeyUnit; }
    const KeyUnit* getKeyUnit() const { return &mKeyUnit; }
    ScriptUnit* getScriptUnit() { return &mScriptUnit; }
    GifTracker* getGifTracker() { return &mGifTracker; }

    // Sorted case-insensitively, without repeats. Not const: the units hand out
    // their contents only through non-const accessors.
    // Reads every item's code, so it is for when the names are about to be offered
    QList<eventNames::Entry> knownEventNames();
    static QList<eventNames::Entry> eventNameEntries(const QStringList& names);

    void send(QString cmd, bool wantPrint = true, bool dontExpandAliases = false);

    int getHostID() { return mHostID; }

    void setHostID(int id) { mHostID = id; }

    TLuaInterpreter* getLuaInterpreter() { return &mLuaInterpreter; }
    void setLazyCaptureGlobals(const bool state) { mLuaInterpreter.setLazyCaptureGlobals(state); }
    bool lazyCaptureGlobals() const { return mLuaInterpreter.lazyCaptureGlobals(); }
    LuaInterface* getLuaInterface() { return mLuaInterface.data(); }

    void incomingStreamProcessor(const QString& paragraph, int line);
    // The main console's data model lives in core, owned by Host so the
    // per-line trigger pipeline (runTriggers) can drive it without a view. The
    // view reaches the same instance via TConsole::model().
    TConsoleModel& mainConsoleModel();
    // Null until the very end of this Host's constructor: the model owns a
    // TBuffer, and a TBuffer clears itself while being built - so core buffer
    // code that can run that early has to be able to see "not there yet"
    // rather than dereference the shared_ptr.
    TConsoleModel* mainConsoleModelOrNull() { return mpMainConsoleModel.get(); }
    // The concrete main console widget, or nullptr while this profile has none.
    // For widget-side code: this and setMainConsoleView() are defined in
    // TMainConsole.cpp, so that Host.cpp never needs the widget's definition.
    TMainConsole* mainConsoleView() const;
    // mainConsoleView() as core code calls it, by window name rather than widget. Never null: while
    // there is no view it is a null one, which keeps models for the labels and sub-consoles made
    // through it and has no other windows.
    TConsoleFrontend* consoleFrontend() const;
    bool hasConsoleView() const;
    // Whether scripts see the map as open: once there is a mapper, a closed one included, or once an app showed its
    // own map, as the GUI's main window's mapper is once the player opens it
    bool mapOpen() const;
    // The mapper whose 2D map scripts ask about; with no console view, the one the null view has recorded
    TMapViewFrontend* mapViewFrontend() const;
    void setMainConsoleView(TMainConsole* view);
    // Keeps TMainConsole's translation context, so the existing translations still apply.
    static QString loggingAnnouncementText(const bool isLogging, const QString& logFileName);
    // Where a listed module's file is now, for one listed by a path inside the profile or on another computer
    static QString locateModuleFile(const QString& profileHome, const QString& module, const QString& filePath);
    // Colorizer triggers: select a run of the current line, paint it, restore the format. Model state
    // only, so these run with no view; the two colour ones repaint the
    // lines they touched when there is one.
    void deselectMainConsole();
    bool selectMainConsoleSection(int from, int length);
    void setMainConsoleFgColor(const QColor& color);
    void setMainConsoleBgColor(const QColor& color);
    void resetMainConsoleFormat();
    // The console a script names: "" and "main" are the main console's, any
    // other a mini console's, user window's or buffer's. The main console's is
    // there with or without a view.
    TConsoleModel* consoleModelNamed(const QString& name) const;
    // The one clipboard every console copies to and pastes from. Each answers
    // whether it found the console.
    bool copyToClipboard(const QString& name);
    bool cutToClipboard(const QString& name);
    bool pasteClipboard(const QString& name);
    bool appendClipboard(const QString& name);
    // The main console's scrollback limit is also the profile's setting. With
    // useMaximum the most this machine can hold stands in for the limit given.
    void setMainConsoleBufferSize(int linesLimit, int batchDeleteSize, bool useMaximum);
    // The main console's limit from the profile's buffer size and its use of the maximum, as the preferences apply
    // them, with a batch of a fifth of it (at least 100)
    void applyConsoleBufferSize();
    // Paint the named console's selection, and write what follows in the same
    // format. Each answers whether it found the console.
    bool setWindowFgColor(const QString& name, const QColor& color);
    bool setWindowBgColor(const QString& name, const QColor& color);
    bool setWindowDisplayAttributes(const QString& name, TChar::AttributeFlags attributes, bool enabled);
    // Whether the named console shows timestamps. The buffer records every
    // line's time either way.
    std::optional<bool> getWindowTimeStamps(const QString& name);
    // Answers whether they were shown before, and leaves them alone when that
    // is already what was asked for. A view shows the change.
    std::optional<bool> setWindowTimeStamps(const QString& name, bool shown);
    TWindowRegistry& windowRegistry() { return mWindowRegistry; }
    const TWindowRegistry& windowRegistry() const { return mWindowRegistry; }
    void refreshMainConsoleColors();
    // The whole restyle when the main console has a view, which refreshes the
    // model on the way; only the model's copy of the colours when it has none.
    void applyMainConsoleColors();
    void runTriggers(int line);
    // The log lifecycle lives in the core console model, which is a plain
    // struct and cannot emit, so it raises the two view-only halves of a
    // logging change through here.
    void raiseLoggingAnnouncement(const bool isLogging, const QString& logFileName);
    void raiseLoggingStateChanged(const bool isLogging);
    // Starts the log the "autolog" file asks for, once the profile's log
    // settings have been read, whether or not the profile has a view.
    void startSavedLogging();
    void postIrcMessage(const QString&, const QString&, const QString&);
    // The running IRC session, creating one if there is none.
    TIrcClient* getOrCreateIrcClient();
    // As getOrCreateIrcClient(), asks the frontend to show it, and starts the session.
    void showIrcClient();
    void enableTimer(const QString&);
    void disableTimer(const QString&);
    void enableTrigger(const QString&);
    void disableTrigger(const QString&);
    void enableKey(const QString&);
    void disableKey(const QString&);
    bool killTimer(const QString&);
    bool killTrigger(const QString&);

    QPair<int, QString> createStopWatch(const QString&);
    bool destroyStopWatch(const int);
    bool adjustStopWatch(const int, const qint64 milliSeconds);
    QList<int> getStopWatchIds() const;
    QPair<bool, double> getStopWatchTime(const int) const;
    QPair<bool, QString> getBrokenDownStopWatchTime(const int) const;
    bool makeStopWatchPersistent(const int, const bool);
    QPair<bool, QString> resetStopWatch(const int);
    QPair<bool, QString> resetStopWatch(const QString&);
    QPair<bool, QString> startStopWatch(const int);
    QPair<bool, QString> startStopWatch(const QString&);
    QPair<bool, QString> stopStopWatch(const int);
    QPair<bool, QString> stopStopWatch(const QString&);
    stopWatch* getStopWatch(const int id) const
    {
        auto it = mStopWatchMap.find(id);
        return (it != mStopWatchMap.end()) ? it->second.get() : nullptr;
    }
    int findStopWatchId(const QString&) const;
    QPair<bool, QString> setStopWatchName(const int, const QString&);
    QPair<bool, QString> setStopWatchName(const QString&, const QString&);
    QPair<bool, QString> resetAndRestartStopWatch(const int);

    void startSpeedWalk();
    void startSpeedWalk(int sourceRoom, int targetRoom);
    std::pair<bool, QString> reloadModule(const QString& reloadModuleName, const QString& syncingFromHost = QString());
    std::pair<bool, QString> changeModuleSync(const QString& enableModuleName, const QLatin1String& value);
    std::pair<bool, QString> getModuleSync(const QString& moduleName);
    // Whether a profile save rewrites the module's file, and so drops an item moved out of it
    bool moduleSavesBack(const QString& moduleName) const;
    bool blockScripts() { return mBlockScriptCompile; }
    void refreshPackageFonts();

    void registerEventHandler(const QString&, TScript*);
    void registerAnonymousEventHandler(const QString& name, const QString& fun);
    void unregisterEventHandler(const QString&, TScript*);
    void raiseEvent(const TEvent& event);
    // For an event with a standard name and an older one that scripts already listen for: raises it under the
    // older name first, then under the standard one
    void raiseEventWithOldName(const TEvent& event);
    // sysWindowMousePressEvent or sysWindowMouseReleaseEvent, for a press or release at a point in that window
    void raiseWindowMouseEvent(const QString& window, const QMouseEvent& event, bool press);
    // This disables all the triggers/timers/keys in preparation to resetting
    // them - and sets a timer to do resetProfile_phase2() when it is safe to do
    // so. We need to do it this way because a lua script containing the call to
    // produce this action will be purged from the Lua system as part of the
    // reset - which causes nasty existential issues (and crashes) from deleting
    // a script as it is being interpreted!
    bool resetProfile_phase1();
    // This actually does the bulk of the reset but must wait until the profile
    // is quiescent:
    void resetProfile_phase2();
    // For when the Lua state they were taken in has closed
    void forgetLuaFunctionRefs();
    std::tuple<bool, QString, QString> saveProfile(const QString& saveLocation = QString(), const QString& saveName = QString(), bool syncModules = false);
    std::tuple<bool, QString, QString> saveProfileAs(const QString& fileName);
    bool saveProfileReportingFailure(const QString& saveName = QString());
    void stopAllTriggers();
    void reenableAllTriggers();

    // get Search Engine
    QPair<QString, QString> getSearchEngine();

    void set_USE_IRE_DRIVER_BUGFIX(bool b)
    {
        mUSE_IRE_DRIVER_BUGFIX = b;
        mTelnet.set_USE_IRE_DRIVER_BUGFIX(b);
    }

    void updateDisplayDimensions();

    // false: the string is why the install was refused. true: installed, or queued behind a profile save,
    // with "<item name>: <error>" for each item whose Lua failed, as Lua's installPackage() hands it to
    // scripts. An unreadable config.lua (not said during a module sync) or XML that stopped part-way goes to the
    // console and, when given, problems, not the string; a queued install reports nothing.
    std::pair<bool, QString> installPackage(const QString& fileName, enums::PackageModuleType thing, bool quiet = false, QStringList* problems = nullptr);
    // installPackage()'s reason for refusing a package under a name a package already has
    static QString packageAlreadyInstalledReason(const QString& packageName) { return qsl("package %1 is already installed").arg(packageName); }
    void reportScriptsThatFailedToLoad();
    void reportScriptsThatFailedToRun(const QStringList& names);
    // With waitOutASave a running profile save is waited out, as a script's installPackage() does, rather than refused
    bool uninstallPackage(const QString&, enums::PackageModuleType thing, bool waitOutASave = false);
    // The name a package file is installed under, unless its manifest renames it
    QString sanitizePackageName(const QString packageName) const;
    bool removeDir(const QString&, const QString&);
    // whyNotRead, when given, is set to why no manifest came back - telling a
    // config.lua that would not run apart from one that simply names no package
    void readPackageConfig(const QString&, QString&, bool, QString* whyNotRead = nullptr);
    QString getPackageConfig(const QString&, bool isModule = false, QString* whyNotRead = nullptr);
    // Saves the change to the package's config.lua, which loadPackageInfo() reads it back from; an empty
    // string is success, otherwise why it could not be saved, and nothing is changed
    QString setPackageInfo(const QString& packageName, const QString& info, const QString& value);
    void postMessage(const QString message) { mTelnet.postMessage(message); }
    // Errors the editor's error console has taken since the player last had it on screen
    int unreadErrorCount() const { return mUnreadErrorCount; }
    void addUnreadError();
    void markErrorsRead();
    // For an app that embeds Mudlet, as there is no main window to show a notification: answers whether it showed it
    void setNotificationHandler(std::function<bool(const QString& title, const QString& text, std::optional<int> milliseconds)> handler) { mNotificationHandler = std::move(handler); }
    bool requestNotification(const QString& title, const QString& text, std::optional<int> milliseconds) { return mNotificationHandler && mNotificationHandler(title, text, milliseconds); }
    void printToMainConsole(const QString& msg);
    void printToMainConsole(const QString& msg, QColor fgColor, QColor bgColor);
    void printSystemMessage(const QString& msg);
    // A script's echo() to the main console.
    void echoMainConsole(QString text);
    void printOnDisplay(std::string& data, bool isFromServer);
    void finalizeMainConsole();
    bool mainConsoleShowsTimeStamps() const;
    QColor getAnsiColor(const int ansiCode, const bool isBackground = false) const;
    QPair<bool, QString> writeProfileData(const QString&, const QString&);
    QString readProfileData(const QString&);
    // Both share one QSettings kept open for the profile's lifetime; writes are
    // left for the event loop to flush, as syncing each one cost two
    // fdatasync()s - a ~50 ms stall for every command line a loading profile
    // creates.
    void writeProfileIniData(const QString& item, const QString& what);
    QString readProfileIniData(const QString& item);
    void removeProfileIniData(const QString& item);
    // Now, not from the event loop; false if the file could not be written
    bool syncProfileIni();
    void xmlSaved(const QString& xmlName);
    bool currentlySavingProfile();
    // Whether the end of a save is reloading its synced modules in the other profiles, whose scripts
    // can reach back into this one while that save still reads as running
    bool syncingModulesAfterSave() const { return mSyncingModulesAfterSave; }
    // Whether a package install or uninstall still owes the profile a save - see
    // mDeferredSaveTimer.
    bool hasPendingProfileSave() const { return mDeferredSaveTimer.isActive(); }
    void processDiscordGMCP(const QString& packageMessage, const QString& data);
    // A script waits with onlyTheSavesOwnEvents: only the completions of the watchers named
    // scmProfileSaveWatcherName are delivered, so no timer, incoming line or other background task runs
    // nested in the waiting script. A save that syncs modules still reloads them in the other profiles as
    // it ends, and their scripts can raise a global event that reaches this profile's handlers.
    void waitForProfileSave(bool onlyTheSavesOwnEvents = false);
    // Runs then once no save is running: now if none is, else from the event loop once the save has ended, or
    // has gone mProfileSaveNotificationTimeout past its writes without saying so. Never once the Host is gone.
    void whenProfileSaveEnds(std::function<void()> then);
    inline static const QString scmProfileSaveWatcherName = qsl("profileSaveWatcher");
    // waitForProfileSave() pumps the event loop with this Host still in use on the stack below it
    bool waitingForProfileSave() const { return mProfileSaveWaitDepth > 0; }
    void clearDiscordData();
    void processDiscordMSDP(const QString& variable, QString value);
    void setDiscordMode(DiscordMode mode);
    bool discordUserIdMatch(const QString& userName) const;
    const QString& getMMCPChatName() const;
    quint16 getMMCPPort();
    const QString& getMMCPChatPrefix() const;
    bool getMMCPAutoStartServer();
    bool getMMCPAllowPeekRequests();
    bool getMMCPPrefixEmotes();
    bool getMMCPAddChatMessageNewline();
    bool getMMCPAutoAcceptCalls();
    bool getMMCPShowSnoopInMainConsole();
    void setMMCPChatPrefix(const QString&);
    void setMMCPPort(const quint16);
    void setMMCPPrefixEmotes(const bool);
    void setMMCPAddChatMessageNewline(const bool);
    void setMMCPShowSnoopInMainConsole(const bool);
    void setMmpMapLocation(const QString& data);
    QString getMmpMapLocation() const;
    // As the first map a game offers in the profile's life comes, downloads it into a map with no rooms, so a map the
    // player loaded, made or edited is never replaced. Only with a console view: a headless frontend decides for itself.
    void downloadOfferedMapOnce();
    void setMediaLocationGMCP(const QString& mediaUrl);
    QString mediaLocationGMCP() const;
    void setMediaLocationMSP(const QString& mediaUrl);
    QString mediaLocationMSP() const;
    // Use this rather than accessing the TMainConsole::font() as the latter
    // isn't always around during profile start-up:
    QFont getDisplayFont();
    // What getDisplayFont() answers with no main console, with the bundled fonts added to resolve it against
    QFont displayFontWithNoView() const;
    QFont getAndClearTempDisplayFont();
    // Whether the font arriving is a fresh choice of family or only a tweak to
    // the one already in use: the caller knows which, and comparing the fonts
    // cannot tell them apart while a stand-in is up.
    enum class DisplayFontChange { Adjustment, UserChoice };
    std::pair<bool, QString> setDisplayFont(const QFont&, DisplayFontChange = DisplayFontChange::Adjustment);
    // How the editor starts out when it stops following the display font
    enum class EditorFontStart { EarlierChoice, FontOnShow };
    void setDisplayFontFromString(const QString&);
    void setDisplayFontSize(int size);
    QFont createFontWithSettings(const QString& fontName, int pointSize) const;
    std::pair<QString, QFont::Weight> parseFontNameAndStyle(const QString& fontName) const;
    // The monospaced font Mudlet bundles and falls back to when a wanted one is missing:
    inline static const QString scmDefaultFontFamily = qsl("Bitstream Vera Sans Mono");
    // Far past any screen, and far short of the 65536px (49152pt at 96 DPI) where Qt drops the font's family
    static constexpr int scmMaxFontSize = 1000;
    // The largest the Settings size box and the text zoom keys step up to; a script can set more
    static constexpr int scmMaxDisplayFontSizeChoice = 40;
    struct FontFamilyResolution
    {
        QString family;       // family to actually use
        QFont::Weight weight; // the weight parsed off a "Family Style" name, but only where the
                              // base family is the one being used; QFont::Normal otherwise
        bool available;       // false when neither the font database nor the platform's own
                              // name resolution recognises the name
    };
    // Maps a requested font name onto a font this machine can make of it: the name itself
    // when it is an installed family, else the base family when the name is a "Family Style"
    // one such as "EB Garamond SemiBold" (with the style as the weight), else either of
    // those when the platform resolves it for itself the way fontconfig resolves
    // "Helvetica", else {requested, Normal, false}.
    FontFamilyResolution resolveFontFamily(const QString& requested) const;
    // A profile can name a font that is not installed on this machine; Qt would then
    // silently draw the console in an arbitrary substitute, so switch to the bundled
    // default (or, for an old-style "Family Style" name, to the installed base family)
    // and tell the user. A profile asking for the bundled default itself is left
    // alone even when that is not registered, there being nothing better to move
    // it to. Returns true when the display font was changed.
    bool substituteMissingDisplayFont();
    // The way back from substituteMissingDisplayFont() once a package brings the
    // family it stood in for. Returns true when the display font was changed.
    bool restoreMissingDisplayFont();
    // Tells the editor's listeners once a package brings or takes away the family of the editor's own font
    void refreshEditorFont();
    // Fonts are registered for the whole application, so one profile's package can
    // take away or bring back the family any open profile uses or stood in for
    static void substituteMissingDisplayFonts();
    static void restoreMissingDisplayFonts();
    // Every package or module that could own the code a Lua chunk came from, by
    // the "Script: name" style item names or a file's package folder; "" is the profile
    QSet<QString> packagesOwningChunk(const QString& chunkName);
    // An item a "Script: name" style chunk can have come from: one that has code and is not temporary
    struct ChunkItem
    {
        EditorViewType view{};
        int id = 0;
        // Of its top folder; "" is the profile's own
        QString package;
    };
    // Of the chunk's items, the first in one of the packages, or the profile's own when none is given; failing that
    // the only item of the name, wherever it is now. None for a file, or for a name no such item has now.
    std::optional<ChunkItem> itemOfChunk(const QString& chunkName, const QStringList& packages);
    // Whether a package's, or else a module's, details say its interface suits a phone's screen too: a mobile of
    // "yes" or "true" in any case
    bool packageDeclaresMobile(const QString& name) const;
    // The packages a package's, or else a module's, details list as its dependencies
    QStringList packageDependencies(const QString& name) const;
    // The script whose top-level code is running, so code it runs directly can
    // be told apart from another script of the same name in another package
    struct RunningScript
    {
        QString chunkName;
        QString package;
    };
    RunningScript mRunningScript;
    // What to write into the profile: the display font with the family the profile
    // asked for put back in place of any stand-in the above had to pick. Saving the
    // stand-in instead would make this machine's lack of a font the profile's own
    // choice, everywhere the profile is opened. Everything else wants the real font.
    QFont getDisplayFontForSaving();
    // What the script editor's code pane and error console are written in: the display font
    // while following it, else the editor's own, with a family missing on this machine or whose
    // letters have no width stood in for by the bundled default
    QFont getEditorFont();
    bool editorFontFollowsDisplay() const { return mEditorFontFollowsDisplay; }
    void setEditorFontFollowsDisplay(const bool, const EditorFontStart = EditorFontStart::EarlierChoice);
    // Only the family and the point size are kept
    void setEditorFont(const QFont&);
    void setEditorFontFromString(const QString&);
    // The editor's own font as chosen, for the save; unset until the editor first leaves the display font
    const std::optional<QFont>& editorFontChoice() const { return mEditorFont; }
    // What a change to the family or the size alone starts from: the font on show while following,
    // else the choice, which keeps a missing family rather than its stand-in
    QFont editorFontBase();
    // The display font moved, which moves the editor's too while it follows
    void reportDisplayFontChangeToEditor();
    // Holds the editor font change back until release(), or the end of its scope, then raises it at most
    // once, with the font as it ends up. A hold taken while another is held leaves the raising to that one.
    class EditorFontReportHold
    {
    public:
        explicit EditorFontReportHold(Host*);
        ~EditorFontReportHold();
        EditorFontReportHold(const EditorFontReportHold&) = delete;
        EditorFontReportHold& operator=(const EditorFontReportHold&) = delete;
        void release();

    private:
        Host* mpHost = nullptr;
    };
    int getConsoleBufferSize() const { return mConsoleBufferSize; }
    void setConsoleBufferSize(int size) { mConsoleBufferSize = size; }
    bool getUseMaxConsoleBufferSize() const { return mUseMaxConsoleBufferSize; }
    void setUseMaxConsoleBufferSize(bool useMax) { mUseMaxConsoleBufferSize = useMax; }
    void updateProxySettings(QNetworkAccessManager* manager);
    std::unique_ptr<QNetworkProxy>& getConnectionProxy();
    void setProxyPassword(const QString&);
    void updateAnsi16ColorsInTable();
    void updateExtendedAnsiColorsInTable();
    // Store/retrieve all the settings in one call:
    void setPlayerRoomStyleDetails(const quint8 styleCode, const quint8 outerDiameter = 120, const quint8 innerDiameter = 70, const QColor& outerColor = QColor(), const QColor& innerColor = QColor());
    void getPlayerRoomStyleDetails(quint8& styleCode, quint8& outerDiameter, quint8& innerDiameter, QColor& outerColor, QColor& innerColor);
    void setPlayerRoomStyle(const quint8 styleCode) { mPlayerRoomStyle = styleCode; }
    void setPlayerRoomOuterDiameter(const quint8 outerDiameter) { mPlayerRoomOuterDiameterPercentage = outerDiameter; }
    void setPlayerRoomInnerDiameter(const quint8 innerDiameter) { mPlayerRoomInnerDiameterPercentage = innerDiameter; }
    void setPlayerRoomOuterColor(const QColor& outerColor) { mPlayerRoomOuterColor = outerColor; }
    void setPlayerRoomInnerColor(const QColor& innerColor) { mPlayerRoomInnerColor = innerColor; }
    void setSearchOptions(const enums::EditorSearchOptions);
    void setBufferSearchOptions(const enums::BufferSearchOptions);
    std::pair<bool, QString> setMapperTitle(const QString&);
    std::optional<QString> getMapperTitle() const;
    // Gives TMap::mpMapper back to this profile's own mapper - see the definition.
    void restoreOwnMapper();

    // Multiple map views support
    std::pair<int, QString> createMapView(int areaId = 0);
    std::pair<bool, QString> closeMapView(int viewId);
    std::pair<int, QString> closeAllMapViews();
    QList<int> getMapViewIds() const;

    void setDebugShowAllProblemCodepoints(const bool);
    // --- Custom In-Band Escape Sequence Hook ---
    // Registers custom in-band delimiters (e.g., "\x1b<", "\x1b>", "\x1b|") for this profile.
    // Disabled by default so standard ANSI/GMCP MUDs incur zero overhead.
    void setCustomEscapeDelimiters(const QString& openSeq, const QString& closeSeq, const QString& argSep = QString(), const TBuffer::CustomVisualCodes& visualCodes = TBuffer::CustomVisualCodes{});


    // Disables custom escape interception and clears stored delimiters.
    void clearCustomEscapeDelimiters();

    // Fast inline check called by TBuffer on every incoming network chunk.
    bool hasCustomEscapeDelimiters() const { return mCustomEscapeEnabled; }

    QString getCustomEscapeOpen() const { return mCustomEscapeOpen; }
    QString getCustomEscapeClose() const { return mCustomEscapeClose; }
    QString getCustomEscapeArgSep() const { return mCustomEscapeArgSep; }
    const TBuffer::CustomVisualCodes& getCustomVisualCodes() const { return mCustomVisualCodes; }

    bool debugShowAllProblemCodepoints() const { return mDebugShowAllProblemCodepoints; }
    void setCompactInputLine(const bool state);
    bool getCompactInputLine() const { return mCompactInputLine; }
    // Only ever raised for a setting that really changed, or a handler that
    // writes the value back through setConfig() would loop.
    void raiseSettingChangedEvent(const QString& settingName, const bool value);
    void setEnableClosedCaption(const bool state);
    void setAdvertiseScreenReader(const bool state);
    void setAccessibleLabels(const bool state);
    void setAnnounceIncomingText(const bool state);
    void setMapperPanelVisible(const bool state);

    QPair<bool, QStringList> getLines(const QString& windowName, const int lineFrom, const int lineTo);
    // Link writes to a console the caller already found by name, so it is looked
    // up once per call and before any command becomes a Lua registry reference.
    // The console takes over the references, except when insertWindowLink() or
    // setWindowLink() answers false: then no text got the link and the caller still owns them.
    void echoWindowLink(TConsoleModel& model, const QString& text, QStringList commands, QStringList hints, bool useCurrentFormat, const QVector<int>& luaReferences);
    [[nodiscard]] bool insertWindowLink(TConsoleModel& model, const QString& text, QStringList commands, QStringList hints, bool useCurrentFormat, const QVector<int>& luaReferences);
    // Makes the console's selection a link.
    [[nodiscard]] bool setWindowLink(TConsoleModel& model, const QStringList& commands, const QStringList& hints, const QVector<int>& luaReferences);
    // Text writes to the named console, each false for a name that is no console's.
    // Text or a link put into the main console's line while a trigger runs over
    // it, or a replacement there, moves the trigger's captures to follow it.
    bool insertWindowText(const QString& name, const QString& text);
    // Puts text in place of the console's selection, in the colours of its first character when keepColor is set.
    bool replaceWindowText(const QString& name, const QString& text, bool keepColor);
    std::pair<bool, QString> openWindow(const QString& name, bool loadLayout, bool autoDock, const QString& area);
    // Whether windowname can hold a new mini console, scroll box, command line, text edit or label:
    // "" or "main" (any case) is the main console, else it must be a registered user window or scroll box.
    // Not a general container test - createMapper() takes a
    // user window only.
    bool parentWindowMissing(const QString& windowname) const;
    std::pair<bool, QString> createMiniConsole(const QString& windowname, const QString& name, int x, int y, int width, int height);
    std::pair<bool, QString> createScrollBox(const QString& windowname, const QString& name, int x, int y, int width, int height) const;
    std::pair<bool, QString> createLabel(const QString& windowname, const QString& name, int x, int y, int width, int height, bool fillBg, bool clickthrough);
    // Each raises its sys*Deleted event; deleteMiniConsole() takes any sub-console, a user window's dock with it.
    std::pair<bool, QString> deleteLabel(const QString& name);
    std::pair<bool, QString> deleteMiniConsole(const QString& name);
    bool setClickthrough(const QString& name, bool clickthrough);
    bool setLabelStyleSheet(const QString& name, const QString& styleSheet);
    bool setLinkStyle(const QString& name, const QString& linkColor, const QString& linkVisitedColor, bool underline);
    bool resetLinkStyle(const QString& name);
    bool clearVisitedLinks(const QString& name);
    void hideMudletsVariables();
    bool createBuffer(const QString& name);
    QSize calcFontSize(const QString& windowName);
    // The width TTextEdit draws each column in, unlike the width of a "W" calcFontSize() gives
    int calcColumnWidth(const QString& windowName);
    bool clearWindow(const QString&);
    bool showWindow(const QString&);
    bool hideWindow(const QString&);
    bool resizeWindow(const QString&, int, int);
    bool moveWindow(const QString& name, int, int);
    std::pair<bool, QString> setWindow(const QString& windowname, const QString& name, int x1, int y1, bool show);
    std::pair<bool, QString> openMapWidget(const QString& area, int x, int y, int width, int height);
    enum class NewMapperLoad { Skipped, Failed, Loaded };
    // Loads and shows the profile's last saved map for a mapper being made, embedded or the map widget; Skipped, doing
    // nothing, when a map is loaded or the profile is closing with its view gone. The caller raises sysMapLoaded for
    // Loaded once its mapper is on screen.
    NewMapperLoad loadMapForNewMapper(bool embedded);
    std::pair<bool, QString> closeMapWidget();
    std::optional<QRect> mapWidgetGeometry() const;
    void refreshColours();
    bool closeWindow(const QString&);
    bool echoWindow(const QString&, const QString&);
    bool pasteWindow(const QString& name);
    void loadPackageInfo();
    bool setCmdLineAction(const QString&, const int);
    bool resetCmdLineAction(const QString&);
    bool setLabelClickCallback(const QString&, const int);
    bool setLabelDoubleClickCallback(const QString&, const int);
    bool setLabelReleaseCallback(const QString&, const int);
    bool setLabelMoveCallback(const QString&, const int);
    bool setLabelWheelCallback(const QString&, const int);
    bool setLabelOnEnter(const QString&, const int);
    bool setLabelOnLeave(const QString&, const int);
    // std::nullopt goes back to deciding by the label's callbacks
    bool setLabelAccessibleButton(const QString& name, std::optional<bool> button);
    bool setLabelLiveRegion(const QString& name, TLabelLiveRegion liveRegion);
    // std::nullopt clears it
    bool setLabelAccessibleValue(const QString& name, std::optional<TLabelAccessibleValue> value);
    bool setLabelAccessibleName(const QString& name, const QString& accessibleName);
    std::pair<bool, QString> setMovie(const QString& labelName, const QString& moviePath);
    bool setBackgroundColor(const QString& name, int r, int g, int b, int alpha);
    bool setCommandBackgroundColor(const QString& name, int r, int g, int b, int alpha);
    bool setCommandForegroundColor(const QString& name, int r, int g, int b, int alpha);
    // The profile's own colours, which the main console draws with, applied to
    // it at once - unlike setMainConsoleBgColor(), which paints a selection.
    void setProfileBackgroundColor(const QColor& color);
    void setProfileCommandBackgroundColor(const QColor& color);
    void setProfileCommandForegroundColor(const QColor& color);
    std::optional<QColor> getBackgroundColor(const QString& name) const;
    bool setBackgroundImage(const QString& name, QString& path, int mode, bool fullWindow = false);
    bool resetBackgroundImage(const QString& name, bool fullWindow = false);
    bool setSvgTint(const QString& name, const QColor& color);
    bool resetSvgTint(const QString& name);
    bool setSvgRotation(const QString& name, double angle);
    bool resetSvgRotation(const QString& name);
    bool setSvgShear(const QString& name, double shearX, double shearY);
    bool resetSvgShear(const QString& name);
    bool resetSvgTransform(const QString& name);
    bool setLabelCanvas(const QString& name, int width, int height);
    bool setLabelCanvasFromImage(const QString& name, const QString& path);
    bool blitLabelTile(const QString& name, int destX, int destY, const QString& tilesetPath, int srcX, int srcY, int width, int height);
    bool setLabelCanvasView(const QString& name, double centerX, double centerY, double zoom);
    std::optional<QPointF> getLabelCanvasCoord(const QString& name, double labelX, double labelY) const;
    bool saveLabelCanvas(const QString& name, const QString& filePath) const;
    void showHideOrCreateMapper(const bool loadDefaultMap);
    bool mapperShown() const;
    bool interceptMapperButton();
    bool setProfileStyleSheet(const QString& styleSheet);
    void check_for_mappingscript();
    void setupIreDriverBugfix();

    void setDockLayoutUpdated(const QString&);
    bool commitLayoutUpdates(bool flush = false);
    void setScreenDimensions(const int width, const int height)
    {
        mScreenWidth = width;
        mScreenHeight = height;
    }
    std::optional<QString> windowType(const QString& name) const;
    // A window a closed main window took with it: the registry still names it, but the null view did not make it
    bool windowOutOfReach(const QString& name) const;
    std::optional<QRect> windowGeometry(const QString& name) const;
    // {} for no such label.
    std::optional<QString> labelStyleSheet(const QString& name) const;
    std::optional<QString> labelToolTip(const QString& name) const;
    std::optional<QString> labelAccessibleName(const QString& name) const;
    // "button", "progressbar", "graphic", "animation" or "text": what a screen reader is told the label is
    std::optional<QString> labelAccessibleRole(const QString& name) const;
    std::optional<TLabelLiveRegion> labelLiveRegion(const QString& name) const;
    // The outer one empty for no such label, the inner one for a label with no accessible value
    std::optional<std::optional<TLabelAccessibleValue>> labelAccessibleValue(const QString& name) const;
    std::optional<QFont> labelFont(const QString& name) const;
    std::optional<QString> labelText(const QString& name) const;
    // The title in .second when .first is true, otherwise why there is none, in setUserWindowTitle()'s words.
    std::pair<bool, QString> userWindowTitle(const QString& name) const;
    // {} for no such user window.
    std::optional<QString> userWindowStyleSheet(const QString& name) const;
    std::optional<bool> windowVisible(const QString& name) const;
    std::optional<QSize> mainWindowSize() const;
    // mainWindowSize() in logical pixels, with what the frontend gave with setMainWindowDevice(), else what Mudlet
    // measures of where it draws the main window; {} without a main window
    std::optional<TMainWindowInfo> mainWindowInfo() const;
    // From a frontend that draws the main window other than Mudlet measures it, as one that scales it does
    void setMainWindowDevice(const TMainWindowInfo::Device&);
    // Raises sysMainWindowClassChanged if mainWindowInfo() is in other classes than scripts last had; call once
    // the main window's sysWindowResizeEvent has been raised, so handlers see the borders it settled
    void checkMainWindowClasses();
    // Whether any of the profile's scripts has called setAdaptiveLayout(owner, true) and not taken it back
    bool adaptiveLayout() const { return !mAdaptiveLayoutOwners.isEmpty(); }
    void setAdaptiveLayout(const QString& owner, bool adaptive);
    // A name with no user window answers the main window's size.
    std::optional<QSize> userWindowSize(const QString& name) const;
    // Columns by rows of a console's text area; {} for no such console.
    std::optional<QSize> windowGridSize(const QString& name) const;
    // The line a console's upper pane last drew up to, or with no view the one it is scrolled back to, else its
    // last; within its buffer, {} for no such console.
    std::optional<int> windowScroll(const QString& name) const;
    // Whether a console scrolls; {} for no such console.
    std::optional<bool> windowScrolling(const QString& name) const;
    // Whether a script last asked for a console's scroll bar; {} for no such console.
    std::optional<bool> windowScrollBarVisible(const QString& name) const;
    // {} for no such command line.
    std::optional<QString> commandLineText(const QString& name) const;
    std::optional<QString> commandLineStyleSheet(const QString& name) const;
    std::optional<QString> commandLinePlaceholder(const QString& name) const;
    std::optional<bool> commandLineSavesHistory(const QString& name) const;
    // The main command line's placeholder until a script sets one, in the language in use now
    static QString defaultCommandLinePlaceholder();
    // {} for no such text box.
    std::optional<QString> textBoxText(const QString& name) const;
    std::optional<QFont> textBoxFont(const QString& name) const;
    // {} without a main console.
    std::optional<QColor> borderColor() const;
    // The main console answers the profile's display font; {} for no such console.
    std::optional<QFont> windowFont(const QString& name) const;
    // The point size of a console's upper pane font, or the display font's for the main console with no
    // main window; {} for no such console.
    std::optional<int> windowFontSize(const QString& name) const;
    bool getEditorShowBidi() const { return mEditorShowBidi; }
    void setEditorShowBidi(const bool);
    bool caretEnabled() const;
    void setCaretEnabled(bool enabled);
    bool caretShortcutMatches(const QKeyEvent*) const;
    void setFocusOnHostActiveCommandLine();
    QMargins borders() const { return mBorders; }
    QMargins userBorders() const { return mUserBorders; }
    // The console takes opposite borders off its own size, so they must not overflow
    // int there; also the range the Profile Preferences border spin boxes offer.
    static constexpr int scmMaxBorderSize = 1'000'000;
    void setUserBorders(const QMargins);
    void setMxpBorders(const QMargins);
    // With no view: the main window's area, which the borders take from. Given in the main console's cells, a
    // font change counts it again in the new font's; given in pixels, the font decides the grid.
    QSize mainAreaCells() const { return mMainAreaCells.value_or(QSize(mScreenWidth, mScreenHeight)); }
    void setMainAreaCells(const QSize& cells)
    {
        mMainAreaCells = cells;
        mMainAreaPixels.reset();
    }
    void setMainAreaPixels(const QSize& pixels) { mMainAreaPixels = pixels; }
    // The frontend gave the area: from mainWindowResizeRequested's handler, answering the size and request that
    // names, or later, answering what a script last asked for, as a window resizes once its window system answers,
    // or with nothing asked for, of its own accord. False for an answer to a request a newer one has replaced, which
    // is not to be laid out: the newer one's answer decides.
    bool noteMainAreaGiven(const std::optional<std::pair<QSize, quint64>>& answering);
    // Nothing listens for that request, so nothing will answer it
    void noteMainWindowRequestUnheard(quint64 request);
    bool mainAreaInPixels() const { return mMainAreaPixels.has_value(); }
    // With no view: where the main console's text goes in the main window's area, what the borders leave of it
    QRect mainTextRectWithNoView() const;
    // With no view, as the GUI lays the main console out: fits its grid to what the borders leave of the main
    // window's area, then tells scripts as a change of border or a resize of the main window does there; a font
    // change, which does not resize the main window, tells them nothing. A handler can close the profile. Nothing
    // is laid out while the save loads; load lays out what it left, and tells scripts nothing, as none has run yet.
    enum class MainAreaChange { borders, area, font, load };
    void layOutMainAreaWithNoView(MainAreaChange);
    // With no view, a script's setMainWindowSize(): tells the frontend, then takes the size as one it gave in
    // pixels, as there is no window's frame or menu to take from it. Refuses, as the frontend's own call does, a
    // size that holds no character of the main console's font or more than NAWS can carry. A size the frontend
    // answered with the one it gave is not asked for again till it gives one of its own accord or a script asks
    // for another, as a window manager that holds the GUI's window gives it no new size, so a resize handler that
    // asks for it settles.
    std::pair<bool, QString> resizeMainWindowWithNoView(const QSize& pixels);
    void loadMap();
    bool saveMapFile(const QString& location, int saveVersion = 0);
    // Call before writing or reading the profile's map files: the newest of them is the one a profile loads
    void waitForMapAutosave();
    bool loadMapFile(const QString& location);
    bool importMapFile(const QString& location, QString* errMsg = nullptr);
    std::tuple<QString, bool> getCmdLineSettings(const enums::CommandLineType, const QString&);
    void setCmdLineSettings(const enums::CommandLineType, const bool, const QString&);
    // The "+ 1" in TCommandLine::slot_saveHistory() must not overflow
    static constexpr int scmMaxCommandLineHistorySaveSize = 1'000'000;
    int getCommandLineHistorySaveSize() const { return mCommandLineHistorySaveSize; }
    void setCommandLineHistorySaveSize(const int lines);
    bool showIdsInEditor() const { return mShowIDsInEditor; }
    void initMMCPServer();
    bool setMMCPChatName(const QString&);
    void setShowIdsInEditor(const bool isShown);
    bool folderViewInEditor() const { return mFolderViewInEditor; }
    void setFolderViewInEditor(const bool enabled);
    bool getF3SearchEnabled() const { return mF3SearchEnabled; }
    void setF3SearchEnabled(const bool enabled);
    bool getForceMXPProcessorOn() const { return mForceMXPProcessorOn; }
    void setForceMXPProcessorOn(bool value)
    {
        if (mForceMXPProcessorOn != value) {
            mForceMXPProcessorOn = value;
            emit signal_forceMXPProcessorOnChanged(value);
        }
    }
    void sendCmdLine(const QString& cmd);
    bool fontsAntiAlias() const { return !mNoAntiAlias; }
    void setFontsAntiAlias(const bool);

private:
    // A main console's close, for a profile that never had one; it saves, as the GUI's "Yes" does, unless the
    // profile's save did not load or is still loading. False, doing nothing, for a profile already closing. It
    // returns once sysExitEvent has run; closed runs once the save is written, and until then deletionMustWait().
    bool closeWithNoView(std::function<void()> closed = {});
    void runSaveEndContinuations();
    void checkSaveEndWatchdog();
    QSettings& profileIni();

    bool mNoAntiAlias = false;
    // These are used only during profile initiation to provide faked details
    // for things looking to the main console font before it gets instantiated:
    std::optional<TFontAttributes> mTempDisplayFontAttributes;
    std::optional<QFont> mTempDisplayFont;
    // The family the profile asks for while an installed font stands in for it in
    // the console, so that saving cannot replace the player's choice with the
    // stand-in; empty whenever the console shows the family that was asked for.
    QString mMissingDisplayFontFamily;
    // The missing family whose return the player has already been told could not be
    // used, so that every later install does not say it again
    QString mRefusedDisplayFontFamily;
    // Set by loadMapAndConnect(): until then the fonts of this profile's own modules may not be
    // registered yet, so another profile's uninstall must not judge its display font missing
    bool mDisplayFontCheckReached = false;
    bool mEditorFontFollowsDisplay = true;
    // Taken from the display font when the editor leaves it with nothing of its own, or when a player or
    // script asks to start from what is on show
    std::optional<QFont> mEditorFont;
    // What the editor's listeners were last given: getEditorFont() resolves the family on every read,
    // so a package bringing or taking it away changes the font without anything being set
    std::optional<TFontAttributes> mEditorFontReported;
    bool mEditorFontReportHeld = false;
    bool mEditorFontReportPending = false;
    // The main console view aliases it by reference, which is safe as every frontend destroys the view before
    // the Host (mudlet::profileClosing()).
    std::unique_ptr<TConsoleModel> mpMainConsoleModel;
    // Non-owning: the views own the models it indexes and keep it in step.
    TWindowRegistry mWindowRegistry;
    // Built at the end of the constructor, as the main console's model is,
    // because a TBuffer snapshots this Host's colours.
    std::unique_ptr<TBuffer> mpClipboard;

    // Initialised ahead of mLuaInterpreter below, whose construction reads it:
    // initLuaGlobals() posts a message for each Lua module that fails to load, and
    // Host::postMessage() hands that to cTelnet::postMessage(), which asks
    // isClosingDown() whether to flush what it has stacked up. Declaration order is
    // what decides initialisation order, the access specifier between them is not.
    //
    // mpMainConsoleModel's position, above, carries the same weight: it is null until
    // the end of construction, so that guard returns before reaching the rest of the
    // function, which reads members declared much later - mBgColor among them. Same
    // class of bug as #10229, which had to move a call rather than a declaration.
    bool mIsClosingDown = false;
    bool mServerWrapFlushPaused = false;
    // Its font is the "reference" or "master" font for the whole profile.
    // Clears itself when the view is destroyed, which is what makes handing
    // out mpConsoleFrontend safe.
    QPointer<TMainConsole> mpConsole;

    // Custom in-band escape delimiter configuration (disabled unless enabled via Lua API).
    bool mCustomEscapeEnabled = false;
    QString mCustomEscapeOpen;   // Opening delimiter, e.g., "\x1b<"
    QString mCustomEscapeClose;  // Closing delimiter, e.g., "\x1b>"
    QString mCustomEscapeArgSep; // Optional argument separator, e.g., "\x1b|"
    TBuffer::CustomVisualCodes mCustomVisualCodes;

    // The same object, as core code drives it; read only while mpConsole is set.
    TConsoleFrontend* mpConsoleFrontend = nullptr;
    // What consoleFrontend() hands out while mpConsole is not set.
    std::unique_ptr<TNullConsoleFrontend> mpNullConsoleFrontend;
    // downloadOfferedMapOnce() has decided, kept here too in case the profile folder could not be written
    bool mOfferedMapDecided = false;
    bool mExitEventOwed = true;
    bool mClosingWithNoView = false;
    bool mDeletionPending = false;

public:
    cTelnet mTelnet;
    TLuaInterpreter mLuaInterpreter;

    int commandLineMinimumHeight = 30;
    bool mAlertOnNewData = true;
    bool mAllowToSendCommand = true;
    bool mAutoClearCommandLineAfterSend = false;
    bool mHighlightHistory = true;
    bool mHighlightAliasesInInput = true;

    // Set in constructor and used in (bool) TScript::setScript(const QString&)
    // to prevent compilation of the script that was being set therein, cleared
    // after the main TConsole for a new profile has been created during the
    // period when mIsProfileLoadingSequence has been set:
    bool mBlockScriptCompile = true;
    bool mBlockStopWatchCreation = true;
    bool mEchoLuaErrors = false;
    QString mCommandSeparator = qsl(";;");
    bool mEnableGMCP = true;
    bool mEnableMSSP = true;
    bool mEnableMSDP = false;
    bool mEnableMSP = true;
    bool mEnableMTTS = true;
    bool mEnableMNES = false;
    bool mEnableMXP = true;
    bool mEnableCHARSET = true;
    bool mEnableNAWS = true;
    bool mEnableNEWENVIRON = true;
    bool mPromptedForMXPProcessorOn = false;
    bool mAskTlsAvailable = true;
    bool mPromptedForVersionInTTYPE = false;

    int mMSSPTlsPort = 0;
    QString mMSSPHostName;

    TMxpMudlet mMxpClient;
    TMxpProcessor mMxpProcessor;
    TMxpFrameManager mMxpFrameManager;
    QString mMediaLocationGMCP;
    QString mMediaLocationMSP;
    QTextStream mErrorLogStream;
    QMap<QString, QList<TScript*>> mEventHandlerMap;
    bool mFORCE_GA_OFF = false;
    bool mFORCE_NO_COMPRESSION = false;
    bool mFORCE_SAVE_ON_EXIT = true;

    bool mSslTsl = false;
    // TLS for the address a telnets:// link or an accepted secure port offer on another game dialled, kept until
    // something dials elsewhere; unlike mSslTsl it is never saved
    bool mUseTlsThisSession = false;
    bool mSslIgnoreExpired = false;
    bool mSslIgnoreSelfSigned = false;
    bool mSslIgnoreAll = false;

    bool mUseProxy = false;
    QString mProxyAddress;
    quint16 mProxyPort = 0;
    QString mProxyUsername;
    QString mProxyPassword;

    // Used to force the test compilation of the scripts for TActions ("Buttons")
    // that are pushdown buttons that run when they are "pushed down" during
    // loading even though the buttons start out with themselves NOT being
    // pushed down:
    bool mIsProfileLoadingSequence = false;
    // Its saved map has been loaded, so what it holds is the player's even while the load sequence runs on
    bool mLoadedMap = false;


    QScopedPointer<TMap> mpMap;
    QScopedPointer<TMedia> mpMedia;
    QScopedPointer<GMCPAuthenticator> mpAuth;

    // Controls how sent commands are displayed on the main TConsole:
    enum class CommandEchoMode {
        Never = 0,         // Never show sent commands regardless of script preferences
        ScriptControl = 1, // Let scripts control via send() wantPrint parameter (default)
        Always = 2         // Always show sent commands regardless of script preferences
    };
    CommandEchoMode mCommandEchoMode = CommandEchoMode::ScriptControl;

    /*
     * This is set when the Server is remote echoing what WE send to it,
     * it will have negotiated the ECHO suboption by sending a IAC WILL ECHO and
     * we have agreed to it with a IAC DO ECHO - in this state it is normal
     * Telnet behaviour to NOT echo what we send - to prevent doubled lines.
     * The rationale behind this is so that when we type passwords - WE do not
     * echo what we type and rely on the other end to, but they do not, so as to
     * hide them on our screen (and from logging!) - It should negate the effect
     * of the above mPrintCommand being true...
     */
    bool mIsRemoteEchoingActive = false;

    // Command echo mode getters and setters
    CommandEchoMode getCommandEchoMode() const { return mCommandEchoMode; }
    void setCommandEchoMode(CommandEchoMode mode) { mCommandEchoMode = mode; }

    // Backward compatibility methods - for existing code that expects boolean behavior
    bool getPrintCommand() const { return mCommandEchoMode != CommandEchoMode::Never; }
    void setPrintCommand(bool print) { mCommandEchoMode = print ? CommandEchoMode::ScriptControl : CommandEchoMode::Never; }

public:
    // On false, clears the per-hold hidden-input flags even when the value does
    // not change: cTelnet::reset() releases ECHO while it is already off
    void setRemoteEchoingActive(bool active);
    bool isRemoteEchoingActive() const { return mIsRemoteEchoingActive; }

    // The inputs are combined in recomputePasswordEntryWanted() and nowhere else
    bool passwordEntryWanted() const { return mPasswordEntryWanted; }
    void recomputePasswordEntryWanted();
    void setDisablePasswordMasking(const bool disable);
    bool disablePasswordMasking() const { return mDisablePasswordMasking; }
    // The first Esc in an ECHO hold hides the box until the game answers the
    // player's next line; the second until the game releases ECHO
    void dismissPasswordEntry();
    // Enter on a command line with no Lua action, or the auto-login's name - not
    // a script's, trigger's or timer's send. The game's next text then ends a dismissal.
    void playerSentLineFromCommandLine();
    // Not for negotiation or out-of-band messages, which answer nothing
    void gameDataArrived();
    bool passwordEntryReopened() const { return mPasswordEntryDismissedOnce; }
    // Only the box the prompt itself opens takes text the player was typing in
    // the command line, not one that comes back later in the hold
    bool passwordEntryOpensWithThePrompt() const { return mPasswordEntryOpensWithThePrompt; }
    // The game's WONT ECHO; a disconnect, the mask timeout and the preference release ECHO too
    void gameReleasedRemoteEcho();
    // Only a box the game itself closes gives back a command it took from the command line
    bool passwordEntryClosedByTheGame() const { return mPasswordEntryClosedByTheGame; }
    // No box until the game answers the masked send; a re-prompt under the held
    // ECHO then gets one for the retry
    void autoLoginPasswordSent();
    // Stops any auto-login timer or late keychain password answering for the player
    void passwordEntryEdited();
    // No sysDataSendRequest, aliases, command separator, local echo or history.
    // Taken by rvalue so that the caller's copy is the one zeroed afterwards.
    bool sendPasswordEntry(QString&& text);

    // To cover the corner case of the user changing the mode
    // while a log is being written, this stores the mode of
    // the current log file and is set from
    // mIsNextLogFileInHtmlFormat at the point that a log is started.
    bool mIsCurrentLogFileInHtmlFormat = false;

    // To cover the corner case of the user changing the mode
    // while a log is being written, this stores the mode of
    // future logs file as set in the profile preferences. See
    // also mIsCurrentLogFileInHtmlFormat.
    bool mIsNextLogFileInHtmlFormat = false;

    bool mIsLoggingTimestamps = false;

    // Where to put HTML/text logfile (default is the "Logs" under the profile's
    // one):
    QString mLogDir;
    // A user entered name - if blank a language specific default is used:
    QString mLogFileName;
    // The first argument to QDateTime::toString(...) to generate a date/time
    // dependent filename unless it is empty in which case the above value is
    // used - the previously used value of "yyyy-MM-dd#hh-mm-ss" has been
    // changed to "yyyy-MM-dd#HH-mm-ss" as we always want a 24-hour clock.
    QString mLogFileNameFormat = QLatin1String("yyyy-MM-dd#HH-mm-ss");

    bool mResetProfile = false;
    int mScreenHeight = 25;
    int mScreenWidth = 90;
    // With no view, what the game is told (NAWS) in place of mScreenWidth and mScreenHeight, from a frontend that
    // counts the main console's columns and rows in a font of its own: THeadlessSession::setGameScreenSize()
    std::optional<QSize> mGameScreenSize;

    // has the profile save data been loaded without issues?
    // if there were issues during loading, we should not save anything on close
    bool mLoadedOk = false;
    QString mProfileLoadError;

    int mTimeout = 60;

    QString mUrl;

    QString mBackupHostName;
    int mBackupPort = 23;
    QString mBackupUrl;

    bool mUSE_FORCE_LF_AFTER_PROMPT = false;
    bool mUSE_IRE_DRIVER_BUGFIX = false;
    bool mUSE_UNIX_EOL = false;
    int mWrapAt = 100;
    int mWrapIndentCount = 0;
    int mWrapHangingIndentCount = 0;
    // Rejoin lines that the game hard-wrapped itself so that triggers see the
    // whole logical line and Mudlet's own wrapping (mWrapAt) handles display:
    bool mUndoServerWrap = false;
    int mUndoServerWrapWidth = 80;
    // Commits a line held back for its continuation once the game has gone
    // quiet without sending one. Here rather than on the view because the
    // flush runs the trigger pipeline, which is the core's work.
    QTimer mServerWrapFlushTimer;
    // While the close asks whether to save, or waits for the save, neither timer
    // commits a held line, as the profile may be about to go: Cancel resumes the
    // flush, a close drops it. Text from the game still commits it, keeping order.
    void pauseServerWrapFlush();
    void resumeServerWrapFlush();
    bool serverWrapLineHeldForClose() const;

    int mConsoleBufferSize = 100000;
    bool mUseMaxConsoleBufferSize = false;

    bool mEditorAutoComplete = true;

    // code editor theme for light mode (human-friendly name)
    QString mEditorTheme = QLatin1String("Mudlet Light");
    // code editor theme file for light mode on disk for edbee to load
    QString mEditorThemeFile = QLatin1String("Mudlet Light.tmTheme");
    // code editor theme for dark mode (human-friendly name), auto-populated on first dark mode switch
    QString mEditorThemeDark;
    // code editor theme file for dark mode on disk for edbee to load
    QString mEditorThemeFileDark;
    // Both answer the bundled theme when the profile's own is not on this machine, rather than
    // edbee's own fallback. Never saved, so reinstalling the chosen theme brings it back.
    QString getEditorTheme() const;
    QString getEditorThemeFile() const;
    void storedEditorTheme(QString& themeName, QString& themeFile) const;
    void editorThemeChanged();

    // search engine URL prefix to search query
    QMap<QString, QString> mSearchEngineData;
    QMap<QString, QMap<QString, QString>> mPackageInfo;
    QMap<QString, QMap<QString, QString>> mModuleInfo;
    QString mSearchEngineName;

    // trigger/alias/script/etc ID whose Lua code to show when previewing a theme
    // remembering this value to show what the user has selected does have its
    // flaws in case of items getting created/deleted, but this is just a
    // convenience feature and if it gets the item wrong, it's no worse
    // than the feature not being there.
    int mThemePreviewItemID = -1;
    // the type of item (a trigger, an alias, etc) that's previewed
    QString mThemePreviewType;

    QColor mBlack{QColorConstants::Black};
    QColor mLightBlack{QColorConstants::DarkGray};
    QColor mRed{QColorConstants::DarkRed};
    QColor mLightRed{QColorConstants::Red};
    QColor mLightGreen{QColorConstants::Green};
    QColor mGreen{QColorConstants::DarkGreen};
    QColor mLightBlue{QColorConstants::Blue};
    QColor mBlue{QColorConstants::DarkBlue};
    QColor mLightYellow{QColorConstants::Yellow};
    QColor mYellow{QColorConstants::DarkYellow};
    QColor mLightCyan{QColorConstants::Cyan};
    QColor mCyan{QColorConstants::DarkCyan};
    QColor mLightMagenta{QColorConstants::Magenta};
    QColor mMagenta{QColorConstants::DarkMagenta};
    QColor mLightWhite{QColorConstants::White};
    QColor mWhite{QColorConstants::LightGray};
    QColor mFgColor{QColorConstants::LightGray};
    QColor mBgColor{QColorConstants::Black};
    QColor mCommandBgColor{QColorConstants::Black};
    QColor mCommandFgColor{QColor(113, 113, 0)};

    QColor mBlack_2{QColorConstants::Black};
    QColor mLightBlack_2{QColorConstants::DarkGray};
    QColor mRed_2{QColorConstants::DarkRed};
    QColor mLightRed_2{QColorConstants::Red};
    QColor mLightGreen_2{QColorConstants::Green};
    QColor mGreen_2{QColorConstants::DarkGreen};
    QColor mLightBlue_2{QColorConstants::Blue};
    QColor mBlue_2{QColorConstants::DarkBlue};
    QColor mLightYellow_2{QColorConstants::Yellow};
    QColor mYellow_2{QColorConstants::DarkYellow};
    QColor mLightCyan_2{QColorConstants::Cyan};
    QColor mCyan_2{QColorConstants::DarkCyan};
    QColor mLightMagenta_2{QColorConstants::Magenta};
    QColor mMagenta_2{QColorConstants::DarkMagenta};
    QColor mLightWhite_2{QColorConstants::White};
    QColor mWhite_2{QColorConstants::LightGray};
    QColor mFgColor_2{QColorConstants::LightGray};
    QColor mBgColor_2{QColorConstants::Black};
    static constexpr QColor scmDefaultLowerLevelColor{QColorConstants::DarkGray};
    static constexpr QColor scmDefaultUpperLevelColor{QColorConstants::White};
    QColor mLowerLevelColor{scmDefaultLowerLevelColor};
    QColor mUpperLevelColor{scmDefaultUpperLevelColor};
    static constexpr QColor scmDefaultRoomBorderColor{QColorConstants::LightGray};
    QColor mRoomBorderColor{scmDefaultRoomBorderColor};
    // For rooms whose environment has no colour of its own; unset, it is mRed_2, as those rooms were before it existed
    QColor mMapperDefaultRoomColor;
    QColor mapperDefaultRoomColor() const { return mMapperDefaultRoomColor.isValid() ? mMapperDefaultRoomColor : mRed_2; }
    QColor mRoomCollisionBorderColor{QColorConstants::Yellow};
    QColor mMapGridColor{QColor(211, 211, 211, 64)};

    static constexpr QColor scmDefaultMapInfoBg{150, 150, 150, 120};
    QColor mMapInfoBg = scmDefaultMapInfoBg;
    bool mMapStrongHighlight = false;
    QStringList mGMCP_merge_table_keys;
    QStringList mInstalledPackages;
    // module name = location on disk, sync to other profiles?, priority
    QMap<QString, QStringList> mInstalledModules;
    // modules that loaded successfully - used to prevent saving modules that failed to load
    QSet<QString> mModulesLoadedOk;
    // module name = priority
    QMap<QString, int> mModulePriorities;
    // module name = location on disk, sync to other profiles?, priority
    QMap<QString, QStringList> modulesToWrite;
    // module name = {"helpURL" = custom link}
    QMap<QString, QMap<QString, QString>> moduleHelp;

    // Controls how Discord Rich Presence behaves:
    // DiscordDisabled - RPC shut down, server unaware
    // DiscordShowMudletOnly - shows "Playing Mudlet", server unaware, Lua can still set fields
    // DiscordShowGameDetails - full integration with server GMCP/MSDP
    DiscordMode mDiscordMode = DiscordShowGameDetails;

    // Discord privacy options to give the user control over what data a Server
    // can set over OOB protocols (MSDP & GMCP):
    DiscordOptionFlags mDiscordAccessFlags{DiscordSetSubMask};

    double mLineSize = 10.0;
    double mRoomBorderSize = 10.0;
    double mRoomSize = 0.5;
    double mMapGridLineSize = 0.5;
    QSet<QString> mMapInfoContributors;
    bool mBubbleMode = false;
    bool mMapViewOnly = true;
    bool mShowRoomID = false;
    bool mShowPanel = true;
    bool mShow3DView = false;
    QString mServerGUI_Package_version = QLatin1String("-1");
    QString mServerGUI_Package_name = QLatin1String("nothing");
    bool mAcceptServerGUI = true;
    bool mAcceptServerMedia = true;
    QColor mCommandLineFgColor{Qt::darkGray};
    QColor mCommandLineBgColor{Qt::black};
    bool mMapperUseAntiAlias = true;
    bool mMapperShowRoomBorders = true;
    // A dot in the corner of every room with special exits
    bool mMapperShowSpecialExitMarkers = true;
    bool mMapperShowGrid = false;
    // The modern 3D view draws the areas next to the one shown past its edges, and previews of those it cannot place
    bool mMapperStitchAreas = true;
    // Deleting a room leaves the exits that led to it as stubs rather than removing them (mapDeletedRoomExitsAsStubs);
    // deleting a whole area still removes them
    bool mMapperDeletedRoomExitsAsStubs = false;
    // What the built-in map buttons (main toolbar, Show Map menu entry and its
    // shortcut, detached window toolbar) do for this profile; scripts set it
    // through setConfig("mapperButton", ...). Deliberately not saved with the
    // profile: an uninstalled UI package must not leave the buttons dead for
    // good, so a script has to re-apply its choice each session.
    enum class MapperButtonMode { Default, Scripted, Disabled };
    MapperButtonMode mMapperButtonMode = MapperButtonMode::Default;
    // Center the map on an area as a whole when it fits entirely in the
    // viewport, instead of following the player room. Off by default;
    // configurable via the mapCenterSmallAreas key in Mudlet.ini.
    bool mMapperCenterSmallAreas = false;
    bool mVersionInTTYPE = false;
    QSet<QChar> mDoubleClickIgnore;
    bool mEnableTextAnalyzer = false;
    bool mWritingHostAndModules = false;
    bool mSyncingModulesAfterSave = false;
    // Set from profile preferences, if the timer interval is less
    // than this then the normal reoccuring debug output of the entire command
    // and script for any timer with a timeout LESS than this is NOT shown
    // - this is so the spammy output from short timeout timers can be
    // suppressed.
    // An invalid/null value is treated as the "show all"/inactive case:
    QTime mTimerDebugOutputSuppressionInterval;
    std::unique_ptr<QNetworkProxy> mpConnectionProxy;
    QString mProfileStyleSheet;
    enums::EditorSearchOptions mSearchOptions = enums::EditorSearchOptionNone;
    enums::BufferSearchOptions mBufferSearchOptions = enums::BufferSearchOptionNone;
    QPointer<dlgIRC> mpDlgIRC;
    // Null while the profile has no IRC session.
    QPointer<TIrcClient> mpIrcClient;
    QPointer<MMCPServer> mMMCPServer;
    QList<QString> mDockLayoutChanges;

    // string list: 0 - event name, 1 - display label, 2 - tooltip text
    QMap<QString, QStringList> mConsoleActions;

    std::map<QString, std::unique_ptr<QKeySequence>> profileShortcuts;
    // Filled only with no ShortcutsManager, which only the main window makes; a save then writes them back as read
    QMap<QString, QString> mProfileShortcutsAsRead;

    bool mAnnounceIncomingText = true;
    bool mAdvertiseScreenReader = false;
    // Button labels take Tab focus and Space/Enter; kept apart from mAdvertiseScreenReader, which tells games
    bool mAccessibleLabels = false;
    bool mEnableClosedCaption = false;

    // Turning this off both ignores incoming OSC 8 sequences and advertises 0
    // for them, so a server can fall back to MXP or plain text rather than
    // sending links Mudlet will not render. It is checked as sequences are
    // decoded, so links already drawn in the buffer stay clickable.
    bool mEnableOSC8Hyperlinks = true;

    enum class BlankLineBehaviour { Show, Hide, ReplaceWithSpace };
    Q_ENUM(BlankLineBehaviour)
    BlankLineBehaviour mBlankLineBehaviour = BlankLineBehaviour::Show;

    // shortcuts options visually impaired players have to switch between the input line and the main window
    enum class CaretShortcut { None, Tab, CtrlTab, F6 };
    Q_ENUM(CaretShortcut)
    // The combination a Mudlet shortcut would hold to clash with this choice (Meta+Tab for Ctrl+Tab on macOS); empty for None
    static QKeyCombination caretShortcutCombination(CaretShortcut);
    // Whether a key with these modifiers is the one the given choice toggles caret mode with
    static bool caretShortcutMatches(CaretShortcut, QKeyCombination);
    // shortcut to switch between the input line and the main window
    CaretShortcut mCaretShortcut = CaretShortcut::None;
    // Bumped each time TMainConsole::focusActiveCommandLine() or caret mode takes the keyboard, so that function's
    // retries stand down for a later one
    quint64 mKeyboardHandOffs = 0;

    // stops all triggers/aliases/everything from running
    bool mEmergencyStop = false;

signals:
    // Tells TTextEdit instances for this profile how to draw the ambiguous
    // width characters:
    void signal_changeIsAmbigousWidthGlyphsToBeWide(bool);
    // Tells TTextEdit instances for this profile whether to animate blinking text:
    void signal_changeEnableBlinkText(bool);
    void profileSaveStarted();
    void profileSaveFinished();
    // From a close with no main console, which has nobody to show it to
    void closeSaveFailed();
    void signal_changeSpellDict(const QString&);
    // Spell check has just been turned on, so the system dictionary is wanted
    // where it was not before. The main console reads it off the event loop.
    void signal_spellCheckEnabled();
    // To tell all TConsole's upper TTextEdit panes to report all Codepoint
    // problems as they arrive as well as a summary upon destruction:
    void signal_changeDebugShowAllProblemCodepoints(const bool);
    // Tells all consoles associated with this Host (but NOT the Central Debug
    // one) to change the way they show  control characters:
    void signal_controlCharacterHandlingChanged(const ControlCharacterMode);
    // Tells all command lines to save their history:
    void signal_saveCommandLinesHistory();
    void mmcpChatNameChanged(const QString&);
    void signal_editorThemeChanged();
    // The font getEditorFont() answers with may have moved
    void signal_editorFontChanged(const QFont& font);
    void signal_passwordEntryWantedChanged(bool wanted);
    // A line the player sent: from a command line, the password box or the auto-login's name
    void signal_playerSentLine();
    void signal_gameDataArrived();
    // The whole of the main command line once a script sets it or a send empties it, from a view with no
    // widget to show it
    void signal_commandLineTextRequested(const QString& text);
    void signal_forceMXPProcessorOnChanged(bool enabled);
    // The frontend (TMainConsole) owns the dialogs these drive; the strings are
    // built here so they stay in Host's translation context.
    void signal_showMapperScriptReminder();
    void signal_showUnpackingProgress(const QString& message, const QString& title);
    void signal_hideUnpackingProgress();
    void signal_showIrcClient();
    // Raised while logging is still off when a log starts, and already off when
    // one stops, so that the frontend's print lands on screen but outside the
    // log file. That only holds while the connection is direct - a queued one
    // would deliver it after the flag has moved and log the announcement.
    void signal_loggingAnnouncement(const bool isLogging, const QString& logFileName);
    // Raised once a logging change has settled, for the frontend's log button.
    void signal_loggingStateChanged(const bool isLogging);
    void signal_editorCleanResetRequested();
    void signal_packageListChanged();
    void signal_profileStyleSheetChanged(const QString& styleSheet);
    void signal_consoleFontChanged(const QFont& font);
    // A script set or cleared the main command line's sheet. Emitted on every call, as the packages that set it can
    // change while the sheet stays the same
    void signal_mainCommandLineStyleSheetChanged();
    // With no view: the main console's grid, or where its text goes, may have changed
    void signal_mainAreaLaidOut();
    void signal_adaptiveLayoutChanged(bool adaptive);
    // With no view: setBorderColor() gave the border around the main console another colour
    void signal_borderColorChanged();
    // request counts the requests made, so an answer to one a newer one has replaced is known
    void signal_mainWindowResizeRequested(const QSize& pixels, quint64 request);
    void signal_editorSearchOptionsChanged(const enums::EditorSearchOptions);
    void signal_editorShowBidiChanged(const bool);
    void signal_showIdsInEditorChanged(const bool);
    void signal_folderViewInEditorChanged(const bool);
    // The game's name or invite for Discord changed, which the Discord buttons show.
    void signal_discordGameChanged();
    // A reset is about to replace the Lua state, so whatever it placed in the frontend has to go.
    void signal_profileResetting();
    // A package or module's items are gone, so whatever its Lua placed in the frontend has to go too.
    void signal_packageRemoved(const QString& packageName);
    // The buttons or bars a frontend draws, or a push-down button's state, changed; the GUI redraws its own.
    void signal_buttonsChanged();
    // A package's or module's details changed, or who set one of TWindowRegistry's looks, for a frontend that leaves
    // out the interface of a package not made for its screen
    void signal_packageUiChanged();
    // The frontend owns the editor, notepad and IRC client it opens for a
    // profile. On close it closes them and lets go of them; on destruction it
    // deletes them there and then, while the units the editor references still
    // exist, so both need a direct connection.
    void signal_closeProfileDialogs();
    void signal_destroyProfileDialogs();
    // For the profile's script editor, if it has one: a script toggled an item,
    // rewrote a script's code, changed items behind the editor's trees or made
    // a key binding, whose key something else may hold; or there is a Lua
    // error or debug line, or a map error, for the editor's error console.
    void signal_triggerToggled(int id);
    void signal_aliasToggled(int id);
    void signal_timerToggled(int id);
    void signal_keyToggled(int id);
    void signal_scriptToggled(int id);
    void signal_scriptCodeChanged(int id);
    void signal_itemsChangedByScript();
    void signal_emergencyStopChanged(bool stopped);
    void signal_keyBoundByScript(int id);
    void signal_errorConsolePrint(const QString& text, const QColor& fgColor, const QColor& bgColor);
    void signal_unreadErrorsChanged(int count);
    // Each Lua entry signal_errorConsolePrint prints, in its parts, for a frontend that lists them rather than
    // prints them: a Lua error with the object and function that raised it, or the event whose handler did, a
    // printError() with its function info as function, or a debugc() for debug true, with only message
    void signal_errorConsoleEntry(const QString& object, const QString& function, const QString& event, const QString& message, bool debug);
    // For the profile's module manager, if it has one: a script installed or
    // uninstalled a module, or turned a module's sync on or off.
    void signal_moduleListChangedByScript();
    void signal_moduleSyncChangedByScript(const QString& module, bool sync);
    // A script's alert(), for an app that embeds Mudlet: for how long, 0 until the player comes back to it
    void signal_attentionRequested(int milliseconds);
    // Plain text for screen readers, with announce()'s processing style, for an app that embeds Mudlet
    void signal_announcementRequested(const QString& text, const QString& processing);

public slots:
    void slot_timerFires();

private slots:
    void slot_purgeTemps();
    void slot_saveProfileAfterPackageChange();

private:
    int mUnreadErrorCount = 0;
    QString packageOwningFile(const QString& fileName);
    // In the order the units hold them; none for a file's chunk
    QList<ChunkItem> itemsOfChunk(const QString& chunkName);
    // Inserts at the console's cursor, or appends when no line follows it.
    void pasteClipboardInto(TConsoleModel& model);
    // Repaints the lines holding the console's selection, when it is on screen.
    void markSelectionDirty(TConsoleModel& model);
    // False if the map cannot be loaded; true with no console view, which has no mapper to show it in.
    bool prepareMapperForMapLoad();
    // Stores a boolean setting and tells scripts about it.
    void changeSetting(bool& setting, const bool state, const QString& settingName);
    void setBorders(const QMargins);
    void recheckCommandLineSpelling();
    void announceEmergencyStop(const QString& text);
    // Whether any font of the package is registered afterwards
    bool installPackageFonts(const QString& packageName);
    void processGMCPDiscordStatus(const QJsonObject& discordInfo);
    void processGMCPDiscordInfo(const QJsonObject& discordInfo);
    // The password stored for the profile, from the keychain or the profile's own file
    void loadStoredPassword();
    void loadSecuredPassword();
    // The lookup loadSecuredPassword() starts, on a manager of its own that this deletes once the
    // lookup has answered. Apart so that a test can hand in a manager that stands in for the keychain.
    void lookUpSecuredPassword(CredentialManager* credManager);
    // What that lookup answers, first and, after a timeout, late
    void securedPasswordAnswered(bool success, const QString& password, const QString& errorMessage, bool timedOut);
    void removeAllNonPersistentStopWatches();
    void updateConsolesFont();
    void raiseEditorFontChange();
    void thankForUsingPTB();
    void toggleMapperVisibility();
    void createMapper(const bool);
    bool hasMapper() const;
    void removePackageInfo(const QString& packageName, const bool);
    // A removal uninstallPackage() held over because the package was still being
    // read in when it was asked for.
    struct DeferredUninstall
    {
        QString packageName;
        // Decides which events the removal raises and whether mInstalledPackages or mInstalledModules
        // loses the name, so it travels with the name rather than being
        // assumed when the removal is finally carried out.
        enums::PackageModuleType thing;
        bool operator==(const DeferredUninstall&) const = default;
    };
    void runUninstallsDeferredByAnInstall(const QList<DeferredUninstall>& deferred, bool waitedForASave = false);
    static void createModuleBackup(const QString& filename, const QString& saveName);
    // A single module queued to be written out during a profile save. Its XML document
    // is built on the main thread (XMLexport::writeModuleXML()); serializing it to disk
    // is deferred to a background task. The job is a complete, self-contained order:
    // its own copy of the document plus every path the write needs, so it holds nothing
    // whose lifetime the Host controls. It has to: a close that answers "No" to "Save
    // profile?", and one that finds the main console already gone, wait for nothing, so
    // the Host can be destroyed while the write is still queued.
    struct ModuleWriteJob
    {
        std::shared_ptr<pugi::xml_document> document;
        QString moduleName;
        QString filename;
        QString xmlFilename;
        // Empty when this save is not to be backed up first.
        QString backupName;
    };
    // Main thread only: builds every to-be-synced module's XML document, registers its
    // writer in `writers`, resolves every path and creates the directories the write
    // needs, returning the jobs a background task should serialize.
    QList<ModuleWriteJob> prepareModuleSaves(bool backup);
    // Writes the prepared module documents (and updates their zips) to disk. Static on
    // purpose: it must keep working after the Host that ordered it has been destroyed,
    // so it may not reach for any member. Usually a thread pool task, but where saves run
    // inline (see TBackgroundTask) it runs on the main thread, so it must suit either.
    // False if a module was not written, with a console line for each in failures.
    static bool writeModuleFiles(const QList<ModuleWriteJob>& jobs, QStringList& failures);
    static bool updateModuleZip(const ModuleWriteJob& job, QString& reason);
    // Main thread only: snapshot of the still-pending profile saves, so a
    // background task never reads `writers`/`saveResults` while the main thread mutates
    // them (that concurrent access is a heap-corrupting data race).
    QList<TBackgroundResult> pendingXmlSaves() const;
    void waitForAsyncXmlSave();
    void reloadModules();
    void startMapAutosave(const int interval);
    void timerEvent(QTimerEvent* event) override;
    void autoSaveMap();
    void autoSaveMapInBackground(const QString& path);
    // connectionEnded, for a close with no view, has the connection wait from the event loop for the game to close too
    void closeChildren(std::function<void()> connectionEnded = {});
    void installModulesList(const QStringList&);
    void setupSandboxedLuaState(lua_State* L);

    QStringList mModulesToSync;

    // Packages and modules whose XML is still being read in. Their scripts may ask to remove or reinstall
    // them during that read: removal is deferred until import finishes, while reinstallation is refused.
    // A stack because installs nest and a self-reloading module is on it twice, so what comes off has to be
    // what this call put on rather than whatever carries the name.
    QStack<QString> mPackagesBeingInstalled;
    // installPackage() calls under way, from the save-in-progress check to the return - which the save a
    // package change owes waits for - see slot_saveProfileAfterPackageChange()
    int mPackageInstallsInProgress = 0;
    // What those scripts asked for, carried out by
    // runUninstallsDeferredByAnInstall() once the outermost install has finished
    // and the install events it queued have gone out.
    QList<DeferredUninstall> mUninstallsDeferredByAnInstall;
    // How often each name was uninstalled, so the queued install events of an install undone since are dropped
    QMap<QString, quint64> mRemovalsOf;
    // A nested install's fonts are put back only once the outermost install has queued its own events
    bool mDisplayFontRestoreOwed = false;
    QScopedPointer<LuaInterface> mLuaInterface;

    // Experiment system storage: key -> enabled state
    QMap<QString, bool> mExperiments;

    // Static whitelist of valid experiments
    static const QSet<QString> mValidExperiments;

    TriggerUnit mTriggerUnit;
    TimerUnit mTimerUnit;
    ScriptUnit mScriptUnit;
    AliasUnit mAliasUnit;
    ActionUnit mActionUnit;
    KeyUnit mKeyUnit;
    GifTracker mGifTracker;
    // The profile save that a package/module install or uninstall owes is put off
    // to the next event loop pass, so that the asynchronous save mechanism is not
    // asked to write out something that was just taken out of memory. Restarting
    // this timer also folds a batch of installs/uninstalls into a single save.
    // It has to be a member timer rather than a QTimer::singleShot(): a call
    // queued on the Host is still delivered after the Host has been destroyed,
    // and the save then reads freed members - closeChildren() and ~Host() stop
    // this one instead (#9653).
    QTimer mDeferredSaveTimer;
    // A counter, not a flag: a timer in one wait's pump can start another
    int mProfileSaveWaitDepth = 0;
    // Long enough that reaching it means something is wrong, not that a disk is busy
    std::chrono::milliseconds mProfileSaveNotificationTimeout = std::chrono::seconds(30);
    QList<std::function<void()>> mSaveEndContinuations;
    // While mSaveEndContinuations waits: catches a save that has written everything and never says it has ended
    QTimer mSaveEndWatchdog;
    std::optional<std::chrono::steady_clock::time_point> mSaveWritesEndedAt;
    // While the blocking saveForClose() waits, which runs the continuations itself
    int mSaveEndContinuationsHeld = 0;
    bool mCloseSaveInFlight = false;
    QList<std::function<void()>> mCloseEndContinuations;

    QFile mErrorLogFile;

    QMap<QString, TEvent*> mEventMap;

    int mHostID;
    QString mHostName;
    // Declared after mHostName because ~TSpellChecker() saves the profile's own
    // dictionary to a path built from getName(), and members are destroyed in
    // reverse declaration order.
    TSpellChecker mSpellChecker{this};
    QString mDiscordGameName; // Discord self-reported game name

    QString mLine;
    // Buffer runTriggers() lends to the trigger system, kept between lines only for its capacity. Past
    // this length it is dropped, so one outsized line can't hold its allocation for the rest of the
    // session; no game line comes close to it.
    static constexpr qsizetype scmMaxRetainedHaystack = 8192;
    // The unzip blocks the UI, but below this archive size it finishes too fast for the unpacking dialog to earn its cost
    static constexpr qint64 scmArchiveSizeWorthAnUnpackingDialog = 25_MB;
    QString mTriggerHaystack;
    QString mLogin;
    QString mPass;
    bool mPassGiven = false;
    bool mProxyPassGiven = false;
    bool mSecuredPasswordPending = false;
    QString mPassFilledInByDialog;
    // The store refused the saved password, as against having none or not being there at all
    bool mSecuredPasswordUnreadable = false;
    // mPass came from the encrypted file at the password step, ahead of a keychain that may hold a newer one
    bool mPassTakenFromFileAheadOfKeychain = false;

    int mPort;

    // Reset to false whenever a connection is (re)established; set true by Host::send() on the first
    // user/script command. See userSentInputThisConnection().
    bool mUserSentInputThisConnection = false;

    int mRetries = 5;
    bool mSaveProfileOnExit = false;

    // To keep things simple for Lua the first stopwatch will be allocated a key
    // of 1 - and anything less than that will be rejected - and
    // createStopWatch() returns 0 while mBlockStopWatchCreation is set:
    std::map<int, std::unique_ptr<stopWatch>> mStopWatchMap;

    QMap<QString, QStringList> mAnonymousEventHandlerFunctions;

    void rememberEventName(const QString& name);
    // Session only: the one record of names a game sends, and of no use to another profile. Its protocols
    // name a fixed set, so the limit only guards against a game that misbehaves.
    QSet<QString> mGameEventNamesSeen;
    static constexpr int scmGameEventNamesLimit = 2000;
    // Names scripts raise, each with when it was last raised: a script can build a new name every time,
    // so only the most recent are kept, and one raised again stays
    QHash<QString, quint64> mScriptEventNamesSeen;
    quint64 mScriptEventNameTick = 0;
    static constexpr int scmScriptEventNamesLimit = 200;
    // Trimmed back to the limit only once this many more have come, so a flood of new names sorts rarely
    static constexpr int scmScriptEventNamesSlack = 50;

    QStringList mActiveModules;

    std::function<bool(const QString&, const QString&, std::optional<int>)> mNotificationHandler;

    bool mHaveMapperScript = false;
    // This option makes the control on the preferences tristated so the value
    // used depends - currently - on what the MUD Server encoding is (only set
    // true for GBK, GB18030, Big5/Big-HKCS, EUC-KR ones) - however this was
    // due for revision once locale/language support is brought in - when it
    // could be made dependent on that instead.
    bool mAutoAmbigousWidthGlyphsSetting = true;
    // If above is true is the value deduced from the MUD server encoding, if
    // the above is false is the user's direct setting - this is so that changes
    // in the TTextEdit classes are only made when necessary:
    bool mWideAmbigousWidthGlyphs = false;

    // Whether to animate blinking text (SGR codes 5 and 6) with a pulse effect
    bool mEnableBlinkText = false;

    // keeps track of all of the array writers we're currently operating with
    QHash<QString, std::shared_ptr<XMLexport>> writers;

    TBackgroundResult mModuleWrite;
    TBackgroundResult mMapAutosave;
    bool mMapAutosaveResultPending = false;

    // Will be null/empty if is to use Mudlet's default/own presence
    QString mDiscordApplicationID;

    // Will be null/empty if they have not set their own invite
    QString mDiscordInviteURL;

    // If non-empty, Rich Presence will only be shown when logged into this
    // Discord username - useful if multiple people share a machine.
    QString mRequiredDiscordUserName;

    QString mMMCPChatName;
    QString mMMCPChatPrefix;
    quint16 mMMCPChatPort;
    bool mMMCPAutostartServer;
    bool mMMCPAllowPeekRequests;
    bool mMMCPPrefixEmotes;
    bool mMMCPAddChatMessageNewline;
    bool mMMCPAutoAcceptCalls;
    bool mMMCPShowSnoopInMainConsole;

    // Handles whether to treat 16M-Colour ANSI SGR codes which only use
    // semi-colons as separator have the initial Colour Space Id parameter
    // (true) or not (false):
    bool mSGRCodeHasColSpaceId = false;

    // Flag whether the Server can use ANSI OSC "P#RRGGBB\" to redefine the
    // 16 basic colors (and OSC "R\" to reset them).
    bool mServerMayRedefineColors = false;

    // Empty until a dictionary is chosen: getSpellDic() substitutes the
    // platform's starting one, so reading this member directly under-reports
    // what the profile is using. Private so that setSpellDic() can push the
    // change into the profile's spell checker:
    QString mSpellDic;
    // Hidden to prevent them being changed directly - setEnableSpellCheck() and
    // setUserDictionaryOptions() are what push a change into the profile's
    // spell checker:
    bool mEnableSpellCheck = true;
    bool mEnableUserDictionary = true;
    bool mUseSharedDictionary = false;

    // These hold values that are needed in the TMap class which are saved with
    // the profile - but which cannot be kept there as that class is not
    // necessarily instantiated when the profile is read.
    // Base color(s) for the player room in the mappers:
    // Mode selected:
    // 0 is closest to original style with adjustable outer diameter
    // 1 is Fixed red color ring with adjustable outer/inner diameter
    // 2 is fixed blue/yellow colors ring with adjustable outer/inner diameter
    // 3 is adjustable outer(primary)/inner(secondary) colors ring with adjustable outer/inner diameter
    quint8 mPlayerRoomStyle = 0;
    QColor mPlayerRoomOuterColor{Qt::red};
    QColor mPlayerRoomInnerColor{Qt::white};
    // Percentage of the room size (actually width) for the outer diameter of
    // the circular marking, integer percentage clamped in the preferences
    // between 200 and 50:
    quint8 mPlayerRoomOuterDiameterPercentage = 120;
    // Percentage of the outer size for the inner diameter of the circular
    // marking, integer percentage clamped in the preferences between 83 and 0.
    // NOT USED FOR "Original" style marking (the 0'th one):
    quint8 mPlayerRoomInnerDiameterPercentage = 70;
    // Whether the TTextEditor class should immediately report to debug output
    // any dodgy codepoints that it has problems with - if false it only reports
    // each codepoint the first time it encounters itL
    bool mDebugShowAllProblemCodepoints = false;

    // Now a per profile option this one represents the state of this profile:
    bool mCompactInputLine = false;

    QTimer purgeTimer;

    // How to display (most) incoming control characters in TConsoles:
    // ControlCharacterMode::AsIs (0x0) = as is, no replacement
    // ControlCharacterMode::Picture (0x1) = as Unicode "Control
    //   Pictures" - use Unicode codepoints in range U+2400 to U+2421
    // ControlCharacterMode::OEM (0x2) = as "OEM Font"
    //   characters (most often seen as a part of CP437
    //   encoding), see the corresponding Wikipedia page, e.g.
    //   EN: https://en.wikipedia.org/wiki/Code_page_437
    //   DE: https://de.wikipedia.org/wiki/Codepage_437
    //   RU: https://ru.wikipedia.org/wiki/CP437
    ControlCharacterMode mControlCharacter = ControlCharacterMode::AsIs;

    bool mLargeAreaExitArrows = false;
    // Never null, so the renderer can read it per room without a lookup
    const MapStyle* mpMapStyle = nullptr;
    bool mEditorShowBidi = true;
    // should focus should be on the main window with the caret enabled?
    bool mCaretEnabled = false;

    bool mDisablePasswordMasking = false;
    bool mPasswordEntryWanted = false;
    // Per ECHO hold: a second Esc, a first Esc or masked auto-login send, and
    // whether a first Esc has happened
    bool mPasswordEntrySuppressed = false;
    bool mPasswordEntryDismissed = false;
    bool mPasswordEntryDismissedOnce = false;
    // A line has gone to the game since the dismissal, so its next text ends it
    bool mPasswordEntryDismissalEnding = false;
    // Set around the recompute a WILL ECHO makes, see passwordEntryOpensWithThePrompt().
    bool mPasswordEntryOpensWithThePrompt = false;
    bool mPasswordEntryClosedByTheGame = false;

    // Set while setFocusOnHostActiveCommandLine() has a hand-off queued; caret mode coming on clears it to cancel that hand-off
    bool mFocusHandOffPending = false;

    QMargins mBorders;
    QMargins mUserBorders;
    QMargins mMxpBorders;
    // Unset till a frontend gives an area or a border first takes from it, so till then it is the grid
    std::optional<QSize> mMainAreaCells;
    std::optional<QSize> mMainAreaPixels;
    std::optional<TMainWindowInfo::Device> mGivenMainWindowDevice;
    // What scripts last had of mainWindowInfo(), against which a change is measured; unset till they start
    std::optional<TMainWindowInfo> mAnnouncedMainWindowInfo;
    QSet<QString> mAdaptiveLayoutOwners;
    // What a script's setMainWindowSize() asked for that the frontend answered, till it gives an area of its own accord
    // or a script asks for another
    std::optional<QSize> mAnsweredMainWindowRequest;
    // What a script's setMainWindowSize() last asked for, till the frontend answers it or nothing listens for it
    std::optional<QSize> mUnansweredMainWindowRequest;
    quint64 mMainWindowRequests = 0;

    // 0 to scmMaxCommandLineHistorySaveSize lines, for ALL command lines; 0 turns
    // saving the history off:
    int mCommandLineHistorySaveSize = 500;

    // Whether to display each item's ID number in the editor:
    bool mShowIDsInEditor = false;

    // Whether the editor offers its Folders view, which groups every item type by folder:
    bool mFolderViewInEditor = false;

    // Whether F3 search functionality is enabled
    bool mF3SearchEnabled = false;

    // Whether to force the MXP processor to be on, even if not negotiated with the
    // MUD Server
    bool mForceMXPProcessorOn = false;

    // Set when the mudlet singleton demands that we close - used to force an
    // attempt to save the profile and map - without asking:
    bool mForcedClose = false;

    struct CachedTileset
    {
        QImage image;
        QDateTime lastModified;
        QElapsedTimer lastChecked;
    };
    QHash<QString, CachedTileset> mLabelTilesetCache;
    QStringList mLabelTilesetOrder;

    // Only reach through profileIni(): setName() nulls this so the path
    // follows the name.
    QSettings* mpProfileIni = nullptr;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(Host::DiscordOptionFlags)

#endif // MUDLET_HOST_H

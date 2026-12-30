#ifndef MUDLET_LUAINTERPRETER_H
#define MUDLET_LUAINTERPRETER_H

/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2013-2016, 2018-2023, 2025 by Stephen Lyons             *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2016-2018 by Ian Adkins - ieadkins@gmail.com            *
 *   Copyright (C) 2017 by Chris Reid - WackyWormer@hotmail.com            *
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

#include "TMediaData.h"
#include "TTrigger.h"
#include "utils.h"

#include <QEvent>
#include <QFileSystemWatcher>
#include <QNetworkAccessManager>
#include <QNetworkCookieJar>
#include <QNetworkCookie>
#include <QNetworkReply>
#include <QPointer>
#include <QQueue>
#include <QThread>
#include <QTimer>
#ifdef QT_TEXTTOSPEECH_LIB
#include <QTextToSpeech>
#endif // QT_TEXTTOSPEECH_LIB

extern "C" {
#if defined(INCLUDE_VERSIONED_LUA_HEADERS)
#include <lua5.1/lauxlib.h>
#include <lua5.1/lua.h>
#include <lua5.1/lualib.h>
#else
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#endif
}

#include <functional>
#include <list>
#include <string>
#include <vector>
#include <memory>
#include <optional>
#include <utility>

class Host;
class TAction;
class TEvent;
class TLuaThread;
class TMapLabel;
class TMapLabelScript;


#define SERVEROUTPUT 1
#define USERCOMMAND 2
#define PROMPT 3
#define RAWDATA 4

using NamedMatchesRanges = QMap<QString, QPair<int, int>>;


class TLuaInterpreter : public QThread
{
    Q_OBJECT

    friend class TForkedProcess;
    friend class LuaInterface;
    // reads the kept capture storage's capacity, which nothing else exposes
    friend class CaptureGroupParkingTest;
    // checks a line really skipped looking for the handlers before it tests what follows
    friend class LazyGlobalsCacheTest;

public:
    Q_DISABLE_COPY(TLuaInterpreter)
    TLuaInterpreter(Host* pH, const QString& hostName, const int id);
    ~TLuaInterpreter();
    void setMSDPTable(QString& key, const QString& string_data);
    void parseJSON(QString& key, const QByteArray& utf8Data, const QString& protocol);
    void parseMSSP(const QString& string_data);
    void handleIreComposerEdit(const QByteArray& jsonData);
    void msdp2Lua(const char*);
    void initLuaGlobals();
    // A Lua C module linked into the program, which require() then finds under that name ahead of any on
    // disk, in every Lua state made afterwards. The last one given for a name is the one found; one with
    // no name or no function is refused.
    static void preloadModule(const QByteArray& name, lua_CFunction open);
    // Set by an app that draws a phone layout, which leaves out the interface of a package not declaring
    // mobile = [[yes]]; every profile reads it with getConfig("mobileLayout")
    static void setMobileLayout(bool mobile);
    static bool mobileLayout();
    // See THeadlessSession::prepareBuiltinLua()
    static void prepareBuiltinLua();
    void abortAllDownloads();
    void initIndenterGlobals();
    lua_State* getLuaGlobalState();

    bool call(const QString& function, const QString& mName, const bool muteDebugOutput = false, const bool aliasScript = false);
    std::pair<bool, bool> callReturnBool(const QString& function, const QString& mName);
    bool callMulti(const QString& function, const QString& mName);
    std::pair<bool, bool> callMultiReturnBool(const QString& function, const QString& mName);
    bool callConditionFunction(std::string& function, const QString& mName);
    bool call_luafunction(int functionRef, const QString& itemName = QString(), const bool aliasScript = false);
    void delete_luafunction(int& functionRef);
    void delete_luafunction(const QString& name);
    std::pair<bool, bool> callLuaFunctionReturnBool(int functionRef, const QString& itemName = QString());
    double condenseMapLoad();
    bool compile(const QString& code, QString& error, const QString& name, int lastScriptLine = 0);
    bool compileFunctionBody(const QString& functionName, const QString& script, QString& error, const QString& name);
    static QString pointSyntaxErrorAtScript(const QString& luaError, int lastScriptLine);
    static QString compileErrorAsPlainText(const QString& error);
    void setAtcpTable(const QString&, const QString&);
    void signalMXPEvent(const QString& type, const QMap<QString, QString>& attrs, const QStringList& actions, const QString& caption = QString());
    void setGMCPTable(QString&, const QString&);
    void setGMCPTable(QString& key, const QByteArray& utf8Data);
    void setMSSPTable(const QString&);
    void setChannel102Table(int& var, int& arg);
    bool compileAndExecuteScript(const QString&);
    QString formatLuaCode(const QString&);
    void loadGlobal();
    QString getLuaString(const QString& stringName);
    struct ExitWeightFilterResult
    {
        bool blocked = false;
        std::optional<int> weightOverride;
    };

    ExitWeightFilterResult applyExitWeightFilter(int roomId, const QString& exitCommand);
    bool hasExitWeightFilter() const;
    int check_for_mappingscript();
    int check_for_custom_speedwalk();
    void set_lua_integer(const QString& varName, int varValue);
    void set_lua_string(const QString& varName, const QString& varValue);
    void setLineGlobal(const QString& line);
    void flushDeferredGlobals();
    void setLazyCaptureGlobals(const bool);
    bool lazyCaptureGlobals() const { return mLazyCaptureGlobals; }
    void set_lua_table(const QString& tableName, QStringList& variableList);
    void setCaptureGroups(const std::list<std::string>&, const std::list<int>&);
    void setCaptureGroups(const TCaptureGroups&, const std::vector<int>&);
    // After setCaptureGroups(), for captures whose text on screen is no longer as long as what matched
    void setCaptureGroupLengths(std::vector<int>&& lengths) { mCaptureGroupLengthList = std::move(lengths); }
    int captureGroupLength(std::size_t index) const;
    void setCaptureNameGroups(const NameGroupMatches&, const NamedMatchesRanges&);
    void setMultiCaptureGroups(const TMultiCaptureGroups&);
    void adjustCaptureGroups(int x, int a);
    void adjustCaptureGroupsForReplace(int x, int replacedLength, const QString& replacement);
    void clearCaptureGroups();
    bool buildingCaptureTables();
    int pushNestedDispatchState(const bool parkCommand);
    void popNestedDispatchState(const int depth);
    // While an alias pass runs, for settleCommandAfterAliasPass(): the "command"
    // the pass ends with unless a script changes it, and the value the last
    // restore put back
    struct PassCommandState
    {
        int passCommandRef = LUA_NOREF;
        int restoredCommandRef = LUA_NOREF;
    };
    void setExpandedCommand(const QString&);
    void settleCommandAfterAliasPass();
    // expandAlias() gives "command" back only to an alias script, so every way into
    // a script says whether it is one. Every way into Lua goes through one, as
    // lazyGlobalsUsable() relies on hearing of each script that runs.
    class ScriptCallerScope
    {
    public:
        ScriptCallerScope(TLuaInterpreter& lua, const bool aliasScript)
        : ScriptCallerScope(&lua, aliasScript)
        {
        }
        // For a caller that can be working on a Lua state with no interpreter
        ScriptCallerScope(TLuaInterpreter* lua, const bool aliasScript)
        : mpLua(lua)
        , mWasAliasScript(lua && std::exchange(lua->mRunningAliasScript, aliasScript))
        , mWasLevelsBelowScript(lua ? std::exchange(lua->mLevelsBelowScript, stackLevels(lua->pGlobalLua)) : 0)
        {
            if (mpLua) {
                ++mpLua->mScriptCallDepth;
                mpLua->mGlobalsHandlersVerified = false;
                if (std::exchange(mpLua->mGlobalsHandlersTrusted, false)) {
                    mpLua->lazyGlobalsUsable(mpLua->pGlobalLua);
                }
            }
        }
        ~ScriptCallerScope()
        {
            if (mpLua) {
                mpLua->mRunningAliasScript = mWasAliasScript;
                mpLua->mLevelsBelowScript = mWasLevelsBelowScript;
                --mpLua->mScriptCallDepth;
            }
        }
        ScriptCallerScope(const ScriptCallerScope&) = delete;
        ScriptCallerScope& operator=(const ScriptCallerScope&) = delete;

    private:
        TLuaInterpreter* mpLua;
        const bool mWasAliasScript;
        const int mWasLevelsBelowScript;
    };
    // How many of L's innermost stack levels are the script Mudlet last called into, below which is the C++ that ran
    // it, such as raiseEvent() running another package's handler; all of a coroutine's
    int levelsOfRunningScript(lua_State* L) const;
    bool callEventHandler(const QString& function, const TEvent& pE);
    bool callCmdLineAction(const int func, QString);
    bool callAnonymousFunction(const int func, QString name);
    bool callLabelCallbackEvent(const int func, const QEvent* qE = nullptr);
    static QString dirToString(lua_State*, int);
    static int dirToNumber(lua_State*, int);
    void updateAnsi16ColorsInTable();
    void updateExtendedAnsiColorsInTable();
    int createHttpResponseTable(QNetworkReply*);
    void createHttpHeadersTable(lua_State*, QNetworkReply*);
    void createCookiesTable(lua_State*, QNetworkReply*);


    QPair<int, QString> startTempTimer(double timeout, const QString& function, const bool repeating = false);
    int startTempAlias(const QString&, const QString&);
    std::pair<int, QString> startTempKey(int&, int&, const QString&);
    int startTempTrigger(const QString& regex, const QString& function, int expiryCount = -1);
    int startTempBeginOfLineTrigger(const QString&, const QString&, int expiryCount = -1);
    int startTempExactMatchTrigger(const QString&, const QString&, int expiryCount = -1);
    int startTempLineTrigger(int, int, const QString&, int expiryCount = -1);
    int startTempRegexTrigger(const QString&, const QString&, int expiryCount = -1);
    int startTempColorTrigger(int, int, const QString&, int expiryCount = -1);
    int startTempPromptTrigger(const QString& function, int expiryCount = -1);
    std::pair<int, QString> startPermRegexTrigger(const QString& name, const QString& parent, QStringList& patterns, const QString& function);
    std::pair<int, QString> startPermSubstringTrigger(const QString& name, const QString& parent, const QStringList& patterns, const QString& function);
    std::pair<int, QString> startPermExactMatchTrigger(const QString& name, const QString& parent, const QStringList& patterns, const QString& function);
    std::pair<int, QString> startPermBeginOfLineStringTrigger(const QString& name, const QString& parent, QStringList& patterns, const QString& function);
    std::pair<int, QString> startPermPromptTrigger(const QString& name, const QString& parent, const QString& function);
    std::pair<int, QString> startPermTimer(const QString& name, const QString& parent, double timeout, const QString& function);
    std::pair<int, QString> createPermScript(const QString& name, const QString& parent, const QString& luaCode);
    std::pair<int, QString> setScriptCode(const QString& name, const QString& luaCode, const int pos);
    std::pair<int, QString> startPermAlias(const QString& name, const QString& parent, const QString& regex, const QString& function);
    std::pair<int, QString> startPermKey(QString&, QString&, int&, int&, QString&);

    static int getCustomLines(lua_State*);
    static int getCustomLines1(lua_State*);
    static int addCustomLine(lua_State*);
    static int removeCustomLine(lua_State*);
    static int noop(lua_State*);
    static int sendMSDP(lua_State*);
    static int auditAreas(lua_State*);
    static int getAreaExits(lua_State*);
    static int getAreaGraph(lua_State*);
    static int setAreaParent(lua_State*);
    static int getAreaParent(lua_State*);
    static int getAreaChildren(lua_State*);
    static int getAreaExploration(lua_State*);
    static int getAreaConnections(lua_State*);
    static int setMergeTables(lua_State*);
    static int addSupportedTelnetOption(lua_State*);
    //****ai snippet
    static int setCustomEscapeDelimiters(lua_State* L);
    static int clearCustomEscapeDelimiters(lua_State* L);
    //end of ai snippet
    static int setDoor(lua_State*);
    static int getDoors(lua_State*);
    static int setExitWeight(lua_State*);
    static int setExitWeightFilter(lua_State*);
    static int getExitWeights(lua_State*);
    static int uninstallPackage(lua_State*);
    static int setMapZoom(lua_State*);
    static int getMapZoom(lua_State*);
    static int createMapImageLabel(lua_State*);
    static int setMapLabelClickCallback(lua_State*);
    static int setMapLabelDoubleClickCallback(lua_State*);
    static int setMapLabelOnEnter(lua_State*);
    static int setMapLabelOnLeave(lua_State*);
    static int setMapLabelToolTip(lua_State*);
    static int setMapLabelCursor(lua_State*);
    static int setMapLabelMenu(lua_State*);
    static int setMapLabelHoverImage(lua_State*);
    static int setMapLabelName(lua_State*);
    static int getMapLabelId(lua_State*);
    static int installPackage(lua_State*);
    static int installModule(lua_State*);
    static int uninstallModule(lua_State*);
    static int getModulePath(lua_State*);
    static int reloadModule(lua_State*);
    static int enableModuleSync(lua_State*);
    static int disableModuleSync(lua_State*);
    static int getModuleSync(lua_State*);
    static int getPackages(lua_State*);
    static int getModules(lua_State*);
    static int getPackageInfo(lua_State*);
    static int getModuleInfo(lua_State*);
    static int setPackageInfo(lua_State*);
    static int setModuleInfo(lua_State*);
    static int lockExit(lua_State*);
    static int lockSpecialExit(lua_State*);
    static int hasExitLock(lua_State*);
    static int hasSpecialExitLock(lua_State*);
    static int getMapLabels(lua_State*);
    static int getMapLabel(lua_State*);
    static int highlightRoom(lua_State*);
    static int unHighlightRoom(lua_State*);
    static int createMapLabel(lua_State*);
    static int deleteMapLabel(lua_State*);
    static int getRooms(lua_State*);
    static int connectToServer(lua_State*);
    static int mmcpChatTo(lua_State*);
    static int mmcpChatAll(lua_State*);
    static int mmcpAllowSnoop(lua_State*);
    static int mmcpAccept(lua_State*);
    static int mmcpCall(lua_State*);
    static int mmcpDeny(lua_State*);
    static int mmcpDoNotDisturb(lua_State*);
    static int mmcpEmoteAll(lua_State*);
    static int mmcpGetClientFlags(lua_State* L);
    static int mmcpChatGroup(lua_State*);
    static int mmcpIgnore(lua_State*);
    static int mmcpDisplayClientList(lua_State*);
    static int mmcpChatName(lua_State*);
    static int mmcpPing(lua_State*);
    static int mmcpPeekConnections(lua_State*);
    static int mmcpPrivate(lua_State*);
    static int mmcpRequestConnections(lua_State*);
    static int mmcpServe(lua_State*);
    static int mmcpSetGroup(lua_State*);
    static int mmcpSendSideChannel(lua_State* L);
    static int mmcpSnoop(lua_State*);
    static int mmcpStartServer(lua_State*);
    static int mmcpStopServer(lua_State*);
    static int mmcpDisconnect(lua_State*);
    static int mmcpGetClientList(lua_State*);
    static int sendIrc(lua_State*);
    static int openIRC(lua_State*);
    static int getIrcNick(lua_State*);
    static int getIrcServer(lua_State*);
    static int getIrcChannels(lua_State*);
    static int getIrcConnectedHost(lua_State*);
    static int setIrcNick(lua_State*);
    static int setIrcServer(lua_State*);
    static int setIrcChannels(lua_State*);
    static int restartIrc(lua_State*);
    // Speech-to-text (STT) functions
    static int sttInit(lua_State*);
    static int sttStart(lua_State*);
    static int sttStop(lua_State*);
    static int sttCancel(lua_State*);
    static int sttToggle(lua_State*);
    static int sttIsListening(lua_State*);
    static int sttIsAvailable(lua_State*);
    static int sttIsInitialized(lua_State*);
    static int sttGetInfo(lua_State*);
    static int sttGetModelPath(lua_State*);
    static int sttGetLibraryPath(lua_State*);
    static int sttListModels(lua_State*);
    static int sttClose(lua_State*);
    static int sttGetPlatformKey(lua_State*);
    static int sttReloadLibrary(lua_State*);
    static int sttUnloadLibrary(lua_State*);
    static int sttSetSilenceTimeout(lua_State*);
    static int sttSetSensitivity(lua_State*);
    static int sttSetVocabulary(lua_State*);
    // Addon toolbar/menu functions
    static int addCommand(lua_State*);
    static int removeCommand(lua_State*);
    static int enableCommand(lua_State*);
    static int disableCommand(lua_State*);
    static int setCommandChecked(lua_State*);
    static int setCommandPinned(lua_State*);
    static int setCommandIcon(lua_State*);
    static int setCommandTooltip(lua_State*);
    static int setCommandPulse(lua_State*);
    static int showUnzipProgress(lua_State*);
    static int setAdaptiveLayout(lua_State*);
    static int setAppStyleSheet(lua_State*);
    static int setProfileStyleSheet(lua_State*);
    static int setMainWindowSize(lua_State*);
    static int registerAnonymousEventHandler(lua_State*);
    static int setRoomChar(lua_State*);
    static int getRoomChar(lua_State*);
    static int setRoomCharColor(lua_State*);
    static int unsetRoomCharColor(lua_State*);
    static int getRoomCharColor(lua_State*);
    static int setRoomBorderColor(lua_State*);
    static int getRoomBorderColor(lua_State*);
    static int clearRoomBorderColor(lua_State*);
    static int setRoomBorderThickness(lua_State*);
    static int getRoomBorderThickness(lua_State*);
    static int clearRoomBorderThickness(lua_State*);
    static int deleteArea(lua_State*);
    static int deleteRoom(lua_State*);
    static int getRoomAreaName(lua_State*);
    static int addAreaName(lua_State*);
    static int getRoomIDbyHash(lua_State*);
    static int getRoomHashByID(lua_State*);
    static int setRoomIDbyHash(lua_State*);
    static int sendSocket(lua_State*);
    static int openUrl(lua_State*);
    static int connectFromGameLink(lua_State*);
    static int getRoomsByPosition(lua_State*);
    static int getRoomsByPosition1(lua_State*);
    static int getRoomEnv(lua_State*);
    static int downloadFile(lua_State*);
    static int setRoomUserData(lua_State*);
    static int getRoomUserData(lua_State*);
    static int searchRoomUserData(lua_State*);
    static int clearRoomUserData(lua_State*);
    static int clearRoomUserDataItem(lua_State*);
    static int addSpecialExit(lua_State*);
    static int removeSpecialExit(lua_State*);
    static int getSpecialExits(lua_State*);
    static int getSpecialExitsSwap(lua_State*);
    static int appendCmdLine(lua_State*);
    static int getCmdLine(lua_State*);
    static int selectCmdLineText(lua_State*);
    static int addCmdLineSuggestion(lua_State*);
    static int removeCmdLineSuggestion(lua_State*);
    static int clearCmdLineSuggestions(lua_State*);
    static int addCmdLineBlacklist(lua_State*);
    static int removeCmdLineBlacklist(lua_State*);
    static int clearCmdLineBlacklist(lua_State*);
    static int clearSpecialExits(lua_State*);
    static int setGridMode(lua_State*);
    static int getGridMode(lua_State*);
    static int getCustomEnvColorTable(lua_State*);
    static int getMapEnvColor(lua_State*);
    static int setRoomName(lua_State*);
    static int getRoomName(lua_State*);
    static int setRoomEnv(lua_State*);
    static int setCustomEnvColor(lua_State*);
    static int unsetCustomEnvColor(lua_State*);
    static int roomLocked(lua_State*);
    static int setAreaName(lua_State*);
    static int setAreaGraphPosition(lua_State*);
    static int getRoomCoordinates(lua_State*);
    static int setRoomCoordinates(lua_State*);
    static int roomExists(lua_State*);
    static int addRoom(lua_State*);
    static int setExit(lua_State*);
    static int createRoomID(lua_State*);
    static int setRoomArea(lua_State*);
    static int resetRoomArea(lua_State*);
    static int resetAreaGraphLayout(lua_State*);
    static int getRoomArea(lua_State*);
    static int denyCurrentSend(lua_State*);
    static int tempBeginOfLineTrigger(lua_State*);
    static int tempExactMatchTrigger(lua_State*);
#if defined(INCLUDE_3DMAPPER)
    static int shiftMapPerspective(lua_State*);
    static int setMapPerspective(lua_State*);
#endif
    static int centerview(lua_State*);
    static int createMapView(lua_State*);
    static int closeMapView(lua_State*);
    static int closeAllMapViews(lua_State*);
    static int getMapViewIds(lua_State*);
    static int getMapViewInfo(lua_State*);
    static int getAreaTable(lua_State*);
    static int getAreaTableSwap(lua_State*);
    static int getPath(lua_State*);
    static int getAreaRooms(lua_State*);
    static int getAreaRooms1(lua_State*);
    static int clearCmdLine(lua_State*);
    static int printCmdLine(lua_State*);
    static int searchRoom(lua_State*);
    static int resetProfile(lua_State*);
    static int createMapper(lua_State*);
    static int createCommandLine(lua_State*);
    static int sendTelnetChannel102(lua_State*);
    static int isPrompt(lua_State*);
    static int feedTriggers(lua_State*);
    static int feedTelnet(lua_State*);
    static int Wait(lua_State*);
    static int expandAlias(lua_State*);
    static int sendCmdLine(lua_State*);
    static int sendRaw(lua_State*);
    static int echo(lua_State*);
    static int selectString(lua_State*); // Was select but I think it clashes with the Lua command with that name
    static int getMainConsoleWidth(lua_State*);
    static int selectSection(lua_State*);
    static int getSelection(lua_State*);
    static int replace(lua_State*);
    static int deselect(lua_State*);
    static int getRoomExits(lua_State*);
    static int lockRoom(lua_State*);
    static int hasFocus(lua_State*);
    static int setFgColor(lua_State*);
    static int setBgColor(lua_State*);
    static int tempTimer(lua_State*);
    static int closeMudlet(lua_State*);
    static int loadWindowLayout(lua_State*);
    static int saveWindowLayout(lua_State*);
    static int saveProfile(lua_State*);
    static int setFont(lua_State*);
    static int getFont(lua_State*);
    static int setFontSize(lua_State*);
    static int setMiniConsoleFontSize(lua_State*);
    static int getFontSize(lua_State*);
    static int openUserWindow(lua_State*);
    static int setUserWindowTitle(lua_State*);
    static int getUserWindowTitle(lua_State*);
    static int echoUserWindow(lua_State*);
    static int clearUserWindow(lua_State*);
    static int enableTimer(lua_State*);
    static int disableTimer(lua_State*);
    static int killTimer(lua_State*);
    static int remainingTime(lua_State*);
    static int moveCursor(lua_State*);
    static int insertHTML(lua_State*);
    static int insertText(lua_State*);
    static int getLines(lua_State*);
    static int enableTrigger(lua_State*);
    static int disableTrigger(lua_State*);
    static int tempTrigger(lua_State*);
    static int tempRegexTrigger(lua_State*);
    static int tempButtonToolbar(lua_State*);
    static int setButtonStyleSheet(lua_State*);
    static int tempButton(lua_State*);
    static int tempComplexRegexTrigger(lua_State*);
    static int killTrigger(lua_State*);
    static int getLineCount(lua_State*);
    static int getLineNumber(lua_State*);
    static int silenceLine(lua_State*);
    static int getLineSilencing(lua_State*);
    static int silenceText(lua_State*);
    static int getColumnNumber(lua_State*);
    static int selectCaptureGroup(lua_State*);
    static int tempLineTrigger(lua_State*);
    static int raiseEvent(lua_State*);
    static int waitForEvent(lua_State*);
    static int pumpEvents(lua_State*);
    static int rearmLazyGlobals(lua_State*);
    static int deleteLine(lua_State*);
    static int copy(lua_State*);
    static int cut(lua_State*);
    static int paste(lua_State*);
    static int pasteWindow(lua_State*);
    static int setRoomWeight(lua_State*);
    static int getRoomWeight(lua_State*);
    static int setRoomHidden(lua_State*);
    static int getRoomHidden(lua_State*);
    static int getHiddenRooms(lua_State*);
    static int gotoRoom(lua_State*);
    static int permKey(lua_State*);
    static int tempKey(lua_State*);
    static int enableKey(lua_State*);
    static int disableKey(lua_State*);
    static int killKey(lua_State*);
    static int debug(lua_State*);
    static int errorc(lua_State*);
    static int showHandlerError(lua_State*);
    static int setWindowWrap(lua_State*);
    static int getWindowWrap(lua_State*);
    static int setWindowWrapIndent(lua_State*);
    static int setWindowWrapHangingIndent(lua_State*);
    static int resetFormat(lua_State*);
    static int moveCursorEnd(lua_State*);
    static int getLastLineNumber(lua_State*);
    static int getNetworkLatency(lua_State*);
    static int appendBuffer(lua_State*);
    static int createBuffer(lua_State*);
    static int raiseWindow(lua_State*);
    static int lowerWindow(lua_State*);
    static int showWindow(lua_State*);
    static int hideWindow(lua_State*);
    static int closeUserWindow(lua_State*);
    static int resizeWindow(lua_State*);
    static int createStopWatch(lua_State*);
    static int stopStopWatch(lua_State*);
    static int getStopWatchTime(lua_State*);
    static int startStopWatch(lua_State*);
    static int resetStopWatch(lua_State*);
    static int adjustStopWatch(lua_State*);
    static int deleteStopWatch(lua_State*);
    static int setStopWatchPersistence(lua_State*);
    static int getStopWatches(lua_State*);
    static int setStopWatchName(lua_State*);
    static int getStopWatchBrokenDownTime(lua_State*);
    static int createMiniConsole(lua_State*);
    static int createScrollBox(lua_State*);
    static int createLabel(lua_State*);
    static int createLabelMainWindow(lua_State*, const char* labelName);
    static int createLabelUserWindow(lua_State*, const char* windowName, const char* labelName);
    static int deleteLabel(lua_State*);
    static int deleteMiniConsole(lua_State*);
    static int deleteCommandLine(lua_State*);
    static int createTextEdit(lua_State*);
    static int deleteTextEdit(lua_State*);
    static int getTextEditText(lua_State*);
    static int setTextEditText(lua_State*);
    static int clearTextEdit(lua_State*);
    static int setTextEditReadOnly(lua_State*);
    static int setTextEditPlaceholder(lua_State*);
    static int setTextEditStyleSheet(lua_State*);
    static int setTextEditFont(lua_State*);
    static int setTextEditFontSize(lua_State*);
    static int setTextEditTabMovesFocus(lua_State*);
    static int deleteScrollBox(lua_State*);
    static int setLabelToolTip(lua_State*);
    static int getLabelToolTip(lua_State*);
    static int setLabelAccessibleName(lua_State*);
    static int getLabelAccessibleName(lua_State*);
    static int setLabelAccessibleRole(lua_State*);
    static int getLabelAccessibleRole(lua_State*);
    static int setLabelLiveRegion(lua_State*);
    static int getLabelLiveRegion(lua_State*);
    static int setLabelAccessibleValue(lua_State*);
    static int getLabelAccessibleValue(lua_State*);
    static int clearLabelAccessibleValue(lua_State*);
    static int setLabelCursor(lua_State*);
    static int setLabelCustomCursor(lua_State*);
    static int moveWindow(lua_State*);
    static int setWindow(lua_State*);
    static int openMapWidget(lua_State*);
    static int closeMapWidget(lua_State*);
    static int getMapWidgetGeometry(lua_State*);
    static int setTextFormat(lua_State*);
    static int setBackgroundImage(lua_State*);
    static int resetBackgroundImage(lua_State*);
    static int setBackgroundColor(lua_State*);
    static int setCommandBackgroundColor(lua_State*);
    static int setCommandForegroundColor(lua_State*);
    static int setLabelClickCallback(lua_State*);
    static int setMovie(lua_State*);
    static int startMovie(lua_State*);
    static int setMovieSpeed(lua_State*);
    static int scaleMovie(lua_State*);
    static int setMovieFrame(lua_State*);
    static int pauseMovie(lua_State*);
    static int setCmdLineAction(lua_State*);
    static int resetCmdLineAction(lua_State*);
    static int setCmdLineStyleSheet(lua_State*);
    static int getCmdLineStyleSheet(lua_State*);
    static int setMainCommandLineGeometry(lua_State*);
    static int resetMainCommandLineGeometry(lua_State*);
    static int getMainCommandLineGeometry(lua_State*);
    static int setCmdLinePlaceholder(lua_State*);
    static int resetCmdLinePlaceholder(lua_State*);
    static int getCmdLinePlaceholder(lua_State*);
    static int getImageSize(lua_State*);
    static int setLabelDoubleClickCallback(lua_State*);
    static int setLabelReleaseCallback(lua_State*);
    static int setLabelMoveCallback(lua_State*);
    static int setLabelWheelCallback(lua_State*);
    static int setLabelOnEnter(lua_State*);
    static int setLabelOnLeave(lua_State*);
    static int getMainWindowInfo(lua_State*);
    static int getMainWindowSize(lua_State*);
    static int getUserWindowSize(lua_State*);
    static int getWindowGeometry(lua_State*);
    static int windowVisible(lua_State*);
    static int getLabelText(lua_State*);
    static int getMousePosition(lua_State*);
    static int setProfileIcon(lua_State*);
    static int resetProfileIcon(lua_State*);
    static int getCurrentLine(lua_State*);
    static int selectCurrentLine(lua_State*);
    static int spawn(lua_State*);
    static int getButtonState(lua_State*);
    static int setButtonState(lua_State*);
    static int showToolBar(lua_State*);
    static int hideToolBar(lua_State*);
    static int loadReplay(lua_State*);
    static int loadRawFile(lua_State*);
    static int setBold(lua_State*);
    static int setItalics(lua_State*);
    static int setReverse(lua_State*);
    static int setOverline(lua_State*);
    static int setStrikeOut(lua_State*);
    static int setUnderline(lua_State*);
    static int disconnect(lua_State*);
    static int reconnect(lua_State*);
    static int getMudletHomeDir(lua_State*);
    static int setTriggerStayOpen(lua_State*);
    static int wrapLine(lua_State*);
    static int getFgColor(lua_State*);
    static int getBgColor(lua_State*);
    static int tempColorTrigger(lua_State*);
    static int isAnsiFgColor(lua_State*);
    static int isAnsiBgColor(lua_State*);
    static int receiveMSP(lua_State*);
    static int loadMusicFile(lua_State*);
    static int loadSoundFile(lua_State*);
    static int loadVideoFile(lua_State*);
    static int playMusicFile(lua_State*);
    static int playSoundFile(lua_State*);
    static int playVideoFile(lua_State*);
    static int getPlayingMusic(lua_State*);
    static int getPlayingSounds(lua_State*);
    static int getPlayingVideos(lua_State*);
    static int getPausedSounds(lua_State*);
    static int getPausedMusic(lua_State*);
    static int getPausedVideos(lua_State*);
    static int stopMusic(lua_State*);
    static int stopSounds(lua_State*);
    static int stopVideos(lua_State*);
    static int pauseSounds(lua_State*);
    static int pauseMusic(lua_State*);
    static int pauseVideos(lua_State*);
    static int updateSounds(lua_State*);
    static int updateMusic(lua_State*);
    static int setMediaListener(lua_State*);
    static int getMediaListener(lua_State*);
    static int purgeMediaCache(lua_State*);
    static int setBorderSizes(lua_State*);
    static int setBorderTop(lua_State*);
    static int setBorderBottom(lua_State*);
    static int setBorderLeft(lua_State*);
    static int setBorderRight(lua_State*);
    static int setBorderColor(lua_State*);
    static int getBorderTop(lua_State*);
    static int getBorderBottom(lua_State*);
    static int getBorderLeft(lua_State*);
    static int getBorderRight(lua_State*);
    static int getBorderSizes(lua_State*);
    static int getBorderColor(lua_State*);
    static int getConsoleBufferSize(lua_State*);
    static int setConsoleBufferSize(lua_State*);
    static int enableScrollBar(lua_State*);
    static int getScrollBarVisible(lua_State*);
    static int disableScrollBar(lua_State*);
    static int disableHorizontalScrollBar(lua_State*);
    static int enableHorizontalScrollBar(lua_State*);
    static int enableScrolling(lua_State*);
    static int disableScrolling(lua_State*);
    static int scrollingActive(lua_State*);
    static int enableCommandLine(lua_State*);
    static int disableCommandLine(lua_State*);
    static int enableClickthrough(lua_State*);
    static int disableClickthrough(lua_State*);
    static int setLabelStyleSheet(lua_State*);
    static int setSvgTint(lua_State*);
    static int resetSvgTint(lua_State*);
    static int setSvgRotation(lua_State*);
    static int resetSvgRotation(lua_State*);
    static int setSvgShear(lua_State*);
    static int resetSvgShear(lua_State*);
    static int resetSvgTransform(lua_State*);
    static int setLabelCanvas(lua_State*);
    static int blitLabelTile(lua_State*);
    static int setLabelCanvasView(lua_State*);
    static int getLabelCanvasCoord(lua_State*);
    static int saveLabelCanvas(lua_State*);
    static int setLinkStyle(lua_State*);
    static int resetLinkStyle(lua_State*);
    static int clearVisitedLinks(lua_State*);
    static int startLogging(lua_State*);
    static int appendLog(lua_State*);
    static int calcFontWidth(int size);
    static int calcFontHeight(int size);
    static int calcFontSize(lua_State*);
    static int permRegexTrigger(lua_State*);
    static int permSubstringTrigger(lua_State*);
    static int permExactMatchTrigger(lua_State*);
    static int permTimer(lua_State*);
    static int permScript(lua_State*);
    static int getScript(lua_State*);
    static int setScript(lua_State*);
    static int enableScript(lua_State*);
    static int disableScript(lua_State*);
    static int permAlias(lua_State*);
    static int exists(lua_State*);
    static int isActive(lua_State*);
    static int isAncestorsActive(lua_State*);
    static int ancestors(lua_State*);
    static int tempAlias(lua_State*);
    static int enableAlias(lua_State*);
    static int disableAlias(lua_State*);
    static int killAlias(lua_State*);
    static int permBeginOfLineStringTrigger(lua_State*);
    static int setUserWindowStyleSheet(lua_State*);
    static int getUserWindowStyleSheet(lua_State*);
    static int getTime(lua_State*);
    static int getEpoch(lua_State*);
    static int invokeFileDialog(lua_State*);
    static int getTimestamp(lua_State*);
    static int setLink(lua_State*);
    static int echoLink(lua_State*);
    static int insertLink(lua_State*);
    static int echoPopup(lua_State*);
    static int insertPopup(lua_State*);
    static int setPopup(lua_State*);
    static int sendATCP(lua_State*);
    static int sendGMCP(lua_State*);
    static int saveMap(lua_State*);
    static int loadMap(lua_State*);
    static int setExitStub(lua_State*);
    static int connectExitStub(lua_State*);
    static int getExitStubs(lua_State*);
    static int getExitStubs1(lua_State*);
    static int getExitStubsNames(lua_State*);
    static int getModulePriority(lua_State*);
    static int setModulePriority(lua_State*);
    static int updateMap(lua_State*);
    static int addMapEvent(lua_State*);
    static int removeMapEvent(lua_State*);
    static int getMapEvents(lua_State*);
    static int getMapEnvironmentKit(lua_State*);
    static int getMapEnvironmentKits(lua_State*);
    static int setMapEnvironmentKit(lua_State*);
    static int addMapMenu(lua_State*);
    static int removeMapMenu(lua_State*);
    static int getMapMenus(lua_State*);
    static int getMapMenuPriority(lua_State*);
    static int setMapMenuPriority(lua_State*);
    static int hideMapMenuItem(lua_State*);
    static int showMapMenuItem(lua_State*);
    static int getHiddenMapMenuItems(lua_State*);
    static int getMudletVersion(lua_State*);
    static int openWebPage(lua_State*);
    static int getAllRoomEntrances(lua_State*);
    static int getRoomUserDataKeys(lua_State*);
    static int getAllRoomUserData(lua_State*);
    static int searchAreaUserData(lua_State*);
    static int getMapUserData(lua_State*);
    static int getAreaUserData(lua_State*);
    static int setMapUserData(lua_State*);
    static int setAreaUserData(lua_State*);
    static int getAllAreaUserData(lua_State*);
    static int getAllMapUserData(lua_State*);
    static int clearAreaUserData(lua_State*);
    static int clearAreaUserDataItem(lua_State*);
    static int clearMapUserData(lua_State*);
    static int clearMapUserDataItem(lua_State*);
    static int setDefaultAreaVisible(lua_State*);
    static int getProfileName(lua_State*);
    static int getCommandSeparator(lua_State*);
    static int raiseGlobalEvent(lua_State*);
    static int setServerEncoding(lua_State*);
    static int getServerEncoding(lua_State*);
    static int getServerEncodingsList(lua_State*);
    static int alert(lua_State*);
    // See THeadlessSession::setScriptSpeech()
    static void setScriptSpeech(std::function<bool(const QString&)> speak);
    // Application-wide: while set, ttsSpeak(), ttsQueue(), announce() and live-region labels say nothing and incoming text is not read out
    static void setSpeechSilenced(bool silenced);
    static bool speechSilenced();
#ifdef QT_TEXTTOSPEECH_LIB
    static int ttsSpeak(lua_State*);
    static int ttsSkip(lua_State*);
    static int ttsSetRate(lua_State*);
    static int ttsSetPitch(lua_State*);
    static int ttsSetVolume(lua_State*);
    static int ttsGetRate(lua_State*);
    static int ttsGetPitch(lua_State*);
    static int ttsGetVolume(lua_State*);
    static int ttsSetVoiceByName(lua_State*);
    static int ttsSetVoiceByIndex(lua_State*);
    static int ttsGetCurrentVoice(lua_State*);
    static int ttsGetVoices(lua_State*);
    static int ttsQueue(lua_State*);
    static int ttsGetQueue(lua_State*);
    static int ttsPause(lua_State*);
    static int ttsResume(lua_State*);
    static int ttsClearQueue(lua_State*);
    static int ttsGetCurrentLine(lua_State*);
    static int ttsGetState(lua_State*);
    static void ttsBuild();
    static void ttsStateChanged(QTextToSpeech::State state);
    // Set, it answers whether the engine is still starting, in place of asking Android's engine
    static std::optional<bool>& speechEngineStartingForTesting();
#endif // QT_TEXTTOSPEECH_LIB
    static int tempPromptTrigger(lua_State*);
    static int permPromptTrigger(lua_State*);
    static int getColumnCount(lua_State*);
    static int getRowCount(lua_State*);
    static int getOS(lua_State*);
    static int getProcessID(lua_State*);
    static int getClipboardText(lua_State*);
    static int setClipboardText(lua_State*);
    static int getAvailableFonts(lua_State*);
    static int tempAnsiColorTrigger(lua_State*);
    static int setDiscordApplicationID(lua_State*);
    static int setDiscordGameUrl(lua_State*);
    static int usingMudletsDiscordID(lua_State*);
    static int setDiscordState(lua_State*);
    static int setDiscordDetail(lua_State*);
    static int setDiscordLargeIcon(lua_State*);
    static int setDiscordLargeIconText(lua_State*);
    static int setDiscordSmallIcon(lua_State*);
    static int setDiscordSmallIconText(lua_State*);
    static int setDiscordElapsedStartTime(lua_State*);
    static int setDiscordRemainingEndTime(lua_State*);
    static int setDiscordParty(lua_State*);
    static int getDiscordState(lua_State*);
    static int getDiscordDetail(lua_State*);
    static int getDiscordLargeIcon(lua_State*);
    static int getDiscordLargeIconText(lua_State*);
    static int getDiscordSmallIcon(lua_State*);
    static int getDiscordSmallIconText(lua_State*);
    static int getDiscordTimeStamps(lua_State*);
    static int getDiscordParty(lua_State*);
    static int setDiscordGame(lua_State*);
    static int resetDiscordData(lua_State*);
    static int getPlayerRoom(lua_State*);
    static int getMapSelection(lua_State*);
    static int getMapMousePosition(lua_State*);
    static int addWordToDictionary(lua_State*);
    static int removeWordFromDictionary(lua_State*);
    static int spellCheckWord(lua_State*);
    static int spellSuggestWord(lua_State*);
    static int getDictionaryWordList(lua_State*);
    static int getTextFormat(lua_State*);
    static int getCharacterName(lua_State*);
    static int getProfileInformation(lua_State*);
    static int setProfileInformation(lua_State*);
    static int clearProfileInformation(lua_State*);
    static int getWindowsCodepage(lua_State*);
    static int getHTTP(lua_State*);
    static int customHTTP(lua_State*);
    static int putHTTP(lua_State*);
    static int postHTTP(lua_State*);
    static int deleteHTTP(lua_State*);
    static int getConnectionInfo(lua_State*);
    static int unzipAsync(lua_State*);
    static int setMapWindowTitle(lua_State*);
    static int getMapWindowTitle(lua_State*);
    static int getMudletInfo(lua_State*);
    static int getMapBackgroundColor(lua_State*);
    static int setMapBackgroundColor(lua_State*);
    static int getMapRoomExitsColor(lua_State*);
    static int setMapRoomExitsColor(lua_State*);
    static int showNotification(lua_State*);
    static int saveJsonMap(lua_State*);
    static int loadJsonMap(lua_State*);
    static int registerMapInfo(lua_State*);
    static int killMapInfo(lua_State*);
    static int enableMapInfo(lua_State*);
    static int disableMapInfo(lua_State*);
    static int getMapInfo(lua_State*);
    static int getProfileTabNumber(lua_State*);
    static int addFileWatch(lua_State*);
    static int removeFileWatch(lua_State*);
    static int addMouseEvent(lua_State*);
    static int removeMouseEvent(lua_State*);
    static int getMouseEvents(lua_State*);
    static int setConfig(lua_State*);
    static int addCommandLineMenuEvent(lua_State*);
    static int removeCommandLineMenuEvent(lua_State*);
    static int deleteMap(lua_State*);
    static int windowType(lua_State*);
    static int getProfileStats(lua_State*);
    static int getBackgroundColor(lua_State*);
    static int getLabelStyleSheet(lua_State*);
    static int getLabelSizeHint(lua_State*);
    static int announce(lua_State*);
    static int scrollTo(lua_State*);
    static int scrollUp(lua_State*);
    static int scrollDown(lua_State*);
    static int getScroll(lua_State*);
    static int getConfig(lua_State*);
    static int getSaveCommandHistory(lua_State*);
    static int setSaveCommandHistory(lua_State*);
    static int clearMapSelection(lua_State*);
    static int findItems(lua_State*);
    static int holdingModifiers(lua_State*);
    static int getProfiles(lua_State*);
    static int loadProfile(lua_State*);
    static int closeProfile(lua_State*);
    static int getCollisionLocationsInArea(lua_State*);
    static int exportAreaImage(lua_State*);
    static int disableTimeStamps(lua_State*);
    static int enableTimeStamps(lua_State*);
    static int timeStampsEnabled(lua_State*);
    static int setActiveProfile(lua_State*);
    static int getKeyCode(lua_State*);
#ifdef MUDLET_MEMORY_TRACKING
    static int getProcessMemoryUsage(lua_State*);
    static int getSubsystemMemoryStats(lua_State*);
#endif

    // PLACEMARKER: End of Lua functions declarations
    // check new functions against https://www.linguistic-antipatterns.com when creating them

    void freeLuaRegistryIndex(int index);
    int duplicateLuaRegistryIndex(int index);
    void freeAllInLuaRegistry(TEvent);
    // For C++ that runs a nested event loop for this profile outside a Lua call,
    // so pumpingEvents() refuses a reset or a profile close while it runs.
    void enterNestedEventLoop() { ++mEventPumpDepth; }
    void leaveNestedEventLoop() { --mEventPumpDepth; }

    // Called from Host::raiseEvent(), to unblock a waitForEvent() on that event.
    void captureEventForWaits(const TEvent&);
    // Lets callers refuse anything that would lua_close() the state, or delete the
    // console, under a nested event loop: the test-mode pump, or a profile's close.
    bool pumpingEvents() const { return !mPendingEventWaits.isEmpty() || mEventPumpDepth > 0; }
    // True while a function runs on the profile's state - including one parked
    // in a nested event loop that a C API it called is spinning, from which
    // nothing may lua_close() the state. Coroutines count too: C++ never
    // lua_resume()s one, so coroutine.resume() is on this stack meanwhile.
    bool luaOnStack() const;

    inline static const QMap<Qt::MouseButton, QString> csmMouseButtons = {
            {Qt::NoButton, qsl("NoButton")},           {Qt::LeftButton, qsl("LeftButton")},       {Qt::RightButton, qsl("RightButton")},     {Qt::MiddleButton, qsl("MidButton")},
            {Qt::BackButton, qsl("BackButton")},       {Qt::ForwardButton, qsl("ForwardButton")}, {Qt::TaskButton, qsl("TaskButton")},       {Qt::ExtraButton4, qsl("ExtraButton4")},
            {Qt::ExtraButton5, qsl("ExtraButton5")},   {Qt::ExtraButton6, qsl("ExtraButton6")},   {Qt::ExtraButton7, qsl("ExtraButton7")},   {Qt::ExtraButton8, qsl("ExtraButton8")},
            {Qt::ExtraButton9, qsl("ExtraButton9")},   {Qt::ExtraButton10, qsl("ExtraButton10")}, {Qt::ExtraButton11, qsl("ExtraButton11")}, {Qt::ExtraButton12, qsl("ExtraButton12")},
            {Qt::ExtraButton13, qsl("ExtraButton13")}, {Qt::ExtraButton14, qsl("ExtraButton14")}, {Qt::ExtraButton15, qsl("ExtraButton15")}, {Qt::ExtraButton16, qsl("ExtraButton16")},
            {Qt::ExtraButton17, qsl("ExtraButton17")}, {Qt::ExtraButton18, qsl("ExtraButton18")}, {Qt::ExtraButton19, qsl("ExtraButton19")}, {Qt::ExtraButton20, qsl("ExtraButton20")},
            {Qt::ExtraButton21, qsl("ExtraButton21")}, {Qt::ExtraButton22, qsl("ExtraButton22")}, {Qt::ExtraButton23, qsl("ExtraButton23")}, {Qt::ExtraButton24, qsl("ExtraButton24")}};

    static const QString csmInvalidRoomID;
    static const QString csmInvalidStopWatchID;
    static const QString csmInvalidRedValue;
    static const QString csmInvalidGreenValue;
    static const QString csmInvalidBlueValue;
    static const QString csmInvalidAlphaValue;
    static const QString csmInvalidExitRoomID;
    static const QString csmInvalidItemID;
    static const QString csmInvalidAreaID;
    static const QString csmInvalidAreaName;
    static const QStringList csmItemTypes;

public slots:
    void slot_httpRequestFinished(QNetworkReply*);
    void slot_pathChanged(const QString& path);
    void slot_purge();
    void slot_deleteSender();

private:
    static int loadReplayFile(lua_State*, const char* functionName);
    static int setConsoleFontSize(lua_State*, const char* functionName, const bool windowNamed);
    static bool getVerifiedBool(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static QString getVerifiedString(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static bool checkStringArg(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static bool checkIntArg(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static bool checkBoolArg(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static bool checkNumberArg(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static bool checkStringOrIntegerArg(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static bool checkCommandOrFunctionArg(lua_State*, const char* functionName, const int pos);
    static bool checkCommandsOrFunctionsTable(lua_State*, const char* functionName, const int index);
    static bool checkHintsTable(lua_State*, const char* functionName, const int index);
    static int getVerifiedInt(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static int getVerifiedGeometry(lua_State*, const char* functionName, const int pos, const char* publicName);
    static int boundedGeometry(double);
    static float getVerifiedFloat(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static double getVerifiedDouble(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static std::pair<bool, QString> getVerifiedStringOrInteger(lua_State*, const char* functionName, const int pos, const char* publicName, const bool isOptional = false);
    static void errorArgumentType(lua_State*, const char* functionName, const int pos, const char* publicName, const char* publicType, const bool isOptional = false);
    static int warnArgumentValue(lua_State*, const char* functionName, const QString& message, const bool useFalseInsteadofNil = false);
    static int warnArgumentValue(lua_State*, const char* functionName, const char* message, const bool useFalseInsteadofNil = false);
    static int warnArgumentChoice(lua_State*, const char* functionName, const QString& argumentName, const QStringList& accepted, const QString& value);
    static int setLabelCallback(lua_State*, const char* funcName);
    static std::pair<TMapLabel*, QString> scriptedMapLabel(lua_State*, const char* funcName);
    static int setMapLabelCallback(lua_State*, const char* funcName, int TMapLabelScript::* slot);
    static int movieFunc(lua_State*, const char* funcName);
    static int setMapMenuItemHidden(lua_State*, const char* functionName, const bool hidden);
    static std::pair<bool, QString> discordApiEnabled(lua_State*, bool writeAccess = false);
    static void setRequestDefaults(const QUrl& url, QNetworkRequest& request);
    static int performHttpRequest(lua_State*, const char* functionName, const int pos, QNetworkAccessManager::Operation operation, const char* verb);
    static bool httpSchemeAllowed(const QUrl&);
    static void validateHttpHeaders(lua_State*, const int index, const char* functionName);
    static void applyHttpHeaders(lua_State*, const int index, QNetworkRequest& request);
    // The last argument is only needed if the third one is true:
    static void generateElapsedTimeTable(lua_State*, const QStringList&, const bool, const qint64 elapsedTimeMilliSeconds = 0);
    static std::tuple<bool, int> getWatchId(lua_State*, Host&);
    static void pushMapLabelPropertiesToLua(lua_State*, const TMapLabel& label);
    static std::pair<int, TAction*> getTActionFromIdOrName(lua_State*, const int, const char*);
    static int loadMediaFileAsOrderedArguments(lua_State*, const char*, const TMediaData::MediaType);
    static int loadMediaFileAsTableArgument(lua_State*, const char*, const TMediaData::MediaType);
    static int updateMediaAsTableArgument(lua_State*, const char*, const TMediaData::MediaType);
    static int playMusicFileAsOrderedArguments(lua_State*, const char*);
    static int playMusicFileAsTableArgument(lua_State*, const char*);
    static int playSoundFileAsOrderedArguments(lua_State*, const char*);
    static int playSoundFileAsTableArgument(lua_State*, const char*);
    static int playVideoFileAsTableArgument(lua_State*, const char*);
    static void processPlayingMediaTable(lua_State*, TMediaData&);
    static int getPlayingMusicAsOrderedArguments(lua_State*, const char*);
    static int getPlayingMusicAsTableArgument(lua_State*, const char*);
    static int getPlayingSoundsAsOrderedArguments(lua_State*, const char*);
    static int getPlayingSoundsAsTableArgument(lua_State*, const char*);
    static int getPlayingVideosAsTableArgument(lua_State*, const char*);
    static void processPausedMediaTable(lua_State*, TMediaData&);
    static int getPausedSoundsAsTableArgument(lua_State*, const char*);
    static int getPausedMusicAsTableArgument(lua_State*, const char*);
    static int getPausedVideosAsTableArgument(lua_State*, const char*);
    static int stopMusicAsOrderedArguments(lua_State*, const char*);
    static int stopMusicAsTableArgument(lua_State*, const char*);
    static int stopSoundsAsOrderedArguments(lua_State*, const char*);
    static int stopSoundsAsTableArgument(lua_State*, const char*);
    static int stopVideosAsTableArgument(lua_State*, const char*);
    static int pauseSoundsAsTableArgument(lua_State*, const char*);
    static int pauseMusicAsTableArgument(lua_State*, const char*);
    static int pauseVideosAsTableArgument(lua_State*, const char*);
    static void parseCommandOrFunction(lua_State*, const char*, int&, QString&, int&);
    static void parseCommandsOrFunctionsTable(lua_State*, const char*, int&, QStringList&, QVector<int>&);
    static void parseHintsTable(lua_State*, const char*, int&, QStringList&);
    static QByteArray parseTelnetCodes(const QByteArray&);

    bool callReference(lua_State*, QString name, int parameters);
    void logError(std::string& e, const QString&, const QString& function);
    static void printToErrorConsole(Host& host, const QString& source, const QString& message);
    static QString errorSource(const QString& name, const QString& function);
    void logEventError(const QString& event, const QString& error);
    std::pair<bool, QString> validLuaCode(const QString& code);
    std::pair<bool, QString> validateLuaCodeParam(int index);
    bool reportInvalidLuaCodeParam(lua_State* L, const char* functionName, const int index);
    QByteArray encodeBytes(const char*);
    // What a dispatch does about "multimatches": only a multiline trigger's
    // script is handed one of its own
    enum class MultimatchesSource { Untouched, Captures };
    void setMatches(lua_State*, const MultimatchesSource source = MultimatchesSource::Untouched);
    void deferDispatchGlobals(lua_State*, const MultimatchesSource source, const bool setsMatches);
    bool lazyGlobalsUsable(lua_State*);
    bool globalsHandlersInPlace(lua_State*);
    bool globalHeld(lua_State*, const int keyRef, const quint8 absentFact);
    void clearGlobal(lua_State*, const int keyRef, const quint8 absentFact);
    void learn(lua_State*, const quint8 fact);
    bool barrierIntact(lua_State*);
    void watch(lua_State*, const int index);
    void standDownDeferral(lua_State*);
    void stripGlobalsHandlers(lua_State*);
    bool restoreGlobalsHandlers(lua_State*, const int metatable);
    void pushUnusedSpareMultimatches(lua_State*);
    void pushMatchesTable(lua_State*);
    void pushEmptyMatchesTable(lua_State*);
    void pushMultimatchesTable(lua_State*);
    void pushPendingMultimatches(lua_State*);
    void pushUtf8String(lua_State*, const QString&);
    void materialisePendingCaptures(lua_State*);
    void materialisePendingGlobals(lua_State*);
    void installBetweenDispatchMultimatches(lua_State*);
    void installLazyGlobals();
    bool installGlobalsMetatableGuard(lua_State*, const char* library, const char* function, const int slot);
    bool globalsMetatableHandedOut(lua_State*, const int index);
    void forgetLazyGlobals();
    static int lazyGlobalsIndex(lua_State*);
    static int lazyGlobalsNewindex(lua_State*);
    static int globalsMetatableGuard(lua_State*);
    void setupLanguageData();
    QString readScriptFile(const QString& path) const;
    void handleHttpOK(QNetworkReply*);
    int pushHttpRequestResult(lua_State*, QNetworkReply*);
    static void appendHttpRequestId(TEvent&, const QNetworkReply*);
    void stopSpawnedProcesses();
#if defined(Q_OS_WINDOWS)
    void loadUtf8Filenames();
#endif

    void insertColorTableEntry(lua_State*, const QColor&, const QString&);
    struct lua_state_deleter
    {
        void operator()(lua_State* ptr) const noexcept { lua_close(ptr); }
    };
    void updateEditor();


    bool loadLuaModule(
            QQueue<QString>& resultMsgQueue, const QString& requirement, const QString& failureConsequence = QString(), const QString& description = QString(), const QString& luaModuleId = QString());
    void insertNativeSeparatorsFunction(lua_State*);


    const int LUA_FUNCTION_MAX_ARGS = 50;
    // Kept across fires for their capacity, which clearCaptureGroups() bounds
    TCaptureGroups mCaptureGroups;
    std::vector<int> mCaptureGroupPosList;
    // Each capture's width on screen once replace() or an earlier trigger's edit changed it,
    // -1 where untouched; the capture text stays what the game sent, as "matches" may first be built after it
    std::vector<int> mCaptureGroupLengthList;
    QString mLastGlobalName;
    QByteArray mLastGlobalNameUtf8;
    // set_lua_string()'s encode buffer, kept for its capacity; dropped past a length no game line reaches
    static constexpr qsizetype scmMaxRetainedUtf8Scratch = 3 * 8192;
    QByteArray mUtf8Scratch;
    // Kept across fires for its capacity, which clearCaptureGroups() bounds
    TMultiCaptureGroups mMultiCaptureGroups;
    QVector<QPair<QString, QString>> mCapturedNameGroups;
    QMap<QString, QPair<int, int>> mCapturedNameGroupsPosList;
    int mCaptureBuildDepth = 0;
    // Most scripts never read "matches" or "multimatches", so lazyGlobalsIndex()
    // builds them on first read. "matches" is left out only while a capture
    // scope is open, as clearCaptureGroups() puts it back; "multimatches" is
    // left out between dispatches too - see mSpareMultimatchesRef.
    bool mCaptureScopeOpen = false;
    bool mMatchesPending = false;
    enum class PendingMultimatches { None, Spare, Captures };
    PendingMultimatches mMultimatchesPending = PendingMultimatches::None;
    int mEmptyMatchesRef = LUA_NOREF;
    // The empty table "multimatches" stands for between dispatches, left out of
    // the globals table there too so that every read is noticed. It is replaced
    // once read, so no two fires are handed the same one.
    int mSpareMultimatchesRef = LUA_NOREF;
    bool mSpareMultimatchesSeen = false;
    // "line" is left out the same way, from the moment a line arrives until a
    // script reads it, which for most lines is never
    bool mLinePending = false;
    QString mPendingLine;
    // Registry references to the interned key strings, which pushing a literal
    // would have to hash again on every fire, and the addresses of the three
    // that the handlers recognise their keys by
    int mMatchesKeyRef = LUA_NOREF;
    int mMultimatchesKeyRef = LUA_NOREF;
    int mLineKeyRef = LUA_NOREF;
    // The two metamethod names, for the same reason: they are looked for on the
    // globals metatable before anything is left out
    int mIndexKeyRef = LUA_NOREF;
    int mNewindexKeyRef = LUA_NOREF;
    const char* mMatchesKey = nullptr;
    const char* mMultimatchesKey = nullptr;
    const char* mLineKey = nullptr;
    bool mLazyGlobalsInstalled = false;
    // The profile's setting, which outlives a Lua reset; off, nothing is left out
    bool mLazyCaptureGlobals = true;
    // The globals table the handlers were put on, which setfenv(0, ...) can
    // take away from under the thread while it still owes values
    const void* mGlobalsTable = nullptr;
    int mGlobalsTableRef = LUA_NOREF;
    // The C functions getmetatable(), setmetatable() and their debug library
    // twins held before globalsMetatableGuard() took their place. A script
    // holding the metatable of the globals table can change it at any moment,
    // so once either getter hands it out or either setter puts one on the
    // globals table, nothing is left out for the rest of the session.
    // Those four names as they stand once Mudlet's own scripts have loaded are
    // the whole of what this watches: a package that replaces one of them
    // afterwards hands the metatable out past the guard, with nothing here to
    // notice. lazyGlobalsUsable() still asks whether the handlers are there
    // before anything is left out, which covers a change made that way before
    // a line, though not one made while a script is running. The fifth slot
    // is rawget(), which puts a name still left out in place before reading.
    lua_CFunction mStockMetatableFunctions[5] = {};
    // yajl.to_value as loaded, which parseJSON() stands in for while json_to_value is still it
    lua_CFunction mStockJsonToValue = nullptr;
    bool mGlobalsMetatableTouched = false;
    // Once both handlers are seen in place with no script running, the next
    // lines do not look for them again until a script runs. Lua can also run
    // outside any script - a finaliser in the collection step nearly any C API
    // call can take - so whatever was left out on that remembered answer is
    // looked at again before the next script, the first thing that can read it.
    bool mGlobalsHandlersVerified = false;
    bool mGlobalsHandlersTrusted = false;
    int mScriptCallDepth = 0;
    static int stackLevels(lua_State* L);
    int mLevelsBelowScript = 0;
    // Once nothing is left out the handlers only cost every read of a global
    // that is not there a C call, so the next line takes them off. Not in the
    // guard itself, so that a getter hands the script the metatable as it was
    // when asked for.
    bool mGlobalsHandlersLinger = false;
    int mIndexHandlerRef = LUA_NOREF;
    int mNewindexHandlerRef = LUA_NOREF;
    // Facts the write barrier (3rdparty/lua51/README.md) lets the trigger path
    // skip re-checking; a bit set in mFacts holds while *mLuaWriteEpoch equals
    // mFactsEpoch
    static constexpr quint8 scmHandlersInPlace = 0x01;
    static constexpr quint8 scmMatchesAbsent = 0x02;
    static constexpr quint8 scmMultimatchesAbsent = 0x04;
    static constexpr quint8 scmLineAbsent = 0x08;
    static constexpr quint8 scmEmptyMatchesUnused = 0x10;
    // Null with a Lua that has no barrier, and once the barrier can no longer
    // vouch (see barrierIntact()), which leaves every check to be made
    const size_t* mLuaWriteEpoch = nullptr;
    size_t mFactsEpoch = 0;
    quint8 mFacts = 0;
    bool factsCurrent() const { return mLuaWriteEpoch && *mLuaWriteEpoch == mFactsEpoch; }
    bool knows(const quint8 fact) const { return factsCurrent() && (mFacts & fact); }
    void forget(const quint8 fact) { mFacts &= static_cast<quint8>(~fact); }
    // After a raw store of Mudlet's own, which runs no Lua: if the facts were
    // current, only that store can have moved the epoch, so they stay - less
    // any the caller forget()s for what it stored
    void keepFacts(const bool wereCurrent)
    {
        if (wereCurrent) {
            mFactsEpoch = *mLuaWriteEpoch;
        }
    }
    // A nested alias pass - from expandAlias(), feedTriggers(), or an alias's or trigger's command field - overwrites
    // "command" and the captures; the caller's are saved here (one entry per nesting level) and
    // restored when the pass returns - "command" only for an alias script's expandAlias().
    struct NestedDispatchState
    {
        TCaptureGroups captureGroups;
        std::vector<int> captureGroupPosList;
        std::vector<int> captureGroupLengthList;
        TMultiCaptureGroups multiCaptureGroups;
        NameGroupMatches capturedNameGroups;
        NamedMatchesRanges capturedNameGroupsPosList;
        int matchesRef = LUA_NOREF;
        int multimatchesRef = LUA_NOREF;
        int commandRef = LUA_NOREF;
        bool captureScopeOpen = false;
    };
    std::vector<NestedDispatchState> mNestedDispatchStates;
    bool mRunningAliasScript = false;
    PassCommandState mPassCommand;
    void releaseNestedDispatchState(NestedDispatchState&);
    // Registry references to how callEventHandler() finds each handler, by
    // handler name: the name itself, read raw from the globals, or else the
    // compiled "return <name>" chunk. They belong to pGlobalLua, so are
    // dropped whenever it is replaced.
    QHash<QString, int> mEventHandlerLookupRefs;
    QMap<QNetworkReply*, QString> downloadMap;
    static constexpr const char* csmHttpRequestIdProperty = "mudletHttpRequestId";
    // Lives as long as the Host, so an id from before a resetProfile() is never reused
    qint64 mLastHttpRequestId = 0;

    // A waitForEvent() call in progress. mArgsRef is a Lua registry reference,
    // so it has to be unref'd once the waiter has read it.
    struct TEventWait
    {
        QString mName;
        int mArgsRef = LUA_NOREF;
        bool mCaptured = false;
    };
    QList<TEventWait*> mPendingEventWaits;
    // pumpEvents() registers no TEventWait of its own, so it needs its own
    // counter to be visible to pumpingEvents().
    int mEventPumpDepth = 0;
    int createEventArgsTableRef(const TEvent&);

    lua_State* pGlobalLua = nullptr;
    // Set while pGlobalLua's finalizers run, which is after stopSpawnedProcesses()
    bool mClosingGlobalLua = false;
    std::unique_ptr<lua_State, lua_state_deleter> pIndenterState;
    QPointer<Host> mpHost;
    QString hostName;
    int mHostID = 0;
    QList<QObject*> objectsToDelete;
    QTimer purgeTimer;
    QNetworkAccessManager* mpFileDownloader = nullptr;
    QFileSystemWatcher* mpFileSystemWatcher = nullptr;

    // Holds the list of places to look for the LuaGlobal.lua file:
    QStringList mPossiblePaths;

    static std::pair<bool, QString> aiEnabled(lua_State*);
    void storeExitWeightFilter(lua_State* L, int index);
    void clearExitWeightFilter(lua_State* L);
    int mExitWeightFilterRef = LUA_NOREF;
};

Host& getHostFromLua(lua_State*);
// The same lookup for a state that may belong to no profile, as in a harness
Host* findHostFromLua(lua_State*);

#endif // MUDLET_LUAINTERPRETER_H

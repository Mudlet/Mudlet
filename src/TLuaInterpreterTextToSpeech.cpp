/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2013-2022, 2024 by Stephen Lyons                        *
 *                                               - slysven@virginmedia.com *
 *   Copyright (C) 2014-2017 by Ahmed Charles - acharles@outlook.com       *
 *   Copyright (C) 2016 by Eric Wallace - eewallace@gmail.com              *
 *   Copyright (C) 2016 by Chris Leacy - cleacy1972@gmail.com              *
 *   Copyright (C) 2016-2018 by Ian Adkins - ieadkins@gmail.com            *
 *   Copyright (C) 2017 by Chris Reid - WackyWormer@hotmail.com            *
 *   Copyright (C) 2022-2023 by Lecker Kebap - Leris@mudlet.org            *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/

// mapper-specific functions of TLuaInterpreter, split out separately
// for convenience and to keep TLuaInterpreter.cpp size reasonable

#include "TLuaInterpreter.h"

#include "Host.h"
#include "HostManager.h"
#include "TAlias.h"
#include "TArea.h"
#include "TDebug.h"
#include "TEvent.h"
#include "TMap.h"
#include "TMapLabel.h"
#include "TMedia.h"
#include "TRoomDB.h"
#include "TTimer.h"
#include "mapInfoContributorManager.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <limits>
#include <math.h>
#include <utility>

#include <QCollator>
#include <QCoreApplication>
#include <QFileInfo>
#include <QMovie>
#include <QTimer>
#include <QVector>
#ifdef QT_TEXTTOSPEECH_LIB
#include <QTextToSpeech>
#endif // QT_TEXTTOSPEECH_LIB

// Set by an app whose platform has a screen reader that should say what scripts
// say, as Android's TalkBack: true when it took the text, false to speak it here
static std::function<bool(const QString&)> speechElsewhere;

void TLuaInterpreter::setScriptSpeech(std::function<bool(const QString&)> speak)
{
    speechElsewhere = std::move(speak);
}

static bool speechSilencedNow = false;

bool TLuaInterpreter::speechSilenced()
{
    return speechSilencedNow;
}

#ifdef QT_TEXTTOSPEECH_LIB
QPointer<QTextToSpeech> speechUnit;
QVector<QString> speechQueue;
bool bSpeechBuilt;
bool bSpeechQueueing;
int speechState = QTextToSpeech::State::Ready;
QString speechCurrent;
// Whether a ttsSpeechStarted has been raised for what speechCurrent holds. The
// events are raised off the engine's state edges, and an engine that is already
// speaking has no edge to report when it is given something else to say.
static bool speechStartAnnounced = false;
// Set while the utterance ttsSpeak() last asked for was started over one that
// was still being spoken. Every engine stops the running utterance inside say(),
// and the Ready that reports that has to be told apart from the engine going
// idle - see ttsSpeak().
static bool speechInterrupting = false;
// How long an engine is given to start the utterance that interrupted another
// before a Ready held back on its account is taken at face value after all.
static constexpr std::chrono::milliseconds scmInterruptedSpeechGrace{250};
// Built once: listing them walks the engine through every locale, which is slow
// on some engines and can disturb one that is speaking.
static QList<QVoice> speechAllVoices;
// What ttsSpeak() was last given while the engine was still starting up. Android's
// engine binds to the system's text to speech service in the background and stays
// in Error until that is done; anything said before then is refused without a state
// change, so it waits here for the engine's first Ready instead.
static QString speechAwaitingEngine;
// The last utterance went to setScriptSpeech()'s speaker, which reports no
// progress: it counts as said at once, and the engine here stays idle.
static bool speechHandedOver = false;
// What the speaker took whose ttsSpeechStarted and ttsSpeechReady are still to be
// raised, in order. A line for the engine here waits until they are, so its own
// events cannot come before theirs.
static QStringList speechUnannounced;
// What ttsSpeak() gave the engine while those waited
static QString speechAfterUnannounced;

static const QTextToSpeech::State TEXT_TO_SPEECH_ERROR_STATE = QTextToSpeech::State::Error;

std::optional<bool>& TLuaInterpreter::speechEngineStartingForTesting()
{
    static std::optional<bool> starting;
    return starting;
}

static bool speechEngineStarting()
{
    if (const std::optional<bool>& starting = TLuaInterpreter::speechEngineStartingForTesting(); starting.has_value()) {
        return *starting;
    }
    // Only Android's: speech-dispatcher's say() retries a connection that failed when it was built
    return speechUnit->state() == TEXT_TO_SPEECH_ERROR_STATE && speechUnit->errorReason() == QTextToSpeech::ErrorReason::Initialization && speechUnit->engine() == QLatin1String("android");
}

// ttsStateChanged() raises this same event whenever the engine reports a state
// edge into Speaking; ttsSpeak() raises it through here for the utterance an
// already-speaking engine starts without any such edge.
static void raiseSpeechStartedEvent(const QString& text)
{
    TEvent event{};
    event.mArgumentList.append(QLatin1String("ttsSpeechStarted"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(text);
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    HostManager::self()->postInterHostEvent(nullptr, event, true);
}

static void raiseSpeechEvent(const QString& name)
{
    TEvent event{};
    event.mArgumentList.append(name);
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    HostManager::self()->postInterHostEvent(nullptr, event, true);
}

static void sayHere(const QString& textToSay)
{
    if (speechEngineStarting()) {
        speechAwaitingEngine = textToSay;
        return;
    }

    // recorded before say() because the engine can switch to Speaking inside
    // that call, and ttsStateChanged() reports speechCurrent with the event
    speechCurrent = textToSay;
    speechStartAnnounced = false;
    // Every engine stops what it is saying inside say() and reports Ready for
    // it, some during the call and some shortly after. That Ready says the
    // interrupted utterance ended, not that the engine has nothing to do, so
    // ttsStateChanged() must not drain the queue over the top of this one.
    speechInterrupting = (speechUnit->state() == QTextToSpeech::State::Speaking);
    speechHandedOver = false;
    speechUnit->say(textToSay);

    // An engine that was already speaking stays in the Speaking state through
    // all of that, and the events are raised off state edges - so without this
    // nothing tells a script that what is being spoken has changed (#9659).
    if (!speechStartAnnounced && speechUnit->state() == QTextToSpeech::State::Speaking) {
        speechStartAnnounced = true;
        raiseSpeechStartedEvent(textToSay);
    }
}

static void announceHandedOverSpeech()
{
    while (!speechUnannounced.isEmpty()) {
        if (!HostManager::self() || speechUnit.isNull()) {
            speechUnannounced.clear();
            speechAfterUnannounced.clear();
            return;
        }
        raiseSpeechStartedEvent(speechUnannounced.first());
        raiseSpeechEvent(QLatin1String("ttsSpeechReady"));
        // Only now, so what its handlers give the engine waits behind it
        speechUnannounced.removeFirst();
    }
    if (!speechAfterUnannounced.isEmpty()) {
        sayHere(std::exchange(speechAfterUnannounced, QString()));
    } else if (!speechQueue.isEmpty() && speechState == QTextToSpeech::State::Ready && speechUnit->state() == QTextToSpeech::State::Ready) {
        TLuaInterpreter::ttsStateChanged(QTextToSpeech::State::Ready);
    }
}

static bool handOverSpeech(const QString& text)
{
    if (!speechElsewhere || !speechElsewhere(text)) {
        return false;
    }
    speechHandedOver = true;
    speechCurrent = text;
    speechStartAnnounced = true;
    // From the event loop: a handler that speaks or queues the next line would otherwise run inside
    // handOverQueue() with the line still queued, and a reader nest one call deeper per line
    if (speechUnannounced.isEmpty()) {
        QTimer::singleShot(0, QCoreApplication::instance(), &announceHandedOverSpeech);
    }
    speechUnannounced.append(text);
    return true;
}

// Hands the queue over, in order, for as long as the speaker takes it; true
// when it took all of it. Not past a line ttsSpeak() gave the engine, which is said first.
static bool handOverQueue()
{
    if (!speechAfterUnannounced.isEmpty()) {
        return false;
    }
    while (!speechQueue.isEmpty()) {
        if (!handOverSpeech(speechQueue.first())) {
            return false;
        }
        speechQueue.removeFirst();
    }
    bSpeechQueueing = false;
    return true;
}

// Trimmed after the brackets go, so markup-only text such as "<>" is caught
// by the empty-text refusal: an engine given nothing to say stalls the queue.
static QString textToSpeak(lua_State* L, QString text, const bool reportRemoval = true)
{
    std::vector<QString> const dontSpeak = {"<", ">", "&lt;", "&gt;"}; // discussion: https://github.com/Mudlet/Mudlet/issues/4689
    for (const QString& dropThis : dontSpeak) {
        if (text.contains(dropThis)) {
            text.replace(dropThis, QString());
            if (reportRemoval && TDebug::wants(TDebug::Category::LuaWarning)) {
                auto& host = getHostFromLua(L);
                TDebug(Qt::white, Qt::darkGreen, TDebug::Category::LuaWarning) << "LUA: removed angle-shaped brackets (<>) from text to speak (TTS)\n" >> &host;
            }
        }
    }
    return text.trimmed();
}

// No documentation available in wiki - internal function
void TLuaInterpreter::ttsBuild()
{
    if (bSpeechBuilt) {
        return;
    }

    // Under automated tests always request Qt's deterministic "mock" engine and
    // never fall back to a real backend, which would speak aloud and make specs
    // host-dependent. When the mock plugin is absent Qt leaves the engine in the
    // Error state with no voices, so the TTS specs skip (or fail where the mock
    // is mandatory) instead of exercising a developer's real speech engine. This
    // also makes a non-empty voice list a reliable proof that the mock was
    // selected. Outside test mode the default engine is built exactly as before.
    if (qEnvironmentVariableIsSet("MUDLET_TEST_MODE")) {
        speechUnit = new QTextToSpeech(qsl("mock"));
    } else {
        speechUnit = new QTextToSpeech();
    }
    bSpeechBuilt = true;
    bSpeechQueueing = false;

    connect(speechUnit, &QTextToSpeech::stateChanged, &TLuaInterpreter::ttsStateChanged);
    return;
}

static QList<QVoice> ttsAllVoices()
{
    if (!speechAllVoices.isEmpty()) {
        return speechAllVoices;
    }

    // availableVoices() only lists the current locale. Its voices stay first so
    // the indexes scripts already use keep pointing at the same voices.
    QList<QVoice> voices = speechUnit->availableVoices();
    // Switching locale stops some engines mid-utterance, so the other locales
    // wait until nothing is being spoken.
    if (speechUnit->state() != QTextToSpeech::State::Ready || !speechQueue.isEmpty()) {
        return voices;
    }

    const QLocale startLocale = speechUnit->locale();
    const QVoice startVoice = speechUnit->voice();
    QList<QLocale> locales = speechUnit->availableLocales();
    // Engines may list their locales in a different order on every run
    std::sort(locales.begin(), locales.end(), [](const QLocale& left, const QLocale& right) {
        return left.bcp47Name() < right.bcp47Name();
    });
    // Not findVoices(): that hides the engine's state changes from ttsStateChanged
    // while it walks the locales, and leaves speech-dispatcher on the last one.
    for (const QLocale& locale : locales) {
        speechUnit->setLocale(locale);
        // An engine that refuses a locale keeps listing the voices it had
        for (const QVoice& voice : speechUnit->availableVoices()) {
            if (!voices.contains(voice)) {
                voices.append(voice);
            }
        }
    }
    speechUnit->setLocale(startLocale);
    speechUnit->setVoice(startVoice);
    speechAllVoices = voices;
    return voices;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsSkip
int TLuaInterpreter::ttsSkip(lua_State* L)
{
    Q_UNUSED(L)
    TLuaInterpreter::ttsBuild();

    // An explicit stop ends whatever is being spoken outright, so the Ready it
    // produces is the engine going idle and must drain the queue as it always
    // has - it is not the interruption ttsSpeak() has to defend against.
    speechInterrupting = false;
    speechAwaitingEngine.clear();
    speechAfterUnannounced.clear();
    speechUnit->stop();

    return 0;
}

// No documentation available in wiki - internal function
void TLuaInterpreter::ttsStateChanged(QTextToSpeech::State state)
{
    // The engine has no parent and outlives the main window, so it can still
    // report the end of an utterance after the profiles are gone at quit.
    // There is nobody left to tell, and nothing more should be said.
    if (!HostManager::self()) {
        return;
    }

    // Said as the engine comes up, before a handler hears it is ready: a line the handler speaks would be talked over
    if (state == QTextToSpeech::State::Ready && !speechAwaitingEngine.isEmpty()) {
        speechCurrent = std::exchange(speechAwaitingEngine, QString());
        speechStartAnnounced = false;
        speechHandedOver = false;
        speechUnit->say(speechCurrent);
        return;
    }

    // ttsSpeak() announces an utterance itself when the engine was already
    // speaking, because there is then no state edge to announce it. An engine
    // that gets round to reporting the interruption afterwards ends up here
    // with an edge back into Speaking for that same utterance, which would tell
    // a script it started twice.
    const bool alreadyAnnounced = (state == QTextToSpeech::State::Speaking && speechStartAnnounced);

    if (state != speechState) {
        speechState = state;
        TEvent event{};
        switch (state) {
        case QTextToSpeech::State::Paused:
            event.mArgumentList.append(QLatin1String("ttsSpeechPaused"));
            // Resuming has always announced the utterance again, so let it:
            // being paused is the end of what was announced before.
            speechStartAnnounced = false;
            break;
        case QTextToSpeech::State::Speaking:
            event.mArgumentList.append(QLatin1String("ttsSpeechStarted"));
            break;
        case TEXT_TO_SPEECH_ERROR_STATE:
            event.mArgumentList.append(QLatin1String("ttsSpeechError"));
            break;
        case QTextToSpeech::State::Ready:
            event.mArgumentList.append(QLatin1String("ttsSpeechReady"));
            break;
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        // The Qt documentation is not clear exactly when this change was made
        // (it says nothing!) but it isn't present in 5.15.13 but is in 6.6.2
        case QTextToSpeech::State::Synthesizing:
            event.mArgumentList.append(QLatin1String("ttsSpeechSynthesizing"));
            break;
#endif
        }
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);

        if (state == QTextToSpeech::Speaking) {
            event.mArgumentList.append(speechCurrent);
            event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            // The engine has taken up what it was last given, so ttsSpeak() has
            // nothing left to announce and any interruption is over.
            speechStartAnnounced = true;
            speechInterrupting = false;
        }

        if (!alreadyAnnounced) {
            HostManager::self()->postInterHostEvent(NULL, event, true);
        }
    }

    if (state == QTextToSpeech::State::Ready && speechInterrupting) {
        // Not the engine falling idle but the utterance ttsSpeak() spoke over
        // ending inside say(). Draining here would speak a queued line on top of
        // the one the script has just asked for, and that one is then never
        // heard at all (#9659). The engine reports Speaking for the requested
        // utterance next, which clears this above.
        speechInterrupting = false;
        bSpeechQueueing = false;
        // Unless it does not: an engine that rejects an utterance outright, or
        // that replaces one without ever reporting a state change, leaves this
        // as the last word on the matter, and a queue waiting on a Ready that
        // is never coming waits forever. Look again once the engine has had its
        // chance to start speaking - if it is still idle, that Ready did mean
        // idle and the queue is free to go.
        QTimer::singleShot(scmInterruptedSpeechGrace, QCoreApplication::instance(), []() {
            if (!speechUnit.isNull() && speechUnit->state() == QTextToSpeech::State::Ready && !speechQueue.isEmpty()) {
                TLuaInterpreter::ttsStateChanged(QTextToSpeech::State::Ready);
            }
        });
        return;
    }

    if (state != QTextToSpeech::State::Ready || speechQueue.empty()) {
        bSpeechQueueing = false;
        return;
    }

    // Left queued until what the speaker took is announced, which drains it again
    if (handOverQueue() || !speechUnannounced.isEmpty()) {
        return;
    }

    const QString textToSay = speechQueue.takeFirst();

    // recorded before say() because the engine can switch to Speaking inside
    // that call, and this function reports speechCurrent with the event
    speechCurrent = textToSay;
    speechStartAnnounced = false;
    speechHandedOver = false;
    speechUnit->say(textToSay);

    return;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsClearQueue
int TLuaInterpreter::ttsClearQueue(lua_State* L)
{
    TLuaInterpreter::ttsBuild();

    if (lua_gettop(L) > 0) {
        int index = getVerifiedInt(L, __func__, 1, "index");
        index--;
        if (index < 0 || index >= speechQueue.size()) {
            return warnArgumentValue(L, __func__, qsl("index %1 out of bounds for queue size %2").arg(index + 1).arg(speechQueue.size()));
        }

        speechQueue.remove(index);
        return 0;
    }

    speechQueue.clear();
    return 0;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsGetCurrentLine
int TLuaInterpreter::ttsGetCurrentLine(lua_State* L)
{
    TLuaInterpreter::ttsBuild();

    if (speechUnit->state() == QTextToSpeech::State::Ready) {
        return warnArgumentValue(L, __func__, "not speaking any text");
    }
    if (speechUnit->state() == TEXT_TO_SPEECH_ERROR_STATE) {
        return warnArgumentValue(L, __func__, "error with the computer's TTS engine");
    }

    lua_pushstring(L, speechCurrent.toUtf8().constData());
    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsGetCurrentVoice
int TLuaInterpreter::ttsGetCurrentVoice(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    const QString currentVoice = speechUnit->voice().name();
    lua_pushstring(L, currentVoice.toUtf8().constData());
    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsGetPitch
int TLuaInterpreter::ttsGetPitch(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    lua_pushnumber(L, speechUnit->pitch());
    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsGetQueue
int TLuaInterpreter::ttsGetQueue(lua_State* L)
{
    TLuaInterpreter::ttsBuild();

    if (lua_gettop(L) > 0) {
        const int index = getVerifiedInt(L, __func__, 1, "index");
        if (index < 1 || index > speechQueue.size()) {
            lua_pushboolean(L, false);
            return 1;
        }

        lua_pushstring(L, speechQueue.at(index - 1).toUtf8().constData());
        return 1;
    }

    lua_newtable(L);

    for (int i = 0; i < speechQueue.size(); i++) {
        lua_pushnumber(L, i + 1);
        lua_pushstring(L, speechQueue.at(i).toUtf8().constData());
        lua_settable(L, -3);
    }

    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsGetRate
int TLuaInterpreter::ttsGetRate(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    lua_pushnumber(L, speechUnit->rate());
    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsGetState
int TLuaInterpreter::ttsGetState(lua_State* L)
{
    TLuaInterpreter::ttsBuild();

    const QTextToSpeech::State state = speechUnit->state();
    if (speechHandedOver && state != QTextToSpeech::State::Speaking && state != QTextToSpeech::State::Paused) {
        lua_pushstring(L, "ttsSpeechReady");
        return 1;
    }

    switch (state) {
    case QTextToSpeech::State::Ready:
        lua_pushstring(L, "ttsSpeechReady");
        break;
    case QTextToSpeech::State::Paused:
        lua_pushstring(L, "ttsSpeechPaused");
        break;
    case QTextToSpeech::State::Speaking:
        lua_pushstring(L, "ttsSpeechStarted");
        break;
    case TEXT_TO_SPEECH_ERROR_STATE:
        lua_pushstring(L, "ttsSpeechError");
        break;
    default:
        lua_pushstring(L, "ttsUnknownState");
    }

    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsGetVoices
int TLuaInterpreter::ttsGetVoices(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    const QList<QVoice> speechVoices = ttsAllVoices();
    int i = 0;
    lua_newtable(L);
    for (const QVoice& voice : speechVoices) {
        lua_pushnumber(L, ++i);
        lua_pushstring(L, voice.name().toUtf8().constData());
        lua_settable(L, -3);
    }
    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsGetVolume
int TLuaInterpreter::ttsGetVolume(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    lua_pushnumber(L, speechUnit->volume());
    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsPause
int TLuaInterpreter::ttsPause(lua_State* L)
{
    Q_UNUSED(L)
    TLuaInterpreter::ttsBuild();

    speechUnit->pause();

    return 0;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsQueue
int TLuaInterpreter::ttsQueue(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    if (!checkStringArg(L, __func__, 1, "input")) {
        return lua_error(L);
    }
    // the empty-input refusal has to stay ahead of the argument #2 check, as it
    // did before, or ttsQueue("", <bad index>) would raise instead of returning
    // nil and a message
    if (textToSpeak(L, QString{lua_tostring(L, 1)}, false).isEmpty()) { // there's nothing more to say. discussion: https://github.com/Mudlet/Mudlet/issues/4688
        return warnArgumentValue(L, __func__, qsl("skipped empty text to speak (TTS)"));
    }
    if (lua_gettop(L) > 1 && !checkIntArg(L, __func__, 2, "index")) {
        return lua_error(L);
    }
    if (speechSilencedNow) {
        return 0;
    }
    const QString inputText = textToSpeak(L, QString{lua_tostring(L, 1)});

    int index;
    if (lua_gettop(L) > 1) {
        index = static_cast<int>(lua_tointeger(L, 2));
        index--;
        if (index < 0) {
            index = 0;
        }
        if (index > speechQueue.size()) {
            index = speechQueue.size();
        }
    } else {
        index = speechQueue.size();
    }

    speechQueue.insert(index, inputText);

    TEvent event{};
    Host& host = getHostFromLua(L);
    event.mArgumentList.append(QLatin1String("ttsSpeechQueued"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(inputText);
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    // 1-based, as ttsGetQueue() and ttsClearQueue() take it
    event.mArgumentList.append(QString::number(index + 1));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    host.raiseEvent(event);

    const QTextToSpeech::State state = speechUnit->state();
    if (!bSpeechQueueing && state != QTextToSpeech::State::Speaking && state != QTextToSpeech::State::Paused && handOverQueue()) {
        return 0;
    }

    if (speechQueue.size() == 1 && state == QTextToSpeech::State::Ready && !bSpeechQueueing) {
        bSpeechQueueing = true;
        // The engine says it is idle, so nothing is left of any utterance an
        // earlier ttsSpeak() interrupted and this queued line is free to start.
        speechInterrupting = false;
        TLuaInterpreter::ttsStateChanged(state);
    }

    return 0;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsResume
int TLuaInterpreter::ttsResume(lua_State* L)
{
    Q_UNUSED(L)
    TLuaInterpreter::ttsBuild();

    speechUnit->resume();

    return 0;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsSpeak
int TLuaInterpreter::ttsSpeak(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    const QString textToSay = textToSpeak(L, getVerifiedString(L, __func__, 1, "text to say"));
    if (textToSay.isEmpty()) { // there's nothing more to say. discussion: https://github.com/Mudlet/Mudlet/issues/4688
        return warnArgumentValue(L, __func__, qsl("skipped empty text to speak (TTS)"));
    }
    if (speechSilencedNow) {
        return 0;
    }

    if (handOverSpeech(textToSay)) {
        // It replaces anything this engine was saying, as say() would
        speechAwaitingEngine.clear();
        speechAfterUnannounced.clear();
        if (const QTextToSpeech::State state = speechUnit->state(); state == QTextToSpeech::State::Speaking || state == QTextToSpeech::State::Paused) {
            // The hand-over raises Ready; the stop's own would repeat it
            speechState = QTextToSpeech::State::Ready;
            speechInterrupting = false;
            speechUnit->stop();
        }
        return 0;
    }

    if (speechUnannounced.isEmpty()) {
        sayHere(textToSay);
    } else {
        speechAfterUnannounced = textToSay;
    }
    return 0;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsSetPitch
int TLuaInterpreter::ttsSetPitch(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    double pitch = getVerifiedDouble(L, __func__, 1, "pitch");
    if (qIsNaN(pitch)) {
        return warnArgumentValue(L, __func__, "pitch as a number from -1 to 1 expected, got nan");
    }

    if (pitch > 1.0) {
        pitch = 1.0;
    }

    if (pitch < -1.0) {
        pitch = -1.0;
    }

    speechUnit->setPitch(pitch);

    TEvent event{};
    event.mArgumentList.append(QLatin1String("ttsPitchChanged"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(QString::number(pitch));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    HostManager::self()->postInterHostEvent(NULL, event, true);

    lua_pushboolean(L, true);
    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsSetRate
int TLuaInterpreter::ttsSetRate(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    double rate = getVerifiedDouble(L, __func__, 1, "rate");
    if (qIsNaN(rate)) {
        return warnArgumentValue(L, __func__, "rate as a number from -1 to 1 expected, got nan");
    }

    if (rate > 1.0) {
        rate = 1.0;
    }

    if (rate < -1.0) {
        rate = -1.0;
    }

    speechUnit->setRate(rate);

    TEvent event{};
    event.mArgumentList.append(QLatin1String("ttsRateChanged"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(QString::number(rate));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    HostManager::self()->postInterHostEvent(NULL, event, true);

    lua_pushboolean(L, true);
    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsSetVolume
int TLuaInterpreter::ttsSetVolume(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    double volume = getVerifiedDouble(L, __func__, 1, "volume");
    if (qIsNaN(volume)) {
        return warnArgumentValue(L, __func__, "volume as a number from 0 to 1 expected, got nan");
    }

    if (volume > 1.0) {
        volume = 1.0;
    }

    if (volume < 0.0) {
        volume = 0.0;
    }

    speechUnit->setVolume(volume);

    TEvent event{};
    event.mArgumentList.append(QLatin1String("ttsVolumeChanged"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(QString::number(volume));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    HostManager::self()->postInterHostEvent(NULL, event, true);

    lua_pushboolean(L, true);
    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsSetVoiceByIndex
int TLuaInterpreter::ttsSetVoiceByIndex(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    int index = getVerifiedInt(L, __func__, 1, "voice as index number");
    index--;

    const QList<QVoice> speechVoices = ttsAllVoices();
    if (index < 0 || index >= speechVoices.size()) {
        lua_pushboolean(L, false);
        return 1;
    }

    speechUnit->setVoice(speechVoices.at(index));

    TEvent event{};
    event.mArgumentList.append(QLatin1String("ttsVoiceChanged"));
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    event.mArgumentList.append(speechVoices[index].name());
    event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    HostManager::self()->postInterHostEvent(NULL, event, true);

    lua_pushboolean(L, true);
    return 1;
}

// Documentation: https://wiki.mudlet.org/w/Manual:Lua_Functions#ttsSetVoiceByName
int TLuaInterpreter::ttsSetVoiceByName(lua_State* L)
{
    TLuaInterpreter::ttsBuild();
    const QString nextVoice = getVerifiedString(L, __func__, 1, "voice");

    // A name can be shared by voices of several locales, so the current one's wins.
    QList<QVoice> speechVoices = speechUnit->availableVoices();
    if (std::none_of(speechVoices.cbegin(), speechVoices.cend(), [&nextVoice](const QVoice& voice) {
            return voice.name() == nextVoice;
        })) {
        speechVoices = ttsAllVoices();
    }
    for (const auto& voice : speechVoices) {
        if (voice.name() == nextVoice) {
            speechUnit->setVoice(voice);

            TEvent event{};
            event.mArgumentList.append(QLatin1String("ttsVoiceChanged"));
            event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            event.mArgumentList.append(voice.name());
            event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            HostManager::self()->postInterHostEvent(NULL, event, true);

            lua_pushboolean(L, true);
            return 1;
        }
    }

    lua_pushboolean(L, false);
    return 1;
}


#endif // QT_TEXTTOSPEECH_LIB

void TLuaInterpreter::setSpeechSilenced(const bool silenced)
{
    speechSilencedNow = silenced;
#ifdef QT_TEXTTOSPEECH_LIB
    if (!silenced || speechUnit.isNull()) {
        return;
    }
    // Dropped rather than held: what was queued is stale by the time speech comes back
    speechQueue.clear();
    speechInterrupting = false;
    speechAwaitingEngine.clear();
    speechAfterUnannounced.clear();
    speechUnit->stop();
#endif // QT_TEXTTOSPEECH_LIB
}

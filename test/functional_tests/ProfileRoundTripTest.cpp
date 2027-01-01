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

/*
 * Round-trip tests for profile XML persistence (XMLexport -> XMLimport).
 *
 * A tree of triggers, aliases, timers, keys and scripts is built on a source
 * profile - including nested groups, duplicate names at the same level,
 * non-ASCII names, multiline scripts and patterns full of XML-hostile
 * characters (< > & " ' and "]]>"). The profile is saved through the
 * production save path (Host::saveProfile -> XMLexport) and imported into a
 * fresh Host (XMLimport, same code path as profile load), then every field
 * that the XML format persists is compared between the two trees.
 *
 * Run with: ctest -R ProfileRoundTripTest -V
 */

#include <QFileInfo>
#include <QtTest/QtTest>

#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTemporaryFile>

#include <functional>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "AliasUnit.h"
#include "Host.h"
#include "HostManager.h"
#include "KeyUnit.h"
#include "MudletInstanceCoordinator.h"
#include "ScriptUnit.h"
#include "TAlias.h"
#include "TKey.h"
#include "TMap.h"
#include "TScript.h"
#include "TTimer.h"
#include "TTrigger.h"
#include "TelnetServerStub.h"
#include "TimerUnit.h"
#include "TriggerUnit.h"
#include "XMLimport.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"

#ifdef INCLUDE_MCPSERVER
#include "TLuaInterpreter.h"
#include "TMCPLuaBridge.h"
#include "TMCPServer.h"

#include <QHttpHeaders>
#include <QJsonArray>
#endif

#include "GroupedTest.h"

using namespace std::chrono_literals;

namespace {
template <typename T>
QString dbgString(const T& value)
{
    QString text;
    QDebug(&text) << value;
    return text.trimmed();
}

// A multiline Lua script stuffed with every character class the XML encoding
// has to escape or that has historically been mangled (see issue #500):
const QString scmHostileScript = qsl("-- 特殊 characters: <tag> & \"double\" 'single' ]]> done\n"
                                     "local weird = \"<b>&amp;</b> \\\" ' ]]> 日本語 émoji🎉\"\n"
                                     "local function profileRoundTripHelper()\n"
                                     "\treturn weird .. [[literal <&> block]]\n"
                                     "end\n");

const QString scmHostileCommand = qsl("say <hi> & \"there\" 'pal' ]]>");

// A NUL inside a Lua string still compiles, but pugixml ends the text it stores at one (issue #10385)
const QString scmNulScript = qsl("local nul = \"before") + QChar(u'\0') + qsl("after\"\n-- twin ]]> script\n");
} // namespace

// Compares one field of the pair of tree nodes held in the local variables
// original/imported, reporting the node path on mismatch:
#define COMPARE_MEMBER(accessor)                                                                                                                                                                       \
    do {                                                                                                                                                                                               \
        if (!(imported->accessor == original->accessor)) {                                                                                                                                             \
            QFAIL(qPrintable(qsl("%1: " #accessor " mismatch: imported %2, original %3").arg(path, dbgString(imported->accessor), dbgString(original->accessor))));                                    \
        }                                                                                                                                                                                              \
    } while (false)

class ProfileRoundTripTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpSource = nullptr;
    Host* mpTarget = nullptr;
    Host* mpLegacyTarget = nullptr;
    // Taken just before the running stopwatch is started, so the time it has
    // on it once read back has an upper bound as well as a lower one. Wall
    // clock, as the stopwatch itself is, so a clock change moves both alike.
    qint64 mStopWatchStartedMSecs = 0;
    const QString mSourceName = qsl("ProfileRoundTrip-Test");
    const QString mTargetName = qsl("ProfileRoundTripTarget-Test");
    const QString mLegacyTargetName = qsl("ProfileRoundTripLegacyTarget-Test");
    const QString mHistorySizeTargetName = qsl("ProfileRoundTripHistorySizeTarget-Test");
    QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
    const QString mLocalhost = qsl("localhost");
    QTemporaryDir mSaveDir;
    QString mSavedXmlPath;
    QString mExportedXml; // raw text of the saved profile XML, for format assertions

    // Expected item totals, kept explicit so an "everything got lost and both
    // sides are empty" scenario cannot pass the pairwise comparison:
    static const int scmTriggerCount = 7;
    static const int scmAliasCount = 6;
    static const int scmTimerCount = 6;
    static const int scmKeyCount = 6;
    static const int scmScriptCount = 6;

    // A map info contributor name no Mudlet default can collide with - a fresh
    // profile is given "Short", and a legacy map "Full".
    inline static const QString scmContributorName = qsl("ProfileRoundTripContributor");
    inline static const QString scmExperiment = qsl("experiment.render-in-out-exits");
    inline static const QString scmRunningStopWatch = qsl("ProfileRoundTrip running");
    inline static const QString scmStoppedStopWatch = qsl("ProfileRoundTrip stopped");
    inline static const QString scmServedUi = qsl("ProfileRoundTripUi");
    inline static const QString scmServedMapper = qsl("ProfileRoundTripMapper");
    static constexpr qint64 scmStopWatchMilliSeconds = 90'061'001;

    // An address of the target profile's own, so that keeping it can be told
    // apart from blanking it.
    inline static const QString scmTargetUrl = qsl("target.example.org");
    static const int scmTargetPort = 4321;

    // In the order TMap::restore16ColorSet() files them as environments 257 to 272
    inline static const QList<QColor Host::*> scmMapAnsiColors{&Host::mRed_2,
                                                               &Host::mGreen_2,
                                                               &Host::mYellow_2,
                                                               &Host::mBlue_2,
                                                               &Host::mMagenta_2,
                                                               &Host::mCyan_2,
                                                               &Host::mWhite_2,
                                                               &Host::mBlack_2,
                                                               &Host::mLightRed_2,
                                                               &Host::mLightGreen_2,
                                                               &Host::mLightYellow_2,
                                                               &Host::mLightBlue_2,
                                                               &Host::mLightMagenta_2,
                                                               &Host::mLightCyan_2,
                                                               &Host::mLightWhite_2,
                                                               &Host::mLightBlack_2};

    // Off every default and unlike each other, so a map left with the constructor's palette cannot pass
    static QColor mapAnsiColor(int index) { return QColor(16 * index + 3, 200 - 9 * index, 40 + 11 * index); }

    // -----------------------------------------------------------------------
    // Tree builders - these mirror the construction order XMLimport uses
    // -----------------------------------------------------------------------

    TTrigger* addTrigger(TTrigger* parent, const QString& name, bool folder, bool active, const QStringList& patterns, const QList<int>& kinds, const QString& script)
    {
        auto pT = new TTrigger(parent, mpSource);
        mpSource->getTriggerUnit()->registerTrigger(pT);
        pT->setIsFolder(folder);
        pT->setName(name);
        pT->setScript(script);
        pT->setRegexCodeList(patterns, kinds);
        pT->setIsActive(active);
        return pT;
    }

    TAlias* addAlias(TAlias* parent, const QString& name, bool folder, bool active, const QString& regex, const QString& command, const QString& script)
    {
        auto pT = new TAlias(parent, mpSource);
        mpSource->getAliasUnit()->registerAlias(pT);
        pT->setIsFolder(folder);
        pT->setName(name);
        pT->setScript(script);
        pT->setCommand(command);
        pT->setRegexCode(regex);
        pT->setIsActive(active);
        return pT;
    }

    TTimer* addTimer(TTimer* parent, const QString& name, bool folder, bool active, const QTime& time, const QString& command, const QString& script)
    {
        auto pT = new TTimer(parent, mpSource);
        pT->setIsFolder(folder);
        mpSource->getTimerUnit()->registerTimer(pT);
        pT->setName(name);
        pT->setScript(script);
        pT->setCommand(command);
        pT->setTime(time);
        pT->setIsActive(active);
        return pT;
    }

    TKey* addKey(TKey* parent, const QString& name, bool folder, bool active, const Qt::Key keyCode, const Qt::KeyboardModifiers modifiers, const QString& command, const QString& script)
    {
        auto pT = new TKey(parent, mpSource);
        mpSource->getKeyUnit()->registerKey(pT);
        pT->setIsFolder(folder);
        pT->setName(name);
        pT->setScript(script);
        pT->setCommand(command);
        pT->setKeyCode(keyCode);
        pT->setKeyModifiers(modifiers);
        pT->setIsActive(active);
        return pT;
    }

    TScript* addScript(TScript* parent, const QString& name, bool folder, bool active, const QStringList& events, const QString& script)
    {
        auto pT = new TScript(parent, mpSource);
        mpSource->getScriptUnit()->registerScript(pT);
        pT->setIsFolder(folder);
        pT->setName(name);
        pT->setScript(script);
        pT->setEventHandlerList(events);
        pT->setIsActive(active);
        return pT;
    }

    void buildSourceTree()
    {
        // Triggers: nested groups, duplicate names, non-ASCII names, hostile
        // patterns, a multiline+filter trigger and an ANSI color pattern:
        auto trGroup = addTrigger(nullptr, qsl("日本語トリガー"), true, true, {}, {}, QString());
        addTrigger(trGroup, qsl("dup <>&\"' trigger"), false, true, {qsl("<tag> & \"quoted\" 'single'"), qsl("^(\\w+) <[^>]*>&\"']]>$")}, {REGEX_SUBSTRING, REGEX_PERL}, scmHostileScript);
        auto trDup2 = addTrigger(trGroup, qsl("dup <>&\"' trigger"), false, false, {qsl("simple")}, {REGEX_SUBSTRING}, qsl("-- second twin\n"));
        trDup2->setIsMultiline(true);
        trDup2->setConditionLineDelta(2);
        trDup2->mStayOpen = 3;
        auto trInner = addTrigger(trGroup, qsl("inner <group> & \"stuff\""), true, false, {}, {}, QString());
        auto trEmoji = addTrigger(trInner, qsl("émoji🎉 trigger"), false, true, {qsl("^prefix"), qsl("exact & <line>")}, {REGEX_BEGIN_OF_LINE_SUBSTRING, REGEX_EXACT_MATCH}, qsl("-- colorize\n"));
        trEmoji->setIsColorizerTrigger(true);
        trEmoji->setColorizerFgColor(QColor(64, 160, 255));
        trEmoji->setColorizerBgColor(QColor(20, 20, 20));
        trEmoji->setCommand(scmHostileCommand);
        auto trLone = addTrigger(
                nullptr, qsl("lone & <trigger>"), false, true, {qsl("total recall"), qsl("3"), qsl("return true")}, {REGEX_EXACT_MATCH, REGEX_LINE_SPACER, REGEX_LUA_CODE}, qsl("-- lone\n"));
        trLone->mPerlSlashGOption = true;
        trLone->mFilterTrigger = true;
        trLone->mSoundTrigger = true;
        trLone->mSoundFile = qsl("/tmp/beep 日本語 & <sound>.wav");
        addTrigger(nullptr,
                   qsl("ansi color trigger"),
                   false,
                   true,
                   {TTrigger::createColorPatternText(5, 2), TTrigger::createColorPatternText(TTrigger::scmDefault, TTrigger::scmIgnored)},
                   {REGEX_COLOR_PATTERN, REGEX_COLOR_PATTERN},
                   qsl("-- color\n"));

        // Aliases:
        auto alGroup = addAlias(nullptr, qsl("Ålias Gruppe"), true, true, QString(), QString(), QString());
        addAlias(alGroup, qsl("dup alias"), false, true, qsl("^say (.+) & <em>\"$"), qsl("say %1 <verbatim> & \"quoted\""), scmHostileScript);
        addAlias(alGroup, qsl("dup alias"), false, false, qsl("^другой$"), QString(), qsl("-- twin\n"));
        auto alInner = addAlias(alGroup, qsl("sub <alias> & 'group'"), true, true, QString(), QString(), QString());
        addAlias(alInner, qsl("émoji🎉 alias"), false, true, qsl("^x ]]> \"quote\" & <tag>$"), QString(), qsl("-- emoji\n"));
        addAlias(nullptr, qsl("lone alias"), false, true, qsl("^\\d+ <[^>]+>$"), scmHostileCommand, qsl("-- lone\n"));

        // Timers - intervals are long enough that nothing fires during the
        // test; the child of a real (non-folder) timer becomes an offset timer:
        auto tiGroup = addTimer(nullptr, qsl("타이머 그룹"), true, true, QTime(0, 0, 0, 0), QString(), QString());
        auto tiDup1 = addTimer(tiGroup, qsl("dup timer"), false, true, QTime(1, 30, 0, 0), qsl("look"), qsl("-- tick\n"));
        addTimer(tiGroup, qsl("dup timer"), false, false, QTime(0, 45, 10, 250), QString(), scmHostileScript);
        addTimer(tiDup1, qsl("offset ⏱ timer"), false, false, QTime(0, 0, 30, 500), QString(), qsl("-- offset child\n"));
        addTimer(tiGroup, qsl("empty subgroup <>&"), true, false, QTime(0, 0, 0, 0), QString(), QString());
        addTimer(nullptr, qsl("solo & <timer>"), false, false, QTime(2, 3, 4, 5), scmHostileCommand, qsl("-- solo\n"));

        // Keys:
        auto keGroup = addKey(nullptr, qsl("キーグループ"), true, true, Qt::Key_unknown, Qt::NoModifier, QString(), QString());
        addKey(keGroup, qsl("dup key"), false, true, Qt::Key_F5, Qt::ControlModifier | Qt::ShiftModifier, qsl("kick"), scmHostileScript);
        addKey(keGroup, qsl("dup key"), false, false, Qt::Key_F5, Qt::NoModifier, QString(), qsl("-- twin\n"));
        auto keInner = addKey(keGroup, qsl("nested <key> & group"), true, false, Qt::Key_unknown, Qt::NoModifier, QString(), QString());
        addKey(keInner, qsl("émoji🎉 key"), false, true, Qt::Key_Eacute, Qt::AltModifier, scmHostileCommand, qsl("-- emoji key\n"));
        addKey(nullptr, qsl("lone key"), false, false, Qt::Key_ScrollLock, Qt::KeypadModifier, QString(), qsl("-- lone\n"));

        // Scripts, with event handler registrations:
        auto scGroup = addScript(nullptr, qsl("脚本组"), true, true, {}, QString());
        addScript(scGroup, qsl("dup script"), false, true, {qsl("sysDataEvent"), qsl("custom<>&\"'Event"), qsl("日本語イベント")}, scmHostileScript);
        addScript(scGroup, qsl("dup script"), false, false, {}, scmNulScript);
        auto scInner = addScript(scGroup, qsl("scripts <sub> & 'group'"), true, true, {}, QString());
        addScript(scInner, qsl("émoji🎉 script"), false, true, {qsl("emojiEvent🎉")}, qsl("-- emoji script\n"));
        addScript(nullptr, qsl("lone script"), false, false, {}, QString());

        // Non-default, non-opaque map level colors, to prove the alpha
        // channel survives XMLexport -> XMLimport rather than being dropped
        // back to fully opaque:
        mpSource->mLowerLevelColor = QColor(30, 60, 90, 120);
        mpSource->mUpperLevelColor = QColor(200, 150, 100, 45);
    }

    // -----------------------------------------------------------------------
    // Recursive comparators, one per item type
    // -----------------------------------------------------------------------

    void compareTriggerNodes(TTrigger* original, TTrigger* imported, const QString& parentPath)
    {
        const QString path = qsl("%1/%2").arg(parentPath, original->getName());
        COMPARE_MEMBER(getName());
        COMPARE_MEMBER(isFolder());
        COMPARE_MEMBER(shouldBeActive());
        COMPARE_MEMBER(isActive());
        COMPARE_MEMBER(isTemporary());
        COMPARE_MEMBER(getScript());
        COMPARE_MEMBER(mPatterns);
        COMPARE_MEMBER(getRegexCodePropertyList());
        COMPARE_MEMBER(isMultiline());
        COMPARE_MEMBER(getConditionLineDelta());
        COMPARE_MEMBER(mStayOpen);
        COMPARE_MEMBER(getCommand());
        COMPARE_MEMBER(mFilterTrigger);
        COMPARE_MEMBER(mPerlSlashGOption);
        COMPARE_MEMBER(mSoundTrigger);
        COMPARE_MEMBER(mSoundFile);
        COMPARE_MEMBER(isColorizerTrigger());
        COMPARE_MEMBER(getFgColor());
        COMPARE_MEMBER(getBgColor());
        COMPARE_MEMBER(mColorTrigger);
        COMPARE_MEMBER(mColorTriggerFgAnsi);
        COMPARE_MEMBER(mColorTriggerBgAnsi);
        COMPARE_MEMBER(getTriggerType());
        if (original->mpMyChildrenList->size() != imported->mpMyChildrenList->size()) {
            QFAIL(qPrintable(qsl("%1: child count mismatch: imported %2, original %3").arg(path).arg(imported->mpMyChildrenList->size()).arg(original->mpMyChildrenList->size())));
        }
        auto itOriginal = original->mpMyChildrenList->begin();
        auto itImported = imported->mpMyChildrenList->begin();
        while (itOriginal != original->mpMyChildrenList->end()) {
            compareTriggerNodes(static_cast<TTrigger*>(*itOriginal), static_cast<TTrigger*>(*itImported), path);
            if (QTest::currentTestFailed()) {
                return;
            }
            ++itOriginal;
            ++itImported;
        }
    }

    void compareAliasNodes(TAlias* original, TAlias* imported, const QString& parentPath)
    {
        const QString path = qsl("%1/%2").arg(parentPath, original->getName());
        COMPARE_MEMBER(getName());
        COMPARE_MEMBER(isFolder());
        COMPARE_MEMBER(shouldBeActive());
        COMPARE_MEMBER(isActive());
        COMPARE_MEMBER(getScript());
        COMPARE_MEMBER(getRegexCode());
        COMPARE_MEMBER(getCommand());
        if (original->mpMyChildrenList->size() != imported->mpMyChildrenList->size()) {
            QFAIL(qPrintable(qsl("%1: child count mismatch: imported %2, original %3").arg(path).arg(imported->mpMyChildrenList->size()).arg(original->mpMyChildrenList->size())));
        }
        auto itOriginal = original->mpMyChildrenList->begin();
        auto itImported = imported->mpMyChildrenList->begin();
        while (itOriginal != original->mpMyChildrenList->end()) {
            compareAliasNodes(static_cast<TAlias*>(*itOriginal), static_cast<TAlias*>(*itImported), path);
            if (QTest::currentTestFailed()) {
                return;
            }
            ++itOriginal;
            ++itImported;
        }
    }

    void compareTimerNodes(TTimer* original, TTimer* imported, const QString& parentPath)
    {
        const QString path = qsl("%1/%2").arg(parentPath, original->getName());
        COMPARE_MEMBER(getName());
        COMPARE_MEMBER(isFolder());
        // Unlike the other item types the import path only fully activates
        // root timers (children are activated at runtime when their parent
        // fires or the profile connects), so only the persisted user intent -
        // shouldBeActive() - is compared here:
        COMPARE_MEMBER(shouldBeActive());
        COMPARE_MEMBER(isTemporary());
        COMPARE_MEMBER(getScript());
        COMPARE_MEMBER(getCommand());
        COMPARE_MEMBER(getTime());
        COMPARE_MEMBER(isOffsetTimer());
        if (original->mpMyChildrenList->size() != imported->mpMyChildrenList->size()) {
            QFAIL(qPrintable(qsl("%1: child count mismatch: imported %2, original %3").arg(path).arg(imported->mpMyChildrenList->size()).arg(original->mpMyChildrenList->size())));
        }
        auto itOriginal = original->mpMyChildrenList->begin();
        auto itImported = imported->mpMyChildrenList->begin();
        while (itOriginal != original->mpMyChildrenList->end()) {
            compareTimerNodes(static_cast<TTimer*>(*itOriginal), static_cast<TTimer*>(*itImported), path);
            if (QTest::currentTestFailed()) {
                return;
            }
            ++itOriginal;
            ++itImported;
        }
    }

    void compareKeyNodes(TKey* original, TKey* imported, const QString& parentPath)
    {
        const QString path = qsl("%1/%2").arg(parentPath, original->getName());
        COMPARE_MEMBER(getName());
        COMPARE_MEMBER(isFolder());
        COMPARE_MEMBER(shouldBeActive());
        COMPARE_MEMBER(isActive());
        COMPARE_MEMBER(getScript());
        COMPARE_MEMBER(getCommand());
        COMPARE_MEMBER(getKeyCode());
        COMPARE_MEMBER(getKeyModifiers());
        if (original->mpMyChildrenList->size() != imported->mpMyChildrenList->size()) {
            QFAIL(qPrintable(qsl("%1: child count mismatch: imported %2, original %3").arg(path).arg(imported->mpMyChildrenList->size()).arg(original->mpMyChildrenList->size())));
        }
        auto itOriginal = original->mpMyChildrenList->begin();
        auto itImported = imported->mpMyChildrenList->begin();
        while (itOriginal != original->mpMyChildrenList->end()) {
            compareKeyNodes(static_cast<TKey*>(*itOriginal), static_cast<TKey*>(*itImported), path);
            if (QTest::currentTestFailed()) {
                return;
            }
            ++itOriginal;
            ++itImported;
        }
    }

    void compareScriptNodes(TScript* original, TScript* imported, const QString& parentPath)
    {
        const QString path = qsl("%1/%2").arg(parentPath, original->getName());
        COMPARE_MEMBER(getName());
        COMPARE_MEMBER(isFolder());
        COMPARE_MEMBER(shouldBeActive());
        COMPARE_MEMBER(isActive());
        COMPARE_MEMBER(getScript());
        COMPARE_MEMBER(getEventHandlerList());
        if (original->mpMyChildrenList->size() != imported->mpMyChildrenList->size()) {
            QFAIL(qPrintable(qsl("%1: child count mismatch: imported %2, original %3").arg(path).arg(imported->mpMyChildrenList->size()).arg(original->mpMyChildrenList->size())));
        }
        auto itOriginal = original->mpMyChildrenList->begin();
        auto itImported = imported->mpMyChildrenList->begin();
        while (itOriginal != original->mpMyChildrenList->end()) {
            compareScriptNodes(static_cast<TScript*>(*itOriginal), static_cast<TScript*>(*itImported), path);
            if (QTest::currentTestFailed()) {
                return;
            }
            ++itOriginal;
            ++itImported;
        }
    }

    // The source profile may contain pre-installed package items (and items
    // flagged as not exportable), so the comparison is restricted to the roots
    // this test created - identified by their (unique to this test) names:
    template <typename T>
    static QList<T*> collectRootsByName(const std::list<T*>& rootNodes, const QStringList& names)
    {
        QList<T*> collected;
        for (auto* node : rootNodes) {
            if (names.contains(node->getName())) {
                collected << node;
            }
        }
        return collected;
    }

    template <typename T>
    static int countNodes(const QList<T*>& rootNodes)
    {
        int total = 0;
        std::function<void(Tree<T>*)> walk = [&](Tree<T>* node) {
            ++total;
            for (auto* child : *node->mpMyChildrenList) {
                walk(child);
            }
        };
        for (auto* node : rootNodes) {
            walk(node);
        }
        return total;
    }

    void startProfile(const QString& hostname, const QString& address, const QString& port)
    {
        auto host = TestProfile::create(hostname, address, port);
        if (!host) {
            QFAIL("No active host available for the test.");
        }

        QSignalSpy spy2(&(host->mTelnet), &cTelnet::signal_connected);
        if (host->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState && !spy2.wait(8s)) {
            QFAIL("Could not connect with the host.");
        }
    }

    void deleteProfileDirectory(const QString& profileName)
    {
        const QString path = MudletApp::getMudletPath(enums::profileHomePath, profileName);
        QDir dir(path);
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own. Sharing the developer's
        // ~/.config/mudlet means sharing a profile list, so a second copy of
        // this test running at the same time is told the name it types is
        // already in use and never gets an enabled Connect button. Since #9712
        // the opt-in that makes setupConfig() adopt a directory is
        // $XDG_CONFIG_HOME/mudlet/profiles, not the mudlet directory alone.
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory(mSourceName);
        deleteProfileDirectory(mTargetName);

        QVERIFY(mSaveDir.isValid());

        // The source profile needs the full production boot (with a console)
        // as XMLexport::writeHost() saves console state too:
        startProfile(mSourceName, mLocalhost, mPort);
        if (QTest::currentTestFailed()) {
            return;
        }
        mpSource = mudlet::self()->getActiveHost();
        QVERIFY2(mpSource, "No active host after profile creation");

        buildSourceTree();
        if (QTest::currentTestFailed()) {
            return;
        }

        // Host attributes ride the same XML. Both are set off their defaults so
        // an import that leaves them alone cannot pass.
        mpSource->setSearchOptions(enums::EditorSearchOptionCaseSensitive | enums::EditorSearchOptionWholeWord);
        mpSource->setShowIdsInEditor(true);
        mpSource->setFolderViewInEditor(true);
        mpSource->mMapInfoContributors.insert(scmContributorName);
        // Every one of these is off its default, and the legacy copy below
        // moves each enumerated one to a second value, so both reads count.
        mpSource->mCaretShortcut = Host::CaretShortcut::Tab;
        mpSource->mBlankLineBehaviour = Host::BlankLineBehaviour::Hide;
        mpSource->setControlCharacterMode(ControlCharacterMode::Picture);
        mpSource->setWideAmbiguousEAsianGlyphs(Qt::Checked);
        mpSource->setLargeAreaExitArrows(true);
        QVERIFY(mpSource->setMapStyle(qsl("blueprint")));
        const auto [experimentSet, experimentError] = mpSource->setExperimentEnabled(scmExperiment, true);
        QVERIFY2(experimentSet, qPrintable(experimentError));
        for (int i = 0; i < scmMapAnsiColors.size(); ++i) {
            mpSource->*scmMapAnsiColors.at(i) = mapAnsiColor(i);
        }

        // Crossed on purpose: the dark half carries the bundled light theme, and the light half shows that any other
        // name is saved unchanged
        mpSource->mEditorTheme = MudletApp::scmEditorThemeNameDark;
        mpSource->mEditorThemeFile = MudletApp::scmEditorThemeFileDark;
        mpSource->mEditorThemeDark = MudletApp::scmEditorThemeNameLight;
        mpSource->mEditorThemeFileDark = MudletApp::scmEditorThemeFileLight;

        // The last has a version but is not installed, as in a copy of a profile's settings
        mpSource->mInstalledPackages << scmServedUi << scmServedMapper;
        mpSource->mServerGuiPackageVersions = {{scmServedUi, qsl("3")}, {scmServedMapper, qsl("1")}, {qsl("ProfileRoundTripGone"), qsl("2")}};

        const int runningWatch = mpSource->createStopWatch(scmRunningStopWatch).first;
        const int stoppedWatch = mpSource->createStopWatch(scmStoppedStopWatch).first;
        QVERIFY(runningWatch > 0 && stoppedWatch > 0);
        QVERIFY(mpSource->makeStopWatchPersistent(runningWatch, true));
        QVERIFY(mpSource->makeStopWatchPersistent(stoppedWatch, true));
        QVERIFY(mpSource->adjustStopWatch(runningWatch, scmStopWatchMilliSeconds));
        mStopWatchStartedMSecs = QDateTime::currentMSecsSinceEpoch();
        QVERIFY(mpSource->startStopWatch(runningWatch).first);
        QVERIFY(mpSource->adjustStopWatch(stoppedWatch, scmStopWatchMilliSeconds));

        auto [saved, xmlPath, saveError] = mpSource->saveProfile(mSaveDir.path(), qsl("roundtrip"));
        QVERIFY2(saved, qPrintable(saveError));
        mSavedXmlPath = xmlPath;
        mpSource->waitForProfileSave();
        QVERIFY2(QFileInfo::exists(xmlPath), qPrintable(qsl("profile XML was not written to %1").arg(xmlPath)));

        // The import target is a bare Host, matching the state a profile is
        // in when mudlet::loadProfile() imports its XML at startup:
        auto* hostManager = HostManager::self();
        QVERIFY2(hostManager->addHost(mTargetName, mPort, QString(), QString()), "failed to create the target Host");
        mpTarget = hostManager->getHost(mTargetName);
        QVERIFY(mpTarget);
        mpTarget->setUrl(scmTargetUrl);
        mpTarget->setPort(scmTargetPort);

        QFile file(xmlPath);
        QVERIFY2(file.open(QFile::ReadOnly | QFile::Text), qPrintable(file.errorString()));
        mExportedXml = QString::fromUtf8(file.readAll());
        file.seek(0);
        XMLimport importer(mpTarget);
        auto [imported, importError] = importer.importPackage(&file);
        QVERIFY2(imported, qPrintable(importError));

        // A second import target, fed a copy of the exported XML with the
        // level colors' "alpha" attribute stripped out, to mimic a profile
        // saved by a Mudlet version that predates this attribute - proving
        // readHostColorElement()'s hasAttribute() guard still defaults the
        // missing alpha to opaque instead of, say, an absent toInt() 0:
        deleteProfileDirectory(mLegacyTargetName);
        QVERIFY2(hostManager->addHost(mLegacyTargetName, mPort, QString(), QString()), "failed to create the legacy target Host");
        mpLegacyTarget = hostManager->getHost(mLegacyTargetName);
        QVERIFY(mpLegacyTarget);

        QString legacyXml = mExportedXml;
        legacyXml.replace(QRegularExpression(qsl(R"((<m(?:Lower|Upper)LevelColor) alpha="\d+">)")), qsl("\\1>"));
        QVERIFY2(!legacyXml.contains(qsl("LevelColor alpha=")), "failed to strip the alpha attribute from the level color elements");

        // The same copy also carries the map info contributors inside the one
        // container they shared between #4718 and #5911 - the shape a profile
        // last saved by a Mudlet of that vintage still has.
        legacyXml.replace(QRegularExpression(qsl(R"(((?:\s*<mapInfoContributor>[^<]*</mapInfoContributor>)+))")), qsl("<mMapInfoContributors>\\1</mMapInfoContributors>"));
        QCOMPARE(legacyXml.count(qsl("<mMapInfoContributors>")), 1);
        const QString legacyContainer = QRegularExpression(qsl(R"(<mMapInfoContributors>[\s\S]*</mMapInfoContributors>)")).match(legacyXml).captured();
        QVERIFY2(legacyContainer.contains(qsl("<mapInfoContributor>%1</mapInfoContributor>").arg(scmContributorName)), "failed to put this test's map info contributor back into the old container");

        for (const auto& [from, to] : {std::pair{qsl("caretShortcut=\"Tab\""), qsl("caretShortcut=\"CtrlTab\"")},
                                       std::pair{qsl("blankLineBehaviour=\"Hide\""), qsl("blankLineBehaviour=\"ReplaceWithSpace\"")},
                                       std::pair{qsl("ControlCharacterHandling=\"1\""), qsl("ControlCharacterHandling=\"2\"")},
                                       std::pair{qsl("AmbigousWidthGlyphsToBeWide=\"yes\""), qsl("AmbigousWidthGlyphsToBeWide=\"no\"")},
                                       std::pair{qsl("Large2DMapAreaExitArrows=\"yes\""), qsl("Large2DMapAreaExitArrows=\"no\"")},
                                       std::pair{qsl("mapStyle=\"blueprint\""), qsl("mapStyle=\"no-such-style\"")}}) {
            QVERIFY2(legacyXml.count(from) == 1, qPrintable(qsl("the export does not hold %1 exactly once").arg(from)));
            legacyXml.replace(from, to);
        }

        // Saved before the bundled code theme became a Light and Dark pair, in either half
        for (const auto& [attribute, legacy] : {std::pair{qsl("mEditorTheme"), qsl("Mudlet")},
                                                std::pair{qsl("mEditorThemeFile"), qsl("Mudlet.tmTheme")},
                                                std::pair{qsl("mEditorThemeDark"), qsl("Mudlet")},
                                                std::pair{qsl("mEditorThemeFileDark"), qsl("Mudlet.tmTheme")}}) {
            const QRegularExpression stored(qsl("\\b%1=\"[^\"]*\"").arg(attribute));
            QVERIFY2(legacyXml.count(stored) == 1, qPrintable(qsl("the export does not hold %1 exactly once").arg(attribute)));
            legacyXml.replace(stored, qsl("%1=\"%2\"").arg(attribute, legacy));
        }

        // Mudlet 5.1.2 and older saved one package a game offered, with any dots of its file name
        const QRegularExpression servedPackages(qsl(R"((?:\s*<serverPackageName>[^<]*</serverPackageName>\s*<serverPackageVersion>[^<]*</serverPackageVersion>)+)"));
        legacyXml.replace(servedPackages, qsl("<serverPackageName>Profile.RoundTrip.Ui</serverPackageName><serverPackageVersion>3</serverPackageVersion>"));
        QCOMPARE(legacyXml.count(qsl("<serverPackageName>")), 1);
        QVERIFY(legacyXml.contains(qsl("<serverPackageName>Profile.RoundTrip.Ui<")));

        QTemporaryDir legacyDir;
        QVERIFY(legacyDir.isValid());
        const QString legacyPath = qsl("%1/legacy.xml").arg(legacyDir.path());
        QFile legacyWriteFile(legacyPath);
        QVERIFY2(legacyWriteFile.open(QFile::WriteOnly | QFile::Text), qPrintable(legacyWriteFile.errorString()));
        QVERIFY(legacyWriteFile.write(legacyXml.toUtf8()) != -1);
        legacyWriteFile.close();

        QFile legacyReadFile(legacyPath);
        QVERIFY2(legacyReadFile.open(QFile::ReadOnly | QFile::Text), qPrintable(legacyReadFile.errorString()));
        // Off the default first, so only falling back to it can pass
        QVERIFY(mpLegacyTarget->setMapStyle(qsl("blueprint")));
        XMLimport legacyImporter(mpLegacyTarget);
        auto [legacyImported, legacyImportError] = legacyImporter.importPackage(&legacyReadFile);
        QVERIFY2(legacyImported, qPrintable(legacyImportError));
    }

    void cleanupTestCase()
    {
        mpSource = nullptr;
        mpTarget = nullptr;
        mpLegacyTarget = nullptr;
        delete mpServer;
        mpServer = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            deleteProfileDirectory(mSourceName);
            deleteProfileDirectory(mTargetName);
            deleteProfileDirectory(mLegacyTargetName);
            deleteProfileDirectory(mHistorySizeTargetName);
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // The editor search options are a Host-owned enum now; the XML carries the
    // raw value, so every renumbering would come back as a different setting
    void test_editorSettingsRoundTrip()
    {
        QCOMPARE(mpTarget->mSearchOptions, enums::EditorSearchOptions(enums::EditorSearchOptionCaseSensitive | enums::EditorSearchOptionWholeWord));
        QVERIFY(mpTarget->showIdsInEditor());
        QVERIFY(mpTarget->folderViewInEditor());
    }

    void test_triggersRoundTrip()
    {
        const QStringList rootNames{qsl("日本語トリガー"), qsl("lone & <trigger>"), qsl("ansi color trigger")};
        const auto originalRoots = collectRootsByName(mpSource->getTriggerUnit()->getTriggerRootNodeList(), rootNames);
        const auto importedRoots = collectRootsByName(mpTarget->getTriggerUnit()->getTriggerRootNodeList(), rootNames);
        QCOMPARE(originalRoots.size(), 3);
        QCOMPARE(importedRoots.size(), 3);
        QCOMPARE(countNodes(originalRoots), scmTriggerCount);
        QCOMPARE(countNodes(importedRoots), scmTriggerCount);
        for (qsizetype i = 0; i < originalRoots.size(); ++i) {
            compareTriggerNodes(originalRoots.at(i), importedRoots.at(i), qsl("triggers"));
            if (QTest::currentTestFailed()) {
                return;
            }
        }
    }

    void test_aliasesRoundTrip()
    {
        const QStringList rootNames{qsl("Ålias Gruppe"), qsl("lone alias")};
        const auto originalRoots = collectRootsByName(mpSource->getAliasUnit()->getAliasRootNodeList(), rootNames);
        const auto importedRoots = collectRootsByName(mpTarget->getAliasUnit()->getAliasRootNodeList(), rootNames);
        QCOMPARE(originalRoots.size(), 2);
        QCOMPARE(importedRoots.size(), 2);
        QCOMPARE(countNodes(originalRoots), scmAliasCount);
        QCOMPARE(countNodes(importedRoots), scmAliasCount);
        for (qsizetype i = 0; i < originalRoots.size(); ++i) {
            compareAliasNodes(originalRoots.at(i), importedRoots.at(i), qsl("aliases"));
            if (QTest::currentTestFailed()) {
                return;
            }
        }
    }

    void test_timersRoundTrip()
    {
        const QStringList rootNames{qsl("타이머 그룹"), qsl("solo & <timer>")};
        const auto originalRoots = collectRootsByName(mpSource->getTimerUnit()->getTimerRootNodeList(), rootNames);
        const auto importedRoots = collectRootsByName(mpTarget->getTimerUnit()->getTimerRootNodeList(), rootNames);
        QCOMPARE(originalRoots.size(), 2);
        QCOMPARE(importedRoots.size(), 2);
        QCOMPARE(countNodes(originalRoots), scmTimerCount);
        QCOMPARE(countNodes(importedRoots), scmTimerCount);
        for (qsizetype i = 0; i < originalRoots.size(); ++i) {
            compareTimerNodes(originalRoots.at(i), importedRoots.at(i), qsl("timers"));
            if (QTest::currentTestFailed()) {
                return;
            }
        }
    }

    void test_keysRoundTrip()
    {
        const QStringList rootNames{qsl("キーグループ"), qsl("lone key")};
        const auto originalRoots = collectRootsByName(mpSource->getKeyUnit()->getKeyRootNodeList(), rootNames);
        const auto importedRoots = collectRootsByName(mpTarget->getKeyUnit()->getKeyRootNodeList(), rootNames);
        QCOMPARE(originalRoots.size(), 2);
        QCOMPARE(importedRoots.size(), 2);
        QCOMPARE(countNodes(originalRoots), scmKeyCount);
        QCOMPARE(countNodes(importedRoots), scmKeyCount);
        for (qsizetype i = 0; i < originalRoots.size(); ++i) {
            compareKeyNodes(originalRoots.at(i), importedRoots.at(i), qsl("keys"));
            if (QTest::currentTestFailed()) {
                return;
            }
        }
    }

    void test_scriptsRoundTrip()
    {
        const QStringList rootNames{qsl("脚本组"), qsl("lone script")};
        const auto originalRoots = collectRootsByName(mpSource->getScriptUnit()->getScriptRootNodeList(), rootNames);
        const auto importedRoots = collectRootsByName(mpTarget->getScriptUnit()->getScriptRootNodeList(), rootNames);
        QCOMPARE(originalRoots.size(), 2);
        QCOMPARE(importedRoots.size(), 2);
        QCOMPARE(countNodes(originalRoots), scmScriptCount);
        QCOMPARE(countNodes(importedRoots), scmScriptCount);
        for (qsizetype i = 0; i < originalRoots.size(); ++i) {
            compareScriptNodes(originalRoots.at(i), importedRoots.at(i), qsl("scripts"));
            if (QTest::currentTestFailed()) {
                return;
            }
        }
    }

    // mLowerLevelColor/mUpperLevelColor round-trip through XMLexport's "alpha"
    // attribute (see readHostColorElement()'s alphaColors map) rather than
    // being clipped back to opaque by QColor::name()'s #RRGGBB form:
    void test_mapLevelColorsRoundTrip()
    {
        QCOMPARE(mpTarget->mLowerLevelColor, QColor(30, 60, 90, 120));
        QCOMPARE(mpTarget->mUpperLevelColor, QColor(200, 150, 100, 45));
    }

    // The exporter must keep writing the RGB value and the alpha channel as
    // two separate things - a #RRGGBB element text plus a numeric "alpha"
    // attribute - rather than folding them into one combined ARGB hex string
    // (e.g. via QColor::name(QColor::HexArgb)). Either form round-trips fine
    // through this test's own XMLimport, but only the former stays readable
    // by every Mudlet version that predates this attribute, which reads the
    // element text as a plain #RRGGBB color.
    void test_mapLevelColorsExportFormat()
    {
        QVERIFY2(mExportedXml.contains(qsl("<mLowerLevelColor alpha=\"120\">#1e3c5a</mLowerLevelColor>")), "expected mLowerLevelColor as #RRGGBB text with a separate alpha attribute");
        QVERIFY2(mExportedXml.contains(qsl("<mUpperLevelColor alpha=\"45\">#c89664</mUpperLevelColor>")), "expected mUpperLevelColor as #RRGGBB text with a separate alpha attribute");
        QVERIFY2(!mExportedXml.contains(qsl("#781e3c5a")), "alpha must not be folded into a combined ARGB hex color");
        QVERIFY2(!mExportedXml.contains(qsl("#2dc89664")), "alpha must not be folded into a combined ARGB hex color");
    }

    void test_theLightThemeIsSavedUnderTheNamesOlderVersionsKnow_13210()
    {
        QVERIFY2(mExportedXml.contains(qsl("mEditorThemeDark=\"Mudlet\"")), "the light theme was not saved under its legacy name");
        QVERIFY2(mExportedXml.contains(qsl("mEditorThemeFileDark=\"Mudlet.tmTheme\"")), "the light theme was not saved under its legacy file name");
        QCOMPARE(mpTarget->mEditorTheme, QString(MudletApp::scmEditorThemeNameDark));
        QCOMPARE(mpTarget->mEditorThemeFile, QString(MudletApp::scmEditorThemeFileDark));
        QCOMPARE(mpTarget->mEditorThemeDark, QString(MudletApp::scmEditorThemeNameLight));
        QCOMPARE(mpTarget->mEditorThemeFileDark, QString(MudletApp::scmEditorThemeFileLight));
    }

    // A profile exported by a Mudlet version that predates the "alpha"
    // attribute on these two elements must still import as fully opaque,
    // not as invisible: readHostColorElement()'s hasAttribute() guard is the
    // whole of that behaviour (an absent attribute's toInt() would otherwise
    // silently default to 0, making the mapper stop drawing these levels).
    // Read off the members: getEditorTheme() would hide an unmigrated name, since the old file name still resolves
    void test_aProfileSavedBeforeTheThemePairLoadsOnTheLightTheme()
    {
        QCOMPARE(mpLegacyTarget->mEditorTheme, QString(MudletApp::scmEditorThemeNameLight));
        QCOMPARE(mpLegacyTarget->mEditorThemeFile, QString(MudletApp::scmEditorThemeFileLight));
        QCOMPARE(mpLegacyTarget->mEditorThemeDark, QString(MudletApp::scmEditorThemeNameLight));
        QCOMPARE(mpLegacyTarget->mEditorThemeFileDark, QString(MudletApp::scmEditorThemeFileLight));
    }

    void test_legacyProfileWithoutAlphaAttributeDefaultsToOpaque()
    {
        QCOMPARE(mpLegacyTarget->mLowerLevelColor, QColor(30, 60, 90, 255));
        QCOMPARE(mpLegacyTarget->mUpperLevelColor, QColor(200, 150, 100, 255));
    }

    // The map's environments 257 to 272 are its own copy of the profile's ANSI colours, so they must be
    // refreshed from the ones the import read, not left as the defaults the Host was built with
    void test_mapAnsiColorsReachTheMapOnImport_10679()
    {
        QCOMPARE(scmMapAnsiColors.size(), qsizetype{16});
        for (int i = 0; i < scmMapAnsiColors.size(); ++i) {
            const int env = 257 + i;
            QCOMPARE(mpTarget->*scmMapAnsiColors.at(i), mapAnsiColor(i));
            QVERIFY2(mpTarget->mpMap->mCustomEnvColors.value(env) == mapAnsiColor(i),
                     qPrintable(qsl("environment %1 is %2, not the imported %3").arg(QString::number(env), mpTarget->mpMap->mCustomEnvColors.value(env).name(), mapAnsiColor(i).name())));
        }
    }

    // Map info contributors are written one per element straight into <Host>
    // rather than wrapped in a container of their own (#5911). The container
    // still has to be read on the way in, for profiles saved while it was in
    // use.
    void test_mapInfoContributorsRoundTripFlattenedAndFromTheOldContainer_5911()
    {
        QVERIFY2(mExportedXml.contains(qsl("<mapInfoContributor>%1</mapInfoContributor>").arg(scmContributorName)), "the contributor was not written as an element of its own");
        QVERIFY2(!mExportedXml.contains(qsl("<mMapInfoContributors>")), "the contributors were written inside a container again");
        QVERIFY2(mpTarget->mMapInfoContributors.contains(scmContributorName), "the contributor written straight into <Host> was not read back");
        QVERIFY2(mpLegacyTarget->mMapInfoContributors.contains(scmContributorName), "the contributor in the old container was not read back");
    }

    // A game save is not where a profile's identity lives - the name, address
    // and port are kept in the profile's base directory, and what the "Connect"
    // dialog says there wins. A profile whose XML overwrote them connected to
    // whatever game the save came from instead. The XML's own values are still
    // read, into backup members.
    void test_theProfileKeepsItsOwnNameAndAddressAfterImport_6709()
    {
        QCOMPARE(mpTarget->getName(), mTargetName);
        QCOMPARE(mpTarget->getUrl(), scmTargetUrl);
        QCOMPARE(mpTarget->getPort(), scmTargetPort);
        QCOMPARE(mpTarget->mBackupHostName, mSourceName);
        QCOMPARE(mpTarget->mBackupUrl, mpSource->getUrl());
        QCOMPARE(mpTarget->mBackupPort, mpSource->getPort());
    }

    // Each enumerated setting is written as a name and read back by that name,
    // so a renamed enumerator loses the setting silently:
    void test_hostSettingsRoundTrip()
    {
        QCOMPARE(mpTarget->mCaretShortcut, Host::CaretShortcut::Tab);
        QCOMPARE(mpTarget->mBlankLineBehaviour, Host::BlankLineBehaviour::Hide);
        QCOMPARE(mpTarget->getControlCharacterMode(), ControlCharacterMode::Picture);
        QCOMPARE(mpTarget->getWideAmbiguousEAsianGlyphsControlState(), Qt::Checked);
        QVERIFY(mpTarget->getLargeAreaExitArrows());
        QVERIFY(mpTarget->experimentEnabled(scmExperiment));
        QCOMPARE(mpTarget->mapStyle(), qsl("blueprint"));

        QCOMPARE(mpLegacyTarget->mCaretShortcut, Host::CaretShortcut::CtrlTab);
        QCOMPARE(mpLegacyTarget->mBlankLineBehaviour, Host::BlankLineBehaviour::ReplaceWithSpace);
        QCOMPARE(mpLegacyTarget->getControlCharacterMode(), ControlCharacterMode::OEM);
        QCOMPARE(mpLegacyTarget->getWideAmbiguousEAsianGlyphsControlState(), Qt::Unchecked);
        QVERIFY(!mpLegacyTarget->getLargeAreaExitArrows());
        // A style this version does not know falls back to the default one
        QCOMPARE(mpLegacyTarget->mapStyle(), qsl("tiles"));
    }

    // A game may offer several packages, each at a version of its own
    void test_theVersionsOfPackagesAGameOfferedRoundTrip_13486()
    {
        QCOMPARE(mpTarget->mServerGuiPackageVersions, (QMap<QString, QString>{{scmServedUi, qsl("3")}, {scmServedMapper, qsl("1")}}));
        QCOMPARE(mpLegacyTarget->mServerGuiPackageVersions, (QMap<QString, QString>{{scmServedUi, qsl("3")}}));
    }

    void test_commandLineHistorySaveSizeOnImport_data()
    {
        QTest::addColumn<QString>("stored");
        QTest::addColumn<int>("expected");
        QTest::newRow("in range") << qsl("500") << 500;
        QTest::newRow("off") << qsl("0") << 0;
        QTest::newRow("largest") << qsl("1000000") << Host::scmMaxCommandLineHistorySaveSize;
        QTest::newRow("INT_MAX") << qsl("2147483647") << Host::scmMaxCommandLineHistorySaveSize;
        // 0 would turn saving off for a profile that holds a negative size
        QTest::newRow("negative") << qsl("-5") << Host::scmMaxCommandLineHistorySaveSize;
        QTest::newRow("minus one") << qsl("-1") << Host::scmMaxCommandLineHistorySaveSize;
        QTest::newRow("beyond int") << qsl("99999999999") << 500;
        QTest::newRow("not a number") << qsl("abc") << 500;
    }

    // A profile file can hold a size setConfig() refuses, or no number at all
    void test_commandLineHistorySaveSizeOnImport()
    {
        QFETCH(QString, stored);
        QFETCH(int, expected);
        QString xml = mExportedXml;
        QCOMPARE(xml.count(qsl("CommandLineHistorySaveSize=\"500\"")), 1);
        xml.replace(qsl("CommandLineHistorySaveSize=\"500\""), qsl("CommandLineHistorySaveSize=\"%1\"").arg(stored));

        auto* hostManager = HostManager::self();
        Host* target = hostManager->getHost(mHistorySizeTargetName);
        if (!target) {
            deleteProfileDirectory(mHistorySizeTargetName);
            QVERIFY2(hostManager->addHost(mHistorySizeTargetName, mPort, QString(), QString()), "failed to create the history size target Host");
            target = hostManager->getHost(mHistorySizeTargetName);
            QVERIFY(target);
        }
        target->setCommandLineHistorySaveSize(42);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile file(qsl("%1/history-size.xml").arg(dir.path()));
        QVERIFY2(file.open(QFile::WriteOnly | QFile::Text), qPrintable(file.errorString()));
        QVERIFY(file.write(xml.toUtf8()) != -1);
        file.close();
        QVERIFY2(file.open(QFile::ReadOnly | QFile::Text), qPrintable(file.errorString()));
        XMLimport importer(target);
        auto [imported, importError] = importer.importPackage(&file);
        QVERIFY2(imported, qPrintable(importError));

        QCOMPARE(target->getCommandLineHistorySaveSize(), expected);
    }

    // A persistent stopwatch comes back under its own name, still running or
    // still stopped, and without losing the time it had.
    void test_persistentStopWatchesRoundTrip()
    {
        stopWatch* running = nullptr;
        stopWatch* stopped = nullptr;
        for (const int id : mpTarget->getStopWatchIds()) {
            stopWatch* watch = mpTarget->getStopWatch(id);
            if (watch->name() == scmRunningStopWatch) {
                running = watch;
            } else if (watch->name() == scmStoppedStopWatch) {
                stopped = watch;
            }
        }
        QVERIFY2(running, "the running stopwatch was not read back");
        QVERIFY2(stopped, "the stopped stopwatch was not read back");
        QVERIFY(running->persistent());
        QVERIFY(running->running());
        const qint64 elapsed = running->getElapsedMilliSeconds();
        const qint64 sinceStarted = QDateTime::currentMSecsSinceEpoch() - mStopWatchStartedMSecs;
        QVERIFY2(elapsed >= scmStopWatchMilliSeconds && elapsed <= scmStopWatchMilliSeconds + sinceStarted, qPrintable(qsl("%1 ms on the running stopwatch").arg(elapsed)));
        QVERIFY(stopped->persistent());
        QVERIFY(!stopped->running());
        QCOMPARE(stopped->getElapsedMilliSeconds(), scmStopWatchMilliSeconds);
    }

    // The imported scripts registered their event handlers in the fresh Host:
    void test_scriptEventHandlersRegisteredAfterImport()
    {
        QVERIFY(mpTarget->mEventHandlerMap.contains(qsl("sysDataEvent")));
        QVERIFY(mpTarget->mEventHandlerMap.contains(qsl("custom<>&\"'Event")));
        QVERIFY(mpTarget->mEventHandlerMap.contains(qsl("日本語イベント")));
        QVERIFY(mpTarget->mEventHandlerMap.contains(qsl("emojiEvent🎉")));
    }

#ifdef INCLUDE_MCPSERVER
    void test_theMcpServerIsNotAProfileSetting()
    {
        // There is one MCP server for the whole application and it runs arbitrary Lua, so
        // its switch lives in the application settings rather than in a profile. That is
        // load-bearing: readHost() runs for the <Host> element of an installed package as
        // well as for the profile's own file, so a profile attribute would let any
        // downloaded .mpackage open a code execution endpoint without ever asking.
        QVERIFY(!mudlet::self()->mcpEnabled());

        QFile savedXml(mSavedXmlPath);
        QVERIFY2(savedXml.open(QFile::ReadOnly), qPrintable(savedXml.errorString()));
        const QByteArray savedProfile = savedXml.readAll();
        QVERIFY2(!savedProfile.contains("mEnableMCP"), "the saved profile carries an MCP switch");
        QVERIFY2(!savedProfile.contains("mMCPServerPort"), "the saved profile carries an MCP port");

        const QByteArray packageXml = "<?xml version=\"1.0\"?><MudletPackage version=\"1.001\"><HostPackage>"
                                      "<Host mEnableMCP=\"yes\" mMCPServerPort=\"11299\"></Host>"
                                      "</HostPackage></MudletPackage>";

        QTemporaryFile packageFile;
        QVERIFY(packageFile.open());
        QCOMPARE(packageFile.write(packageXml), static_cast<qint64>(packageXml.size()));
        packageFile.close();

        QFile file(packageFile.fileName());
        QVERIFY2(file.open(QFile::ReadOnly | QFile::Text), qPrintable(file.errorString()));
        XMLimport importer(mpTarget);
        auto [imported, importError] = importer.importPackage(&file, qsl("hostilePackage"));
        QVERIFY2(imported, qPrintable(importError));

        QVERIFY2(!mudlet::self()->mcpEnabled(), "an installed package switched the MCP server on");
        QVERIFY2(mudlet::self()->mcpEndpoint().isEmpty(), "an installed package started the MCP server");
    }

    void test_aToolCallRunsInTheProfileItNames()
    {
        // The unit tests reach handleMessage() without a profile, so this is the only place
        // a tools/call can be taken all the way through to an interpreter and back.
        TMCPServer mcpServer;

        QJsonObject meta;
        meta[QString::fromLatin1(TMCPServer::META_PROTOCOL_VERSION)] = QString::fromLatin1(TMCPServer::MCP_PROTOCOL_VERSION);
        meta[QString::fromLatin1(TMCPServer::META_CLIENT_CAPABILITIES)] = QJsonObject();

        QJsonObject arguments;
        arguments[qsl("code")] = qsl("mcpProbe = 'ran here' return 6 * 7");
        arguments[qsl("profile")] = mTargetName;

        QJsonObject params;
        params[qsl("name")] = QString::fromLatin1(TMCPLuaBridge::MCP_LUA_TOOL);
        params[qsl("arguments")] = arguments;
        params[qsl("_meta")] = meta;

        QJsonObject message;
        message[qsl("jsonrpc")] = qsl("2.0");
        message[qsl("id")] = 1;
        message[qsl("method")] = qsl("tools/call");
        message[qsl("params")] = params;

        QHttpHeaders headers;
        headers.append("MCP-Protocol-Version", QString::fromLatin1(TMCPServer::MCP_PROTOCOL_VERSION));
        headers.append("Mcp-Method", qsl("tools/call"));
        headers.append("Mcp-Name", QString::fromLatin1(TMCPLuaBridge::MCP_LUA_TOOL));
        headers.append("Authorization", qsl("Bearer %1").arg(mcpServer.authToken()).toUtf8());

        const MCPReply reply = mcpServer.handleMessage(QJsonDocument(message).toJson(QJsonDocument::Compact), headers);
        const QJsonObject result = reply.body.value(qsl("result")).toObject();
        const QString text = result.value(qsl("content")).toArray().first().toObject().value(qsl("text")).toString();

        QVERIFY2(result.value(qsl("isError")).toBool() == false, qPrintable(text));
        QCOMPARE(text, qsl("42"));

        // ...and it ran in the profile the call named, not in the foreground one.
        const MCPToolResult onTarget = TMCPLuaBridge::runLua(mpTarget->getLuaInterpreter()->getLuaGlobalState(), qsl("return mcpProbe"));
        QCOMPARE(onTarget.text, qsl("ran here"));
        const MCPToolResult onSource = TMCPLuaBridge::runLua(mpSource->getLuaInterpreter()->getLuaGlobalState(), qsl("return mcpProbe"));
        QVERIFY2(onSource.text != qsl("ran here"), qPrintable(onSource.text));
    }
#endif

    // Last, as a package's bare <Host> resets every profile setting it leaves out. Nothing but
    // signal_areaChanged prompts a mapper already on screen to repaint, so without it the
    // mapper keeps the old colours (#10679)
    void test_aHostPackageRepaintsTheMapWithItsAnsiColors_10679()
    {
        const QByteArray packageXml = "<?xml version=\"1.0\"?><MudletPackage version=\"1.001\"><HostPackage>"
                                      "<Host><mRed2>#00ff00</mRed2></Host>"
                                      "</HostPackage></MudletPackage>";
        QTemporaryFile packageFile;
        QVERIFY(packageFile.open());
        QCOMPARE(packageFile.write(packageXml), static_cast<qint64>(packageXml.size()));
        packageFile.close();
        const auto importPackage = [this, &packageFile]() {
            QFile file(packageFile.fileName());
            if (!file.open(QFile::ReadOnly | QFile::Text)) {
                return std::make_pair(false, file.errorString());
            }
            XMLimport importer(mpTarget);
            return importer.importPackage(&file, qsl("ansiMapColorPackage"));
        };

        QCoreApplication::processEvents();
        QSignalSpy areaChanged(mpTarget->mpMap.data(), &TMap::signal_areaChanged);
        auto [imported, importError] = importPackage();
        QVERIFY2(imported, qPrintable(importError));

        QCOMPARE(mpTarget->mpMap->mCustomEnvColors.value(257), QColor(0, 255, 0));
        QVERIFY2(areaChanged.count() || areaChanged.wait(1000), "the map was never told to repaint with the package's colours");
        QCOMPARE(areaChanged.takeFirst().first().toInt(), -1);

        // A view showing another area than the one already queued must repaint as well
        mpTarget->mpMap->updateArea(5);
        std::tie(imported, importError) = importPackage();
        QVERIFY2(imported, qPrintable(importError));
        QVERIFY2(areaChanged.count() || areaChanged.wait(1000), "the map was never told to repaint with the package's colours");
        QCOMPARE(areaChanged.takeFirst().first().toInt(), -1);
    }
};

#include "ProfileRoundTripTest.moc"
MUDLET_GROUPED_TEST_MAIN(ProfileRoundTripTest)

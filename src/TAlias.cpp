/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2017, 2021-2022 by Stephen Lyons                        *
 *                                               - slysven@virginmedia.com *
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


#include "TAlias.h"


#include "AliasUnit.h"
#include "Host.h"
#include "TDebug.h"
#include "TLuaInterpreter.h"
#include "utils.h"

#include <QByteArray>
#include <QColor>
#include <QDebug>
#include <QMap>
#include <QMultiMap>
#include <QPair>
#include <QRegularExpression>
#include <QSharedPointer>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <list>
#include <string>
#include <utility>

static void pcre2_match_data_deleter(pcre2_match_data* pointer)
{
    pcre2_match_data_free(pointer);
}

TAlias::TAlias(TAlias* parent, Host* pHost)
: Tree<TAlias>(parent)
, mpHost(pHost)
{
}

TAlias::TAlias(const QString& name, Host* pHost)
: Tree<TAlias>(nullptr)
, mName(name)
, mpHost(pHost)
{
}

TAlias::~TAlias()
{
    if (mpHost) {
        mpHost->getAliasUnit()->unregisterAlias(this);

        mpHost->mLuaInterpreter.delete_luafunction(mLuaFunctionRef);
        // IDs are never reused, so nothing else frees this global. Only the one compiled under this ID:
        // one compiled before the ID was assigned is named Alias0, which other items share.
        if (mID > 0 && mFuncName == qsl("Alias%1").arg(mID)) {
            mpHost->mLuaInterpreter.delete_luafunction(mFuncName);
        }
    }

    deleteChildren();
}

void TAlias::setName(const QString& name)
{
    // killAlias() trusts this table to hold only current names of live aliases
    mpHost->getAliasUnit()->mLookupTable.remove(mName, this);
    mName = name;
    mpHost->getAliasUnit()->mLookupTable.insert(name, this);
}

bool TAlias::match(const QByteArray& haystack)
{
    // Guard against re-entrancy: cleanup may have deleted this alias while
    // match() was still on the call stack
    if (!mpMyChildrenList) {
        qWarning() << "TAlias::match() called on destroyed alias - ID:" << mID << "Name:" << mName;
        return false;
    }

    bool matchCondition = false;
    if (!isActive()) {
        if (isFolder()) {
            if (shouldBeActive()) {
                for (auto* aliasNode : *mpMyChildrenList) {
                    auto* alias = static_cast<TAlias*>(aliasNode);
                    if (alias->match(haystack)) {
                        matchCondition = true;
                    }
                }
                return matchCondition;
            }
        }
        return false;
    }

    const QSharedPointer<pcre2_code>& re = mpRegex;
    if (re == nullptr) {
        return false; //regex compile error
    }

    const char* haystackC = haystack.constData();

    // These must be initialised before any goto so the latter does not jump
    // over them:
    uint32_t namecount = 0;
    PCRE2_SPTR tabptr = nullptr;
    NameGroupMatches nameGroups;
    QMap<QString, QPair<int, int>> namePositions;
    std::list<std::string> captureList;
    std::list<int> posList;
    uint32_t name_entry_size = 0;
    const int haystackCLength = haystack.size();
    int rc = 0;
    int i = 0;
    pcre2_match_data* match_data = nullptr;
    PCRE2_SIZE* ovector = nullptr;

    if (mRegexCode.isEmpty()) {
        goto MUD_ERROR;
    }

    if (!mpMatchData) {
        mpMatchData.reset(pcre2_match_data_create_from_pattern(re.data(), nullptr), pcre2_match_data_deleter);
    }
    match_data = mpMatchData.data();
    if (!match_data) {
        goto MUD_ERROR;
    }

    // pcre2_match() finds the JIT code itself, but only after option and argument checks repeated for every alias
    rc = mRegexJitCompiled ? pcre2_jit_match(re.data(), reinterpret_cast<PCRE2_SPTR>(haystackC), haystackCLength, 0, 0, match_data, nullptr)
                           : pcre2_match(re.data(), reinterpret_cast<PCRE2_SPTR>(haystackC), haystackCLength, 0, 0, match_data, nullptr);

    if (rc < 0) {
        goto MUD_ERROR;
    }

    ovector = pcre2_get_ovector_pointer(match_data);

    if (TDebug::wants(TDebug::Category::Alias)) {
        TDebug(Qt::cyan, Qt::black, TDebug::Category::Alias, mName) << "Alias name=" << mName << "(" << mRegexCode << ") matched.\n" >> mpHost;
    }

    matchCondition = true; // alias has matched

    // rc stops at the highest set group, so unset trailing groups stay out of matches (nil)
    // instead of becoming "": scripts test `if matches[N]` on an optional trailing group
    for (i = 0; i < rc; i++) {
        const char* substring_start = haystackC + ovector[2 * i];
        int substring_length = ovector[2 * i + 1] - ovector[2 * i];

        std::string match;
        if (substring_length < 1) {
            captureList.push_back(match);
            posList.push_back(-1);
            continue;
        }
        const int utf16_pos = QString::fromUtf8(haystackC, ovector[2 * i]).length();
        match.append(substring_start, substring_length);
        captureList.push_back(match);
        posList.push_back(utf16_pos);
        if (TDebug::wants(TDebug::Category::Alias)) {
            TDebug(Qt::darkCyan, Qt::black, TDebug::Category::Alias, mName) << "Alias: capture group #" << (i + 1) << " = " >> mpHost;
            TDebug(Qt::darkMagenta, Qt::black, TDebug::Category::Alias, mName) << TDebug::csmContinue << "<" << match.c_str() << ">\n" >> mpHost;
        }
    }

    pcre2_pattern_info(re.data(), PCRE2_INFO_NAMECOUNT, &namecount);

    if (namecount > 0) {
        pcre2_pattern_info(re.data(), PCRE2_INFO_NAMETABLE, &tabptr);
        pcre2_pattern_info(re.data(), PCRE2_INFO_NAMEENTRYSIZE, &name_entry_size);
        for (uint32_t j = 0; j < namecount; ++j) {
            const int n = (tabptr[0] << 8) | tabptr[1];
            auto name = QString::fromUtf8(reinterpret_cast<const char*>(&tabptr[2])).trimmed();
            tabptr += name_entry_size;
            if (ovector[2 * n] == PCRE2_UNSET) {
                continue;
            }
            auto* substring_start = haystackC + ovector[2 * n];
            auto substring_length = ovector[2 * n + 1] - ovector[2 * n];
            auto utf16_pos = QString::fromUtf8(haystackC, ovector[2 * n]).length();
            auto capture = QString::fromUtf8(substring_start, substring_length);
            nameGroups << qMakePair(name, capture);
            namePositions.insert(name, qMakePair(utf16_pos, static_cast<int>(capture.length())));
        }
    }

    for (;;) {
        uint32_t options = 0;
        PCRE2_SIZE start_offset = ovector[1];

        if (ovector[0] == ovector[1]) {
            if (ovector[0] >= static_cast<PCRE2_SIZE>(haystackCLength)) {
                goto END;
            }
            options = PCRE2_NOTEMPTY_ATSTART | PCRE2_ANCHORED;
        }

        rc = pcre2_match(re.data(), reinterpret_cast<PCRE2_SPTR>(haystackC), haystackCLength, start_offset, options, match_data, nullptr);
        if (rc == PCRE2_ERROR_NOMATCH) {
            if (options == 0) {
                break;
            }
            // Past the whole character, as pcre2demo.c does: PCRE2_MATCH_INVALID_UTF
            // matches empty at an offset inside one, a match of its own in every result
            PCRE2_SIZE nextOffset = start_offset + 1;
            while (nextOffset < static_cast<PCRE2_SIZE>(haystackCLength) && (static_cast<unsigned char>(haystackC[nextOffset]) & 0xC0) == 0x80) {
                ++nextOffset;
            }
            ovector[1] = nextOffset;
            continue;
        }
        if (rc < 0) {
            goto END;
        }

        for (i = 0; i < rc; i++) {
            const char* substring_start = haystackC + ovector[2 * i];
            int substring_length = ovector[2 * i + 1] - ovector[2 * i];
            std::string match;
            if (substring_length < 1) {
                captureList.push_back(match);
                posList.push_back(-1);
                continue;
            }
            const int utf16_pos = QString::fromUtf8(haystackC, ovector[2 * i]).length();
            match.append(substring_start, substring_length);
            captureList.push_back(match);
            posList.push_back(utf16_pos);
            if (TDebug::wants(TDebug::Category::Alias)) {
                TDebug(Qt::darkCyan, Qt::black, TDebug::Category::Alias, mName) << "capture group #" << (i + 1) << " = " >> mpHost;
                TDebug(Qt::darkMagenta, Qt::black, TDebug::Category::Alias, mName) << TDebug::csmContinue << "<" << match.c_str() << ">\n" >> mpHost;
            }
        }
    }

END: {
    TLuaInterpreter* pL = mpHost->getLuaInterpreter();
    pL->setCaptureGroups(captureList, posList);
    pL->setCaptureNameGroups(nameGroups, namePositions);
    // call lua trigger function with number of matches and matches itselves as arguments
    execute();
    pL->clearCaptureGroups();
}

MUD_ERROR:
    for (auto* childAliasNode : *mpMyChildrenList) {
        auto* childAlias = static_cast<TAlias*>(childAliasNode);
        if (childAlias->match(haystack)) {
            matchCondition = true;
        }
    }

    return matchCondition;
}

void TAlias::collectPreviewMatches(const QByteArray& haystack, pcre2_match_data* pMatchData, pcre2_match_context* pMatchContext, std::vector<AliasPreviewMatch>& matches) const
{
    if (!mpMyChildrenList) {
        return;
    }
    if (!isActive()) {
        if (isFolder() && shouldBeActive()) {
            for (auto* aliasNode : *mpMyChildrenList) {
                static_cast<const TAlias*>(aliasNode)->collectPreviewMatches(haystack, pMatchData, pMatchContext, matches);
            }
        }
        return;
    }
    // As match(): an alias whose pattern was never set fires nothing, children included
    if (!mpRegex) {
        return;
    }

    if (!mRegexCode.isEmpty()) {
        const auto* subject = reinterpret_cast<PCRE2_SPTR>(haystack.constData());
        const int rc = mRegexJitCompiled ? pcre2_jit_match(mpRegex.data(), subject, haystack.size(), 0, 0, pMatchData, pMatchContext)
                                         : pcre2_match(mpRegex.data(), subject, haystack.size(), 0, 0, pMatchData, pMatchContext);
        if (rc >= 0) {
            const PCRE2_SIZE* ovector = pcre2_get_ovector_pointer(pMatchData);
            const int start = QString::fromUtf8(haystack.constData(), ovector[0]).length();
            const int length = QString::fromUtf8(haystack.constData() + ovector[0], ovector[1] - ovector[0]).length();
            matches.push_back({start, start + length});
        }
    }

    for (auto* childAliasNode : *mpMyChildrenList) {
        static_cast<const TAlias*>(childAliasNode)->collectPreviewMatches(haystack, pMatchData, pMatchContext, matches);
    }
}

static void pcre2_code_deleter(pcre2_code* pointer)
{
    pcre2_code_free(pointer);
}

void TAlias::setRegexCode(const QString& code)
{
    mRegexCode = code;
    compileRegex();
}

void TAlias::compileRegex()
{
    int errorcode;
    PCRE2_SIZE erroffset;

    // PCRE2_UTF needed to run compile in UTF-8 mode
    // PCRE2_UCP needed for \d, \w etc. to use Unicode properties
    // PCRE2_MATCH_INVALID_UTF stops pcre2 rejecting an off-boundary start offset,
    // which the match-all loop below makes when it steps a byte after an empty
    // match on a command holding multi-byte characters
    QSharedPointer<pcre2_code> re(
            pcre2_compile(reinterpret_cast<PCRE2_SPTR>(mRegexCode.toUtf8().constData()), PCRE2_ZERO_TERMINATED, PCRE2_UTF | PCRE2_UCP | PCRE2_MATCH_INVALID_UTF, &errorcode, &erroffset, nullptr),
            pcre2_code_deleter);

    if (re == nullptr) {
        mRegexJitCompiled = false;
        mOK_init = false;
        PCRE2_UCHAR errorBuffer[256];
        pcre2_get_error_message(errorcode, errorBuffer, sizeof(errorBuffer));
        const char* error = reinterpret_cast<const char*>(errorBuffer);
        if (TDebug::wants(TDebug::Category::Error)) {
            TDebug(Qt::white, Qt::red, TDebug::Category::Error, mName) << "REGEX ERROR: failed to compile, reason:\n" << error << "\n" >> mpHost;
            TDebug(Qt::red, Qt::gray, TDebug::Category::Error, mName) << TDebug::csmContinue << R"(in: ")" << mRegexCode << "\"\n" >> mpHost;
        }
        mRegexError = qsl("<b>%1</b>").arg(tr(R"(Error: in "Pattern:", faulty regular expression, reason: "%1".)").arg(error));
        setError(mRegexError);
    } else {
        mRegexError.clear();
        // A (*NO_JIT) pattern compiles "successfully" to no JIT code, and pcre2_jit_match() then fails every subject
        size_t jitSize = 0;
        mRegexJitCompiled = pcre2_jit_compile(re.data(), PCRE2_JIT_COMPLETE) == 0 && pcre2_pattern_info(re.data(), PCRE2_INFO_JITSIZE, &jitSize) == 0 && jitSize > 0;
        mOK_init = true;
    }

    mpRegex = re;
    mpMatchData.reset();
}

bool TAlias::registerAlias()
{
    if (!mpHost) {
        qDebug() << "ERROR: TAlias::registerTrigger() pHost=0";
        return false;
    }
    return mpHost->getAliasUnit()->registerAlias(this);
}

void TAlias::compileAll()
{
    mNeedsToBeCompiled = true;
    if (!compileScript()) {
        if (TDebug::wants(TDebug::Category::Error)) {
            TDebug(Qt::white, Qt::red, TDebug::Category::Error, mName) << "ERROR: Lua compile error. compiling script of alias:" << mName << "\n" >> mpHost;
        }
        mOK_code = false;
    }
    compileRegex(); // Effectively will repost the error if there was a problem in the regex
    for (auto* aliasNode : *mpMyChildrenList) {
        auto* alias = static_cast<TAlias*>(aliasNode);
        alias->compileAll();
    }
}

bool TAlias::setScript(const QString& script)
{
    // Switching from a registered anonymous Lua function (set up by tempAlias with a
    // function argument) to a script string: release the old function from the Lua
    // registry and leave callback mode. Otherwise execute() keeps calling the stale
    // function so the new script never runs.
    if (mRegisteredAnonymousLuaFunction) {
        if (mpHost) {
            mpHost->mLuaInterpreter.delete_luafunction(mLuaFunctionRef);
        }
        mRegisteredAnonymousLuaFunction = false;
    }
    mScript = script;
    mNeedsToBeCompiled = true;
    mOK_code = compileScript();
    return mOK_code;
}

bool TAlias::compileScript()
{
    mFuncName = qsl("Alias%1").arg(mID);
    QString error;

    if (mpHost->mLuaInterpreter.compileFunctionBody(mFuncName, mScript, error, qsl("Alias: %1").arg(getName()))) {
        mNeedsToBeCompiled = false;
        mOK_code = true;
        mScriptError.clear();
        return true;
    }
    mOK_code = false;
    mScriptError = error;
    setError(error);
    return false;
}

void TAlias::execute()
{
    if (!mCommand.isEmpty()) {
        // Sending runs a whole alias pass, and any alias it matches empties the
        // captures. "command" is left as that pass sets it, as it is for every
        // script but an alias script's own expandAlias().
        const int dispatchDepth = mpHost->mLuaInterpreter.pushNestedDispatchState(false);
        mpHost->send(mCommand);
        if (dispatchDepth >= 0) {
            mpHost->mLuaInterpreter.popNestedDispatchState(dispatchDepth);
        }
    }
    if (mNeedsToBeCompiled) {
        if (!compileScript()) {
            return;
        }
    }

    if (mRegisteredAnonymousLuaFunction) {
        mpHost->mLuaInterpreter.call_luafunction(mLuaFunctionRef, mName, true);
        return;
    }

    if (mScript.isEmpty()) {
        return;
    }

    mpHost->mLuaInterpreter.call(mFuncName, mName, false, true);
}

QString TAlias::packageName(TAlias* pAlias)
{
    if (!pAlias) {
        return QString();
    }

    if (!pAlias->mPackageName.isEmpty()) {
        return !mpHost->mInstalledModules.contains(pAlias->mPackageName) ? pAlias->mPackageName : QString();
    }

    if (pAlias->getParent()) {
        return packageName(pAlias->getParent());
    }

    return QString();
}

bool TAlias::checkIfNew()
{
    return mIsNew;
}

void TAlias::unmarkAsNew()
{
    mIsNew = false;
}

bool TAlias::substitutionLoops(const QString& pattern, const QString& substitution)
{
    if (pattern.isEmpty() || substitution.isEmpty()) {
        return false;
    }
    const QRegularExpression regex(pattern);
    if (!regex.isValid()) {
        return false;
    }
    return regex.match(substitution).capturedStart() != -1;
}

void TAlias::updateModuleMembership()
{
    if (!mpHost || mModuleMasterFolder) {
        return;
    }
    const TAlias* pRoot = getRoot();
    if (pRoot != this) {
        setModuleMembership(pRoot->mModuleMasterFolder);
        return;
    }
    // An unsynced module's file is never rewritten, so it still holds what was loaded from it
    const bool heldByItsModule = !mLoadedFromModule.isEmpty() && mpHost->mInstalledModules.contains(mLoadedFromModule) && !mpHost->moduleSavesBack(mLoadedFromModule);
    setModuleMembership(heldByItsModule);
}

void TAlias::setModuleMembership(const bool member)
{
    if (mModuleMasterFolder) {
        return;
    }
    mModuleMember = member;
    // Uninstalling or reloading a module removes every top-level item with its name as package name
    if (!member && mpHost && mpHost->mInstalledModules.contains(mPackageName)) {
        mPackageName.clear();
    }
    if (!member) {
        mLoadedFromModule.clear();
    }
    for (auto* pChild : *mpMyChildrenList) {
        static_cast<TAlias*>(pChild)->setModuleMembership(member);
    }
}

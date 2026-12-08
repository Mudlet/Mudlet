#ifndef MUDLET_TALIAS_H
#define MUDLET_TALIAS_H

/***************************************************************************
 *   Copyright (C) 2008-2012 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2017-2022, 2026 by Stephen Lyons                        *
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


#include "Tree.h"
#include "utils.h" // For NameGroupMatches

#include <QDebug>
#include <QDebugStateSaver>
#include <QPointer>
#include <QSharedPointer>
#include <QString>
#include <QVector>
#include <QtGlobal>

#include <vector>

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <QCoreApplication>

class Host;
struct AliasPreviewMatch;


class TAlias : public Tree<TAlias>
{
    Q_DECLARE_TR_FUNCTIONS(TAlias) // Needed so we can use tr() even though TAlias is NOT derived from QObject
    friend class XMLexport;
    friend class XMLimport;

public:
    virtual ~TAlias();
    TAlias(TAlias* parent, Host* pHost);
    TAlias(const QString& name, Host* pHost);
    void compileAll();
    void compileRegex();
    QString getName() const { return mName; }
    void setName(const QString& name);
    bool compileScript();
    void execute();
    QString getScript() const { return mScript; }
    bool setScript(const QString& script);
    QString getRegexCode() const { return mRegexCode; }
    void setRegexCode(const QString&);
    const QString& regexError() const { return mRegexError; }
    const QString& scriptError() const { return mScriptError; }
    void setCommand(const QString& command) { mCommand = command; }
    QString getCommand() const { return mCommand; }
    QString packageName(TAlias* pAlias);
    bool checkIfNew();
    void unmarkAsNew();
    // Whether the substitution would match the pattern, so the alias would call itself forever. Neither an invalid
    // pattern (its compile error says what is wrong) nor an empty substitution (it sends nothing) can loop.
    static bool substitutionLoops(const QString& pattern, const QString& substitution);

    bool match(const QByteArray& haystack);
    // What match() would fire on, without running a script, touching Lua or writing to this alias
    void collectPreviewMatches(const QByteArray& haystack, pcre2_match_data* pMatchData, pcre2_match_context* pMatchContext, std::vector<AliasPreviewMatch>& matches) const;
    bool registerAlias();

    TAlias() = default;

    QString mName;
    QString mCommand;
    QString mRegexCode;
    QString mRegexError;
    QString mScriptError;
    QSharedPointer<pcre2_code> mpRegex;
    QSharedPointer<pcre2_match_data> mpMatchData;
    bool mRegexJitCompiled = false;
    QString mScript;
    QPointer<Host> mpHost;
    bool mModuleMember = false;
    // After a move: a member under a module's folder, and at the top level only while its module's file still holds it
    void updateModuleMembership();
    bool mModuleMasterFolder = false;
    // The module whose file this was loaded from
    QString mLoadedFromModule;
    QString mFuncName;
    bool exportItem = true;
    bool mRegisteredAnonymousLuaFunction = false;
    // 0 when no function is held; luaL_ref() never returns 0
    int mLuaFunctionRef = 0;
    QVector<NameGroupMatches> nameCaptures;
    bool mIsNew = true;

private:
    void setModuleMembership(bool);
    bool mNeedsToBeCompiled = true;
};

#ifndef QT_NO_DEBUG_STREAM
inline QDebug& operator<<(QDebug& debug, const TAlias* alias)
{
    QDebugStateSaver saver(debug);
    Q_UNUSED(saver)

    if (!alias) {
        return debug << "TAlias(0x0) ";
    }
    debug.nospace() << "TAlias(" << alias->getName() << ")";
    debug.nospace() << ", command=" << alias->getCommand();
    debug.nospace() << ", regexCode=" << alias->getRegexCode();
    debug.nospace() << ", funcName=" << alias->mFuncName;
    debug.nospace() << ", script is in: " << (alias->mRegisteredAnonymousLuaFunction ? "string" : "Lua function");
    debug.nospace() << ", script=" << alias->getScript();
    debug.nospace() << ", registeredAnonymousLuaFunction=" << alias->mRegisteredAnonymousLuaFunction;
    debug.nospace() << ')';
    return debug;
}
#endif // QT_NO_DEBUG_STREAM

#endif // MUDLET_TALIAS_H

/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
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

#include "THeadlessSession.h"

#include "ActionUnit.h"
#include "AliasUnit.h"
#include "Host.h"
#include "KeyUnit.h"
#include "LuaInterface.h"
#include "ScriptUnit.h"
#include "TAction.h"
#include "TAlias.h"
#include "TKey.h"
#include "TLuaInterpreter.h"
#include "TScript.h"
#include "TTimer.h"
#include "TTrigger.h"
#include "TVar.h"
#include "TimerUnit.h"
#include "TriggerUnit.h"
#include "VarUnit.h"

#include <QDateTime>
#include <QRegularExpression>

#include <algorithm>
#include <limits>
#include <type_traits>

// TTrigger, TAlias, TScript, TTimer, TKey and TAction share nothing but Tree<T>, so what is the same for them is
// written once over it

namespace {

using Kind = THeadlessSession::ScriptItemKind;

// By Mudlet's REGEX_ numbers, which a trigger's pattern kinds are
const QStringList& patternTypes()
{
    static const QStringList types{qsl("substring"), qsl("regex"), qsl("startOfLine"), qsl("exact"), qsl("lua"), qsl("spacer"), qsl("color"), qsl("prompt")};
    return types;
}

// By TAction::mLocation, at whose 1 no bar is drawn
const QStringList& barLocations()
{
    static const QStringList locations{qsl("top"), QString(), qsl("left"), qsl("right"), qsl("floating")};
    return locations;
}

// By TAction::mOrientation
const QStringList& barOrientations()
{
    static const QStringList orientations{qsl("horizontal"), qsl("vertical")};
    return orientations;
}

// count: from 0; positive: from 1; lineDelta: from -1, which stands for none; time: the milliseconds of a day;
// modifiers: Qt::KeyboardModifiers as a number
enum class FieldType { text, flag, count, positive, lineDelta, time, modifiers, textList, patterns, color, barLocation, barOrientation };

const QMap<QString, FieldType>& editableFields(const Kind kind)
{
    static const QMap<QString, FieldType> trigger{{qsl("name"), FieldType::text},
                                                  {qsl("script"), FieldType::text},
                                                  {qsl("patterns"), FieldType::patterns},
                                                  {qsl("command"), FieldType::text},
                                                  {qsl("lineDelta"), FieldType::lineDelta},
                                                  {qsl("matchAll"), FieldType::flag},
                                                  {qsl("filter"), FieldType::flag},
                                                  {qsl("fireLength"), FieldType::count},
                                                  {qsl("sound"), FieldType::flag},
                                                  {qsl("soundFile"), FieldType::text},
                                                  {qsl("highlight"), FieldType::flag},
                                                  {qsl("highlightFg"), FieldType::color},
                                                  {qsl("highlightBg"), FieldType::color}};
    static const QMap<QString, FieldType> alias{{qsl("name"), FieldType::text}, {qsl("script"), FieldType::text}, {qsl("pattern"), FieldType::text}, {qsl("command"), FieldType::text}};
    static const QMap<QString, FieldType> script{{qsl("name"), FieldType::text}, {qsl("script"), FieldType::text}, {qsl("eventHandlers"), FieldType::textList}};
    static const QMap<QString, FieldType> timer{{qsl("name"), FieldType::text}, {qsl("script"), FieldType::text}, {qsl("command"), FieldType::text}, {qsl("time"), FieldType::time}};
    static const QMap<QString, FieldType> key{
            {qsl("name"), FieldType::text}, {qsl("script"), FieldType::text}, {qsl("command"), FieldType::text}, {qsl("key"), FieldType::count}, {qsl("modifiers"), FieldType::modifiers}};
    static const QMap<QString, FieldType> button{{qsl("name"), FieldType::text},
                                                 {qsl("script"), FieldType::text},
                                                 {qsl("commandDown"), FieldType::text},
                                                 {qsl("commandUp"), FieldType::text},
                                                 {qsl("pushDown"), FieldType::flag},
                                                 {qsl("location"), FieldType::barLocation},
                                                 {qsl("orientation"), FieldType::barOrientation},
                                                 {qsl("columns"), FieldType::positive},
                                                 {qsl("css"), FieldType::text}};
    switch (kind) {
    case Kind::trigger:
        return trigger;
    case Kind::alias:
        return alias;
    case Kind::script:
        return script;
    case Kind::timer:
        return timer;
    case Kind::key:
        return key;
    case Kind::button:
        break;
    }
    return button;
}

// A whole number, as a frontend's JSON may give it as a double
std::optional<int> wholeNumber(const QVariant& value)
{
    switch (value.typeId()) {
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
    case QMetaType::Double: {
        const double number = value.toDouble();
        if (number >= std::numeric_limits<int>::min() && number <= std::numeric_limits<int>::max() && number == static_cast<double>(static_cast<int>(number))) {
            return static_cast<int>(number);
        }
        return std::nullopt;
    }
    default:
        return std::nullopt;
    }
}

bool colorFits(const QVariant& value)
{
    static const QRegularExpression rgb(qsl(R"(\A(#[0-9A-Fa-f]{6})?\z)"));
    return value.typeId() == QMetaType::QString && rgb.match(value.toString()).hasMatch();
}

QString colorText(const QColor& color)
{
    return color.isValid() && color.alpha() ? color.name() : QString();
}

bool fitsField(const FieldType type, const QVariant& value)
{
    switch (type) {
    case FieldType::text:
        return value.typeId() == QMetaType::QString;
    case FieldType::flag:
        return value.typeId() == QMetaType::Bool;
    case FieldType::count:
        return wholeNumber(value).value_or(-1) >= 0;
    case FieldType::positive:
        return wholeNumber(value).value_or(0) >= 1;
    case FieldType::lineDelta:
        return wholeNumber(value).value_or(-2) >= -1;
    case FieldType::time: {
        const int milliseconds = wholeNumber(value).value_or(-1);
        return milliseconds >= 0 && milliseconds < 24 * 60 * 60 * 1000;
    }
    case FieldType::modifiers: {
        const int modifiers = wholeNumber(value).value_or(-1);
        return modifiers >= 0 && (modifiers & ~static_cast<int>(Qt::KeyboardModifierMask)) == 0;
    }
    case FieldType::barLocation:
        return value.typeId() == QMetaType::QString && !value.toString().isEmpty() && barLocations().contains(value.toString());
    case FieldType::barOrientation:
        return value.typeId() == QMetaType::QString && barOrientations().contains(value.toString());
    case FieldType::color:
        return colorFits(value);
    case FieldType::textList: {
        if (value.typeId() != QMetaType::QVariantList) {
            return false;
        }
        const QVariantList entries = value.toList();
        return std::all_of(entries.cbegin(), entries.cend(), [](const QVariant& entry) {
            return entry.typeId() == QMetaType::QString;
        });
    }
    case FieldType::patterns: {
        if (value.typeId() != QMetaType::QVariantList) {
            return false;
        }
        const QVariantList entries = value.toList();
        return std::all_of(entries.cbegin(), entries.cend(), [](const QVariant& entry) {
            if (entry.typeId() != QMetaType::QVariantMap) {
                return false;
            }
            const QVariantMap pattern = entry.toMap();
            const QString type = pattern.value(qsl("type")).toString();
            if (pattern.size() != 2 || pattern.value(qsl("text")).typeId() != QMetaType::QString || !patternTypes().contains(type)) {
                return false;
            }
            // A spacer's text is its count of lines, as the editor's box for it gives
            bool count = false;
            return type != qsl("spacer") || (pattern.value(qsl("text")).toString().toInt(&count) >= 0 && count);
        });
    }
    }
    return false;
}

TriggerUnit* unitOf(Host& host, const TTrigger*)
{
    return host.getTriggerUnit();
}

AliasUnit* unitOf(Host& host, const TAlias*)
{
    return host.getAliasUnit();
}

ScriptUnit* unitOf(Host& host, const TScript*)
{
    return host.getScriptUnit();
}

TimerUnit* unitOf(Host& host, const TTimer*)
{
    return host.getTimerUnit();
}

KeyUnit* unitOf(Host& host, const TKey*)
{
    return host.getKeyUnit();
}

ActionUnit* unitOf(Host& host, const TAction*)
{
    return host.getActionUnit();
}

template <class T>
std::list<T*> rootItems(Host& host)
{
    if constexpr (std::is_same_v<T, TTrigger>) {
        return host.getTriggerUnit()->getTriggerRootNodeList();
    } else if constexpr (std::is_same_v<T, TAlias>) {
        return host.getAliasUnit()->getAliasRootNodeList();
    } else if constexpr (std::is_same_v<T, TScript>) {
        return host.getScriptUnit()->getScriptRootNodeList();
    } else if constexpr (std::is_same_v<T, TTimer>) {
        return host.getTimerUnit()->getTimerRootNodeList();
    } else if constexpr (std::is_same_v<T, TKey>) {
        return host.getKeyUnit()->getKeyRootNodeList();
    } else {
        return host.getActionUnit()->getActionRootNodeList();
    }
}

template <class T>
bool shown(Host& host, T* pItem)
{
    return !pItem->isTemporary() && !unitOf(host, pItem)->pendingDeletion(pItem);
}

template <class T>
T* shownItem(Host& host, const int id)
{
    T* pItem = nullptr;
    if constexpr (std::is_same_v<T, TTrigger>) {
        pItem = host.getTriggerUnit()->getTrigger(id);
    } else if constexpr (std::is_same_v<T, TAlias>) {
        pItem = host.getAliasUnit()->getAlias(id);
    } else if constexpr (std::is_same_v<T, TScript>) {
        pItem = host.getScriptUnit()->getScript(id);
    } else if constexpr (std::is_same_v<T, TTimer>) {
        pItem = host.getTimerUnit()->getTimer(id);
    } else if constexpr (std::is_same_v<T, TKey>) {
        pItem = host.getKeyUnit()->getKey(id);
    } else {
        pItem = host.getActionUnit()->getAction(id);
    }
    return pItem && shown(host, pItem) ? pItem : nullptr;
}

template <class T>
void reParent(Host& host, T* pItem, const int parentId, const std::optional<int> position)
{
    const int oldParentId = pItem->getParent() ? pItem->getParent()->getID() : 0;
    const TreeItemInsertMode mode = position ? TreeItemInsertMode::AtPosition : TreeItemInsertMode::Append;
    if constexpr (std::is_same_v<T, TTrigger>) {
        host.getTriggerUnit()->reParentTrigger(pItem->getID(), oldParentId, parentId, mode, position.value_or(0));
    } else if constexpr (std::is_same_v<T, TAlias>) {
        host.getAliasUnit()->reParentAlias(pItem->getID(), oldParentId, parentId, mode, position.value_or(0));
    } else if constexpr (std::is_same_v<T, TScript>) {
        host.getScriptUnit()->reParentScript(pItem->getID(), oldParentId, parentId, mode, position.value_or(0));
    } else if constexpr (std::is_same_v<T, TTimer>) {
        host.getTimerUnit()->reParentTimer(pItem->getID(), oldParentId, parentId, mode, position.value_or(0));
    } else if constexpr (std::is_same_v<T, TKey>) {
        host.getKeyUnit()->reParentKey(pItem->getID(), oldParentId, parentId, mode, position.value_or(0));
    } else {
        host.getActionUnit()->reParentAction(pItem->getID(), oldParentId, parentId, mode, position.value_or(0));
    }
}

// The bars the app draws follow the buttons, as the GUI's do once the editor has changed one
template <class T>
void redrawBars(Host& host)
{
    if constexpr (std::is_same_v<T, TAction>) {
        host.getActionUnit()->updateAllToolbars();
    }
}

// Where, among all of a folder's items or the top level's with the moving item taken out, the shown one at position
// is, as the units' reParent...() count temporary items too; none to append
template <class T>
std::optional<int> unitPosition(Host& host, T* pParent, const T* pMoving, const int position)
{
    std::list<T*> siblings;
    if (pParent) {
        for (auto* pChild : *pParent->getChildrenList()) {
            siblings.push_back(static_cast<T*>(pChild));
        }
    } else {
        siblings = rootItems<T>(host);
    }
    int index = 0;
    int shownIndex = 0;
    for (T* pSibling : siblings) {
        if (pSibling == pMoving) {
            continue;
        }
        if (shown(host, pSibling) && shownIndex++ == position) {
            return index;
        }
        ++index;
    }
    return std::nullopt;
}

template <class T>
QString packageOf(const T* pItem)
{
    for (const T* pAncestor = pItem; pAncestor; pAncestor = pAncestor->getParent()) {
        if (!pAncestor->mPackageName.isEmpty()) {
            return pAncestor->mPackageName;
        }
    }
    return {};
}

template <class T>
QString errorOf(T* pItem)
{
    return pItem->state() ? QString() : TLuaInterpreter::compileErrorAsPlainText(pItem->getError());
}

template <class T>
bool runs(T* pItem)
{
    return pItem->isActive() && pItem->ancestorsActive();
}

// An offset timer, one inside another timer, is started by that timer as it fires, so it is not active until then, and
// Tree's ancestorsActive() takes the timer it is in for one that never runs
bool runs(TTimer* pItem)
{
    return (pItem->isOffsetTimer() ? pItem->shouldBeActive() && pItem->state() : pItem->isActive()) && pItem->shouldAncestorsBeActive();
}

QString summaryOf(TTrigger* pItem)
{
    QStringList texts = pItem->getPatternsList();
    texts.removeAll(QString());
    return texts.join(QLatin1Char('\n'));
}

QString summaryOf(TAlias* pItem)
{
    return pItem->getRegexCode();
}

QString summaryOf(TScript* pItem)
{
    return pItem->getEventHandlerList().join(QLatin1Char('\n'));
}

QString summaryOf(TTimer* pItem)
{
    // Through its msecs, so that a new timer's null QTime shows as 0 rather than as empty
    return pItem->isFolder() ? QString() : QTime::fromMSecsSinceStartOfDay(pItem->getTime().msecsSinceStartOfDay()).toString(qsl("hh:mm:ss.zzz"));
}

bool hasKey(const TKey* pItem)
{
    return pItem->getKeyCode() != Qt::Key_unknown && pItem->getKeyCode() != Qt::Key(0);
}

QString keyName(const TKey* pItem)
{
    return hasKey(pItem) ? pItem->mpHost->getKeyUnit()->getKeyName(pItem->getKeyCode(), pItem->getKeyModifiers()) : QString();
}

QString summaryOf(TKey* pItem)
{
    return pItem->isFolder() ? QString() : keyName(pItem);
}

QString summaryOf(TAction* pItem)
{
    return pItem->isFolder() ? QString() : pItem->getCommandButtonDown();
}

template <class T>
THeadlessSession::ScriptItemNode nodeOf(T* pItem)
{
    THeadlessSession::ScriptItemNode node;
    node.id = pItem->getID();
    node.parent = pItem->getParent() ? pItem->getParent()->getID() : 0;
    node.name = pItem->getName();
    node.folder = pItem->isFolder();
    node.enabled = pItem->shouldBeActive();
    node.active = runs(pItem);
    node.package = packageOf(pItem);
    node.error = errorOf(pItem);
    node.summary = summaryOf(pItem);
    return node;
}

template <class T>
void appendShown(Host& host, T* pItem, QList<THeadlessSession::ScriptItemNode>& nodes)
{
    if (!shown(host, pItem)) {
        return;
    }
    nodes.append(nodeOf(pItem));
    for (auto* pChild : *pItem->getChildrenList()) {
        appendShown(host, static_cast<T*>(pChild), nodes);
    }
}

template <class T>
QList<THeadlessSession::ScriptItemNode> shownItems(Host& host)
{
    QList<THeadlessSession::ScriptItemNode> nodes;
    for (T* pItem : rootItems<T>(host)) {
        appendShown(host, pItem, nodes);
    }
    return nodes;
}

QVariantMap fieldsOf(TTrigger* pItem)
{
    QVariantList patterns;
    const QStringList& texts = pItem->getPatternsList();
    const QList<int> kinds = pItem->getRegexCodePropertyList();
    for (qsizetype i = 0; i < texts.size() && i < kinds.size(); ++i) {
        patterns.append(QVariantMap{{qsl("text"), texts.at(i)}, {qsl("type"), patternTypes().value(kinds.at(i), patternTypes().constFirst())}});
    }
    return {{qsl("patterns"), patterns},
            {qsl("command"), pItem->getCommand()},
            // As the editor shows it: -1 for a trigger of one line
            {qsl("lineDelta"), pItem->isMultiline() ? pItem->getConditionLineDelta() : -1},
            {qsl("matchAll"), pItem->mPerlSlashGOption},
            {qsl("filter"), pItem->mFilterTrigger},
            {qsl("fireLength"), pItem->mStayOpen},
            {qsl("sound"), pItem->mSoundTrigger},
            {qsl("soundFile"), pItem->mSoundFile},
            {qsl("highlight"), pItem->isColorizerTrigger()},
            {qsl("highlightFg"), colorText(pItem->getFgColor())},
            {qsl("highlightBg"), colorText(pItem->getBgColor())}};
}

QVariantMap fieldsOf(TAlias* pItem)
{
    return {{qsl("pattern"), pItem->getRegexCode()}, {qsl("command"), pItem->getCommand()}};
}

QVariantMap fieldsOf(TScript* pItem)
{
    return {{qsl("eventHandlers"), QVariant(pItem->getEventHandlerList())}};
}

QVariantMap fieldsOf(TTimer* pItem)
{
    return {{qsl("command"), pItem->getCommand()}, {qsl("time"), pItem->getTime().msecsSinceStartOfDay()}, {qsl("offset"), pItem->isOffsetTimer()}};
}

QVariantMap fieldsOf(TKey* pItem)
{
    return {{qsl("command"), pItem->getCommand()},
            // 0 for none, which Qt::Key_unknown is in the profile
            {qsl("key"), hasKey(pItem) ? static_cast<int>(pItem->getKeyCode()) : 0},
            {qsl("modifiers"), static_cast<int>(pItem->getKeyModifiers().toInt())},
            {qsl("keyName"), keyName(pItem)}};
}

QVariantMap fieldsOf(TAction* pItem)
{
    return {{qsl("commandDown"), pItem->getCommandButtonDown()},
            {qsl("commandUp"), pItem->getCommandButtonUp()},
            {qsl("pushDown"), pItem->isPushDownButton()},
            // The 1 no bar is drawn at as the top, as the editor's box for it shows it, and any unknown place, which
            // the box leaves blank, as the top its save makes it
            {qsl("location"), barLocations().value(pItem->mLocation == 1 ? 0 : pItem->mLocation, barLocations().constFirst())},
            {qsl("orientation"), barOrientations().at(pItem->mOrientation == 1 ? 1 : 0)},
            {qsl("columns"), std::max(1, pItem->getButtonColumns())},
            {qsl("css"), pItem->css}};
}

template <class T>
QVariantMap itemFields(T* pItem)
{
    QVariantMap fields = fieldsOf(pItem);
    const THeadlessSession::ScriptItemNode node = nodeOf(pItem);
    fields.insert(qsl("id"), node.id);
    fields.insert(qsl("parent"), node.parent);
    fields.insert(qsl("name"), node.name);
    fields.insert(qsl("folder"), node.folder);
    fields.insert(qsl("enabled"), node.enabled);
    fields.insert(qsl("active"), node.active);
    fields.insert(qsl("package"), node.package);
    fields.insert(qsl("error"), node.error);
    fields.insert(qsl("summary"), node.summary);
    fields.insert(qsl("script"), pItem->getScript());
    return fields;
}

// As the editor's save: a new item that compiled runs, unless the emergency stop is on, whose resume starts it
template <class T>
void startIfNew(Host& host, T* pItem, const bool heedEmergencyStop)
{
    if (pItem->state() && pItem->checkIfNew()) {
        if (pItem->shouldBeActive() && !(heedEmergencyStop && host.mEmergencyStop)) {
            pItem->setIsActive(true);
        }
        pItem->unmarkAsNew();
    }
}

void saveItem(Host& host, TTrigger* pItem, const QVariantMap& fields)
{
    QStringList patterns;
    QList<int> kinds;
    const QVariantList entries = fields.value(qsl("patterns")).toList();
    for (const QVariant& entry : entries) {
        const QVariantMap pattern = entry.toMap();
        const QString text = pattern.value(qsl("text")).toString();
        const int kind = patternTypes().indexOf(pattern.value(qsl("type")).toString());
        if (text.isEmpty() && kind != REGEX_PROMPT && kind != REGEX_LINE_SPACER) {
            continue;
        }
        patterns << text;
        kinds << kind;
    }
    const int lineDelta = fields.value(qsl("lineDelta")).toInt();
    pItem->setName(fields.value(qsl("name")).toString().trimmed());
    pItem->setCommand(fields.value(qsl("command")).toString());
    pItem->setRegexCodeList(patterns, kinds);
    pItem->setScript(fields.value(qsl("script")).toString());
    pItem->setIsMultiline(lineDelta > -1 && patterns.size() > 1);
    pItem->mPerlSlashGOption = fields.value(qsl("matchAll")).toBool();
    pItem->mFilterTrigger = fields.value(qsl("filter")).toBool();
    if (lineDelta >= 0) {
        pItem->setConditionLineDelta(lineDelta);
    }
    pItem->mStayOpen = fields.value(qsl("fireLength")).toInt();
    pItem->mSoundTrigger = fields.value(qsl("sound")).toBool();
    pItem->setSound(fields.value(qsl("soundFile")).toString());
    const QString foreground = fields.value(qsl("highlightFg")).toString();
    const QString background = fields.value(qsl("highlightBg")).toString();
    pItem->setColorizerFgColor(foreground.isEmpty() ? QColor(QColorConstants::Transparent) : QColor(foreground));
    pItem->setColorizerBgColor(background.isEmpty() ? QColor(QColorConstants::Transparent) : QColor(background));
    pItem->setIsColorizerTrigger(fields.value(qsl("highlight")).toBool());
    if (pItem->state()) {
        startIfNew(host, pItem, true);
    } else {
        pItem->setIsActive(false);
    }
}

void saveItem(Host& host, TAlias* pItem, const QVariantMap& fields)
{
    const QString pattern = fields.value(qsl("pattern")).toString();
    QString name = fields.value(qsl("name")).toString().trimmed();
    if (name.isEmpty()) {
        name = pattern.trimmed();
    }
    pItem->setName(name);
    pItem->setCommand(fields.value(qsl("command")).toString());
    pItem->setRegexCode(pattern);
    pItem->setScript(fields.value(qsl("script")).toString());
    startIfNew(host, pItem, true);
}

void saveItem(Host& host, TScript* pItem, const QVariantMap& fields)
{
    pItem->setName(fields.value(qsl("name")).toString().trimmed());
    pItem->setEventHandlerList(fields.value(qsl("eventHandlers")).toStringList());
    pItem->setScript(fields.value(qsl("script")).toString());
    pItem->compileAll();
    host.getTriggerUnit()->doCleanup();
    startIfNew(host, pItem, false);
    // A script that uninstalled its own package as it ran is deleted here, so pItem may be gone after this
    host.getScriptUnit()->doCleanup();
}

void saveItem(Host& host, TTimer* pItem, const QVariantMap& fields)
{
    const QTime time = QTime::fromMSecsSinceStartOfDay(fields.value(qsl("time")).toInt());
    pItem->setName(fields.value(qsl("name")).toString().trimmed());
    // setTime() stops the QTimer, so even an unchanged time would end the countdown
    if (pItem->getTime() != time) {
        pItem->setTime(time);
    }
    pItem->setCommand(fields.value(qsl("command")).toString());
    pItem->setScript(fields.value(qsl("script")).toString());
    pItem->validateTime();
    // As the editor's save: one that is switched on carries on, or starts, but not during the emergency stop, whose
    // resume starts it; an offset timer waits for the timer it is in
    if (!pItem->isFolder() && !pItem->isOffsetTimer() && pItem->shouldBeActive() && !host.mEmergencyStop) {
        pItem->stayActive();
    }
}

void saveItem(Host& host, TKey* pItem, const QVariantMap& fields)
{
    const int key = fields.value(qsl("key")).toInt();
    pItem->setKeyCode(key ? key : -1);
    pItem->setKeyModifiers(fields.value(qsl("modifiers")).toInt());
    QString name = fields.value(qsl("name")).toString().trimmed();
    // As the editor names one given no name: by its key, else as it was
    if (name.isEmpty() && !pItem->isFolder()) {
        name = keyName(pItem);
    }
    if (name.isEmpty()) {
        name = pItem->getName();
    }
    pItem->setName(name);
    pItem->setCommand(fields.value(qsl("command")).toString());
    pItem->setScript(fields.value(qsl("script")).toString());
    pItem->validateKeyBinding();
    // A new one runs from its first save that compiled and has a key, as the editor's does, but not during the
    // emergency stop, whose resume starts it
    if (pItem->state() && pItem->shouldBeActive() && !pItem->isActive() && !host.mEmergencyStop) {
        pItem->setIsActive(true);
    }
}

void saveItem(Host& host, TAction* pItem, const QVariantMap& fields)
{
    Q_UNUSED(host)
    const int location = barLocations().indexOf(fields.value(qsl("location")).toString());
    const int orientation = barOrientations().indexOf(fields.value(qsl("orientation")).toString());
    const QString css = fields.value(qsl("css")).toString();
    const bool barChanged = pItem->mLocation != location || pItem->mOrientation != orientation || pItem->css != css;
    pItem->setName(fields.value(qsl("name")).toString().trimmed());
    pItem->setScript(fields.value(qsl("script")).toString());
    pItem->setCommandButtonDown(fields.value(qsl("commandDown")).toString());
    pItem->setCommandButtonUp(fields.value(qsl("commandUp")).toString());
    pItem->setIsPushDownButton(fields.value(qsl("pushDown")).toBool());
    pItem->mLocation = location;
    pItem->mOrientation = orientation;
    pItem->setIsActive(pItem->shouldBeActive());
    pItem->setButtonColumns(fields.value(qsl("columns")).toInt());
    pItem->mUseCustomLayout = false;
    pItem->css = css;
    // As the editor's save: a bar that is off is not raised for it, and one whose place or style changed is drawn again
    if (!pItem->shouldBeActive()) {
        pItem->setDataSaved();
    }
    if (barChanged) {
        pItem->setDataChanged();
    }
}

// As the editor's checkbox
template <class T>
void switchItem(Host&, T* pItem, const bool enabled)
{
    pItem->setIsActive(enabled);
}

void switchItem(Host&, TTimer* pItem, const bool enabled)
{
    const bool offset = pItem->isOffsetTimer();
    if (offset) {
        pItem->setShouldBeActive(enabled);
    } else {
        pItem->setIsActive(enabled);
    }
    if (!enabled) {
        pItem->disableTimer(pItem->getID());
        return;
    }
    pItem->enableTimer(pItem->getID());
    if (offset) {
        // The timer it is in arms it as it fires, so it must not count down from being switched on
        pItem->stop();
    }
}

// A script switched off when the profile loaded has not run yet, so switching it on runs it
void switchItem(Host& host, TScript* pItem, const bool enabled)
{
    pItem->setIsActive(enabled);
    if (pItem->isActive()) {
        host.getScriptUnit()->compileSwitchedOn(pItem);
    }
}

void switchItem(Host&, TAction* pItem, const bool enabled)
{
    pItem->setIsActive(enabled);
    pItem->setDataChanged();
}

// As the editor's add makes one, in its order
template <class T>
T* newItem(Host& host, T* pParent, const bool folder, const QString& name)
{
    T* pItem = nullptr;
    if constexpr (std::is_same_v<T, TTrigger>) {
        pItem = pParent ? new TTrigger(pParent, &host) : new TTrigger(name, {}, {}, false, &host);
        pItem->setName(name);
        pItem->setRegexCodeList({}, {}, false);
    } else if constexpr (std::is_same_v<T, TAlias>) {
        pItem = pParent ? new TAlias(pParent, &host) : new TAlias(name, &host);
        pItem->setName(name);
        pItem->setCommand(QString());
        pItem->setRegexCode(QString());
    } else if constexpr (std::is_same_v<T, TScript>) {
        pItem = pParent ? new TScript(pParent, &host) : new TScript(name, &host);
        pItem->setName(name);
    } else if constexpr (std::is_same_v<T, TTimer>) {
        pItem = pParent ? new TTimer(pParent, &host) : new TTimer(name, QTime(), &host);
        pItem->setName(name);
        pItem->setCommand(QString());
    } else if constexpr (std::is_same_v<T, TKey>) {
        pItem = pParent ? new TKey(pParent, &host) : new TKey(name, &host);
        pItem->setName(name);
        pItem->setKeyCode(Qt::Key_unknown);
        pItem->setKeyModifiers(Qt::NoModifier);
    } else {
        pItem = pParent ? new TAction(pParent, &host) : new TAction(name, &host);
        pItem->setName(name);
        pItem->setCommandButtonUp(QString());
        pItem->setCommandButtonDown(QString());
        pItem->setIsPushDownButton(false);
        // Where the GUI's add and its editor's first save leave a toolbar: at the top, vertical. Not the 1 that add
        // gives mLocation, which no strip is drawn for, and which that save makes the top's 0.
        pItem->mLocation = 0;
        pItem->mOrientation = 1;
    }
    pItem->setScript(QString());
    pItem->setIsFolder(folder);
    pItem->setIsActive(false);
    // A new timer or button is left switched off, as the editor leaves it
    if constexpr (!std::is_same_v<T, TTimer> && !std::is_same_v<T, TAction>) {
        pItem->setShouldBeActive(true);
    }
    if constexpr (std::is_same_v<T, TTrigger>) {
        pItem->setIsMultiline(false);
        pItem->mStayOpen = 0;
        pItem->setConditionLineDelta(0);
        pItem->registerTrigger();
    } else if constexpr (std::is_same_v<T, TAlias>) {
        pItem->registerAlias();
    } else if constexpr (std::is_same_v<T, TScript>) {
        pItem->registerScript();
    } else if constexpr (std::is_same_v<T, TTimer>) {
        host.getTimerUnit()->registerTimer(pItem);
    } else if constexpr (std::is_same_v<T, TKey>) {
        pItem->registerKey();
    } else {
        pItem->registerAction();
        pItem->setDataSaved();
    }
    return pItem;
}

QString noItem(const int id)
{
    //: Error from a frontend with no window that was asked for a trigger, alias, script, timer, key or button by an id the profile does not have, or has only for one a script made for a while, which the script editor does not show
    return THeadlessSession::tr("There is no item %1 of that kind.").arg(id);
}

QString noFolder(const int id)
{
    //: Error from a frontend with no window that was asked to put a trigger, alias, script, timer, key or button in a folder by an id that is not one of that kind's folders
    return THeadlessSession::tr("There is no folder %1 of that kind.").arg(id);
}

QString moduleFolderPinned()
{
    //: Error from a frontend with no window that was asked to move or delete the folder a module's triggers, aliases, scripts, timers, keys or buttons came in, which the script editor keeps where the module put it
    return THeadlessSession::tr("A module's own folder stays where the module put it; uninstall the module to remove it.");
}

} // namespace

QList<THeadlessSession::ScriptItemNode> THeadlessSession::scriptItems(const ScriptItemKind kind) const
{
    if (!mpHost) {
        return {};
    }
    switch (kind) {
    case ScriptItemKind::trigger:
        return shownItems<TTrigger>(*mpHost);
    case ScriptItemKind::alias:
        return shownItems<TAlias>(*mpHost);
    case ScriptItemKind::script:
        return shownItems<TScript>(*mpHost);
    case ScriptItemKind::timer:
        return shownItems<TTimer>(*mpHost);
    case ScriptItemKind::key:
        return shownItems<TKey>(*mpHost);
    case ScriptItemKind::button:
        break;
    }
    return shownItems<TAction>(*mpHost);
}

namespace {

using Field = THeadlessSession::ScriptSearchField;

// What the editor's search finds, as dlgTriggerEditor::findSearchMatch() finds it
class ScriptSearch
{
public:
    ScriptSearch(const QString& text, const bool caseSensitive, const bool wholeWord, const int limit)
    : mText(text)
    , mCase(caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive)
    , mLimit(limit)
    {
        if (wholeWord) {
            mWord = utils::wholeWordSearch(text, caseSensitive);
        }
    }

    template <class T>
    void searchShown(Host& host, const Kind kind)
    {
        for (T* pItem : rootItems<T>(host)) {
            searchTree(host, kind, pItem);
        }
    }

    QList<THeadlessSession::ScriptSearchMatch> mMatches;
    bool mMore = false;

private:
    template <class T>
    void searchTree(Host& host, const Kind kind, T* pItem)
    {
        if (mMore || !shown(host, pItem)) {
            return;
        }
        mKind = kind;
        mId = pItem->getID();
        mName = pItem->getName();
        once(Field::name, mName);
        searchFields(pItem);
        lines(Field::lua, pItem->getScript());
        for (auto* pChild : *pItem->getChildrenList()) {
            searchTree(host, kind, static_cast<T*>(pChild));
        }
    }

    void searchFields(TTrigger* pItem)
    {
        once(Field::command, pItem->getCommand());
        const QStringList& patterns = pItem->getPatternsList();
        for (int i = 0; i < patterns.size(); ++i) {
            every(Field::pattern, i, patterns.at(i));
        }
    }

    void searchFields(TAlias* pItem)
    {
        once(Field::command, pItem->getCommand());
        once(Field::pattern, pItem->getRegexCode());
    }

    void searchFields(TScript* pItem)
    {
        const QStringList handlers = pItem->getEventHandlerList();
        for (int i = 0; i < handlers.size(); ++i) {
            every(Field::event, i, handlers.at(i));
        }
    }

    void searchFields(TTimer* pItem) { once(Field::command, pItem->getCommand()); }

    void searchFields(TKey* pItem) { once(Field::command, pItem->getCommand()); }

    void searchFields(TAction* pItem)
    {
        once(pItem->isPushDownButton() ? Field::commandDown : Field::command, pItem->getCommandButtonDown());
        if (pItem->isPushDownButton()) {
            once(Field::commandUp, pItem->getCommandButtonUp());
        }
        lines(Field::css, pItem->css);
    }

    int find(const QString& haystack, const int from) const
    {
        if (mText.isEmpty()) {
            return -1;
        }
        if (mWord.pattern().isEmpty()) {
            return haystack.indexOf(mText, from, mCase);
        }
        return utils::wholeWordSearchMatch(mWord, haystack, from);
    }

    void add(const Field field, const int index, const QString& text, const int start)
    {
        if (mMatches.size() >= mLimit) {
            mMore = true;
            return;
        }
        mMatches.append({mKind, mId, mName, field, index, text, start});
    }

    // The editor gives a name, a command and an alias's pattern one result, however often the text is in it
    void once(const Field field, const QString& text)
    {
        if (const int start = find(text, 0); start != -1) {
            add(field, 0, text, start);
        }
    }

    void every(const Field field, const int index, const QString& text)
    {
        for (int start = find(text, 0); start != -1 && !mMore; start = find(text, start + 1)) {
            add(field, index, text, start);
        }
    }

    void lines(const Field field, const QString& text)
    {
        // Most Lua holds no match, and splitting it into lines costs more than one look at it whole
        if (find(text, 0) == -1) {
            return;
        }
        const QStringList textLines = text.split(QLatin1Char('\n'));
        for (int i = 0; i < textLines.size() && !mMore; ++i) {
            every(field, i, textLines.at(i));
        }
    }

    const QString mText;
    const Qt::CaseSensitivity mCase;
    const int mLimit;
    QRegularExpression mWord;
    Kind mKind = Kind::trigger;
    int mId = 0;
    QString mName;
};

} // namespace

QList<THeadlessSession::ScriptSearchMatch> THeadlessSession::searchScriptItems(const QString& text, const bool caseSensitive, const bool wholeWord, const int limit, bool& more) const
{
    more = false;
    if (!mpHost) {
        return {};
    }
    ScriptSearch search(text, caseSensitive, wholeWord, limit);
    search.searchShown<TTrigger>(*mpHost, Kind::trigger);
    search.searchShown<TAlias>(*mpHost, Kind::alias);
    search.searchShown<TScript>(*mpHost, Kind::script);
    search.searchShown<TAction>(*mpHost, Kind::button);
    search.searchShown<TTimer>(*mpHost, Kind::timer);
    search.searchShown<TKey>(*mpHost, Kind::key);
    more = search.mMore;
    return search.mMatches;
}

namespace {

THeadlessSession::VariableType variableType(const int luaType)
{
    using Type = THeadlessSession::VariableType;
    switch (luaType) {
    case LUA_TBOOLEAN:
        return Type::boolean;
    case LUA_TNUMBER:
        return Type::number;
    case LUA_TSTRING:
        return Type::string;
    case LUA_TTABLE:
        return Type::table;
    case LUA_TFUNCTION:
        return Type::function;
    default:
        return Type::other;
    }
}

} // namespace

THeadlessSession::VariableListing THeadlessSession::variables(const QList<VariableKey>& path, const bool showHidden)
{
    VariableListing listing;
    if (!usable()) {
        return listing;
    }
    LuaInterface* lua = mpHost->getLuaInterface();
    // Read afresh each time, as the Variables view does when it is shown: the next walk, a profile save's among them,
    // frees the TVars of this one
    lua->getVars(false);
    VarUnit* varUnit = lua->getVarUnit();
    TVar* table = varUnit->getBase();
    for (const VariableKey& key : path) {
        const QList<TVar*> members = table->getChildren(false);
        const auto member = std::find_if(members.cbegin(), members.cend(), [&key](TVar* var) {
            return var->getValueType() == LUA_TTABLE && var->getName() == key.name && variableType(var->getKeyType()) == key.keyType;
        });
        if (member == members.cend()) {
            //: Error from a frontend with no window that asked for the members of a Lua table that is not there, or no longer
            mErrorString = tr("There is no such table.");
            return listing;
        }
        table = *member;
    }
    listing.found = true;
    for (TVar* var : table->getChildren(true)) {
        const bool hidden = varUnit->isHidden(var);
        if (hidden && !showHidden) {
            ++listing.hiddenLeftOut;
            continue;
        }
        Variable variable{.key = {var->getName(), variableType(var->getKeyType())}, .type = variableType(var->getValueType()), .hidden = hidden};
        if (variable.type == VariableType::table) {
            const QList<TVar*> members = var->getChildren(false);
            variable.members = members.size();
            variable.membersIndexed = !members.isEmpty() && std::all_of(members.cbegin(), members.cend(), [](TVar* member) {
                return member->getKeyType() == LUA_TNUMBER;
            });
        } else if (variable.type != VariableType::function) {
            variable.value = var->getValue();
        }
        listing.variables.append(variable);
    }
    return listing;
}

namespace {

// The calls below each take the item's own class, so they dispatch on kind once, here
template <class Call>
auto withItemClass(const Kind kind, Call&& call)
{
    switch (kind) {
    case Kind::trigger:
        return call(static_cast<TTrigger*>(nullptr));
    case Kind::alias:
        return call(static_cast<TAlias*>(nullptr));
    case Kind::script:
        return call(static_cast<TScript*>(nullptr));
    case Kind::timer:
        return call(static_cast<TTimer*>(nullptr));
    case Kind::key:
        return call(static_cast<TKey*>(nullptr));
    case Kind::button:
        break;
    }
    return call(static_cast<TAction*>(nullptr));
}

} // namespace

bool THeadlessSession::scriptItem(const ScriptItemKind kind, const int id, QVariantMap& item)
{
    if (!mpHost) {
        //: Error from a frontend with no window that has no open profile to send to
        mErrorString = tr("No profile is open.");
        return false;
    }
    return withItemClass(kind, [&](auto* pClass) {
        using T = std::remove_pointer_t<decltype(pClass)>;
        T* pItem = shownItem<T>(*mpHost, id);
        if (!pItem) {
            mErrorString = noItem(id);
            return false;
        }
        item = itemFields(pItem);
        return true;
    });
}

std::optional<THeadlessSession::LuaProblem> THeadlessSession::checkLua(const ScriptItemKind kind, const QString& code)
{
    lua_State* L = luaL_newstate();
    if (!L) {
        //: Error from a frontend with no window that asked for Lua to be checked as it is typed, when there was not enough memory to do so
        return LuaProblem{0, tr("There is not enough memory to check this Lua.")};
    }
    std::optional<LuaProblem> problem;
    // As TTrigger::compileScript() and its siblings wrap it, where a function body takes no ...
    const QByteArray utf8 = (kind == ScriptItemKind::script ? code : qsl("function f() %1\nend").arg(code)).toUtf8();
    // "=code" names the chunk as is, so a message starts "code:<line>: "
    if (luaL_loadbuffer(L, utf8.constData(), utf8.size(), "=code") != 0) {
        //: Error from a frontend with no window that asked for Lua to be checked as it is typed, when Lua said it does not compile but not why
        const QString message = lua_isstring(L, -1) ? QString::fromUtf8(lua_tostring(L, -1)) : tr("This Lua does not compile.");
        static const QRegularExpression where(qsl("^code:(\\d+): "));
        const QRegularExpressionMatch match = where.match(message);
        problem = match.hasMatch() ? LuaProblem{match.captured(1).toInt(), message.mid(match.capturedLength())} : LuaProblem{0, message};
    }
    lua_close(L);
    return problem;
}

bool THeadlessSession::scriptItemsWritable()
{
    if (!usable()) {
        return false;
    }
    if (mpHost->getTriggerUnit()->processingDepth() || mpHost->getAliasUnit()->processingDepth() || mpHost->getScriptUnit()->processingDepth() || mpHost->getTimerUnit()->processingDepth()
        || mpHost->getKeyUnit()->processingDepth() || mpHost->getActionUnit()->processingDepth()) {
        //: Error from a frontend with no window that was asked to change a trigger, alias, script, timer, key or button while one of them was running
        mErrorString = tr("A trigger, alias, timer, key, button or event handler is running; the profile's items cannot be changed until it returns.");
        return false;
    }
    return true;
}

int THeadlessSession::addScriptItem(const ScriptItemKind kind, const int parent, const int position, const bool folder, const QString& name)
{
    if (!scriptItemsWritable()) {
        return 0;
    }
    return withItemClass(kind, [&](auto* pClass) {
        using T = std::remove_pointer_t<decltype(pClass)>;
        T* pParent = nullptr;
        if (parent) {
            pParent = shownItem<T>(*mpHost, parent);
            if (!pParent || !pParent->isFolder()) {
                mErrorString = noFolder(parent);
                return 0;
            }
        }
        T* pItem = newItem<T>(*mpHost, pParent, folder, name);
        if (const std::optional<int> place = unitPosition<T>(*mpHost, pParent, pItem, position)) {
            reParent(*mpHost, pItem, parent, place);
        }
        redrawBars<T>(*mpHost);
        return pItem->getID();
    });
}

bool THeadlessSession::editScriptItem(const ScriptItemKind kind, const int id, const QVariantMap& fields)
{
    if (!scriptItemsWritable()) {
        return false;
    }
    const QMap<QString, FieldType>& editable = editableFields(kind);
    for (const auto& [name, value] : fields.asKeyValueRange()) {
        if (!editable.contains(name)) {
            //: Error from a frontend with no window that was asked to change a field of a trigger, alias, script, timer, key or button that it does not have or that cannot be changed; %1 is the field's name, which is not translated
            mErrorString = tr("\"%1\" is not a field of that kind that can be changed.").arg(name);
            return false;
        }
        if (!fitsField(editable.value(name), value)) {
            //: Error from a frontend with no window that was given a value of the wrong type for a field of a trigger, alias, script, timer, key or button; %1 is the field's name, which is not translated
            mErrorString = tr("The value given for \"%1\" is not one it takes.").arg(name);
            return false;
        }
    }
    return withItemClass(kind, [&](auto* pClass) {
        using T = std::remove_pointer_t<decltype(pClass)>;
        T* pItem = shownItem<T>(*mpHost, id);
        if (!pItem) {
            mErrorString = noItem(id);
            return false;
        }
        QVariantMap merged = itemFields(pItem);
        for (const auto& [name, value] : fields.asKeyValueRange()) {
            merged.insert(name, value);
        }
        if constexpr (std::is_same_v<T, TAlias>) {
            if (TAlias::substitutionLoops(merged.value(qsl("pattern")).toString(), merged.value(qsl("command")).toString())) {
                //: Error from a frontend with no window that was asked to save an alias whose replacement text would itself match the alias's pattern
                mErrorString = tr("The alias's replacement matches its own pattern, so it would call itself forever.");
                return false;
            }
        }
        if constexpr (std::is_same_v<T, TAction>) {
            // The editor's save leaves one as it is and says nothing
            if (!pItem->mPackageName.isEmpty()) {
                //: Error from a frontend with no window that was asked to change the folder of buttons that a package or module came in, which Mudlet keeps as the package made it
                mErrorString = tr("The folder a package or module's buttons came in cannot be changed.");
                return false;
            }
        }
        const QPointer<THeadlessSession> self(this);
        saveItem(*mpHost, pItem, merged);
        // Saving a script runs its Lua, which may close the profile, or a handler of what it does delete the session
        if (self && mpHost) {
            redrawBars<T>(*mpHost);
        }
        return true;
    });
}

bool THeadlessSession::setScriptItemEnabled(const ScriptItemKind kind, const int id, const bool enabled)
{
    if (!scriptItemsWritable()) {
        return false;
    }
    return withItemClass(kind, [&](auto* pClass) {
        using T = std::remove_pointer_t<decltype(pClass)>;
        T* pItem = shownItem<T>(*mpHost, id);
        if (!pItem) {
            mErrorString = noItem(id);
            return false;
        }
        // The editor's checkbox only flips an item, so one already as asked is left as it is: a running timer keeps
        // its count, and one switched on that cannot run stays switched on
        if (pItem->shouldBeActive() == enabled) {
            if (enabled && !pItem->state()) {
                mErrorString = errorOf(pItem);
                return false;
            }
            return true;
        }
        const QPointer<THeadlessSession> self(this);
        switchItem(*mpHost, pItem, enabled);
        // Switching a script on can run its Lua, which may close the profile, or a handler of what it does delete
        // the session
        if (!self || !mpHost) {
            return true;
        }
        const bool runnable = pItem->state();
        if (!runnable) {
            pItem->setIsActive(false);
        }
        redrawBars<T>(*mpHost);
        if (enabled && !runnable) {
            mErrorString = errorOf(pItem);
            return false;
        }
        return true;
    });
}

bool THeadlessSession::moveScriptItem(const ScriptItemKind kind, const int id, const int parent, const int position)
{
    if (!scriptItemsWritable()) {
        return false;
    }
    return withItemClass(kind, [&](auto* pClass) {
        using T = std::remove_pointer_t<decltype(pClass)>;
        T* pItem = shownItem<T>(*mpHost, id);
        if (!pItem) {
            mErrorString = noItem(id);
            return false;
        }
        if (pItem->mModuleMasterFolder) {
            mErrorString = moduleFolderPinned();
            return false;
        }
        T* pParent = nullptr;
        if (parent) {
            pParent = shownItem<T>(*mpHost, parent);
            if (!pParent || !pParent->isFolder()) {
                mErrorString = noFolder(parent);
                return false;
            }
            for (const T* pAncestor = pParent; pAncestor; pAncestor = pAncestor->getParent()) {
                if (pAncestor == pItem) {
                    //: Error from a frontend with no window that was asked to move a folder of triggers, aliases, scripts, timers, keys or buttons into itself or into a folder inside it
                    mErrorString = tr("A folder cannot be moved into itself or into a folder inside it.");
                    return false;
                }
            }
        }
        const QPointer<THeadlessSession> self(this);
        reParent(*mpHost, pItem, parent, unitPosition<T>(*mpHost, pParent, pItem, position));
        // A script moved out of a folder switched off runs, which may close the profile, or a handler of what it does
        // delete the session
        if (self && mpHost) {
            redrawBars<T>(*mpHost);
        }
        return true;
    });
}

bool THeadlessSession::deleteScriptItem(const ScriptItemKind kind, const int id)
{
    if (!scriptItemsWritable()) {
        return false;
    }
    return withItemClass(kind, [&](auto* pClass) {
        using T = std::remove_pointer_t<decltype(pClass)>;
        T* pItem = shownItem<T>(*mpHost, id);
        if (!pItem) {
            mErrorString = noItem(id);
            return false;
        }
        if (pItem->mModuleMasterFolder) {
            mErrorString = moduleFolderPinned();
            return false;
        }
        delete pItem;
        redrawBars<T>(*mpHost);
        return true;
    });
}

namespace {

// As luaO_chunkid() names the chunk an item's Lua compiles to: the first line of "word: name", cut to fit LUA_IDSIZE
// with "..." after it. It cuts bytes, so it can split a character.
QString chunkOf(const QString& word, const QString& name)
{
    const QByteArray source = qsl("%1: %2").arg(word, name).toUtf8();
    constexpr qsizetype room = LUA_IDSIZE - qsizetype(sizeof(" [string \"...\"] "));
    qsizetype length = 0;
    while (length < source.size() && source.at(length) != '\n' && source.at(length) != '\r') {
        ++length;
    }
    length = std::min(length, room);
    return length == source.size() ? QString::fromUtf8(source) : QString::fromUtf8(source.left(length).append("..."));
}

template <class T>
void findNamed(Host& host, T* pItem, const QString& word, const QString& chunk, const QString& stem, QList<T*>& found)
{
    if (!shown(host, pItem)) {
        return;
    }
    // A folder's Lua runs as an item's does, and an item without Lua has nothing in its chunk that can raise
    if (!pItem->getScript().isEmpty() && pItem->getName().startsWith(stem) && chunkOf(word, pItem->getName()) == chunk) {
        found.append(pItem);
    }
    for (auto* pChild : *pItem->getChildrenList()) {
        findNamed(host, static_cast<T*>(pChild), word, chunk, stem, found);
    }
}

template <class T>
T* onlyItemOfChunk(Host& host, const QString& word, const QString& chunk)
{
    // What a chunk keeps of the name, so that most items are passed over without working out their chunk
    QString stem = chunk.mid(word.size() + 2);
    if (stem.endsWith(QLatin1String("..."))) {
        stem.chop(3);
    }
    while (stem.endsWith(QChar::ReplacementCharacter)) {
        stem.chop(1);
    }
    QList<T*> found;
    for (T* pItem : rootItems<T>(host)) {
        findNamed(host, pItem, word, chunk, stem, found);
    }
    return found.size() == 1 ? found.first() : nullptr;
}

} // namespace

THeadlessSession::ErrorConsoleEntry THeadlessSession::errorConsoleEntryOf(const QString& object, const QString& function, const QString& event, const QString& message, const bool debug) const
{
    ErrorConsoleEntry entry{debug, object, function, event, message};
    entry.msecs = QDateTime::currentMSecsSinceEpoch();
    if (debug || !mpHost) {
        return entry;
    }
    // A trigger's, alias's, timer's, key's or button's Lua function is named for its id, unlike its chunk, whose name
    // two items may share
    static const QRegularExpression functionOfItem(qsl(R"(^(Trigger|Alias|Timer|Key|Action)(\d+)$)"));
    static const QRegularExpression chunkLine(qsl(R"re(\[string "((Trigger|Alias|Script|Timer|Key|Button): .*?)"\]:(\d+):)re"));
    static const QMap<QString, Kind> kindOfWord{{qsl("Trigger"), Kind::trigger},
                                                {qsl("Alias"), Kind::alias},
                                                {qsl("Script"), Kind::script},
                                                {qsl("Timer"), Kind::timer},
                                                {qsl("Key"), Kind::key},
                                                {qsl("Action"), Kind::button},
                                                {qsl("Button"), Kind::button}};
    const QRegularExpressionMatch chunk = chunkLine.match(message);
    const std::optional<Kind> chunkKind = chunk.hasMatch() ? std::optional(kindOfWord.value(chunk.captured(2))) : std::nullopt;
    if (const QRegularExpressionMatch match = functionOfItem.match(function); match.hasMatch()) {
        const Kind kind = kindOfWord.value(match.captured(1));
        const int id = match.captured(2).toInt();
        withItemClass(kind, [&](auto* pClass) {
            using T = std::remove_pointer_t<decltype(pClass)>;
            if (T* pItem = shownItem<T>(*mpHost, id)) {
                entry.kind = kind;
                entry.id = id;
                // The function may have called one in another item's chunk, so the line is only its own when no
                // other item's chunk has the same name
                if (chunkKind == kind && onlyItemOfChunk<T>(*mpHost, chunk.captured(2), chunk.captured(1)) == pItem) {
                    entry.line = chunk.captured(3).toInt();
                }
            }
            return true;
        });
        return entry;
    }
    if (!chunkKind) {
        return entry;
    }
    withItemClass(*chunkKind, [&](auto* pClass) {
        using T = std::remove_pointer_t<decltype(pClass)>;
        if (T* pItem = onlyItemOfChunk<T>(*mpHost, chunk.captured(2), chunk.captured(1))) {
            entry.kind = *chunkKind;
            entry.id = pItem->getID();
            entry.line = chunk.captured(3).toInt();
        }
        return true;
    });
    return entry;
}

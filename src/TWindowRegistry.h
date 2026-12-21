#ifndef MUDLET_TWINDOWREGISTRY_H
#define MUDLET_TWINDOWREGISTRY_H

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

#include <QFont>
#include <QMap>
#include <QRect>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>

#include <optional>

class TConsoleModel;
class TLabelModel;

// Host's index of named windows (kind and model by name), so the core needs no Qt Widgets to ask.
// Entries are NON-OWNING: each model belongs to its view object (TLabel, TConsole), which must register
// where it creates the widget and deregister where it destroys it. TMainConsole's widget maps stay the
// view's only way to reach a widget by name.
class TWindowRegistry
{
public:
    // TConsole::ConsoleType is widget-side, so the kind is recorded here. Other leaves it to
    // Host::windowType(), not registration, to decide what an impossible type means.
    enum class SubConsoleKind { MiniConsole, UserWindow, Buffer, Other };

    void registerLabel(const QString& name, TLabelModel* pModel) { mLabels.insert(name, pModel); }

    // Identity-checked: TMainConsole::deleteLabel() defers the delete, so the name can be registered again
    // before the old TLabel's destructor runs, which must not evict the replacement.
    void deregisterLabel(const QString& name, const TLabelModel* pModel)
    {
        if (mLabels.value(name) == pModel) {
            mLabels.remove(name);
            mMakers[MadeKind::Label].remove(name);
        }
    }

    bool hasLabel(const QString& name) const { return mLabels.contains(name); }
    TLabelModel* labelModel(const QString& name) { return mLabels.value(name); }
    const TLabelModel* labelModel(const QString& name) const { return mLabels.value(name); }
    QList<TLabelModel*> labelModels() const { return mLabels.values(); }

    void registerSubConsole(const QString& name, TConsoleModel* pModel, const SubConsoleKind kind) { mSubConsoles.insert(name, {pModel, kind}); }

    // Identity-checked like deregisterLabel(): sub-console deletes are deferred too.
    void deregisterSubConsole(const QString& name, const TConsoleModel* pModel)
    {
        if (mSubConsoles.value(name).pModel == pModel) {
            mSubConsoles.remove(name);
            mMakers[MadeKind::SubConsole].remove(name);
        }
    }

    bool hasSubConsole(const QString& name) const { return mSubConsoles.contains(name); }
    TConsoleModel* subConsoleModel(const QString& name) const { return mSubConsoles.value(name).pModel; }

    // A user window's is its dock's. Written by the view as Qt moves or resizes the widget.
    void setSubConsoleGeometry(const QString& name, const QRect& geometry)
    {
        if (auto it = mSubConsoles.find(name); it != mSubConsoles.end()) {
            it->geometry = geometry;
        }
    }

    std::optional<QRect> subConsoleGeometry(const QString& name) const
    {
        const auto it = mSubConsoles.constFind(name);
        if (it == mSubConsoles.constEnd()) {
            return {};
        }
        return {it->geometry};
    }

    // A user window's is its dock's. As QWidget::isVisibleTo() the main console, written by the view.
    void setSubConsoleVisible(const QString& name, const bool visible)
    {
        if (auto it = mSubConsoles.find(name); it != mSubConsoles.end()) {
            it->visible = visible;
        }
    }

    std::optional<bool> subConsoleVisible(const QString& name) const
    {
        const auto it = mSubConsoles.constFind(name);
        if (it == mSubConsoles.constEnd()) {
            return {};
        }
        return {it->visible};
    }

    std::optional<SubConsoleKind> subConsoleKind(const QString& name) const
    {
        const auto it = mSubConsoles.constFind(name);
        if (it == mSubConsoles.constEnd()) {
            return {};
        }
        return {it->kind};
    }

    // A copy, so callers such as Host::closeChildren() can remove entries while walking it.
    QStringList subConsoleNames() const { return QStringList(mSubConsoles.keys()); }

    // Core asks whether a name has a dock (a user window, not a miniconsole), how big its console is, and
    // the dock's title and style sheet.
    void registerDockWidget(const QString& name) { mDockWidgets.insert(name, DockEntry()); }

    // Not identity-checked: nothing deregisters a dock from its destructor, so removal happens as the view
    // drops it from its own map and a stale deregistration can't evict a replacement.
    void deregisterDockWidget(const QString& name) { mDockWidgets.remove(name); }

    bool hasDockWidget(const QString& name) const { return mDockWidgets.contains(name); }

    // Written by the view as Qt resizes the dock's console.
    void setUserWindowSize(const QString& name, const QSize& size)
    {
        if (auto it = mDockWidgets.find(name); it != mDockWidgets.end()) {
            it->consoleSize = size;
        }
    }

    // Mid-switch the dock can be a few pixels wide, which nothing can be laid out in - answer the last
    // size a caller was given instead. Cached as it is asked rather than as the view writes it, as the
    // view also writes the sizes the dock passes through while it is laid out.
    std::optional<QSize> userWindowSize(const QString& name) const
    {
        const auto it = mDockWidgets.constFind(name);
        if (it == mDockWidgets.constEnd()) {
            return {};
        }
        const int minValidWidth = 50;
        if (it->consoleSize.width() < minValidWidth) {
            return {mAnsweredUserWindowSizes.value(name, it->consoleSize)};
        }
        mAnsweredUserWindowSizes[name] = it->consoleSize;
        return {it->consoleSize};
    }

    // Written by the view each time it sets them.
    void setUserWindowTitle(const QString& name, const QString& title)
    {
        if (auto it = mDockWidgets.find(name); it != mDockWidgets.end()) {
            it->title = title;
        }
    }

    std::optional<QString> userWindowTitle(const QString& name) const
    {
        const auto it = mDockWidgets.constFind(name);
        if (it == mDockWidgets.constEnd()) {
            return {};
        }
        return {it->title};
    }

    void setUserWindowStyleSheet(const QString& name, const QString& styleSheet)
    {
        if (auto it = mDockWidgets.find(name); it != mDockWidgets.end()) {
            it->styleSheet = styleSheet;
        }
    }

    std::optional<QString> userWindowStyleSheet(const QString& name) const
    {
        const auto it = mDockWidgets.constFind(name);
        if (it == mDockWidgets.constEnd()) {
            return {};
        }
        return {it->styleSheet};
    }

    // Apart from deregisterDockWidget(): a profile reset drops the docks but keeps what was answered for them.
    void forgetUserWindowSize(const QString& name) { mAnsweredUserWindowSizes.remove(name); }

    // TConsole::getMainWindowSize()'s answer, written by the view as anything it depends on changes.
    void setMainWindowSize(const QSize& size) { mMainWindowSize = size; }
    QSize mainWindowSize() const { return mMainWindowSize; }

    // Name only, bar command line and text box state: core asks just whether a name exists and its kind.
    // Three containers as the name spaces are independent; a name in several resolves in declaration order.
    void registerScrollBox(const QString& name) { mScrollBoxes.insert(name); }
    void deregisterScrollBox(const QString& name)
    {
        mScrollBoxes.remove(name);
        mMakers[MadeKind::ScrollBox].remove(name);
        forgetPlainWindowState(name);
    }
    bool hasScrollBox(const QString& name) const { return mScrollBoxes.contains(name); }

    void registerCommandLine(const QString& name) { mCommandLines.insert(name, CommandLineEntry()); }

    // Not identity-checked, like docks. The view's destroyed() handlers drop these by widget identity,
    // so they only name a name the dying widget still holds.
    void deregisterCommandLine(const QString& name)
    {
        mCommandLines.remove(name);
        mMakers[MadeKind::CommandLine].remove(name);
        forgetPlainWindowState(name);
    }
    bool hasCommandLine(const QString& name) const { return mCommandLines.contains(name); }
    // The view pushes every change, so script edits read back synchronously.
    void setCommandLineText(const QString& name, const QString& text)
    {
        if (auto it = mCommandLines.find(name); it != mCommandLines.end()) {
            it->text = text;
        }
    }
    void setMainCommandLineText(const QString& text) { mMainCommandLine.text = text; }
    // Overwritten before it goes, as it may hold a password typed ahead of its prompt
    void wipeMainCommandLineText()
    {
        mMainCommandLine.text.fill(QChar::Null);
        mMainCommandLine.text.clear();
    }
    // An empty name or "main" is the main command line, as getCmdLine() resolves them.
    std::optional<QString> commandLineText(const QString& name) const
    {
        if (const CommandLineEntry* pEntry = commandLine(name)) {
            return pEntry->text;
        }
        return {};
    }
    // Written by the view each time it sets one.
    void setCommandLineStyleSheet(const QString& name, const QString& styleSheet)
    {
        if (auto it = mCommandLines.find(name); it != mCommandLines.end()) {
            it->styleSheet = styleSheet;
        }
    }
    void setMainCommandLineStyleSheet(const QString& styleSheet) { mMainCommandLine.styleSheet = styleSheet; }
    // The packages whose code set the main command line's sheet last, as for lookSetters()
    void setMainCommandLineStyleSheetSetters(const QStringList& packages) { mMainCommandLineStyleSheetSetters = packages; }
    QStringList mainCommandLineStyleSheetSetters() const { return mMainCommandLineStyleSheetSetters; }
    // A line of a script: the Lua chunk's name ("Script: <name>" style for an item, "@<path>" for a file) and the line
    // in it, counted from one. An empty chunk name is a place nobody knows.
    struct ScriptOrigin
    {
        QString chunkName;
        int line = 0;
    };
    // Where the code that set the main command line's sheet last made the call
    void setMainCommandLineStyleSheetOrigin(const ScriptOrigin& origin) { mMainCommandLineStyleSheetOrigin = origin; }
    ScriptOrigin mainCommandLineStyleSheetOrigin() const { return mMainCommandLineStyleSheetOrigin; }
    // Names resolve as for commandLineText().
    std::optional<QString> commandLineStyleSheet(const QString& name) const
    {
        if (const CommandLineEntry* pEntry = commandLine(name)) {
            return pEntry->styleSheet;
        }
        return {};
    }
    // Written by the view each time it sets one; the main command line's starts as Host's default.
    void setCommandLinePlaceholder(const QString& name, const QString& placeholder)
    {
        if (auto it = mCommandLines.find(name); it != mCommandLines.end()) {
            it->placeholder = placeholder;
        }
    }
    void setMainCommandLinePlaceholder(const QString& placeholder) { mMainCommandLine.placeholder = placeholder; }
    // Names resolve as for commandLineText().
    std::optional<QString> commandLinePlaceholder(const QString& name) const
    {
        if (const CommandLineEntry* pEntry = commandLine(name)) {
            return pEntry->placeholder;
        }
        return {};
    }
    // Written by the view as it creates a command line and each time a script sets it.
    void setCommandLineSavesHistory(const QString& name, const bool savesHistory)
    {
        if (auto it = mCommandLines.find(name); it != mCommandLines.end()) {
            it->savesHistory = savesHistory;
        }
    }
    void setMainCommandLineSavesHistory(const bool savesHistory) { mMainCommandLine.savesHistory = savesHistory; }
    // Names resolve as for commandLineText().
    std::optional<bool> commandLineSavesHistory(const QString& name) const
    {
        if (const CommandLineEntry* pEntry = commandLine(name)) {
            return pEntry->savesHistory;
        }
        return {};
    }

    void registerTextBox(const QString& name) { mTextBoxes.insert(name, TextBoxEntry()); }
    void deregisterTextBox(const QString& name)
    {
        mTextBoxes.remove(name);
        mMakers[MadeKind::TextBox].remove(name);
        forgetPlainWindowState(name);
    }
    bool hasTextBox(const QString& name) const { return mTextBoxes.contains(name); }

    void registerImageViewport(const QString& name) { mImageViewports.insert(name); }
    void deregisterImageViewport(const QString& name)
    {
        mImageViewports.remove(name);
        mMakers[MadeKind::ImageViewport].remove(name);
        forgetPlainWindowState(name);
    }
    bool hasImageViewport(const QString& name) const { return mImageViewports.contains(name); }

    // The view pushes every change, a style sheet's font included, so script edits read back synchronously.
    void setTextBoxText(const QString& name, const QString& text)
    {
        if (auto it = mTextBoxes.find(name); it != mTextBoxes.end()) {
            it->text = text;
        }
    }
    std::optional<QString> textBoxText(const QString& name) const
    {
        if (auto it = mTextBoxes.constFind(name); it != mTextBoxes.cend()) {
            return it->text;
        }
        return {};
    }
    void setTextBoxFont(const QString& name, const QFont& font)
    {
        if (auto it = mTextBoxes.find(name); it != mTextBoxes.end()) {
            it->font = font;
        }
    }
    std::optional<QFont> textBoxFont(const QString& name) const
    {
        if (auto it = mTextBoxes.constFind(name); it != mTextBoxes.cend()) {
            return it->font;
        }
        return {};
    }

    bool hasPlainWindow(const QString& name) const { return hasScrollBox(name) || hasCommandLine(name) || hasTextBox(name) || hasImageViewport(name); }

    // The state of whichever plain window the name resolves to, written by the view like a sub-console's.
    void setPlainWindowGeometry(const QString& name, const QRect& geometry)
    {
        if (hasPlainWindow(name)) {
            mPlainWindowStates[name].geometry = geometry;
        }
    }

    std::optional<QRect> plainWindowGeometry(const QString& name) const
    {
        if (!hasPlainWindow(name)) {
            return {};
        }
        return {mPlainWindowStates.value(name).geometry};
    }

    void setPlainWindowVisible(const QString& name, const bool visible)
    {
        if (hasPlainWindow(name)) {
            mPlainWindowStates[name].visible = visible;
        }
    }

    std::optional<bool> plainWindowVisible(const QString& name) const
    {
        if (!hasPlainWindow(name)) {
            return {};
        }
        return {mPlainWindowStates.value(name).visible};
    }

    // A scroll box, command line or text box may share a console's name, so a maker is kept per kind
    enum class MadeKind { Label, SubConsole, ScrollBox, CommandLine, TextBox, ImageViewport };

    bool hasWindow(const MadeKind kind, const QString& name) const
    {
        switch (kind) {
        case MadeKind::Label:
            return hasLabel(name);
        case MadeKind::SubConsole:
            return hasSubConsole(name);
        case MadeKind::ScrollBox:
            return hasScrollBox(name);
        case MadeKind::CommandLine:
            return hasCommandLine(name);
        case MadeKind::TextBox:
            return hasTextBox(name);
        case MadeKind::ImageViewport:
            return hasImageViewport(name);
        }
        return false;
    }

    // The packages whose code made a window: one, or each package with an item of the chunk name that code ran
    // under; none for the profile's own. Set as the window is made, so moving or resizing it by name keeps it, and
    // dropped as it is deregistered.
    void setMakers(const MadeKind kind, const QString& name, const QStringList& packages)
    {
        if (packages.isEmpty()) {
            mMakers[kind].remove(name);
        } else {
            mMakers[kind].insert(name, packages);
        }
    }
    QStringList makers(const MadeKind kind, const QString& name) const { return mMakers.value(kind).value(name); }

    // What a script sets for the whole profile rather than on one of its windows
    enum class Look { BorderTop, BorderRight, BorderBottom, BorderLeft, BackgroundImage, AppStyleSheet, ProfileStyleSheet };

    // The packages whose code set it last, as for makers(). True when that differs from who set it before.
    bool setLookSetters(const Look look, const QStringList& packages)
    {
        if (mLookSetters.value(look) == packages) {
            return false;
        }
        mLookSetters.insert(look, packages);
        return true;
    }
    QStringList lookSetters(const Look look) const { return mLookSetters.value(look); }

private:
    struct SubConsoleEntry
    {
        TConsoleModel* pModel = nullptr;
        SubConsoleKind kind = SubConsoleKind::Other;
        QRect geometry;
        bool visible = false;
    };

    struct PlainWindowState
    {
        QRect geometry;
        bool visible = false;
    };

    void forgetPlainWindowState(const QString& name)
    {
        if (!hasPlainWindow(name)) {
            mPlainWindowStates.remove(name);
        }
    }

    struct DockEntry
    {
        QSize consoleSize;
        QString title;
        QString styleSheet;
    };

    struct CommandLineEntry
    {
        QString text;
        QString styleSheet;
        QString placeholder;
        bool savesHistory = true;
    };

    struct TextBoxEntry
    {
        QString text;
        QFont font;
    };

    const CommandLineEntry* commandLine(const QString& name) const
    {
        if (name.isEmpty() || name == QLatin1String("main")) {
            return &mMainCommandLine;
        }
        if (auto it = mCommandLines.constFind(name); it != mCommandLines.cend()) {
            return &it.value();
        }
        return nullptr;
    }

    QMap<QString, TLabelModel*> mLabels;
    QMap<QString, SubConsoleEntry> mSubConsoles;
    QMap<QString, DockEntry> mDockWidgets;
    mutable QMap<QString, QSize> mAnsweredUserWindowSizes;
    QSet<QString> mScrollBoxes;
    QMap<QString, CommandLineEntry> mCommandLines;
    QMap<QString, TextBoxEntry> mTextBoxes;
    QSet<QString> mImageViewports;
    QSize mMainWindowSize;
    CommandLineEntry mMainCommandLine;
    QStringList mMainCommandLineStyleSheetSetters;
    ScriptOrigin mMainCommandLineStyleSheetOrigin;
    QMap<QString, PlainWindowState> mPlainWindowStates;
    QMap<MadeKind, QMap<QString, QStringList>> mMakers;
    QMap<Look, QStringList> mLookSetters;
};

#endif // MUDLET_TWINDOWREGISTRY_H

/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014-2023 by Stephen Lyons - slysven1@pm.me             *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2016 by Ian Adkins - ieadkins@gmail.com                 *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.    imageViewports                               *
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


#include "TMainConsole.h"

#include "MudletApp.h"
#include "TConsole.h"


#include "EAction.h"
#include "Host.h"
#include "TAction.h"
#include "TCommandLine.h"
#include "TDebug.h"
#include "TDockWidget.h"
#include "TEasyButtonBar.h"
#include "TEvent.h"
#include "TFlipButton.h"
#include "TImageViewport.h"
#include "TLabel.h"
#include "TMap.h"
#include "TMedia.h"
#include "TMxpFrameWidgets.h"
#include "TNullConsoleFrontend.h"
#include "TPasswordEntry.h"
#include "TRoomDB.h"
#include "TScrollBox.h"
#include "TTextBox.h"
#include "TTextEdit.h"
#include "TToolBar.h"
#include "dlgMapper.h"
#include "mudlet.h"
#include "GifTracker.h"
#include "TriggerMatchPool.h"

#include <QApplication>
#include <QCursor>
#include <QDataStream>
#include <QDialog>
#include <QRegularExpression>
#include <QDockWidget>
#include <QGuiApplication>
#include <QIcon>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressDialog>
#include <QUiLoader>
#include <QSaveFile>
#include <QScopeGuard>
#include <QScrollBar>
#include <QShortcut>
#include <QSizePolicy>
#include <QTextCodec>
#include <QTextCursor>
#include <QTimer>
#include <QPainter>
#include <QResizeEvent>
#include <QVideoWidget>

#include <algorithm>
#include <utility>
#include <chrono>
#include <functional>
#include <utility>

namespace {
// See TWindowRegistry::SubConsoleKind for what Other is for.
TWindowRegistry::SubConsoleKind subConsoleKindOf(const TConsole::ConsoleType type)
{
    switch (type) {
    case TConsole::SubConsole:
        return TWindowRegistry::SubConsoleKind::MiniConsole;
    case TConsole::UserWindow:
        return TWindowRegistry::SubConsoleKind::UserWindow;
    case TConsole::Buffer:
        return TWindowRegistry::SubConsoleKind::Buffer;
    default:
        return TWindowRegistry::SubConsoleKind::Other;
    }
}

const QString windowStateReporterName = qsl("mudlet_windowStateReporter");

// Keeps the core's copy of a named window's geometry current through the moves and resizes no
// script made: dock drags and docking, the main window's layout, a hidden widget's pending
// events arriving as it is shown, and a style sheet's minimum size, which resizes a hidden
// widget without a Resize event. Its visibility follows ShowToParent/HideToParent, which Qt
// sends whether or not an ancestor is showing. A nameless one only passes visibility down, from
// a container that is not a named window itself.
class WindowStateReporter : public QObject
{
public:
    WindowStateReporter(TMainConsole* pConsole, const QString& name, QWidget* pWatched)
    : QObject(pWatched)
    , mpConsole(pConsole)
    , mName(name)
    {
        setObjectName(windowStateReporterName);
        pWatched->installEventFilter(this);
    }

    const QString& name() const { return mName; }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (!mpConsole) {
            return false;
        }
        switch (event->type()) {
        case QEvent::Move:
        case QEvent::Resize:
        case QEvent::StyleChange:
            if (!mName.isEmpty()) {
                mpConsole->reportGeometry(mName);
            }
            break;
        case QEvent::ShowToParent:
        case QEvent::HideToParent:
            // Every named window inside this one changes with it
            mpConsole->reportVisibilityWithin(static_cast<QWidget*>(watched));
            break;
        default:
            break;
        }
        return false;
    }

private:
    QPointer<TMainConsole> mpConsole;
    QString mName;
};

const QString mainWindowSizeReporterName = qsl("mudlet_mainWindowSizeReporter");

// Keeps the core's copy of TConsole::getMainWindowSize() current. That is the console's size less its
// toolbars and command line, or the size it comes back to while a tab switch hides it (sizeComingBackTo()),
// so a resize of any of them or of the window, the console being hidden or shown, and its moving to another
// container all change it. A style
// sheet's minimum size resizes a hidden part without a Resize event, hence StyleChange.
class MainWindowSizeReporter : public QObject
{
public:
    MainWindowSizeReporter(TMainConsole* pConsole, const QList<QWidget*>& parts)
    : QObject(pConsole)
    , mpConsole(pConsole)
    {
        setObjectName(mainWindowSizeReporterName);
        pConsole->installEventFilter(this);
        for (auto pPart : parts) {
            pPart->installEventFilter(this);
        }
        watchContainer();
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        switch (event->type()) {
        case QEvent::ParentChange:
            if (watched == mpConsole) {
                watchContainer();
            }
            [[fallthrough]];
        case QEvent::Resize:
        case QEvent::StyleChange:
        case QEvent::ShowToParent:
        case QEvent::HideToParent:
            mpConsole->reportMainWindowSize();
            break;
        default:
            break;
        }
        return false;
    }

private:
    void watchContainer()
    {
        if (mpContainer) {
            mpContainer->removeEventFilter(this);
        }
        mpContainer = mpConsole->parentWidget();
        if (mpContainer) {
            mpContainer->installEventFilter(this);
        }
    }

    TMainConsole* mpConsole = nullptr;
    QPointer<QWidget> mpContainer;
};

// Watches the widgets a placed main command line sits in, up to its window, for a hide or a move that may have left
// it out of sight, and its parent for a resize that may have left it outside, and for being deleted, which happens
// before the line, a child, would be.
class MainCommandLineWatcher : public QObject
{
public:
    MainCommandLineWatcher(QObject* pOwner, QWidget* pParent, const QWidget* pStop, std::function<void()> onChange, std::function<void()> onParentResized, std::function<void()> onParentDestroyed)
    : QObject(pOwner)
    , mOnChange(std::move(onChange))
    , mOnParentResized(std::move(onParentResized))
    , mpParent(pParent)
    {
        for (QWidget* pWidget = pParent; pWidget && pWidget != pStop; pWidget = pWidget->parentWidget()) {
            pWidget->installEventFilter(this);
            mWatched.append(pWidget);
            if (pWidget->isWindow()) {
                break;
            }
        }
        mParentDestroyed = connect(pParent, &QObject::destroyed, this, std::move(onParentDestroyed));
    }

    // Deleted later, as this can run from its own destroyed() handler
    void stop()
    {
        for (const auto& pWidget : std::as_const(mWatched)) {
            if (pWidget) {
                pWidget->removeEventFilter(this);
            }
        }
        mWatched.clear();
        disconnect(mParentDestroyed);
        mOnChange = nullptr;
        mOnParentResized = nullptr;
        deleteLater();
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (mOnChange && (event->type() == QEvent::HideToParent || event->type() == QEvent::ParentChange)) {
            mOnChange();
        }
        if (mOnParentResized && watched == mpParent && event->type() == QEvent::Resize) {
            mOnParentResized();
        }
        return false;
    }

private:
    std::function<void()> mOnChange;
    std::function<void()> mOnParentResized;
    QPointer<QWidget> mpParent;
    QList<QPointer<QWidget>> mWatched;
    QMetaObject::Connection mParentDestroyed;
};

// Qt gives a dock added beside visible ones only its minimum size along the
// area, which for a console is nothing, so it comes up without a single line.
// Measured after the layout has run, so a size a saved layout restored stays.
void shareDockAreaIfSqueezed(QPointer<TDockWidget> dock)
{
    using namespace std::chrono_literals;
    QTimer::singleShot(0ms, dock, [dock]() {
        mudlet* window = mudlet::self();
        if (!window || dock->isFloating() || !dock->widget()) {
            return;
        }
        // Hidden before its first layout, as Geyser does to a window created hidden, it keeps no size of
        // its own and is squeezed the same way when shown
        if (!dock->isVisible()) {
            const auto retry = [dock]() {
                shareDockAreaIfSqueezed(dock);
            };
            QObject::connect(dock.data(), &QDockWidget::visibilityChanged, dock.data(), retry, Qt::SingleShotConnection);
            return;
        }
        // A busy event loop can run this ahead of the pending layout, while the console still has a
        // new widget's default size, which reads as not squeezed
        window->layout()->activate();
        dock->layout()->activate();
        const Qt::DockWidgetArea area = window->dockWidgetArea(dock);
        const Qt::Orientation orientation = (area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea) ? Qt::Horizontal : Qt::Vertical;
        const auto extent = [orientation](const QWidget* widget) {
            return orientation == Qt::Vertical ? widget->height() : widget->width();
        };
        if (extent(dock->widget()) >= dock->fontMetrics().height()) {
            return;
        }
        int total = 0;
        int docks = 0;
        for (auto* other : window->findChildren<QDockWidget*>()) {
            if (other->isVisible() && !other->isFloating() && other->parentWidget() == window && window->dockWidgetArea(other) == area) {
                total += extent(other);
                ++docks;
            }
        }
        if (docks > 1) {
            window->resizeDocks({dock.data()}, {total / docks}, orientation);
            window->noteDockSidesKeepTheirDepth();
        }
    });
}

} // namespace

TMainConsole::TMainConsole(Host* pH, QWidget* parent)
: TConsole(pH, qsl("main"), TConsole::MainConsole, parent)
, mLogFile(model().mLogFile)
, mLogFileName(model().mLogFileName)
, mLogStream(model().mLogStream)
, mLogToLogFile(model().mLogToLogFile)
, mpMxpFrameWidgets(std::make_unique<TMxpFrameWidgets>(this))
{
    setFont(pH->getAndClearTempDisplayFont());

    // The log lifecycle runs core-side; announcing the change on this console
    // and re-labelling the log button are the only parts of it that need a view.
    connect(pH, &Host::signal_loggingAnnouncement, this, &TMainConsole::slot_loggingAnnouncement, Qt::UniqueConnection);
    connect(pH, &Host::signal_loggingStateChanged, this, &TMainConsole::slot_loggingStateChanged, Qt::UniqueConnection);
    // Host starts a saved log as the profile loads, before there is a view
    slot_loggingStateChanged(mLogToLogFile);

    connect(mpCommandLine, &QPlainTextEdit::textChanged, this, [this]() {
        mpHost->windowRegistry().setMainCommandLineText(mpCommandLine->toPlainText());
    });
    mpHost->windowRegistry().setMainCommandLineSavesHistory(mpCommandLine->mSaveCommands);

    // During first use where mIsDebugConsole IS true mudlet::self() is null
    // then - but we rely on that flag to avoid having to also test for a
    // non-null mudlet::self() - the connect(...) will produce a debug
    // message and not make THAT connection should it indeed be null but it
    // is not fatal...
    connect(mudlet::self(), &mudlet::signal_profileMapReloadRequested, this, &TMainConsole::slot_reloadMap, Qt::UniqueConnection);
    connect(this, &TMainConsole::signal_newDataAlert, mudlet::self(), &mudlet::slot_newDataOnHost, Qt::UniqueConnection);

    // Reading it takes tens of ms, so neither here nor at the first word typed, but once the profile has loaded:
    connect(
            mudlet::self(),
            &mudlet::signal_profileLoaded,
            this,
            [this]() {
                mpHost->spellChecker().warmDictionaries();
            },
            Qt::QueuedConnection);
    // ...or when spell check is turned on mid-session:
    connect(
            mpHost,
            &Host::signal_spellCheckEnabled,
            this,
            [this]() {
                mpHost->spellChecker().warmDictionaries();
            },
            Qt::QueuedConnection);

    mpLatencyBoxPacer = new QTimer(this);
    mpLatencyBoxPacer->setSingleShot(true);
    mpLatencyBoxPacer->setInterval(csmLatencyBoxPaceMs);
    connect(mpLatencyBoxPacer, &QTimer::timeout, this, &TMainConsole::slot_refreshLatencyBox);
    slot_refreshLatencyBox();
    connect(&pH->mTelnet, &cTelnet::signal_disconnected, this, &TMainConsole::slot_refreshLatencyBox);
    connect(&pH->mTelnet, &cTelnet::signal_replayEnded, this, &TMainConsole::slot_refreshLatencyBox);
    // Nothing is timed until the game's first text is in, or until the operating system's round-trip time, which comes
    // in through the pacer below after this
    connect(&pH->mTelnet, &cTelnet::signal_connected, mpLineEdit_networkLatency, &QLineEdit::clear);
    // A game that sends nothing until the player types would otherwise leave the box as the last connection left it
    connect(&pH->mTelnet, &cTelnet::signal_networkLatencyKnown, this, [this]() {
        if (!mpLatencyBoxPacer->isActive()) {
            mpLatencyBoxPacer->start();
        }
    });

    connect(pH, &Host::signal_passwordEntryWantedChanged, this, &TMainConsole::slot_passwordEntryWanted, Qt::UniqueConnection);
    slot_passwordEntryWanted(pH->passwordEntryWanted());

    // Ensure the QWidget has the profile name embedded into it
    setProperty("HostName", pH->getName());

    new MainWindowSizeReporter(this, {mpLeftToolBar, mpRightToolBar, mpTopToolBar, mpCommandLine.data()});
    reportMainWindowSize();

    mpMainFrame->installEventFilter(this);
    mpBufferSearchBox->installEventFilter(this);

#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &TMainConsole::slot_focusWindowChanged);
#endif
}

TMainConsole::~TMainConsole()
{
    // Before any of the teardown, so nothing it reaches through Host::consoleFrontend() meets a half-destroyed view
    mpHost->setMainConsoleView(nullptr);
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
    disconnect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &TMainConsole::slot_focusWindowChanged);
#endif

    // Back to the footer, so a user window it was placed in cannot take it along, and the sweep below finds it
    if (mMainCommandLinePlacement.mPlaced) {
        bool windowActive = false;
        takeMainCommandLineFocus(windowActive);
        takeMainCommandLineBack();
    }

    // These widgets' destroyed() handlers would write to maps already destroyed if they ran after this
    // console's members go but before ~QObject severs connections. Only our own children, deleted by
    // ~QWidget, die in that window (a user window's belong to its TDockWidget), so sweep children - not map
    // entries, as deleteCommandLine() and resetMainConsole() drop entries before the deferred delete.
    for (auto commandLine : findChildren<TCommandLine*>()) {
        disconnect(commandLine, &QObject::destroyed, this, nullptr);
        disconnect(commandLine, &QPlainTextEdit::textChanged, this, nullptr);
    }
    for (auto scrollBox : findChildren<TScrollBox*>()) {
        disconnect(scrollBox, &QObject::destroyed, this, nullptr);
    }
    for (auto textBox : findChildren<TTextBox*>()) {
        disconnect(textBox, &QObject::destroyed, this, nullptr);
    }
    // Likewise for a HideToParent or Move reaching a child as ~QWidget tears it down
    qDeleteAll(findChildren<QObject*>(windowStateReporterName));
    delete findChild<QObject*>(mainWindowSizeReporterName, Qt::FindDirectChildrenOnly);

    // Unlike labels and sub-consoles, these kinds don't deregister in their destructors, and their
    // destroyed() handlers are disconnected above or die with ~QObject. Docks need no sweep: closing the
    // profile closes every sub-console first, taking its dock via TConsole::closeEvent().
    const QStringList scrollBoxNames = mScrollBoxMap.keys();
    for (const QString& scrollBoxName : scrollBoxNames) {
        mpHost->windowRegistry().deregisterScrollBox(scrollBoxName);
    }
    const QStringList textBoxNames = mTextBoxMap.keys();
    for (const QString& textBoxName : textBoxNames) {
        mpHost->windowRegistry().deregisterTextBox(textBoxName);
    }
    const QStringList commandLineNames = mSubCommandLineMap.keys();
    for (const QString& commandLineName : commandLineNames) {
        mpHost->windowRegistry().deregisterCommandLine(commandLineName);
    }

    mSubCommandLineMap.clear();

    // Labels' destroyed() handlers have the same unsafe window.
    for (auto label : findChildren<TLabel*>()) {
        disconnect(label, &QObject::destroyed, this, nullptr);
    }

    // Neither is a child of this console: the map dock is reparented onto the main
    // window by addDockWidget(), and the unpacking dialog is parentless. So neither
    // dies with the console automatically.
    if (mpDockableMapWidget) {
        mpDockableMapWidget->deleteLater();
    }
    if (mpUnpackingDialog) {
        mpUnpackingDialog->deleteLater();
    }

    // The actions outlive this console, so their destroyed() handlers have the same unsafe window.
    const QList<TAction*> actionsWithBars = mActionBars.keys();
    for (TAction* pAction : actionsWithBars) {
        disconnect(pAction, &QObject::destroyed, this, nullptr);
    }
    // They sit on the main window, so would otherwise outlive this console pointing at its Host's actions
    deleteActionToolBars();
    // During console teardown, release any Lua registry callback references held by
    // active viewports before the Lua state is closed, disconnect destroyed() handlers
    // so they cannot mutate mImageViewportMap during teardown, and delete the widgets.
    const auto imageViewports = std::exchange(mImageViewportMap, {});
    for (auto it = imageViewports.cbegin(); it != imageViewports.cend(); ++it) {
        mpHost->windowRegistry().deregisterImageViewport(it.key());
        if (const auto& pViewport = it.value()) {
            disconnect(pViewport, &QObject::destroyed, this, nullptr);
            pViewport->clearClickCallback();
            delete pViewport;
        }
    }
}

std::pair<bool, QString> TMainConsole::setLabelStyleSheet(const QString& name, const QString& stylesheet)
{
    if (name.isEmpty()) {
        return {false, qsl("a label cannot have an empty string as its name")};
    }

    auto pL = mLabelMap.value(name);
    if (pL) {
        pL->restyle(stylesheet);
        return {true, QString()};
    }
    return {false, qsl("label name '%1' not found").arg(name)};
}

std::optional<QSize> TMainConsole::getLabelSizeHint(const QString& name) const
{
    QMap<QString, TLabel*>::const_iterator const it = mLabelMap.constFind(name);
    if (it != mLabelMap.cend() && it.key() == name) {
        return it.value()->sizeHint();
    }

    return {};
}

// NOLINTNEXTLINE(readability-make-member-function-const)
std::pair<bool, QString> TMainConsole::setUserWindowStyleSheet(const QString& name, const QString& userWindowStyleSheet)
{
    if (name.isEmpty()) {
        return {false, qsl("a userwindow cannot have an empty string as its name")};
    }

    auto pW = mDockWidgetMap.value(name);
    if (pW) {
        pW->setStyleSheet(userWindowStyleSheet);
        mpHost->windowRegistry().setUserWindowStyleSheet(name, pW->styleSheet());
        return {true, QString()};
    }
    return {false, qsl("userwindow name '%1' not found").arg(name)};
}

std::pair<bool, QString> TMainConsole::setCmdLineStyleSheet(const QString& name, const QString& styleSheet)
{
    if (name.isEmpty() || !name.compare(qsl("main"))) {
        mpHost->mainConsoleView()->mpCommandLine->setStyleSheet(styleSheet);
        mpHost->windowRegistry().setMainCommandLineStyleSheet(mpHost->mainConsoleView()->mpCommandLine->styleSheet());
        return {true, QString()};
    }

    auto pN = mSubCommandLineMap.value(name);
    if (pN) {
        pN->setStyleSheet(styleSheet);
        mpHost->windowRegistry().setCommandLineStyleSheet(name, pN->styleSheet());
        return {true, QString()};
    }
    return {false, qsl("command-line name '%1' not found").arg(name)};
}

// Every font property's name starts with "font", so a sheet without the word sets none
static bool sheetCanSetFont(const QString& styleSheet)
{
    return styleSheet.contains(QLatin1String("font"), Qt::CaseInsensitive);
}

bool TMainConsole::commandLineFontFromOwnSheet(const CommandLineFontHold hold) const
{
    if (!mpCommandLine) {
        return false;
    }
    // font-family, font-size, or the font shorthand, which sets both; font-weight and the like set neither
    static const QRegularExpression fontProperty(qsl(R"((?<![\w-])font(-family|-size)?\s*:)"), QRegularExpression::CaseInsensitiveOption);
    bool family = false;
    bool size = false;
    auto matches = fontProperty.globalMatch(mpCommandLine->styleSheet());
    while (matches.hasNext()) {
        const QString which = matches.next().captured(1).toLower();
        family = family || which.isEmpty() || which == QLatin1String("-family");
        size = size || which.isEmpty() || which == QLatin1String("-size");
    }
    switch (hold) {
    case CommandLineFontHold::Family:
        return family;
    case CommandLineFontHold::Size:
        return size;
    case CommandLineFontHold::FamilyAndSize:
        return family || size;
    case CommandLineFontHold::None:
        break;
    }
    return false;
}

TMainConsole::CommandLineFontHold TMainConsole::commandLineFontHeldBySheet() const
{
    if (!mpCommandLine) {
        return CommandLineFontHold::None;
    }
    // The profile's sheet sits on the window, and the application's sheet reaches every widget
    bool anySheet = sheetCanSetFont(qApp->styleSheet());
    for (const QWidget* pWidget = mpCommandLine; pWidget && !anySheet; pWidget = pWidget->parentWidget()) {
        anySheet = sheetCanSetFont(pWidget->styleSheet());
    }
    if (!anySheet) {
        return CommandLineFontHold::None;
    }
    mpCommandLine->ensurePolished();
    const QFont shown = mpCommandLine->font();
    const QFont chosen = font();
    const bool family = shown.family() != chosen.family();
    // A size in px leaves the point size at -1
    const bool size = !qFuzzyCompare(shown.pointSizeF(), chosen.pointSizeF()) || shown.pixelSize() != chosen.pixelSize();
    if (family && size) {
        return CommandLineFontHold::FamilyAndSize;
    }
    if (family) {
        return CommandLineFontHold::Family;
    }
    return size ? CommandLineFontHold::Size : CommandLineFontHold::None;
}

// The lifecycle itself is core (TConsoleModel::toggleLogging): this keeps the
// entry point the toolbar button and the Lua subsystem already call.
void TMainConsole::toggleLogging(bool isMessageEnabled)
{
    model().toggleLogging(isMessageEnabled);
}

void TMainConsole::slot_loggingAnnouncement(const bool isLogging, const QString& logFileName)
{
    printSystemMessage(qsl("%1\n").arg(Host::loggingAnnouncementText(isLogging, logFileName)));
}

TMainConsole* Host::mainConsoleView() const
{
    return mpConsole.data();
}

void Host::setMainConsoleView(TMainConsole* view)
{
    // The view has no widget for a window the null view made, so none may outlive the swap
    if (view) {
        mpNullConsoleFrontend->dropWindows();
        mExitEventOwed = false;
        // What scripts set on the main command line with no view was never the view's
        mWindowRegistry.setMainCommandLineText(view->mpCommandLine->toPlainText());
        mWindowRegistry.setMainCommandLineStyleSheet(view->mpCommandLine->styleSheet());
        mWindowRegistry.setMainCommandLinePlaceholder(view->mpCommandLine->placeholderText());
        mWindowRegistry.setMainCommandLineSavesHistory(view->mpCommandLine->mSaveCommands);
        mpNullConsoleFrontend->followView(view);
    } else if (mpConsole) {
        mpNullConsoleFrontend->resumeMainCommandLine();
        mpNullConsoleFrontend->resumeMainText();
    }
    mpConsole = view;
    mpConsoleFrontend = view;
}

void TMainConsole::slot_loggingStateChanged(const bool isLogging)
{
    // A click has already flipped the button; this is for logging toggled from Lua, failed starts, and a new view.
    logButton->setChecked(isLogging);
    logButton->setToolTip(utils::richText(isLogging ? tr("Stop logging game output to log file.") : tr("Start logging game output to log file.")));
}


void TMainConsole::createBuffer(const QString& name)
{
    auto pC = new TConsole(mpHost, name, Buffer);
    registerSubConsole(name, pC);
    pC->setContentsMargins(0, 0, 0, 0);
    pC->hide();
    pC->layerCommandLine->hide();
}

void TMainConsole::watchWindowState(const QString& name, QWidget* pWidget)
{
    new WindowStateReporter(this, name, pWidget);
    reportGeometry(name);
    reportVisibility(name);
}

void TMainConsole::reportGeometry(const QString& name)
{
    // pos()/size() rather than geometry(): for a floating dock move() targets the
    // frame origin while geometry() would report the client area.
    if (auto pL = mLabelMap.value(name)) {
        pL->model().mGeometry = QRect(pL->pos(), pL->size());
    }
    if (auto pC = mSubConsoleMap.value(name)) {
        // A user window is moved and resized through its dock
        QWidget* pW = pC.data();
        if (auto pD = mDockWidgetMap.value(name)) {
            pW = pD;
        }
        mpHost->windowRegistry().setSubConsoleGeometry(name, QRect(pW->pos(), pW->size()));
        if (pW != pC.data()) {
            mpHost->windowRegistry().setUserWindowSize(name, pC->size());
        }
    }
    if (auto pW = plainWindowWidget(name)) {
        mpHost->windowRegistry().setPlainWindowGeometry(name, QRect(pW->pos(), pW->size()));
    }
}

void TMainConsole::reportMainWindowSize()
{
    mpHost->windowRegistry().setMainWindowSize(getMainWindowSize());
}

void TMainConsole::reportVisibility(const QString& name)
{
    if (auto pL = mLabelMap.value(name)) {
        pL->model().mVisible = pL->isVisibleTo(this);
    }
    if (auto pC = mSubConsoleMap.value(name)) {
        // A user window is hidden and shown through its dock
        QWidget* pW = pC.data();
        if (auto pD = mDockWidgetMap.value(name)) {
            pW = pD;
        }
        mpHost->windowRegistry().setSubConsoleVisible(name, pW->isVisibleTo(this));
    }
    if (auto pW = plainWindowWidget(name)) {
        mpHost->windowRegistry().setPlainWindowVisible(name, pW->isVisibleTo(this));
    }
}

void TMainConsole::reportVisibilityWithin(QWidget* pRoot)
{
    // Every named window has a reporter among its children, so its subtree's reporters name them
    for (auto pObject : pRoot->findChildren<QObject*>(windowStateReporterName)) {
        const QString& name = static_cast<WindowStateReporter*>(pObject)->name();
        if (!name.isEmpty()) {
            reportVisibility(name);
        }
    }
}

void TMainConsole::watchVisibility(QWidget* pContainer)
{
    new WindowStateReporter(this, QString(), pContainer);
}

void TMainConsole::reportDockGeometry()
{
    reportWindowState(mDockWidgetMap.keys());
}

void TMainConsole::reportWindowState(const QStringList& names)
{
    for (const auto& name : names) {
        reportGeometry(name);
        reportVisibility(name);
    }
}

void TMainConsole::registerSubConsole(const QString& name, TConsole* pConsole)
{
    mSubConsoleMap[name] = pConsole;
    mpHost->windowRegistry().registerSubConsole(name, &pConsole->model(), subConsoleKindOf(pConsole->getType()));
    watchWindowState(name, pConsole);
}

TConsole* TMainConsole::deregisterSubConsole(const QString& name)
{
    auto pConsole = mSubConsoleMap.take(name);
    if (pConsole) {
        mpHost->windowRegistry().deregisterSubConsole(name, &pConsole->model());
    }
    return pConsole;
}

void TMainConsole::forgetSubConsole(TConsole* pConsole)
{
    mSubConsoleMap.removeIf([pConsole](const auto& it) {
        return it.value() == pConsole;
    });
}

void TMainConsole::registerDockWidget(const QString& name, TDockWidget* pDockWidget)
{
    mDockWidgetMap[name] = pDockWidget;
    mpHost->windowRegistry().registerDockWidget(name);
    mpHost->windowRegistry().setUserWindowTitle(name, pDockWidget->windowTitle());
    mpHost->windowRegistry().setUserWindowStyleSheet(name, pDockWidget->styleSheet());
    watchWindowState(name, pDockWidget);
}

TDockWidget* TMainConsole::deregisterDockWidget(const QString& name)
{
    mpHost->windowRegistry().deregisterDockWidget(name);
    return mDockWidgetMap.take(name);
}

TDockWidget* TMainConsole::createUserWindow(const QString& name)
{
    auto hostName(mpHost->getName());
    auto dockwidget = new TDockWidget(mpHost, name);
    dockwidget->setObjectName(qsl("dockWindow_%1_%2").arg(hostName, name));
    dockwidget->setContentsMargins(0, 0, 0, 0);
    dockwidget->setWindowTitle(name);
    registerDockWidget(name, dockwidget);
    // The parent is the dock's inner QWidget, NOT the TDockWidget:
    auto console = new TConsole(mpHost, name, TConsole::UserWindow, dockwidget->widget());
    console->setObjectName(qsl("dockWindowConsole_%1_%2").arg(hostName, name));
    console->setContentsMargins(0, 0, 0, 0);
    dockwidget->setTConsole(console);
    console->layerCommandLine->hide();
    console->setScrollBarVisible(false);
    registerSubConsole(name, console);
    dockwidget->setStyleSheet(mpHost->mProfileStyleSheet);
    mpHost->windowRegistry().setUserWindowStyleSheet(name, dockwidget->styleSheet());
    mudlet::self()->addDockWidget(Qt::RightDockWidgetArea, dockwidget);
    console->setFontSize(10);
    return dockwidget;
}

bool TMainConsole::openUserWindow(const QString& name, bool loadLayout, bool autoDock, const QString& area)
{
    if (!placeUserWindow(name, loadLayout, autoDock, area)) {
        return false;
    }
    reportGeometry(name);
    return true;
}

bool TMainConsole::placeUserWindow(const QString& name, bool loadLayout, bool autoDock, const QString& area)
{
    // Host::openWindow() has refused a name holding a console or a dock but not both
    QPointer<TDockWidget> dockwidget = dockWidget(name);
    // A handler run as it is made, as the layout loads, as it shows or as it docks can delete it, leaving the dock only to
    // its deleteLater(), or put another in its place
    const auto gone = [this, &name, &dockwidget]() {
        return !dockwidget || dockWidget(name) != dockwidget;
    };
    if (!dockwidget) {
        dockwidget = createUserWindow(name);
        if (gone()) {
            return false;
        }
        shareDockAreaIfSqueezed(dockwidget);
    }
    dockwidget->update();

    if (loadLayout && !dockwidget->hasLayoutAlready) {
        mudlet::self()->loadWindowLayout();
        if (gone()) {
            return false;
        }
        dockwidget->hasLayoutAlready = true;
    }
    dockwidget->show();
    if (gone()) {
        return false;
    }
    dockwidget->setAllowedAreas(autoDock ? Qt::AllDockWidgetAreas : Qt::NoDockWidgetArea);

    if (area == QLatin1String("f") || area == QLatin1String("floating")) {
        if (!dockwidget->isFloating()) {
            dockwidget->setFloating(true);
        }
    } else if (area == QLatin1String("r") || area == QLatin1String("right")) {
        dockwidget->setFloating(false);
        mudlet::self()->addDockWidget(Qt::RightDockWidgetArea, dockwidget);
    } else if (area == QLatin1String("l") || area == QLatin1String("left")) {
        dockwidget->setFloating(false);
        mudlet::self()->addDockWidget(Qt::LeftDockWidgetArea, dockwidget);
    } else if (area == QLatin1String("t") || area == QLatin1String("top")) {
        dockwidget->setFloating(false);
        mudlet::self()->addDockWidget(Qt::TopDockWidgetArea, dockwidget);
    } else if (area == QLatin1String("b") || area == QLatin1String("bottom")) {
        dockwidget->setFloating(false);
        mudlet::self()->addDockWidget(Qt::BottomDockWidgetArea, dockwidget);
    }
    return !gone();
}

void TMainConsole::registerScrollBox(const QString& name, TScrollBox* pScrollBox)
{
    mScrollBoxMap[name] = pScrollBox;
    mpHost->windowRegistry().registerScrollBox(name);
    watchWindowState(name, pScrollBox);

    // A scroll box created into a user window dies as that window's child with
    // deleteScrollBox() never called, and this map holds no QPointers
    connect(pScrollBox, &QObject::destroyed, this, [this, pScrollBox]() {
        deregisterScrollBox(pScrollBox);
    });
}

void TMainConsole::deregisterScrollBox(TScrollBox* pScrollBox)
{
    // This is the only destroyed() connection made from a scroll box to this
    // console, so severing all of them is severing just that one.
    disconnect(pScrollBox, &QObject::destroyed, this, nullptr);
    // By value, not by name: a replacement may already hold the name
    QStringList released;
    mScrollBoxMap.removeIf([this, pScrollBox, &released](const auto& it) {
        if (it.value() != pScrollBox) {
            return false;
        }
        mpHost->windowRegistry().deregisterScrollBox(it.key());
        released.append(it.key());
        return true;
    });
    reportWindowState(released);
}

void TMainConsole::registerTextBox(const QString& name, TTextBox* pTextBox)
{
    mTextBoxMap[name] = pTextBox;
    mpHost->windowRegistry().registerTextBox(name);
    mpHost->windowRegistry().setTextBoxFont(name, pTextBox->font());
    watchWindowState(name, pTextBox);
    // A text box that lost its name must not write that name's state.
    connect(pTextBox, &QPlainTextEdit::textChanged, this, [this, name, pTextBox]() {
        if (mTextBoxMap.value(name) == pTextBox) {
            mpHost->windowRegistry().setTextBoxText(name, pTextBox->toPlainText());
        }
    });
    connect(pTextBox, &TTextBox::fontChanged, this, [this, name, pTextBox]() {
        if (mTextBoxMap.value(name) == pTextBox) {
            mpHost->windowRegistry().setTextBoxFont(name, pTextBox->font());
        }
    });

    // As for a scroll box, and every by-name setter reads this map straight through
    connect(pTextBox, &QObject::destroyed, this, [this, pTextBox]() {
        deregisterTextBox(pTextBox);
    });
}

void TMainConsole::deregisterTextBox(TTextBox* pTextBox)
{
    // This is the only destroyed() connection made from a text edit to this
    // console, so severing all of them is severing just that one.
    disconnect(pTextBox, &QObject::destroyed, this, nullptr);
    QStringList released;
    mTextBoxMap.removeIf([this, pTextBox, &released](const auto& it) {
        if (it.value() != pTextBox) {
            return false;
        }
        mpHost->windowRegistry().deregisterTextBox(it.key());
        released.append(it.key());
        return true;
    });
    reportWindowState(released);
}

void TMainConsole::registerImageViewport(const QString& name, TImageViewport* pViewport)
{
    mImageViewportMap.insert(name, pViewport);
    mpHost->windowRegistry().registerImageViewport(name);
    watchWindowState(name, pViewport);

    connect(pViewport, &QObject::destroyed, this, [this, name]() {
        if (auto it = mImageViewportMap.find(name); it != mImageViewportMap.end() && it.value().isNull()) {
            mImageViewportMap.erase(it);
            mpHost->windowRegistry().deregisterImageViewport(name);
        }
    });
}

void TMainConsole::deregisterImageViewport(TImageViewport* pViewport)
{
    if (!pViewport) {
        return;
    }
    disconnect(pViewport, &QObject::destroyed, this, nullptr);
    mImageViewportMap.removeIf([this, pViewport](const auto& it) {
        if (it.value() != pViewport) {
            return false;
        }
        mpHost->windowRegistry().deregisterImageViewport(it.key());
        return true;
    });
}

void TMainConsole::resetMainConsole()
{
    // Before the windows it may have been placed in go
    resetMainCommandLineGeometry();

    // Delete DockWidgets first — their child UserWindow TConsoles will be
    // cascade-deleted by Qt's parent-child ownership. Remove the corresponding
    // TConsole entries to avoid dangling pointers.
    const QStringList dockNames = mDockWidgetMap.keys();
    for (const QString& dockName : dockNames) {
        deregisterSubConsole(dockName);
        if (auto pDockWidget = deregisterDockWidget(dockName)) {
            pDockWidget->deleteLater();
        }
    }

    const QList<TCommandLine*> commandLines = mSubCommandLineMap.values();
    for (auto commandLine : commandLines) {
        deregisterSubCommandLine(commandLine);
        commandLine->deleteLater();
    }

    // Remaining SubConsole/Buffer entries (UserWindow ones were already removed above)
    const QStringList subConsoleNames = mSubConsoleMap.keys();
    for (const QString& subConsoleName : subConsoleNames) {
        if (auto pConsole = deregisterSubConsole(subConsoleName)) {
            pConsole->deleteLater();
        }
    }

    const QList<QString> labelNames = mLabelMap.keys();
    for (const auto& labelName : labelNames) {
        auto label = mLabelMap.value(labelName);
        mpHost->windowRegistry().deregisterLabel(labelName, &label->model());
        if (label->mpMovie) {
            mpHost->getGifTracker()->unregisterGif(label->mpMovie);
        }
        deregisterLabelWidget(label);
        label->deleteLater();
    }

    const QList<TScrollBox*> scrollBoxes = mScrollBoxMap.values();
    for (auto scrollBox : scrollBoxes) {
        deregisterScrollBox(scrollBox);
        scrollBox->deleteLater();
    }

    const QList<TTextBox*> textBoxes = mTextBoxMap.values();
    for (auto textBox : textBoxes) {
        deregisterTextBox(textBox);
        textBox->deleteLater();
    }

    const QStringList imageViewportNames = mImageViewportMap.keys();
    for (const auto& viewportName : imageViewportNames) {
        if (auto pViewport = mImageViewportMap.value(viewportName)) {
            deregisterImageViewport(pViewport);
            pViewport->clearClickCallback();
            pViewport->deleteLater();
        } else {
            mImageViewportMap.remove(viewportName);
            mpHost->windowRegistry().deregisterImageViewport(viewportName);
        }
    }
}

// This is a sub-console overlaid on to the main or other console
TConsole* TMainConsole::createMiniConsole(const QString& windowname, const QString& name, int x, int y, int width, int height)
{
    //if pW then add Console as Overlay to the Userwindow
    auto pW = mDockWidgetMap.value(windowname);
    auto pC = mSubConsoleMap.value(name);
    auto pS = mScrollBoxMap.value(windowname);
    if (!pC) {
        QWidget* parent = mpMainFrame;
        if (pS) {
            parent = pS->widget();
        } else if (pW) {
            parent = pW->widget();
        }
        pC = createSubConsole(name, parent);
        registerSubConsole(name, pC);
        pC->resize(width, height);
        pC->mOldX = x;
        pC->mOldY = y;
        pC->setContentsMargins(0, 0, 0, 0);
        pC->move(x, y);

        pC->setFontSize(12);
        pC->show();
        reportGeometry(name);

        return pC;
    }
    return nullptr;
}

TMxpFrameFrontend& TMainConsole::mxpFrames()
{
    return *mpMxpFrameWidgets;
}

const TMxpFrameFrontend& TMainConsole::mxpFrames() const
{
    return *mpMxpFrameWidgets;
}

TConsole* TMainConsole::createSubConsole(const QString& name, QWidget* parent)
{
    auto* pC = new TConsole(mpHost, name, SubConsole, parent);
    pC->setObjectName(name);
    pC->setFocusProxy(mpCommandLine);
    pC->mUpperPane->setFocusProxy(mpCommandLine);
    pC->mLowerPane->setFocusProxy(mpCommandLine);
    return pC;
}

TToolBar* TMainConsole::createToolBar(TAction* pAction, const QString& name)
{
    return new TToolBar(mpHost, pAction, name, mudlet::self());
}

TEasyButtonBar* TMainConsole::createEasyButtonBar(TAction* pRootAction, const QString& name)
{
    auto* pBar = new TEasyButtonBar(pRootAction, name, mpTopToolBar);
    mpTopToolBar->layout()->addWidget(pBar);
    return pBar;
}

void TMainConsole::attachEasyButtonBar(TEasyButtonBar* pBar, int location)
{
    switch (location) {
    case 0:
        mpTopToolBar->layout()->addWidget(pBar);
        break;
    case 2:
        mpLeftToolBar->layout()->addWidget(pBar);
        break;
    case 3:
        mpRightToolBar->layout()->addWidget(pBar);
        break;
    }
}

void TMainConsole::detachEasyButtonBar(TEasyButtonBar* pBar, int location)
{
    switch (location) {
    case 0:
        mpTopToolBar->layout()->removeWidget(pBar);
        break;
    case 2:
        mpLeftToolBar->layout()->removeWidget(pBar);
        break;
    case 3:
        mpRightToolBar->layout()->removeWidget(pBar);
        break;
    }
}

void TMainConsole::dockToolBar(TToolBar* pToolBar, Qt::DockWidgetArea area)
{
    mudlet::self()->addDockWidget(area, pToolBar);
}

void TMainConsole::undockToolBar(TToolBar* pToolBar)
{
    mudlet::self()->removeDockWidget(pToolBar);
}

void TMainConsole::regenerateToolBars(const std::list<TAction*>& rootActions)
{
    for (auto& action : rootActions) {
        if (action->mLocation != 4) {
            // This TAction is not set to be a floating/dockable widget type toolbar
            if (TToolBar* pOldToolBar = actionToolBar(action)) {
                // But it has a TToolBar type toolbar so we need to
                // remove the ToolBar from the list of TToolBars:
                mToolBarList.remove(pOldToolBar);
                // And destroy it:
                pOldToolBar->deleteLater();
                setActionToolBar(action, nullptr);
            }
            continue; // skip over any root action node that is NOT going to be a TToolBar.
        }
        if (!action->mPackageName.isEmpty()) {
            for (auto* childActionNode : *action->mpMyChildrenList) {
                auto* childAction = static_cast<TAction*>(childActionNode);
                QPointer<TToolBar> pTB = nullptr;
                for (auto& toolBar : mToolBarList) {
                    if (toolBar == actionToolBar(childAction)) {
                        pTB = toolBar;
                        break;
                    }
                }
                if (!pTB) {
                    pTB = createToolBar(childAction, childAction->getName());
                    mToolBarList.push_back(pTB);
                }
                if (childAction->mOrientation == 1) {
                    pTB->setVerticalOrientation();
                } else {
                    pTB->setHorizontalOrientation();
                }
                constructToolbar(childAction, pTB);
                setActionToolBar(childAction, pTB);
                pTB->setStyleSheet(pTB->mpTAction->css);
            }
            continue; //action package
        }

        QPointer<TToolBar> pTB = nullptr;
        for (auto& toolBar : mToolBarList) {
            if (toolBar == actionToolBar(action)) {
                pTB = toolBar;
                break;
            }
        }
        if (!pTB) {
            pTB = createToolBar(action, action->getName());
            mToolBarList.push_back(pTB);
        }
        if (action->mOrientation == 1) {
            pTB->setVerticalOrientation();
        } else {
            pTB->setHorizontalOrientation();
        }
        constructToolbar(action, pTB);
        setActionToolBar(action, pTB);
        pTB->setStyleSheet(pTB->mpTAction->css);
    }
}

void TMainConsole::regenerateEasyButtonBars(const std::list<TAction*>& rootActions)
{
    // A floating/dockable bar is a TToolBar, so drop any TEasyButtonBar the
    // action had before it was made one
    auto releaseEasyButtonBar = [this](TAction* pAction) {
        if (TEasyButtonBar* pOldBar = actionEasyButtonBar(pAction)) {
            mEasyButtonBarList.remove(pOldBar);
            pOldBar->deleteLater();
            setActionEasyButtonBar(pAction, nullptr);
        }
    };
    for (auto& rootAction : rootActions) {
        if (rootAction->mLocation == 4) {
            releaseEasyButtonBar(rootAction);
            continue;
        }
        if (!rootAction->mPackageName.isEmpty()) {
            // It has a package name so it is actually the parent
            // module/package item rather than the actual ToolBar
            for (auto* childActionNode : *rootAction->mpMyChildrenList) {
                auto* childAction = static_cast<TAction*>(childActionNode);
                if (childAction->mLocation == 4) {
                    releaseEasyButtonBar(childAction);
                    continue;
                }
                TEasyButtonBar* pTB = nullptr;
                for (auto& easyButtonBar : mEasyButtonBarList) {
                    if (easyButtonBar == actionEasyButtonBar(childAction)) {
                        pTB = easyButtonBar;
                        break;
                    }
                }
                if (!pTB) {
                    pTB = createEasyButtonBar(childAction, childAction->getName());
                    mEasyButtonBarList.emplace_back(pTB);
                    setActionEasyButtonBar(childAction, pTB); // needed for drag&drop
                }
                if (childAction->mOrientation == 1) {
                    pTB->setVerticalOrientation();
                } else {
                    pTB->setHorizontalOrientation();
                }
                constructToolbar(childAction, pTB);
                setActionEasyButtonBar(childAction, pTB);
                pTB->setStyleSheet(pTB->mpTAction->css);
            }
            continue; //rootAction package
        }

        TEasyButtonBar* pTB = nullptr;
        for (auto& easyButtonBar : mEasyButtonBarList) {
            if (easyButtonBar == actionEasyButtonBar(rootAction)) {
                pTB = easyButtonBar;
                break;
            }
        }
        if (!pTB) {
            pTB = createEasyButtonBar(rootAction, rootAction->getName());
            mEasyButtonBarList.emplace_back(pTB);
            setActionEasyButtonBar(rootAction, pTB); // needed for drag&drop
        }
        if (rootAction->mOrientation == 1) {
            pTB->setVerticalOrientation();
        } else {
            pTB->setHorizontalOrientation();
        }
        constructToolbar(rootAction, pTB);
        setActionEasyButtonBar(rootAction, pTB);
        pTB->setStyleSheet(pTB->mpTAction->css);
    }
}

void TMainConsole::constructToolbar(TAction* pAction, TToolBar* pToolBar)
{
    if (!pAction->isDataChanged()) {
        return;
    }

    pToolBar->clear();
    if (pAction->mLocation != 4) {
        // EasyButtonBars are handled differently from ToolBars, and
        // if we get here then the TAction has just been changed to be one of
        // those; we might still have a TToolBar associated with the
        // (owner) TAction and if so we need to dispose of it:
        if (TToolBar* pOldToolBar = actionToolBar(pAction)) {
            // We need to remove the TToolBar from the list of TToolBars
            mToolBarList.remove(pOldToolBar);
            // before we get rid of it:
            pOldToolBar->deleteLater();
            setActionToolBar(pAction, nullptr);
        }
    }

    if (!pAction->isActive()) {
        pToolBar->setFloating(false);
        undockToolBar(pToolBar);
        return;
    }

    if (pAction->mLocation == 4) {
        pToolBar->addActionButtons(pAction);
        pToolBar->setTitleBarWidget(nullptr);
    }

    pToolBar->finalize();

    if (pAction->mOrientation == 0) {
        pToolBar->setHorizontalOrientation();
    } else {
        pToolBar->setVerticalOrientation();
    }

    pToolBar->setTitleBarWidget(nullptr);
    if (pAction->mLocation == 4) {
        if (pAction->mToolbarLastDockArea == Qt::NoDockWidgetArea) {
            qWarning().nospace().noquote() << "TMainConsole::constructToolbar(TAction*, TToolBar*) WARNING - no last dockarea was set for the TAction (\"" << pAction->getName()
                                           << "\"), for this toolbar forcing it to the Left one!";
        }
        dockToolBar(pToolBar, (pAction->mToolbarLastDockArea != Qt::NoDockWidgetArea) ? pAction->mToolbarLastDockArea : Qt::LeftDockWidgetArea);
        if (pAction->mToolbarLastFloatingState) {
            pToolBar->setFloating(true);
            const QPoint pos = QPoint(pAction->mPosX, pAction->mPosY);
            pToolBar->show();
            pToolBar->move(pos);
        } else {
            pToolBar->setFloating(false);
            pToolBar->show();
        }
        pToolBar->mpTAction = pAction;
        pToolBar->recordMove();
    } else {
        pToolBar->show();
    }

    pToolBar->setStyleSheet(pToolBar->mpTAction->css);
    pAction->setDataSaved();
}

void TMainConsole::constructToolbar(TAction* pA, TEasyButtonBar* pTB)
{
    pTB->clear();
    if (pA->mLocation == 4) {
        // Floating toolbars are handled differently from EasyButtonBars, and
        // if we get here then the TAction has just been changed to be one of
        // those; we might still have a TEasyButtonBar associated with the
        // (owner) TAction and if so we need to dispose of it:
        if (TEasyButtonBar* pOldBar = actionEasyButtonBar(pA)) {
            // We need to remove the TEasyButtonBar from the list of TEasyButtonBars
            mEasyButtonBarList.remove(pOldBar);
            // before we get rid of it:
            pOldBar->deleteLater();
            setActionEasyButtonBar(pA, nullptr);
        }
        return;
    }

    // However, just because pA->mLocation != 4 does not mean that pA is for a
    // TEasyButtonBar - it could be a menu or a button or a package/module
    // (container)

    if (!pA->isActive()) {
        pTB->hide();
        return;
    }

    pTB->addActionButtons(pA);
    pTB->finalize();
    if (pA->mOrientation == 0) {
        pTB->setHorizontalOrientation();
    } else {
        pTB->setVerticalOrientation();
    }
    attachEasyButtonBar(pTB, pA->mLocation);

    pTB->setStyleSheet(pTB->mpTAction->css);
    pTB->show();
}

void TMainConsole::detachActionBars(TAction* pAction)
{
    if (TEasyButtonBar* pBar = actionEasyButtonBar(pAction)) {
        detachEasyButtonBar(pBar, pAction->mLocation);
    }
    if (TToolBar* pToolBar = actionToolBar(pAction); pToolBar && pAction->mLocation == 4) {
        pToolBar->setFloating(false);
        undockToolBar(pToolBar);
    }
}

void TMainConsole::disposeActionBars(TAction* pAction)
{
    if (TEasyButtonBar* pBar = actionEasyButtonBar(pAction)) {
        detachEasyButtonBar(pBar, pAction->mLocation);
        mEasyButtonBarList.remove(pBar);
        pBar->hide();
        pBar->deleteLater();
        setActionEasyButtonBar(pAction, nullptr);
    }
    if (TToolBar* pToolBar = actionToolBar(pAction)) {
        pToolBar->setFloating(false);
        undockToolBar(pToolBar);
        mToolBarList.remove(pToolBar);
        pToolBar->hide();
        pToolBar->deleteLater();
        setActionToolBar(pAction, nullptr);
    }
}

// A QAction does not own its menu, which is parented to the bar instead
static void deleteMenuEntryLater(EAction* pEntry)
{
    if (!pEntry) {
        return;
    }
    if (QMenu* pMenu = pEntry->menu()) {
        pMenu->deleteLater();
    }
    pEntry->deleteLater();
}

TMainConsole::ActionBars& TMainConsole::actionBarsFor(TAction* pAction)
{
    auto it = mActionBars.find(pAction);
    if (it == mActionBars.end()) {
        // Hides the bars as the action goes, straight after ~TAction()'s body.
        // A signal, because an action being deleted by ~ActionUnit() can no
        // longer reach this console through its Host.
        connect(pAction, &QObject::destroyed, this, [this, pAction]() {
            const ActionBars bars = mActionBars.take(pAction);
            deleteMenuEntryLater(bars.mpMenuEntry);
            if (bars.mpToolBar) {
                bars.mpToolBar->hide();
            }
            if (bars.mpEasyButtonBar) {
                bars.mpEasyButtonBar->hide();
            }
        });
        it = mActionBars.insert(pAction, ActionBars());
    }
    return it.value();
}

bool TMainConsole::hasEasyButtonBar(TAction* pAction) const
{
    return actionEasyButtonBar(pAction) != nullptr;
}

TToolBar* TMainConsole::actionToolBar(TAction* pAction) const
{
    return mActionBars.value(pAction).mpToolBar;
}

TEasyButtonBar* TMainConsole::actionEasyButtonBar(TAction* pAction) const
{
    return mActionBars.value(pAction).mpEasyButtonBar;
}

void TMainConsole::setActionToolBar(TAction* pAction, TToolBar* pToolBar)
{
    if (!pToolBar && !mActionBars.contains(pAction)) {
        return;
    }
    actionBarsFor(pAction).mpToolBar = pToolBar;
}

void TMainConsole::setActionEasyButtonBar(TAction* pAction, TEasyButtonBar* pBar)
{
    if (!pBar && !mActionBars.contains(pAction)) {
        return;
    }
    actionBarsFor(pAction).mpEasyButtonBar = pBar;
}

void TMainConsole::releaseParentActionBars(TAction* pOldParent, TAction* pChild)
{
    if (actionToolBar(pOldParent) == actionToolBar(pChild)) {
        setActionToolBar(pChild, nullptr);
    }
    if (actionEasyButtonBar(pOldParent) == actionEasyButtonBar(pChild)) {
        setActionEasyButtonBar(pChild, nullptr);
    }
}

void TMainConsole::renameActionToolBar(TAction* pAction, const QString& name)
{
    // Revises the objectName, the title shown while it floats and its entry in
    // the main window's context menu
    if (TToolBar* pToolBar = actionToolBar(pAction)) {
        pToolBar->setName(name);
    }
}

void TMainConsole::setActionToolBarVisible(TAction* pAction, const bool visible)
{
    if (TToolBar* pToolBar = actionToolBar(pAction)) {
        if (visible) {
            pToolBar->show();
        } else {
            pToolBar->hide();
        }
    }
}

void TMainConsole::hideActionEasyButtonBar(TAction* pAction)
{
    if (TEasyButtonBar* pBar = actionEasyButtonBar(pAction)) {
        pBar->hide();
    }
}

void TMainConsole::replaceActionButton(TAction* pAction, TFlipButton* pButton)
{
    ActionBars& bars = actionBarsFor(pAction);
    if (bars.mpButton) {
        bars.mpButton->deleteLater();
    }
    bars.mpButton = pButton;
}

void TMainConsole::replaceActionMenuEntry(TAction* pAction, EAction* pEntry)
{
    ActionBars& bars = actionBarsFor(pAction);
    deleteMenuEntryLater(bars.mpMenuEntry);
    bars.mpMenuEntry = pEntry;
}

TFlipButton* TMainConsole::actionButton(TAction* pAction) const
{
    return mActionBars.value(pAction).mpButton;
}

EAction* TMainConsole::actionMenuEntry(TAction* pAction) const
{
    return mActionBars.value(pAction).mpMenuEntry;
}

void TMainConsole::setActionButtonChecked(TAction* pAction, const bool checked)
{
    if (EAction* pEntry = actionMenuEntry(pAction)) {
        pEntry->setChecked(checked);
    }
    if (TFlipButton* pButton = actionButton(pAction)) {
        pButton->setChecked(checked);
    }
}

bool TMainConsole::restyleActionButton(TAction* pAction)
{
    // A bar's or a menu's stylesheet also styles the widgets of the actions under
    // it, and a bar in a package is a child of the package's root action
    const TAction* pParent = pAction->getParent();
    if (pAction->isFolder() || !pParent || (!pParent->getParent() && !pParent->mPackageName.isEmpty())) {
        return false;
    }
    TFlipButton* pButton = actionButton(pAction);
    if (!pButton) {
        return false;
    }
    // The editor changes an action's stylesheet without redrawing its button
    if (pButton->styleSheet() != pAction->css) {
        pButton->setStyleSheet(pAction->css);
    }
    return true;
}

void TMainConsole::deleteActionToolBars()
{
    const auto toolBars = mToolBarList;
    for (const auto& pToolBar : toolBars) {
        delete pToolBar.data();
    }
}

void TMainConsole::deleteActionToolBarsLater()
{
    for (TToolBar* pToolBar : mToolBarList) {
        if (pToolBar) {
            pToolBar->setAttribute(Qt::WA_DeleteOnClose);
            pToolBar->deleteLater();
        }
    }
}

// This is a scrollBox overlaid on to the main console
bool TMainConsole::createScrollBox(const QString& windowname, const QString& name, int x, int y, int width, int height)
{
    //if pW then add ScrollBox as Overlay to the Userwindow
    auto pW = mDockWidgetMap.value(windowname);
    auto pSW = mScrollBoxMap.value(windowname);
    auto pS = mScrollBoxMap.value(name);
    if (!pS) {
        if (pW) {
            pS = new TScrollBox(mpHost, pW->widget());
        } else if (pSW) {
            pS = new TScrollBox(mpHost, pSW->widget());
        } else {
            pS = new TScrollBox(mpHost, mpMainFrame);
        }
        registerScrollBox(name, pS);
        pS->setObjectName(name);
        pS->resize(width, height);
        pS->setContentsMargins(0, 0, 0, 0);
        pS->move(x, y);
        pS->show();
        reportGeometry(name);

        return true;
    }
    return false;
}

void TMainConsole::createLabel(const QString& windowname, const QString& name, int x, int y, int width, int height, bool fillBackground, bool clickThrough)
{
    //if pW put Label in Userwindow
    auto pW = mDockWidgetMap.value(windowname);
    auto pS = mScrollBoxMap.value(windowname);
    TLabel* pL = nullptr;
    if (pW) {
        pL = new TLabel(mpHost, name, pW->widget());
    } else if (pS) {
        pL = new TLabel(mpHost, name, pS->widget());
    } else {
        pL = new TLabel(mpHost, name, mpMainFrame);
    }
    registerLabelWidget(name, pL);
    pL->setAutoFillBackground(fillBackground);
    pL->setClickThrough(clickThrough);
    pL->resize(width, height);
    pL->setContentsMargins(0, 0, 0, 0);
    pL->move(x, y);
    pL->show();
    reportGeometry(name);
    // fillBackground = 0 gets this grey too, which is not what the argument reads
    // like: honouring it would turn every such label in an installed script
    // transparent. What the argument does decide is what survives a later
    // stylesheet - setAutoFillBackground(false) above means the colour is dropped
    // rather than kept. A script wanting a transparent label has to say so with
    // setBackgroundColor(name, 0, 0, 0, 0).
    mpHost->setBackgroundColor(name, 32, 32, 32, 255);
}

void TMainConsole::deleteLabel(const QString& name)
{
    auto pL = mLabelMap.value(name);
    if (pL) {
        // Destroyed later, and a destroyed widget leaves the focus with nobody
        if (pL->hasFocus() && pL->window() == window()) {
            focusButtonAfter(pL, true);
        }
        mpHost->windowRegistry().deregisterLabel(name, &pL->model());
        deregisterLabelWidget(pL);
        if (pL->mpMovie) {
            mpHost->getGifTracker()->unregisterGif(pL->mpMovie);
        }

        // Hidden at once: a nested event loop (pumpEvents(), a JSON map import) can hold the deferred delete back, and a
        // label left showing is painted until then. Its leave callback goes first, as hiding sends one under the mouse
        pL->model().setLeave(0);
        pL->hide();
        // Using deleteLater() rather than delete as it seems a safer option
        // given that this item is likely to be linked to some events and
        // suchlike:
        pL->deleteLater();
    }
}

std::pair<bool, QString> TMainConsole::createImageViewport(const QString& windowname, const QString& name, int x, int y, int width, int height)
{
    if (name.isEmpty()) {
        return {false, qsl("name cannot be empty")};
    }
    if (mpHost->parentWindowMissing(windowname)) {
        return {false, qsl("parent window '%1' does not exist").arg(windowname)};
    }
    if (plainWindowWidget(name) || mpHost->windowRegistry().hasLabel(name)) {
        return {false, qsl("a window or widget named '%1' already exists").arg(name)};
    }

    // Parent ownership ensures Qt destroys pViewport if its parent UserWindow or ScrollBox closes;
    // registerImageViewport() hooks destroyed() and tracks it in TWindowRegistry for window APIs.
    auto pViewport = new TImageViewport(mpHost, name, parentWidgetFor(windowname));
    pViewport->setObjectName(name);
    registerImageViewport(name, pViewport);
    pViewport->move(x, y);
    pViewport->resize(width, height);
    pViewport->show();
    // Publish initial geometry so getWindowGeometry() works before the first resize/move event.
    reportGeometry(name);

    return {true, QString()};
}

std::pair<bool, QString> TMainConsole::setImageViewportSource(const QString& name, const QString& imagePath, int fallbackWidth, int fallbackHeight)
{
    TImageViewport* pViewport = imageViewportWidget(name);
    if (!pViewport) {
        return {false, qsl("image viewport '%1' does not exist").arg(name)};
    }
    return pViewport->setSource(imagePath, fallbackWidth, fallbackHeight);
}

std::pair<bool, QString> TMainConsole::paintImageViewportTile(const QString& name, int destX, int destY, const QString& tilesetPath, int srcX, int srcY, int width, int height)
{
    TImageViewport* pViewport = imageViewportWidget(name);
    if (!pViewport) {
        return {false, qsl("image viewport '%1' does not exist").arg(name)};
    }
    return pViewport->paintTile(destX, destY, tilesetPath, srcX, srcY, width, height);
}

std::pair<bool, QString> TMainConsole::addImageViewportMarker(const QString& name, const QString& markerId, int x, int y, const QString& iconOrText, bool ignoreZoom)
{
    TImageViewport* pViewport = imageViewportWidget(name);
    if (!pViewport) {
        return {false, qsl("image viewport '%1' does not exist").arg(name)};
    }
    return pViewport->addMarker(markerId, x, y, iconOrText, ignoreZoom);
}

std::pair<bool, bool> TMainConsole::removeImageViewportMarker(const QString& name, const QString& markerId)
{
    TImageViewport* pViewport = imageViewportWidget(name);
    if (!pViewport) {
        return {false, false};
    }
    return {true, pViewport->removeMarker(markerId)};
}

bool TMainConsole::setImageViewportClickCallback(const QString& name, int ref)
{
    TImageViewport* pViewport = imageViewportWidget(name);
    if (!pViewport) {
        return false;
    }
    pViewport->setClickCallback(ref);
    return true;
}

std::pair<bool, QString> TMainConsole::saveImageViewport(const QString& name, const QString& filePath)
{
    TImageViewport* pViewport = imageViewportWidget(name);
    if (!pViewport) {
        return {false, qsl("image viewport '%1' does not exist").arg(name)};
    }
    return pViewport->saveImage(filePath);
}

TImageViewport* TMainConsole::imageViewportWidget(const QString& name) const
{
    return mImageViewportMap.value(name);
}

bool TMainConsole::centerImageViewport(const QString& name, int x, int y, double zoom)
{
    TImageViewport* pViewport = imageViewportWidget(name);
    if (!pViewport) {
        return false;
    }
    pViewport->centerOnMap(x, y, zoom);
    return true;
}

bool TMainConsole::deleteImageViewport(const QString& name)
{
    TImageViewport* pViewport = imageViewportWidget(name);
    if (!pViewport) {
        return false;
    }

    // Deregister and release the Lua registry callback immediately, before deferred widget deletion.
    deregisterImageViewport(pViewport);
    pViewport->clearClickCallback();
    pViewport->deleteLater();
    return true;
}

void TMainConsole::deleteMiniConsole(const QString& name)
{
    releaseMainCommandLineFrom(mSubConsoleMap.value(name));
    auto pConsole = deregisterSubConsole(name);
    if (pConsole) {
        mpHost->windowRegistry().forgetUserWindowSize(name);
        // Its command line is registered under its name and would hold that name until the deferred delete
        if (pConsole->mpCommandLine) {
            deregisterSubCommandLine(pConsole->mpCommandLine);
        }

        // A UserWindow's TConsole lives *inside* a TDockWidget. Deleting only the
        // console (as for an ordinary miniconsole) leaves the dock orphaned in
        // the dock map with a now-null widget(), keeping its name taken and its
        // room in the layout. Tear the dock down too; it owns the console as its
        // child widget and deletes it along with itself (mirrors the shutdown
        // path in TConsole::closeEvent).
        if (pConsole->getType() == TConsole::UserWindow) {
            if (auto pDock = deregisterDockWidget(name)) {
                // deleteLater() alone is sufficient: the console is the dock's
                // child widget, so destroying the dock destroys the console with
                // it. (No WA_DeleteOnClose - we delete programmatically here, not
                // in response to a close event.)
                // Out of the dock layout now, though: an event loop nested in
                // this turn (pumpEvents(), a JSON map import) holds the deferred
                // delete back, and until it runs the dock keeps its share of the
                // dock area from every user window docked after it.
                mudlet::self()->removeDockWidget(pDock);
                pDock->deleteLater();
            } else {
                pConsole->deleteLater();
            }
        } else {
            // Using deleteLater() rather than delete as it seems a safer option
            // given that this item is likely to be linked to some events and
            // suchlike:
            pConsole->deleteLater();
        }
    }
}

std::pair<bool, QString> TMainConsole::deleteCommandLine(const QString& name)
{
    if (name.isEmpty()) {
        return {false, QLatin1String("a command line cannot have an empty string as its name")};
    }

    auto pCmdLine = mSubCommandLineMap.value(name);
    if (pCmdLine) {
        // Deregister rather than just take() the entry: the widget outlives this
        // call until its deferred delete is delivered, and its destroyed() handler
        // must not be left armed for a console that may be gone by then.
        deregisterSubCommandLine(pCmdLine);
        // Using deleteLater() rather than delete as it seems a safer option
        // given that this item is likely to be linked to some events and
        // suchlike:
        pCmdLine->deleteLater();

        // It remains to be seen if the command line has "gone" as a result of the
        // above by the time the Lua subsystem processes the following:
        TEvent mudletEvent{};
        mudletEvent.mArgumentList.append(QLatin1String("sysCommandLineDeleted"));
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mudletEvent.mArgumentList.append(name);
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mpHost->raiseEvent(mudletEvent);
        return {true, QString()};
    }

    // Message is of the form needed for a Lua API function call run-time error
    return {false, qsl("command line name '%1' not found").arg(name)};
}

std::pair<bool, QString> TMainConsole::deleteTextBox(const QString& name)
{
    if (name.isEmpty()) {
        return {false, QLatin1String("a text edit cannot have an empty string as its name")};
    }

    auto pTextBox = mTextBoxMap.value(name);
    if (pTextBox) {
        deregisterTextBox(pTextBox);
        pTextBox->deleteLater();

        TEvent mudletEvent{};
        mudletEvent.mArgumentList.append(QLatin1String("sysTextEditDeleted"));
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mudletEvent.mArgumentList.append(name);
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mpHost->raiseEvent(mudletEvent);
        return {true, QString()};
    }

    return {false, qsl("text edit name '%1' not found").arg(name)};
}

std::pair<bool, QString> TMainConsole::deleteScrollBox(const QString& name)
{
    if (name.isEmpty()) {
        return {false, QLatin1String("a scrollbox cannot have an empty string as its name")};
    }

    releaseMainCommandLineFrom(mScrollBoxMap.value(name));
    auto pScrollBox = mScrollBoxMap.value(name);
    if (pScrollBox) {
        deregisterScrollBox(pScrollBox);
        // Using deleteLater() rather than delete as it seems a safer option
        // given that this item is likely to be linked to some events and
        // suchlike:
        pScrollBox->deleteLater();

        // It remains to be seen if the scrollbox has "gone" as a result of the
        // above by the time the Lua subsystem processes the following:
        TEvent mudletEvent{};
        mudletEvent.mArgumentList.append(QLatin1String("sysScrollBoxDeleted"));
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mudletEvent.mArgumentList.append(name);
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mpHost->raiseEvent(mudletEvent);
        return {true, QString()};
    }

    // Message is of the form needed for a Lua API function call run-time error
    return {false, qsl("scrollbox name '%1' not found").arg(name)};
}

namespace {
bool readsBefore(const QWidget* a, const QWidget* b)
{
    const QPoint first = a->mapToGlobal(QPoint());
    const QPoint second = b->mapToGlobal(QPoint());
    return first.y() != second.y() ? first.y() < second.y() : first.x() < second.x();
}
} // namespace

QList<TLabel*> TMainConsole::keyboardButtons() const
{
    QList<TLabel*> labels;
    for (TLabel* pLabel : mLabelMap) {
        // A floating user window is a window of its own, out of reach of Tab here
        if (pLabel && pLabel->isVisible() && pLabel->isEnabled() && pLabel->window() == window() && pLabel->keyboardReachable()) {
            labels.append(pLabel);
        }
    }
    std::stable_sort(labels.begin(), labels.end(), readsBefore);
    return labels;
}

bool TMainConsole::focusKeyboardButton(bool forward)
{
    const QList<TLabel*> buttons = keyboardButtons();
    if (buttons.isEmpty()) {
        return false;
    }
    mKeyboardButtonsFromCaret = mpHost->caretEnabled();
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
    // Caret mode holds the keyboard and only lets go of it on a timer, which a key pressed straight away would beat
    mUpperPane->releaseKeyboard();
#endif
    (forward ? buttons.first() : buttons.last())->setFocus(forward ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    return true;
}

void TMainConsole::focusButtonAfter(const TLabel* pLabel, bool next)
{
    const QList<TLabel*> buttons = keyboardButtons();
    TLabel* pTarget = nullptr;
    // Labels at the same corner read neither before nor after each other, so one still in the list goes by its place there
    if (const auto it = std::find(buttons.cbegin(), buttons.cend(), pLabel); it != buttons.cend()) {
        const qsizetype target = std::distance(buttons.cbegin(), it) + (next ? 1 : -1);
        pTarget = target >= 0 && target < buttons.size() ? buttons.at(target) : nullptr;
    } else if (next) {
        const auto after = std::find_if(buttons.cbegin(), buttons.cend(), [pLabel](const TLabel* pButton) {
            return !readsBefore(pButton, pLabel);
        });
        pTarget = after == buttons.cend() ? nullptr : *after;
    } else {
        const auto before = std::find_if(buttons.crbegin(), buttons.crend(), [pLabel](const TLabel* pButton) {
            return readsBefore(pButton, pLabel);
        });
        pTarget = before == buttons.crend() ? nullptr : *before;
    }
    if (pTarget) {
        pTarget->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
        return;
    }
    leaveKeyboardButtons(next);
}

void TMainConsole::leaveKeyboardButtons(bool next)
{
    if (std::exchange(mKeyboardButtonsFromCaret, false)) {
        mpHost->setCaretEnabled(true);
        mUpperPane->moveCaretToLink(next);
    } else if (mpCommandLine) {
        mpCommandLine->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    }
}

std::pair<bool, QString> TMainConsole::setLabelToolTip(const QString& name, const QString& text, double duration)
{
    if (name.isEmpty()) {
        return {false, qsl("a label cannot have an empty string as its name")};
    }

    auto pL = mLabelMap.value(name);
    if (pL) {
        duration = duration * 1000;
        pL->setToolTip(text);
        pL->setToolTipDuration(duration);
        return {true, QString()};
    }

    // Message is of the form needed for a Lua API function call run-time error
    return {false, qsl("label name '%1' not found").arg(name)};
}

std::pair<bool, QString> TMainConsole::setLabelCursor(const QString& name, int shape)
{
    if (name.isEmpty()) {
        return {false, qsl("a label cannot have an empty string as its name")};
    }

    auto pL = mLabelMap.value(name);
    if (pL) {
        if (shape > -1 && shape < 22) {
            pL->endLinkHover();
            pL->setCursor(static_cast<Qt::CursorShape>(shape));
        } else if (shape == -1) {
            pL->endLinkHover();
            pL->unsetCursor();
        } else {
            return {false, qsl("cursor shape '%1' not found. see https://doc.qt.io/qt-5/qt.html#CursorShape-enum").arg(shape)};
        }
        return {true, QString()};
    }
    return {false, qsl("label name '%1' not found").arg(name)};
}

std::pair<bool, QString> TMainConsole::setLabelCustomCursor(const QString& name, const QString& pixMapLocation, int hotX, int hotY)
{
    if (name.isEmpty()) {
        return {false, qsl("a label cannot have an empty string as its name")};
    }

    if (pixMapLocation.isEmpty()) {
        return {false, qsl("custom cursor location cannot be an empty string")};
    }

    auto pL = mLabelMap.value(name);
    if (pL) {
        const QPixmap cursor_pixmap = QPixmap(pixMapLocation);
        if (cursor_pixmap.isNull()) {
            return {false, qsl("couldn't find custom cursor, is the location \"%1\" correct?").arg(pixMapLocation)};
        }
        const QCursor custom_cursor = QCursor(cursor_pixmap, hotX, hotY);
        pL->endLinkHover();
        pL->setCursor(custom_cursor);
        return {true, QString()};
    }

    return {false, qsl("label name '%1' not found").arg(name)};
}

// Called from TLuaInterpreter::createMapper(...) to create a map in a TConsole,
// Host::showHideOrCreateMapper(...) {formerly also called
// createMapper(...)} is used in other cases to make a map in a QDockWidget:
std::pair<bool, QString> TMainConsole::createMapper(const QString& windowname, int x, int y, int width, int height)
{
    auto pW = mDockWidgetMap.value(windowname);
    // An embedded map can only go in a user window, so unlike Host::parentWindowMissing() a scroll box
    // won't do; else the map lands on the main console over the game text while reporting success.
    const bool wantsMainConsole = windowname.isEmpty() || !windowname.compare(QLatin1String("main"), Qt::CaseInsensitive);
    if (!pW && !wantsMainConsole) {
        return {false, qsl("window '%1' not found").arg(windowname)};
    }
    // Only the profile's map dock, while on screen, holds the mapper slot; a hidden one does not. Ask
    // mapWidget(), not the raw pointer, to agree with the map window getters and closeMapWidget().
    if (mpDockableMapWidget) {
        if (mapWidget()) {
            return {false, qsl("cannot create mapper. Do you already use a map window?")};
        }
        // The dock parents the dlgMapper, so both go. deleteLater() leaves QPointers set until the event
        // loop runs, which the calling script prevents, so drop ours now - unless a main window or detached
        // window dock is drawing the map instead.
        if (mpHost->mpMap->mapper() == mpDockableMapWidget->widget()) {
            mpHost->mpMap->setMapper(nullptr);
        }
        qDebug() << "TMainConsole::createMapper() INFO - removing the closed map widget so an embedded mapper can take the map over.";
        mpDockableMapWidget->deleteLater();
        mpDockableMapWidget = nullptr;
    }
    if (!mpMapper) {
        // Arrange for TMap member values to be copied from the Host masters so they
        // are in place when the 2D mapper is created:
        mpHost->getPlayerRoomStyleDetails(mpHost->mpMap->mPlayerRoomStyle,
                                          mpHost->mpMap->mPlayerRoomOuterDiameterPercentage,
                                          mpHost->mpMap->mPlayerRoomInnerDiameterPercentage,
                                          mpHost->mpMap->mPlayerRoomOuterColor,
                                          mpHost->mpMap->mPlayerRoomInnerColor);
        if (!pW) {
            mpMapper = new dlgMapper(mpMainFrame, mpHost, mpHost->mpMap.data());
        } else {
            mpMapper = new dlgMapper(pW->widget(), mpHost, mpHost->mpMap.data());
        }
        mpHost->mpMap->mpHost = mpHost;
        mpHost->mpMap->setMapper(mpMapper);
        mudlet::self()->removeMainWindowMapDock(mpHost->getName());

        if (mpHost->mpMap->mpRoomDB->isEmpty()) {
            // Don't load a map if we already have one around!
            qDebug() << "TConsole::createMapper() - restore map case 2.";
            mpHost->mpMap->pushErrorMessagesToFile(tr("Pre-Map loading(2) report"), true);
            const QDateTime now(QDateTime::currentDateTime());

            const bool loaded = mpHost->mpMap->restore(QString());
            if (loaded) {
                mpHost->mpMap->audit();
                mpMapper->mp2dMap->init();
                mpMapper->updateAreaComboBox();
                mpMapper->resetAreaComboBoxToPlayerRoomArea();
                mpMapper->show();
            }

            mpHost->mpMap->pushErrorMessagesToFile(tr("Loading map(2) at %1 report").arg(now.toString(Qt::ISODate)), true);
            if (loaded) {
                mpHost->mpMap->raiseMapLoaded();
            }
        } else {
            mpMapper->updateAreaComboBox();
            mpMapper->resetAreaComboBoxToPlayerRoomArea();
        }

        TEvent mapOpenedEvent{};
        mapOpenedEvent.mArgumentList.append(QLatin1String("sysMapWindowOpened"));
        mapOpenedEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mpHost->raiseEventWithOldName(mapOpenedEvent);
    } else if (QDockWidget* mapDock = (width > 0 && height > 0) ? mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(mpHost->getName())) : nullptr) {
        // Shown again by its script, after the Map button opened a map dock while it was hidden at no size. The dock
        // goes, and the map comes back here unless a detached window's dock has borrowed it since.
        const dlgMapper* activeMapper = mpHost->mpMap->mapper();
        const bool borrowed = activeMapper && activeMapper != mpMapper && activeMapper != mapDock->widget();
        mudlet::self()->removeMainWindowMapDock(mpHost->getName());
        if (!borrowed) {
            mpHost->restoreOwnMapper();
            // Map cues reach only the mapper drawing the map, so this one missed those the dock's mapper got
            showLoadedMap();
        }
    } else if (!mpHost->mpMap->mapper()) {
        // Nothing draws the map: the widget removed above did, or a borrower of TMap::mpMapper never gave it back.
        mpHost->restoreOwnMapper();
    }
    mpMapper->resize(width, height);
    mpMapper->move(x, y);

    // Qt bug workaround: on Windows and during profile load only, if the mapper widget is created
    // it gives a height and width to mpLeftToolBar, mpRightToolBar, and mpTopToolBar for
    // some reason. Those widgets size back down immediately after on their own (?!), however if
    // getMainWindowSize() is called right after map create, the sizes reported will be wrong
#if defined(Q_OS_WINDOWS)
    mpLeftToolBar->setHidden(true);
    mpRightToolBar->setHidden(true);
    mpTopToolBar->setHidden(true);
    mpMapper->show();
    mpLeftToolBar->setVisible(true);
    mpRightToolBar->setVisible(true);
    mpTopToolBar->setVisible(true);
#else
    mpMapper->show();
#endif
    return {true, QString()};
}

std::pair<bool, QString> TMainConsole::createCommandLine(const QString& windowname, const QString& name, int x, int y, int width, int height)
{
    if (name.isEmpty()) {
        return {false, QLatin1String("a commandLine cannot have an empty string as its name")};
    }

    // No Host::createCommandLine() wrapper makes this check, unlike the other creators.
    if (mpHost->parentWindowMissing(windowname)) {
        return {false, qsl("window '%1' not found").arg(windowname)};
    }

    if (mpHost->windowRegistry().hasLabel(name)) {
        return {false, qsl("label with the name '%1' already exists").arg(name)};
    }

    auto pN = mSubCommandLineMap.value(name);

    if (!pN) {
        pN = new TCommandLine(mpHost, name, enums::SubCommandLine, this, parentWidgetFor(windowname));
        registerSubCommandLine(name, pN);
        pN->resize(width, height);
        pN->move(x, y);
        pN->show();
        reportGeometry(name);
        return {true, QString()};
    }
    return {false, QLatin1String("couldn't create commandLine")};
}

void TMainConsole::registerSubCommandLine(const QString& name, TCommandLine* pCommandLine)
{
    if (auto pDisplaced = mSubCommandLineMap.value(name); pDisplaced && pDisplaced != pCommandLine) {
        // Would otherwise be left connected but unreachable by name
        deregisterSubCommandLine(pDisplaced);
    }
    mSubCommandLineMap[name] = pCommandLine;
    mpHost->windowRegistry().registerCommandLine(name);
    // The constructor styles a sub command line before it can be registered
    mpHost->windowRegistry().setCommandLineStyleSheet(name, pCommandLine->styleSheet());
    mpHost->windowRegistry().setCommandLineSavesHistory(name, pCommandLine->mSaveCommands);
    watchWindowState(name, pCommandLine);
    connect(pCommandLine, &QPlainTextEdit::textChanged, this, [this, name, pCommandLine]() {
        // A displaced or deleted command line can still be typed in, and must not write its name's text.
        if (mSubCommandLineMap.value(name) == pCommandLine) {
            mpHost->windowRegistry().setCommandLineText(name, pCommandLine->toPlainText());
        }
    });

    // A TCommandLine is always a child widget of something else - the miniconsole
    // it is embedded in, or the user window / scroll box it was created into - so
    // it can be destroyed without deleteCommandLine() ever being called, and this
    // map does not hold QPointers. Without this the entry outlives the widget and
    // every later lookup of the name reads freed memory; TConsole::setFont() walks
    // the whole map, so even changing the display font in Preferences hits it.
    connect(pCommandLine, &QObject::destroyed, this, [this, pCommandLine]() {
        deregisterSubCommandLine(pCommandLine);
    });
}

void TMainConsole::registerLabelWidget(const QString& name, TLabel* pLabel)
{
    mLabelMap[name] = pLabel;
    mpHost->windowRegistry().registerLabel(name, &pLabel->model());
    watchWindowState(name, pLabel);

    // A label in a user window or scroll box dies with it, without deleteLabel(). ~TLabel updates the
    // registry, but this map holds no QPointers, so Host's by-name calls would read a dead widget.
    connect(pLabel, &QObject::destroyed, this, [this, pLabel]() {
        deregisterLabelWidget(pLabel);
    });
}

void TMainConsole::deregisterLabelWidget(TLabel* pLabel)
{
    // Also reached from destroyed(), after ~TLabel, so never read through pLabel.
    // The only destroyed() connection from a label to this console, so severing all is safe.
    disconnect(pLabel, &QObject::destroyed, this, nullptr);
    // By value: destroyed() names the widget, and a replacement may hold the name.
    mLabelMap.removeIf([pLabel](const auto& it) {
        return it.value() == pLabel;
    });
}

void TMainConsole::deregisterSubCommandLine(TCommandLine* pCommandLine)
{
    // This is the only destroyed() connection made from a command line to this
    // console, so severing all of them is severing just that one.
    disconnect(pCommandLine, &QObject::destroyed, this, nullptr);
    // Erase by value rather than by name: a replacement command line may have been
    // registered under the same name in the meantime and must be left in place.
    // Only names this erase took are deregistered, so the replacement keeps its registry entry too.
    QStringList released;
    mSubCommandLineMap.removeIf([this, pCommandLine, &released](const auto& it) {
        if (it.value() != pCommandLine) {
            return false;
        }
        mpHost->windowRegistry().deregisterCommandLine(it.key());
        released.append(it.key());
        return true;
    });
    reportWindowState(released);
}

bool TMainConsole::setCommandLinePlaceholder(const QString& name, const QString& text)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    pN->setPlaceholderText(text);
    if (pN == mpCommandLine) {
        mpHost->windowRegistry().setMainCommandLinePlaceholder(text);
    } else {
        mpHost->windowRegistry().setCommandLinePlaceholder(name, text);
    }
    return true;
}

bool TMainConsole::resetCommandLinePlaceholder(const QString& name)
{
    const bool mainLine = name.isEmpty() || !name.compare(qsl("main"));
    return setCommandLinePlaceholder(name, mainLine ? Host::defaultCommandLinePlaceholder() : QString());
}

void TMainConsole::updateCommandLineSpellCheck(bool enabled)
{
    QList<TCommandLine*> commandLines = mSubCommandLineMap.values();
    commandLines.prepend(mpCommandLine);
    for (auto pCommandLine : commandLines) {
        if (enabled) {
            pCommandLine->recheckWholeLine();
        } else {
            pCommandLine->clearMarksOnWholeLine();
        }
    }
}

void TMainConsole::setCommandLineText(const QString& text)
{
    if (mpPasswordEntry) {
        mpPasswordEntry->setText(text);
        mpPasswordEntry->selectAll();
        return;
    }
    mpCommandLine->setPlainText(text);
    mpCommandLine->selectAll();
}

void TMainConsole::printToCommandLine(const QString& text)
{
    if (mpPasswordEntry) {
        mpPasswordEntry->setText(text);
        return;
    }
    mpCommandLine->setPlainText(text);
    QTextCursor cursor = mpCommandLine->textCursor();
    cursor.clearSelection();
    // End, not EndOfLine: the latter stops at the end of the first wrapped line
    cursor.movePosition(QTextCursor::End);
    mpCommandLine->setTextCursor(cursor);
    mpCommandLine->adjustHeight();
}

TPasswordEntry* TMainConsole::passwordEntry() const
{
    return mpPasswordEntry;
}

void TMainConsole::slot_passwordEntryWanted(const bool wanted)
{
    if (!mpCommandLine || mpHost->isClosingDown()) {
        return;
    }
    if (wanted && !mpPasswordEntry) {
        openPasswordEntry();
    } else if (!wanted && mpPasswordEntry) {
        closePasswordEntry();
    }
}

void TMainConsole::openPasswordEntry()
{
    // A sibling, not a child: an ignored key event would bubble from a child
    // into TCommandLine::event()
    mpPasswordEntry = new TPasswordEntry(mpHost, mpCommandLine, mpCommandLine->parentWidget());
    mpPasswordEntry->setGeometry(mpCommandLine->geometry());
    mpPasswordEntry->raise();
    mpPasswordEntry->show();
    mpCommandLine->installEventFilter(this);

    // So a fast typist's password is not split between the two. A box that comes
    // back later in the hold finds text typed into the command line on purpose.
    // setText() does not report the move as the player's first edit on its own.
    if (mpHost->passwordEntryOpensWithThePrompt() && mpCommandLine->playerTypedLine()) {
        QString typedAhead = mpCommandLine->toPlainText();
        typedAhead.remove(QChar::CarriageReturn);
        typedAhead.remove(QChar::LineFeed);
        if (!typedAhead.isEmpty()) {
            mpPasswordEntry->takeTypedAhead(typedAhead);
            mPasswordEntryTypedAhead = typedAhead;
            mpCommandLine->clear();
            mpHost->passwordEntryEdited();
        }
    }

    // Before the box takes focus, so a screen reader announces this wording
    if (mpHost->passwordEntryReopened()) {
        mpPasswordEntry->setReopened();
    }

    // QApplication::focusWidget() is null while Mudlet is not the active
    // application. Read before setting the proxy, which moves focus to the box.
    QWidget* pFocused = window()->focusWidget();
    mpCommandLine->setFocusProxy(mpPasswordEntry);

    // A printable key typed anywhere else reaches the box through the proxy anyway
    auto* pCommandLineFocused = qobject_cast<TCommandLine*>(pFocused);
    const bool fromOwnCommandLine = !pFocused || pFocused == mpCommandLine || (pCommandLineFocused && pCommandLineFocused->console() && pCommandLineFocused->console()->getHost() == mpHost);
    if (fromOwnCommandLine) {
        mpPasswordEntry->setFocus(Qt::OtherFocusReason);
    } else {
        //: Spoken by a screen reader when the game asks for hidden input while the keyboard focus is somewhere the hidden-input box does not take it from
        mudlet::self()->announce(tr("The game asks for hidden input."), QString(), true);
    }

    connect(mpPasswordEntry, &TPasswordEntry::dismissed, mpHost, &Host::dismissPasswordEntry);
}

void TMainConsole::closePasswordEntry()
{
    TPasswordEntry* pEntry = mpPasswordEntry;
    mpPasswordEntry = nullptr;
    // Before the box hides, or hide() runs focusNextPrevChild() itself
    const bool hadFocus = window()->focusWidget() == pEntry;
    mpCommandLine->setFocusProxy(nullptr);
    if (hadFocus) {
        mpCommandLine->setFocus(Qt::OtherFocusReason);
    }
    mpCommandLine->removeEventFilter(this);
    // A game toggling ECHO takes the box away before the player has finished typing a command into the
    // command line. What they typed there goes back; what they typed into the box may be a password, and
    // so may text typed ahead of a slow prompt when the connection drops instead.
    QString typedAhead = std::exchange(mPasswordEntryTypedAhead, QString());
    if (mpHost->passwordEntryClosedByTheGame() && pEntry->holdsOnlyTypedAhead() && mpCommandLine->toPlainText().isEmpty()) {
        mpCommandLine->restorePlayerTypedLine(typedAhead);
    } else {
        typedAhead.fill(QChar::Null);
    }
    // Hidden before the deferred delete, or a WONT and a WILL in one read leave
    // two boxes alive. Qt zero-fills only a password-mode line edit's text.
    pEntry->setEchoMode(QLineEdit::Password);
    pEntry->hide();
    pEntry->deleteLater();
}

bool TMainConsole::eventFilter(QObject* watched, QEvent* event)
{
    // A bar shown or hidden has the layout resize this frame but not the console, so no
    // resizeEvent() sizes the display in it. Not sized mid-layout, while the frame's
    // ancestors are still at their old size: the panes would count rows that are clipped.
    if (watched == mpMainFrame && event->type() == QEvent::Resize && !mMainDisplayLayoutPending) {
        mMainDisplayLayoutPending = true;
        using namespace std::chrono_literals;
        QTimer::singleShot(0ms, this, [this]() {
            mMainDisplayLayoutPending = false;
            // a console a tab switch has made zero wide is left alone, as resizeEvent() leaves it
            if (width() && mpCommandLine && !mpCommandLine->isHidden()) {
                mBorders = mpHost->borders();
                layoutMainDisplay();
            }
        });
    }
    if (watched == mpMainFrame && event->type() == QEvent::Resize && mpCommandLine && mpCommandLine->parentWidget() == mpMainFrame) {
        fitMainCommandLineSoon();
    }
    if (mpPasswordEntry && watched == mpCommandLine && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        mpPasswordEntry->setGeometry(mpCommandLine->geometry());
    }
    // The splitter's handle and the window both narrow the field, and neither restyles the foot
    if (watched == mpBufferSearchBox && event->type() == QEvent::Resize) {
        fitSearchSideWidgets();
    }
    return TConsole::eventFilter(watched, event);
}

#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
// Caret mode's keyboard grab outranks the active window, so holding on to it would keep every key from the script editor
void TMainConsole::slot_focusWindowChanged(QWindow* pFocusWindow)
{
    if (pFocusWindow != window()->windowHandle()) {
        mUpperPane->releaseKeyboard();
    } else if (mpHost && mpHost->caretEnabled() && window()->focusWidget() == mUpperPane) {
        mUpperPane->grabKeyboard();
    }
}
#endif

void TMainConsole::recordActiveCommandLine(TCommandLine* pCommandLine)
{
    if (!pCommandLine || mpHost->isClosingDown()) {
        return;
    }
    mLastCommandLineUsed.removeAll(QPointer<TCommandLine>(pCommandLine));
    mLastCommandLineUsed.push(QPointer<TCommandLine>(pCommandLine));
}

void TMainConsole::forgetCommandLine(TCommandLine* pCommandLine)
{
    if (pCommandLine && !mpHost->isClosingDown()) {
        mLastCommandLineUsed.removeAll(QPointer<TCommandLine>(pCommandLine));
    }
}

TCommandLine* TMainConsole::activeCommandLine()
{
    TCommandLine* pCommandLine = nullptr;
    if (mpHost->isClosingDown() || mLastCommandLineUsed.isEmpty()) {
        return nullptr;
    }

    do {
        pCommandLine = mLastCommandLineUsed.top();
        if (!pCommandLine) {
            mLastCommandLineUsed.pop();
        }
    } while (!mLastCommandLineUsed.isEmpty() && !pCommandLine);

    return pCommandLine;
}

void TMainConsole::focusActiveCommandLine()
{
    focusActiveCommandLine(nullptr);
}

// A script hid it or something holding it, as switching between tabs of miniconsoles
// does: showing its console again to give it the keyboard would undo that
static bool hiddenWithin(const QWidget* pWidget, const QWidget* pMainConsole)
{
    for (; pWidget && pWidget != pMainConsole && !pWidget->isWindow(); pWidget = pWidget->parentWidget()) {
        if (pWidget->isHidden()) {
            return true;
        }
    }
    return false;
}

void TMainConsole::focusActiveCommandLine(const QWidget* pWindow)
{
    using namespace std::chrono_literals;

    TCommandLine* pCommandLine = activeCommandLine();
    if (pCommandLine && (hiddenWithin(pCommandLine, this) || (pWindow && pCommandLine->window() != pWindow))) {
        pCommandLine = nullptr;
        // The setFocus() below may land only once the window activates, as a Qt::ActiveWindowFocusReason
        // focus-in that TCommandLine does not record, so record the line it gives the keyboard here
        recordActiveCommandLine(mpCommandLine);
    }
    TCommandLine* targetCommandLine = pCommandLine ? pCommandLine : mpCommandLine.data();
    if (!targetCommandLine) {
        return;
    }

    targetCommandLine->activateWindow();
    TConsole* pConsole = pCommandLine ? pCommandLine->console() : this;
    pConsole->show();
    pConsole->raise();
    pConsole->repaint();
    targetCommandLine->setFocus(Qt::OtherFocusReason);

    // For Steam Deck and other environments where focus might be unreliable,
    // add additional focus attempts with slight delays. The command line
    // can be destroyed before they fire - a user window closing, or the
    // view going down while the Host stays - and a raw pointer would then
    // be read off freed memory, so they hold it by QPointer. They are timed
    // against the Host so that they end with the profile, not with this console.
    // A later hand-off, such as the player turning caret mode on, stands them down.
    const QPointer<TCommandLine> pTarget(targetCommandLine);
    Host* pHost = mpHost;
    const quint64 handOff = ++pHost->mKeyboardHandOffs;
    const auto retry = [pTarget, pHost, handOff]() {
        if (pTarget && pHost->mKeyboardHandOffs == handOff && !pTarget->hasFocus()) {
            pTarget->setFocus(Qt::OtherFocusReason);
        }
    };
    QTimer::singleShot(10ms, pHost, retry);
    QTimer::singleShot(50ms, pHost, retry);
}

// Also a closed dock, which is a window of its own while floating. A profile tab switch hides only the main
// console, where hiddenWithin() stops, so it does not count.
static bool hiddenFromPlayer(const QWidget* pWidget, const QWidget* pMainConsole)
{
    if (hiddenWithin(pWidget, pMainConsole)) {
        return true;
    }
    const QWidget* pWindow = pWidget->window();
    return pWindow->isHidden() && qobject_cast<const QDockWidget*>(pWindow);
}

std::pair<bool, QString> TMainConsole::setMainCommandLineGeometry(const QString& windowname, const int x, const int y, const int width, const int height, const int maxHeight)
{
    using namespace std::chrono_literals;

    if (mpHost->parentWindowMissing(windowname)) {
        return {false, qsl("window '%1' not found").arg(windowname)};
    }
    const bool inMainWindow = windowname.isEmpty() || !windowname.compare(QLatin1String("main"), Qt::CaseInsensitive);
    QWidget* pParent = inMainWindow ? mpMainFrame : parentWidgetFor(windowname);
    if (!pParent || !mpCommandLine) {
        return {false, qsl("window '%1' not found").arg(windowname)};
    }
    // It would only go straight back to the footer
    if (!inMainWindow && hiddenFromPlayer(pParent, this)) {
        return {false, qsl("window '%1' is hidden").arg(windowname)};
    }

    auto& placement = mMainCommandLinePlacement;
    const bool wasPlaced = placement.mPlaced;
    const QRect asked(x, y, width, height);
    if (wasPlaced && mpCommandLine->parentWidget() == pParent && placement.mRect == asked && placement.mMaxHeight == maxHeight) {
        mpCommandLine->raise();
        if (mpPasswordEntry) {
            mpPasswordEntry->raise();
        }
        return {true, QString()};
    }
    // Before it leaves the footer, so the main window size reported as it goes already leaves the footer out
    placement.mPlaced = true;
    placement.mWindowName = inMainWindow ? qsl("main") : windowname;
    placement.mRect = asked;
    placement.mMaxHeight = maxHeight;
    // Its new height goes out after "placed"
    const bool heightsHeld = std::exchange(placement.mHeightsHeld, true);

    bool held = false;
    bool windowActive = false;
    if (mpCommandLine->parentWidget() != pParent) {
        held = takeMainCommandLineFocus(windowActive);
        stopWatchingMainCommandLineParent();
        if (!wasPlaced) {
            layoutLayer2->removeWidget(mpCommandLine);
        }
        mpCommandLine->setParent(pParent);
        mpCommandLine->show();
        if (mpPasswordEntry) {
            mpPasswordEntry->setParent(pParent);
            mpPasswordEntry->show();
        }
        if (!inMainWindow) {
            watchMainCommandLineParent();
        }
    }
    if (!wasPlaced) {
        foot()->hide();
    }

    // The width first, as the rows adjustHeight() counts depend on it
    mpCommandLine->setGeometry(shownMainCommandLineRect());
    mpCommandLine->adjustHeight();
    // A hidden line wraps its text to a new width only once shown
    QTimer::singleShot(0ms, mpCommandLine.data(), &TCommandLine::adjustHeight);
    mpCommandLine->raise();
    if (mpPasswordEntry) {
        mpPasswordEntry->setGeometry(mpCommandLine->geometry());
        mpPasswordEntry->raise();
    }
    positionFindBar();
    if (held) {
        giveMainCommandLineFocus(windowActive);
    }
    placement.mHeightsHeld = heightsHeld;
    const QPointer<TMainConsole> pSelf(this);
    raiseMainCommandLineMovedEvent(qsl("placed"), !wasPlaced);
    if (pSelf) {
        announceMainCommandLineHeight();
    }
    return {true, QString()};
}

bool TMainConsole::resetMainCommandLineGeometry()
{
    if (!mMainCommandLinePlacement.mPlaced) {
        return false;
    }
    returnMainCommandLineToFoot();
    return true;
}

std::optional<std::pair<QString, QRect>> TMainConsole::mainCommandLineGeometry() const
{
    if (!mMainCommandLinePlacement.mPlaced) {
        return std::nullopt;
    }
    return std::make_pair(mMainCommandLinePlacement.mWindowName, mMainCommandLinePlacement.mRect);
}

// The widget clips off whatever lies outside it. The asked rectangle stays the stored one, so the line goes back
// toward it as the widget grows; one with no size yet, not laid out, leaves it as asked until its first resize.
QRect TMainConsole::shownMainCommandLineRect() const
{
    const QRect& asked = mMainCommandLinePlacement.mRect;
    const QWidget* pParent = mpCommandLine ? mpCommandLine->parentWidget() : nullptr;
    if (!pParent) {
        return asked;
    }
    // A scroll box's content grows to the right and down to take in its children, but not up or to the left
    if (qobject_cast<const TScrollBoxWidget*>(pParent)) {
        return {std::max(0, asked.x()), std::max(0, asked.y()), asked.width(), asked.height()};
    }
    if (pParent->width() <= 0 || pParent->height() <= 0) {
        return asked;
    }
    const int width = std::clamp(std::min(asked.width(), pParent->width()), mpCommandLine->minimumWidth(), mpCommandLine->maximumWidth());
    const int height = std::clamp(std::min(asked.height(), pParent->height()), mpCommandLine->minimumHeight(), mpCommandLine->maximumHeight());
    const int x = std::max(0, std::min(asked.x(), pParent->width() - width));
    const int y = std::max(0, std::min(asked.y(), pParent->height() - height));
    return {x, y, width, height};
}

void TMainConsole::fitMainCommandLineSoon()
{
    using namespace std::chrono_literals;

    auto& placement = mMainCommandLinePlacement;
    if (!placement.mPlaced || placement.mFitPending) {
        return;
    }
    placement.mFitPending = true;
    QTimer::singleShot(0ms, this, [this]() {
        mMainCommandLinePlacement.mFitPending = false;
        if (!mMainCommandLinePlacement.mPlaced || !mpCommandLine) {
            return;
        }
        // The width first, as the rows adjustHeight() counts depend on it
        mpCommandLine->resize(shownMainCommandLineRect().width(), mpCommandLine->height());
        mpCommandLine->adjustHeight();
    });
}

void TMainConsole::fitPlacedCommandLine(const int wantedHeight)
{
    auto& placement = mMainCommandLinePlacement;
    placement.mWantedHeight = wantedHeight;
    const QRect shown = shownMainCommandLineRect();
    // Not above its window's top edge: the window would cut those rows off, out of reach of scrolling
    int tallest = std::max(shown.height(), shown.y() + shown.height());
    if (placement.mMaxHeight) {
        tallest = std::min(tallest, placement.mMaxHeight);
    }
    int fittedHeight = wantedHeight;
    if (wantedHeight > tallest) {
        // It scrolls, a whole row at a time, so room for part of another row would only show that part cut off
        int rows = 1;
        while (rows < 10 && mpCommandLine->heightForRows(rows + 1) <= tallest) {
            ++rows;
        }
        fittedHeight = std::min(tallest, mpCommandLine->heightForRows(rows));
    }
    fittedHeight = std::max(shown.height(), fittedHeight);
    const QRect fitted(shown.x(), shown.y() + shown.height() - fittedHeight, shown.width(), fittedHeight);
    if (mpCommandLine->geometry() == fitted) {
        return;
    }
    const bool grown = fittedHeight > mpCommandLine->height();
    mpCommandLine->setGeometry(fitted);
    // Over what it has grown into
    if (grown) {
        mpCommandLine->raise();
        if (mpPasswordEntry) {
            mpPasswordEntry->raise();
        }
    }
    positionFindBar();
}

void TMainConsole::announceMainCommandLineHeight()
{
    auto& placement = mMainCommandLinePlacement;
    if (placement.mHeightsHeld) {
        return;
    }
    const QPointer<TMainConsole> pSelf(this);
    placement.mHeightsHeld = true;
    // A handler may place the line again, which is announced once it returns; a few rounds bound a handler that
    // never settles
    for (int round = 0; round < 3; ++round) {
        if (!pSelf || !placement.mPlaced || !mpCommandLine || mpHost->isClosingDown()) {
            break;
        }
        const std::pair<int, int> heights{mpCommandLine->height(), placement.mWantedHeight};
        if (placement.mAnnouncedHeights == heights) {
            break;
        }
        placement.mAnnouncedHeights = heights;
        TEvent event{};
        event.mArgumentList.append(qsl("sysMainCommandLineHeightChanged"));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        event.mArgumentList.append(QString::number(heights.first));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
        event.mArgumentList.append(QString::number(heights.second));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
        mpHost->raiseEvent(event);
    }
    if (pSelf) {
        placement.mHeightsHeld = false;
    }
}

bool TMainConsole::takeMainCommandLineFocus(bool& windowActive)
{
    windowActive = false;
    if (!mpCommandLine) {
        return false;
    }
    QWidget* pWindow = mpCommandLine->window();
    QWidget* pFocused = pWindow->focusWidget();
    if (!pFocused || (pFocused != mpCommandLine && pFocused != mpPasswordEntry)) {
        return false;
    }
    windowActive = pWindow->isActiveWindow();
    pFocused->clearFocus();
    return true;
}

void TMainConsole::giveMainCommandLineFocus(const bool windowActive)
{
    if (!mpCommandLine) {
        return;
    }
    if (windowActive && !mpCommandLine->isActiveWindow()) {
        mpCommandLine->activateWindow();
    }
    // Through the focus proxy to the password box while that is open
    mpCommandLine->setFocus(Qt::OtherFocusReason);
}

void TMainConsole::watchMainCommandLineParent()
{
    using namespace std::chrono_literals;

    stopWatchingMainCommandLineParent();
    QWidget* pParent = mpCommandLine ? mpCommandLine->parentWidget() : nullptr;
    if (!pParent || pParent == mpMainFrame) {
        return;
    }
    // Checked once Qt has finished what hid or moved something: a dock being floated is hidden and shown again
    const auto onChange = [this]() {
        if (mMainCommandLinePlacement.mCheckPending) {
            return;
        }
        mMainCommandLinePlacement.mCheckPending = true;
        QTimer::singleShot(0ms, this, [this]() {
            mMainCommandLinePlacement.mCheckPending = false;
            checkMainCommandLineParent();
        });
    };
    // From the parent's ~QWidget, which deletes the line next, so it is taken back now. What runs scripts waits.
    const auto onParentDestroyed = [this]() {
        bool windowActive = false;
        const bool held = takeMainCommandLineFocus(windowActive);
        takeMainCommandLineBack();
        QTimer::singleShot(0ms, this, [this, held, windowActive]() {
            if (mMainCommandLinePlacement.mPlaced) {
                return;
            }
            settleMainCommandLineInFoot();
            if (held) {
                giveMainCommandLineFocus(windowActive);
            }
            raiseMainCommandLineMovedEvent(qsl("footer"), true);
        });
    };
    const auto onParentResized = [this]() {
        fitMainCommandLineSoon();
    };
    mMainCommandLinePlacement.mpWatcher = new MainCommandLineWatcher(this, pParent, this, onChange, onParentResized, onParentDestroyed);
}

void TMainConsole::stopWatchingMainCommandLineParent()
{
    if (auto pWatcher = static_cast<MainCommandLineWatcher*>(mMainCommandLinePlacement.mpWatcher.data())) {
        pWatcher->stop();
    }
    mMainCommandLinePlacement.mpWatcher = nullptr;
}

void TMainConsole::checkMainCommandLineParent()
{
    if (!mMainCommandLinePlacement.mPlaced || !mpCommandLine) {
        return;
    }
    QWidget* pParent = mpCommandLine->parentWidget();
    if (pParent == mpMainFrame) {
        return;
    }
    if (pParent && !hiddenFromPlayer(pParent, this)) {
        // An ancestor may have moved
        watchMainCommandLineParent();
        return;
    }
    returnMainCommandLineToFoot();
}

void TMainConsole::releaseMainCommandLineFrom(const QWidget* pWindow)
{
    if (mMainCommandLinePlacement.mPlaced && mpCommandLine && pWindow && pWindow->isAncestorOf(mpCommandLine)) {
        returnMainCommandLineToFoot();
    }
}

void TMainConsole::returnMainCommandLineToFoot()
{
    bool windowActive = false;
    const bool held = takeMainCommandLineFocus(windowActive);
    takeMainCommandLineBack();
    settleMainCommandLineInFoot();
    if (held) {
        giveMainCommandLineFocus(windowActive);
    }
    raiseMainCommandLineMovedEvent(qsl("footer"), true);
}

void TMainConsole::takeMainCommandLineBack()
{
    auto& placement = mMainCommandLinePlacement;
    placement.mPlaced = false;
    placement.mWindowName.clear();
    placement.mRect = QRect();
    placement.mMaxHeight = 0;
    placement.mWantedHeight = 0;
    placement.mAnnouncedHeights.reset();
    stopWatchingMainCommandLineParent();
    // The find bar stood in for the footer, so the search goes back with the line, marks and all
    const bool searching = returnSearchWidgetsToFoot();
    if (!mpCommandLine) {
        return;
    }
    mpCommandLine->setParent(layerCommandLine);
    layoutLayer2->insertWidget(0, mpCommandLine);
    mpCommandLine->show();
    if (mpPasswordEntry) {
        mpPasswordEntry->setParent(layerCommandLine);
        mpPasswordEntry->show();
    }
    foot()->show();
    // Not into a field the Compact input line keeps out of sight: the line takes the keyboard then
    if (searching && mpBufferSearchBox->isVisibleTo(this)) {
        mpBufferSearchBox->setFocus(Qt::OtherFocusReason);
    } else if (searching) {
        mpCommandLine->setFocus(Qt::OtherFocusReason);
    }
}

void TMainConsole::settleMainCommandLineInFoot()
{
    using namespace std::chrono_literals;

    if (!mpCommandLine) {
        return;
    }
    // Now rather than when the posted layout requests arrive, so the console is measured with the footer back
    layout()->activate();
    layoutLayer2->activate();
    mpCommandLine->adjustHeight();
    QTimer::singleShot(0ms, mpCommandLine.data(), &TCommandLine::adjustHeight);
    if (mpPasswordEntry) {
        mpPasswordEntry->setGeometry(mpCommandLine->geometry());
        mpPasswordEntry->raise();
    }
}

// The new main window size is in the registry before this event and sysWindowResizeEvent comes after it, so
// handlers of either find the line where its last event said. The other way round, Geyser repositioning on
// sysWindowResizeEvent would place a line coming back to the footer again before its wrapper learnt of it.
void TMainConsole::raiseMainCommandLineMovedEvent(const QString& where, const bool footerChanged)
{
    if (footerChanged) {
        reportMainWindowSize();
    }
    const QPointer<TMainConsole> pSelf(this);
    if (!mpHost->isClosingDown()) {
        TEvent event{};
        event.mArgumentList.append(qsl("sysMainCommandLineMoved"));
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        event.mArgumentList.append(where);
        event.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mpHost->raiseEvent(event);
    }
    // A handler that took the line into or out of the footer again has resized the console for that already
    if (footerChanged && pSelf && mMainCommandLinePlacement.mPlaced == (where == QLatin1String("placed"))) {
        resizeConsole();
    }
}

TCommandLine* TMainConsole::commandLineNamed(const QString& name) const
{
    if (name.isEmpty() || !name.compare(qsl("main"))) {
        return mpCommandLine;
    }
    return mSubCommandLineMap.value(name);
}

// The caret goes to the end, with nothing selected.
static void putTextOnCommandLine(TCommandLine* pN, const QString& text)
{
    pN->setPlainText(text);
    QTextCursor cur = pN->textCursor();
    cur.clearSelection();
    // Not EndOfLine: that is the end of the first row of text that has a newline or wraps
    cur.movePosition(QTextCursor::End);
    pN->setTextCursor(cur);
    pN->adjustHeight();
}

bool TMainConsole::replaceCommandLineText(const QString& name, const QString& text)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    if (pN == mpCommandLine) {
        printToCommandLine(text);
        return true;
    }
    putTextOnCommandLine(pN, text);
    return true;
}

bool TMainConsole::appendCommandLineText(const QString& name, const QString& text)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    if (pN == mpCommandLine) {
        if (mpPasswordEntry) {
            // A script's write is not the player's first edit, which would cancel the auto-login
            const QSignalBlocker blocker(mpPasswordEntry);
            mpPasswordEntry->end(false);
            mpPasswordEntry->insert(text);
            return true;
        }
        printToCommandLine(mpCommandLine->toPlainText() + text);
        return true;
    }
    putTextOnCommandLine(pN, pN->toPlainText() + text);
    return true;
}

bool TMainConsole::clearCommandLine(const QString& name)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    if (pN == mpCommandLine && mpPasswordEntry) {
        mpPasswordEntry->setText(QString());
        return true;
    }
    pN->clear();
    pN->adjustHeight();
    return true;
}

bool TMainConsole::selectCommandLineText(const QString& name)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    if (pN == mpCommandLine && mpPasswordEntry) {
        mpPasswordEntry->selectAll();
        return true;
    }
    pN->selectAll();
    return true;
}

bool TMainConsole::addCommandLineSuggestion(const QString& name, const QString& word)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    pN->addSuggestion(word);
    return true;
}

bool TMainConsole::removeCommandLineSuggestion(const QString& name, const QString& word)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    pN->removeSuggestion(word);
    return true;
}

bool TMainConsole::clearCommandLineSuggestions(const QString& name)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    pN->clearSuggestions();
    return true;
}

bool TMainConsole::addCommandLineBlacklistWord(const QString& name, const QString& word)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    pN->addBlacklist(word);
    return true;
}

bool TMainConsole::removeCommandLineBlacklistWord(const QString& name, const QString& word)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    pN->removeBlacklist(word);
    return true;
}

bool TMainConsole::clearCommandLineBlacklist(const QString& name)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    pN->clearBlacklist();
    return true;
}

bool TMainConsole::addCommandLineMenuItem(const QString& name, const QString& label, const QString& eventName)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    pN->contextMenuItems.insert(label, eventName);
    return true;
}

std::optional<bool> TMainConsole::removeCommandLineMenuItem(const QString& name, const QString& label)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return {};
    }
    return {pN->contextMenuItems.remove(label) != 0};
}

bool TMainConsole::setCommandLineSavesHistory(const QString& name, bool savesHistory)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    pN->mSaveCommands = savesHistory;
    if (pN == mpCommandLine) {
        mpHost->windowRegistry().setMainCommandLineSavesHistory(savesHistory);
    } else {
        mpHost->windowRegistry().setCommandLineSavesHistory(name, savesHistory);
    }
    return true;
}

bool TMainConsole::setCommandLineVisible(const QString& name, bool visible)
{
    auto pN = commandLineNamed(name);
    if (!pN) {
        return false;
    }
    pN->setVisible(visible);
    return true;
}

TConsole* TMainConsole::consoleNamed(const QString& name)
{
    if (name.isEmpty() || !name.compare(qsl("main"))) {
        return this;
    }
    return mSubConsoleMap.value(name);
}

bool TMainConsole::setWindowScrollBarVisible(const QString& name, bool visible)
{
    auto pC = consoleNamed(name);
    if (!pC) {
        return false;
    }
    pC->setScrollBarVisible(visible);
    return true;
}

bool TMainConsole::setWindowHorizontalScrollBarVisible(const QString& name, bool visible)
{
    auto pC = consoleNamed(name);
    if (!pC) {
        return false;
    }
    pC->setHorizontalScrollBar(visible);
    return true;
}

bool TMainConsole::setWindowScrolling(const QString& name, bool enabled)
{
    auto pC = consoleNamed(name);
    if (!pC) {
        return false;
    }
    pC->setScrolling(enabled);
    return true;
}

bool TMainConsole::scrollWindowTo(const QString& name, int line, bool toEnd)
{
    auto pC = consoleNamed(name);
    if (!pC) {
        return false;
    }

    const int numLines = pC->getLastLineNumber();
    if (line >= numLines) {
        toEnd = true;
    } else if (line < 0) {
        line = std::max(numLines + line, 0);
    }

    if (!toEnd) {
        pC->scrollTo(line);
        return true;
    }
    if (!pC->mUpperPane->mIsTailMode) {
        pC->mLowerPane->mCursorY = pC->buffer.size();
        pC->mLowerPane->hide();
        pC->buffer.mCursorY = pC->buffer.size();
        pC->mUpperPane->mCursorY = pC->buffer.size();
        pC->mUpperPane->mCursorX = 0;
        pC->mUpperPane->mIsTailMode = true;
        pC->mUpperPane->updateScreenView();
        pC->mUpperPane->forceUpdate();
    }
    return true;
}

bool TMainConsole::windowFollowsNewLines(const QString& name)
{
    auto pC = consoleNamed(name);
    return pC && pC->mUpperPane->mIsTailMode;
}

std::optional<std::pair<bool, QString>> TMainConsole::setWindowFontFamily(const QString& name, const QString& family, QFont::Weight weight)
{
    auto pC = consoleNamed(name);
    if (!pC) {
        return {};
    }
    if (pC == this) {
        QFont newFont = mpHost->createFontWithSettings(family, mpHost->getDisplayFont().pointSize());
        if (weight != QFont::Normal) {
            newFont.setWeight(weight);
        }
        auto result = mpHost->setDisplayFont(newFont, Host::DisplayFontChange::UserChoice);
        if (result.first) {
            refreshView();
        }
        return {result};
    }

    QFont newFont = mpHost->createFontWithSettings(family, pC->font().pointSize());
    if (weight != QFont::Normal) {
        newFont.setWeight(weight);
    }
    pC->setFont(newFont);
    return {{true, QString()}};
}

bool TMainConsole::setWindowFontSize(const QString& name, int size)
{
    auto pC = consoleNamed(name);
    if (!pC) {
        return false;
    }
    if (pC == this) {
        // the way the profile preferences change it too
        mpHost->setDisplayFontSize(size);
    } else {
        pC->setFontSize(size);
    }
    return true;
}

bool TMainConsole::setWindowCommandLineVisible(const QString& name, bool visible)
{
    auto pC = consoleNamed(name);
    if (!pC) {
        return false;
    }
    pC->setCmdVisible(visible);
    return true;
}

std::pair<bool, QString> TMainConsole::createTextBox(const QString& windowname, const QString& name, int x, int y, int width, int height)
{
    if (name.isEmpty()) {
        return {false, QLatin1String("a text edit cannot have an empty string as its name")};
    }

    // No Host::createTextEdit() wrapper makes this check, unlike the other creators.
    if (mpHost->parentWindowMissing(windowname)) {
        return {false, qsl("window '%1' not found").arg(windowname)};
    }

    if (mpHost->windowRegistry().hasLabel(name)) {
        return {false, qsl("label with the name '%1' already exists").arg(name)};
    }

    auto pT = mTextBoxMap.value(name);

    if (!pT) {
        pT = new TTextBox(mpHost, name, parentWidgetFor(windowname));
        registerTextBox(name, pT);
        pT->resize(width, height);
        pT->move(x, y);
        pT->show();
        reportGeometry(name);
        return {true, QString()};
    }
    return {false, QLatin1String("couldn't create text edit")};
}

bool TMainConsole::setTextBoxText(const QString& name, const QString& text)
{
    auto pT = mTextBoxMap.value(name);
    if (!pT) {
        return false;
    }
    pT->setPlainText(text);
    return true;
}

bool TMainConsole::clearTextBox(const QString& name)
{
    auto pT = mTextBoxMap.value(name);
    if (!pT) {
        return false;
    }
    pT->clear();
    return true;
}

bool TMainConsole::setTextBoxReadOnly(const QString& name, bool readOnly)
{
    auto pT = mTextBoxMap.value(name);
    if (!pT) {
        return false;
    }
    pT->setReadOnly(readOnly);
    return true;
}

bool TMainConsole::setTextBoxPlaceholder(const QString& name, const QString& text)
{
    auto pT = mTextBoxMap.value(name);
    if (!pT) {
        return false;
    }
    pT->setPlaceholderText(text);
    return true;
}

bool TMainConsole::setTextBoxStyleSheet(const QString& name, const QString& styleSheet)
{
    auto pT = mTextBoxMap.value(name);
    if (!pT) {
        return false;
    }
    pT->setStyleSheet(styleSheet);
    return true;
}

bool TMainConsole::setTextBoxFont(const QString& name, const QFont& font)
{
    auto pT = mTextBoxMap.value(name);
    if (!pT) {
        return false;
    }
    pT->setFont(font);
    return true;
}

bool TMainConsole::setTextBoxTabMovesFocus(const QString& name, bool tabMovesFocus)
{
    auto pT = mTextBoxMap.value(name);
    if (!pT) {
        return false;
    }
    pT->setTabChangesFocus(tabMovesFocus);
    return true;
}

std::optional<QPoint> TMainConsole::mousePosition() const
{
    return mpMainFrame->mapFromGlobal(QCursor::pos());
}

bool TMainConsole::hasKeyboardFocus() const
{
    return hasFocus();
}

bool TMainConsole::setLabelClickThrough(const QString& name, bool clickThrough)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->setClickThrough(clickThrough);
    return true;
}

bool TMainConsole::setLabelLinkStyle(const QString& name, const QString& linkColor, const QString& linkVisitedColor, bool underline)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->setLinkStyle(linkColor, linkVisitedColor, underline);
    return true;
}

bool TMainConsole::resetLabelLinkStyle(const QString& name)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->resetLinkStyle();
    return true;
}

bool TMainConsole::clearLabelVisitedLinks(const QString& name)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->clearVisitedLinks();
    return true;
}

bool TMainConsole::showLabel(const QString& name)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->show();
    return true;
}

bool TMainConsole::hideLabel(const QString& name)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->hide();
    return true;
}

bool TMainConsole::resizeLabel(const QString& name, int width, int height)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->resize(width, height);
    reportGeometry(name);
    return true;
}

bool TMainConsole::moveLabel(const QString& name, int x, int y)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->move(x, y);
    reportGeometry(name);
    return true;
}

// A scroll box wins over a user window of the same name.
QWidget* TMainConsole::parentWidgetFor(const QString& windowname) const
{
    QWidget* pW = mpMainFrame;
    if (auto pD = mDockWidgetMap.value(windowname)) {
        pW = pD->widget();
    }
    if (auto pSW = mScrollBoxMap.value(windowname)) {
        pW = pSW->widget();
    }
    return pW;
}

bool TMainConsole::reparentLabel(const QString& windowname, const QString& name, int x, int y, bool show)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }

    QWidget* pW = parentWidgetFor(windowname);

    pL->setParent(pW);
    pL->move(x, y);
    if (show) {
        pL->show();
    }
    reportGeometry(name);
    reportVisibilityWithin(pL);
    return true;
}

bool TMainConsole::setLabelText(const QString& name, const QString& text)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->setText(text);
    return true;
}

std::pair<bool, QString> TMainConsole::setLabelMovie(const QString& name, const QString& moviePath)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return {false, qsl("label '%1' does not exist").arg(name)};
    }

    // Validate with a throwaway QMovie first, so neither the label's movie nor the gif tracker gets a non-movie.
    if (const QMovie candidate(moviePath); !candidate.isValid()) {
        return {false, qsl("no valid movie found at '%1'").arg(moviePath)};
    }

    auto myMovie = pL->mpMovie;
    if (!myMovie) {
        myMovie = new QMovie();
        mpHost->getGifTracker()->registerGif(myMovie);
        myMovie->setCacheMode(QMovie::CacheAll);
        pL->mpMovie = myMovie;
        myMovie->setParent(pL);
    }

    myMovie->setFileName(moviePath);
    myMovie->stop();
    pL->setMovie(myMovie);
    pL->model().setText(pL->text());
    pL->imageMayHaveChanged();
    myMovie->start();
    return {true, QString()};
}

bool TMainConsole::setLabelBackgroundColor(const QString& name, const QColor& color)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->setBackgroundColor(color);
    return true;
}

std::optional<QColor> TMainConsole::getLabelBackgroundColor(const QString& name) const
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return {};
    }
    // From the palette, as always; TLabel re-stamps it with the last set colour, so a caller's own
    // background-color stylesheet may paint something else.
    return {pL->palette().color(QPalette::Window)};
}

bool TMainConsole::setLabelBackgroundImage(const QString& name, const QString& path)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    return pL->setBackgroundImage(path);
}

bool TMainConsole::resetLabelBackgroundImage(const QString& name)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->resetBackgroundImage();
    return true;
}

bool TMainConsole::setLabelSvgTint(const QString& name, const QColor& color)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->setSvgTint(color);
    return true;
}

bool TMainConsole::resetLabelSvgTint(const QString& name)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->clearSvgTint();
    return true;
}

bool TMainConsole::setLabelSvgRotation(const QString& name, double angle)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->setSvgRotation(angle);
    return true;
}

bool TMainConsole::resetLabelSvgRotation(const QString& name)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->setSvgRotation(0.0);
    return true;
}

bool TMainConsole::setLabelSvgShear(const QString& name, double shearX, double shearY)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->setSvgShear(shearX, shearY);
    return true;
}

bool TMainConsole::resetLabelSvgShear(const QString& name)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->setSvgShear(0.0, 0.0);
    return true;
}

bool TMainConsole::resetLabelSvgTransform(const QString& name)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->resetSvgTransform();
    return true;
}

bool TMainConsole::setLabelFont(const QString& name, const QFont& font)
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return false;
    }
    pL->setFont(font);
    return true;
}

// QLabel's movie rather than TLabel::mpMovie: setting a label's text drops the
// movie from the QLabel while the label keeps it for reuse.
std::optional<bool> TMainConsole::labelShowsMovie(const QString& name) const
{
    auto pL = mLabelMap.value(name);
    if (!pL) {
        return {};
    }
    return {pL->movie() != nullptr};
}

bool TMainConsole::startLabelMovie(const QString& name)
{
    auto pL = mLabelMap.value(name);
    auto movie = pL ? pL->movie() : nullptr;
    if (!movie) {
        return false;
    }
    movie->start();
    return true;
}

bool TMainConsole::pauseLabelMovie(const QString& name)
{
    auto pL = mLabelMap.value(name);
    auto movie = pL ? pL->movie() : nullptr;
    if (!movie) {
        return false;
    }
    movie->setPaused(true);
    return true;
}

bool TMainConsole::setLabelMovieFrame(const QString& name, int frame)
{
    auto pL = mLabelMap.value(name);
    auto movie = pL ? pL->movie() : nullptr;
    if (!movie) {
        return false;
    }
    return movie->jumpToFrame(frame);
}

bool TMainConsole::setLabelMovieSpeed(const QString& name, int percent)
{
    auto pL = mLabelMap.value(name);
    auto movie = pL ? pL->movie() : nullptr;
    if (!movie) {
        return false;
    }
    movie->setSpeed(percent);
    return true;
}

bool TMainConsole::scaleLabelMovie(const QString& name, bool followLabelSize)
{
    auto pL = mLabelMap.value(name);
    auto movie = pL ? pL->movie() : nullptr;
    if (!movie) {
        return false;
    }
    movie->setScaledSize(pL->size());
    // only drop the movie-scaling connection, so that asking twice does not
    // connect it twice; other consumers of the label's resized signal must
    // stay connected
    QObject::disconnect(pL, &TLabel::resized, movie, nullptr);
    if (followLabelSize) {
        connect(pL, &TLabel::resized, movie, [=] {
            movie->setScaledSize(pL->size());
        });
    }
    return true;
}

void TMainConsole::closeSubConsole(const QString& name)
{
    auto pC = mSubConsoleMap.value(name);
    if (!pC) {
        return;
    }

    // Only a user window has a dock; remove it first or the main window keeps its space.
    if (auto pD = mDockWidgetMap.value(name)) {
        mudlet::self()->removeDockWidget(pD);
    }

    // Takes the name out of both maps by way of TConsole::closeEvent() - during
    // shutdown, the only time this runs; outside it close() only hides.
    pC->close();
}

void TMainConsole::changeSubConsoleColors(const QString& name)
{
    if (auto pC = mSubConsoleMap.value(name)) {
        pC->changeColors();
    }
}

bool TMainConsole::showSubConsole(const QString& name)
{
    if (!subConsoleWidget(name)) {
        return false;
    }
    if (auto pD = mDockWidgetMap.value(name)) {
        pD->update();
        pD->show();
    }
    return showWindow(name);
}

bool TMainConsole::hideSubConsole(const QString& name)
{
    if (!subConsoleWidget(name)) {
        return false;
    }
    if (auto pD = mDockWidgetMap.value(name)) {
        pD->hide();
        pD->update();
    }
    return hideWindow(name);
}

bool TMainConsole::resizeSubConsole(const QString& name, int width, int height)
{
    auto pC = mSubConsoleMap.value(name);
    if (!pC) {
        return false;
    }
    if (auto pD = mDockWidgetMap.value(name)) {
        if (!pD->isFloating()) {
            // A docked widget's size belongs to the main window's layout:
            pD->setFloating(true);
        }
        pD->resize(width, height);
        reportGeometry(name);
        return true;
    }
    pC->resize(width, height);
    reportGeometry(name);
    return true;
}

bool TMainConsole::moveSubConsole(const QString& name, int x, int y)
{
    auto pC = mSubConsoleMap.value(name);
    if (!pC) {
        return false;
    }
    if (auto pD = mDockWidgetMap.value(name)) {
        if (!pD->isFloating()) {
            // A docked widget's position belongs to the main window's layout:
            pD->setFloating(true);
        }
        pD->move(x, y);
        reportGeometry(name);
        return true;
    }
    pC->move(x, y);
    pC->mOldX = x;
    pC->mOldY = y;
    reportGeometry(name);
    return true;
}

// The non-label half of setWindow()'s dispatch, tried in a fixed order, so that
// a name held by two kinds of element always moves the same one.
std::pair<bool, QString> TMainConsole::reparentWindow(const QString& windowname, const QString& name, int x, int y, bool show)
{
    QWidget* pElement = nullptr;
    auto pC = mSubConsoleMap.value(name);
    if (pC) {
        pElement = pC;
    } else if (auto pS = mScrollBoxMap.value(name)) {
        pElement = pS;
    } else if (auto pN = mSubCommandLineMap.value(name)) {
        pElement = pN;
    } else if (auto pT = mTextBoxMap.value(name)) {
        pElement = pT;
    } else if (mpMapper && !name.compare(QLatin1String("mapper"), Qt::CaseInsensitive)) {
        pElement = mpMapper;
    }
    if (!pElement) {
        return {false, qsl("element '%1' not found").arg(name)};
    }

    QWidget* pW = parentWidgetFor(windowname);
    // setParent() accepts a cycle, after which Qt walks the parent chain forever
    for (QWidget* pAncestor = pW; pAncestor; pAncestor = pAncestor->parentWidget()) {
        if (pAncestor == pElement) {
            return {false, qsl("element '%1' cannot be moved into itself or into one of its own children").arg(name)};
        }
    }

    if (pC) {
        pC->mOldX = x;
        pC->mOldY = y;
    }
    pElement->setParent(pW);
    pElement->move(x, y);
    if (show) {
        pElement->show();
    }
    reportGeometry(name);
    reportVisibilityWithin(pElement);
    return {true, QString()};
}

std::optional<QSize> TMainConsole::consoleFontSize(const QString& name) const
{
    const TConsole* pC = (name.isEmpty() || name == qsl("main")) ? this : mSubConsoleMap.value(name).data();
    if (!pC) {
        return {};
    }

    const QFontMetrics fontMetrics(pC->mUpperPane->fontMetrics());
    return {QSize(fontMetrics.horizontalAdvance(QChar('W')), fontMetrics.height())};
}

std::optional<int> TMainConsole::consoleColumnWidth(const QString& name) const
{
    const TConsole* pC = (name.isEmpty() || name == qsl("main")) ? this : mSubConsoleMap.value(name).data();
    if (!pC) {
        return {};
    }

    // What TTextEdit::updateScreenView() sizes its cells by
    return {pC->mUpperPane->fontMetrics().averageCharWidth()};
}

bool TMainConsole::setSubConsoleBackgroundColor(const QString& name, const QColor& color)
{
    auto pC = mSubConsoleMap.value(name);
    if (!pC) {
        return false;
    }
    pC->setConsoleBgColor(color.red(), color.green(), color.blue(), color.alpha());
    return true;
}

bool TMainConsole::setSubConsoleBackgroundImage(const QString& name, const QString& path, int mode)
{
    auto pC = mSubConsoleMap.value(name);
    if (!pC) {
        return false;
    }
    pC->setConsoleBackgroundImage(path, mode);
    return true;
}

bool TMainConsole::resetSubConsoleBackgroundImage(const QString& name)
{
    auto pC = mSubConsoleMap.value(name);
    if (!pC) {
        return false;
    }
    pC->resetConsoleBackgroundImage();
    return true;
}

bool TMainConsole::setSubConsoleCommandBackgroundColor(const QString& name, const QColor& color)
{
    auto pC = mSubConsoleMap.value(name);
    if (!pC) {
        return false;
    }
    pC->setCommandBgColor(color.red(), color.green(), color.blue(), color.alpha());
    return true;
}

bool TMainConsole::setSubConsoleCommandForegroundColor(const QString& name, const QColor& color)
{
    auto pC = mSubConsoleMap.value(name);
    if (!pC) {
        return false;
    }
    pC->setCommandFgColor(color.red(), color.green(), color.blue(), color.alpha());
    return true;
}

// A name can be several of these; this is the order the core has always resolved it in.
QWidget* TMainConsole::plainWindowWidget(const QString& name) const
{
    if (auto pS = mScrollBoxMap.value(name)) {
        return pS;
    }
    if (auto pN = mSubCommandLineMap.value(name)) {
        return pN;
    }
    if (auto pV = mImageViewportMap.value(name)) {
        return pV;
    }
    // Keep mTextBoxMap as the final fallback (returns nullptr if not found)
    // so Label geometry and visibility functions continue working unchanged.
    return mTextBoxMap.value(name);
}

bool TMainConsole::showPlainWindow(const QString& name)
{
    auto pW = plainWindowWidget(name);
    if (!pW) {
        return false;
    }
    pW->show();
    return true;
}

bool TMainConsole::hidePlainWindow(const QString& name)
{
    auto pW = plainWindowWidget(name);
    if (!pW) {
        return false;
    }
    pW->hide();
    return true;
}

bool TMainConsole::resizePlainWindow(const QString& name, int width, int height)
{
    auto pW = plainWindowWidget(name);
    if (!pW) {
        return false;
    }
    pW->resize(width, height);
    reportGeometry(name);
    return true;
}

bool TMainConsole::movePlainWindow(const QString& name, int x, int y)
{
    auto pW = plainWindowWidget(name);
    if (!pW) {
        return false;
    }
    pW->move(x, y);
    reportGeometry(name);
    return true;
}

bool TMainConsole::setCommandLineAction(const QString& name, const int func)
{
    auto pN = mSubCommandLineMap.value(name);
    if (!pN) {
        return false;
    }
    pN->setAction(func);
    return true;
}

bool TMainConsole::resetCommandLineAction(const QString& name)
{
    auto pN = mSubCommandLineMap.value(name);
    if (!pN) {
        return false;
    }
    pN->resetAction();
    return true;
}

void TMainConsole::setProfileStyleSheet(const QString& styleSheet)
{
    setStyleSheet(styleSheet);
    // Its design rules for buttons and fields go while this sheet names them, and come back once it does not
    applyFootStyle();
    for (const auto& [name, pDockWidget] : mDockWidgetMap.asKeyValueRange()) {
        pDockWidget->setStyleSheet(styleSheet);
        mpHost->windowRegistry().setUserWindowStyleSheet(name, pDockWidget->styleSheet());
    }
    if (mpDockableMapWidget) {
        mpDockableMapWidget->setStyleSheet(styleSheet);
    }
}

void TMainConsole::setToolBarLayoutChanged(TToolBar* pToolBar)
{
    if (!mToolBarLayoutChanges.contains(pToolBar)) {
        pToolBar->setProperty("layoutChanged", QVariant(true));
        mToolBarLayoutChanges.append(pToolBar);
    }
}

bool TMainConsole::commitToolBarLayoutChanges()
{
    bool updated = false;
    for (const auto& pToolBar : std::as_const(mToolBarLayoutChanges)) {
        if (!pToolBar) {
            continue;
        }
        if (Q_UNLIKELY(!pToolBar->property("layoutChanged").isValid())) {
            qWarning().nospace().noquote() << "TMainConsole::commitToolBarLayoutChanges() WARNING - was about to check for \"layoutChanged\" meta-property on a toolbar without that property!";
        } else if (pToolBar->property("layoutChanged").toBool()) {
            pToolBar->setProperty("layoutChanged", QVariant(false));
            updated = true;
        }
    }
    mToolBarLayoutChanges.clear();
    return updated;
}

// For a layout just restored: the flags stay raised but are no longer counted.
void TMainConsole::discardToolBarLayoutChanges()
{
    mToolBarLayoutChanges.clear();
}

void TMainConsole::setDockLayoutChanged(const QString& name)
{
    if (auto pD = mDockWidgetMap.value(name)) {
        pD->setProperty("layoutChanged", QVariant(true));
    }
}

// True only when there was a raised flag to clear, which is what tells the
// caller the layout is worth saving.
bool TMainConsole::clearDockLayoutChanged(const QString& name)
{
    auto pD = mDockWidgetMap.value(name);
    if (Q_LIKELY(pD) && pD->property("layoutChanged").toBool()) {
        pD->setProperty("layoutChanged", QVariant(false));
        return true;
    }
    return false;
}

bool TMainConsole::raiseWindow(const QString& name)
{
    auto pC = mSubConsoleMap.value(name);
    auto pL = mLabelMap.value(name);
    auto pM = mpMapper;
    auto pN = mSubCommandLineMap.value(name);
    auto pS = mScrollBoxMap.value(name);
    auto pT = mTextBoxMap.value(name);

    if (pC) {
        pC->raise();
        return true;
    }
    if (pL) {
        pL->raise();
        return true;
    }
    if (pM && !name.compare(QLatin1String("mapper"), Qt::CaseInsensitive)) {
        pM->raise();
        return true;
    }
    if (pS) {
        pS->raise();
        return true;
    }
    if (pN) {
        pN->raise();
        return true;
    }
    if (pT) {
        pT->raise();
        return true;
    }

    return false;
}

bool TMainConsole::lowerWindow(const QString& name)
{
    auto pC = mSubConsoleMap.value(name);
    auto pL = mLabelMap.value(name);
    auto pM = mpMapper;
    auto pN = mSubCommandLineMap.value(name);
    auto pS = mScrollBoxMap.value(name);
    auto pT = mTextBoxMap.value(name);

    if (pC) {
        pC->lower();
        lowerMainDisplay();
        return true;
    }
    if (pL) {
        pL->lower();
        lowerMainDisplay();
        return true;
    }
    if (pM && !name.compare(QLatin1String("mapper"), Qt::CaseInsensitive)) {
        pM->lower();
        lowerMainDisplay();
        return true;
    }
    if (pS) {
        pS->lower();
        lowerMainDisplay();
        return true;
    }
    if (pN) {
        pN->lower();
        lowerMainDisplay();
        return true;
    }
    if (pT) {
        pT->lower();
        lowerMainDisplay();
        return true;
    }
    return false;
}

bool TMainConsole::showWindow(const QString& name)
{
    auto pC = mSubConsoleMap.value(name);
    auto pL = mLabelMap.value(name);
    if (pC) {
        pC->mUpperPane->updateScreenView();
        pC->mUpperPane->forceUpdate();
        pC->show();

        pC->mLowerPane->updateScreenView();
        pC->mLowerPane->forceUpdate();
        return true;
    }
    if (pL) {
        pL->show();
        return true;
    }
    return false;
}

bool TMainConsole::hideWindow(const QString& name)
{
    auto pC = mSubConsoleMap.value(name);
    auto pL = mLabelMap.value(name);
    if (pC) {
        pC->hide();
        return true;
    }
    if (pL) {
        pL->hide();
        return true;
    }
    return false;
}

void TMainConsole::setProfileName(const QString& newName)
{
    // mudlet::slot_tabMoved() finds the console for each tab by this
    setProperty("HostName", newName);
    TConsole::setProfileName(newName);

    for (const auto& pC : std::as_const(mSubConsoleMap)) {
        if (pC) {
            pC->setProfileName(newName);
        }
    }
}

void TMainConsole::refreshSubconsoles()
{
    for (const auto& pC : std::as_const(mSubConsoleMap)) {
        if (pC) {
            pC->refreshView();
        }
    }
}

std::pair<bool, QString> TMainConsole::setUserWindowTitle(const QString& name, const QString& text)
{
    if (name.isEmpty()) {
        return {false, qsl("a user window cannot have an empty string as its name")};
    }

    auto pC = mSubConsoleMap.value(name);
    if (!pC) {
        return {false, qsl("user window name '%1' not found").arg(name)};
    }

    // If it does not have an mType of UserWindow then it does not in a
    // floatable/dockable widget - so it can't have a titlebar...!
    if (pC->getType() != UserWindow) {
        return {false, qsl("\"%1\" is not a user window").arg(name)};
    }

    auto pD = mDockWidgetMap.value(name);
    if (Q_LIKELY(pD)) {
        if (text.isEmpty()) {
            // Reset to default text:
            pD->setWindowTitle(tr("User window - %1 - %2").arg(mpHost->getName(), name));
            return {true, QString()};
        }

        pD->setWindowTitle(text);
        return {true, QString()};
    }

    // This should be:
    Q_UNREACHABLE();
    // as it means that the TConsole is flagged as being a user window yet
    // it does not have a TDockWidget to hold it...
    return {false, qsl("internal error: TConsole \"%1\" is marked as a user window but does not have a TDockWidget to contain it").arg(name)};
}

bool TMainConsole::startIncomingText()
{
    mProcessingTimer.restart();
    return mAlertOnNewData;
}

void TMainConsole::alertNewData()
{
    QApplication::alert(window(), 0);
}

void TMainConsole::finishIncomingText(const bool carriesText)
{
    Q_ASSERT_X(mpLineEdit_networkLatency, "TMainConsole::finishIncomingText()", "mpLineEdit_networkLatency does not point to a valid QLineEdit");
    mLatencyProcessT = mProcessingTimer.elapsed() / 1000.0;
    if (!mpLatencyBoxPacer->isActive()) {
        mpLatencyBoxPacer->start();
    }
    if (!carriesText) {
        return;
    }
    // Modify the tab text if this is not the currently active host - this
    // method is only used on the "main" console so no need to filter depending
    // on TConsole types:

    emit signal_newDataAlert(mProfileName);
}

void TMainConsole::slot_refreshLatencyBox()
{
    if (!mpLineEdit_networkLatency) {
        return;
    }

    // Messages and echoes still pass through here with no connection, and would show timings with nothing to time; a
    // replay is timed as it plays
    if (mpHost->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState && !mpHost->mTelnet.isReplaying()) {
        mpLineEdit_networkLatency->setText(latencyReadoutDisconnected());
        return;
    }

    if (mpHost->mTelnet.networkLatencyKnown()) {
        /*:
        The first argument 'N' represents the 'N'etwork latency; the second 'S' the
        'S'ystem (processing) time
        */
        mpLineEdit_networkLatency->setText(tr("N:%1 S:%2").arg(mpHost->mTelnet.networkLatencyTime, 0, 'f', 3).arg(mLatencyProcessT, 0, 'f', 3));
    } else {
        /*:
        The argument 'S' represents the 'S'ystem (processing) time, in this situation
        the operating system has no round-trip time for the connection and the Game
        Server is not sending \"GoAhead\" signals, so we cannot deduce the network
        latency...
        */
        mpLineEdit_networkLatency->setText(tr("<no GA> S:%1").arg(mLatencyProcessT, 0, 'f', 3));
    }
}

void TMainConsole::finalize()
{
    if (mUpperPane) {
        mUpperPane->showNewLines();
    }
    if (mLowerPane) {
        mLowerPane->showNewLines();
    }
}

void TMainConsole::slot_reloadMap(QList<QString> profilesList, const QString& mapFileName)
{
    Host* pHost = getHost();
    if (!pHost) {
        return;
    }

    if (!profilesList.contains(mProfileName)) {
        qDebug() << "TMainConsole::slot_reloadMap(" << profilesList << ") request received but we:" << mProfileName << "are not mentioned - so we are ignoring it...!";
        return;
    }

    const QString infoMsg = tr("[ INFO ]  - Map reload request received from system...");
    pHost->postMessage(infoMsg);

    QString outcomeMsg;
    const QString copiedMap = MudletApp::getMudletPath(enums::profileMapPathFileName, mProfileName, mapFileName);
    // By name and then made the newest file, which is the one this profile opens next time, as an autosave here during the copy can be newer
    if (pHost->loadMapFile(copiedMap)) {
        QFile copiedMapFile(copiedMap);
        if (!copiedMapFile.open(QIODevice::ReadWrite | QIODevice::ExistingOnly) || !copiedMapFile.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime)) {
            // Then the next save writes it as the newest
            pHost->mpMap->setUnsavedKeepingRevisions(__func__);
        }
        outcomeMsg = tr("[  OK  ]  - ... System Map reload request completed.");
    } else {
        outcomeMsg = tr("[ WARN ]  - ... System Map reload request failed.");
    }

    pHost->postMessage(outcomeMsg);
}

bool TMainConsole::event(QEvent* event)
{
    const bool handled = TConsole::event(event);
    // A move to a screen of another scale resizes nothing in logical pixels, so no resize checks it
    if (event->type() == QEvent::DevicePixelRatioChange) {
        if (auto pHost = getHost()) {
            pHost->checkMainWindowClasses();
        }
    }
    return handled;
}

void TMainConsole::resizeEvent(QResizeEvent* event)
{
    auto pHost = getHost();
    if (!pHost) {
        return;
    }

    // Process the event like other TConsoles
    TConsole::resizeEvent(event);

    // MXP frames are positioned by hand against the space the borders leave, so
    // they have to be moved whenever the window or those borders change. The
    // zero width a tab switch gives the console it hides moves none of them,
    // but is still reported, as the main window size is then predicted from the
    // size the console comes back to.
    mpMxpFrameWidgets->scheduleSizeReport(event->size().width() != 0);

    // Update the record of the text area size for NAWS purposes:
    pHost->updateDisplayDimensions();
}

void TMainConsole::showPackageDownloadProgress(const QString& title, const QString& cancelText)
{
    auto pHost = getHost();
    if (!pHost) {
        qWarning() << "TMainConsole::showPackageDownloadProgress() WARNING - called with no host; ignoring the download-progress request.";
        return;
    }
    // A second server-triggered download can arrive mid-download (e.g. a
    // reconnect re-sends Client.GUI). QProgressDialog::close() emits canceled(),
    // so closing the superseded dialog while it is still wired to
    // slot_cancelPackageDownload() would abort the download this new dialog is
    // about to track; detach that connection before closing. Only that one: a
    // wildcard disconnect() also severs Qt's style sheet cache-eviction hook, and
    // the next setAppStyleSheet() walks the freed dialog.
    if (mpPackageDownloadProgressDialog) {
        disconnect(mpPackageDownloadProgressDialog, &QProgressDialog::canceled, &pHost->mTelnet, &cTelnet::slot_cancelPackageDownload);
        mpPackageDownloadProgressDialog->close();
    }
    // placeholder range; reset by the first download-progress update
    mpPackageDownloadProgressDialog = new QProgressDialog(title, cancelText, 0, 4000000, this);
    connect(mpPackageDownloadProgressDialog, &QProgressDialog::canceled, &pHost->mTelnet, &cTelnet::slot_cancelPackageDownload);
    mpPackageDownloadProgressDialog->setAttribute(Qt::WA_DeleteOnClose);
    mpPackageDownloadProgressDialog->show();
}

void TMainConsole::updatePackageDownloadProgress(qint64 got, qint64 total)
{
    if (mpPackageDownloadProgressDialog) {
        // total is -1 for chunked HTTP responses of unknown length; a (0, 0)
        // range turns the dialog into a busy indicator
        mpPackageDownloadProgressDialog->setRange(0, total > 0 ? static_cast<int>(total) : 0);
        mpPackageDownloadProgressDialog->setValue(static_cast<int>(got));
    }
}

void TMainConsole::closePackageDownloadProgress()
{
    if (mpPackageDownloadProgressDialog) {
        mpPackageDownloadProgressDialog->close();
    }
}

void TMainConsole::createMapProgressDialog(const QString& title, const QString& label, const QString& cancelButtonText, int minimum, int maximum)
{
    if (mpMapProgressDialog) {
        mpMapProgressDialog->hide();
        mpMapProgressDialog->deleteLater();
    }
    auto pHost = getHost();
    // If canceled() cannot be wired to the map, omit the cancel button rather
    // than show one that does nothing.
    const bool cancelWirable = pHost && !pHost->mpMap.isNull();
    // Deliberately not WA_DeleteOnClose: the JSON import keeps updating this
    // dialog from a processEvents loop, so it must outlive a mid-operation
    // dismissal; we delete it explicitly instead.
    mpMapProgressDialog = new QProgressDialog(label, cancelWirable ? cancelButtonText : QString(), minimum, maximum, this);
    mpMapProgressDialog->setWindowTitle(title);
    mpMapProgressDialog->setWindowIcon(QIcon(qsl(":/icons/mudlet_map_download.png")));
    mpMapProgressDialog->setAutoClose(false);
    mpMapProgressDialog->setAutoReset(false);
    // QProgressDialog still emits canceled() on Escape or window-close even with
    // no cancel button, so only connect it when the operation is cancelable;
    // otherwise a non-cancelable import could be aborted by a spurious cancel.
    if (cancelWirable && !cancelButtonText.isEmpty()) {
        connect(mpMapProgressDialog, &QProgressDialog::canceled, pHost->mpMap.data(), &TMap::slot_mapProgressDialogCancelled);
    }
}

void TMainConsole::showMapTransferProgress(const QString& title, const QString& label, const QString& cancelButtonText)
{
    createMapProgressDialog(title, label, cancelButtonText, 0, 0);
    mpMapProgressDialog->setMinimumWidth(300);
    mpMapProgressDialog->setMinimumDuration(0);
    mpMapProgressDialog->show();
}

void TMainConsole::showMapJsonProgress(const QString& title, const QString& label, const QString& cancelButtonText, int maximum)
{
    createMapProgressDialog(title, label, cancelButtonText, 0, maximum);
    mpMapProgressDialog->setWindowModality(Qt::NonModal);
    mpMapProgressDialog->setMinimumWidth(500);
    mpMapProgressDialog->setMinimumDuration(1);
}

void TMainConsole::setMapProgressDialogLabel(const QString& text)
{
    if (mpMapProgressDialog) {
        mpMapProgressDialog->setLabelText(text);
    }
}

void TMainConsole::setMapProgressDialogRange(int minimum, int maximum)
{
    if (mpMapProgressDialog) {
        mpMapProgressDialog->setRange(minimum, maximum);
    }
}

void TMainConsole::setMapProgressDialogValue(int value)
{
    if (mpMapProgressDialog) {
        mpMapProgressDialog->setValue(value);
    }
}

void TMainConsole::disableMapProgressDialogCancel()
{
    if (mpMapProgressDialog) {
        // Taking the button away does not stop a window-close from emitting
        // canceled(), so drop the connection as well - by this point the
        // operation can no longer be stopped. Only ours goes, leaving
        // QProgressDialog's own canceled() -> cancel() wiring intact.
        if (auto pHost = getHost(); pHost && !pHost->mpMap.isNull()) {
            disconnect(mpMapProgressDialog, &QProgressDialog::canceled, pHost->mpMap.data(), &TMap::slot_mapProgressDialogCancelled);
        }
        mpMapProgressDialog->setCancelButton(nullptr);
    }
}

// Runs with the map operation on the stack; see TMap::mapOperationInProgress()
void TMainConsole::repaintMapProgressDialog()
{
    QCoreApplication::processEvents();
}

void TMainConsole::closeMapProgressDialog()
{
    if (mpMapProgressDialog) {
        // hide() rather than close() so we don't re-enter QProgressDialog's
        // closeEvent -> cancel() while a cancel is already being handled.
        mpMapProgressDialog->hide();
        mpMapProgressDialog->deleteLater();
        // deleteLater() leaves the QPointer set until the event loop gets to
        // run, which a synchronous JSON operation will not let it do, so forget
        // the dialog now and make any late writes to it no-ops.
        mpMapProgressDialog = nullptr;
    }
}

void TMainConsole::createMapperDock(const QString& title, const QString& objectName)
{
    mpDockableMapWidget = new QDockWidget(title);
    mpDockableMapWidget->setObjectName(objectName);
    // Arrange for TMap member values to be copied from the Host masters so they
    // are in place when the 2D mapper is created:
    mpHost->getPlayerRoomStyleDetails(mpHost->mpMap->mPlayerRoomStyle,
                                      mpHost->mpMap->mPlayerRoomOuterDiameterPercentage,
                                      mpHost->mpMap->mPlayerRoomInnerDiameterPercentage,
                                      mpHost->mpMap->mPlayerRoomOuterColor,
                                      mpHost->mpMap->mPlayerRoomInnerColor);
    mpHost->mpMap->setMapper(new dlgMapper(mpDockableMapWidget, mpHost, mpHost->mpMap.data()));
    mpHost->mpMap->mapper()->setStyleSheet(mpHost->mProfileStyleSheet);
    mpDockableMapWidget->setWidget(mpHost->mpMap->mapper());
    mudlet::self()->growDockToSizeHintWhenShown(mpDockableMapWidget);
}

QDockWidget* TMainConsole::mapWidget() const
{
    if (!mpDockableMapWidget || mpDockableMapWidget->isHidden()) {
        return nullptr;
    }

    return mpDockableMapWidget;
}

bool TMainConsole::mapWidgetCreated() const
{
    return !mpDockableMapWidget.isNull();
}

bool TMainConsole::setMapWidgetTitle(const QString& title)
{
    auto pM = mapWidget();
    if (!pM) {
        return false;
    }

    pM->setWindowTitle(title);
    return true;
}

std::optional<QString> TMainConsole::mapWidgetTitle() const
{
    auto pM = mapWidget();
    if (!pM) {
        return {};
    }

    return {pM->windowTitle()};
}

// pos()/size() rather than geometry(), as in reportGeometry(): they are what
// move()/resize() were given, while a floating dock's geometry() reports the
// client area instead.
std::optional<QRect> TMainConsole::mapWidgetGeometry() const
{
    auto pM = mapWidget();
    if (!pM) {
        return {};
    }

    return {QRect(pM->pos(), pM->size())};
}

bool TMainConsole::hideMapWidget()
{
    auto pM = mapWidget();
    if (!pM) {
        return false;
    }

    pM->hide();
    return true;
}

void TMainConsole::showNewMapperDock()
{
    dockMapWidget(Qt::RightDockWidgetArea);

    // XXX: should this be called multiple times?
    mudlet::self()->loadWindowLayout();

    // loadWindowLayout() may have restored a previous hidden state, but a
    // mapper that has just been made is always shown.
    mpHost->mpMap->mapper()->show();
    mpDockableMapWidget->show();
    mpHost->mpMap->mapper()->updateEmptyStateOverlay();
}

void TMainConsole::showLoadedMap()
{
    auto* mapper = mpHost->mpMap->mapper();
    if (!mapper) {
        return;
    }

    mapper->mp2dMap->init();
    mapper->updateAreaComboBox();
    mapper->resetAreaComboBoxToPlayerRoomArea();
    mapper->show();
}

void TMainConsole::showMapAfterFailedLoad()
{
    auto* mapper = mpHost->mpMap->mapper();
    if (!mapper) {
        return;
    }

    mapper->mp2dMap->init();
    mapper->updateAreaComboBox();
    mapper->show();
}

void TMainConsole::showMapAtPlayerArea()
{
    auto* mapper = mpHost->mpMap->mapper();
    if (!mapper) {
        return;
    }

    mapper->updateAreaComboBox();
    mapper->resetAreaComboBoxToPlayerRoomArea();
    mapper->show();
}

bool TMainConsole::mapperShown() const
{
    auto* mapper = mpHost->mpMap->mapper();
    if (!mapper) {
        return false;
    }
    if (mapper->isFloatAndDockable()) {
        // The dock rather than the mapper, so that a dock closed by its own
        // button counts as not shown.
        return mapper->parentWidget()->isVisible();
    }
    // Geyser.Mapper hides an embedded mapper by giving it no size
    return mapper->isVisible() && !mapper->size().isEmpty();
}

void TMainConsole::setMapperShown(const bool shown)
{
    auto* mapper = mpHost->mpMap->mapper();
    if (!mapper) {
        return;
    }
    if (!mapper->isFloatAndDockable()) {
        mapper->setVisible(shown);
        return;
    }

    // Hiding the mapper inside the dock rather than the dock would shrink the
    // mapper to a minimal size, as for a TConsole in TDockWidget::setVisible().
    if (shown) {
        mapper->show();
        mapper->parentWidget()->setVisible(true);
    } else {
        mapper->parentWidget()->setVisible(false);
    }
}

void TMainConsole::setMapperPanelVisible(const bool visible)
{
    if (auto* mapper = mpHost->mpMap->mapper()) {
        mapper->slot_setMapperPanelVisible(visible);
    }
}

void TMainConsole::setMapLargeAreaExitArrows(const bool enabled)
{
    auto* mapper = mpHost->mpMap->mapper();
    if (!mapper || !mapper->mp2dMap) {
        return;
    }

    mapper->mp2dMap->mLargeAreaExitArrows = enabled;
    mapper->mp2dMap->update();
}

void TMainConsole::requestMapRepaint()
{
    auto* mapper = mpHost->mpMap->mapper();
    if (mapper && mapper->mp2dMap) {
        mapper->mp2dMap->update();
    }
#if defined(INCLUDE_3DMAPPER)
    if (mpHost->mpMap->mpM) {
        mpHost->mpMap->mpM->update();
    }
#endif
}

void TMainConsole::requestRepaintAfterCommand()
{
    auto* mapper = mpHost->mpMap->mapper();
#if defined(INCLUDE_3DMAPPER)
    // With a 3D mapper this repaint is superfluous and causes problems on macOS
    if (!mapper || !mapper->glWidget) {
#else
    if (!mapper) {
#endif
        requestRepaint();
    }
}

bool TMainConsole::requestClose()
{
    return close();
}

void TMainConsole::requestRepaint()
{
    update();
}

QFont TMainConsole::displayFont() const
{
    return font();
}

void TMainConsole::applyBorders()
{
    // A console put away by a tab switch is zero pixels wide, so the resize
    // event below tells it nothing about the room its new borders leave, and
    // scripts are told about the size it comes back to instead
    syncHiddenScreenDimensions();
    const QSize s = size();
    QResizeEvent event(s, s);
    QCoreApplication::sendEvent(this, &event);
    const QSize reported = isHidden() && parentWidget() ? sizeComingBackTo() : s;
    raiseMudletSysWindowResizeEvent(reported.width(), reported.height());
}

// createMapper() records the embedded mapper here and puts it in the main frame
// or a user window, so a profile that has one is never the docked mapper case.
void TMainConsole::restoreOwnMapper()
{
    if (mpMapper) {
        mpHost->mpMap->setMapper(mpMapper);
    } else if (auto* hostMapper = dockedMapper()) {
        mpHost->mpMap->setMapper(hostMapper);
    }
#if defined(DEBUG_WINDOW_HANDLING)
    qDebug() << "TMainConsole::restoreOwnMapper:" << mpHost->getName() << "- map is now drawn by" << mpHost->mpMap->mapper();
#endif
}

// Not while its script has it hidden at no size, as Geyser.Mapper hides one, since showing that shows nothing
bool TMainConsole::mapButtonTogglesEmbeddedMapper() const
{
    return mpMapper && !mpMapper->size().isEmpty();
}

dlgMapper* TMainConsole::dockedMapper() const
{
    if (!mpDockableMapWidget) {
        return nullptr;
    }

    return qobject_cast<dlgMapper*>(mpDockableMapWidget->widget());
}

void TMainConsole::dockMapWidget(Qt::DockWidgetArea area)
{
    mudlet::self()->addDockWidget(area, mpDockableMapWidget);
}

void TMainConsole::redockMapWidget(Qt::DockWidgetArea area)
{
    const bool moving = mpDockableMapWidget->isFloating() || mudlet::self()->dockWidgetArea(mpDockableMapWidget) != area;
    mpDockableMapWidget->setFloating(false);
    dockMapWidget(area);
    if (moving) {
        mudlet::self()->growDockToSizeHint(mpDockableMapWidget, false);
    }
}

std::pair<bool, QString> TMainConsole::placeMapWidget(const QString& area, int x, int y, int width, int height)
{
    auto pM = mpDockableMapWidget;
    if (!pM) {
        return {false, qsl("cannot create map widget. Do you already use an embedded mapper?")};
    }

    pM->show();
    if (area.isEmpty()) {
        return {true, QString()};
    }

    if (area == QLatin1String("f") || area == QLatin1String("floating")) {
        if (!pM->isFloating()) {
            // Change of position or size is only possible when floating
            pM->setFloating(true);
        }
        if ((x != -1) && (y != -1)) {
            pM->move(x, y);
        }
        if ((width != -1) && (height != -1)) {
            pM->resize(width, height);
        }
        return {true, QString()};
    }

    if (area == QLatin1String("r") || area == QLatin1String("right")) {
        redockMapWidget(Qt::RightDockWidgetArea);
        return {true, QString()};
    }

    if (area == QLatin1String("l") || area == QLatin1String("left")) {
        redockMapWidget(Qt::LeftDockWidgetArea);
        return {true, QString()};
    }

    if (area == QLatin1String("t") || area == QLatin1String("top")) {
        redockMapWidget(Qt::TopDockWidgetArea);
        return {true, QString()};
    }

    if (area == QLatin1String("b") || area == QLatin1String("bottom")) {
        redockMapWidget(Qt::BottomDockWidgetArea);
        return {true, QString()};
    }

    return {false, qsl(R"(docking option "%1" not available. available docking options are "t" top, "b" bottom, "r" right, "l" left and "f" floating)").arg(area)};
}

void TMainConsole::showMapperScriptReminder()
{
    QUiLoader loader;
    QFile file(qsl(":/ui/lacking_mapper_script.ui"));
    if (!file.open(QFile::ReadOnly)) {
        qWarning() << "TMainConsole::showMapperScriptReminder() WARNING - failed to open lacking_mapper_script.ui for reading:" << file.errorString();
        return;
    }

    auto dialog = qobject_cast<QDialog*>(loader.load(&file, mudlet::self()));
    file.close();
    if (!dialog) {
        qWarning() << "TMainConsole::showMapperScriptReminder() WARNING - could not load the mapping-script reminder dialog.";
        return;
    }

    connect(dialog, &QDialog::accepted, mudlet::self(), &mudlet::slot_openMappingScriptsPage);

    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void TMainConsole::showUnpackingProgress(const QString& message, const QString& title)
{
    // deleteLater() not close(): the dialog is parentless with no WA_DeleteOnClose,
    // so closing it would leak it once we overwrite the pointer below.
    if (mpUnpackingDialog) {
        mpUnpackingDialog->deleteLater();
    }

    QUiLoader loader;
    QFile uiFile(qsl(":/ui/package_manager_unpack.ui"));
    if (!uiFile.open(QFile::ReadOnly)) {
        qWarning() << "TMainConsole::showUnpackingProgress() WARNING - failed to open package_manager_unpack.ui for reading:" << uiFile.errorString();
        return;
    }
    auto* pDialog = qobject_cast<QDialog*>(loader.load(&uiFile, nullptr));
    uiFile.close();
    if (!pDialog) {
        qWarning() << "TMainConsole::showUnpackingProgress() WARNING - could not load the unpacking progress dialog.";
        return;
    }
    mpUnpackingDialog = pDialog;

    // Trap: processEvents() below can deliver a re-entrant install (or its
    // matching hide) that replaces or clears mpUnpackingDialog and disposes of
    // this frame's dialog. Drive a local pointer, never the member, and bail if
    // our dialog is taken out from under us.
    QPointer<QDialog> dialog = pDialog;

    if (auto* pLabel = dialog->findChild<QLabel*>(qsl("label"))) {
        pLabel->setText(message);
    }
    dialog->hide(); // Must hide to change WindowModality
    dialog->setWindowTitle(title);
    dialog->setWindowModality(Qt::ApplicationModal);
    dialog->show();
    QCoreApplication::processEvents();
    if (!dialog) {
        return;
    }
    dialog->raise();
    dialog->repaint();                 // Force a redraw
    QCoreApplication::processEvents(); // Try to ensure we are on top of any other dialogs and freshly drawn
}

void TMainConsole::closeUnpackingProgress()
{
    if (mpUnpackingDialog) {
        mpUnpackingDialog->deleteLater();
        mpUnpackingDialog = nullptr;
    }
}

void TMainConsole::setupVideoOutput(TMediaPlayer* player, bool& setupSucceeded)
{
    setupSucceeded = false;

    if (!player || !player->mediaPlayer()) {
        return;
    }

    const QString target = player->mediaData().mediaKey();

    if (target.isEmpty()) {
        qWarning() << qsl("TMainConsole::setupVideoOutput() ERROR - 'key' not specified for video.");
        return;
    }

    QString widgetType = TMediaData::MediaWidgetLabel;
    QWidget* targetWidget = mLabelMap.value(target);

    if (!targetWidget) {
        targetWidget = subConsoleWidget(target);
        if (targetWidget) {
            widgetType = TMediaData::MediaWidgetWindow;
        }
    }

    if (!targetWidget) {
        qWarning() << qsl("TMainConsole::setupVideoOutput() ERROR - No matching widget for 'key' = %1 to present video.").arg(target);
        return;
    }

    TMediaData mediaData = player->mediaData();
    mediaData.setMediaWidget(widgetType);
    player->setMediaData(mediaData);

    QVideoWidget* myVideoWidget = nullptr;
    if (widgetType == TMediaData::MediaWidgetLabel) {
        myVideoWidget = qobject_cast<TLabel*>(targetWidget)->mpVideoWidget;
    } else if (widgetType == TMediaData::MediaWidgetWindow) {
        myVideoWidget = qobject_cast<TConsole*>(targetWidget)->mpVideoWidget;
    }

    if (!myVideoWidget) {
        myVideoWidget = new QVideoWidget();
        myVideoWidget->setParent(targetWidget);
        myVideoWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

        if (widgetType == TMediaData::MediaWidgetLabel) {
            QObject::connect(qobject_cast<TLabel*>(targetWidget), &TLabel::resized, myVideoWidget, [targetWidget, myVideoWidget]() {
                myVideoWidget->resize(targetWidget->size());
            });
        } else if (widgetType == TMediaData::MediaWidgetWindow) {
            QObject::connect(qobject_cast<TConsole*>(targetWidget), &TConsole::resized, myVideoWidget, [targetWidget, myVideoWidget]() {
                myVideoWidget->resize(targetWidget->size());
            });
        }
    }

    if (targetWidget->isHidden()) {
        targetWidget->show();
    }

    myVideoWidget->resize(targetWidget->size());
    player->mediaPlayer()->setVideoOutput(myVideoWidget);
    myVideoWidget->show();

    setupSucceeded = true;
}

void TMainConsole::hideVideoOutput(TMediaPlayer* player)
{
    if (!player || !player->mediaPlayer()) {
        return;
    }

    auto* videoOutput = qobject_cast<QVideoWidget*>(player->mediaPlayer()->videoOutput());

    if (!videoOutput) {
        return;
    }

    // Only a label is taken back: a request repeated while the video plays replaces the player's
    // record of which kind of widget the video went to
    auto* parent = qobject_cast<TLabel*>(videoOutput->parentWidget());

    if (parent && parent->isVisible()) {
        parent->hide();
    }
}

void TMainConsole::showStatistics()
{
    auto pHost = getHost();
    if (!pHost) {
        return;
    }

    const QString header = qsl("%1\n").arg(tr("+--------------------------------------------------------------+\n"
                                              "|                      system statistics                       |\n"
                                              "+--------------------------------------------------------------+",
                                              "Header for the system's statistics information displayed in the console, it is 64 'narrow' characters wide"));
    print(header, QColor(150, 120, 0), Qt::black);

    QStringList subjects;
    QStringList tables;
    if (pHost->mTelnet.isGMCPEnabled()) {
        //: Heading for the system's statistics information displayed in the console
        subjects << tr("GMCP events:");
        tables << QLatin1String("gmcp");
    }
    if (pHost->mTelnet.isATCPEnabled()) {
        //: Heading for the system's statistics information displayed in the console
        subjects << tr("ATCP events:");
        tables << QLatin1String("atcp");
    }
    if (pHost->mTelnet.isChannel102Enabled()) {
        //: Heading for the system's statistics information displayed in the console
        subjects << tr("Channel102 events:");
        tables << QLatin1String("channel102");
    }
    if (pHost->mTelnet.isMXPEnabled()) {
        //: Heading for the system's statistics information displayed in the console
        subjects << tr("MXP events:");
        tables << QLatin1String("mxp");
    }
    if (pHost->mTelnet.isMSSPEnabled()) {
        //: Heading for the system's statistics information displayed in the console
        subjects << tr("MSSP events:");
        tables << QLatin1String("mssp");
    }
    if (pHost->mTelnet.isMSDPEnabled()) {
        // This might be a nil rather than an empty table if not present:
        //: Heading for the system's statistics information displayed in the console
        subjects << tr("MSDP events:");
        tables << QLatin1String("msdp");
    }

    Q_ASSERT_X(subjects.count() == tables.count(), "TMainConsole::showStatistics()", "mismatch in titles and built-in tables to show");
    for (int i = 0, total = subjects.count(); i < total; ++i) {
        mpHost->mLuaInterpreter.compileAndExecuteScript(
                qsl("setFgColor(190,150,0); setUnderline(true); echo([[\n\n%1\n]]);setUnderline(false);setFgColor(150,120,0);display( %2 );").arg(subjects.at(i), tables.at(i)));
    }

    const QString itemScript = "setFgColor(190,150,0); setUnderline(true); echo([[\n\n%1\n]]); setBold(false);setUnderline(false);setFgColor(150,120,0)";

    //: Heading for the system's statistics information displayed in the console
    mpHost->mLuaInterpreter.compileAndExecuteScript(itemScript.arg(tr("Telnet Options:")));
    print(pHost->mTelnet.assembleTelnetOptionsReport(), QColor(150, 120, 0), Qt::black);

    //: Heading for the system's statistics information displayed in the console
    mpHost->mLuaInterpreter.compileAndExecuteScript(itemScript.arg(tr("Trigger Report:")));
    QString itemMsg = std::get<0>(mpHost->getTriggerUnit()->assembleReport());
    print(itemMsg, QColor(150, 120, 0), Qt::black);

    //: Heading for the system's statistics information displayed in the console, about matching triggers on several threads during a flood of text
    mpHost->mLuaInterpreter.compileAndExecuteScript(itemScript.arg(tr("Trigger Match Pool:")));
    print(assembleTriggerMatchPoolReport(), QColor(150, 120, 0), Qt::black);

    //: Heading for the system's statistics information displayed in the console
    mpHost->mLuaInterpreter.compileAndExecuteScript(itemScript.arg(tr("Timer Report:")));
    itemMsg = std::get<0>(mpHost->getTimerUnit()->assembleReport());
    print(itemMsg, QColor(150, 120, 0), Qt::black);

    //: Heading for the system's statistics information displayed in the console
    mpHost->mLuaInterpreter.compileAndExecuteScript(itemScript.arg(tr("Alias Report:")));
    itemMsg = std::get<0>(mpHost->getAliasUnit()->assembleReport());
    print(itemMsg, QColor(150, 120, 0), Qt::black);

    //: Heading for the system's statistics information displayed in the console
    mpHost->mLuaInterpreter.compileAndExecuteScript(itemScript.arg(tr("Keybinding Report:")));
    itemMsg = std::get<0>(mpHost->getKeyUnit()->assembleReport());
    print(itemMsg, QColor(150, 120, 0), Qt::black);

    //: Heading for the system's statistics information displayed in the console
    mpHost->mLuaInterpreter.compileAndExecuteScript(itemScript.arg(tr("Script Report:")));
    itemMsg = std::get<0>(mpHost->getScriptUnit()->assembleReport());
    print(itemMsg, QColor(150, 120, 0), Qt::black);

    //: Heading for the system's statistics information displayed in the console
    mpHost->mLuaInterpreter.compileAndExecuteScript(itemScript.arg(tr("Gif Report:")));
    itemMsg = std::get<0>(mpHost->getGifTracker()->assembleReport());
    print(itemMsg, QColor(150, 120, 0), Qt::black);

    // Footer for the system's statistics information displayed in the console, it should be 64 'narrow' characters wide
    const QString footer = qsl("\n+--------------------------------------------------------------+\n");
    mpHost->mainConsoleView()->print(footer, QColor(150, 120, 0), Qt::black);

    mpHost->mLuaInterpreter.compileAndExecuteScript(QLatin1String("resetFormat();"));

    mpHost->mainConsoleView()->raise();
}

QString TMainConsole::assembleTriggerMatchPoolReport() const
{
    const TriggerMatchPool& pool = TriggerMatchPool::instance();
    if (pool.workerCount() == 0) {
        //: Shown in the statistics report when matching triggers on several threads is switched off
        return tr("off - switch it on under Preferences, Advanced, Performance to find out whether it speeds up this profile during floods of text.\n");
    }
    const TriggerMatchPool::Report& report = pool.report();
    const auto microseconds = [](const qint64 nanoseconds) {
        return QString::number(static_cast<double>(nanoseconds) / 1000.0, 'f', 1);
    };
    QString text;
    //: Statistics report line; %n is the number of threads matching triggers, the main thread included
    text += tr("on, with %n thread(s); the figures below cover every profile since it was last switched on or changed\n", nullptr, pool.workerCount());
    //: Statistics report line; %1 is a number of lines of game text, %2 an average time in microseconds
    text += tr("lines it matched: %1, taking %2 µs each on average\n").arg(QString::number(report.pooledLines), microseconds(report.averagePooledNanoseconds()));
    //: Statistics report line; %1 is a number of lines of game text, %2 an average time in microseconds
    text += tr("lines like those matched without it, for comparison: %1, taking %2 µs each on average\n").arg(QString::number(report.sampledLines), microseconds(report.averageSampledNanoseconds()));
    switch (report.verdict()) {
    case TriggerMatchPool::Report::Verdict::NotEnoughData:
        //: Statistics report line; %1 is the number of comparison lines needed. Lines are only compared during a flood of game text that triggers with regular expressions have to search
        text += tr("verdict: not enough data yet - it needs %1 comparison lines, which come from floods of text that many regex triggers search\n")
                        .arg(TriggerMatchPool::Report::scmSampledLinesForVerdict);
        break;
    case TriggerMatchPool::Report::Verdict::WorthIt:
        //: Statistics report line; %1 is a time in milliseconds
        text += tr("verdict: worth it on this workload so far, saving about %1 ms\n").arg(QString::number(report.savedNanoseconds() / 1000000));
        break;
    case TriggerMatchPool::Report::Verdict::AboutEven:
        //: Statistics report line
        text += tr("verdict: about even on this workload so far - it is no faster, and uses more CPU\n");
        break;
    case TriggerMatchPool::Report::Verdict::NotWorthIt:
        //: Statistics report line; %1 is a time in milliseconds
        text += tr("verdict: not worth it on this workload so far, costing about %1 ms - consider switching it off\n").arg(QString::number(-report.savedNanoseconds() / 1000000));
        break;
    }
    return text;
}

void TMainConsole::closeEvent(QCloseEvent* event)
{
    // Guard against duplicate close events during widget destruction.
    // The first close comes from explicit close(), the second can come
    // from Qt during widget deletion. Processing the event twice can
    // cause crashes in TBuffer destruction.
    if (mEnableClose) {
        event->accept();
        return;
    }

    qDebug().nospace().noquote() << "TMainConsole::closeEvent(...) INFO - received by \"" << mpHost->getName() << "\".";
    // The sysExitEvent handlers, the save question and the save wait all run the
    // event loop; a close or reset of this profile reached from a script meanwhile
    // would delete this console, or the Lua state, under this call.
    mpHost->getLuaInterpreter()->enterNestedEventLoop();
    const auto nestedLoopGuard = qScopeGuard([pHost = QPointer<Host>(mpHost)]() {
        if (pHost) {
            pHost->getLuaInterpreter()->leaveNestedEventLoop();
        }
    });
    mpHost->pauseServerWrapFlush();
    const auto serverWrapFlushGuard = qScopeGuard([pHost = QPointer<Host>(mpHost), event]() {
        if (pHost && !event->isAccepted()) {
            pHost->resumeServerWrapFlush();
        }
    });
    TEvent conCloseEvent{};
    conCloseEvent.mArgumentList.append(qsl("sysExitEvent"));
    conCloseEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mpHost->raiseEvent(conCloseEvent);

    if (mpHost->mFORCE_SAVE_ON_EXIT || mpHost->isClosingForced()) {
        mudlet::self()->saveWindowLayout();
        if (!mpHost->saveForClose()) {
            qWarning() << "TMainConsole::closeEvent(...) WARNING - forced close save failed";
        }
        mEnableClose = true;
        event->accept();
        return;
    }

    if (!mEnableClose) {
    ASK_PROFILE:
        const int choice = QMessageBox::question(this, tr("Save profile?"), tr("Do you want to save the profile %1?").arg(mProfileName), QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
        if (choice == QMessageBox::Cancel) {
            event->ignore();
            return;
        }

        if (choice == QMessageBox::Yes) {
            mudlet::self()->saveWindowLayout();

            mpHost->modulesToWrite.clear();
            auto [ok, filename, error] = mpHost->saveProfile();

            if (!ok) {
                QMessageBox::critical(
                        this, tr("Could not save profile"), tr("Sorry, could not save your profile as \"%1\" - got the following error: \"%2\".").arg(filename, error), QMessageBox::Retry);
                goto ASK_PROFILE;
            }
            mudlet::self()->writeSettings();

            if (mpHost->mpMap && mpHost->mpMap->mpRoomDB) {
                // There is a map loaded - but it *could* have no rooms at all!
            ASK_MAP:
                if (!mpHost->saveMapFile(QString())) {
                    const int mapChoice = QMessageBox::warning(this,
                                                               tr("Could not save map"),
                                                               tr("Sorry, could not save the map. Would you like to retry or close without saving the map?"),
                                                               QMessageBox::Retry | QMessageBox::Ignore | QMessageBox::Cancel);
                    if (mapChoice == QMessageBox::Retry) {
                        goto ASK_MAP;
                    }
                    if (mapChoice == QMessageBox::Cancel) {
                        event->ignore();
                        return;
                    }
                    // QMessageBox::Ignore - continue without saving map
                }
            }

            mpHost->waitForProfileSave();
            mEnableClose = true;
            event->accept();
            return;
        }

        if (choice == QMessageBox::No) {
            mudlet::self()->saveWindowLayout();
            mEnableClose = true;
            event->accept();
            return;
        }

        if (!mudlet::self()->isGoingDown()) {
            QMessageBox::warning(this, "Aborting exit", "Session exit aborted on user request.");
            event->ignore();
            return;
        }

        mEnableClose = true;
        event->accept();
    }
}

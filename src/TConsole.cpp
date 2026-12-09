/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014-2024, 2026 by Stephen Lyons                        *
 *                                               - slysven@virginmedia.com *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2016 by Ian Adkins - ieadkins@gmail.com                 *
 *   Copyright (C) 2021 by Vadim Peretokin - vperetokin@gmail.com          *
 *   Copyright (C) 2022 by Thiago Jung Bauermann - bauermann@kolabnow.com  *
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


#include "TConsole.h"


#include "MudletApp.h"
#include "ctelnet.h"
#include "Host.h"
#include "HostManager.h"
#include "TCommandLine.h"
#include "TCaretNavigation.h"
#include "TConsoleAnnouncements.h"
#include "TDocumentPanes.h"
#include "TDocumentSections.h"
#include "TDocumentView.h"
#include "TDebug.h"
#include "TDockWidget.h"
#include "TEvent.h"
#include "THyperlinkVisibilityManager.h"
#include "TLabel.h"
#include "TMainConsole.h"
#include "TMap.h"
#include "TMxpFrameWidgets.h"
#include "TSplitter.h"
#include "TTextEdit.h"
#include "TTextSelection.h"
#include "dlgMapper.h"
#include "mudlet.h"
#include "uiDesign.h"

#include <QAccessibleInterface>
#include <QAccessibleWidget>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QFontInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QProxyStyle>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStyleOptionSlider>
#include <QTextBoundaryFinder>
#include <QToolTip>
#include <QToolButton>
#include <QVideoWidget>
#include <QWidgetAction>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace std::chrono_literals;

namespace {
// Between the text panes and the vertical scroll bar; predictions of pane width must subtract it.
constexpr int scrollBarSpacing = 1;

constexpr int footSeamHeight = 1;

// The find bar is sized to what it holds, so the field is held to a width there
constexpr int findBarSearchFieldMaximumWidth = 200;

// Windows 11 colours the handle for the app's colour scheme, not its surface: 45% black, invisible on a
// black console. A style, not a style sheet: a widget's own sheet outranks every rule, so it would drop
// setProfileStyleSheet() rules. Other styles draw the handle against their own groove, so it is visible
// already, and keep hover/pressed feedback this painting lacks.
class ConsoleScrollBarStyle : public QProxyStyle
{
public:
    static constexpr const char* csHandleColorProperty = "mudletScrollBarHandleColor";

    void drawComplexControl(const ComplexControl control, const QStyleOptionComplex* pOption, QPainter* pPainter, const QWidget* pWidget) const override
    {
        const auto* pSlider = qstyleoption_cast<const QStyleOptionSlider*>(pOption);
        const QColor handleColor = pWidget ? pWidget->property(csHandleColorProperty).value<QColor>() : QColor();
        if (control != CC_ScrollBar || !pSlider || !handleColor.isValid() || !baseIsWindows11()) {
            QProxyStyle::drawComplexControl(control, pOption, pPainter, pWidget);
            return;
        }

        // Mask the base style's handle (and its hover state): ours is alpha blended and would take its
        // colour rather than the console's.
        QStyleOptionSlider baseOption(*pSlider);
        baseOption.subControls &= ~SC_ScrollBarSlider;
        QProxyStyle::drawComplexControl(control, &baseOption, pPainter, pWidget);

        // QCommonStyle hands back a full-length handle when there is nothing to
        // scroll, which would paint a bar down the whole console.
        if (pSlider->minimum >= pSlider->maximum) {
            return;
        }

        const QRect handle = subControlRect(CC_ScrollBar, pOption, SC_ScrollBarSlider, pWidget);
        // Centres a 9 pixel handle in the 15 pixel bar the console pins.
        constexpr int inset = 3;
        constexpr int cornerRadius = 4;
        const QRectF handleRect = (pSlider->orientation == Qt::Vertical) ? QRectF(handle).adjusted(inset, 0, -inset, 0) : QRectF(handle).adjusted(0, inset, 0, -inset);

        // An ancestor's background image shows through the groove; a fill can match it, but not a fill
        // and an inverse outline both.
        const QColor outlineColor(255 - handleColor.red(), 255 - handleColor.green(), 255 - handleColor.blue(), handleColor.alpha());

        pPainter->save();
        pPainter->setRenderHint(QPainter::Antialiasing);
        pPainter->setPen(QPen(outlineColor, 1));
        pPainter->setBrush(handleColor);
        pPainter->drawRoundedRect(handleRect.adjusted(0.5, 0.5, -0.5, -0.5), cornerRadius, cornerRadius);
        pPainter->restore();
    }

private:
    // The base, not the application style, draws the bar: QProxyStyle makes it from the -style override or
    // the desktop's style, never the application's. Not windows10: its opaque handle on a light track has
    // the same contrast on any console.
    bool baseIsWindows11() const
    {
        const QStyle* pBase = baseStyle();
        return pBase && !pBase->objectName().compare(qsl("windows11"), Qt::CaseInsensitive);
    }
};

QStyle* consoleScrollBarStyle()
{
    static auto* pStyle = new ConsoleScrollBarStyle;
    return pStyle;
}

// None for the main console, which uses Host's so the trigger pipeline runs without a view
std::unique_ptr<TConsoleModel> ownConsoleModel(Host* pHost, const QString& name, const TConsole::ConsoleType type)
{
    if (type == TConsole::MainConsole) {
        return nullptr;
    }
    auto model = std::make_unique<TConsoleModel>(pHost);
    model->mConsoleName = name;
    model->mScriptAddressable = type.testAnyFlags(TConsole::UserWindow | TConsole::SubConsole | TConsole::Buffer);
    return model;
}

QPointer<TConsole> parentTConsole(QObject* start)
{
    QPointer<TConsole> result;
    auto ptr = start;
    if (!ptr) {
        // Handle pathalogical case:
        return result;
    }
    do {
        ptr = ptr->parent();
    } while (ptr && !ptr->inherits("TConsole"));
    // QObject::inherits(...) uses a const char* - so no need to wrap raw string literal!
    if (!ptr) {
        // Handle not found case:
        return result;
    }
    return qobject_cast<TConsole*>(ptr);
}

// Under an app style sheet QStyleSheetStyle pins a copy of each polished widget's palette onto it and
// restores that copy on unpolish, so a palette set while polished is undone by the next setAppStyleSheet()
void setPaletteWhileUnpolished(QWidget* pWidget, const QPalette& palette)
{
    QStyle* pStyle = pWidget->style();
    pStyle->unpolish(pWidget);
    pWidget->setPalette(palette);
    pStyle->polish(pWidget);
}

// The viewport paints the background, but a child of a polished widget does not inherit its palette,
// so the viewport is let go of its pinned copy while both are unpolished
void setCommandLinePalette(TCommandLine* pCommandLine, const QPalette& palette)
{
    QStyle* pStyle = pCommandLine->style();
    QWidget* pViewport = pCommandLine->viewport();
    pStyle->unpolish(pViewport);
    pStyle->unpolish(pCommandLine);
    pCommandLine->setPalette(palette);
    pViewport->setPalette(QPalette());
    pStyle->polish(pCommandLine);
    pStyle->polish(pViewport);
}
} // namespace

// A high-performance text widget with split screen ability for scrolling back
// Contains two TTextEdits, and is backed by a TBuffer
TConsole::TConsole(Host* pH, const QString& name, const ConsoleType type, QWidget* parent, std::unique_ptr<TConsoleModel> handedModel)
: QWidget(parent)
, mpHost(pH)
, mDisplayFontDetails(pH->fontsAntiAlias())
, mpOwnModel(handedModel ? std::move(handedModel) : ownConsoleModel(pH, name, type))
, mpModel(mpOwnModel ? mpOwnModel.get() : &pH->mainConsoleModel())
, buffer(mpModel->buffer)
, mpGlyphCache(std::make_unique<TGlyphCache>())
, emergencyStop(new QToolButton)
, mBgColor(mpModel->mBgColor)
, mFgColor(mpModel->mFgColor)
, mCommandBgColor(mpModel->mCommandBgColor)
, mCommandFgColor(mpModel->mCommandFgColor)
, mButtonState(mpModel->mButtonState)
, mConsoleName(mpModel->mConsoleName)
, mCurrentLine(mpModel->mCurrentLine)
, mEngineCursor(mpModel->mEngineCursor)
, mIndentCount(mpModel->mIndentCount)
, mHangingIndentCount(mpModel->mHangingIndentCount)
, mFormatCurrent(mpModel->mFormatCurrent)
, mpBaseVFrame(new QWidget(this))
, mpTopToolBar(new QWidget(mpBaseVFrame))
, mpBaseHFrame(new QWidget(mpBaseVFrame))
, mpLeftToolBar(new QWidget(mpBaseHFrame))
, mpMainFrame(new QWidget(mpBaseHFrame))
, mpRightToolBar(new QWidget(mpBaseHFrame))
, mpMainDisplay(new QWidget(mpMainFrame))
, mpScrollBar(new QScrollBar)
, mpHScrollBar(new QScrollBar(Qt::Horizontal))
, mTriggerEngineMode(mpModel->mTriggerEngineMode)
, mUserCursor(mpModel->mUserCursor)
, mWrapAt(mpModel->mWrapAt)
, P_begin(mpModel->P_begin)
, P_end(mpModel->P_end)
, mProfileName(mpModel->mProfileName)
, mIsPromptLine(mpModel->mIsPromptLine)
, mpBufferSearchBox(new QLineEdit)
, mpBufferSearchUp(new QToolButton)
, mpBufferSearchDown(new QToolButton)
, mCurrentSearchResult(mpModel->mCurrentSearchResult)
, mScrollBarEnabled(mpModel->mScrollBarEnabled)
, mControlCharacter(pH->getControlCharacterMode())
, mType(type)
, mScrollingEnabled(mpModel->mScrollingEnabled)
, mBorderColor(mpModel->mBorderColor)
{
    // The model is built without a view (Host creates the main console's one
    // before any widget exists), so this view subscribes to it now.
    // Only these two can overflow, and the buffer emits for every line it
    // appends, so the others stay unconnected and pay no dispatch for it:
    if (mType & (UserWindow | SubConsole)) {
        connect(&mpModel->mNotifier, &TConsoleModelNotifier::linesAppended, this, &TConsole::handleLinesOverflowEvent);
    }
    connect(&mpModel->mNotifier, &TConsoleModelNotifier::linkCharactersChanged, this, &TConsole::repaintPanes);
    connect(&mpModel->mNotifier, &TConsoleModelNotifier::linesChanged, this, &TConsole::markLinesDirty);
    connect(&mpModel->mNotifier, &TConsoleModelNotifier::markdownTaskChanged, this, &TConsole::announceTaskChange);
    connect(&mpModel->mNotifier, &TConsoleModelNotifier::newLinesWritten, this, &TConsole::showNewLines);
    connect(&mpModel->mNotifier, &TConsoleModelNotifier::timeStampsToggled, this, &TConsole::applyTimeStamps);
    connect(&mpModel->mNotifier, &TConsoleModelNotifier::bufferCleared, this, &TConsole::bufferCleared);
    connect(&mpModel->mNotifier, &TConsoleModelNotifier::spoilerRevealed, this, qOverload<>(&QWidget::update));

    // Every console, not just the main one: the manager is per model, and only
    // the main console's buffer is translated today but nothing here relies on
    // that.
    connect(&model().mHyperlinkVisibilityManager, &THyperlinkVisibilityManager::visibilityChanged, this, &TConsole::slot_hyperlinkVisibilityChanged);

    auto quitShortcut = new QShortcut(this);
    quitShortcut->setKey(Qt::CTRL | Qt::Key_W);
    quitShortcut->setContext(Qt::WidgetShortcut);

    if (mType == CentralDebugConsole) {
        // Probably will not show up as this is used inside a QMainWindow widget
        // which has its own title and icon set.
        setWindowTitle(tr("Debug Console"));
        mWrapAt = 50;
        mpModel->mShowTimeStamps = true;
    } else if (mType == MainConsole) {
        mBorders = mpHost->borders();
        mpHiddenSyncTimer = new QTimer(this);
        mpHiddenSyncTimer->setObjectName(qsl("hiddenSyncTimer"));
        mpHiddenSyncTimer->setSingleShot(true);
        mpHiddenSyncTimer->setInterval(100ms);
        connect(mpHiddenSyncTimer, &QTimer::timeout, this, &TConsole::syncHiddenScreenDimensions);
        mCommandBgColor = mpHost->mCommandBgColor;
        mCommandFgColor = mpHost->mCommandFgColor;
    } else if (mType == Buffer) {
        // Only a starting point: setWindowWrap() and friends keep a buffer's
        // own settings nowhere else, so nothing may copy the profile's over them later
        setWrapAt(mpHost->mWrapAt);
        setIndentCount(mpHost->mWrapIndentCount);
        setHangingIndentCount(mpHost->mWrapHangingIndentCount);
    }

    QWidget::setFont(mDisplayFontDetails.makeFont());

    setContentsMargins(0, 0, 0, 0);
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_OpaquePaintEvent, (mType == MainConsole || mType == CentralDebugConsole));

    const QSizePolicy sizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    const QSizePolicy sizePolicy3(QSizePolicy::Expanding, QSizePolicy::Expanding);
    const QSizePolicy sizePolicy2(QSizePolicy::Expanding, QSizePolicy::Fixed);
    const QSizePolicy sizePolicy4(QSizePolicy::Fixed, QSizePolicy::Expanding);
    const QSizePolicy sizePolicy5(QSizePolicy::Fixed, QSizePolicy::Fixed);

    mpMainFrame->setContentsMargins(0, 0, 0, 0);

    // the central debug console is a top-level window with no main console
    // behind it, so it must paint its own background like the main console does
    if (mType == MainConsole || mType == CentralDebugConsole) {
        QPalette framePalette;
        framePalette.setColor(QPalette::Text, QColor(Qt::black));
        framePalette.setColor(QPalette::Highlight, QColor(55, 55, 255));
        framePalette.setColor(QPalette::Window, QColor(0, 0, 0, 255));
        mpMainFrame->setPalette(framePalette);
        mpMainFrame->setAutoFillBackground(true);
    } else {
        QPalette transparentBgPalette;
        transparentBgPalette.setColor(QPalette::Window, QColor(0, 0, 0, 0));
        setPalette(transparentBgPalette);
        mpMainFrame->setPalette(transparentBgPalette);
    }
    mpMainFrame->setObjectName(qsl("MainFrame"));

    auto centralLayout = new QVBoxLayout;
    setLayout(centralLayout);
    auto baseVFrameLayout = new QVBoxLayout;
    mpBaseVFrame->setLayout(baseVFrameLayout);
    baseVFrameLayout->setContentsMargins(0, 0, 0, 0);
    baseVFrameLayout->setSpacing(0);
    centralLayout->addWidget(mpBaseVFrame);
    auto baseHFrameLayout = new QHBoxLayout;
    mpBaseHFrame->setLayout(baseHFrameLayout);
    baseHFrameLayout->setContentsMargins(0, 0, 0, 0);
    baseHFrameLayout->setSpacing(0);
    layout()->setSpacing(0);
    layout()->setContentsMargins(0, 0, 0, 0);
    setContentsMargins(0, 0, 0, 0);

    auto topBarLayout = new QHBoxLayout;
    mpTopToolBar->setLayout(topBarLayout);
    mpTopToolBar->setSizePolicy(QSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed));
    mpTopToolBar->setContentsMargins(0, 0, 0, 0);
    mpTopToolBar->setAutoFillBackground(true);

    topBarLayout->setContentsMargins(0, 0, 0, 0);
    topBarLayout->setSpacing(0);
    auto leftBarLayout = new QVBoxLayout;
    mpLeftToolBar->setLayout(leftBarLayout);
    mpLeftToolBar->setSizePolicy(QSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding));
    mpLeftToolBar->setAutoFillBackground(true);
    leftBarLayout->setContentsMargins(0, 0, 0, 0);
    leftBarLayout->setSpacing(0);
    mpLeftToolBar->setContentsMargins(0, 0, 0, 0);
    auto rightBarLayout = new QVBoxLayout;
    mpRightToolBar->setLayout(rightBarLayout);
    mpRightToolBar->setSizePolicy(QSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding));
    mpRightToolBar->setAutoFillBackground(true);
    rightBarLayout->setContentsMargins(0, 0, 0, 0);
    rightBarLayout->setSpacing(0);
    mpRightToolBar->setContentsMargins(0, 0, 0, 0);
    mpBaseVFrame->setContentsMargins(0, 0, 0, 0);
    baseVFrameLayout->setSpacing(0);
    baseVFrameLayout->setContentsMargins(0, 0, 0, 0);
    mpTopToolBar->setContentsMargins(0, 0, 0, 0);
    baseVFrameLayout->addWidget(mpTopToolBar);
    baseVFrameLayout->addWidget(mpBaseHFrame);
    baseHFrameLayout->addWidget(mpLeftToolBar);
    auto mpCorePane = new QWidget(mpBaseHFrame);
    auto coreSpreadLayout = new QVBoxLayout;
    mpCorePane->setLayout(coreSpreadLayout);
    mpCorePane->setContentsMargins(0, 0, 0, 0);
    coreSpreadLayout->setContentsMargins(0, 0, 0, 0);
    coreSpreadLayout->setSpacing(0);
    coreSpreadLayout->addWidget(mpMainFrame);
    mpCorePane->setSizePolicy(sizePolicy);
    baseHFrameLayout->addWidget(mpCorePane);
    baseHFrameLayout->addWidget(mpRightToolBar);
    mpTopToolBar->setContentsMargins(0, 0, 0, 0);
    mpBaseHFrame->setAutoFillBackground(true);
    baseHFrameLayout->setSpacing(0);
    baseHFrameLayout->setContentsMargins(0, 0, 0, 0);
    setContentsMargins(0, 0, 0, 0);
    mpBaseHFrame->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    mpMainDisplay->move(mBorders.left(), mBorders.top());
    mpMainFrame->show();
    mpMainDisplay->show();
    mpMainFrame->setContentsMargins(0, 0, 0, 0);
    mpMainDisplay->setContentsMargins(0, 0, 0, 0);
    auto layout = new QVBoxLayout;
    mpMainDisplay->setObjectName(qsl("MainDisplay"));
    mpMainDisplay->setLayout(layout);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    if (mType == MainConsole) {
        // Sits behind mpMainDisplay within mpMainFrame, which always spans the
        // console's full pane regardless of mBorders - so this stays independent
        // of setBorderSizes() without needing its own resize/border logic.
        mpWindowBackground = new QWidget(mpMainFrame);
        mpWindowBackground->setObjectName(qsl("WindowBackground"));
        mpWindowBackground->setContentsMargins(0, 0, 0, 0);
        mpWindowBackground->move(0, 0);
        mpWindowBackground->resize(mpMainFrame->size());
        mpWindowBackground->lower();
        mpWindowBackground->show();
    }

    mpBaseVFrame->setSizePolicy(sizePolicy);
    mpBaseHFrame->setSizePolicy(sizePolicy);

    baseVFrameLayout->setContentsMargins(0, 0, 0, 0);
    baseHFrameLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setContentsMargins(0, 0, 0, 0);

    if (mType == MainConsole) {
        mpCommandLine = new TCommandLine(pH, qsl("main"), enums::MainCommandLine, this, mpMainDisplay);
        mpCommandLine->setContentsMargins(0, 0, 0, 0);
        mpCommandLine->setSizePolicy(sizePolicy);
        mpCommandLine->setFont(font());
        // Set before the profile's scripts run, so the default never replaces a placeholder one of them sets
        mpCommandLine->setPlaceholderText(Host::defaultCommandLinePlaceholder());
        // Setting the focusProxy cannot be done here because things have not
        // been completed enough at this point - it has been defered to a
        // zero-timer at the end of this constructor

        // Connect user input trigger (command submission only, not typing)
        connect(mpCommandLine, &TCommandLine::commandSubmitted, &model().mHyperlinkVisibilityManager, &THyperlinkVisibilityManager::onUserInput);

        // Unique because both ends outlive the widget making the connection -
        // Host's telnet and Host's model - so a second main console built
        // against a live Host would double-deliver every prompt and expire links
        // a prompt early.
        connect(&(pH->mTelnet), &cTelnet::signal_promptReceived, &model().mHyperlinkVisibilityManager, &THyperlinkVisibilityManager::onPromptReceived, Qt::UniqueConnection);
    }

    layer = new QWidget(mpMainDisplay);
    layer->setObjectName(qsl("layer"));
    layer->setStyleSheet("QWidget#layer{background-color: rgba(0,0,0,0)}");
    layer->setContentsMargins(0, 0, 0, 0);
    layer->setSizePolicy(sizePolicy);
    layer->setFocusPolicy(Qt::NoFocus);

    auto vLayoutLayer = new QVBoxLayout;
    auto layoutLayer = new QHBoxLayout;
    layer->setLayout(vLayoutLayer);
    layoutLayer->setContentsMargins(0, 0, 0, 0);
    layoutLayer->setSpacing(0);

    mpScrollBar->setFixedWidth(15);
    mpHScrollBar->setFixedHeight(15);
    mpScrollBar->setStyle(consoleScrollBarStyle());
    mpHScrollBar->setStyle(consoleScrollBarStyle());

    splitter = new TSplitter(Qt::Vertical, layer);
    splitter->setObjectName(qsl("splitter_%1_%2").arg(mProfileName, mConsoleName));
    splitter->setContentsMargins(0, 0, 0, 0);
    splitter->setSizePolicy(sizePolicy);
    splitter->setHandleWidth(3);
    splitter->setFocusPolicy(Qt::NoFocus);
    //QSplitter covers the background if not set to transparent and a new AppStyleSheet is set for example by DarkTheme
    auto styleSheet = qsl("QSplitter { background-color: rgba(0,0,0,0) }");
    splitter->setStyleSheet(styleSheet);

    mUpperPane = new TTextEdit(this, splitter, &buffer, mpHost, false);
    mUpperPane->setObjectName(qsl("upperPane_%1_%2").arg(mProfileName, mConsoleName));
    mUpperPane->setContentsMargins(0, 0, 0, 0);
    mUpperPane->setSizePolicy(sizePolicy3);
    mUpperPane->setAccessibleName(tr("main window"));
    mUpperPane->setFont(font());

    mLowerPane = new TTextEdit(this, splitter, &buffer, mpHost, true);
    mLowerPane->setObjectName(qsl("lowerPane_%1_%2").arg(mProfileName, mConsoleName));
    mLowerPane->setContentsMargins(0, 0, 0, 0);
    mLowerPane->setSizePolicy(sizePolicy3);
    mLowerPane->setFont(font());

    if (mType == MainConsole) {
        setFocusProxy(mpCommandLine);
        mUpperPane->setFocusProxy(mpCommandLine);
        mLowerPane->setFocusProxy(mpCommandLine);
    } else if (mType & (UserWindow | SubConsole)) {
        // These will need to be changed when the built in TCommandLine is
        // enabled or an additional one is added to them:
        setFocusProxy(mpHost->mainConsoleView()->mpCommandLine);
        mUpperPane->setFocusProxy(mpHost->mainConsoleView()->mpCommandLine);
        mLowerPane->setFocusProxy(mpHost->mainConsoleView()->mpCommandLine);
    }

    splitter->addWidget(mUpperPane);
    splitter->addWidget(mLowerPane);

    splitter->setCollapsible(1, false);
    splitter->setCollapsible(0, false);
    splitter->setStretchFactor(0, 6);
    splitter->setStretchFactor(1, 1);

    layoutLayer->addWidget(splitter);
    layoutLayer->addWidget(mpScrollBar);
    layoutLayer->setContentsMargins(0, 0, 0, 0);
    layoutLayer->setSpacing(scrollBarSpacing); // not closer, otherwise there could be performance problems when displaying

    vLayoutLayer->addLayout(layoutLayer);
    vLayoutLayer->addWidget(mpHScrollBar);
    vLayoutLayer->setContentsMargins(0, 0, 0, 0);
    vLayoutLayer->setSpacing(0);

    layerCommandLine = new QWidget; //( mpMainFrame );//layer );
    layerCommandLine->setContentsMargins(0, 0, 0, 0);
    layerCommandLine->setSizePolicy(sizePolicy);
    layerCommandLine->setFocusPolicy(Qt::NoFocus);

    layerCommandLine->setMaximumHeight(commandLineLayerHeight(31));
    layerCommandLine->setMinimumHeight(commandLineLayerHeight(31));
    layerCommandLine->setMinimumWidth(300);

    mpFootSeam = new QWidget;
    mpFootSeam->setObjectName(qsl("consoleFootSeam"));
    mpFootSeam->setFixedHeight(footSeamHeight);
    mpFootSeam->setAutoFillBackground(true);

    auto commandLineLayerLayout = new QVBoxLayout(layerCommandLine);
    commandLineLayerLayout->setContentsMargins(0, 0, 0, 0);
    commandLineLayerLayout->setSpacing(0);
    if (mType != MainConsole) {
        commandLineLayerLayout->addWidget(mpFootSeam);
    }
    layoutLayer2 = new QHBoxLayout;
    layoutLayer2->setContentsMargins(0, 0, 0, 0);
    layoutLayer2->setSpacing(0);
    commandLineLayerLayout->addLayout(layoutLayer2);

    mpButtonMainLayer = new QWidget;
    mpButtonMainLayer->setObjectName(qsl("mpButtonMainLayer"));
    mpButtonMainLayer->setSizePolicy(sizePolicy);
    mpButtonMainLayer->setContentsMargins(0, 0, 0, 0);
    auto layoutButtonMainLayer = new QVBoxLayout(mpButtonMainLayer);
    layoutButtonMainLayer->setObjectName(qsl("layoutButtonMainLayer"));
    layoutButtonMainLayer->setContentsMargins(0, 0, 0, 0);

    layoutButtonMainLayer->setSpacing(0);
    /*mpButtonMainLayer->setMinimumHeight(31);
           mpButtonMainLayer->setMaximumHeight(31);*/
    auto buttonLayer = new QWidget;
    buttonLayer->setObjectName(qsl("buttonLayer"));
    auto layoutButtonLayer = new QHBoxLayout(buttonLayer);
    layoutButtonLayer->setObjectName(qsl("layoutButtonLayer"));
    layoutButtonLayer->setContentsMargins(0, 0, 0, 0);
    layoutButtonLayer->setSpacing(0);

    auto buttonLayerSpacer = new QWidget(buttonLayer);
    buttonLayerSpacer->setSizePolicy(sizePolicy4);
    layoutButtonMainLayer->addWidget(buttonLayerSpacer);
    layoutButtonMainLayer->addWidget(buttonLayer);

    timeStampButton = new QToolButton;
    timeStampButton->setObjectName(qsl("consoleTimeStamps"));
    timeStampButton->setCheckable(true);
    timeStampButton->setSizePolicy(sizePolicy5);
    timeStampButton->setFocusPolicy(Qt::NoFocus);
    timeStampButton->setToolTip(utils::richText(tr("Toggle time stamps")));

    // Using the QAbstractButton::clicked rather than QAbstractButton::toggled
    // so that we can set the state of the button without getting the signal
    // being raised:
    connect(timeStampButton, &QAbstractButton::clicked, this, &TConsole::slot_toggleTimeStamps);
    if (mType == MainConsole) {
        timeStampButton->setChecked(mpModel->mShowTimeStamps);
    }

    replayButton = new QToolButton;
    replayButton->setObjectName(qsl("consoleReplay"));
    replayButton->setCheckable(true);
    replayButton->setSizePolicy(sizePolicy5);
    replayButton->setFocusPolicy(Qt::NoFocus);
    //: Button tooltip for the replay recording toggle button
    replayButton->setToolTip(utils::richText(tr("Start recording of replay")));
    connect(replayButton, &QAbstractButton::clicked, this, &TConsole::slot_toggleReplayRecording);
    // cTelnet commits and stops a recording when the connection ends, so the
    // button must not be left pressed as though one were still running:
    connect(&mpHost->mTelnet, &cTelnet::signal_disconnected, this, [this]() {
        replayButton->setChecked(false);
        //: Button tooltip for the replay recording toggle button
        replayButton->setToolTip(utils::richText(tr("Start recording of replay")));
    });

    logButton = new QToolButton;
    logButton->setObjectName(qsl("consoleLog"));
    logButton->setCheckable(true);
    logButton->setSizePolicy(sizePolicy5);
    logButton->setFocusPolicy(Qt::NoFocus);
    //: Button tooltip for the logging button
    logButton->setToolTip(utils::richText(tr("Start logging game output to log file.")));
    connect(logButton, &QAbstractButton::clicked, this, &TConsole::slot_toggleLogging);

    if (mType == MainConsole) {
        mpLineEdit_networkLatency = new QLineEdit(this);
        mpLineEdit_networkLatency->setObjectName(qsl("consoleLatency"));
        mpLineEdit_networkLatency->setReadOnly(true);
        mpLineEdit_networkLatency->setSizePolicy(sizePolicy4);
        mpLineEdit_networkLatency->setFocusPolicy(Qt::NoFocus);
        //: Tooltip for N and S network latency indicators
        mpLineEdit_networkLatency->setToolTip(utils::richText(tr("<i>N:</i> network latency in seconds (ping),<br>"
                                                                 "<i>S:</i> system processing time (triggers).")));
        mpLineEdit_networkLatency->setContentsMargins(0, 0, 0, 0);
        // From the left, so a shorter text keeps its distance to the stop button
        mpLineEdit_networkLatency->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        mpLineEdit_networkLatency->setFrame(false);
    }

    emergencyStop->setObjectName(qsl("consoleEmergencyStop"));
    emergencyStop->setSizePolicy(sizePolicy4);
    emergencyStop->setFocusPolicy(Qt::NoFocus);
    emergencyStop->setCheckable(true);
    emergencyStop->setToolTip(utils::richText(tr("Emergency stop! Stop all scripts")));

    connect(emergencyStop, &QAbstractButton::clicked, this, &TConsole::slot_stopAllItems);

    // In no menu or widget, so it carries no words: the switch below shows its own
    mpAction_searchCaseSensitive = new QAction(this);
    mpAction_searchCaseSensitive->setObjectName(qsl("mpAction_searchCaseSensitive"));
    mpAction_searchCaseSensitive->setCheckable(true);

    mpBufferSearchMatchCase = new QToolButton;
    mpBufferSearchMatchCase->setObjectName(qsl("consoleSearchMatchCase"));
    mpBufferSearchMatchCase->setCheckable(true);
    mpBufferSearchMatchCase->setFocusPolicy(Qt::NoFocus);
    // A child of the field, which would otherwise lend it the text cursor
    mpBufferSearchMatchCase->setCursor(Qt::ArrowCursor);
    //: Tooltip and accessible name of the Aa switch at the end of the search field under the main window, which makes the search tell capital letters from small ones
    const QString matchCase = tr("Match case");
    mpBufferSearchMatchCase->setToolTip(utils::richText(matchCase));
    mpBufferSearchMatchCase->setAccessibleName(matchCase);
    connect(mpBufferSearchMatchCase, &QAbstractButton::clicked, mpAction_searchCaseSensitive, &QAction::trigger);
    connect(mpAction_searchCaseSensitive, &QAction::toggled, mpBufferSearchMatchCase, &QAbstractButton::setChecked);
    auto* pAction_matchCase = new QWidgetAction(mpBufferSearchBox);
    pAction_matchCase->setDefaultWidget(mpBufferSearchMatchCase);
    mpBufferSearchBox->addAction(pAction_matchCase, QLineEdit::TrailingPosition);
    // Empty until applyFootStyle() inks it
    mpAction_searchGlyph = mpBufferSearchBox->addAction(QIcon(), QLineEdit::LeadingPosition);
    mpAction_searchGlyph->setObjectName(qsl("consoleSearchGlyph"));

    mpBufferSearchBox->setClearButtonEnabled(true);
    for (auto child : mpBufferSearchBox->children()) {
        auto* pAction_clear(qobject_cast<QAction*>(child));
        if (pAction_clear && pAction_clear->objectName() == QLatin1String("_q_qlineeditclearaction")) {
            connect(pAction_clear, &QAction::triggered, this, &TConsole::slot_clearSearchResults, Qt::QueuedConnection);
            mpAction_searchClear = pAction_clear;
            break;
        }
    }
    // The button QLineEdit made for the cross, the one widget beside the field the action is added to
    if (mpAction_searchClear) {
        for (QObject* pObject : mpAction_searchClear->associatedObjects()) {
            if (auto* pWidget = qobject_cast<QWidget*>(pObject); pWidget && pWidget != mpBufferSearchBox) {
                mpSearchClearCross = pWidget;
                break;
            }
        }
    }
    // Qt shows the cross from the start at no opacity and keeps its room until the field has held text once; the cross
    // follows its action's visibility, which fitSearchSideWidgets() keeps to text and, in the main console, to width
    connect(mpBufferSearchBox, &QLineEdit::textChanged, this, &TConsole::fitSearchSideWidgets);
    fitSearchSideWidgets();

    mpBufferSearchBox->setObjectName(qsl("consoleSearchField"));
    // The main console's is measured from its font in applyFootStyle()
    mpBufferSearchBox->setMinimumWidth(100);
    mpBufferSearchBox->setSizePolicy(sizePolicy);
    mpBufferSearchBox->setFont(font());
    mpBufferSearchBox->setFocusPolicy(Qt::ClickFocus);
    //: search bar placeholder text
    mpBufferSearchBox->setPlaceholderText(tr("Search"));
    QPalette commandLinePalette;
    commandLinePalette.setColor(QPalette::Text, mpHost->mCommandLineFgColor);
    commandLinePalette.setColor(QPalette::Highlight, QColor(0, 0, 192));
    commandLinePalette.setColor(QPalette::HighlightedText, QColor(Qt::white));
    commandLinePalette.setColor(QPalette::Base, mpHost->mCommandLineBgColor);
    commandLinePalette.setColor(QPalette::Window, mpHost->mCommandLineBgColor);
    mpBufferSearchBox->setToolTip(utils::richText(tr("Search buffer.")));
    connect(mpBufferSearchBox, &QLineEdit::returnPressed, this, &TConsole::slot_searchBufferUp);

    setSearchOptions(mSearchOptions);

    connect(mpAction_searchCaseSensitive, &QAction::triggered, this, &TConsole::slot_toggleSearchCaseSensitivity);

    mpBufferSearchUp->setObjectName(qsl("consoleSearchEarlier"));
    mpBufferSearchUp->setSizePolicy(sizePolicy5);
    mpBufferSearchUp->setToolTip(utils::richText(tr("Earlier search result.")));
    mpBufferSearchUp->setFocusPolicy(Qt::NoFocus);
    connect(mpBufferSearchUp, &QAbstractButton::clicked, this, &TConsole::slot_searchBufferUp);

    mpBufferSearchDown->setObjectName(qsl("consoleSearchLater"));
    mpBufferSearchDown->setSizePolicy(sizePolicy5);
    mpBufferSearchDown->setFocusPolicy(Qt::NoFocus);
    mpBufferSearchDown->setToolTip(utils::richText(tr("Later search result.")));
    connect(mpBufferSearchDown, &QAbstractButton::clicked, this, &TConsole::slot_searchBufferDown);

    if (mType == MainConsole) {
        setF3SearchEnabled(mpHost->getF3SearchEnabled());
    }

    if (mpCommandLine) {
        layoutLayer2->addWidget(mpCommandLine);
    }

    layoutLayer2->addWidget(mpButtonMainLayer);
    layoutLayer2->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(layer);
    layerCommandLine->setAutoFillBackground(true);

    if (mType == CentralDebugConsole) {
        createFindBar();
        auto* pShortcut_find = new QShortcut(QKeySequence::Find, this);
        pShortcut_find->setContext(Qt::WindowShortcut);
        connect(pShortcut_find, &QShortcut::activated, this, &TConsole::showSearchBar);
    }

    if (mType & (CentralDebugConsole | ErrorConsole)) {
        // No command line here to take the key and copy for the panes, as the main console's does
        mUpperPane->setFocusPolicy(Qt::ClickFocus);
        mLowerPane->setFocusPolicy(Qt::ClickFocus);
        auto* pShortcut_copy = new QShortcut(QKeySequence::Copy, this);
        pShortcut_copy->setContext(Qt::WidgetWithChildrenShortcut);
        connect(pShortcut_copy, &QShortcut::activated, this, [this]() {
            // Selecting in one pane leaves the other's selection behind, so the clicked one goes first
            TTextEdit* pPane = mLowerPane->hasFocus() ? mLowerPane : mUpperPane;
            if (pPane->mpSelection->mSelectedRegion.isEmpty()) {
                pPane = (pPane == mUpperPane) ? mLowerPane : mUpperPane;
            }
            pPane->slot_copySelectionToClipboard();
        });
    }

    if (mType == MainConsole) {
        // All console control buttons should only be on MainConsole
        // Its own container, so the field recipe reaches the search field and not the latency readout
        auto* pSearchGroup = new QWidget(buttonLayer);
        pSearchGroup->setObjectName(qsl("consoleSearchGroup"));
        auto* pSearchGroupLayout = new QHBoxLayout(pSearchGroup);
        pSearchGroupLayout->setContentsMargins(0, 0, 0, 0);
        pSearchGroupLayout->setSpacing(uiDesign::scmConsoleFootSpacing);
        mpFootSearchRow = pSearchGroupLayout;
        pSearchGroupLayout->addWidget(mpBufferSearchBox);
        // Ctrl+F leads here from a command line, so Escape leads back to it without reaching for the mouse. Also the
        // find bar's Escape, as a second shortcut for the key would leave both ambiguous and neither would fire.
        auto* pShortcut_leaveSearch = new QShortcut(QKeySequence(Qt::Key_Escape), mpBufferSearchBox);
        pShortcut_leaveSearch->setContext(Qt::WidgetShortcut);
        connect(pShortcut_leaveSearch, &QShortcut::activated, this, [this]() {
            if (findBarShown()) {
                hideSearchBar();
                return;
            }
            static_cast<TMainConsole*>(this)->focusActiveCommandLine();
        });
        pSearchGroupLayout->addWidget(mpBufferSearchUp);
        pSearchGroupLayout->addWidget(mpBufferSearchDown);
        layoutButtonLayer->setSpacing(uiDesign::scmConsoleFootSpacing);
        layoutButtonLayer->addWidget(pSearchGroup);
        auto* pHairline = new QWidget(buttonLayer);
        pHairline->setObjectName(qsl("consoleFootHairline"));
        // A plain QWidget paints no background from a sheet without it
        pHairline->setAttribute(Qt::WA_StyledBackground);
        pHairline->setFixedSize(uiDesign::scmInputBorderWidth, uiDesign::scmIconButtonGlyphSize);
        layoutButtonLayer->addWidget(pHairline, 0, Qt::AlignVCenter);
        layoutButtonLayer->addWidget(timeStampButton);
        layoutButtonLayer->addWidget(replayButton);
        layoutButtonLayer->addWidget(logButton);
        layoutButtonLayer->addWidget(emergencyStop);
        layoutButtonLayer->addWidget(mpLineEdit_networkLatency);

        commandSplitter = new QSplitter(Qt::Horizontal, this);
        commandSplitter->setObjectName(qsl("consoleFootSplitter"));
        commandSplitter->setFocusPolicy(Qt::NoFocus);
        connect(commandSplitter, &QSplitter::splitterMoved, this, &TConsole::slot_saveCommandSearchSettings);
        commandSplitter->addWidget(layerCommandLine);
        commandSplitter->addWidget(mpButtonMainLayer);
        commandSplitter->setStretchFactor(0, 3); // command line
        commandSplitter->setStretchFactor(1, 1); // search layer

        commandSplitter->setCollapsible(0, false); // command line cannot collapse
        commandSplitter->setCollapsible(1, false); // search layer cannot collapse

        mpFoot = new QWidget(this);
        mpFoot->setObjectName(qsl("consoleFoot"));
        auto footLayout = new QVBoxLayout(mpFoot);
        footLayout->setContentsMargins(0, 0, 0, 0);
        footLayout->setSpacing(0);
        footLayout->addWidget(mpFootSeam);
        footLayout->addWidget(commandSplitter);
        centralLayout->addWidget(mpFoot);
        restoreCommandSearchSettings();
    } else {
        centralLayout->addWidget(layerCommandLine);
    }

    QList<int> sizeList;
    sizeList << 6 << 2;
    splitter->setSizes(sizeList);
    // An unshown splitter resizes its panes with no Resize event, and a buffer is never shown.
    mUpperPane->reportGridSize();

    mUpperPane->show();
    mLowerPane->hide();

    connect(mpScrollBar, &QAbstractSlider::valueChanged, mUpperPane, &TTextEdit::slot_scrollBarMoved);
    connect(mpHScrollBar, &QAbstractSlider::valueChanged, mUpperPane, &TTextEdit::slot_hScrollBarMoved);

    mpHScrollBar->hide();

    if (mType == MainConsole) {
        mpDocument = new TDocumentPanes(this, splitter, mpScrollBar);
        connect(mpDocument, &TDocumentPanes::splitChanged, this, &TConsole::slot_adjustAccessibleNames);
        if (TDocumentPanes::wanted() || (mpHost && mpHost->pageLayoutWanted())) {
            setDocumentShown(true);
        }
    }

    //enable horizontal scrollbar in ErrorConsole
    if (mType == ErrorConsole) {
        mHScrollBarEnabled = true;
    }

    // a Buffer is never displayed and the three types below start with their
    // scroll bar hidden, so only the main and debug consoles begin with one
    mScrollBarEnabled = !(mType & (ErrorConsole | SubConsole | UserWindow | Buffer));

    if (mType & (ErrorConsole | SubConsole | UserWindow)) {
        mpScrollBar->hide();
        mLowerPane->hide();
        layerCommandLine->hide();
        mpMainFrame->move(0, 0);
        mpMainDisplay->move(0, 0);
    }

    if (mType & CentralDebugConsole) {
        layerCommandLine->hide();
    }

    mpBaseVFrame->setContentsMargins(0, 0, 0, 0);
    mpBaseHFrame->setContentsMargins(0, 0, 0, 0);
    mpBaseVFrame->layout()->setSpacing(0);
    mpBaseHFrame->layout()->setSpacing(0);

    buttonLayerSpacer->setMinimumHeight(0);
    buttonLayerSpacer->setMinimumWidth(100);
    // The one fill under the foot: applyFootStyle()'s sheet cuts the widgets under it off from this palette
    mpButtonMainLayer->setAutoFillBackground(true);
    mpButtonMainLayer->setPalette(commandLinePalette);

    changeColors();
    if (mType & (MainConsole | CentralDebugConsole)) {
        connect(mudlet::self(), &mudlet::signal_appearanceChanged, this, &TConsole::applyFootStyle);
        connect(mudlet::self(), &mudlet::signal_colouredIconsChanged, this, &TConsole::applyFootStyle);
        connect(mudlet::self(), &mudlet::signal_appStyleSheetChanged, this, &TConsole::applyFootStyle);
        uiDesign::restyleOnInputHeightChange({mType == MainConsole ? static_cast<QWidget*>(commandSplitter) : mpFindBar.data()}, this, [this]() {
            applyFootStyle();
        });
    }

    // error and debug consoles inherit font of the main console
    if (mType & (ErrorConsole | CentralDebugConsole)) {
        // They always use "Control Pictures" to show control characters:
        mControlCharacter = ControlCharacterMode::Picture;
        refreshView();
    } else {
        connect(mpHost, &Host::signal_controlCharacterHandlingChanged, this, &TConsole::slot_changeControlCharacterHandling);
    }

    if (mType & (MainConsole | UserWindow)) {
        setAcceptDrops(true);
        setMouseTracking(true);
    }

    if (mType & MainConsole) {
        setCompactInputLine(mpHost->getCompactInputLine());

        mpCommandLine->adjustHeight();
    }


    connect(mudlet::self(), &mudlet::signal_adjustAccessibleNames, this, &TConsole::slot_adjustAccessibleNames);
    slot_adjustAccessibleNames();
    // Need to delay doing this because it uses elements that may not have
    // been constructed yet:
    if (mType == MainConsole) {
        QTimer::singleShot(0ms, this, [this]() {
            setProxyForFocus(mpCommandLine);
        });
    }
}

TConsole::~TConsole()
{
    // TDebug holds its sink raw, and a closing profile emits debug lines from
    // inside teardown, so unhook before any of this console is gone.
    if (TDebug::sink() == this) {
        TDebug::setSink(nullptr);
    }

    // The main console's model, and its buffer, belong to Host and outlive this
    // view. ~QObject() would only drop these connections once it runs, leaving
    // the buffer notifying a half-destroyed widget for the whole of this
    // teardown, so drop them up front.
    disconnect(&mpModel->mNotifier, nullptr, this, nullptr);
    // Its views listen to the model too, and would rebuild against this half-destroyed console
    delete mpDocument;
    mpDocument = nullptr;

    // Backstop: TMainConsole deregisters sub-consoles it destroys, but one can also die with the
    // widget it was created into, e.g. a scroll box.
    if (mType & (SubConsole | UserWindow | Buffer)) {
        mpHost->windowRegistry().deregisterSubConsole(mConsoleName, mpModel);
        // Now, not in ~QObject: ~QWidget destroys our command line first, and its destroyed()
        // handler looks consoles up by name, which would reach this one half destroyed.
        if (auto pMainConsole = mpHost->mainConsoleView()) {
            pMainConsole->forgetSubConsole(this);
        }
    }

    // Only the main console's layout (and the debug console's find bar) adopts these, and a
    // parentless widget stays reachable through QApplication, so nothing would ever free them
    for (QWidget* pWidget : std::initializer_list<QWidget*>{mpBufferSearchBox, mpBufferSearchUp, mpBufferSearchDown, timeStampButton, replayButton, logButton, emergencyStop}) {
        if (pWidget && !pWidget->parent()) {
            delete pWidget;
        }
    }

#if defined(DEBUG_CODEPOINT_PROBLEMS)
    if (mType & ~CentralDebugConsole) {
        // Codepoint issues reporting is not enabled for the CDC:
        mUpperPane->reportCodepointErrors();
    }
#endif
}

Host* TConsole::getHost()
{
    return mpHost;
}

void TConsole::resizeConsole()
{
    const QSize size = QSize(width(), height());
    QResizeEvent event(size, size);
    QApplication::sendEvent(this, &event);
}


void TConsole::raiseMudletSysWindowResizeEvent(const int overallWidth, const int overallHeight)
{
    TEvent mudletEvent{};
    mudletEvent.mArgumentList.append(QLatin1String("sysWindowResizeEvent"));
    mudletEvent.mArgumentList.append(QString::number(overallWidth - mBorders.left() - mBorders.right()));
    mudletEvent.mArgumentList.append(QString::number(overallHeight - mBorders.top() - mBorders.bottom() - footHeight(false)));
    mudletEvent.mArgumentList.append(mConsoleName);
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mpHost->raiseEvent(mudletEvent);
    if (mType == MainConsole) {
        mpHost->checkMainWindowClasses();
    }
}

void TConsole::resizeEvent(QResizeEvent* event)
{
    if (mType & MainConsole) {
        mBorders = mpHost->borders();
    }
    int x = event->size().width();
    int y = event->size().height();

    if (mType == MainConsole && !x) {
        // When multi-view is NOT active but more than one profile is loaded
        // switching between tabs causes the deselected profile to resize its
        // main console to a width of zero - but that is not useful from a NAWS
        // or event handling system point of view - so abort doing anything
        // with the event:
        return;
    }

    // prevents the command line from being hidden
    if (layoutLayer2) {
        layoutLayer2->invalidate();
        layoutLayer2->activate();
    }

    if (mType & (MainConsole | SubConsole | UserWindow) && mpCommandLine && !mpCommandLine->isHidden()) {
        mpMainFrame->resize(x, y);
        mpBaseVFrame->resize(x, y);
        mpBaseHFrame->resize(x, y);
        x -= (mpLeftToolBar->width() + mpRightToolBar->width());
        y -= mpTopToolBar->height();
        layoutMainDisplay();
    } else {
        mpMainDisplay->move(mBorders.left(), mBorders.top());
        mpMainFrame->resize(x, y);
        // Sized before this frame's layout has run, while the bar still has Qt's 100x30 default
        // geometry, so use its size hint - exact, as its vertical policy is Fixed in a QVBoxLayout.
        if (!mpTopToolBar->isHidden()) {
            y -= mpTopToolBar->sizeHint().height();
        }
        mpMainDisplay->resize(x, y);
    }

    if (mpWindowBackground) {
        mpWindowBackground->resize(mpMainFrame->size());
        if (mWindowBgImageMode == 5) {
            updateWindowBackgroundCoverPixmap();
        }
    }

    if (mType & (CentralDebugConsole | ErrorConsole)) {
        layerCommandLine->hide();
    } else if (mType & ~(SubConsole | UserWindow)) {
        // does nothing for SubConsole or UserWindows
        layerCommandLine->move(0, mpBaseVFrame->height() - layerCommandLine->height());
    }

    // Sync Host dimensions on resize so wraps and NAWS reflect the current pane width.
    const QSize upperPane = (mType & MainConsole) && mUpperPane ? (documentShown() ? mpDocument->upper()->size() : mUpperPane->drawableSize()) : QSize();
    if (!upperPane.isEmpty()) {
        syncHostScreenDimensions(upperPane.width(), -1);

        // Background-tab consoles get no resize event, so this one's is their cue to predict the size they come back
        // to again. A detached profile has its own window.
        mudlet* const app = mudlet::self();
        if (app && !app->getDetachedWindows().contains(mpHost->getName())) {
            app->syncHiddenProfilesSoon();
        }
    }

    if (mType & (CentralDebugConsole | MainConsole)) {
        positionFindBar();
    }

    if (mType & CentralDebugConsole) {
        // Wrap to the window, not the initial 100 columns: debug messages are long. Only new messages are
        // affected, as with the filters. Deferred: the panes are not laid out yet and report the old size.
        QTimer::singleShot(0ms, this, [this]() {
            // A hidden console reports no width; don't clamp the wrap to something narrow that would stick:
            const int columns = mUpperPane->getColumnCount();
            if (columns <= 0) {
                return;
            }
            // getColumnCount() rounds up where the renderer truncates, and the
            // timestamp gutter is drawn outside the wrapped text, so both have
            // to come off or the tail of every full-width line is cut:
            const int gutter = showTimeStamps() ? TBuffer::smTimeStampFormat.size() : 0;
            setWrapAt(qMax(40, columns - gutter - 1));
        });
    }

    emit resized(event);
    QWidget::resizeEvent(event);

    if (mType & MainConsole) {
        // don't call event in lua if size didn't change
        const bool preventLuaEvent = (getMainWindowSize() == mOldSize);
        mOldSize = getMainWindowSize();
        // Laying out a hidden console, as above, resizes its command line with no event to report it
        mpHost->windowRegistry().setMainWindowSize(mOldSize);
        if (preventLuaEvent) {
            return;
        }
    }
    if (!(mType & (MainConsole | UserWindow))) {
        return;
    }
    // QMainWindow::restoreState() resizes windows part way through rearranging the docks, and a
    // handler that docks, floats, shows or hides one then leaves freed items in Qt's dock layout
    if (mudlet* const app = mudlet::self(); app && app->restoringLayout()) {
        // Dropped if the window has been resized since, as that resize reports the newer size
        app->callAfterLayoutRestore(this, [this, x, y, heldSize = event->size()]() {
            if (size() == heldSize) {
                raiseResizeEvents(x, y);
            }
        });
        return;
    }
    raiseResizeEvents(x, y);
}

void TConsole::raiseResizeEvents(const int overallWidth, const int overallHeight)
{
    mpHost->getLuaInterpreter()->call(qsl("handleWindowResizeEvent"), qsl("WindowResizeEvent"));

    if (mType & MainConsole) {
        raiseMudletSysWindowResizeEvent(overallWidth, overallHeight);
    }
    //create the sysUserWindowResize Event for automatic resizing with Geyser
    if (mType & UserWindow) {
        TEvent mudletEvent{};
        mudletEvent.mArgumentList.append(QLatin1String("sysUserWindowResizeEvent"));
        mudletEvent.mArgumentList.append(QString::number(overallWidth));
        mudletEvent.mArgumentList.append(QString::number(overallHeight));
        mudletEvent.mArgumentList.append(mConsoleName);
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
        mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
        mpHost->raiseEvent(mudletEvent);
    }
}

void TConsole::layoutMainDisplay()
{
    const int x = width() - mpLeftToolBar->width() - mpRightToolBar->width();
    const int y = height() - mpTopToolBar->height() - footHeight(true);
    // Move before resizing: resizing first could leave the display overrunning
    // its parent frame, clipping it and making TTextEdit::updateScreenView()
    // undercount the visible rows:
    mpMainDisplay->move(mBorders.left(), mBorders.top());
    // The mBorders components will be all zeros for all but the MainConsole:
    mpMainDisplay->resize(x - mBorders.left() - mBorders.right(), y - mBorders.top() - mBorders.bottom());
}

void TConsole::refresh()
{
    if (mType == MainConsole) {
        mBorders = mpHost->borders();
    }

    int x = width();
    int y = height();

    mpBaseVFrame->resize(x, y);
    mpBaseHFrame->resize(x, y);

    x = mpBaseVFrame->width();
    if (!mpLeftToolBar->isHidden()) {
        x -= mpLeftToolBar->width();
    }
    if (!mpRightToolBar->isHidden()) {
        x -= mpRightToolBar->width();
    }

    y = mpBaseVFrame->height();
    if (!mpTopToolBar->isHidden()) {
        y -= mpTopToolBar->height();
    }

    // Move before resizing, see comment in layoutMainDisplay():
    mpMainDisplay->move(mBorders.left(), mBorders.top());
    mpMainDisplay->resize(x - mBorders.left() - mBorders.right(), y - mBorders.top() - mBorders.bottom() - footHeight(true));

    if (!mpCommandLine.isNull()) {
        mpCommandLine->adjustHeight();
    }

    x = width();
    y = height();
    const QSize s = QSize(x, y);
    QResizeEvent event(s, s);
    QApplication::sendEvent(this, &event);
}

void TConsole::clear()
{
    mpModel->clear();
    bufferCleared();
}

void TConsole::bufferCleared()
{
    // A drag held across the clear would otherwise carry on from whatever line later reuses its index
    mUpperPane->endDrag();
    mLowerPane->endDrag();
    mUpperPane->resetHScrollbar();
    clearSelection();
    clearSplit();
    if (mType == MainConsole) {
        mUpperPane->showNewLines();
        // Tells a screen reader of the removal and starts its count again, as the grid's pane does just above
        if (documentShown()) {
            mpDocument->showNewLines();
        }
        mUpperPane->forceUpdate();
        mLowerPane->forceUpdate();
        return;
    }
    mUpperPane->update();
    mLowerPane->update();
}

void TConsole::clearSelection() const
{
    if (mpDocument) {
        mpDocument->clearSelection();
    }
    mLowerPane->unHighlight();
    mUpperPane->unHighlight();
    mLowerPane->mpSelection->mSelectedRegion = QRegion(0, 0, 0, 0);
    mUpperPane->mpSelection->mSelectedRegion = QRegion(0, 0, 0, 0);
    mUpperPane->forceUpdate();
    mLowerPane->forceUpdate();
}


void TConsole::closeEvent(QCloseEvent* event)
{
    if (mType == CentralDebugConsole) {
        if (mudlet::self()->isGoingDown() || mpHost->isClosingDown()) {
            event->accept();
            return;
        }

        hide();
        mudlet::smpDebugArea->setVisible(false);
        TDebug::smDebugMode = false;
        mudlet::self()->refreshTabBar();
        event->ignore();
        return;
    }

    if (mType & (SubConsole | Buffer)) {
        if (mudlet::self()->isGoingDown() || mpHost->isClosingDown()) {
            auto pC = mpHost->mainConsoleView()->deregisterSubConsole(mConsoleName);
            if (pC) {
                // As it happens pC will be identical to 'this' it is just that
                // we will have removed it from the main TConsole's
                // mSubConsoleMap:
                mUpperPane->close();
                mLowerPane->close();
            }

            event->accept();
            return;
        }

        hide();
        event->ignore();
        return;
    }

    if (mType == UserWindow) {
        if (mudlet::self()->isGoingDown() || mpHost->isClosingDown()) {
            auto pC = mpHost->mainConsoleView()->deregisterSubConsole(mConsoleName);
            auto pD = mpHost->mainConsoleView()->deregisterDockWidget(mConsoleName);
            if (pC) {
                // As it happens pC will be identical to 'this' it is just that
                // we will have removed it from the main TConsole's
                // mSubConsoleMap:
                mUpperPane->close();
                mLowerPane->close();
            }
            if (pD) {
                pD->setAttribute(Qt::WA_DeleteOnClose);
                pD->deleteLater();
            } else {
                qDebug() << "TConsole::closeEvent(QCloseEvent*) INFO - closing a UserWindow but the TDockWidget pointer was not found to be removed...";
            }

            // This will also cause the QWidget to be automatically hidden:
            event->accept();
            return;
        }

        hide();
        event->ignore();
        return;
    }

    if (mType == MainConsole) {
        // The event should have been handled by the override in the TMainConsole
        Q_ASSERT_X(false, "TConsole::closeEvent()", "Close event not handled by TMainConsole override.");
    }
}


// Converted into a wrapper around a separate toggleLogging() method so that
// calls to turn logging on/off via the toolbar button - which go via this
// wrapper - generate messages on the console.  Requests to control logging from
// the Lua interpreter call the wrapped method directly and messages are
// generated for Lua user control by the Lua subsystem.
void TConsole::slot_toggleLogging()
{
    if (mType & (CentralDebugConsole | ErrorConsole | SubConsole | UserWindow)) {
        return;
        // We don't support logging anything other than main console (at present?)
    }
    mpHost->mainConsoleView()->toggleLogging(true);
}

// FIXME: This needs to move to the TMainConsole class but the button handling
// code is currently defined but not used for all TConsole instances - and some
// of them might be useful to have on the other ones...
void TConsole::slot_toggleReplayRecording()
{
    if (mType & CentralDebugConsole) {
        return;
    }
    cTelnet& telnet = mpHost->mTelnet;
    telnet.toggleReplayRecording();
    if (telnet.recordingReplay()) {
        //: Button tooltip for the replay recording toggle button
        replayButton->setToolTip(utils::richText(tr("Stop recording of replay")));
        return;
    }
    // clicked() fires after the button has toggled itself on, so one that could not start is turned off again
    replayButton->setChecked(false);
    //: Button tooltip for the replay recording toggle button
    replayButton->setToolTip(utils::richText(tr("Start recording of replay")));
}

QString getColorCode(QColor color)
{
    return qsl("%1,%2,%3,%4").arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alpha());
}

// Builds the QSS fragment shared by setConsoleBackgroundImage()/setWindowBackgroundImage()
// for modes 1-4 ('border'/'center'/'tile'/'style'). Mode 5 ('cover') is not stylesheet-based
// (Qt's border-image/background-image have no scale-to-fill option) and is handled separately.
static QString buildBackgroundImageStyleSheet(const QString& objectName, const QColor& bgColor, int mode, const QString& imgPath)
{
    if (mode == 1) {
        return qsl("QWidget#%1{background-color: rgba(%2); border-image: url(%3);}").arg(objectName, getColorCode(bgColor), imgPath);
    } else if (mode == 2) {
        return qsl("QWidget#%1{background-color: rgba(%2); background-image: url(%3); background-repeat: no-repeat; background-position: center; background-origin: margin;}")
                .arg(objectName, getColorCode(bgColor), imgPath);
    } else if (mode == 3) {
        return qsl("QWidget#%1{background-color: rgba(%2); background-image: url(%3);}").arg(objectName, getColorCode(bgColor), imgPath);
    } else if (mode == 4) {
        return qsl("QWidget#%1{background-color: rgba(%2); %3}").arg(objectName, getColorCode(bgColor), imgPath);
    }
    return QString();
}

void TConsole::changeColors()
{
    if (mType == CentralDebugConsole) {
        // Font is managed via QWidget::font() inheritance, no font operations needed here
    } else if (mType & (ErrorConsole | SubConsole | UserWindow | Buffer)) {
        if (!mBgImageMode) {
            auto styleSheet = qsl("QWidget#MainDisplay{background-color: rgba(%1);}").arg(getColorCode(mBgColor));
            mpMainDisplay->setStyleSheet(styleSheet);

            QPalette transparentBgPalette;
            transparentBgPalette.setColor(QPalette::Window, QColor(0, 0, 0, 0));
            mpBaseVFrame->setPalette(transparentBgPalette);
            mpBaseHFrame->setPalette(transparentBgPalette);
            mpMainFrame->setPalette(transparentBgPalette);
            mpMainDisplay->setPalette(transparentBgPalette);
            setPalette(transparentBgPalette);
        } else {
            setConsoleBackgroundImage(mBgImagePath, mBgImageMode);
        }
    } else if (mType == MainConsole) {
        if (mpCommandLine) {
            auto styleSheet = mpCommandLine->styleSheet();
            mpCommandLine->setStyleSheet(QString());
            // CHECK: This seems to be a, possibly iffy, attempt to combine a
            // QPalette with a style-sheet - though the Qt Documentation does
            // seem to say one should not mix QPalettes with styles/stylesheets!
            QPalette commandLinePalette;
            commandLinePalette.setColor(QPalette::Text, mpHost->mCommandLineFgColor);
            commandLinePalette.setColor(QPalette::Highlight, QColor(0, 0, 192));
            commandLinePalette.setColor(QPalette::HighlightedText, QColor(Qt::white));
            commandLinePalette.setColor(QPalette::Base, mpHost->mCommandLineBgColor);
            commandLinePalette.setColor(QPalette::Window, mpHost->mCommandLineBgColor);
            TCommandLine::setReadablePlaceholder(commandLinePalette);
            setCommandLinePalette(mpCommandLine, commandLinePalette);
            setPaletteWhileUnpolished(mpButtonMainLayer, commandLinePalette);
            mpCommandLine->mRegularPalette = commandLinePalette;
            mpCommandLine->setStyleSheet(styleSheet);
        }
        if (!mBgImageMode) {
            auto styleSheet = qsl("QWidget#MainDisplay{background-color: rgba(%1);}").arg(getColorCode(mpHost->mBgColor));
            mpMainDisplay->setStyleSheet(styleSheet);
        } else {
            setConsoleBackgroundImage(mBgImagePath, mBgImageMode);
        }
        // A MainConsole's mBgColor/mFgColor are references onto the model, so
        // this writes them too:
        mpHost->refreshMainConsoleColors();
        mCommandFgColor = mpHost->mCommandFgColor;
        mCommandBgColor = mpHost->mCommandBgColor;
        mFormatCurrent.setColors(mpHost->mFgColor, mpHost->mBgColor);
        updateMainFrameTransparency();
    } else {
        Q_ASSERT_X(false, "TConsole::changeColors()", "invalid TConsole type detected");
    }
    applyFootSeamColour();
    // The main console's find bar too, which takes its tones from the same two colours as the foot
    applyFootStyle();
    // The settings dialog and an import restyle only the main console, yet every foot mixes these colours
    if (auto pMainConsole = qobject_cast<TMainConsole*>(this); pMainConsole && !mpHost.isNull()) {
        for (const QString& name : mpHost->windowRegistry().subConsoleNames()) {
            if (TConsole* pSubConsole = pMainConsole->subConsoleWidget(name)) {
                pSubConsole->applyFootSeamColour();
            }
        }
    }

    if (mType != MainConsole) {
        // refreshMainConsoleColors() above already did this one
        buffer.updateColors();
    }
    if (mType == MainConsole) {
        // the console's own copies too, as wrapLine() rewraps with those
        setWrapAt(mpHost->mWrapAt);
        setIndentCount(mpHost->mWrapIndentCount);
        setHangingIndentCount(mpHost->mWrapHangingIndentCount);
    }

    updateScrollBarStyle();
}

void TConsole::updateScrollBarStyle()
{
    const QColor background = (mType == MainConsole) ? mpHost->mBgColor : mBgColor;
    // 200 is the lowest alpha clearing a 3:1 contrast ratio on every background a profile can set
    const QColor handle = TConsoleModel::contrastRatio(Qt::white, background) >= TConsoleModel::contrastRatio(Qt::black, background) ? QColor(255, 255, 255, 200) : QColor(0, 0, 0, 200);

    for (QScrollBar* pScrollBar : {mpScrollBar, mpHScrollBar}) {
        pScrollBar->setProperty(ConsoleScrollBarStyle::csHandleColorProperty, handle);
        pScrollBar->update();
    }
}

void TConsole::setConsoleBgColor(int r, int g, int b, int a)
{
    mBgColor = QColor(r, g, b, a);
    mUpperPane->setConsoleBgColor(r, g, b, a);
    mLowerPane->setConsoleBgColor(r, g, b, a);
    changeColors();
}

// Not used:
//void TConsole::setConsoleFgColor(int r, int g, int b)
//{
//    mFgColor = QColor(r, g, b);
//    mUpperPane->setConsoleFgColor(r, g, b);
//    mLowerPane->setConsoleFgColor(r, g, b);
//    changeColors();
//}

/*std::string TConsole::getCurrentTime()
   {
    time_t t;
    time(&t);
    tm lt;
    ostringstream s;
    s.str("");
    struct timeval tv;
    struct timezone tz;
    gettimeofday(&tv, &tz);
    localtime_r( &t, &lt );
    s << "["<<lt.tm_hour<<":"<<lt.tm_min<<":"<<lt.tm_sec<<":"<<tv.tv_usec<<"]";
    string time = s.str();
    return time;
   } */

/* ANSI color codes: sequence = "ESCAPE + [ code_1; ... ; code_n m"
   -----------------------------------------
   0 reset
   1 intensity bold on
   2 intensity faint
   3 italics on
   4 underline on
   5 blink slow
   6 blink fast
   7 inverse on
   9 strikethrough
   22 intensity normal (not bold, not faint)
   23 italics off
   24 underline off
   27 inverse off
   29 strikethrough off
   30 fg black
   31 fg red
   32 fg green
   33 fg yellow
   34 fg blue
   35 fg magenta
   36 fg cyan
   37 fg white
   39 bg default white
   40 bg black
   41 bg red
   42 bg green
   43 bg yellow
   44 bg blue
   45 bg magenta
   46 bg cyan
   47 bg white
   49 bg black     */

bool TConsole::usesWheel(const bool up)
{
    if ((mType & (UserWindow | SubConsole)) && !mScrollingEnabled) {
        return false;
    }
    if (documentShown()) {
        return mpDocument->usesWheel(up);
    }
    // scrollUp() queues its scroll back, so a scrollDown() in between can hide the split and leave the pane scrolled back behind it
    if (!mLowerPane->isHidden() || !mUpperPane->mIsTailMode) {
        return true;
    }
    // At the bottom, only up can go anywhere; and with every line on screen a split would only show them twice
    return up && mUpperPane->imageTopLine() != 0;
}

bool TConsole::documentShown() const
{
    return mpDocument && mpDocument->shown();
}

void TConsole::setDocumentShown(const bool shown)
{
    if (!mpDocument || shown == mpDocument->shown()) {
        return;
    }
    // Both views count lines and columns in the buffer, so the place in the scrollback and the caret carry across
    const bool following = documentShown() ? mpDocument->followsNewLines() : mUpperPane->mIsTailMode;
    // Read now: closing either view's split puts it back at the newest line
    const int place = buffer.mCursorY;
    const bool caretMode = mpHost && mpHost->caretEnabled();
    const int caretLine = caretPane()->caret().mCaretLine;
    const int caretColumn = caretPane()->caret().mCaretColumn;
    // Turned off while caretPane() still names the view that holds the keyboard
    if (caretMode) {
        mpHost->setCaretEnabled(false);
    }
    // A selection belongs to the view it was made in; left behind, Copy would take text the player cannot see
    clearSelection();
    if (shown) {
        clearSplit();
        mUpperPane->hide();
        mLowerPane->hide();
        disconnect(mpScrollBar, &QAbstractSlider::valueChanged, mUpperPane, &TTextEdit::slot_scrollBarMoved);
        mpDocument->setShown(true);
    } else {
        mpDocument->setShown(false);
        connect(mpScrollBar, &QAbstractSlider::valueChanged, mUpperPane, &TTextEdit::slot_scrollBarMoved);
        mUpperPane->show();
        clearSplit();
        mUpperPane->updateScrollBar(buffer.mCursorY);
        // The document view read out what came while it showed
        mUpperPane->skipUnannouncedLines();
        mLowerPane->skipUnannouncedLines();
        mUpperPane->updateScreenView();
        mUpperPane->reportGridSize();
        if (mpHost) {
            mpHost->updateDisplayDimensions();
        }
    }
    // Only once the view shows, as one that is hidden has no height to scroll in
    if (!following) {
        scrollTo(place);
    }
    slot_adjustAccessibleNames();
    if (caretMode) {
        mpHost->setCaretEnabled(true);
        // Turning caret mode on starts the caret at the newest line
        caretPane()->caret().setPosition(caretLine, caretColumn);
    }
}

int TConsole::pageRows() const
{
    return documentShown() ? mpDocument->pageRows() : mUpperPane->getScreenHeight();
}

bool TConsole::scrollDown(int lines)
{
    if ((mType & (UserWindow | SubConsole)) && !mScrollingEnabled) {
        return false;
    }
    if (documentShown()) {
        return mpDocument->scrollDown(lines);
    }

    const bool scrolledBack = usesWheel(false);
    mUpperPane->scrollDown(lines);
    if (!mUpperPane->mIsTailMode && (mUpperPane->imageTopLine() + mUpperPane->getScreenHeight() >= buffer.lineBuffer.size() - mLowerPane->getRowCount())) {
        mUpperPane->scrollDown(mLowerPane->getRowCount() + 100); // Gets to the bottom
        mUpperPane->scrollDown(100);                             // needs another scroll to force mIsTailMode
    }
    if (mUpperPane->mIsTailMode) {
        mLowerPane->mCursorY = buffer.lineBuffer.size();
        mLowerPane->hide();

        mUpperPane->mCursorY = buffer.lineBuffer.size();
        mUpperPane->updateScreenView();
        mUpperPane->forceUpdate();
    }
    slot_adjustAccessibleNames();
    return scrolledBack;
}

bool TConsole::scrollUp(int lines)
{
    if (documentShown()) {
        return usesWheel(true) && mpDocument->scrollUp(lines);
    }
    if (!usesWheel(true)) {
        return false;
    }

    if (showLowerPane()) {
        QTimer::singleShot(0ms, this, [this, lines]() {
            mUpperPane->scrollUp(mLowerPane->getRowCount() + lines);
        });
    } else {
        mUpperPane->scrollUp(lines);
    }
    slot_adjustAccessibleNames();
    return true;
}

void TConsole::scrollTo(int line, const int column)
{
    // A buffer is never drawn, so it never shows itself scrolled back - as TNullConsoleFrontend has it
    if (mType == Buffer || ((mType & (UserWindow | SubConsole)) && !mScrollingEnabled)) {
        return;
    }
    if (documentShown()) {
        mpDocument->scrollTo(line, column);
        return;
    }

    // The split-screen tutorial prints here, and in a full buffer that trims lines from above the target
    const qint64 linesRemovedBefore = buffer.linesRemovedTotal();
    showLowerPane();
    line = static_cast<int>(std::max<qint64>(0, line - (buffer.linesRemovedTotal() - linesRemovedBefore)));
    mUpperPane->scrollTo(line);
    mUpperPane->updateScrollBar(buffer.mCursorY);
    slot_adjustAccessibleNames();
}

bool TConsole::showLowerPane()
{
    const bool lowerAppears = mLowerPane->isHidden();
    mLowerPane->mCursorY = buffer.size();
    mLowerPane->show();
    mLowerPane->updateScreenView();
    mLowerPane->forceUpdate();

    // Ctrl+Enter only clears the main console's split, so elsewhere the hint misleads and uses up a showing
    if (lowerAppears && mType == MainConsole && mudlet::self()->showSplitscreenTutorial()) {
#if defined(Q_OS_MACOS)
        const QString infoMsg = tr("[ INFO ]  - Split-screen scrollback activated. Press <⌘>+<ENTER> to cancel.");
#else
        const QString infoMsg = tr("[ INFO ]  - Split-screen scrollback activated. Press <CTRL>+<ENTER> to cancel.");
#endif
        mpHost->postMessage(infoMsg);
        mudlet::self()->showedSplitscreenTutorial();
    }
    return lowerAppears;
}

void TConsole::showEvent(QShowEvent* event)
{
    if (mType & (MainConsole | Buffer)) {
        mAlertOnNewData = false;
    }
    QWidget::showEvent(event); //FIXME-refac: might cause problems
    if (mTimeStampReportPending) {
        mTimeStampReportPending = false;
        raiseMudletResizeEvent();
    }
}

void TConsole::hideEvent(QHideEvent* event)
{
    if (mType & (MainConsole | Buffer)) {
        mudlet* pMudlet = mudlet::self();
        QWidget* pWindow = window();
        const bool windowMinimized = (pWindow == pMudlet) ? pMudlet->mWindowMinimized : pWindow->isMinimized();
        if (windowMinimized && mpHost->mAlertOnNewData) {
            mAlertOnNewData = true;
        }
    }
    QWidget::hideEvent(event); //FIXME-refac: might cause problems
}


void TConsole::reset()
{
    mpModel->resetFormat();
}

void TConsole::insertText(const QString& text)
{
    const qsizetype rowsBefore = buffer.lineBuffer.size();
    const auto result = mpModel->insertText(text);
    if (result.appended) {
        showNewLines();
    } else if (documentShown() && buffer.lineBuffer.size() != rowsBefore) {
        // A line break in the text puts rows in the middle of the buffer, which no row range describes
        mpDocument->contentEdited();
    } else {
        markLinesDirty(result.firstLine, result.lastLine);
    }
}

int TConsole::getWrapAt()
{
    return buffer.mWrapAt;
}

void TConsole::setFontSize(int size)
{
    if (mDisplayFontDetails.mPointSize != size) {
        mDisplayFontDetails.mPointSize = size;
        setFont(mDisplayFontDetails.makeFont(), true);
    }
}

int TConsole::textSize() const
{
    if (mType != MainConsole) {
        return mDisplayFontDetails.mPointSize;
    }
    const QFont font = mpHost->getDisplayFont();
    // A font given in pixels has no point size, so take the one Qt shows it at
    return font.pointSize() > 0 ? font.pointSize() : QFontInfo(font).pointSize();
}

void TConsole::stepTextSize(const int steps)
{
    const int current = textSize();
    if (steps > 0) {
        // A size past what the Settings offer, set by a script, is kept rather than cut back by a step up
        const int largest = std::max(current, Host::scmMaxDisplayFontSizeChoice);
        const int size = std::min(current + steps, largest);
        if (size == largest) {
            //: Shown briefly over the text after Ctrl+= or Ctrl+wheel when it cannot get any bigger; %1 is the font size in points
            applyTextSize(size, tr("Text size %1 (largest)").arg(size));
        } else {
            //: Shown briefly over the text after Ctrl+=, Ctrl+- or Ctrl+wheel changes its size; %1 is the font size in points
            applyTextSize(size, tr("Text size %1").arg(size));
        }
        return;
    }

    QFont font = (mType == MainConsole) ? mpHost->getDisplayFont() : mDisplayFontDetails.makeFont();
    // Some fonts have no width at all at the smallest sizes, which the panes cannot lay out
    const auto usableAt = [&font](const int pointSize) {
        font.setPointSize(pointSize);
        return QFontMetrics(font).averageCharWidth() > 0;
    };
    int size = std::max(current + steps, 1);
    while (size < current && !usableAt(size)) {
        ++size;
    }
    if (size == 1 || !usableAt(size - 1)) {
        //: Shown briefly over the text after Ctrl+- or Ctrl+wheel when it cannot get any smaller; %1 is the font size in points
        applyTextSize(size, tr("Text size %1 (smallest)").arg(size));
    } else {
        //: Shown briefly over the text after Ctrl+=, Ctrl+- or Ctrl+wheel changes its size; %1 is the font size in points
        applyTextSize(size, tr("Text size %1").arg(size));
    }
}

void TConsole::resetTextSize()
{
    const int size = TFontAttributes().mPointSize;
    //: Shown briefly over the text after Ctrl+0 puts it back to the default size; %1 is the font size in points
    applyTextSize(size, tr("Text size %1 (default)").arg(size));
}

void TConsole::applyTextSize(const int size, const QString& notice)
{
    if (mType == MainConsole) {
        if (size != textSize()) {
            mpHost->setDisplayFontSize(size);
            // Tell the game, as the Settings size box does
            mpHost->mTelnet.sendInfoNewEnvironValue(qsl("FONT_SIZE"));
        }
    } else {
        setFontSize(size);
    }

    const QPoint topMiddle(mUpperPane->width() / 2 - QFontMetrics(QToolTip::font()).horizontalAdvance(notice) / 2, 0);
    QToolTip::showText(mUpperPane->mapToGlobal(topMiddle), notice, mUpperPane, QRect(), 1500);
    mudlet::self()->announce(notice, QString(), true);
}

bool TConsole::setConsoleBackgroundImage(const QString& imgPath, int mode)
{
    const QColor bgColor = (mType == MainConsole) ? mpHost->mBgColor : mBgColor;

    const QString styleSheet = buildBackgroundImageStyleSheet(qsl("MainDisplay"), bgColor, mode, imgPath);
    if (styleSheet.isEmpty()) {
        return false;
    }
    mpMainDisplay->setStyleSheet(styleSheet);
    mBgImageMode = mode;
    mBgImagePath = imgPath;
    return true;
}

bool TConsole::resetConsoleBackgroundImage()
{
    mBgImageMode = 0;
    changeColors();
    return true;
}

bool TConsole::setWindowBackgroundImage(const QString& imgPath, int mode)
{
    if (!mpWindowBackground) {
        return false;
    }

    if (mode == 5) {
        QPixmap pixmap(imgPath);
        if (pixmap.isNull()) {
            qWarning().nospace().noquote() << "TConsole::setWindowBackgroundImage() ERROR - could not load \"" << imgPath << "\" as an image.";
            return false;
        }
        const QPixmap previousSource = mWindowBgSourcePixmap;
        const QString previousPath = mWindowBgImagePath;
        const QString previousStyleSheet = mpWindowBackground->styleSheet();
        mWindowBgSourcePixmap = pixmap;
        mWindowBgImagePath = imgPath;
        // clearing a stylesheet repolishes the widget and drops the palette brush,
        // so it has to happen before the brush is installed
        mpWindowBackground->setStyleSheet(QString());
        if (!updateWindowBackgroundCoverPixmap()) {
            mWindowBgSourcePixmap = previousSource;
            mWindowBgImagePath = previousPath;
            mpWindowBackground->setStyleSheet(previousStyleSheet);
            // the failed attempt dropped the brush, so rebuild the one the previous
            // source was showing rather than waiting for the next resize
            updateWindowBackgroundCoverPixmap();
            return false;
        }
    } else {
        const QColor bgColor = mpHost ? mpHost->mBgColor : QColorConstants::Black;
        const QString styleSheet = buildBackgroundImageStyleSheet(qsl("WindowBackground"), bgColor, mode, imgPath);
        if (styleSheet.isEmpty()) {
            return false;
        }
        mWindowBgSourcePixmap = QPixmap();
        mpWindowBackground->setAutoFillBackground(false);
        mpWindowBackground->setPalette(QPalette());
        mpWindowBackground->setStyleSheet(styleSheet);
    }

    mWindowBgImageMode = mode;
    mWindowBgImagePath = imgPath;
    updateMainFrameTransparency();
    return true;
}

bool TConsole::resetWindowBackgroundImage()
{
    if (!mpWindowBackground) {
        return false;
    }

    mWindowBgImageMode = 0;
    mWindowBgImagePath.clear();
    mWindowBgSourcePixmap = QPixmap();
    mpWindowBackground->setStyleSheet(QString());
    mpWindowBackground->setAutoFillBackground(false);
    mpWindowBackground->setPalette(QPalette());
    updateMainFrameTransparency();
    return true;
}

void TConsole::updateMainFrameTransparency()
{
    if (mType != MainConsole || !mpMainFrame) {
        return;
    }

    QPalette framePalette;
    framePalette.setColor(QPalette::Text, QColor(Qt::black));
    framePalette.setColor(QPalette::Highlight, QColor(55, 55, 255));
    framePalette.setColor(QPalette::Window, mWindowBgImageMode ? QColor(0, 0, 0, 0) : mBorderColor);
    mpMainFrame->setPalette(framePalette);
    mpMainFrame->setAutoFillBackground(true);
}

void TConsole::setBorderColor(const QColor& color)
{
    mBorderColor = color;
    updateMainFrameTransparency();
}

void TConsole::lowerMainDisplay()
{
    mpMainDisplay->lower();
    if (mpWindowBackground) {
        mpWindowBackground->lower();
    }
}

// The largest centred rectangle of the source that has the target's aspect ratio.
QRect TConsole::coverSourceRect(const QSize& sourceSize, const QSize& targetSize)
{
    QSize cropSize = targetSize;
    cropSize.scale(sourceSize, Qt::KeepAspectRatio);
    cropSize = cropSize.boundedTo(sourceSize).expandedTo(QSize(1, 1));
    return QRect(QPoint((sourceSize.width() - cropSize.width()) / 2, (sourceSize.height() - cropSize.height()) / 2), cropSize);
}

// Simulates CSS "cover" since QT stylesheets do not support it. Crop first: the
// other order multiplies the intermediate by the aspect mismatch, so a 3000x100
// image in a 1920x1080 window builds a 32400x1080 (~140MB) one on every resize.
bool TConsole::updateWindowBackgroundCoverPixmap()
{
    if (!mpWindowBackground || mWindowBgSourcePixmap.isNull()) {
        return true;
    }

    const QSize targetSize = mpWindowBackground->size();
    if (targetSize.isEmpty()) {
        return true;
    }

    const QRect sourceRect = coverSourceRect(mWindowBgSourcePixmap.size(), targetSize);
    const QPixmap cropped = (sourceRect == mWindowBgSourcePixmap.rect()) ? mWindowBgSourcePixmap : mWindowBgSourcePixmap.copy(sourceRect);
    const QPixmap scaled = cropped.scaled(targetSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (scaled.isNull()) {
        if (!mWindowBgCoverScaleFailed) {
            mWindowBgCoverScaleFailed = true;
            qWarning().nospace().noquote() << "TConsole::updateWindowBackgroundCoverPixmap() ERROR - could not scale \"" << mWindowBgImagePath << "\" (source area " << sourceRect << ") to "
                                           << targetSize << '.';
        }
        // a brush smaller than the widget tiles, so drop the stale one
        mpWindowBackground->setAutoFillBackground(false);
        mpWindowBackground->setPalette(QPalette());
        return false;
    }
    mWindowBgCoverScaleFailed = false;

    QPalette palette;
    palette.setBrush(QPalette::Window, QBrush(scaled));
    mpWindowBackground->setPalette(palette);
    mpWindowBackground->setAutoFillBackground(true);
    return true;
}

int TConsole::commandLineLayerHeight(const int commandLineHeight) const
{
    return mType == MainConsole ? commandLineHeight : commandLineHeight + footSeamHeight;
}

int TConsole::footSeamHeightShown() const
{
    return mpFootSeam && mpFootSeam->isVisibleTo(this) ? footSeamHeight : 0;
}

int TConsole::footHeight(const bool withSeam) const
{
    if (!mpCommandLine || mainCommandLinePlaced()) {
        return 0;
    }
    return mpCommandLine->height() + (withSeam ? footSeamHeightShown() : 0);
}

void TConsole::applyFootSeamColour()
{
    if (!mpFootSeam || mpHost.isNull()) {
        return;
    }
    QPalette seamPalette;
    seamPalette.setColor(QPalette::Window, uiDesign::blend(mpHost->mCommandLineBgColor, mpHost->mCommandLineFgColor, uiDesign::scmConsoleFootSeamStrength));
    mpFootSeam->setPalette(seamPalette);
}

void TConsole::setCmdVisible(bool isVisible)
{
    if (mainCommandLinePlaced()) {
        static_cast<TMainConsole*>(this)->resetMainCommandLineGeometry();
    }
    const QSizePolicy sizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    // create MiniConsole commandline if it's not existing
    if (!mpCommandLine) {
        if (!isVisible) {
            // If we don't have one and we are being told to hide it then
            // really there is nothing to do - so lets do nothing:
            return;
        }
        mpCommandLine = new TCommandLine(mpHost, mConsoleName, enums::ConsoleCommandLine, this, mpMainDisplay);
        mpCommandLine->setContentsMargins(0, 0, 0, 0);
        mpCommandLine->setSizePolicy(sizePolicy);
        mpCommandLine->setFocusPolicy(Qt::StrongFocus);
        mpCommandLine->setFont(font());
        // put this CommandLine in the mainConsoles SubCommandLineMap
        // name is the console name
        mpHost->mainConsoleView()->registerSubCommandLine(mConsoleName, mpCommandLine);
        layoutLayer2->addWidget(mpCommandLine);
    }
    if (mType == MainConsole) {
        if (!mpHost->getCompactInputLine() && isVisible) {
            mpButtonMainLayer->setVisible(true);
        } else {
            mpButtonMainLayer->setVisible(false);
        }
    } else {
        mpButtonMainLayer->setVisible(false);
    }
    if (mpFoot) {
        mpFoot->setVisible(isVisible);
    }
    layerCommandLine->setVisible(isVisible);
    mpCommandLine->setVisible(isVisible);
    //resizes miniconsole if command line gets enabled/disabled
    resizeConsole();
    setProxyForFocus(isVisible ? mpCommandLine : nullptr);
    // Need to remove the TCommandLine from the last used stack
    // if it has been explicitly hidden:
    if (!isVisible && mpHost->mainConsoleView()) {
        mpHost->mainConsoleView()->forgetCommandLine(mpCommandLine);
    }
}

void TConsole::refreshView() const
{
    mUpperPane->setFont(font());
    mUpperPane->updateScreenView();
    mUpperPane->forceUpdate();
    mLowerPane->setFont(font());
    mLowerPane->updateScreenView();
    mLowerPane->forceUpdate();
    if (documentShown()) {
        mpDocument->restyle();
    }
}

void TConsole::raiseFontChangeEvent()
{
    if (!(mType & (MainConsole | UserWindow | SubConsole))) {
        return;
    }

    TEvent fontChangeEvent{};
    fontChangeEvent.mArgumentList.append(QLatin1String("sysFontChangeEvent"));
    fontChangeEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    fontChangeEvent.mArgumentList.append(mConsoleName);
    fontChangeEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    fontChangeEvent.mArgumentList.append(font().family());
    fontChangeEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    fontChangeEvent.mArgumentList.append(QString::number(font().pointSize()));
    fontChangeEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    mpHost->raiseEvent(fontChangeEvent);
}

void TConsole::setFont(const QFont& newFont, const bool forceChange)
{
    TFontAttributes newFontDetails(newFont);
    if (forceChange || (mDisplayFontDetails != newFontDetails)) {
        mDisplayFontDetails = newFontDetails;
        QWidget::setFont(newFont);
        // Update associated TCommandLine's:
        if (mType & (MainConsole | SubConsole | UserWindow)) {
            if (mpHost->mainConsoleView()) {
                for (auto commandLine : mpHost->mainConsoleView()->subCommandLineWidgets()) {
                    auto pConsole = commandLine->console();
                    if (pConsole && (pConsole == this)) {
                        commandLine->setFont(font());
                        commandLine->adjustHeight();
                    }
                }
            }
            if (!mpCommandLine.isNull()) {
                mpCommandLine->setFont(font());
                mpCommandLine->adjustHeight();
            }
        }
        if (mType == MainConsole) {
            applyFootStyle();
        }
        refreshView();
        raiseFontChangeEvent();
    }
}

int TConsole::getLastLineNumber()
{
    return buffer.getLastLineNumber();
}

bool TConsole::moveCursor(int x, int y)
{
    return mpModel->moveCursor(x, y);
}

// The callers below rewrite the text of an existing selection rather than
// appending to the buffer, so the lines they touched are all that has to be
// redrawn. They used to force a whole-screen repaint of both panes, which cost a
// full relayout per coloured echo - see markLinesDirty().
void TConsole::markSelectionDirty()
{
    markLinesDirty(std::min(P_begin.y(), P_end.y()), std::max(P_begin.y(), P_end.y()));
}

void TConsole::announceTaskChange(const int row)
{
    // Arriving text, so for a player who has that read out
    if (!mpHost || !consoleAnnouncements::wanted(*mpHost, getType() == MainConsole)) {
        return;
    }
    // A task that came in this packet is still to be read with its other new lines, in the state this left it
    // Scrolled back, the upper pane stops and the lower one reads what arrives
    if (!(documentShown() ? mpDocument->readOut(row) : mUpperPane->readOut(row) || mLowerPane->readOut(row))) {
        return;
    }
    // Inside a folded section it is heard, with its state, when the player unfolds the section
    if (documentShown() && mpDocument->upper()->sections().hidden(buffer, row)) {
        return;
    }
    QStringList rows;
    for (int line = buffer.paragraphHead(row), last = buffer.paragraphLast(row); line <= last; ++line) {
        rows.append(buffer.spokenLine(line).trimmed());
    }
    mudlet::self()->announce(rows.join(QChar::Space), QString(), true);
}

void TConsole::markLinesDirty(const int firstLine, const int lastLine)
{
    if (documentShown()) {
        mpDocument->rowsChanged(firstLine, lastLine);
        return;
    }
    mUpperPane->markLinesDirty(firstLine, lastLine);
    mLowerPane->markLinesDirty(firstLine, lastLine);
}

void TConsole::setFgColor(int r, int g, int b)
{
    setFgColor(QColor(r, g, b));
}

void TConsole::setBgColor(int r, int g, int b, int a)
{
    setBgColor(QColor(r, g, b, a));
}

void TConsole::setBgColor(const QColor& newColor)
{
    if (mpModel->setSelectionBgColor(newColor)) {
        markSelectionDirty();
    }
}

void TConsole::setFgColor(const QColor& newColor)
{
    if (mpModel->setSelectionFgColor(newColor)) {
        markSelectionDirty();
    }
}

void TConsole::setCommandBgColor(int r, int g, int b, int a)
{
    setCommandBgColor(QColor(r, g, b, a));
}

void TConsole::setCommandBgColor(const QColor& newColor)
{
    mCommandBgColor = newColor;
}

void TConsole::setCommandFgColor(int r, int g, int b, int a)
{
    setCommandFgColor(QColor(r, g, b, a));
}

void TConsole::setCommandFgColor(const QColor& newColor)
{
    mCommandFgColor = newColor;
}

void TConsole::setScrollBarVisible(bool isVisible)
{
    if (mpScrollBar) {
        mScrollBarEnabled = isVisible;
        mpScrollBar->setVisible(isVisible);
    }
}

void TConsole::setHorizontalScrollBar(bool isEnabled)
{
    if (mpHScrollBar) {
        mHScrollBarEnabled = isEnabled;
        mpHScrollBar->setVisible(isEnabled);
    }
}

void TConsole::setScrolling(const bool state)
{
    if (mType & (UserWindow | SubConsole)) {
        mScrollingEnabled = state;
        if (!mScrollingEnabled) {
            clearSplit();
        }
    }
}

void TConsole::printCommand(QString& msg)
{
    showCommandEcho(mpModel->printCommand(msg));
}

void TConsole::showCommandEcho(const TConsoleModel::CommandEcho& echo)
{
    switch (echo.kind) {
    case TConsoleModel::CommandEcho::Kind::None:
        return;
    case TConsoleModel::CommandEcho::Kind::NewLines:
        showNewLines();
        return;
    case TConsoleModel::CommandEcho::Kind::PromptLine:
        if (documentShown()) {
            mpDocument->rowsChanged(echo.firstLine, echo.lastLine);
            return;
        }
        mUpperPane->needUpdate(echo.firstLine, echo.lastLine);
        mLowerPane->needUpdate(echo.firstLine, echo.lastLine);
        return;
    }
}

void TConsole::showNewLines()
{
    if (documentShown()) {
        mpDocument->showNewLines();
        return;
    }
    mUpperPane->showNewLines();
    mLowerPane->showNewLines();
}

// An overload of print(const QString& msg):
void TConsole::print(const char* txt)
{
    const QString msg(txt);
    print(msg);
}

// echoUserWindow(const QString& msg) was a redundant wrapper around this method:
void TConsole::print(const QString& msg)
{
    mpModel->print(msg);
    showNewLines();
}

// printDebug(QColor& c, QColor& d, const QString& msg) was functionally the
// same as this method it was just that the arguments were in a different order
void TConsole::print(const QString& msg, const QColor fgColor, const QColor bgColor, const qint64 timeStampOverride)
{
    mpModel->print(msg, fgColor, bgColor, timeStampOverride);
    showNewLines();
}

void TConsole::printDebugLine(const QString& text, const QColor& foreground, const QColor& background, const qint64 arrivalMSecs)
{
    print(text, foreground, background, arrivalMSecs);
}

void TConsole::printFormatted(const QString& text, const std::vector<TChar>& formatting, const TLinkStore& sourceLinkStore)
{
    buffer.appendFormatted(text, formatting, sourceLinkStore);
    showNewLines();

    mpModel->mirrorToStdOut(text);
}

// Not a bare buffer.clear(): selection and scroll state must go with the lines, or the copy actions
// index out of the buffer. Same as Lua's clearWindow().
void TConsole::discardAll()
{
    clear();
}

void TConsole::discardLastLine()
{
    buffer.clearLastLine();
}

void TConsole::printSystemMessage(const QString& msg)
{
    mpModel->printSystemMessage(msg);
    showNewLines();
}

void TConsole::slot_stopAllItems(bool b)
{
    if (b) {
        mpHost->stopAllTriggers();
    } else {
        mpHost->reenableAllTriggers();
    }
}

// The search widgets float over the bottom right of the text, like the script editor's. The Central Debug Console's
// always do, shown only on Ctrl+F since searching is occasional; the main console's only while a script has its
// command line out of the footer row they otherwise sit in.
void TConsole::createFindBar()
{
    const bool mainConsole = mType == MainConsole;
    // A child of the console rather than of the frame holding labels and a placed command line, so raised it is above them
    QWidget* pFindBar = nullptr;
    if (mainConsole) {
        // A frame paints the background its sheet gives it
        pFindBar = new QFrame(this);
        pFindBar->setObjectName(qsl("consoleFindBar"));
    } else {
        pFindBar = new QWidget(this);
        pFindBar->setObjectName(qsl("debugFindBar"));
        // It overlays the console's text, so it must paint its own background, which a plain QWidget takes from a sheet only with this
        pFindBar->setAttribute(Qt::WA_StyledBackground);
    }
    mpFindBar = pFindBar;

    auto* pFindBarLayout = new QHBoxLayout(pFindBar);
    pFindBarLayout->setContentsMargins(uiDesign::scmFindBarPadding, uiDesign::scmFindBarPadding, uiDesign::scmFindBarPadding, uiDesign::scmFindBarPadding);
    pFindBarLayout->setSpacing(uiDesign::scmFindBarSpacing);

    if (!mainConsole) {
        mpBufferSearchBox->setMaximumWidth(findBarSearchFieldMaximumWidth);
        pFindBarLayout->addWidget(mpBufferSearchBox);
        pFindBarLayout->addWidget(mpBufferSearchUp);
        pFindBarLayout->addWidget(mpBufferSearchDown);
    }

    auto* pButton_closeFindBar = new QToolButton(pFindBar);
    pButton_closeFindBar->setObjectName(mainConsole ? qsl("consoleFindBarClose") : qsl("debugFindBarClose"));
    pButton_closeFindBar->setFocusPolicy(Qt::NoFocus);
    connect(pButton_closeFindBar, &QAbstractButton::clicked, this, &TConsole::hideSearchBar);
    pFindBarLayout->addWidget(pButton_closeFindBar);

    if (mainConsole) {
        //: Accessible name of the cross button that closes the find bar over the main window's text, which comes up on Find while a script has moved the input line out of the bottom row
        pButton_closeFindBar->setAccessibleName(tr("Close find bar"));
        //: Tooltip of the cross button that closes the find bar over the main window's text. %1 is the key that does the same from the search field, Escape, as this platform writes it
        pButton_closeFindBar->setToolTip(tr("Close find bar (%1)").arg(QKeySequence(Qt::Key_Escape).toString(QKeySequence::NativeText)));
        // Escape is the search field's own shortcut, made with it in the constructor. applyFootStyle() styles the bar
        // along with the foot once the search widgets are in it, and again as a sheet's font changes their height, as
        // the foot is
        uiDesign::restyleOnInputHeightChange({pFindBar}, pFindBar, [this]() {
            applyFootStyle();
        });
        // Find from inside the bar puts it away as Escape does. Scoped to the bar: from the input line Find goes through
        // openSearch(), which brings the keyboard back to the open bar, and in the footer row the key goes to the field
        // as before.
        auto* pShortcut_hideOnFind = new QShortcut(QKeySequence::Find, pFindBar);
        pShortcut_hideOnFind->setContext(Qt::WidgetWithChildrenShortcut);
        connect(pShortcut_hideOnFind, &QShortcut::activated, this, &TConsole::hideSearchBar);
        // Tab and Shift+Tab go straight to the input line rather than along the window's Tab order, with the bar, its
        // text and its marks left as they are, so Find from the line comes back to the same search. showSearchBar()
        // stands down the hand-off's retries, so a quick Find still lands in the field. The shortcut consumes the
        // press, so it never reaches the line as a Tab to complete with. Shift+Tab arrives as Backtab, which
        // QShortcutMap matches against Shift+Tab.
        for (const QKeySequence& keys : {QKeySequence(Qt::Key_Tab), QKeySequence(Qt::SHIFT | Qt::Key_Tab)}) {
            auto* pShortcut_toInputLine = new QShortcut(keys, pFindBar);
            pShortcut_toInputLine->setContext(Qt::WidgetWithChildrenShortcut);
            connect(pShortcut_toInputLine, &QShortcut::activated, this, [this]() {
                static_cast<TMainConsole*>(this)->focusActiveCommandLine();
            });
        }
    } else {
        //: Tooltip for the button that puts the Central Debug Console's find bar away
        pButton_closeFindBar->setToolTip(utils::richText(tr("Hide the find bar (Escape).")));
        // Escape only while the bar has focus, leaving it free elsewhere in the window:
        auto* pShortcut_hide = new QShortcut(QKeySequence(Qt::Key_Escape), pFindBar);
        pShortcut_hide->setContext(Qt::WidgetWithChildrenShortcut);
        connect(pShortcut_hide, &QShortcut::activated, this, &TConsole::hideSearchBar);
    }

    pFindBar->resize(pFindBar->sizeHint());
    pFindBar->hide();
}

bool TConsole::findBarShown() const
{
    return !mpFindBar.isNull() && !mpFindBar->isHidden();
}

// Not in a layout, so it must follow its corner by hand: the bottom right of the text, clear of the scroll bars,
// which are how the user reaches what is searched for. Sized here too: to what it holds while the text has room, the
// field giving up width down to its least in narrower text, and in text narrower still the bar keeps its right edge
// and buttons in the text while the start of the field goes out of view.
void TConsole::positionFindBar()
{
    if (mpFindBar.isNull()) {
        return;
    }

    const int margin = 6;
    // The main console's text stands inside the borders a script may set
    QRect area = (mType == MainConsole) ? QRect(mpMainDisplay->mapTo(this, QPoint()), mpMainDisplay->size()) : rect();
    if (!mpScrollBar->isHidden()) {
        area.setRight(area.right() - mpScrollBar->width());
    }
    if (!mpHScrollBar->isHidden()) {
        area.setBottom(area.bottom() - mpHScrollBar->height());
    }
    // No layout holds it to its least size, below which its controls would overrun it
    const QSize hint = mpFindBar->sizeHint();
    mpFindBar->resize(qMax(mpFindBar->minimumSizeHint().width(), qMin(area.width() - 2 * margin, hint.width())), hint.height());
    QRect bar(QPoint(), mpFindBar->size());
    bar.moveBottomRight(area.bottomRight() - QPoint(margin, margin));
    // Above a command line a script has placed in that corner, while there is room for it there
    if (mType == MainConsole && mainCommandLinePlaced() && mpCommandLine && mpCommandLine->parentWidget() == mpMainFrame) {
        const QRect line(mpCommandLine->mapTo(this, QPoint()), mpCommandLine->size());
        if (line.intersects(bar) && line.top() - margin - bar.height() >= area.top()) {
            bar.moveBottom(line.top() - margin - 1);
        }
    }
    mpFindBar->move(bar.left(), qMax(area.top(), bar.top()));
}

void TConsole::showSearchBar()
{
    if (mType == MainConsole) {
        // Otherwise the footer row is on show, with the search widgets in it
        if (!mainCommandLinePlaced()) {
            return;
        }
        moveSearchWidgetsIntoFindBar();
    }
    if (mpFindBar.isNull()) {
        return;
    }
    positionFindBar();
    mpFindBar->show();
    mpFindBar->raise();
    if (mType == MainConsole) {
        // The keyboard goes to the bar, so retries of an earlier hand-off to the command line stand down, as for caret mode
        if (!mpHost.isNull()) {
            ++mpHost->mKeyboardHandOffs;
        }
        // From a command line placed in a user window floating on its own: focus set in a window that is not active
        // waits for that window to be activated, and the keyboard stays where it was
        if (!mpBufferSearchBox->isActiveWindow()) {
            mpBufferSearchBox->activateWindow();
        }
    }
    mpBufferSearchBox->setFocus();
    mpBufferSearchBox->selectAll();
}

void TConsole::hideSearchBar()
{
    if (mpFindBar.isNull() || mpFindBar->isHidden()) {
        return;
    }
    if (mType == MainConsole) {
        returnSearchWidgetsToFoot();
    } else {
        mpFindBar->hide();
    }
    buffer.clearSearchHighlights();
    mUpperPane->forceUpdate();
    if (mType == MainConsole) {
        static_cast<TMainConsole*>(this)->focusActiveCommandLine();
    } else {
        mUpperPane->setFocus();
    }
}

void TConsole::moveSearchWidgetsIntoFindBar()
{
    if (mpFindBar.isNull()) {
        createFindBar();
    }
    if (mpBufferSearchBox->parentWidget() == mpFindBar) {
        return;
    }
    auto* pFindBarLayout = static_cast<QBoxLayout*>(mpFindBar->layout());
    mSearchFieldFootMaximumWidth = mpBufferSearchBox->maximumWidth();
    mpBufferSearchBox->setMaximumWidth(findBarSearchFieldMaximumWidth);
    int place = 0;
    for (QWidget* pWidget : std::initializer_list<QWidget*>{mpBufferSearchBox, mpBufferSearchUp, mpBufferSearchDown}) {
        mpFootSearchRow->removeWidget(pWidget);
        pFindBarLayout->insertWidget(place++, pWidget);
        // Reparenting hides a widget, and the layout only queues showing it again
        pWidget->show();
    }
    // Out from under the foot's sheet: the bar's carries the same recipes, and its height is measured with the field in it
    applyFootStyle();
}

bool TConsole::returnSearchWidgetsToFoot()
{
    if (mpFindBar.isNull() || !mpFootSearchRow || mpBufferSearchBox->parentWidget() != mpFindBar) {
        return false;
    }
    // Cleared first: hiding the widget with the keyboard would hand it on to the next one in the window
    const bool hadKeyboard = mpBufferSearchBox->window()->focusWidget() == mpBufferSearchBox;
    if (hadKeyboard) {
        mpBufferSearchBox->clearFocus();
    }
    mpFindBar->hide();
    QLayout* pFindBarLayout = mpFindBar->layout();
    int place = 0;
    for (QWidget* pWidget : std::initializer_list<QWidget*>{mpBufferSearchBox, mpBufferSearchUp, mpBufferSearchDown}) {
        pFindBarLayout->removeWidget(pWidget);
        mpFootSearchRow->insertWidget(place++, pWidget);
        pWidget->show();
    }
    mpBufferSearchBox->setMaximumWidth(mSearchFieldFootMaximumWidth);
    // Measured again with the field back under the foot's sheet, which sizes it and its buttons there
    applyFootStyle();
    return hadKeyboard;
}

void TConsole::openSearch()
{
    const bool placed = mainCommandLinePlaced();
    // The bar stands in for the footer while the line is placed, so the Compact input line has nothing to give way for
    if (!placed && mudlet::self()->dactionInputLine->isChecked()) {
        // If hidden then reveal as if pressed Alt-L
        mudlet::self()->dactionInputLine->setChecked(false);
        mudlet::self()->mpCurrentActiveHost->setCompactInputLine(false);
    }
    if (documentShown()) {
        mpDocument->copySelectionToSearchBar();
    } else {
        mUpperPane->slot_copySelectionToSearchBar();
    }
    if (placed) {
        showSearchBar();
        return;
    }
    mpBufferSearchBox->setFocus();
    mpBufferSearchBox->selectAll();
}

void TConsole::focusOnSearchResultAndAnnounce(int searchX, int searchY)
{
    mpHost->setCaretEnabled(true);
    TCaretPane* pPane = caretPane();
    pPane->caret().initialize();
    moveCursor(searchX, searchY);
    pPane->caret().setPosition(searchY, searchX);
    pPane->updateCaret();
    pPane->widget()->setFocusPolicy(Qt::StrongFocus);
    pPane->widget()->setFocusProxy(nullptr);
    pPane->widget()->setFocus();
    mudlet::self()->announce(buffer.lineBuffer[searchY]);
}

void TConsole::slot_searchBufferUp()
{
    if (mpHost->getF3SearchEnabled()) {
        buffer.clearSearchHighlights();
    }

    // The search term entry box is one widget that does not pass a mouse press
    // event up to the main TConsole and thus does not cause the focus to shift
    // to the profile's tab when in multi-view mode - so add a call to make that
    // happen. Only for a profile's own console: the Central Debug Console is shared,
    // and its mpHost is an arbitrary profile, so this would switch to an unrelated tab:
    if (mType == MainConsole) {
        mudlet::self()->activateProfile(mpHost);
    }

    if (mSearchQuery != mpBufferSearchBox->text()) {
        mSearchQuery = mpBufferSearchBox->text();
        buffer.clearSearchHighlights();
        mCurrentSearchResult = buffer.lineBuffer.size();
    } else {
        // make sure the line to search from does not exceed the buffer, which can grow and shrink dynamically
        mCurrentSearchResult = std::min<qsizetype>(mCurrentSearchResult, buffer.lineBuffer.size());
    }
    if (mSearchQuery.isEmpty() || buffer.lineBuffer.empty()) {
        // Don't try and search for anything if the search term OR the console is empty:
        return;
    }

    bool found = false;
    for (int searchY = mCurrentSearchResult - 1; searchY >= 0; --searchY) {
        int searchX = -1;
        int firstHit = -1;
        do {
            searchX = buffer.lineBuffer[searchY].indexOf(mSearchQuery, searchX + 1, ((mSearchOptions & enums::BufferSearchOptionCaseSensitive) ? Qt::CaseSensitive : Qt::CaseInsensitive));
            if (searchX > -1) {
                if (firstHit < 0) {
                    firstHit = searchX;
                }
                buffer.applyAttribute(QPoint(searchX, searchY), QPoint(searchX + mSearchQuery.size(), searchY), TChar::Found, true);
                if (mpHost->getF3SearchEnabled()) {
                    focusOnSearchResultAndAnnounce(searchX, searchY);
                }
                found = true;
            }
        } while (searchX > -1);

        if (found) {
            // Set first, so that a trim as the scroll opens the split screen moves it with the match
            mCurrentSearchResult = searchY;
            if (documentShown()) {
                mpDocument->revealRow(searchY);
            }
            // Rows on the page can be any height, so those below a hit could push it off; there its own paragraph goes last
            scrollTo(std::min(searchY + (documentShown() ? 1 : 3), buffer.getLastLineNumber()), firstHit + static_cast<int>(mSearchQuery.size()) - 1);
            mUpperPane->forceUpdate();
            if (documentShown()) {
                mpDocument->forceUpdate();
            }
            return;
        }
    }
    print(qsl("%1\n").arg(tr("No search results, sorry!")));
}

void TConsole::slot_searchBufferDown()
{
    if (mpHost->getF3SearchEnabled()) {
        buffer.clearSearchHighlights();
    }
    if (mSearchQuery != mpBufferSearchBox->text()) {
        mSearchQuery = mpBufferSearchBox->text();
        buffer.clearSearchHighlights();
        mCurrentSearchResult = buffer.lineBuffer.size();
    }
    if (mSearchQuery.isEmpty() || buffer.lineBuffer.empty()) {
        // Don't try and search for anything if the search term OR the console is empty:
        return;
    }
    if (mCurrentSearchResult >= buffer.lineBuffer.size()) {
        return;
    }

    bool found = false;
    for (int searchY = mCurrentSearchResult + 1; searchY < buffer.lineBuffer.size(); ++searchY) {
        int searchX = -1;
        int firstHit = -1;
        do {
            searchX = buffer.lineBuffer[searchY].indexOf(mSearchQuery, searchX + 1, ((mSearchOptions & enums::BufferSearchOptionCaseSensitive) ? Qt::CaseSensitive : Qt::CaseInsensitive));
            if (searchX > -1) {
                if (firstHit < 0) {
                    firstHit = searchX;
                }
                buffer.applyAttribute(QPoint(searchX, searchY), QPoint(searchX + mSearchQuery.size(), searchY), TChar::Found, true);
                if (mpHost->getF3SearchEnabled()) {
                    focusOnSearchResultAndAnnounce(searchX, searchY);
                }
                found = true;
            }
        } while (searchX > -1);

        if (found) {
            // Set first, so that a trim as the scroll opens the split screen moves it with the match
            mCurrentSearchResult = searchY;
            if (documentShown()) {
                mpDocument->revealRow(searchY);
            }
            // Rows on the page can be any height, so those below a hit could push it off; there its own paragraph goes last
            scrollTo(std::min(searchY + (documentShown() ? 1 : 3), buffer.getLastLineNumber()), firstHit + static_cast<int>(mSearchQuery.size()) - 1);
            mUpperPane->forceUpdate();
            if (documentShown()) {
                mpDocument->forceUpdate();
            }
            return;
        }
    }
    print(qsl("%1\n").arg(tr("No search results, sorry!")));
}

// A background tab's console is resized to nothing with stale panes, so it can't be measured, and is sized from
// sizeComingBackTo() instead. Each term mirrors resizeEvent(), in order; keep them in step.
int TConsole::upperPaneWidthFor(const int consoleWidth) const
{
    int paneWidth = consoleWidth - (mpLeftToolBar->width() + mpRightToolBar->width());
    // Not mBorders: it is only refreshed on layout, so is stale for a background console.
    const QMargins borders = mpHost->borders();
    paneWidth -= borders.left() + borders.right();
    if (!mpScrollBar->isHidden()) {
        paneWidth -= mpScrollBar->width() + scrollBarSpacing;
    }
    return qMax(0, paneWidth);
}

int TConsole::upperPaneHeightFor(const int consoleHeight) const
{
    int paneHeight = consoleHeight - mpTopToolBar->height();
    const QMargins borders = mpHost->borders();
    paneHeight -= borders.top() + borders.bottom();
    paneHeight -= footHeight(false);
    if (!mpHScrollBar->isHidden()) {
        paneHeight -= mpHScrollBar->height();
    }
    return qMax(0, paneHeight);
}

// Either dimension can be -1 to leave what the Host already has.
void TConsole::syncHostScreenDimensions(const int paneWidthPx, const int paneHeightPx)
{
    if (!mUpperPane) {
        return;
    }
    const QFontMetrics metrics(mUpperPane->font());
    int cols = mpHost->mScreenWidth;
    if (paneWidthPx >= 0 && documentShown()) {
        cols = qMax(40, mpDocument->upper()->columnsFor(paneWidthPx));
    } else if (paneWidthPx >= 0 && metrics.averageCharWidth() > 0) {
        cols = qMax(40, paneWidthPx / metrics.averageCharWidth());
    }
    int rows = mpHost->mScreenHeight;
    if (paneHeightPx >= 0 && metrics.height() > 0) {
        // A pane too short for a single row keeps the height it had: NAWS sends
        // nothing at all for a height of zero, and the width still has to go out
        const int predictedRows = paneHeightPx / metrics.height();
        if (predictedRows > 0) {
            rows = predictedRows;
        }
    }
    if (cols == mpHost->mScreenWidth && rows == mpHost->mScreenHeight) {
        return;
    }
    mpHost->setScreenDimensions(cols, rows);
    QTimer::singleShot(0ms, mpHost, &Host::updateDisplayDimensions);
}

void TConsole::syncHiddenScreenDimensions()
{
    // Only for a console hidden by a tab switch. One sharing the container (multi-view, or an unassigned
    // splitter share) is on screen and sizes itself; a detached one has its own window.
    const QWidget* container = parentWidget();
    if (mType != MainConsole || !isHidden() || !container) {
        return;
    }
    mudlet* const app = mudlet::self();
    if (!app || app->getDetachedWindows().contains(mpHost->getName())) {
        return;
    }
    const QSize comingBackTo = sizeComingBackTo();
    syncHostScreenDimensions(upperPaneWidthFor(comingBackTo.width()), upperPaneHeightFor(comingBackTo.height()));
    // so that an MXP frame opened meanwhile is placed in the window it comes back to
    if (mpHost->mainConsoleView()) {
        mpHost->mainConsoleView()->mxpFrameWidgets().reportSize();
    }
    // Text received while hidden wraps at whatever scripts last laid out, so tell them the size this console comes back to
    const QSize size = getMainWindowSize();
    if (size == mOldSize) {
        return;
    }
    mOldSize = size;
    mpHost->windowRegistry().setMainWindowSize(size);
    mBorders = mpHost->borders();
    mpHost->getLuaInterpreter()->call(qsl("handleWindowResizeEvent"), qsl("WindowResizeEvent"));
    raiseMudletSysWindowResizeEvent(comingBackTo.width() - (mpLeftToolBar->width() + mpRightToolBar->width()), comingBackTo.height() - mpTopToolBar->height());
}

void TConsole::syncHiddenScreenDimensionsSoon()
{
    // Queued: it runs this profile's resize handlers, which could close whatever profile or dock asked for it
    if (mpHiddenSyncTimer && !mpHiddenSyncTimer->isActive()) {
        mpHiddenSyncTimer->start();
    }
}

QSize TConsole::sizeComingBackTo() const
{
    const QWidget* container = parentWidget();
    if (!container) {
        return size();
    }
    mudlet* const app = mudlet::self();
    return container->window() == app ? app->profileContainerSizeFor(mpHost->getName(), container->size(), minimumSizeHint()) : container->size();
}

QSize TConsole::getMainWindowSize() const
{
    // A console hidden by a tab switch can't be measured, but the size it comes back to can be predicted.
    const bool predicted = mType == MainConsole && isHidden() && parentWidget();
    const QSize consoleSize = predicted ? sizeComingBackTo() : size();
    const int toolbarWidth = mpLeftToolBar->width() + mpRightToolBar->width();
    const int toolbarHeight = mpTopToolBar->height();
    const int commandLineHeight = footHeight(true);
    const QSize mainWindowSize(consoleSize.width() - toolbarWidth, consoleSize.height() - (commandLineHeight + toolbarHeight));

    // A profile being switched to gets its geometry over several events, so in
    // between the console can be a few pixels wide, or so short that the command
    // line and toolbars taken off it come to more than its whole height, which
    // leaves nothing at all. Hand back the last size it really had for those, and
    // for nothing else: refusing a size for merely having changed a lot would make
    // the refused answer the yardstick every later size is measured against, and a
    // window shrunk to under half its width could never be reported again. A
    // window that is genuinely only 48 pixels tall inside is reported as that,
    // however little use it is.
    const int minValidWidth = 50;
    if (mainWindowSize.width() < minValidWidth || mainWindowSize.height() <= 0) {
        return mLastMeasuredSize.isValid() ? mLastMeasuredSize : mainWindowSize;
    }

    if (!predicted) {
        mLastMeasuredSize = mainWindowSize;
    }
    return mainWindowSize;
}

void TConsole::setCompactInputLine(const bool state)
{
    // Only main consoles have the button row; the setting alone would show it on other types.
    mpButtonMainLayer->setVisible(!state && (mType & MainConsole));
}

void TConsole::repaintPanes() const
{
    if (documentShown()) {
        // A link's look is baked into the paragraphs laid out with it
        mpDocument->dropLayouts();
        return;
    }
    // Queued, not painted here: a flood of lines carrying selected links would
    // otherwise paint the whole pane once per line
    mUpperPane->updateScreenView();
    mUpperPane->forceUpdate();
    mLowerPane->updateScreenView();
    mLowerPane->forceUpdate();
}

void TConsole::setProfileName(const QString& newName)
{
    mProfileName = newName;
}

void TConsole::dragEnterEvent(QDragEnterEvent* e)
{
    if (e->mimeData()->hasUrls() || e->mimeData()->hasText()) {
        // Use ctrl key to decide if action is link or copy
        // CopyAction corresponds to installing dropped file as a package
        // LinkAction corresponds to installing dropped file as a module
        Qt::KeyboardModifiers modifiers = e->modifiers();
        if (modifiers & Qt::ControlModifier) {
            e->setDropAction(Qt::LinkAction);
        } else {
            e->setDropAction(Qt::CopyAction);
        }
        e->accept();
    }
}

void TConsole::dragMoveEvent(QDragMoveEvent* e)
{
    if (e->mimeData()->hasUrls() || e->mimeData()->hasText()) {
        // Use ctrl key to decide if action is link or copy
        // CopyAction corresponds to installing dropped file as a package
        // LinkAction corresponds to installing dropped file as a module
        Qt::KeyboardModifiers modifiers = e->modifiers();
        if (modifiers & Qt::ControlModifier) {
            e->setDropAction(Qt::LinkAction);
        } else {
            e->setDropAction(Qt::CopyAction);
        }
        e->accept();
    }
}

//https://amin-ahmadi.com/2016/01/04/qt-drag-drop-files-images/
void TConsole::dropEvent(QDropEvent* e)
{
    for (const auto& url : e->mimeData()->urls()) {
        const QString fname = url.toLocalFile();
        const QFileInfo info(fname);
        if (info.exists()) {
            QPoint pos = e->position().toPoint();
            TEvent mudletEvent{};
            mudletEvent.mArgumentList.append(QLatin1String("sysDropEvent"));
            mudletEvent.mArgumentList.append(fname);
            mudletEvent.mArgumentList.append(info.suffix().trimmed());
            mudletEvent.mArgumentList.append(QString::number(pos.x()));
            mudletEvent.mArgumentList.append(QString::number(pos.y()));
            mudletEvent.mArgumentList.append(mConsoleName);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            mpHost->raiseEvent(mudletEvent);
        }
    }
    if (e->mimeData()->hasText()) {
        if (const QUrl url(e->mimeData()->text()); url.isValid()) {
            QPoint pos = e->position().toPoint();
            TEvent mudletEvent{};
            mudletEvent.mArgumentList.append(QLatin1String("sysDropUrlEvent"));
            mudletEvent.mArgumentList.append(url.toString());
            mudletEvent.mArgumentList.append(url.scheme());
            mudletEvent.mArgumentList.append(QString::number(pos.x()));
            mudletEvent.mArgumentList.append(QString::number(pos.y()));
            mudletEvent.mArgumentList.append(mConsoleName);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
            mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
            mpHost->raiseEvent(mudletEvent);
        }
    }
}

// This is also called from the TTextEdit mouse(Press|Release)Event()s:
void TConsole::raiseMudletMousePressOrReleaseEvent(QMouseEvent* event, const bool isPressEvent)
{
    if (mType & (CentralDebugConsole | ErrorConsole)) {
        return;
    }

    mpHost->raiseWindowMouseEvent(mConsoleName, *event, isPressEvent);

    // Focus this console's command line, not the "active" one
    // This ensures clicking on a console focuses its own command line
    if (mpCommandLine && mpCommandLine->isVisible()) {
        mpCommandLine->setFocus(Qt::MouseFocusReason);
        if (mpHost->mainConsoleView()) {
            mpHost->mainConsoleView()->recordActiveCommandLine(mpCommandLine);
        }
    } else if (mType == MainConsole) {
        // Main console always has its command line
        mpHost->mainConsoleView()->mpCommandLine->setFocus(Qt::MouseFocusReason);
        mpHost->mainConsoleView()->recordActiveCommandLine(mpHost->mainConsoleView()->mpCommandLine);
    } else {
        // Fallback to the old behavior for other cases
        mpHost->setFocusOnHostActiveCommandLine();
    }
}

void TConsole::mousePressEvent(QMouseEvent* event)
{
    raiseMudletMousePressOrReleaseEvent(event, true);
}

void TConsole::slot_adjustAccessibleNames()
{
    const bool multipleProfilesActive = (HostManager::self()->getHostCount() > 1);
    switch (mType) {
    case CentralDebugConsole:
        setAccessibleName(tr("Debug Console."));
        setAccessibleDescription(tr("Debug messages from all profiles are shown here."));
        if (mLowerPane->isVisible()) {
            //: accessibility-friendly name to describe the upper half of the Mudlet central debug window when you've scrolled up
            mUpperPane->setAccessibleName(tr("Central debug console past content."));
            //: accessibility-friendly name to describe the lower half of the Mudlet central debug when you've scrolled up
            mLowerPane->setAccessibleName(tr("Central debug console live content."));
        } else {
            //: accessibility-friendly name to describe the upper half of the Mudlet central debug window when it is not scrolled up
            mUpperPane->setAccessibleName(tr("Central debug console."));
            mLowerPane->setAccessibleName(QString());
        }
        return;
    case ErrorConsole:
        setAccessibleName(tr("Error Console in editor."));
        if (mLowerPane->isVisible()) {
            if (multipleProfilesActive) {
                //: accessibility-friendly name to describe the upper half of the Mudlet profile's editor error window when you've scrolled up, %1 is the name of the profile when more than one is loaded.
                mUpperPane->setAccessibleName(tr("Editor's error window for profile \"%1\", past content.").arg(mProfileName));
                //: accessibility-friendly name to describe the lower half of the Mudlet profile's editor error window when you've scrolled up, %1 is the name of the profile when more than one is loaded.
                mLowerPane->setAccessibleName(tr("Editor's error window for profile \"%1\", live content.").arg(mProfileName));
            } else {
                //: accessibility-friendly name to describe the upper half of the Mudlet profile's editor error window when you've scrolled up and only one profile is loaded.
                mUpperPane->setAccessibleName(tr("Editor's error window past content."));
                //: accessibility-friendly name to describe the lower half of the Mudlet profile's editor error window when you've scrolled up and only one profile is loaded.
                mLowerPane->setAccessibleName(tr("Editor's error window live content."));
            }
            setAccessibleDescription(tr("Error messages for the \"%1\" profile are shown here in the editor.").arg(mProfileName));
        } else {
            if (multipleProfilesActive) {
                //: accessibility-friendly name to describe the upper half of the Mudlet profile's editor error window when it is not scrolled up, %1 is the name of the profile when more than one is loaded.
                mUpperPane->setAccessibleName(tr("Editor's error window for profile \"%1\".").arg(mProfileName));
            } else {
                //: accessibility-friendly name to describe the upper half of the Mudlet profile's editor error window when it is not scrolled up and only one profile is loaded.
                mUpperPane->setAccessibleName(tr("Editor's error window"));
            }
            mLowerPane->setAccessibleName(QString());
            setAccessibleDescription(tr("Error messages are shown here in the editor."));
        }
        return;
    case MainConsole: {
        setAccessibleDescription(tr("Game content is shown here. It may contain subconsoles and a mapper window."));
        if (multipleProfilesActive) {
            setAccessibleName(tr("Main Window for \"%1\" profile.").arg(mProfileName));
        } else {
            setAccessibleName(tr("Main Window."));
        }
        // Whichever view shows the console is the one a screen reader meets
        QWidget* pUpper = documentShown() ? static_cast<QWidget*>(mpDocument->upper()) : mUpperPane;
        QWidget* pLower = documentShown() ? static_cast<QWidget*>(mpDocument->lower()) : mLowerPane;
        if (pLower->isVisible()) {
            if (multipleProfilesActive) {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's main window when you've scrolled up, %1 is the name of the profile when more than one is loaded.
                pUpper->setAccessibleName(tr("Profile \"%1\" main window past content.").arg(mProfileName));
                //: accessibility-friendly name to describe the lower half of a Mudlet profile's main window when you've scrolled up, %1 is the name of the profile when more than one is loaded.
                pLower->setAccessibleName(tr("Profile \"%1\" main window live content.").arg(mProfileName));
            } else {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's main window when you've scrolled up and only one profile is loaded.
                pUpper->setAccessibleName(tr("Profile main window past content."));
                //: accessibility-friendly name to describe the lower half of a Mudlet profile's main window when you've scrolled up and only one profile is loaded.
                pLower->setAccessibleName(tr("Profile main window live content."));
            }
        } else {
            if (multipleProfilesActive) {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's main window when it is not scrolled up, %1 is the name of the profile when more than one is loaded.
                pUpper->setAccessibleName(tr("Profile \"%1\" main window.").arg(mProfileName));
            } else {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's main window when it is not scrolled up and only one profile is loaded.
                pUpper->setAccessibleName(tr("Profile main window."));
            }
            pLower->setAccessibleName(QString());
        }
        return;
    }
    case SubConsole:
        if (multipleProfilesActive) {
            setAccessibleName(tr("Embedded window \"%1\" for \"%2\" profile.").arg(mConsoleName, mProfileName));
        } else {
            setAccessibleName(tr("Embedded window \"%1\".").arg(mConsoleName));
        }
        setAccessibleDescription(tr("Game content or locally generated text may be sent here."));
        if (mLowerPane->isVisible()) {
            if (multipleProfilesActive) {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's sub-console window when you've scrolled up, %1 is the name of the profile when more than one is loaded and %2 is the name of the window.
                mUpperPane->setAccessibleName(tr("Profile \"%1\" embedded window \"%2\" past content.").arg(mProfileName, mConsoleName));
                //: accessibility-friendly name to describe the lower half of a Mudlet profile's sub-console window when you've scrolled up, %1 is the name of the profile when more than one is loaded and %2 is the name of the window.
                mLowerPane->setAccessibleName(tr("Profile \"%1\" embedded window \"%2\" live content.").arg(mProfileName, mConsoleName));
            } else {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's sub-console window when you've scrolled up, %1 is the name of the window.
                mUpperPane->setAccessibleName(tr("Profile embedded window \"%1\" past content.").arg(mConsoleName));
                //: accessibility-friendly name to describe the lower half of a Mudlet profile's sub-console window when you've scrolled up, %1 is the name of the window.
                mLowerPane->setAccessibleName(tr("Profile embedded window \"%1\" live content.").arg(mConsoleName));
            }
        } else {
            if (multipleProfilesActive) {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's sub-console window when it is not scrolled up, %1 is the name of the profile when more than one is loaded and %2 is the name of the window.
                mUpperPane->setAccessibleName(tr("Profile \"%1\" embedded window \"%2\".").arg(mProfileName, mConsoleName));
            } else {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's sub-console window when it is not scrolled up, %1 is the name of the window.
                mUpperPane->setAccessibleName(tr("Profile embedded window \"%1\".").arg(mConsoleName));
            }
            mLowerPane->setAccessibleName(QString());
        }
        return;
    case UserWindow:
        if (multipleProfilesActive) {
            setAccessibleName(tr("User window \"%1\" for \"%2\" profile.").arg(mConsoleName, mProfileName));
        } else {
            setAccessibleName(tr("User window \"%1\".").arg(mConsoleName));
        }
        setAccessibleDescription(
                tr("Game content or locally generated text may be sent to this window that may be floated away from the Mudlet application or docked within the main application window."));
        if (mLowerPane->isVisible()) {
            if (multipleProfilesActive) {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's floating/dockable user window when you've scrolled up, %1 is the name of the profile when more than one is loaded and %2 is the name of the window.
                mUpperPane->setAccessibleName(tr("Profile \"%1\" user window \"%2\" past content.").arg(mProfileName, mConsoleName));
                //: accessibility-friendly name to describe the lower half of a Mudlet profile's floating/dockable user window window when you've scrolled up, %1 is the name of the profile when more than one is loaded and %2 is the name of the window.
                mLowerPane->setAccessibleName(tr("Profile \"%1\" user window \"%2\" live content.").arg(mProfileName, mConsoleName));
            } else {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's sub-console window when you've scrolled up, %1 is the name of the window.
                mUpperPane->setAccessibleName(tr("Profile user window \"%1\" past content.").arg(mConsoleName));
                //: accessibility-friendly name to describe the lower half of a Mudlet profile's sub-console window when you've scrolled up, %1 is the name of the window.
                mLowerPane->setAccessibleName(tr("Profile user window \"%1\" live content.").arg(mConsoleName));
            }
        } else {
            if (multipleProfilesActive) {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's floating/dockable user window window when it is not scrolled up, %1 is the name of the profile when more than one is loaded and %2 is the name of the window.
                mUpperPane->setAccessibleName(tr("Profile \"%1\" user window \"%2\".").arg(mProfileName, mConsoleName));
            } else {
                //: accessibility-friendly name to describe the upper half of a Mudlet profile's floating/dockable user window window when it is not scrolled up, %1 is the name of the window.
                mUpperPane->setAccessibleName(tr("Profile user window \"%1\".").arg(mConsoleName));
            }
            mLowerPane->setAccessibleName(QString());
        }
        return;
    case Buffer:
        // This is not a visible thing so is not accessible to screen readers
        return;
    case UnknownType:
        // Should never be used -  and since we have now handled ALL enum values
        // we do not need a "default:" entry
        Q_UNREACHABLE();
    }
}

void TConsole::mouseReleaseEvent(QMouseEvent* event)
{
    raiseMudletMousePressOrReleaseEvent(event, false);
}

void TConsole::slot_changeControlCharacterHandling(const ControlCharacterMode mode)
{
    if (mControlCharacter != mode) {
        mControlCharacter = mode;
        refreshView();
    }
}

void TConsole::setProxyForFocus(TCommandLine* pCommandLine)
{
    if (mType == MainConsole) {
        // Update all focus proxies to the main command line
        setFocusProxy(pCommandLine);
        mUpperPane->setFocusProxy(pCommandLine);
        mLowerPane->setFocusProxy(pCommandLine);
        if (mpDocument) {
            mpDocument->upper()->setFocusProxy(pCommandLine);
            mpDocument->lower()->setFocusProxy(pCommandLine);
        }
        // The hidden-input box when it stands in, or a screen reader may speak typed characters
        QWidget* pFocusTarget = (pCommandLine && pCommandLine->focusProxy()) ? pCommandLine->focusProxy() : pCommandLine;
        // Not when the focus has gone on to a script button, which Qt announces itself
        if (!qobject_cast<TLabel*>(QApplication::focusWidget())) {
            QAccessibleEvent event(pFocusTarget, QAccessible::Focus);
            QAccessible::updateAccessibility(&event);
        }
    } else if (mType == UserWindow) {
        if (pCommandLine && pCommandLine->isVisible()) {
            // Update all focus proxies to the UserWindow's command line
            setFocusProxy(pCommandLine);
            mUpperPane->setFocusProxy(pCommandLine);
            mLowerPane->setFocusProxy(pCommandLine);
            QAccessibleEvent event(pCommandLine, QAccessible::Focus);
            QAccessible::updateAccessibility(&event);
        } else {
            // Revert to main console's command line
            setFocusProxy(mpHost->mainConsoleView()->mpCommandLine);
            mUpperPane->setFocusProxy(mpHost->mainConsoleView()->mpCommandLine);
            mLowerPane->setFocusProxy(mpHost->mainConsoleView()->mpCommandLine);
            QAccessibleEvent event(mpHost->mainConsoleView()->mpCommandLine, QAccessible::Focus);
            QAccessible::updateAccessibility(&event);
        }
    } else if (mType == SubConsole) {
        if (pCommandLine && pCommandLine->isVisible()) {
            // Update all focus proxies to the SubConsole's command line
            setFocusProxy(pCommandLine);
            mUpperPane->setFocusProxy(pCommandLine);
            mLowerPane->setFocusProxy(pCommandLine);
            QAccessibleEvent event(pCommandLine, QAccessible::Focus);
            QAccessible::updateAccessibility(&event);
        } else {
            // Need to search ancestors to find the TConsole that this one
            // is inserted into - and if it has a TCommandLine
            auto parentConsole = parentTConsole(this);
            if (!parentConsole.isNull() && parentConsole->mpCommandLine && parentConsole->mpCommandLine->isVisible()) {
                // TBH We ought to also check for any added TCommandLine but
                // that can wait for a future development...
                setFocusProxy(parentConsole->mpCommandLine);
                mUpperPane->setFocusProxy(parentConsole->mpCommandLine);
                mLowerPane->setFocusProxy(parentConsole->mpCommandLine);
                QAccessibleEvent event(parentConsole->mpCommandLine, QAccessible::Focus);
                QAccessible::updateAccessibility(&event);
            } else {
                // Somehow that has failed so fall back to the main console
                setFocusProxy(mpHost->mainConsoleView()->mpCommandLine);
                mUpperPane->setFocusProxy(mpHost->mainConsoleView()->mpCommandLine);
                mLowerPane->setFocusProxy(mpHost->mainConsoleView()->mpCommandLine);
                QAccessibleEvent event(mpHost->mainConsoleView()->mpCommandLine, QAccessible::Focus);
                QAccessible::updateAccessibility(&event);
            }
        }
    }
}

TCaretPane* TConsole::caretPane() const
{
    if (documentShown()) {
        return mpDocument->upper();
    }
    return mUpperPane;
}

// At present this only supports/works on the main console
void TConsole::setCaretMode(bool enabled)
{
    TCaretPane* pPane = caretPane();
    QWidget* pWidget = pPane->widget();
    if (!documentShown()) {
        mUpperPane->updateCaret();
        mLowerPane->updateCaret();
    }

    if (enabled) {
        pPane->caret().initialize();
        // Remove the focusProxy before setting the focusPolicy otherwise
        // the Policy gets sent to the Proxy!
        pWidget->setFocusProxy(nullptr);
        // This adds TabFocus to the otherwise used ClickFocus:
        pWidget->setFocusPolicy(Qt::StrongFocus);
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
        // windows & linux don't move keyboard focus to the main window without this
        pWidget->setFocus(Qt::MouseFocusReason);
        pWidget->grabKeyboard();

        QAccessibleEvent event(pWidget, QAccessible::Focus);
        QAccessible::updateAccessibility(&event);
#endif
        // The overload without an argument uses Qt::OtherFocusReason according
        // to the Qt source code:
        pWidget->setFocus();
    } else {
#if defined(Q_OS_WINDOWS) || defined(Q_OS_LINUX)
        // NVDA breaks focus reset, so do it on a timer
        QTimer::singleShot(0ms, this, [pGrabber = QPointer<QWidget>(pWidget)]() {
            if (pGrabber) {
                pGrabber->releaseKeyboard();
            }
        });
#endif
        Q_ASSERT_X(!pWidget->focusProxy(), "TConsole:setCaretMode(false) FAIL", "About to set a focusPolicy but there is a focusProxy in place that will get it instead!");
        pWidget->setFocusPolicy(Qt::ClickFocus);
        setProxyForFocus(mpCommandLine);
        // Only the caret gives a link focus, so the link it was on stops showing it
        buffer.setFocusedLink(0);
        // Carefull - if there is a FocusProxy for this element then IT gets the policy
    }
}

void TConsole::setSearchOptions(const enums::BufferSearchOptions optionsState)
{
    mSearchOptions = optionsState;
    mpAction_searchCaseSensitive->setChecked(optionsState & enums::BufferSearchOptionCaseSensitive);
}

void TConsole::slot_toggleSearchCaseSensitivity(const bool state)
{
    if ((mSearchOptions & enums::BufferSearchOptionCaseSensitive) != state) {
        mSearchOptions = (mSearchOptions & ~(enums::BufferSearchOptionCaseSensitive)) | (state ? enums::BufferSearchOptionCaseSensitive : enums::BufferSearchOptionNone);
        mpHost->mBufferSearchOptions = mSearchOptions;
    }
}

void TConsole::setF3SearchEnabled(const bool enabled)
{
    if (mType != MainConsole) {
        // Don't do anything if we are NOT the main console:
        return;
    }

    if (mF3SearchEnabled == enabled) {
        // Don't do anything if the stored setting already matches the wanted one
        return;
    }

    mF3SearchEnabled = enabled;
    if (mF3SearchEnabled) {
        // Create F3/Shift+F3 shortcuts for search navigation if needed
        if (mpSearchNextShortcut.isNull()) {
            mpSearchNextShortcut = new QShortcut(QKeySequence(Qt::Key_F3), this);
        }
        if (mpSearchPrevShortcut.isNull()) {
            mpSearchPrevShortcut = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3), this);
        }
        connect(mpSearchNextShortcut, &QShortcut::activated, this, &TConsole::slot_searchBufferDown, Qt::UniqueConnection);
        connect(mpSearchPrevShortcut, &QShortcut::activated, this, &TConsole::slot_searchBufferUp, Qt::UniqueConnection);

        // A package is refused a key Mudlet already holds, but nothing runs
        // that check the other way round: the search is switched on long after
        // a package took F3, and Qt then disables both, leaving the player two
        // dead keys and only a line on the debug console to say why. The
        // duplicate is still accepted - the player's own setting is not the one
        // to turn down - which is what the shortcuts preferences page does for
        // the same clash, and like it, the only thing owed is saying so.
        for (const QKeySequence& sequence : {QKeySequence(Qt::Key_F3), QKeySequence(Qt::SHIFT | Qt::Key_F3)}) {
            const QStringList holders = mudlet::self()->addonCommandsUsingShortcut(sequence, mpHost);
            if (holders.isEmpty()) {
                continue;
            }
            //: Warning posted to the profile when the buffer search is switched on while an add-on command already holds its key. %1 is a key such as "F3", %2 a comma separated list of the commands holding it.
            mpHost->postMessage(tr("[ WARN ]  - %1 is used by the buffer search and by %2, so neither will work until one of them is changed.")
                                        .arg(sequence.toString(QKeySequence::NativeText), holders.join(qsl(", "))));
        }
    } else {
        // Disabled as well as deleted: deleteLater() leaves the shortcut a
        // child of this console until the event loop turns, and anything
        // asking what currently holds F3 - an addon command wanting it, say -
        // would be told the search still does.
        //
        // Forgotten as well as disabled: a QPointer to an object that is only
        // scheduled for deletion is not yet null, so switching the search off
        // and straight back on would find these and reuse them, reconnecting to
        // a shortcut the event loop is about to destroy. The search would then
        // report itself on with no F3 at all, and the guard above this branch
        // would refuse to build another.
        if (!mpSearchNextShortcut.isNull()) {
            disconnect(mpSearchNextShortcut, &QShortcut::activated, this, &TConsole::slot_searchBufferDown);
            mpSearchNextShortcut->setEnabled(false);
            mpSearchNextShortcut->deleteLater();
            mpSearchNextShortcut.clear();
        }
        if (!mpSearchPrevShortcut.isNull()) {
            disconnect(mpSearchPrevShortcut, &QShortcut::activated, this, &TConsole::slot_searchBufferUp);
            mpSearchPrevShortcut->setEnabled(false);
            mpSearchPrevShortcut->deleteLater();
            mpSearchPrevShortcut.clear();
        }
    }
}

void TConsole::slot_clearSearchResults()
{
    buffer.clearSearchHighlights();
    mUpperPane->forceUpdate();
    mLowerPane->forceUpdate();
    if (documentShown()) {
        mpDocument->forceUpdate();
    }
}

// forceUpdate() rather than update(): a plain repaint is served from the pane's
// cached screen pixmap, which still holds the text just concealed. The panes are
// only null in the constructor window, before they are built.
void TConsole::slot_hyperlinkVisibilityChanged()
{
    // A concealment can take a whole line out of the middle of the buffer, with no other signal
    if (documentShown()) {
        mpDocument->contentEdited();
    }
    if (mUpperPane) {
        mUpperPane->forceUpdate();
    }
    if (mLowerPane) {
        mLowerPane->forceUpdate();
    }
}

void TConsole::handleLinesOverflowEvent(const int lineCount)
{
    if (mType & ~(UserWindow | SubConsole)) {
        // It isn't a type that we need to worry about the number of lines of
        // text in it:
        return;
    }

    if (mScrollingEnabled) {
        // It is capable of scrolling so a "text overflow" is not a concern:
        return;
    }

    const int linesSpare = mUpperPane->getRowCount() - lineCount;
    if (linesSpare >= 0) {
        // There IS space for all the lines
        return;
    }

    // Else we do have an overflow situation so let's raise an event for it:
    TEvent sysWindowOverflow{};
    sysWindowOverflow.mArgumentList.append(QLatin1String("sysWindowOverflowEvent"));
    sysWindowOverflow.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    sysWindowOverflow.mArgumentList.append(mConsoleName);
    sysWindowOverflow.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    sysWindowOverflow.mArgumentList.append(QString::number(-linesSpare));
    sysWindowOverflow.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    mpHost->raiseEvent(sysWindowOverflow);
}

void TConsole::clearSplit()
{
    if (documentShown()) {
        mpDocument->clearSplit();
        return;
    }
    mLowerPane->mCursorY = buffer.size();
    mLowerPane->hide();
    buffer.mCursorY = buffer.size();
    mUpperPane->mCursorY = buffer.size();
    mUpperPane->mCursorX = 0;
    mUpperPane->mIsTailMode = true;
    mUpperPane->updateScreenView();
    mUpperPane->forceUpdate();
}

void TConsole::raiseMudletResizeEvent()
{
    // Held while Qt restores the layout, as in resizeEvent(), and measured when delivered
    if (mudlet* const app = mudlet::self(); app && app->restoringLayout()) {
        app->callAfterLayoutRestore(this, [this]() {
            raiseMudletResizeEvent();
        });
        return;
    }

    // Hiding the TConsole - particularly the main one, multiview is not active
    // and the profile is being switched away from causes a zero column count
    // even though the TConsole is not actually resized - so don't raise the
    // Mudlet TEvent in that case:
    auto characterDimensions = documentShown() ? mpDocument->upper()->nominalGridSize() : QSize(mUpperPane->getColumnCount(), mUpperPane->getRowCount());
    if (!characterDimensions.width()) {
        return;
    }

    // Showing, Hiding and then Showing the console will produce three resize
    // events - whilst the prior step will prevent this method from generating
    // and event for the hiding one the two successive showing ones will
    // still get to here - so we also need to check that there HAS been an
    // actual change in the dimensions or the columns the timestamps take - and
    // abort if there hasn't:
    const int timeStampWidth = showTimeStamps() ? TBuffer::smTimeStampFormat.size() : 0;
    if (mDimensions == characterDimensions && mReportedTimeStampWidth == timeStampWidth) {
        return;
    }
    mDimensions = characterDimensions;
    mReportedTimeStampWidth = timeStampWidth;

    TEvent mudletEvent{};
    mudletEvent.mArgumentList.append(qsl("sysConsoleSizeChanged"));
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mudletEvent.mArgumentList.append(mConsoleName);
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mudletEvent.mArgumentList.append(QString::number(characterDimensions.width()));
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    mudletEvent.mArgumentList.append(QString::number(characterDimensions.height()));
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    mudletEvent.mArgumentList.append(QString::number(timeStampWidth));
    mudletEvent.mArgumentTypeList.append(ARGUMENT_TYPE_NUMBER);
    mpHost->raiseEvent(mudletEvent);
}

void TConsole::slot_toggleTimeStamps(const bool state)
{
    if (mType == TConsole::MainConsole) {
        // Host saves the choice for the next load, then has this view apply it
        mpHost->setWindowTimeStamps(qsl("main"), state);
        return;
    }
    if (mpModel->mShowTimeStamps == state) {
        return;
    }

    mpModel->mShowTimeStamps = state;
    applyTimeStamps();
}

void TConsole::applyTimeStamps()
{
    const bool state = mpModel->mShowTimeStamps;
    if (mType == TConsole::MainConsole) {
        if (timeStampButton->isChecked() != state) {
            // using this will NOT cause the QAbstractButton::checked signal
            // to be raised - which is why we use that rather than the
            // QAbstractButton::toggled one
            timeStampButton->setChecked(state);
        }
    }

    // These hardly do anything now - just forces a redraw
    mUpperPane->toggleTimeStamps(state);
    mLowerPane->toggleTimeStamps(state);
    if (documentShown()) {
        mpDocument->restyle();
    }

    if (mType == TConsole::MainConsole) {
        // Update and send out the NAWS data:
        mpHost->updateDisplayDimensions();
    }

    if (mType & (TConsole::MainConsole | TConsole::UserWindow | TConsole::SubConsole)) {
        // A hidden pane has yet to take any resize it is owed, so showEvent() reports instead
        if (isVisible()) {
            raiseMudletResizeEvent();
        } else {
            mTimeStampReportPending = true;
        }
    }
}

void TConsole::slot_saveCommandSearchSettings()
{
    mpHost->writeProfileIniData(qsl("MainConsole/CommandSearchSplitterState"), QString::fromLatin1(commandSplitter->saveState().toBase64()));
}

void TConsole::restoreCommandSearchSettings()
{
    const QString profileState = mpHost->readProfileIniData(qsl("MainConsole/CommandSearchSplitterState"));
    if (!profileState.isEmpty()) {
        commandSplitter->restoreState(QByteArray::fromBase64(profileState.toLatin1()));
        return;
    }

    // Mudlet once kept one position for every profile; it is the best guess for a profile yet to have its own
    QSettings* pQSettings = MudletApp::getQSettings();
    if (!pQSettings) {
        return;
    }

    commandSplitter->restoreState(pQSettings->value(qsl("commandSearchSplitterState")).toByteArray());
}

/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2015-2016, 2019-2020, 2022, 2026 by Stephen Lyons       *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2026 by Ethan Hussong - ethan@ethanhussong.com          *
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


#include "dlgMapper.h"

#include "Host.h"
#include "MudletApp.h"
#include "TCommandLine.h"
#include "TConsole.h"
#include "TMainConsole.h"
#include "TMap.h"
#include "TRoomDB.h"
#include "mapInfoContributorManager.h"
#include "mudlet.h"
#include "uiDesign.h"

#include <QApplication>
#include <QCursor>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyleHints>
#include <QTimer>
#include <QVBoxLayout>

using namespace std::chrono_literals;

dlgMapper* TMap::mapper() const
{
    return mpMapper.data();
}

void TMap::setMapper(dlgMapper* pMapper)
{
    mpMapper = pMapper;
    mpMapViewFrontend = pMapper;
    mpMapViewObject = pMapper;
}

dlgMapper::dlgMapper(QWidget* parent, Host* pH, TMap* pM)
: QWidget(parent)
, mpMap(pM)
, mpHost(pH)
{
    setupUi(this);

#if defined(INCLUDE_3DMAPPER)
    QSurfaceFormat fmt = QSurfaceFormat::defaultFormat();
#ifndef NDEBUG
    fmt.setOption(QSurfaceFormat::DebugContext);
#endif
    fmt.setSamples(10);
    QSurfaceFormat::setDefaultFormat(fmt);
#endif
    mp2dMap->mpMap = pM;
    mp2dMap->mpHost = pH;
    // Have to do this here rather than in the T2DMap constructor because that
    // classes mpMap pointer is not initialised in its constructor.
    // Set up default player room markings:
    mp2dMap->setPlayerRoomStyle(mpMap->mPlayerRoomStyle);
    comboBox_showArea->setAreas(*mpMap->mpRoomDB, true);
    slot_toggleRoundRooms(mpHost->mBubbleMode);
    widget_3DControls->setVisible(false);
    widget_playerIconControls->setVisible(false);
    mp2dMap->mShowRoomID = mpHost->mShowRoomID;

    widget_panel->setVisible(mpHost->mShowPanel);
    connect(toolButton_shiftZup, &QAbstractButton::clicked, mp2dMap, &T2DMap::slot_shiftZup);
    connect(toolButton_shiftZdown, &QAbstractButton::clicked, mp2dMap, &T2DMap::slot_shiftZdown);
    connect(toolButton_mapperMenu, &QToolButton::clicked, this, &dlgMapper::slot_setupMapperMenu);
    connect(toolButton_saveWarning, &QToolButton::clicked, this, &dlgMapper::slot_showSaveWarningMenu);
    connect(mpMap, &TMap::signal_saveErrorChanged, this, &dlgMapper::slot_saveErrorChanged);
    connect(toolButton_togglePanel, &QAbstractButton::clicked, this, &dlgMapper::slot_togglePanel);
    connect(comboBox_showArea, qOverload<int>(&QComboBox::activated), this, &dlgMapper::slot_switchArea);
#if defined(INCLUDE_3DMAPPER)
    mIs3DMode = mpHost->mShow3DView;
    if (mpHost->mShow3DView) {
        // Defer 3D view initialization until widget is fully constructed and added to parent
        QTimer::singleShot(0ms, this, [this]() {
            slot_toggle3DView(true);
        });
    }
#endif

    // Explicitly set the font otherwise it changes between the Application and
    // the default System one as the mapper is docked and undocked!
    // Previous code set this to the main console one (before it was read from
    // the game save file, apparently) so it was actually the initial value
    // specified in the Host class. Revising the code to make it use the
    // selected font for the main console meant that all the controls at the
    // bottom took on that font which was glaringly inconsistent with the
    // overall GUI appearance - instead now it adopts the "default" application
    // font:
    setFont(qApp->font());
    mpMap->restore16ColorSet();

    if (mpHost) {
        qDebug() << "dlgMapper::dlgMapper(...) INFO constructor called, mpMap->mProfileName: " << mpMap->mProfileName;
        mp2dMap->init();
    } else {
        qDebug() << "dlgMapper::dlgMapper(...) INFO constructor called, mpHost is null";
    }
    connect(mpMap->mMapInfoContributorManager, &MapInfoContributorManager::signal_contributorsUpdated, this, &dlgMapper::slot_updateInfoContributors);
    slot_updateInfoContributors();

    setupEmptyStateOverlay();
    setupProgressOverlay();
    connect(mpMap, &TMap::signal_mmpMapLocationChanged, this, &dlgMapper::updateEmptyStateOverlay);
    if (mudlet::self()) {
        connect(mudlet::self(), &mudlet::signal_appearanceChanged, this, &dlgMapper::refreshColours);
    }
    if (auto* hints = QGuiApplication::styleHints()) {
        connect(hints, &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme) {
            refreshColours();
        });
    }
    connectMapCues();
    refreshColours();
    updateEmptyStateOverlay();
}

bool dlgMapper::drawsTheMap() const
{
    return mpMap && mpMap->mapper() == this;
}

void dlgMapper::connectMapCues()
{
    connect(mpMap, &TMap::signal_areaChanged, this, [this](int) {
#if defined(INCLUDE_3DMAPPER)
        if (glWidget && mpMap->mpM == glWidget) {
            glWidget->update();
        }
#endif
        if (drawsTheMap()) {
            mp2dMap->mNewMoveAction = true;
            mp2dMap->update();
        }
        updateEmptyStateOverlay();
    });
    connect(mpMap, &TMap::signal_mapperColoursChanged, this, [this]() {
        if (drawsTheMap()) {
            refreshColours();
            update3DView();
        }
    });
    connect(mpMap, &TMap::signal_roomDeleted, mp2dMap, &T2DMap::forgetDeletedRoom);
    connect(mpMap, &TMap::signal_labelScriptsDropped, mp2dMap, &T2DMap::forgetLabelScripts);
    connect(mpMap, &TMap::signal_mapCleared, this, [this]() {
        if (!drawsTheMap()) {
            return;
        }
        updateAreaComboBox();
        mp2dMap->mMultiSelectionListWidget.clear();
        mp2dMap->mMultiSelectionListWidget.hide();
    });
    connect(mpMap, &TMap::signal_mapLabelsChanged, this, [this]() {
        if (drawsTheMap()) {
            repaintMaps();
        }
    });
    connect(mpMap, &TMap::signal_mapLoaded, this, [this](const bool showPlayerArea) {
        if (!drawsTheMap()) {
            return;
        }
        mp2dMap->init();
        updateAreaComboBox();
        if (showPlayerArea) {
            resetAreaComboBoxToPlayerRoomArea();
        }
    });
    connect(mpMap, &TMap::signal_mapperShowRequested, this, [this]() {
        if (drawsTheMap()) {
            show();
        }
    });
    connect(mpMap, &TMap::signal_mapDownloadEnded, this, [this]() {
        if (drawsTheMap()) {
            updateEmptyStateOverlay();
        }
    });
    connect(mpMap, &TMap::signal_symbolCachesStale, this, [this]() {
        if (!drawsTheMap()) {
            return;
        }
        mp2dMap->flushSymbolPixmapCache();
        mp2dMap->update();
        update3DView();
        update();
    });
    connect(mpMap, &TMap::signal_playerRoomStyleChanged, this, [this]() {
        if (drawsTheMap()) {
            mp2dMap->setPlayerRoomStyle(mpMap->mPlayerRoomStyle);
            update3DView();
        }
    });
    connect(mpMap, &TMap::signal_areaListChanged, this, [this]() {
        if (drawsTheMap()) {
            updateAreaComboBox();
        }
    });
    connect(mpMap, &TMap::signal_areaRenamed, this, [this](const QString& oldName, const QString& newName) {
        if (!drawsTheMap()) {
            return;
        }
        const bool wasShown = oldName == comboBox_showArea->currentText();
        updateAreaComboBox();
        if (wasShown) {
            comboBox_showArea->setCurrentText(newName);
        }
    });
    connect(mpMap, &TMap::signal_playerAreaShowRequested, this, [this]() {
        if (drawsTheMap()) {
            resetAreaComboBoxToPlayerRoomArea();
        }
    });
    connect(mpMap, &TMap::signal_defaultAreaVisibilitySet, this, [this](const bool wasShown) {
        if (!drawsTheMap()) {
            return;
        }
        // The 2D map can be on the default area while the list leaves it out,
        // and then relisting cannot keep the list on it:
        if (!wasShown && mpMap->getDefaultAreaShown() && mp2dMap->mAreaID == -1) {
            comboBox_showArea->setCurrentText(mpMap->getDefaultAreaName());
        }
        mp2dMap->repaint();
        update();
    });
    connect(mpMap, &TMap::signal_mapInfoContributorsChanged, this, [this]() {
        if (drawsTheMap()) {
            slot_updateInfoContributors();
        }
    });
    connect(mpMap, &TMap::signal_mapRepaintRequested, this, [this]() {
        if (drawsTheMap()) {
            repaintMaps();
        }
    });
    connect(mpMap, &TMap::signal_mapperSettingChanged, this, [this](const TMap::MapperSetting setting) {
        if (!drawsTheMap()) {
            return;
        }
        switch (setting) {
        case TMap::MapperSetting::RoomSize:
            mp2dMap->setRoomSize(mpHost->mRoomSize);
            mp2dMap->update();
            break;
        case TMap::MapperSetting::ExitSize:
            mp2dMap->setExitSize(mpHost->mLineSize);
            repaintMaps();
            break;
        case TMap::MapperSetting::BorderSize:
            mp2dMap->setBorderSize(mpHost->mRoomBorderSize);
            break;
        case TMap::MapperSetting::RoundRooms:
            slot_toggleRoundRooms(mpHost->mBubbleMode);
            break;
        case TMap::MapperSetting::ShowRoomIds:
            slot_setShowRoomIds(mpHost->mShowRoomID);
            break;
        case TMap::MapperSetting::ShowGrid:
            slot_setShowGrid(mpHost->mMapperShowGrid);
            break;
        case TMap::MapperSetting::Style:
            update3DView();
            break;
        case TMap::MapperSetting::BackgroundColor:
            repaintMaps();
            break;
        }
    });
}

static QFrame* createOverlayFrame(QWidget* parent, const QString& objectName)
{
    auto* frame = new QFrame(parent);
    frame->setObjectName(objectName);
    frame->setAutoFillBackground(true);
    frame->setFrameShape(QFrame::StyledPanel);
    frame->setStyleSheet(qsl("QFrame#%1 {"
                             " background-color: palette(window);"
                             " border: 1px solid palette(mid);"
                             " border-radius: 8px;"
                             "}")
                                 .arg(objectName));
    return frame;
}

namespace {
const QMargins scmOverlayMargins{20, 16, 20, 16};
constexpr int scmOverlaySpacing = 10;
const QMargins scmTightOverlayMargins{4, 4, 4, 4};
constexpr int scmTightOverlaySpacing = 4;
} // namespace

// A word-wrapped label needs more lines at a narrower width than its size hint was worked out for
static int overlayHeightAt(const QFrame* overlay, const int width)
{
    return overlay->hasHeightForWidth() ? overlay->heightForWidth(width) : overlay->sizeHint().height();
}

// Centered, and never above or left of the map. In a map too small for it the margins and spacing tighten first,
// then droppable goes; what still does not fit runs off the bottom and right, so the first buttons stay reachable.
static void centerOverlayIn(QFrame* overlay, QWidget* parent, int minWidth, QWidget* droppable = nullptr)
{
    if (!overlay || !parent || !overlay->layout()) {
        return;
    }
    QLayout* layout = overlay->layout();
    QSize size;
    const int steps = droppable ? 3 : 2;
    for (int step = 0; step < steps; ++step) {
        layout->setContentsMargins(step ? scmTightOverlayMargins : scmOverlayMargins);
        layout->setSpacing(step ? scmTightOverlaySpacing : scmOverlaySpacing);
        const bool compact = step > 0;
        if (overlay->property("compact").toBool() != compact) {
            overlay->setProperty("compact", compact);
            uiDesign::repolish(overlay);
            for (QPushButton* pBtn : overlay->findChildren<QPushButton*>()) {
                uiDesign::repolish(pBtn);
            }
            layout->invalidate();
        }
        if (droppable && droppable->isHidden() != (step == 2)) {
            droppable->setHidden(step == 2);
            layout->invalidate();
        }
        const int wanted = qMax(overlay->sizeHint().width(), minWidth);
        // Not narrower than its buttons' text, even where that is wider than the map
        const int width = qMax(overlay->minimumSizeHint().width(), qMin(wanted, parent->width() - 20));
        size = QSize(width, overlayHeightAt(overlay, width));
        if (size.width() <= parent->width() && size.height() <= parent->height()) {
            break;
        }
    }
    overlay->setGeometry(qMax(0, (parent->width() - size.width()) / 2), qMax(0, (parent->height() - size.height()) / 2), size.width(), size.height());
}

// Set explicitly, or the mapper inherits mpConsole->mpMainFrame's palette.
void dlgMapper::refreshColours()
{
    if (mRefreshingColours) {
        return;
    }
    mRefreshingColours = true;
    const auto resetGuard = qScopeGuard([this]() {
        mRefreshingColours = false;
    });

    const QPalette appPalette = QApplication::palette();
    if (palette() != appPalette) {
        setPalette(appPalette);
    }

    refreshChromeColours();
}

void dlgMapper::refreshChromeColours()
{
    const QPalette appPalette = QApplication::palette();
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor panelTextInk = uiDesign::readableOn(tokens.page, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
    const QColor panelMutedInk = uiDesign::readableOn(tokens.page, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);

    // Style widget_panel via QPalette rather than a parent QStyleSheet so compact 20px controls
    // keep their geometry and comboBox_showArea updates do not trigger QStyleSheetStyle re-layouts
    // that shrink mp2dMap.
    if (widget_panel) {
        QPalette panelPalette = appPalette;
        panelPalette.setColor(QPalette::Window, tokens.page);
        panelPalette.setColor(QPalette::WindowText, panelMutedInk);
        panelPalette.setColor(QPalette::Base, tokens.field);
        panelPalette.setColor(QPalette::Text, panelTextInk);
        panelPalette.setColor(QPalette::Button, tokens.card);
        panelPalette.setColor(QPalette::ButtonText, panelTextInk);
        panelPalette.setColor(QPalette::Mid, tokens.border);
        panelPalette.setColor(QPalette::Highlight, tokens.accent);
        panelPalette.setColor(QPalette::HighlightedText, uiDesign::readableOn(tokens.accent, tokens.text, tokens.page, uiDesign::scmTextMinimumRatio));
        if (widget_panel->palette() != panelPalette) {
            widget_panel->setAutoFillBackground(true);
            widget_panel->setPalette(panelPalette);
        }
    }

    const auto styleOverlay = [&tokens](QFrame* pOverlay) {
        if (!pOverlay) {
            return;
        }
        const QColor cardInk = uiDesign::readableOn(tokens.card, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
        const QString sel = qsl("QFrame#%1").arg(pOverlay->objectName());
        const QString sheet = uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(pOverlay), sel)
                              + qsl("%1 { background-color: %2; border: 1px solid %3; border-radius: %4px; }"
                                    "%1 QLabel { color: %5; background: transparent; }"
                                    "%1[compact=\"true\"] QPushButton { padding: 1px 4px; min-height: 0px; }"
                                    "%1[compact=\"true\"] QPushButton:focus { padding: 0px 3px; }")
                                        .arg(sel, tokens.card.name(), tokens.border.name(), QString::number(uiDesign::scmRadiusPanel), cardInk.name());
        if (pOverlay->styleSheet() != sheet) {
            pOverlay->setStyleSheet(sheet);
            uiDesign::keepClickFocusOffControls(pOverlay);
        }
    };
    styleOverlay(mpEmptyStateOverlay);
    styleOverlay(mpProgressOverlay);
}

// Under "follow the system" a system theme change emits no signal_appearanceChanged;
// style and palette changes are the only notice. PaletteChange alone leaves this
// widget's own palette untouched so explicit palette overrides stay intact until
// refreshColours() runs.
void dlgMapper::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (mRefreshingColours || !mpEmptyStateOverlay) {
        return;
    }
    const auto type = event->type();
    if (type == QEvent::ApplicationPaletteChange || type == QEvent::StyleChange || type == QEvent::ThemeChange) {
        refreshColours();
    } else if (type == QEvent::PaletteChange) {
        mRefreshingColours = true;
        const auto resetGuard = qScopeGuard([this]() {
            mRefreshingColours = false;
        });
        refreshChromeColours();
    }
}

void dlgMapper::setupEmptyStateOverlay()
{
    mpEmptyStateOverlay = createOverlayFrame(mp2dMap, qsl("emptyStateOverlay"));

    //: Empty-state text shown in the mapper when the profile has no local map yet.
    mpEmptyStateLabel = new QLabel(tr("No map yet for this profile."), mpEmptyStateOverlay);
    mpEmptyStateLabel->setAlignment(Qt::AlignCenter);
    mpEmptyStateLabel->setWordWrap(true);

    //: Button in the mapper empty-state. Downloads a shared map offered by the game server via MMP.
    mpEmptyStateDownloadButton = new QPushButton(tr("Download from game"), mpEmptyStateOverlay);
    mpEmptyStateDownloadButton->setProperty(uiDesign::scmProp_primaryButton, true);
    mpEmptyStateDownloadButton->setDefault(true);
    mpEmptyStateDownloadButton->setAutoDefault(true);

    //: Button in the mapper empty-state. Opens a file dialog to load a .dat/.json/.xml map saved on disk.
    auto* loadFileButton = new QPushButton(tr("Load map..."), mpEmptyStateOverlay);
    loadFileButton->setAutoDefault(false);

    //: Button in the mapper empty-state. Dismisses the prompt so the user can map from scratch.
    auto* startBlankButton = new QPushButton(tr("Create new map"), mpEmptyStateOverlay);
    startBlankButton->setAutoDefault(false);

    auto* layout = new QVBoxLayout(mpEmptyStateOverlay);
    layout->setContentsMargins(scmOverlayMargins);
    layout->setSpacing(scmOverlaySpacing);
    layout->addWidget(mpEmptyStateLabel);
    layout->addWidget(mpEmptyStateDownloadButton);
    layout->addWidget(loadFileButton);
    layout->addWidget(startBlankButton);

    connect(mpEmptyStateDownloadButton, &QPushButton::clicked, this, [this]() {
        if (mpMap) {
            mpMap->downloadMap();
        }
        updateEmptyStateOverlay();
    });
    connect(loadFileButton, &QPushButton::clicked, this, [this]() {
        loadMapFromFile();
    });
    connect(startBlankButton, &QPushButton::clicked, this, [this]() {
        mEmptyStateDismissed = true;
        if (mp2dMap) {
            mp2dMap->slot_newMap();
        }
        updateEmptyStateOverlay();
    });

    mpEmptyStateOverlay->hide();
    mp2dMap->installEventFilter(this);
}

void dlgMapper::setupProgressOverlay()
{
    mpProgressOverlay = createOverlayFrame(mp2dMap, qsl("mapProgressOverlay"));

    mpProgressLabel = new QLabel(mpProgressOverlay);
    mpProgressLabel->setAlignment(Qt::AlignCenter);
    mpProgressLabel->setWordWrap(true);

    mpProgressBar = new QProgressBar(mpProgressOverlay);
    mpProgressBar->setRange(0, 0);
    mpProgressBar->setValue(0);
    mpProgressBar->setTextVisible(false);

    //: Button label to abort an in-progress map download or import.
    mpProgressCancelButton = new QPushButton(tr("Abort"), mpProgressOverlay);
    mpProgressCancelButton->setAutoDefault(false);

    auto* layout = new QVBoxLayout(mpProgressOverlay);
    layout->setContentsMargins(scmOverlayMargins);
    layout->setSpacing(scmOverlaySpacing);
    layout->addWidget(mpProgressLabel);
    layout->addWidget(mpProgressBar);
    layout->addWidget(mpProgressCancelButton, 0, Qt::AlignHCenter);

    connect(mpProgressCancelButton, &QPushButton::clicked, this, [this]() {
        emit signal_mapProgressCanceled();
    });

    mpProgressOverlay->hide();
}

void dlgMapper::repositionProgressOverlay()
{
    centerOverlayIn(mpProgressOverlay, mp2dMap, 320);
}

void dlgMapper::showMapProgress(const QString& label, bool cancelable)
{
    if (!mpProgressOverlay) {
        return;
    }
    if (mpEmptyStateOverlay) {
        mpEmptyStateOverlay->hide();
    }
    if (mp2dMap) {
        mp2dMap->mSuppressEmptyStateMessage = true;
        mp2dMap->update();
    }
    mpProgressLabel->setText(label);
    mpProgressBar->setRange(0, 0);
    mpProgressBar->setValue(0);
    mpProgressCancelButton->setVisible(cancelable);
    mpProgressOverlay->show();
    repositionProgressOverlay();
    mpProgressOverlay->raise();
    if (mpMap) {
        connect(this, &dlgMapper::signal_mapProgressCanceled, mpMap, &TMap::slot_downloadCancel, Qt::UniqueConnection);
    }
}

void dlgMapper::setMapProgressLabel(const QString& text)
{
    if (!mpProgressLabel || mpProgressLabel->text() == text) {
        return;
    }
    mpProgressLabel->setText(text);
    if (mpProgressOverlay && overlayHeightAt(mpProgressOverlay, mpProgressOverlay->width()) != mpProgressOverlay->height()) {
        repositionProgressOverlay();
    }
}

void dlgMapper::setMapProgressRange(int minimum, int maximum)
{
    if (mpProgressBar) {
        mpProgressBar->setRange(minimum, maximum);
    }
}

void dlgMapper::setMapProgressValue(int value)
{
    if (mpProgressBar) {
        mpProgressBar->setValue(value);
    }
}

int dlgMapper::mapProgressMaximum() const
{
    return mpProgressBar ? mpProgressBar->maximum() : 0;
}

void dlgMapper::setMapProgressCancelable(bool cancelable)
{
    if (mpProgressCancelButton) {
        mpProgressCancelButton->setVisible(cancelable);
    }
}

void dlgMapper::hideMapProgress()
{
    if (mpMap) {
        disconnect(this, &dlgMapper::signal_mapProgressCanceled, mpMap, &TMap::slot_downloadCancel);
    }
    if (mpProgressOverlay) {
        mpProgressOverlay->hide();
    }
    updateEmptyStateOverlay();
}

bool dlgMapper::isMapProgressVisible() const
{
    return mpProgressOverlay && mpProgressOverlay->isVisible();
}

void dlgMapper::loadMapFromFile()
{
    //: File dialog filter. Keep the extensions (in braces) unchanged - they are used programmatically.
    auto filters = QStringList() << tr("Any map file (*.dat *.json *.xml)") << tr("Mudlet binary map (*.dat)") << tr("Mudlet JSON map (*.json)") << tr("Mudlet XML map (*.xml)") << tr("Any file (*)");

    auto* dialog = new QFileDialog(this);
    //: Title of the file dialog used to pick a map file to load.
    dialog->setWindowTitle(tr("Load Mudlet map"));
    QSettings& settings = *MudletApp::getQSettings();
    const QString lastDir = settings.value(qsl("lastFileDialogLocation"), MudletApp::getMudletPath(enums::profileHomePath, mpHost->getName())).toString();
    dialog->setDirectory(lastDir);
    dialog->setNameFilter(filters.join(qsl(";;")));
    connect(dialog, &QDialog::finished, this, [this, dialog](int result) {
        // Only once the load is done: it pumps events to repaint its progress, and on macOS the native dialog's result
        // arrives outside any Qt event, where that pump would run this delete while QFileDialog::done() is still running
        const auto deleteDialog = qScopeGuard([dialog]() {
            dialog->deleteLater();
        });
        if (result != QDialog::Accepted || dialog->selectedFiles().isEmpty()) {
            return;
        }
        const QString fileName = dialog->selectedFiles().constFirst();
        Host* pHost = mpHost;
        if (!pHost || !pHost->mainConsoleView()) {
            return;
        }
        bool success = false;
        const bool isJson = fileName.endsWith(qsl(".json"), Qt::CaseInsensitive);
        if (fileName.endsWith(qsl(".xml"), Qt::CaseInsensitive)) {
            success = pHost->importMapFile(fileName);
        } else if (isJson) {
            auto [ok, errorMessage] = pHost->mpMap->importJsonMapFile(fileName);
            success = ok;
            if (!ok) {
                pHost->postMessage(tr("[ ERROR ] - Unable to load JSON map file: %1\nreason: %2.").arg(fileName, errorMessage));
            }
        } else {
            success = pHost->loadMapFile(fileName);
        }
        if (success) {
            mEmptyStateDismissed = true;
            MudletApp::getQSettings()->setValue(qsl("lastFileDialogLocation"), QFileInfo(fileName).absolutePath());
        }
        updateEmptyStateOverlay();
    });
    dialog->open();
}

void dlgMapper::repositionEmptyStateOverlay()
{
    centerOverlayIn(mpEmptyStateOverlay, mp2dMap, 0, mpEmptyStateLabel);
}

void dlgMapper::updateEmptyStateOverlay()
{
    if (!mpEmptyStateOverlay || !mpMap || !mpMap->mpRoomDB) {
        return;
    }
    if (!mpMap->mpRoomDB->isEmpty()) {
        mEmptyStateDismissed = false;
    }
    // isHidden(), not isMapProgressVisible(): a download keeps its overlay while the mapper itself is hidden
    const bool progressShown = mpProgressOverlay && !mpProgressOverlay->isHidden();
    const bool shouldShow = mpMap->mpRoomDB->isEmpty() && !mEmptyStateDismissed && !progressShown;
    const bool canDownload = !mpMap->getMmpMapLocation().isEmpty();
    if (mpEmptyStateDownloadButton) {
        mpEmptyStateDownloadButton->setVisible(canDownload);
    }
    if (shouldShow) {
        repositionEmptyStateOverlay();
        mpEmptyStateOverlay->raise();
        mpEmptyStateOverlay->show();
        if (canDownload && mpEmptyStateDownloadButton) {
            mpEmptyStateDownloadButton->setFocus();
        }
    } else {
        mpEmptyStateOverlay->hide();
    }
    // Don't clobber the progress overlay's own suppression of the empty-state text.
    if (mp2dMap && !progressShown && mp2dMap->mSuppressEmptyStateMessage != shouldShow) {
        mp2dMap->mSuppressEmptyStateMessage = shouldShow;
        mp2dMap->update();
    }
}

bool dlgMapper::eventFilter(QObject* watched, QEvent* event)
{
    // isHidden(), not isVisible(), since the 2D map gets its first real size as its dock is shown, before it counts as visible
    if (watched == mp2dMap && event->type() == QEvent::Resize) {
        if (mpEmptyStateOverlay && !mpEmptyStateOverlay->isHidden()) {
            repositionEmptyStateOverlay();
        }
        if (mpProgressOverlay && !mpProgressOverlay->isHidden()) {
            repositionProgressOverlay();
        }
    }
    return QWidget::eventFilter(watched, event);
}

// A floating map is a window of its own, where a key none of its widgets used would go no further
void dlgMapper::keyPressEvent(QKeyEvent* event)
{
    TMainConsole* pConsole = mpHost ? mpHost->mainConsoleView() : nullptr;
    if (!pConsole || !pConsole->mpCommandLine || !pConsole->mpCommandLine->takeKeyPress(event)) {
        QWidget::keyPressEvent(event);
    }
}

void dlgMapper::showAreaInComboBox(const QString& areaName)
{
    mpMap->deliverAreaListChange();
    comboBox_showArea->setCurrentText(areaName);
}

void dlgMapper::updateAreaComboBox()
{
    if (!mpMap) {
        // We do not have a valid TMap instance pointer so doing anything now
        // is pointless - just leave the widget empty and disabled
        comboBox_showArea->clear();
        comboBox_showArea->setEnabled(false);
        return;
    }

    const QString oldValue = comboBox_showArea->currentText(); // Remember where we were
    // Nested areas are listed under the one they are in, each level sorted by name, case insensitively
    comboBox_showArea->setAreas(*mpMap->mpRoomDB, mpMap->getDefaultAreaShown());
    QStringList areaNames;
    for (int index = 0; index < comboBox_showArea->count(); ++index) {
        areaNames << comboBox_showArea->itemText(index);
    }

    if (areaNames.isEmpty() || (mpMap && areaNames.count() == 1 && (areaNames.constFirst() == mpMap->getDefaultAreaName()) && !mpMap->getDefaultAreaShown())) {
        // IF there are no area names to show - should be impossible as there
        // should always be the "Default Area" one
        // OR there is only one sorted name
        //    AND it is the "Default Area"
        //    AND we are not supposed to show it
        // THEN
        //    We do not have ANYTHING to go in the QComboBox - so leave the
        // control empty and disabled:
        comboBox_showArea->setEnabled(false);
        return;
    }

    if (areaNames.count() == ((areaNames.contains(mpMap->getDefaultAreaName()) && !mpMap->getDefaultAreaShown()) ? 2 : 1)) {
        // IF we have exactly 2 (if we are NOT showing the default area AND the names include it)
        //         OR exactly 1 otherwise
        // THEN
        //    We only have one item to show - so show it but disable the control
        comboBox_showArea->setEnabled(false);
    } else {
        comboBox_showArea->setEnabled(true);
    }

    comboBox_showArea->setCurrentText(oldValue); // Try and reset to previous value
}

void dlgMapper::slot_toggleShowRoomIDs(int toggle)
{
    mp2dMap->mShowRoomID = (toggle == Qt::Checked);
    mp2dMap->mpHost->mShowRoomID = mp2dMap->mShowRoomID;
    repaintMaps();
}

void dlgMapper::slot_toggleStrongHighlight(int toggle)
{
    mpHost->mMapStrongHighlight = (toggle == Qt::Checked);
    mp2dMap->update();
}

void dlgMapper::slot_togglePanel()
{
    // The host holds the setting; widget_panel->isVisible() is also false while
    // the whole map dock is hidden, which would make this a no-op:
    const bool show = !mpHost->mShowPanel;
    // This widget is not necessarily the one the host knows as mpMap->mapper(),
    // which is all the setter pushes the change to:
    slot_setMapperPanelVisible(show);
    mpHost->setMapperPanelVisible(show);
}

void dlgMapper::slot_setMapperPanelVisible(bool panelVisible)
{
    widget_panel->setVisible(panelVisible);
}

void dlgMapper::update3DView()
{
#if defined(INCLUDE_3DMAPPER)
    if (glWidget) {
        glWidget->update();
    }
#endif
}

void dlgMapper::repaintMaps()
{
    mp2dMap->update();
    update3DView();
}

std::pair<bool, QString> dlgMapper::setMapZoom(qreal zoom, int areaId)
{
#if defined(INCLUDE_3DMAPPER)
    auto* modernWidget = qobject_cast<ModernGLWidget*>(glWidget);
    if (!areaId) {
        areaId = shownAreaId();
    }
    auto result = mp2dMap->setMapZoom(zoom, areaId);
    if (result.first && modernWidget) {
        modernWidget->applyMapZoom(zoom, areaId);
    }
    return result;
#else
    return mp2dMap->setMapZoom(zoom, areaId);
#endif
}

std::optional<TMapViewFrontend::MapPoint> dlgMapper::mousePositionOnMap() const
{
    // The 3D view has no map plane under the pointer to read
    if (showing3DView() || !mp2dMap->isVisible()) {
        return std::nullopt;
    }
    // Only where the map itself is uppermost: not under another window, nor its own panels such as the progress one
    const QPoint globalPixel = QCursor::pos();
    if (QApplication::widgetAt(globalPixel) != mp2dMap) {
        return std::nullopt;
    }
    const std::optional<QPointF> point = mp2dMap->mapPointAt(mp2dMap->mapFromGlobal(globalPixel));
    if (!point) {
        return std::nullopt;
    }
    // The level of the frame x and y are read from, not one a level change has gone to before its repaint
    return MapPoint{point->x(), point->y(), mp2dMap->lastFrameZLevel()};
}

std::pair<bool, QString> dlgMapper::centerViewOn(const int roomId)
{
    auto centered = mp2dMap->centerview(roomId);
    if (!centered.first) {
        return centered;
    }
    // The pan is the later request, so a recentre on the player still pending from earlier would undo it at the
    // next 2D frame. The 3D view is not panned by this, so while it shows, its pending recentre is left to it.
    if (!showing3DView()) {
        mpMap->mNewMove = false;
    }
    // Set by text, which is not an activation, so the chooser does not switch the area a second time
    const QString areaName = mpMap->mpRoomDB->getAreaNamesMap().value(mp2dMap->getAreaId());
    if (!areaName.isEmpty()) {
        showAreaInComboBox(areaName);
    }
    return centered;
}

int dlgMapper::shownAreaId() const
{
#if defined(INCLUDE_3DMAPPER)
    // The hidden 2D map keeps the area it last showed, while the 3D view moves on
    if (auto* modernWidget = qobject_cast<ModernGLWidget*>(glWidget); modernWidget && showing3DView()) {
        return modernWidget->areaShownNext();
    }
#endif
    return mp2dMap->getAreaId();
}

bool dlgMapper::showing3DView() const
{
#if defined(INCLUDE_3DMAPPER)
    // The constructor builds the 3D view on the next event loop pass, so until then answer the mode it will show
    if (!glWidget) {
        return mIs3DMode;
    }
    return glWidget->isVisible();
#else
    return false;
#endif
}

#if defined(INCLUDE_3DMAPPER)
namespace {
const QString scmGridModeRefusal = qsl("the area shown in the 3D view is in grid mode, which always looks straight down");

// Empty when a script can move the camera of this 3D view; grid mode is checked by the callers
QString cameraRefusal(const ModernGLWidget* modernWidget, const bool showing)
{
    if (!modernWidget || !showing) {
        return qsl("the modern 3D map view is not showing");
    }
    if (!modernWidget->failureMessage().isEmpty()) {
        return qsl("the modern 3D map view could not start: %1").arg(modernWidget->failureMessage());
    }
    return QString();
}
} // namespace
#endif

std::pair<bool, QString> dlgMapper::shift3DViewCamera(float verticalAngle, float horizontalAngle, float rotationAngle)
{
#if defined(INCLUDE_3DMAPPER)
    auto* modernWidget = qobject_cast<ModernGLWidget*>(glWidget);
    if (const QString refusal = cameraRefusal(modernWidget, showing3DView()); !refusal.isEmpty()) {
        return {false, refusal};
    }
    if (modernWidget->cameraFixedByGridMode()) {
        return {false, scmGridModeRefusal};
    }
    modernWidget->shiftCamera(verticalAngle, horizontalAngle, rotationAngle);
    return {true, QString()};
#else
    Q_UNUSED(verticalAngle)
    Q_UNUSED(horizontalAngle)
    Q_UNUSED(rotationAngle)
    return {false, qsl("the modern 3D map view is not showing")};
#endif
}

std::pair<bool, QString> dlgMapper::set3DViewCameraPosition(float r, float theta, float phi)
{
#if defined(INCLUDE_3DMAPPER)
    auto* modernWidget = qobject_cast<ModernGLWidget*>(glWidget);
    if (const QString refusal = cameraRefusal(modernWidget, showing3DView()); !refusal.isEmpty()) {
        return {false, refusal};
    }
    // Grid mode fixes the angles but not the distance, and no other call zooms the 3D view
    if (modernWidget->cameraFixedByGridMode()) {
        modernWidget->setCameraDistance(r);
        return {false, qsl("%1, so only the distance was applied").arg(scmGridModeRefusal)};
    }
    modernWidget->setCameraPosition(r, theta, phi);
    return {true, QString()};
#else
    Q_UNUSED(r)
    Q_UNUSED(theta)
    Q_UNUSED(phi)
    return {false, qsl("the modern 3D map view is not showing")};
#endif
}

#if defined(INCLUDE_3DMAPPER)
void dlgMapper::connect3DViewControls()
{
    connect(pushButton_ortho, SIGNAL(clicked()), glWidget, SLOT(slot_showAllLevels()));
    connect(pushButton_singleLevel, SIGNAL(clicked()), glWidget, SLOT(slot_singleLevelView()));
    connect(pushButton_increaseTop, SIGNAL(clicked()), glWidget, SLOT(slot_showMoreUpperLevels()));
    connect(pushButton_increaseBottom, SIGNAL(clicked()), glWidget, SLOT(slot_showMoreLowerLevels()));
    connect(pushButton_reduceTop, SIGNAL(clicked()), glWidget, SLOT(slot_showLessUpperLevels()));
    connect(pushButton_reduceBottom, SIGNAL(clicked()), glWidget, SLOT(slot_showLessLowerLevels()));
    connect(toolButton_shiftZup, SIGNAL(clicked()), glWidget, SLOT(slot_shiftZup()));
    connect(toolButton_shiftZdown, SIGNAL(clicked()), glWidget, SLOT(slot_shiftZdown()));
    connect(pushButton_defaultView, SIGNAL(clicked()), glWidget, SLOT(slot_defaultView()));
    connect(pushButton_sideView, SIGNAL(clicked()), glWidget, SLOT(slot_sideView()));
    connect(pushButton_topView, SIGNAL(clicked()), glWidget, SLOT(slot_topView()));
    connect(slider_scale, SIGNAL(valueChanged(int)), glWidget, SLOT(slot_setScale(int)));
    connect(slider_xRot, SIGNAL(valueChanged(int)), glWidget, SLOT(slot_setCameraPositionX(int)));
    connect(slider_yRot, SIGNAL(valueChanged(int)), glWidget, SLOT(slot_setCameraPositionY(int)));
    connect(slider_zRot, SIGNAL(valueChanged(int)), glWidget, SLOT(slot_setCameraPositionZ(int)));

    auto* modernWidget = qobject_cast<ModernGLWidget*>(glWidget);
    if (!modernWidget) {
        for (QWidget* control : {static_cast<QWidget*>(slider_scale),
                                 static_cast<QWidget*>(slider_xRot),
                                 static_cast<QWidget*>(slider_yRot),
                                 static_cast<QWidget*>(slider_zRot),
                                 static_cast<QWidget*>(pushButton_defaultView),
                                 static_cast<QWidget*>(pushButton_topView),
                                 static_cast<QWidget*>(pushButton_sideView)}) {
            control->setToolTip(QString());
        }
        return;
    }

    modernWidget->setCompanion2DMap(mp2dMap);
    connect(slider_playerIconHeight, &QSlider::valueChanged, modernWidget, &ModernGLWidget::slot_setPlayerIconHeight);
    connect(slider_playerIconRotX, &QSlider::valueChanged, modernWidget, &ModernGLWidget::slot_setPlayerIconRotationX);
    connect(slider_playerIconRotY, &QSlider::valueChanged, modernWidget, &ModernGLWidget::slot_setPlayerIconRotationY);
    connect(slider_playerIconRotZ, &QSlider::valueChanged, modernWidget, &ModernGLWidget::slot_setPlayerIconRotationZ);
    connect(slider_playerIconScale, &QSlider::valueChanged, modernWidget, &ModernGLWidget::slot_setPlayerIconScale);
    connect(pushButton_resetPlayerIcon, &QPushButton::clicked, modernWidget, &ModernGLWidget::slot_resetPlayerIcon);
    connect(modernWidget, &ModernGLWidget::areaFlownInto, this, [this](const int areaId) {
        const QString areaName = mpMap->mpRoomDB->getAreaNamesMap().value(areaId);
        if (!areaName.isEmpty()) {
            showAreaInComboBox(areaName);
        }
    });
    connect(modernWidget, &ModernGLWidget::editIn2DRequested, this, [this, modernWidget](const int roomId) {
        // Held on the room, as a view moved by hand is, so that switching views carries it to the 2D map
        if (const TRoom* pRoom = mpMap->mpRoomDB->getRoom(roomId)) {
            modernWidget->syncView(pRoom->getArea(), pRoom->x(), pRoom->y(), pRoom->z(), mpMap->mRoomIdHash.value(mpMap->mProfileName));
        }
        if (mp2dMap->mMapViewOnly) {
            mp2dMap->slot_toggleMapViewOnly();
        }
        slot_toggle3DView(false);
    });
    connect(modernWidget, &ModernGLWidget::resetPlayerIconSliders, this, [this](int height, int rotX, int rotY, int rotZ, int scale) {
        slider_playerIconHeight->setValue(height);
        slider_playerIconRotX->setValue(rotX);
        slider_playerIconRotY->setValue(rotY);
        slider_playerIconRotZ->setValue(rotZ);
        slider_playerIconScale->setValue(scale);
    });
    connect(modernWidget, &ModernGLWidget::cameraControlsChanged, this, [this](int scale, int tilt, int roll, int azimuth) {
        const QSignalBlocker scaleBlocker(slider_scale);
        const QSignalBlocker tiltBlocker(slider_xRot);
        const QSignalBlocker rollBlocker(slider_yRot);
        const QSignalBlocker azimuthBlocker(slider_zRot);
        slider_scale->setValue(scale);
        slider_xRot->setValue(tilt);
        slider_yRot->setValue(roll);
        slider_zRot->setValue(azimuth);
    });

    //: Tooltip for the zoom slider of the 3D map view
    slider_scale->setToolTip(tr("Zoom the 3D view in (right) or out (left)"));
    //: Tooltip for the slider that tilts the 3D map view
    slider_xRot->setToolTip(tr("Tilt the 3D view, from looking along the ground (left) to looking straight down (right)"));
    //: Tooltip for the slider that rolls the 3D map view around the direction it faces
    slider_yRot->setToolTip(tr("Roll the 3D view around the direction it faces; the middle keeps the map level"));
    //: Tooltip for the slider that turns the 3D map view around the map
    slider_zRot->setToolTip(tr("Turn the 3D view around the map; the middle keeps north up"));
    //: Tooltip for the button that resets the 3D map view to its default angle
    pushButton_defaultView->setToolTip(tr("Look down at the map at an angle, with north up"));
    //: Tooltip for the button that makes the 3D map view look straight down
    pushButton_topView->setToolTip(tr("Look straight down at the map with north up, like the 2D map"));
    //: Tooltip for the button that makes the 3D map view look along the ground
    pushButton_sideView->setToolTip(tr("Look north across the map from just above it"));
}

void dlgMapper::sync3DViewFrom2D()
{
    if (!mpMap->mpRoomDB->getArea(mp2dMap->mAreaID)) {
        return;
    }
    // The 2D map's y-axis points down the screen
    const int x = qRound(mp2dMap->mMapCenterX);
    const int y = qRound(-mp2dMap->mMapCenterY);
    // The classic view needs it as much: the level buttons step it, hidden, a level at a time, while the 2D map,
    // viewing, goes on to the next level with rooms
    if (auto* classicWidget = qobject_cast<GLWidget*>(glWidget)) {
        classicWidget->syncView(mp2dMap->mAreaID, x, y, mp2dMap->mMapCenterZ, mp2dMap->mRoomID);
    } else if (auto* modernWidget = qobject_cast<ModernGLWidget*>(glWidget)) {
        modernWidget->syncView(mp2dMap->mAreaID, x, y, mp2dMap->mMapCenterZ, mp2dMap->mRoomID);
    }
}

void dlgMapper::sync2DViewFrom3D()
{
    bool followingPlayer = false;
    int areaId = 0;
    QVector3D center;
    // Read first: switchArea() recenters the 3D view as well
    if (auto* classicWidget = qobject_cast<GLWidget*>(glWidget)) {
        followingPlayer = classicWidget->followingPlayer();
        areaId = classicWidget->shownAreaId();
        center = classicWidget->viewCenter();
    } else if (auto* modernWidget = qobject_cast<ModernGLWidget*>(glWidget)) {
        followingPlayer = modernWidget->followingPlayer();
        areaId = modernWidget->shownAreaId();
        center = modernWidget->viewCenter();
    } else {
        return;
    }
    if (followingPlayer) {
        mp2dMap->mShiftMode = false;
        resetAreaComboBoxToPlayerRoomArea();
        return;
    }

    if (!mpMap->mpRoomDB->getArea(areaId)) {
        return;
    }
    // The 3D view only centers on whole rooms, so if it was not moved the 2D map keeps its own center
    if (areaId == mp2dMap->mAreaID && qRound(center.x()) == qRound(mp2dMap->mMapCenterX) && qRound(center.y()) == qRound(-mp2dMap->mMapCenterY) && qRound(center.z()) == mp2dMap->mMapCenterZ) {
        return;
    }
    if (areaId != mp2dMap->mAreaID) {
        mp2dMap->switchArea(areaId);
    }
    mp2dMap->mMapCenterX = center.x();
    mp2dMap->mMapCenterY = -center.y();
    mp2dMap->mMapCenterZ = qRound(center.z());
    // The 2D map keeps a shifted view only while mRoomID is still the player's room
    mp2dMap->mRoomID = mpMap->mRoomIdHash.value(mpMap->mProfileName);
    mp2dMap->mShiftMode = true;
    const QString areaName = mpMap->mpRoomDB->getAreaNamesMap().value(areaId);
    if (!areaName.isEmpty()) {
        showAreaInComboBox(areaName);
    }
}

#endif

void dlgMapper::slot_toggle3DView(const bool is3DMode)
{
#if defined(INCLUDE_3DMAPPER)
    const bool was3DMode = glWidget && !glWidget->isHidden();
    mIs3DMode = is3DMode;
    mp2dMap->mStepsWith3DView = is3DMode;
    if (glWidget) {
        glWidget->update();
    } else {
        glWidget = GLWidgetFactory::createGLWidget(mpMap, mpHost, this);
        glWidget->setObjectName("glWidget");

        QSizePolicy sizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        sizePolicy.setHorizontalStretch(0);
        sizePolicy.setVerticalStretch(0);
        sizePolicy.setHeightForWidth(glWidget->sizePolicy().hasHeightForWidth());
        glWidget->setSizePolicy(sizePolicy);
        verticalLayout_mapper->insertWidget(0, glWidget);
        mpMap->mpM = glWidget;
        connect3DViewControls();
    }

    if (is3DMode && !was3DMode) {
        sync3DViewFrom2D();
    } else if (!is3DMode && was3DMode) {
        sync2DViewFrom3D();
    }

    mp2dMap->setVisible(!is3DMode);
    glWidget->setVisible(is3DMode);
    // The 2D map disables these at the last level with rooms when viewing; the 3D view keeps its own levels
    if (is3DMode) {
        toolButton_shiftZup->setEnabled(true);
        toolButton_shiftZdown->setEnabled(true);
    }
    if (glWidget->isVisible()) {
        widget_3DControls->setVisible(true);
        widget_playerIconControls->setVisible(mpHost->experimentEnabled("experiment.3d-player-icon")
#ifdef DEBUG_PLAYER_ICON_CONTROLS
                                              && true
#else
                                              && false
#endif
        );
    } else {
        widget_3DControls->setVisible(false);
        widget_playerIconControls->setVisible(false);
        // workaround for buttons reloading oddly
        QTimer::singleShot(100ms, this, [this]() {
            // The 3D view may have been shown again since
            if (glWidget && !glWidget->isHidden()) {
                return;
            }
            widget_3DControls->setVisible(false);
            widget_playerIconControls->setVisible(false);
        });
    }
    mpHost->mShow3DView = is3DMode;
#else
    Q_UNUSED(is3DMode)
    mp2dMap->setVisible(true);
    widget_3DControls->setVisible(false);
    widget_playerIconControls->setVisible(false);
#endif
}

void dlgMapper::slot_roomSize(int size)
{
    const float floatSize = static_cast<float>(size / 10.0);
    mp2dMap->setRoomSize(floatSize);
    mp2dMap->update();
}


void dlgMapper::slot_setShowRoomIds(bool showRoomIds)
{
    dlgMapper::slot_toggleShowRoomIDs(showRoomIds ? Qt::Checked : Qt::Unchecked);
}

void dlgMapper::slot_setShowGrid(bool showGrid)
{
    mp2dMap->mShowGrid = showGrid;
    mp2dMap->mpHost->mMapperShowGrid = showGrid;
    repaintMaps();
    // The map's other windows too
    mpMap->requestMapRepaint();
}

void dlgMapper::slot_toggleRoundRooms(const bool state)
{
    if (mp2dMap->mpHost->mBubbleMode != state) {
        mp2dMap->mpHost->mBubbleMode = state;
    }
    if (mp2dMap->mBubbleMode != state) {
        mp2dMap->mBubbleMode = state;
        repaintMaps();
        mpMap->requestMapRepaint();
    }
}

void dlgMapper::resetAreaComboBoxToPlayerRoomArea()
{
    Host* pHost = mpHost;
    if (!pHost) {
        return;
    }

#if defined(INCLUDE_3DMAPPER)
    if (auto* modernWidget = qobject_cast<ModernGLWidget*>(glWidget)) {
        modernWidget->followPlayer();
    }
#endif

    TRoom* pR = mpMap->mpRoomDB->getRoom(mpMap->mRoomIdHash.value(mpMap->mProfileName));
    if (pR) {
        const int playerRoomArea = pR->getArea();
        TArea* pA = mpMap->mpRoomDB->getArea(playerRoomArea);
        if (pA) {
            const QString areaName = mpMap->mpRoomDB->getAreaNamesMap().value(playerRoomArea);
            if (!areaName.isEmpty()) {
                showAreaInComboBox(areaName);
            } else {
                qDebug() << "dlgResetAreaComboBoxTolayerRoomArea() warning: player room area name not valid.";
            }
        } else {
            qDebug() << "dlgResetAreaComboBoxTolayerRoomArea() warning: player room area not valid.";
        }
    } else {
        qDebug() << "dlgResetAreaComboBoxTolayerRoomArea() warning: player room not valid.";
    }
}

void dlgMapper::slot_switchArea(const int index)
{
    const QString areaName{comboBox_showArea->itemText(index)};
    mp2dMap->switchArea(areaName);
}

void dlgMapper::slot_updateInfoContributors()
{
    updateInfoMenu();
    mp2dMap->update();
}

// Is the mapper contained inside a floating/dockable QDockWidget?
bool dlgMapper::isFloatAndDockable() const
{
    // The class name should be a const char* - no QString wrapper is needed:
    if (parentWidget() && parentWidget()->inherits("QDockWidget")) {
        return true;
    }
    return false;
}

void dlgMapper::setFont(const QFont& newFont)
{
    QWidget::setFont(newFont);
    mp2dMap->setFont(newFont);
    mp2dMap->mFontHeight = mp2dMap->fontMetrics().height();
}

void dlgMapper::recreate3DWidget()
{
#if defined(INCLUDE_3DMAPPER)
    if (!glWidget) {
        return;
    }

    if (GLWidgetFactory::isCorrectWidgetType(glWidget, mpHost.data())) {
        return;
    }

    bool was3DMode = glWidget->isVisible();

    // setParent()'s own hide isn't explicit, so a show QLayout queued at insertWidget() and
    // not yet run would map the detached widget as a window of its own
    glWidget->hide();
    glWidget->setParent(nullptr);
    glWidget->deleteLater();
    glWidget = nullptr;
    mpMap->mpM = nullptr;

    glWidget = GLWidgetFactory::createGLWidget(mpMap, mpHost.data(), this);
    glWidget->setObjectName("glWidget");

    QSizePolicy sizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    sizePolicy.setHorizontalStretch(0);
    sizePolicy.setVerticalStretch(0);
    sizePolicy.setHeightForWidth(glWidget->sizePolicy().hasHeightForWidth());
    glWidget->setSizePolicy(sizePolicy);
    verticalLayout_mapper->insertWidget(0, glWidget);
    mpMap->mpM = glWidget;
    connect3DViewControls();

    glWidget->setVisible(was3DMode);
#endif
}

void dlgMapper::slot_setupMapperMenu()
{
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    auto* upperLowerLevelsAction = new QAction(tr("Draw rooms on upper and lower levels"), this);
    upperLowerLevelsAction->setCheckable(true);
    upperLowerLevelsAction->setChecked(mudlet::self()->mDrawUpperLowerLevels);
    upperLowerLevelsAction->setToolTip(tr("When enabled, rooms on floors above and below the current level will be drawn with a lighter color to show the map layout context."));

    connect(upperLowerLevelsAction, &QAction::toggled, this, &dlgMapper::slot_toggleUpperLowerLevels);
    menu->addAction(upperLowerLevelsAction);

    auto* roundRoomsAction = new QAction(tr("Round rooms"), this);
    roundRoomsAction->setCheckable(true);
    roundRoomsAction->setChecked(mpHost->mBubbleMode);
    roundRoomsAction->setToolTip(tr("When enabled, rooms will be drawn with round corners instead of square corners."));

    connect(roundRoomsAction, &QAction::toggled, this, &dlgMapper::slot_toggleRoundRooms);
    menu->addAction(roundRoomsAction);

    auto* showRoomIdsAction = new QAction(tr("Show room IDs"), this);
    showRoomIdsAction->setCheckable(true);
    showRoomIdsAction->setChecked(mpHost->mShowRoomID);
    showRoomIdsAction->setToolTip(tr("When enabled, room IDs will be displayed on the map."));

    connect(showRoomIdsAction, &QAction::toggled, this, &dlgMapper::slot_toggleShowRoomIDsFromMenu);
    menu->addAction(showRoomIdsAction);

    auto* showRoomNamesAction = new QAction(tr("Show room names"), this);
    showRoomNamesAction->setCheckable(true);
    showRoomNamesAction->setChecked(mpMap->getRoomNamesShown());
    showRoomNamesAction->setToolTip(tr("When enabled, room names will be displayed on the map."));

    connect(showRoomNamesAction, &QAction::toggled, this, &dlgMapper::slot_toggleShowRoomNames);
    menu->addAction(showRoomNamesAction);

    auto* showMapGrid = new QAction(tr("Show map grid"), this);
    showMapGrid->setCheckable(true);
    showMapGrid->setChecked(mpHost->mMapperShowGrid);
    showMapGrid->setToolTip(tr("When enabled, grid will be shown on mapper."));

    connect(showMapGrid, &QAction::toggled, this, &dlgMapper::slot_setShowGrid);
    menu->addAction(showMapGrid);

#if defined(INCLUDE_3DMAPPER)
    auto* show3DMapAction = new QAction(tr("Show map in 3D"), this);
    show3DMapAction->setCheckable(true);
    show3DMapAction->setChecked(mIs3DMode);
    show3DMapAction->setToolTip(tr("When enabled, the map will be displayed in 3D mode."));
    connect(show3DMapAction, &QAction::toggled, this, &dlgMapper::slot_toggle3DView);
    menu->addAction(show3DMapAction);
#endif

    // Add separator and Info submenu
    menu->addSeparator();
    mpInfoMenu = menu->addMenu(tr("Info overlays"));
    updateInfoMenu();

    menu->addSeparator();
    auto* newMapWindowAction = new QAction(tr("New map window"), this);
    newMapWindowAction->setToolTip(tr("Open an additional map view"));
    connect(newMapWindowAction, &QAction::triggered, mudlet::self(), &mudlet::slot_newMapWindow);
    menu->addAction(newMapWindowAction);

    menu->exec(toolButton_mapperMenu->mapToGlobal(toolButton_mapperMenu->rect().bottomLeft()));
}

void dlgMapper::slot_toggleUpperLowerLevels(bool enabled)
{
    mudlet::self()->setDrawUpperLowerLevels(enabled);
    repaintMaps();
}

void dlgMapper::slot_toggleShowRoomIDsFromMenu(bool enabled)
{
    mp2dMap->mShowRoomID = enabled;
    mp2dMap->mpHost->mShowRoomID = enabled;
    repaintMaps();
    mpMap->requestMapRepaint();
}

void dlgMapper::slot_toggleShowRoomNames(const bool enabled)
{
    mpMap->setRoomNamesShown(enabled);
    repaintMaps();
}

void dlgMapper::updateInfoMenu()
{
    if (!mpInfoMenu) {
        return;
    }

    mpInfoMenu->clear();

    //: Don't show the map overlay, 'none' meaning no map overlay styled are enabled
    auto* clearAction = new QAction(tr("None"), mpInfoMenu);
    mpInfoMenu->addAction(clearAction);
    connect(clearAction, &QAction::triggered, this, [=, this]() {
        for (auto action : mpInfoMenu->actions()) {
            action->setChecked(false);
        }
    });

    for (const auto& name : mpMap->mMapInfoContributorManager->getContributorKeys()) {
        auto* action = new QAction(name, mpInfoMenu);
        action->setCheckable(true);
        action->setChecked(mpHost->mMapInfoContributors.contains(name));
        connect(action, &QAction::toggled, this, [=, this](bool isToggled) {
            if (isToggled) {
                mpHost->mMapInfoContributors.insert(name);
            } else {
                mpHost->mMapInfoContributors.remove(name);
            }
            mp2dMap->update();
        });
        mpInfoMenu->addAction(action);
    }
}

void dlgMapper::slot_saveErrorChanged(bool hasError)
{
    toolButton_saveWarning->setVisible(hasError);
}

void dlgMapper::slot_showSaveWarningMenu()
{
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    auto* infoAction = new QAction(tr("Map autosave failed"), this);
    infoAction->setEnabled(false);
    menu->addAction(infoAction);

    menu->addSeparator();

    auto* retryAction = new QAction(tr("Retry save"), this);
    connect(retryAction, &QAction::triggered, this, [this]() {
        if (mpHost->saveMapFile(QString())) {
            mpMap->setSaveError(false);
        }
    });
    menu->addAction(retryAction);

    auto* dismissAction = new QAction(tr("Dismiss warning"), this);
    connect(dismissAction, &QAction::triggered, this, [this]() {
        mpMap->setSaveError(false);
    });
    menu->addAction(dismissAction);

    menu->exec(toolButton_saveWarning->mapToGlobal(toolButton_saveWarning->rect().bottomLeft()));
}

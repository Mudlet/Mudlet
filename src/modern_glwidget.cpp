/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2014, 2016, 2019-2021, 2023 by Stephen Lyons            *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2025 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
 *   Copyright (C) 2025 by Lecker Kebap - Leris@mudlet.org                 *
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

#include "modern_glwidget.h"

#include "DioramaLayout.h"
#include "ExitAppearance.h"
#include "EnvironmentKit.h"
#include "ExitScene.h"
#include "Host.h"
#include "MacArrowKey.h"
#include "MapDecals.h"
#include "MapSearchPanel.h"
#include "MapStyle.h"
#include "RoomAppearance.h"
#include "RoomContextMenuHandler.h"
#include "T2DMap.h"
#include "TAppFrontend.h"
#include "TArea.h"
#include "TAreaGraph.h"
#include "TCommandLine.h"
#include "TEvent.h"
#include "TMainConsole.h"
#include "TMap.h"
#include "TMapPainter.h"
#include "TRoom.h"
#include "TRoomDB.h"
#include "mudlet.h"

#include <QtEvents>
#include <QApplication>
#include <QDebug>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineF>
#include <QLinearGradient>
#include <QMap>
#include <QMenu>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QKeyEvent>
#include <QSurfaceFormat>
#include <QToolTip>
#include <QVector2D>
#include <QVBoxLayout>
#include <QWindow>
#include <QVector2D>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <utility>

using namespace std::chrono_literals;

namespace {
// How long a room the search went to is marked, the last part of that fading out
constexpr qint64 scmSearchMarkMilliseconds = 3500;
constexpr qint64 scmSearchMarkFadeMilliseconds = 1000;
} // namespace

ModernGLWidget::ModernGLWidget(TMap* pMap, Host* pHost, QWidget* parent)
: QOpenGLWidget(parent)
, mpMap(pMap)
, mShaderManager(&mResourceManager, this)
, mVertexBuffer(QOpenGLBuffer::VertexBuffer)
, mColorBuffer(QOpenGLBuffer::VertexBuffer)
, mNormalBuffer(QOpenGLBuffer::VertexBuffer)
, mIndexBuffer(QOpenGLBuffer::IndexBuffer)
, mpHost(pHost)
{
    // Per widget, as the classic 3D view takes the default format for its compatibility profile context
    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setSamples(4);
    setFormat(format);
    // GLWidget::GLWidget() says why
    lower();

    applyStyle();
    if (mpMap) {
        connect(mpMap, &TMap::signal_mapperSettingChanged, this, [this](const TMap::MapperSetting setting) {
            if (setting == TMap::MapperSetting::Style || setting == TMap::MapperSetting::BackgroundColor) {
                applyStyle();
            }
        });
    }

    // Initialize smooth camera animation
    mCameraAnimationTimer = new QTimer(this);
    mCameraAnimationTimer->setInterval(17ms); // ~60fps updates for smoother animation
    connect(mCameraAnimationTimer, &QTimer::timeout, this, &ModernGLWidget::onCameraAnimationTick);
    mEasingCurve.setType(QEasingCurve::OutQuart); // Natural deceleration
    mRouteRefreshTimer = new QTimer(this);
    mRouteRefreshTimer->setSingleShot(true);
    connect(mRouteRefreshTimer, &QTimer::timeout, this, &ModernGLWidget::refreshRoute);
    mSearchMarkTimer = new QTimer(this);
    mSearchMarkTimer->setInterval(33ms);
    connect(mSearchMarkTimer, &QTimer::timeout, this, [this]() {
        const TRoom* pRoom = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getRoom(mSearchMarkedRoomId) : nullptr;
        if (mSearchMarkTime.elapsed() >= scmSearchMarkMilliseconds || !pRoom || pRoom->getArea() != mAID) {
            mSearchMarkTimer->stop();
            mSearchMarkedRoomId = 0;
        }
        update();
    });

    mPulseReference.start();
    mPulseTimer = new QTimer(this);
    mPulseTimer->setInterval(33ms);
    connect(mPulseTimer, &QTimer::timeout, this, [this]() {
        if (!mPulseStartedAt || mPulseReference.elapsed() - *mPulseStartedAt > scmPulseMilliseconds) {
            stopPulse();
        }
        update();
    });

    mNameFadeTimer = new QTimer(this);
    mNameFadeTimer->setSingleShot(true);
    mNameFadeTimer->setInterval(16ms);
    connect(mNameFadeTimer, &QTimer::timeout, this, qOverload<>(&QWidget::update));

    // A click takes focus only so that a floating view can pass typed keys on to the command line; focus from
    // Tab also lets the view pan and zoom with keys
    setFocusPolicy(Qt::StrongFocus);
    // For the room under the pointer to rise
    setMouseTracking(true);
    loadSavedCameras();
    if (mpMap) {
        // Whatever area it names: a move announces only the area entered, and this view may show the one left
        connect(mpMap, &TMap::signal_areaChanged, this, qOverload<>(&ModernGLWidget::update));
    }
}

ModernGLWidget::~ModernGLWidget()
{
    cleanup();
}

void ModernGLWidget::cleanup()
{
    makeCurrent();
    mBloom.cleanup();
    mLabelTextureCache.cleanup();
    mResourceManager.cleanup();
    mRenderCommandQueue.cleanup();
    mGeometryManager.cleanup();
    mScene.releaseBuffers();
    mStitchScene.releaseBuffers();
    mAtlasFootprints->release();
    mAtlasWorld->release();
    mShaderManager.cleanup();
    mVertexBuffer.destroy();
    mColorBuffer.destroy();
    mNormalBuffer.destroy();
    mIndexBuffer.destroy();
    mTexCoordBuffer.destroy();
    mVAO.destroy();
    mTiltShiftScene.reset();
    mDepthSnapshot.cleanup();
    mTiltShiftProgram.reset();
    mTiltShiftVAO.destroy();
    doneCurrent();
    // ~QOpenGLWidget destroys the context after this class's members are gone
    if (context()) {
        disconnect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &ModernGLWidget::cleanup);
    }
}

QSize ModernGLWidget::minimumSizeHint() const
{
    return QSize(50, 50);
}

QSize ModernGLWidget::sizeHint() const
{
    return QSize(400, 400);
}

void ModernGLWidget::showEvent(QShowEvent* event)
{
    QOpenGLWidget::showEvent(event);
    // Qt creates the context once the widget is laid out; if that failed, initializeGL never runs to say so
    QTimer::singleShot(0, this, [this]() {
        if (!isVisible()) {
            return;
        }
        if (!context() && !size().isEmpty()) {
            // Qt can drop a context not yet composed when the view is shown and, with no RHI yet, rebuild it only
            // on a later resize or paint; resize synchronously so the check below sees the result, which update() would not
            QResizeEvent resize(size(), size());
            QCoreApplication::sendEvent(this, &resize);
        }
        reportContextCreationFailure();
    });
}

void ModernGLWidget::hideEvent(QHideEvent* event)
{
    endEditGesture();
    saveCamera();
    // The release, if any, now goes elsewhere
    mClickPending = false;
    mPanMode = false;
    mPointerInView = false;
    mPointerButtons = Qt::NoButton;
    mHoveredRoomId = 0;
    if (std::exchange(mPressEventButton, Qt::NoButton) != Qt::NoButton) {
        // Queued, as a script handling it could show or delete this view mid-hide
        QTimer::singleShot(0, this, &ModernGLWidget::raiseMousePressEvent);
    }
    // Qt would pass focus to the next widget in the window, which in a floating map is one of its buttons
    if (hasFocus() && !event->spontaneous() && mpHost && !mpHost->isClosingDown()) {
        if (TCommandLine* pCommandLine = commandLine()) {
            pCommandLine->activateWindow();
            pCommandLine->setFocus(Qt::OtherFocusReason);
        }
    }
    QOpenGLWidget::hideEvent(event);
}

namespace {
// Per profile: for each area by ID, how the 3D view last looked at it
constexpr QLatin1StringView scmSavedCamerasItem{"3dmapper_cameras"};
// Fog, in multiples of the camera's distance from the view's center, and at most how far it goes to the background
constexpr float scmFogStart = 1.3f;
constexpr float scmFogEnd = 4.0f;
constexpr float scmFogMax = 0.6f;
// How much darker every third row of pixels is, for styles with scanlines
constexpr float scmScanlineDarkening = 0.3f;
// How strongly a style with bloom adds the blurred light back
constexpr float scmBloomStrength = 0.6f;
} // namespace

void ModernGLWidget::saveCamera()
{
    // While a frame is pending the camera is still the one set up for the area shown before
    // A floating view is hidden while its dock is torn down, after the Host and its TMap are freed
    // A map window's view would overwrite the cameras the mapper's view keeps for the profile
    if (mSecondaryView || !mpHost || !mAID || mFramePending || !mpMap || !mpMap->mpRoomDB || !mpMap->mpRoomDB->getArea(mAID)) {
        return;
    }
    const QVector3D position = mCameraController.getPosition();
    const auto it = mSavedCameras.constFind(mAID);
    // Until the view is seen its distance is set for a size it may not have, so one saved before stands. Pulled back
    // to the world it shows no rooms, which is no way to come back to an area
    const float distance = mFrameWhenShown && it != mSavedCameras.cend() ? it->distance : std::min(mCameraController.getScale(), CameraController::scmMaxDistance);
    const SavedCamera camera{distance, position.y(), position.z(), mCameraController.getRoll()};
    if (it != mSavedCameras.cend() && it->distance == camera.distance && it->tilt == camera.tilt && it->azimuth == camera.azimuth && it->roll == camera.roll) {
        return;
    }
    mSavedCameras.insert(mAID, camera);
    writeSavedCameras();
}

bool ModernGLWidget::restoreCamera(const bool distanceOnly)
{
    const auto it = mSavedCameras.constFind(mAID);
    if (it == mSavedCameras.cend()) {
        return false;
    }
    mCameraController.setScale(std::min(it->distance, roomsAloneDistance(mAID)));
    if (!distanceOnly) {
        mCameraController.setOrientation(it->tilt, it->azimuth, it->roll);
    }
    emitCameraControls();
    return true;
}

void ModernGLWidget::loadSavedCameras()
{
    if (!mpHost) {
        return;
    }
    const QJsonObject cameras = QJsonDocument::fromJson(mpHost->readProfileData(QString(scmSavedCamerasItem)).toUtf8()).object();
    for (auto it = cameras.constBegin(); it != cameras.constEnd(); ++it) {
        bool isNumber = false;
        const int areaId = it.key().toInt(&isNumber);
        const QJsonArray values = it.value().toArray();
        if (!isNumber || values.size() != 4) {
            continue;
        }
        mSavedCameras.insert(
                areaId,
                {static_cast<float>(values.at(0).toDouble()), static_cast<float>(values.at(1).toDouble()), static_cast<float>(values.at(2).toDouble()), static_cast<float>(values.at(3).toDouble())});
    }
}

void ModernGLWidget::writeSavedCameras() const
{
    // A map window's view has only a copy, from when it was made, of the cameras the mapper's view keeps
    if (!mpHost || mSecondaryView) {
        return;
    }
    QJsonObject cameras;
    for (auto it = mSavedCameras.cbegin(); it != mSavedCameras.cend(); ++it) {
        cameras.insert(QString::number(it.key()), QJsonArray{it->distance, it->tilt, it->azimuth, it->roll});
    }
    mpHost->writeProfileData(QString(scmSavedCamerasItem), QString::fromUtf8(QJsonDocument(cameras).toJson(QJsonDocument::Compact)));
}

// Each event that tries for a context reports a failure straight away, so a script that shows the view and moves
// its camera in one go is refused; showEvent()'s timer is only a fallback, a turn of the event loop later.
// Qt asks for a context on any resize to a non-empty size, so a view with no size, such as an embedded map
// Geyser has hidden, has not asked yet, while a sized view with none was refused one
void ModernGLWidget::reportContextCreationFailure()
{
    if (!mFailureMessage.isEmpty() || size().isEmpty()) {
        return;
    }
    if (!context()) {
        // Qt makes no context at all when the window is composed with Direct3D, Metal or Vulkan, and refuses the
        // classic 3D view the same way, so only undoing what forced it helps
        const QStringList forcing = rhiForcingVariables();
        //: Shown in place of the 3D map when the window is drawn with another graphics API, such as Direct3D, Metal or Vulkan, so the modern 3D mapper cannot get an OpenGL context
        const QString message = tr("The modern 3D mapper needs OpenGL, but this window is drawn with another graphics API.");
        if (forcing.isEmpty()) {
            //: Second paragraph of the message shown in place of the 3D map when the window is drawn with another graphics API; the classic 3D view is refused the same way
            showFailure(message, tr("The classic 3D view cannot draw here either, so use the 2D map."));
        } else if (forcing.size() == 1) {
            //: Second paragraph of the message shown in place of the 3D map when one environment variable makes Qt draw the window with another graphics API; %1 is its name, such as QT_WIDGETS_RHI, keep it as written
            showFailure(message,
                        tr("%1 is set in Mudlet's environment, which makes Qt draw this window that way, for the classic 3D view too. Remove it and restart Mudlet to use either 3D view; until then, "
                           "use the 2D map.")
                                .arg(forcing.constFirst()));
        } else {
            //: Second paragraph of the message shown in place of the 3D map when several environment variables make Qt draw the window with another graphics API; %1 is their names separated by commas, such as QT_WIDGETS_RHI, QT_WIDGETS_RHI_BACKEND, keep them as written
            showFailure(message,
                        tr("%1 are set in Mudlet's environment, which make Qt draw this window that way, for the classic 3D view too. Remove them and restart Mudlet to use either 3D view; until "
                           "then, use the 2D map.")
                                .arg(forcing.join(qsl(", "))));
        }
    } else if (!isValid()) {
        //: Shown in place of the 3D map when the graphics driver cannot create the OpenGL context the modern 3D mapper needs
        showFailure(tr("The modern 3D mapper could not create an OpenGL 3.3 context on this system."));
    }
}

// Mirrors QBackingStoreRhiSupport::checkForceRhi(), which Qt evaluates once at startup; Mudlet never changes these
QStringList ModernGLWidget::rhiForcingVariables()
{
    QStringList enabling;
    for (const char* name : {"QT_WIDGETS_RHI", "QT_WIDGETS_HIGHDPI_DOWNSCALE"}) {
        if (qEnvironmentVariableIntValue(name)) {
            enabling << QString::fromLatin1(name);
        }
    }
    if (enabling.isEmpty()) {
        return {};
    }
#if defined(Q_OS_WIN) || QT_CONFIG(metal)
    bool openGL = false;
#else
    bool openGL = true;
#endif
    QStringList otherApis;
#if QT_CONFIG(vulkan)
    otherApis << qsl("vulkan");
#endif
#if defined(Q_OS_WIN)
    otherApis << qsl("d3d11") << qsl("d3d") << qsl("d3d12");
#endif
#if QT_CONFIG(metal)
    otherApis << qsl("metal");
#endif
    const QString backend = qEnvironmentVariable("QT_WIDGETS_RHI_BACKEND");
    const bool backendChoseAnotherApi = otherApis.contains(backend);
    if (backend == qsl("opengl") || backend == qsl("gl")) {
        openGL = true;
    } else if (backendChoseAnotherApi) {
        openGL = false;
    }
    if (openGL) {
        return {};
    }
    if (backendChoseAnotherApi) {
        enabling << qsl("QT_WIDGETS_RHI_BACKEND");
    }
    return enabling;
}

// QOpenGLWidget retries a context it could not create on every show, resize and paint, and each retry
// leaks the context that failed (QOpenGLWidgetPrivate::initialize() overwrites it), so ask only once
bool ModernGLWidget::contextCreationFailed() const
{
    return context() && !isValid();
}

bool ModernGLWidget::event(QEvent* event)
{
    // After a click Tab is the command line's too, for completion or the caret key, as with the 2D map; QWidget
    // would take it to move focus before keyPressEvent() sees it
    if (event->type() == QEvent::KeyPress && !mKeysNavigate) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if ((keyEvent->key() == Qt::Key_Tab || keyEvent->key() == Qt::Key_Backtab) && !(keyEvent->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
            keyPressEvent(keyEvent);
            return true;
        }
    }
#if defined(Q_OS_MACOS)
    // QWidget::event() steps the focus on a Tab unless Command or Option is held, so while the keys pan a Ctrl+Tab
    // would not reach keyPressEvent()
    if (event->type() == QEvent::KeyPress) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if ((keyEvent->key() == Qt::Key_Tab || keyEvent->key() == Qt::Key_Backtab) && (keyEvent->modifiers() & Qt::MetaModifier)) {
            keyPressEvent(keyEvent);
            return true;
        }
    }
#endif
    // The keys go on to the command line, so it must also win the shortcuts it wins with focus of its own
    if (event->type() == QEvent::ShortcutOverride) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if (searchKeyed(keyEvent)) {
            event->accept();
            return true;
        }
        // Keys typed into the search box stay there
        const bool searching = mpSearchPanel && mpSearchPanel->isAncestorOf(QApplication::focusWidget());
        TCommandLine* pCommandLine = commandLine();
        // A navigation arrow stays with the map, so it cannot run a fallback binding on the command line.
        if (!searching && pCommandLine && pCommandLine->claimsShortcutOverride(keyEvent, !navigationEnabledFor(keyEvent) && !pCommandLine->focusProxy())) {
            event->accept();
            TCommandLine::pressClaimedControlTab(this, keyEvent);
            return true;
        }
    }
    if (event->type() == QEvent::ToolTip) {
        auto* helpEvent = static_cast<QHelpEvent*>(event);
        QString text;
        if (compassRect().contains(helpEvent->pos())) {
            //: Tooltip of the compass in the corner of the 3D map view
            text = tr("Turn the view north up");
        } else if (const qsizetype portal = portalAt(helpEvent->pos()); portal >= 0) {
            text = portalToolTip(portal);
        } else {
            // Over an area exit, the room it leads to and the area that room is in are named
            text = roomToolTip(destinationAt(helpEvent->pos()));
        }
        if (text.isEmpty()) {
            QToolTip::hideText();
            event->ignore();
        } else {
            QToolTip::showText(helpEvent->globalPos(), text, this);
        }
        return true;
    }
    // Of the events this sees, only these try for a context; after some others, such as DeferredDelete, this object is gone
    if (event->type() != QEvent::Show && event->type() != QEvent::WindowChangeInternal) {
        return QOpenGLWidget::event(event);
    }
    if (contextCreationFailed()) {
        return QWidget::event(event);
    }
    const bool handled = QOpenGLWidget::event(event);
    if (contextCreationFailed()) {
        reportContextCreationFailure();
    }
    return handled;
}

void ModernGLWidget::resizeEvent(QResizeEvent* event)
{
    // GLWidget::resizeEvent() says why; first, as growing to it resizes the view again
    if (!event->size().isEmpty()) {
        setMinimumSize(minimumSizeHint());
    }
    // Framed before the base class, whose resize paints at once. A visible resize settles it, since
    // with no context no paint follows to do it
    if (mFrameWhenShown) {
        settleCamera();
        if (isVisible()) {
            mFrameWhenShown = false;
        }
    }
    placeSearchPanel();
    if (contextCreationFailed()) {
        QWidget::resizeEvent(event);
        return;
    }
    QOpenGLWidget::resizeEvent(event);
    reportContextCreationFailure();
}

void ModernGLWidget::paintEvent(QPaintEvent* event)
{
    if (contextCreationFailed()) {
        return;
    }
    QOpenGLWidget::paintEvent(event);
    if (contextCreationFailed()) {
        reportContextCreationFailure();
    }
}

void ModernGLWidget::showFailure(const QString& message, const QString& advice)
{
    mFailureMessage = message;
    qWarning().noquote() << "ModernGLWidget:" << message;
    if (!mpFailureLabel) {
        mpFailureLabel = new QLabel(this);
        mpFailureLabel->setAlignment(Qt::AlignCenter);
        mpFailureLabel->setWordWrap(true);
        mpFailureLabel->setAutoFillBackground(true);
        mpFailureLabel->setMargin(16);
        mpFailureLabel->setTextFormat(Qt::RichText);
        connect(mpFailureLabel, &QLabel::linkActivated, this, [this]() {
            TAppFrontend::instance()->showOptionsDialog(qsl("advanced/checkBox_experiment.3dmap.modernmapper"), mpHost.data());
        });
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(mpFailureLabel);
    }
    //: Second paragraph of the message shown in place of the 3D map when the modern 3D mapper cannot run; "Modern 3D mapper" is the checkbox on the "Experiments (unsupported)" card of the Advanced page of Settings, so translate these as they appear there, and keep the <a href="settings"> and </a> tags, which make Settings a link that opens that checkbox
    const QString tryClassic = tr("Turn off \"Modern 3D mapper\" in <a href=\"settings\">Settings</a>, Advanced, Experiments to try the classic 3D view; if that stays blank too, use the 2D map.");
    mpFailureLabel->setText(qsl("<p>%1</p><p>%2</p>").arg(message.toHtmlEscaped(), advice.isEmpty() ? tryClassic : advice.toHtmlEscaped()));
    mpFailureLabel->show();
    applyStacking();
}

void ModernGLWidget::initializeGL()
{
    initializeOpenGLFunctions();

    // A context rebuilt by floating or redocking the map gets a fresh check
    mFailureMessage.clear();
    if (mpFailureLabel) {
        mpFailureLabel->hide();
    }
    applyStacking();

    // Reparenting to another window replaces the context, and everything made in the old one goes with it
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &ModernGLWidget::cleanup);

    // Qt asks for every QOpenGLWidget's context to share with its window's, and drops the share when the platform refuses it; the window then
    // shows its own texture with the same id. A window not yet composing with OpenGL has nothing to share, which grabFramebuffer() allows
    if (const QWindow* pWindow = window()->windowHandle(); pWindow && pWindow->surfaceType() == QSurface::OpenGLSurface && !context()->shareContext()) {
        //: Shown in place of the 3D map when the window cannot show what the modern 3D mapper draws
        showFailure(tr("The modern 3D mapper cannot show its map in this window."),
                    //: Second paragraph of the message shown in place of the 3D map when the window cannot show what the modern 3D mapper draws
                    tr("On macOS this happens when the classic 3D view was opened in the same window first, from this profile or another. Restart Mudlet to use the modern 3D mapper here."));
        return;
    }

    const QSurfaceFormat actualFormat = context()->format();
    if (actualFormat.version() < qMakePair(3, 3)) {
        //: Shown in place of the 3D map when the graphics driver is too old for the modern 3D mapper; %1.%2 is the OpenGL version it offers, such as 2.1
        showFailure(tr("The modern 3D mapper needs OpenGL 3.3, but this system only provides OpenGL %1.%2.").arg(actualFormat.majorVersion()).arg(actualFormat.minorVersion()));
        return;
    }
    qDebug().nospace() << "ModernGLWidget: OpenGL " << actualFormat.majorVersion() << "." << actualFormat.minorVersion()
                       << (actualFormat.profile() == QSurfaceFormat::CoreProfile ? " core" : " compatibility") << " on " << reinterpret_cast<const char*>(glGetString(GL_RENDERER));

    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &mMaxTextureSize);

    const QColor color(backgroundColor());
    glClearColor(color.redF(), color.greenF(), color.blueF(), color.alphaF());

    // Camera controller will initialize with default view parameters

    // Enable features
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glClearDepth(1.0);

    is2DView = false;

    if (!mShaderManager.initialize()) {
        qWarning() << "Failed to initialize ShaderManager";
        //: Shown in place of the 3D map when the graphics driver rejects the modern 3D mapper's shaders
        showFailure(tr("The modern 3D mapper could not compile its shaders on this graphics driver."));
        return;
    }

    connect(&mShaderManager, &ShaderManager::shadersReloaded, this, QOverload<>::of(&QWidget::update), Qt::UniqueConnection);

    // setupBuffers() checks for GL errors through it, which it skips until initialized
    mResourceManager.initialize();

    setupBuffers();

    // Initialize geometry manager
    mGeometryManager.initialize();

    // Initialize render command queue
    mRenderCommandQueue.initialize();

    // Initialize label texture cache
    mLabelTextureCache.initialize();
}


void ModernGLWidget::setupBuffers()
{
    // Create VAO
    mVAO.create();
    mResourceManager.onVAOCreated();
    mResourceManager.checkGLError(qsl("VAO creation"));
    QOpenGLVertexArrayObject::Binder vaoBinder(&mVAO);

    // Create vertex buffer
    mVertexBuffer.create();
    mResourceManager.onBufferCreated();
    mVertexBuffer.bind();
    mVertexBuffer.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    mResourceManager.checkGLError(qsl("Vertex buffer creation"));

    // Create color buffer
    mColorBuffer.create();
    mResourceManager.onBufferCreated();
    mColorBuffer.bind();
    mColorBuffer.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    mResourceManager.checkGLError(qsl("Color buffer creation"));

    // Create normal buffer
    mNormalBuffer.create();
    mResourceManager.onBufferCreated();
    mNormalBuffer.bind();
    mNormalBuffer.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    mResourceManager.checkGLError(qsl("Normal buffer creation"));

    // Create index buffer
    mIndexBuffer.create();
    mResourceManager.onBufferCreated();
    mIndexBuffer.bind();
    mIndexBuffer.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    mResourceManager.checkGLError(qsl("Index buffer creation"));

    // Create texture coordinate buffer
    mTexCoordBuffer.create();
    mResourceManager.onBufferCreated();
    mTexCoordBuffer.bind();
    mTexCoordBuffer.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    mResourceManager.checkGLError(qsl("Texture coordinate buffer creation"));

    // Configure vertex attribute pointers (will be set during rendering)
}

void ModernGLWidget::updateMatrices()
{
    // Update camera controller with current state, but skip position updates during smooth animation
    if (!mCameraSmoothAnimating && !mPanMode) {
        mCameraController.setTarget(static_cast<float>(mMapCenterX + mViewCenterOffset.x()), static_cast<float>(mMapCenterY + mViewCenterOffset.y()), static_cast<float>(mMapCenterZ));
    }
    mCameraController.setViewportSize(width(), height());
    mCameraController.updateMatrices();
}

void ModernGLWidget::resizeGL(int w, int h)
{
    glViewport(0, 0, w, h);
    updateMatrices();
}

void ModernGLWidget::paintGL()
{
    // Start frame timing
    mFrameTimer.start();

    if (!mpMap || !mFailureMessage.isEmpty()) {
        return;
    }

    // A move is drawn, and may have taken the player to or from the place a route would be planned to
    if (mpSearchPanel && !mpSearchPanel->isHidden()) {
        mpSearchPanel->showKeys();
    }

    QOpenGLShaderProgram* shaderProgram = mShaderManager.getMainShaderProgram();
    if (!shaderProgram) {
        return;
    }

    glEnable(GL_MULTISAMPLE);

    if (mShiftMode && followingPlayer()) {
        mShiftMode = false;
    }

    if (!mShiftMode) {
        // Taken here as well as by the 2D map, so a move seen in 3D does not recenter the 2D map later
        mpMap->mNewMove = false;
        mRID = mpMap->mRoomIdHash.value(mpMap->mProfileName);
        TRoom* pRID = mpMap->mpRoomDB->getRoom(mRID);
        if (!pRID) {
            glClearDepth(1.0);
            glDepthFunc(GL_LESS);
            glClearColor(0.0, 0.0, 0.0, 1.0);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            QPainter painter(this);
            painter.setPen(QColorConstants::White);
            painter.setFont(QFont("Bitstream Vera Sans Mono", 30));
            painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);

            QString message;
            if (mpMap->mpRoomDB) {
                if (mpMap->mpRoomDB->isEmpty()) {
                    message = tr("No rooms in the map - load another one, or start mapping from scratch to begin.");
                } else {
                    message = tr("You have a map loaded (%n room(s)), but Mudlet does not know where you are at the moment.", nullptr, mpMap->mpRoomDB->size());
                }
            } else {
                message = tr("You do not have a map yet - load one, or start mapping from scratch to begin.");
            }
            painter.drawText(0, 0, (width() - 1), (height() - 1), Qt::AlignCenter | Qt::TextWordWrap, message);
            painter.end();

            return;
        }

        const int targetAID = pRID->getArea();
        if (targetAID != mAID) {
            jumpTo(targetAID, pRID->x(), pRID->y(), pRID->z());
        } else if (mRID != mPreviousRID || mMapCenterX != pRID->x() || mMapCenterY != pRID->y() || mMapCenterZ != pRID->z() || !mViewCenterOffset.isNull()) {
            startSmoothTransition(targetAID, pRID->x(), pRID->y(), pRID->z());
        }
        mPreviousRID = mRID;
    }
    if (const int playerRoomId = mpMap->mRoomIdHash.value(mpMap->mProfileName); playerRoomId != mPulsedRoomId) {
        mPulsedRoomId = playerRoomId;
        // Not from a room in another area, where it would only repaint for nothing
        if (const TRoom* pPlayerRoom = mpMap->mpRoomDB->getRoom(playerRoomId); pPlayerRoom && pPlayerRoom->getArea() == mAID && mapStyle().playerMarker == MapStyle::PlayerMarker::Pulse) {
            mPulseStartedAt = mPulseReference.elapsed();
            mPulseTimer->start();
        }
    }

    TArea* pArea = mpMap->mpRoomDB->getArea(mAID);
    if (!pArea) {
        return;
    }

    if (pArea->gridMode) {
        const QVector3D upBefore = mCameraController.getUpVector();
        const QVector3D positionBefore = mCameraController.getPosition();
        mCameraController.setGridMode(true);
        if (mCameraController.getUpVector() != upBefore || mCameraController.getPosition() != positionBefore) {
            emitCameraControls();
        }
    }

    if (mFramePending && !mDistanceRequested) {
        frameArea();
    }
    mFramePending = false;
    // QOpenGLWidget paints inside a resize sent before the view is marked visible, at a size the
    // layout may change again once the 3D controls appear, so only a visible paint settles the framing
    if (mFrameWhenShown && isVisible()) {
        settleCamera();
        mFrameWhenShown = false;
    }
    mDistanceRequested = false;

    zmax = static_cast<float>(pArea->max_z);
    zmin = static_cast<float>(pArea->min_z);

    applyStyleGeometry();

    // Clear the screen
    const QColor color(backgroundColor());
    glClearColor(color.redF(), color.greenF(), color.blueF(), color.alphaF());
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    // The QPainter that draws the overlay after the scene resets these when it ends
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Update transformation matrices
    updateMatrices();

    // Use our shader program
    shaderProgram->bind();
    // Rooms well beyond the view's center recede into the background, so a tilted view reads near to far
    const float distance = mCameraController.getScale();
    shaderProgram->setUniformValue("uFogColor", QVector3D(color.redF(), color.greenF(), color.blueF()));
    shaderProgram->setUniformValue("uFogStart", distance * scmFogStart);
    shaderProgram->setUniformValue("uFogEnd", distance * scmFogEnd);
    shaderProgram->setUniformValue("uFogMax", scmFogMax);
    // In device pixels, as the shader measures its lines and rows in them
    const auto devicePixels = static_cast<float>(devicePixelRatioF());
    shaderProgram->setUniformValue("uWireWidth", 1.5f * devicePixels);
    shaderProgram->setUniformValue("uWireGlow", 5.0f * devicePixels);
    shaderProgram->setUniformValue("uScanlines", mapStyle().postEffects.testFlag(MapStyle::PostEffect::Scanlines) ? scmScanlineDarkening : 0.0f);
    shaderProgram->setUniformValue("uScanlinePeriod", qMax(3.0f, std::round(3.0f * devicePixels)));

    queueScene();

    // Execute all queued commands
    mRenderCommandQueue.executeAll(shaderProgram, &mGeometryManager, &mResourceManager, mVAO, mVertexBuffer, mColorBuffer, mNormalBuffer, mIndexBuffer, mTexCoordBuffer);

    shaderProgram->release();
    if (mapStyle().postEffects.testFlag(MapStyle::PostEffect::Bloom)) {
        mBloom.apply(defaultFramebufferObject(), size() * devicePixelRatioF(), scmBloomStrength);
    }

    if (mapStyle().postEffects.testFlag(MapStyle::PostEffect::TiltShift)) {
        applyTiltShift();
    }
    shaderProgram->bind();
    mRenderCommandQueue.executeDeferred(shaderProgram, &mGeometryManager, &mResourceManager, mVAO, mVertexBuffer, mColorBuffer, mNormalBuffer, mIndexBuffer, mTexCoordBuffer);
    shaderProgram->release();

    QPainter painter(this);
    const MapStyle& style = mapStyle();
    paintVignette(painter);
    paintAtlasLabels(painter);
    paintPortals(painter);
    paintPlayerNote(painter);
    paintRouteStatus(painter);

    // Draw map info using contributor manager
    QColor infoColor;
    if (color.lightness() > 127) {
        infoColor = QColor(Qt::black);
    } else {
        infoColor = QColor(Qt::white);
    }
    const QColor infoBackground = style.infoBackgroundColor(mpHost->mMapInfoBg);
    if (infoBackground != mpHost->mMapInfoBg && style.infoTextColor.isValid()) {
        infoColor = style.infoTextColor;
    }
    const int infoBottom = TMapPainter::paintMapInfo(mFrameTimer, painter, mpHost, mpMap, mRID, mAID, 0, infoColor, 10, 10, width(), mFontHeight, infoBackground, style.labelFontFamily);
    paintScannerOverlay(painter, infoBottom > 10 ? infoBottom : 0);

    if (mRectangleSelecting) {
        painter.fillRect(mSelectionRectangle, QColor(190, 190, 190, 60));
    }
    paintStatusLine(painter);
    paintCompass(painter);
    paintScaleBar(painter);
    const QRect titleBlock = paintTitleBlock(painter, *pArea, infoBottom);
    paintLevelCallouts(painter, *pArea, infoBottom, titleBlock);
    paintLineLegend(painter, *pArea, infoBottom);
    const std::pair<PlatformShaft, PlatformShaft> shafts = levelPlatforms(*pArea, infoBottom);
    paintLevelPlatforms(painter, shafts);
    paintPlayerPill(painter, infoBottom, shafts);

    painter.end();
}

namespace {
// The tilt-shift blur: sharp within this part of the view's height of the player, at its strongest this far away,
// where its radius is this part of the view's height
constexpr float scmTiltShiftSharp = 0.12f;
constexpr float scmTiltShiftFull = 0.45f;
constexpr float scmTiltShiftRadius = 0.007f;
} // namespace

void ModernGLWidget::applyTiltShift()
{
    const qreal ratio = devicePixelRatioF();
    const int pixelsWide = qRound(width() * ratio);
    const int pixelsHigh = qRound(height() * ratio);
    if (mTiltShiftFailed || pixelsWide <= 0 || pixelsHigh <= 0) {
        return;
    }
    if (!mTiltShiftProgram) {
        mTiltShiftProgram = std::make_unique<QOpenGLShaderProgram>();
        if (!mTiltShiftProgram->addShaderFromSourceFile(QOpenGLShader::Vertex, qsl(":/shaders/tiltshift-vertex.glsl"))
            || !mTiltShiftProgram->addShaderFromSourceFile(QOpenGLShader::Fragment, qsl(":/shaders/tiltshift-fragment.glsl")) || !mTiltShiftProgram->link()) {
            qWarning().noquote() << "ModernGLWidget: the tilt-shift blur is left out, as its shaders failed:" << mTiltShiftProgram->log();
            mTiltShiftProgram.reset();
            mTiltShiftFailed = true;
            return;
        }
        mTiltShiftVAO.create();
    }
    const QSize size(pixelsWide, pixelsHigh);
    if (!mTiltShiftScene || mTiltShiftScene->size() != size) {
        mTiltShiftScene = std::make_unique<QOpenGLFramebufferObject>(size);
        // Qt leaves it nearest-filtered, which would make the blur's taps between texels grainy
        glBindTexture(GL_TEXTURE_2D, mTiltShiftScene->texture());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    // Focused on the player, or on the middle of the view when the player is not in it
    float focus = 0.5f;
    if (const TRoom* pPlayerRoom = mpMap->mpRoomDB->getRoom(mRID); pPlayerRoom && pPlayerRoom->getArea() == mAID) {
        const QVector3D at(static_cast<float>(pPlayerRoom->x()), static_cast<float>(pPlayerRoom->y()), static_cast<float>(pPlayerRoom->z()));
        if (const std::optional<QPointF> pixel = mCameraController.pixelForPoint(at)) {
            focus = std::clamp(1.0f - static_cast<float>(pixel->y() / height()), 0.0f, 1.0f);
        }
    }
    QOpenGLExtraFunctions* extra = context()->extraFunctions();
    extra->glBindFramebuffer(GL_READ_FRAMEBUFFER, defaultFramebufferObject());
    extra->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mTiltShiftScene->handle());
    extra->glBlitFramebuffer(0, 0, pixelsWide, pixelsHigh, 0, 0, pixelsWide, pixelsHigh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    extra->glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    glViewport(0, 0, pixelsWide, pixelsHigh);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    mTiltShiftProgram->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mTiltShiftScene->texture());
    mTiltShiftProgram->setUniformValue("uScene", 0);
    mTiltShiftProgram->setUniformValue("uTexel", QVector2D(1.0f / static_cast<float>(pixelsWide), 1.0f / static_cast<float>(pixelsHigh)));
    mTiltShiftProgram->setUniformValue("uFocus", focus);
    mTiltShiftProgram->setUniformValue("uSharp", scmTiltShiftSharp);
    mTiltShiftProgram->setUniformValue("uFull", scmTiltShiftFull);
    mTiltShiftProgram->setUniformValue("uRadius", scmTiltShiftRadius * static_cast<float>(pixelsHigh));
    {
        const QOpenGLVertexArrayObject::Binder binder(&mTiltShiftVAO);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    mTiltShiftProgram->release();
    glBindTexture(GL_TEXTURE_2D, 0);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
}

namespace {
// How a room's or exit's color shows on a level other than the viewed one
QVector4D otherLevelColor(const MapStyle& style, const QColor& drawnColor, GeometryManager::LevelFade fade, const QColor& fadeTarget, const bool above)
{
    fade.saturation = style.otherLevelSaturation(fade.saturation, above);
    return GeometryManager::fadedColor(style.otherLevelColorFor(drawnColor, above), fade, fadeTarget);
}

// How much of its own color, and of its opacity, another level's exit keeps of what its rooms keep; the rest of its
// color goes toward the background
constexpr float scmOtherLevelExitKeep = 0.4f;
constexpr float scmOtherLevelExitOpacity = 0.35f;

// Another level's exits run in long lines across the viewed level's rooms, so they recede further than the rooms they
// join, which are enough to show the level is there. Not glowing ones, which scmGlowingExitStrength already dims below
// their rooms' outlines, nor where the levels are to be seen through by their distance alone
GeometryManager::LevelFade exitFade(const int levelsAbove, const bool moreTransparent, const bool glowing)
{
    GeometryManager::LevelFade fade = GeometryManager::levelFade(levelsAbove, moreTransparent);
    if (levelsAbove != 0 && !glowing && !moreTransparent) {
        fade.opacity *= scmOtherLevelExitOpacity;
        fade.towardBackground = 1.0f - (1.0f - fade.towardBackground) * scmOtherLevelExitKeep;
    }
    return fade;
}

// Texels across the textures drawn on room tops
constexpr int scmRoomTextureSize = 128;

// An image whose clear texels keep edgeColor's hue, so that filtering does not fringe what is drawn on it with black
QImage clearImage(const QSize& size, QColor edgeColor)
{
    QImage image(size, QImage::Format_ARGB32);
    edgeColor.setAlpha(0);
    image.fill(edgeColor);
    return image;
}

QImage clearRoomTextureImage(const QColor& edgeColor)
{
    return clearImage(QSize(scmRoomTextureSize, scmRoomTextureSize), edgeColor);
}

// Texels across a room, for the text drawn beside or on it at the 2D map's proportions
constexpr int scmTextTexelsPerRoom = 48;

// Names and IDs drawn shorter than this on screen are left out, as unreadable
constexpr qreal scmMinimumTextPixels = 7.0;
// Within this many rooms' spacing of the player, a room's name is kept over its neighbors', the nearer first
constexpr float scmNamesRoundPlayer = 2.5f;
// As on the 2D map, what is drawn on a round room's top is shrunk to fit inside its circle
constexpr float scmRoundRoomInset = 0.707f;

// Outlines' widths, as a part of a room's width: around the viewed level's unbordered, opaque rooms outside grid mode, and the one hovered over
constexpr float scmLevelOutline = 0.06f;
constexpr float scmHoverOutline = 0.14f;
// An ink outline's dashes' length off the viewed level, as a part of a room's width
constexpr qreal scmInkDash = 0.12;
// An interchange's ring's width, as a part of its width
constexpr float scmInterchangeRing = 0.3f;
// How strongly the hologram style's player room is lit through, on top of its edges
constexpr float scmPlayerGlow = 0.3f;
// Glowing exits are thin enough to be all edge: at full strength their front and back faces add up to white
constexpr float scmGlowingExitStrength = 0.5f;
// How strongly ink washes around the room hovered over, and how far: a blot's rim falls well inside its shape, so the
// wash must reach further than an outline for any of it to show past the room's own blot
constexpr float scmHoverWash = 0.35f;
constexpr float scmHoverWashReach = 0.4f;
// A model block's shadow: its width as a part of the block's, how far it falls toward the south-east as a part of the
// block's width and of how high it is lifted, and how dark it is in what color. It is a thin block, raised off the
// ground just enough not to fight with it
constexpr float scmModelShadowReach = 1.9f;
constexpr float scmModelShadowOffset = 0.2f;
constexpr float scmModelShadowStrength = 0.75f;
constexpr QVector3D scmModelShadowColor(0.06f, 0.045f, 0.035f);
constexpr float scmModelShadowLift = 0.002f;
// How much further a building's shadow falls for each unit it stands taller than a room
constexpr float scmModelShadowTallReach = 0.25f;
// In rooms' heights: lower than a diorama's thinnest paving, so that its exit lines show only on the bare board
constexpr float scmDioramaPathHeight = 0.04f;
// The faint line MapStyle::pavedPathStrength draws over the paving, as a part of its path's width
constexpr float scmPavedPathWidth = 0.5f;
// A pawn's foot, body and head: each a shape, its radius, and how high its foot and how tall it is, all in halves
// of a room's width. The body narrows to a point inside the head, so a neck shows between them
struct TokenPiece
{
    GeometryManager::InstanceShape shape;
    float radius;
    float bottom;
    float height;
};
constexpr std::array<TokenPiece, 3> scmTokenPieces{{
        {GeometryManager::InstanceShape::Cylinder, 0.6f, 0.0f, 0.16f},
        {GeometryManager::InstanceShape::Cone, 0.46f, 0.16f, 1.6f},
        {GeometryManager::InstanceShape::Sphere, 0.4f, 1.06f, 0.8f},
}};
// The pawn's shadow on what it stands on, in halves of a room's width
constexpr float scmTokenShadowReach = 0.9f;
// How strongly the pawn shows through what stands between it and the camera
constexpr float scmTokenGhost = 0.35f;
// A building's roof reaches out past its walls by this much
constexpr float scmEaves = 1.12f;
// How solid a piece is that stands between the camera and the player's room or a highlighted one
constexpr float scmSeenThroughOpacity = 0.3f;
// A forest's trees: a trunk and a crown of leaves, in rooms' spacing
constexpr float scmTrunkRadius = 0.025f;
constexpr float scmTrunkHeight = 0.05f;
constexpr float scmCrownRadius = 0.12f;
// Where a forest tile's one, two or three trees stand, before each is nudged by its room
constexpr std::array<std::array<QPointF, 3>, 3> scmTreeSpots{{
        {{QPointF(0.0, 0.0), QPointF(), QPointF()}},
        {{QPointF(-0.18, -0.1), QPointF(0.15, 0.12), QPointF()}},
        {{QPointF(-0.2, -0.15), QPointF(0.18, -0.06), QPointF(-0.03, 0.19)}},
}};
// The board under the map: how far it reaches past the rooms and how thick it is, in rooms' spacing, and its wood
constexpr float scmBoardMargin = 0.6f;
constexpr float scmBoardThickness = 0.35f;
constexpr QColor scmBoardSide(138, 118, 86);
// How many pixels across a room is on screen, at the least, for MapStyle::environmentMarks to draw on it
constexpr float scmEnvironmentMarkPixels = 24.0f;
// The diamond over the player's room in a style with a pulse: how high its foot is over the room and how wide it is, as parts of
// the room's width, how many times its half width each of its halves is tall, and its lines' widths in pixels and opacities
constexpr float scmDiamondRise = 0.6f;
constexpr float scmDiamondHalfWidth = 0.5f;
constexpr float scmDiamondHalfHeight = 1.5f;
constexpr float scmDiamondLinePixels = 1.6f;
constexpr float scmDiamondGlowPixels = 5.0f;
constexpr float scmDiamondGlow = 0.18f;
constexpr float scmDiamondStemOpacity = 0.5f;
// A level platform's stations: how far apart, how large, and how many at most before the rest are counted
constexpr qreal scmPlatformStationGap = 20.0;
constexpr qreal scmPlatformStationRadius = 5.0;
constexpr int scmPlatformStations = 3;
// A label halo's reach past the text, as a part of the text's height
constexpr qreal scmLabelHalo = 0.12;
// A map label's halo's greatest reach, in texels
constexpr int scmMaxLabelHalo = 16;
// The most texels a label drawn again sharper may have
constexpr qint64 scmMaxSharpLabelTexels = 2048 * 2048;

// A text texture's halo's width in texels, on each side; a soft one reaches further, as it fades out on its way
int textHaloWidth(const QFontMetricsF& metrics, const bool haloed, const bool soft = false)
{
    return haloed ? qMax(1, qCeil(metrics.height() * scmLabelHalo * (soft ? 1.75 : 1.0))) : 0;
}
// How strongly a level's floor plate shows
constexpr float scmFloorPlateOpacity = 0.07f;

// The terminal style's glyph atlas: cells of this many texels, this many to a side
constexpr int scmGlyphCellTexels = 64;
constexpr int scmGlyphAtlasColumns = 16;
// The block, the printable ASCII characters, the exit dot and the three ground characters past them, which the atlas
// always holds first
constexpr qsizetype scmGlyphAtlasPreloaded = 1 + (u'~' - u'!' + 1) + 1 + 3;
// Clear around a character in its atlas cell, so that the smaller mipmaps of a cell do not take in its neighbors
constexpr int scmGlyphCellInset = scmGlyphCellTexels / 16;
// A character cell's side on the map: half rooms' spacing, so that an exit's line has a cell between two rooms side by side
constexpr float scmGlyphCell = 0.5f;
// A character's quad, wider than its cell as a font's em is taller than a monospace character is wide, so that it fills the cell
constexpr float scmGlyphSize = scmGlyphCell * 1.25f;
// A whole cell filled, for a cell shown in reverse video
const QString scmGlyphBlock = QString(QChar(0x2588));
// How opaque the cell under the pointer is lit, as a terminal's selection shows
constexpr float scmGlyphHoverOpacity = 0.35f;
// A symbol's underline across and down its cell, as a part of the cell
constexpr float scmGlyphUnderlineWidth = 0.7f;
constexpr float scmGlyphUnderlineHeight = 0.1f;

// A cell of the glyph atlas, in texture coordinates; filled, only the part inside its inset, where the block is drawn
QRectF glyphAtlasRect(const qsizetype cell, const bool filled = false)
{
    constexpr qreal side = 1.0 / scmGlyphAtlasColumns;
    const qsizetype column = cell % scmGlyphAtlasColumns;
    const qsizetype row = cell / scmGlyphAtlasColumns;
    // Rows run down the image, which is uploaded upside down
    const QRectF rect(column * side, 1.0 - (row + 1) * side, side, side);
    // A texel further in than the block, so that filtering does not soften its edge
    constexpr qreal inset = (scmGlyphCellInset + 1.0) / (scmGlyphCellTexels * scmGlyphAtlasColumns);
    return filled ? rect.adjusted(inset, inset, -inset, -inset) : rect;
}

// What is drawn on the tops of a set of rooms; each map is keyed by texture, so each is one draw call however many rooms share it
struct RoomDecals
{
    // On the ground the rooms stand on, which the rooms hide where they stand
    GeometryData shadows;
    QHash<GLuint, GeometryData> ground;
    GeometryData sheen;
    GeometryData selection;
    QHash<GLuint, GeometryData> symbols;
    QHash<GLuint, GeometryData> highlights;
    // Characters from the glyph atlas, as the terminal style draws rooms and exits
    GeometryData glyphs;
    QHash<GLuint, GeometryData> text;
    QHash<GLuint, GeometryData> markers;
    GeometryData playerFill;
    GeometryData player;
};

// Measured as the image text is drawn on will lay it out, whatever the screen's resolution
QFontMetricsF imageFontMetrics(const QFont& font)
{
    static const QImage metricsDevice(1, 1, QImage::Format_ARGB32);
    return QFontMetricsF(font, &metricsDevice);
}

// What sets a room's up/down/in/out markers apart: for each, none, a stub or an exit, and its door
QString exitMarkerKey(const TRoom& room)
{
    QString key;
    for (const int direction : {DIR_UP, DIR_DOWN, DIR_IN, DIR_OUT}) {
        const int state = room.getExit(direction) > 0 ? 2 : (room.exitStubs.contains(direction) ? 1 : 0);
        key.append(QString::number(state));
        if (state) {
            key.append(QString::number(room.doors.value(TRoom::dirCodeToShortString(direction))));
        }
    }
    return key;
}

// What a room's terminal character cannot show, as it shows plain stairs: an in or out exit, or a door on one of these
bool terminalMarkersNeeded(const TRoom& room)
{
    for (const int direction : {DIR_UP, DIR_DOWN, DIR_IN, DIR_OUT}) {
        const bool exit = room.getExit(direction) > 0 || room.exitStubs.contains(direction);
        if (exit && (direction == DIR_IN || direction == DIR_OUT || room.doors.value(TRoom::dirCodeToShortString(direction)) > 0)) {
            return true;
        }
    }
    return false;
}

// Lines drawn flat on rooms' tops, as triangles
struct FlatLines
{
    QVector<float> vertices;
    QVector<float> colors;
};

// Two triangles between four corners
void appendTwoTriangles(FlatLines& mesh, const std::array<QVector3D, 4>& corners, const QVector4D& color)
{
    float vertices[18];
    float* vertex = vertices;
    for (const int corner : {0, 1, 2, 0, 2, 3}) {
        *vertex++ = corners.at(corner).x();
        *vertex++ = corners.at(corner).y();
        *vertex++ = corners.at(corner).z();
    }
    const float colors[24] = {color.x(), color.y(), color.z(), color.w(), color.x(), color.y(), color.z(), color.w(), color.x(), color.y(), color.z(), color.w(),
                              color.x(), color.y(), color.z(), color.w(), color.x(), color.y(), color.z(), color.w(), color.x(), color.y(), color.z(), color.w()};
    GeometryManager::appendFloats(mesh.vertices, vertices, 18);
    GeometryManager::appendFloats(mesh.colors, colors, 24);
}

void appendBoardQuad(FlatLines& mesh, const std::array<QVector3D, 4>& corners, const QColor& color)
{
    appendTwoTriangles(mesh, corners, QVector4D(color.redF(), color.greenF(), color.blueF(), 1.0f));
}

// A wooden board under extent and a margin around it, its top at z, with a hole down to the water in each water cell
FlatLines boardMesh(const QRectF& extent, const float z, const float roomHeight, const QSet<std::pair<int, int>>& waterCells)
{
    FlatLines mesh;
    const QRectF board = extent.adjusted(-scmBoardMargin, -scmBoardMargin, scmBoardMargin, scmBoardMargin);
    const auto left = static_cast<float>(board.left());
    const auto right = static_cast<float>(board.right());
    const auto front = static_cast<float>(board.top());
    const auto back = static_cast<float>(board.bottom());
    const float under = z - scmBoardThickness;
    const auto flat = [&mesh, z](const float x0, const float y0, const float x1, const float y1) {
        appendBoardQuad(mesh, {QVector3D(x0, y0, z), QVector3D(x1, y0, z), QVector3D(x1, y1, z), QVector3D(x0, y1, z)}, MapStyle::scmBoardTop);
    };
    QMap<int, QList<int>> waterRows;
    for (const auto& [x, y] : waterCells) {
        waterRows[y].append(x);
    }
    float rowFrom = front;
    for (auto row = waterRows.begin(); row != waterRows.end(); ++row) {
        const float y0 = static_cast<float>(row.key()) - 0.5f;
        const float y1 = y0 + 1.0f;
        if (y0 > rowFrom) {
            flat(left, rowFrom, right, y0);
        }
        std::sort(row->begin(), row->end());
        float from = left;
        for (const int x : std::as_const(*row)) {
            const float x0 = static_cast<float>(x) - 0.5f;
            if (x0 > from) {
                flat(from, y0, x0, y1);
            }
            from = x0 + 1.0f;
        }
        if (right > from) {
            flat(from, y0, right, y1);
        }
        rowFrom = y1;
    }
    if (back > rowFrom) {
        flat(left, rowFrom, right, back);
    }
    // The pits' walls, where water meets the board
    const float pit = z - DioramaLayout::waterPitDepth(roomHeight);
    const QColor pitColor = scmBoardSide.darker(115);
    for (const auto& [x, y] : waterCells) {
        const float x0 = static_cast<float>(x) - 0.5f;
        const float y0 = static_cast<float>(y) - 0.5f;
        const float x1 = x0 + 1.0f;
        const float y1 = y0 + 1.0f;
        if (!waterCells.contains({x, y - 1})) {
            appendBoardQuad(mesh, {QVector3D(x0, y0, pit), QVector3D(x1, y0, pit), QVector3D(x1, y0, z), QVector3D(x0, y0, z)}, pitColor);
        }
        if (!waterCells.contains({x, y + 1})) {
            appendBoardQuad(mesh, {QVector3D(x0, y1, pit), QVector3D(x1, y1, pit), QVector3D(x1, y1, z), QVector3D(x0, y1, z)}, pitColor);
        }
        if (!waterCells.contains({x - 1, y})) {
            appendBoardQuad(mesh, {QVector3D(x0, y0, pit), QVector3D(x0, y1, pit), QVector3D(x0, y1, z), QVector3D(x0, y0, z)}, pitColor);
        }
        if (!waterCells.contains({x + 1, y})) {
            appendBoardQuad(mesh, {QVector3D(x1, y0, pit), QVector3D(x1, y1, pit), QVector3D(x1, y1, z), QVector3D(x1, y0, z)}, pitColor);
        }
    }
    appendBoardQuad(mesh, {QVector3D(left, front, under), QVector3D(right, front, under), QVector3D(right, front, z), QVector3D(left, front, z)}, MapStyle::scmBoardFront);
    appendBoardQuad(mesh, {QVector3D(left, back, under), QVector3D(right, back, under), QVector3D(right, back, z), QVector3D(left, back, z)}, MapStyle::scmBoardFront);
    appendBoardQuad(mesh, {QVector3D(left, front, under), QVector3D(left, back, under), QVector3D(left, back, z), QVector3D(left, front, z)}, scmBoardSide);
    appendBoardQuad(mesh, {QVector3D(right, front, under), QVector3D(right, back, under), QVector3D(right, back, z), QVector3D(right, front, z)}, scmBoardSide);
    appendBoardQuad(mesh, {QVector3D(left, front, under), QVector3D(right, front, under), QVector3D(right, back, under), QVector3D(left, back, under)}, scmBoardSide.darker(130));
    return mesh;
}

// A closed outline through corners on the plane at z, every piece of it dashLength long with gaps as long between,
// or solid when dashLength is 0
void appendFlatOutline(FlatLines& lines, const QList<QPointF>& corners, const float z, const float width, const QVector4D& color, const qreal dashLength)
{
    const auto piece = [&](const QPointF& from, const QPointF& to, const bool extendFrom, const bool extendTo) {
        QLineF line(from, to);
        if (line.length() <= 0.0) {
            return;
        }
        const QPointF along = (to - from) * (width / 2.0 / line.length());
        const QPointF side(-along.y(), along.x());
        // Overlapping at the corners rather than leaving notches there, but only there, as lengthening every dash
        // would close the gaps once the line is as wide as they are
        const QPointF fromEnd = extendFrom ? along : QPointF();
        const QPointF toEnd = extendTo ? along : QPointF();
        const QPointF a = from - fromEnd + side;
        const QPointF b = to + toEnd + side;
        const QPointF c = to + toEnd - side;
        const QPointF d = from - fromEnd - side;
        appendTwoTriangles(lines,
                           {QVector3D(static_cast<float>(a.x()), static_cast<float>(a.y()), z),
                            QVector3D(static_cast<float>(b.x()), static_cast<float>(b.y()), z),
                            QVector3D(static_cast<float>(c.x()), static_cast<float>(c.y()), z),
                            QVector3D(static_cast<float>(d.x()), static_cast<float>(d.y()), z)},
                           color);
    };
    qreal position = 0.0;
    for (qsizetype i = 0, total = corners.size(); i < total; ++i) {
        const QPointF from = corners.at(i);
        const QPointF to = corners.at((i + 1) % total);
        const QLineF edge(from, to);
        if (dashLength <= 0.0) {
            piece(from, to, true, true);
            continue;
        }
        // The pattern carries on round the corners, so a dash can turn one. Counted in whole dashes, as stepping a
        // float along the edge can stall on rounding
        const qreal length = edge.length();
        if (length <= 0.0) {
            continue;
        }
        const qreal period = 2.0 * dashLength;
        for (qint64 dash = static_cast<qint64>(std::floor(position / period)); dash * period < position + length; ++dash) {
            const qreal start = qMax(dash * period, position) - position;
            const qreal end = qMin(dash * period + dashLength, position + length) - position;
            if (end > start) {
                piece(edge.pointAt(start / length), edge.pointAt(end / length), start <= 0.0, end >= length);
            }
        }
        position += length;
    }
}

QVector4D labelTint(const MapStyle& style)
{
    const QColor& tint = style.labelTint;
    return tint.isValid() ? QVector4D(tint.redF(), tint.greenF(), tint.blueF(), tint.alphaF()) : QVector4D(1.0f, 1.0f, 1.0f, 1.0f);
}

// Whether the style draws every room as a plain block that only the map changes, which the kept scene can hold;
// the others shape, outline or stamp rooms from frame to frame, so each frame makes their blocks
bool roomsKeptInScene(const MapStyle& style)
{
    const bool plainEdges = style.edges == MapStyle::Edges::ViewedLevelRim || style.edges == MapStyle::Edges::ViewedLevelBase;
    const bool plainMarker = style.playerMarker != MapStyle::PlayerMarker::Seal && style.playerMarker != MapStyle::PlayerMarker::Token;
    return plainEdges && plainMarker && !style.environmentKits && style.glyphs == MapStyle::Glyphs::RoomSymbols;
}
} // namespace

GLuint ModernGLWidget::cachedRoomTexture(const QString& key)
{
    const GLuint texture = mLabelTextureCache.imageTexture(key);
    if (texture) {
        mRoomTexturesInUse.insert(key);
        mRoomTexturesKept.insert(key);
    }
    return texture;
}

bool ModernGLWidget::roomForAnotherTexture(const QString& key)
{
    // Those the last frame used are kept too where there is room, so turning the view does not drop and make again
    // what it shows a moment later; past that, only this frame's
    if (mLabelTextureCache.makeRoomForImageTexture(mMaxRoomTextures, mRoomTexturesKept) || mLabelTextureCache.makeRoomForImageTexture(mMaxRoomTextures, mRoomTexturesInUse)) {
        return true;
    }
    if (!mRoomTextureLimitWarned) {
        mRoomTextureLimitWarned = true;
        qWarning().nospace() << "ModernGLWidget: this view needs more than " << mMaxRoomTextures << " different room symbols, IDs, markers and names, so some are not shown, the first being " << key;
    }
    return false;
}

GLuint ModernGLWidget::addRoomTexture(const QString& key, const QImage& image)
{
    const GLuint texture = mLabelTextureCache.addImageTexture(key, image);
    if (texture) {
        mRoomTexturesInUse.insert(key);
        mRoomTexturesKept.insert(key);
    }
    return texture;
}

GLuint ModernGLWidget::symbolTexture(const QString& symbol, const QColor& color)
{
    const QFont& font = mpMap->mMapSymbolFont;
    const qreal fudgeFactor = mpMap->mMapSymbolFontFudgeFactor;
    // A symbol given a light color of its own is drawn as it was, rather than lost on the tag
    const QColor plate = mapStyle().symbolPlate;
    if (plate.isValid() && MapStyle::readsOnPlate(color, plate)) {
        return imageTexture(qsl("symbol|%1|%2|%3|%4|%5").arg(color.name(QColor::HexArgb), font.key(), QString::number(fudgeFactor), plate.name(QColor::HexArgb), symbol),
                            [&symbol, &color, &plate, &font, fudgeFactor] {
                                return MapDecals::taggedSymbol(symbol, color, plate, font, fudgeFactor, scmRoomTextureSize);
                            });
    }
    const QString key = qsl("symbol|%1|%2|%3|%4").arg(color.name(QColor::HexArgb), font.key(), QString::number(fudgeFactor), symbol);
    if (const GLuint texture = cachedRoomTexture(key)) {
        return texture;
    }
    if (mLabelTextureCache.imageTextureFailed(key) || !roomForAnotherTexture(key)) {
        return 0;
    }

    QImage image = clearRoomTextureImage(color);
    QPainter painter(&image);
    ushort fontSize = 1;
    RoomAppearance::paintSymbol(painter, image.rect(), symbol, color, font, fudgeFactor, fontSize);
    painter.end();
    return addRoomTexture(key, image);
}

GLuint ModernGLWidget::discTexture(const QString& key, const QGradientStops& stops)
{
    if (const GLuint texture = cachedRoomTexture(key)) {
        return texture;
    }
    if (mLabelTextureCache.imageTextureFailed(key) || !roomForAnotherTexture(key)) {
        return 0;
    }

    QImage image = clearRoomTextureImage(stops.isEmpty() ? QColor(Qt::transparent) : stops.constLast().second);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal radius = scmRoomTextureSize / 2.0;
    const QPointF center(radius, radius);
    QRadialGradient gradient(center, radius);
    gradient.setStops(stops);
    painter.setPen(Qt::NoPen);
    painter.setBrush(gradient);
    painter.drawEllipse(center, radius, radius);
    painter.end();
    return addRoomTexture(key, image);
}

GLuint ModernGLWidget::imageTexture(const QString& key, const std::function<QImage()>& makeImage)
{
    if (const GLuint texture = cachedRoomTexture(key)) {
        return texture;
    }
    if (mLabelTextureCache.imageTextureFailed(key) || !roomForAnotherTexture(key)) {
        return 0;
    }
    return addRoomTexture(key, makeImage());
}

GLuint ModernGLWidget::squareTexture(const QColor& color)
{
    const QString key = qsl("square|%1").arg(color.name(QColor::HexArgb));
    if (const GLuint texture = cachedRoomTexture(key)) {
        return texture;
    }
    if (mLabelTextureCache.imageTextureFailed(key) || !roomForAnotherTexture(key)) {
        return 0;
    }

    QImage image(scmRoomTextureSize, scmRoomTextureSize, QImage::Format_ARGB32);
    image.fill(color);
    return addRoomTexture(key, image);
}

// As the 2D map shades a selected room: from clear at one corner to blue at the opposite one
GLuint ModernGLWidget::selectionTexture(const bool round)
{
    const QString key = round ? qsl("selection|round") : qsl("selection");
    if (const GLuint texture = cachedRoomTexture(key)) {
        return texture;
    }
    if (mLabelTextureCache.imageTextureFailed(key) || !roomForAnotherTexture(key)) {
        return 0;
    }

    QImage image = clearRoomTextureImage(QColor(Qt::blue));
    QPainter painter(&image);
    QLinearGradient gradient(QPointF(0.0, 0.0), QPointF(scmRoomTextureSize, scmRoomTextureSize));
    QColor clearBlue(Qt::blue);
    clearBlue.setAlpha(0);
    gradient.setColorAt(0.2, clearBlue);
    gradient.setColorAt(1.0, QColor(Qt::blue));
    if (round) {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(gradient);
        painter.drawEllipse(QRectF(image.rect()));
    } else {
        painter.fillRect(image.rect(), gradient);
    }
    painter.end();
    return addRoomTexture(key, image);
}

GLuint ModernGLWidget::exitMarkerTexture(const TRoom& room, const QColor& roomColor, const bool round, const bool gridMode, const bool exitMarkers)
{
    // Most rooms have none, and finding that out needs no key built for every room every frame
    const bool specialExitMarker = mpHost && mpHost->mMapperShowSpecialExitMarkers && TMapPainter::specialExitDotNeeded(room, gridMode);
    bool anyMarker = specialExitMarker;
    for (const int direction : {DIR_UP, DIR_DOWN, DIR_IN, DIR_OUT}) {
        anyMarker = anyMarker || (exitMarkers && (room.getExit(direction) > 0 || room.exitStubs.contains(direction)));
    }
    if (!anyMarker) {
        return 0;
    }
    // Without them the texture is a room's with no markers, and shares its key
    const QString markers = exitMarkers ? exitMarkerKey(room) : qsl("0000");
    const QColor markerColor = ExitAppearance::contrastColor(roomColor);
    QString key = qsl("markers|%1|%2").arg(markerColor.name(), markers);
    if (specialExitMarker) {
        key.append(round ? qsl("|sr") : qsl("|s"));
    }
    if (const GLuint texture = cachedRoomTexture(key)) {
        return texture;
    }
    if (mLabelTextureCache.imageTextureFailed(key) || !roomForAnotherTexture(key)) {
        return 0;
    }

    return addRoomTexture(key, exitMarkerImage(room, roomColor, exitMarkers, specialExitMarker, round));
}

QImage ModernGLWidget::exitMarkerImage(const TRoom& room, const QColor& roomColor, const bool exitMarkers, const bool specialExitMarker, const bool round)
{
    QImage image = clearRoomTextureImage(ExitAppearance::contrastColor(roomColor));
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    QPen pen;
    const qreal center = scmRoomTextureSize / 2.0;
    if (exitMarkers) {
        ExitAppearance::paintExitMarkers(painter, pen, room, center, center, scmRoomTextureSize, scmRoomTextureSize, roomColor, false);
    }
    if (specialExitMarker) {
        ExitAppearance::paintSpecialExitMarker(painter, center, center, scmRoomTextureSize, scmRoomTextureSize, 0.0, round);
    }
    painter.end();
    return image;
}

GLuint ModernGLWidget::textTexture(const QString& key, const QString& text, const QFont& font, const QFontMetricsF& metrics, const QColor& color, QSize& size, const QColor& halo, const bool softHalo)
{
    const int haloWidth = textHaloWidth(metrics, halo.isValid(), softHalo);
    size = QSize(qMax(1, qCeil(metrics.horizontalAdvance(text))) + 2 * haloWidth, qMax(1, qCeil(metrics.height())) + 2 * haloWidth);
    if (const GLuint texture = cachedRoomTexture(key)) {
        return texture;
    }
    if (mLabelTextureCache.imageTextureFailed(key) || !roomForAnotherTexture(key)) {
        return 0;
    }

    QImage image = clearImage(size, halo.isValid() ? halo : color);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(font);
    if (halo.isValid()) {
        QPainterPath path;
        path.addText(haloWidth, haloWidth + metrics.ascent(), font, text);
        painter.setRenderHint(QPainter::Antialiasing);
        if (softHalo) {
            // Rims ever wider, each laid over the narrower ones, so that by the letters they add up to nearly the
            // halo's own opacity and it fades out from there; an opaque one could not fade
            // Enough rims to look smooth, but no more, as each is a stroke of the whole text
            const int rims = qBound(2, haloWidth, 8);
            QColor rim = halo;
            rim.setAlphaF(1.0 - std::pow(1.0 - 0.97 * halo.alphaF(), 1.0 / rims));
            for (int index = rims; index >= 1; --index) {
                painter.strokePath(path, QPen(rim, 2.0 * haloWidth * index / rims, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            }
        } else {
            painter.strokePath(path, QPen(halo, 2.0 * haloWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        }
        painter.fillPath(path, color);
    } else {
        painter.setPen(color);
        painter.drawText(image.rect(), Qt::AlignCenter, text);
    }
    painter.end();
    return addRoomTexture(key, image);
}

const ModernGLWidget::HaloedLabel& ModernGLWidget::haloedLabel(const int labelId, const QPixmap& pixmap, const QColor& halo, const int backgroundAlpha)
{
    HaloedLabel& haloed = mHaloedLabels[{mAID, labelId}];
    if (haloed.sourceKey == pixmap.cacheKey() && haloed.halo == halo.rgba() && !haloed.pixmap.isNull()) {
        return haloed;
    }
    const QImage source = pixmap.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    // As wide on screen however sharp the label is drawn
    const qreal ratio = pixmap.devicePixelRatio();
    const int reach = qRound(qBound(2.0, std::round(source.height() / ratio * scmLabelHalo / 2.0), static_cast<qreal>(scmMaxLabelHalo)) * ratio);
    // The letters' shape in the halo's color, stamped all round them: only what is more opaque than the label's
    // background, so that the box behind the letters grows no band over what is round it
    QImage shape(source.size(), QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < source.height(); ++y) {
        const auto* in = reinterpret_cast<const QRgb*>(source.constScanLine(y));
        auto* out = reinterpret_cast<QRgb*>(shape.scanLine(y));
        for (int x = 0; x < source.width(); ++x) {
            const int alpha = qAlpha(in[x]);
            out[x] = alpha > backgroundAlpha ? qPremultiply(qRgba(halo.red(), halo.green(), halo.blue(), (alpha - backgroundAlpha) * 255 / (255 - backgroundAlpha))) : 0;
        }
    }
    // Every point within reach of the shape, without a gap however fine the shape: widened across one texel at a
    // time, and each row of the disc drawn once the shape is as wide as that row needs
    QImage widened(source.width() + 2 * reach, source.height() + 2 * reach, QImage::Format_ARGB32_Premultiplied);
    widened.fill(Qt::transparent);
    QImage image(widened.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    for (int width = 0; width <= reach; ++width) {
        {
            QPainter widener(&widened);
            widener.drawImage(QPoint(reach - width, reach), shape);
            widener.drawImage(QPoint(reach + width, reach), shape);
        }
        for (int row = -reach; row <= reach; ++row) {
            if (static_cast<int>(std::floor(std::sqrt(static_cast<double>(reach * reach - row * row)))) == width) {
                painter.drawImage(QPoint(0, row), widened);
            }
        }
    }
    painter.drawImage(QPoint(reach, reach), source);
    painter.end();
    haloed.sourceKey = pixmap.cacheKey();
    haloed.halo = halo.rgba();
    haloed.pixmap = QPixmap::fromImage(image);
    haloed.pixmap.setDevicePixelRatio(pixmap.devicePixelRatio());
    haloed.margin = QPointF(static_cast<qreal>(reach) / qMax(1, source.width()), static_cast<qreal>(reach) / qMax(1, source.height()));
    return haloed;
}

qsizetype ModernGLWidget::glyphAtlasCell(const QString& text, const bool add)
{
    if (mGlyphAtlasCells.isEmpty()) {
        // What a map shows most, so that the atlas seldom has to be drawn again
        QStringList preloaded{scmGlyphBlock};
        for (char16_t character = u'!'; character <= u'~'; ++character) {
            preloaded.append(QString(QChar(character)));
        }
        preloaded.append(QString(RoomAppearance::terminalExitDot));
        // So that a room past a full atlas still shows its ground
        for (const QString& kitName : EnvironmentKit::names()) {
            if (const QString ground = RoomAppearance::groundGlyph(*EnvironmentKit::fromName(kitName), false); !preloaded.contains(ground)) {
                preloaded.append(ground);
            }
        }
        for (const QString& cellText : preloaded) {
            mGlyphAtlasIndex.insert(cellText, mGlyphAtlasCells.size());
            mGlyphAtlasCells.append(cellText);
        }
        Q_ASSERT(mGlyphAtlasCells.size() == scmGlyphAtlasPreloaded);
    }
    if (const auto found = mGlyphAtlasIndex.constFind(text); found != mGlyphAtlasIndex.cend()) {
        return *found;
    }
    if (!add || mGlyphAtlasCells.size() >= scmGlyphAtlasColumns * scmGlyphAtlasColumns) {
        return -1;
    }
    mGlyphAtlasIndex.insert(text, mGlyphAtlasCells.size());
    mGlyphAtlasCells.append(text);
    return mGlyphAtlasCells.size() - 1;
}

QFont ModernGLWidget::terminalGlyphFont(const MapStyle& style) const
{
    QFont font = style.labelFont(mpMap->mMapSymbolFont);
    font.setBold(true);
    font.setStyleStrategy(QFont::StyleStrategy(QFont::PreferNoShaping | QFont::PreferAntialias | QFont::PreferOutline));
    return font;
}

bool ModernGLWidget::groundGlyphShown(const QFont& font, const QString& glyph)
{
    if (const QString fontKey = font.key(); fontKey != mGroundGlyphsFontKey) {
        mGroundGlyphsFontKey = fontKey;
        mGroundGlyphShown.clear();
    }
    if (const auto found = mGroundGlyphShown.constFind(glyph); found != mGroundGlyphShown.cend()) {
        return *found;
    }
    return *mGroundGlyphShown.insert(glyph, RoomAppearance::fontShows(font, glyph));
}

GLuint ModernGLWidget::glyphAtlasTexture(const QFont& font)
{
    const QString key = qsl("glyphs");
    const QString fontKey = font.key();
    if (mGlyphAtlasDrawnCells == mGlyphAtlasCells.size() && mGlyphAtlasFontKey == fontKey) {
        if (const GLuint texture = cachedRoomTexture(key)) {
            return texture;
        }
    }
    if (mLabelTextureCache.imageTextureFailed(key) || (!mLabelTextureCache.imageTexture(key) && !roomForAnotherTexture(key))) {
        return 0;
    }

    constexpr int side = scmGlyphCellTexels * scmGlyphAtlasColumns;
    QImage image = clearImage(QSize(side, side), QColor(Qt::white));
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setPen(QColor(Qt::white));
    constexpr int room = scmGlyphCellTexels - 2 * scmGlyphCellInset;
    for (qsizetype cell = 0; cell < mGlyphAtlasCells.size(); ++cell) {
        const QRect cellRect((cell % scmGlyphAtlasColumns) * scmGlyphCellTexels, (cell / scmGlyphAtlasColumns) * scmGlyphCellTexels, scmGlyphCellTexels, scmGlyphCellTexels);
        const QString& text = mGlyphAtlasCells.at(cell);
        if (text == scmGlyphBlock) {
            painter.fillRect(cellRect.adjusted(scmGlyphCellInset, scmGlyphCellInset, -scmGlyphCellInset, -scmGlyphCellInset), QColor(Qt::white));
            continue;
        }
        QFont cellFont = font;
        cellFont.setPixelSize(room);
        // A symbol of more than one character is shrunk to fit across the cell
        const qreal width = imageFontMetrics(cellFont).horizontalAdvance(text);
        if (width > room) {
            cellFont.setPixelSize(qMax(1, static_cast<int>(room * room / width)));
        }
        painter.setFont(cellFont);
        painter.drawText(cellRect, Qt::AlignCenter, text);
    }
    painter.end();
    const GLuint texture = addRoomTexture(key, image);
    if (texture) {
        mGlyphAtlasDrawnCells = mGlyphAtlasCells.size();
        mGlyphAtlasFontKey = fontKey;
    }
    return texture;
}

void ModernGLWidget::renderRooms()
{
    if (!mpMap || !mpMap->mpRoomDB) {
        return;
    }

    TArea* pArea = mpMap->mpRoomDB->getArea(mAID);
    if (!pArea) {
        return;
    }

    // Again, for a room pass run on its own; when the exits' pass has just done so, all this does is cull
    refreshScene();

    // Always enable depth testing
    auto enableDepthCommand = std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_TEST);
    mRenderCommandQueue.addCommand(std::move(enableDepthCommand));

    const int playerRoomId = mpMap->mRoomIdHash.value(mpMap->mProfileName);
    const MapStyle& style = mapStyle();
    // What each level fades toward, worked out once a frame rather than for every room and character on it
    QHash<int, QColor> fadeTargets;
    const auto fadeTargetOf = [this, &fadeTargets](const int z) {
        auto found = fadeTargets.constFind(z);
        if (found == fadeTargets.cend()) {
            found = fadeTargets.insert(z, levelFadeTarget(z));
        }
        return *found;
    };
    const QColor background = backgroundColor();
    const QColor contrast = ExitAppearance::contrastColor(background);
    const bool inkLozenges = style.edges == MapStyle::Edges::InkLozenges;
    const bool modelBlocks = style.edges == MapStyle::Edges::ModelBlocks;
    RenderCommand::Shading roomShading = style.lit ? RenderCommand::Shading::Lit : RenderCommand::Shading::Unlit;
    if (inkLozenges) {
        roomShading = RenderCommand::Shading::InkLozenge;
    } else if (modelBlocks) {
        roomShading = RenderCommand::Shading::ModelBlock;
    }
    const bool terminal = style.glyphs == MapStyle::Glyphs::Terminal;
    const bool wireframes = style.edges == MapStyle::Edges::GlowingWireframes;
    const bool pulse = style.playerMarker == MapStyle::PlayerMarker::Pulse;
    const bool seal = style.playerMarker == MapStyle::PlayerMarker::Seal;
    const bool token = style.playerMarker == MapStyle::PlayerMarker::Token;
    // How far the player's pulse has spread, from 0 to 1, or less than 0 for none
    const float pulseSpread = pulse && mPulseStartedAt ? qMin(static_cast<float>(mPulseReference.elapsed() - *mPulseStartedAt) / static_cast<float>(scmPulseMilliseconds), 1.0f) : -1.0f;
    const bool groundGlyphs = terminal && style.groundGlyphs;
    const QFont groundFont = groundGlyphs ? terminalGlyphFont(style) : QFont();

    const bool moreTransparent = mpHost->experimentEnabled(qsl("experiment.rendering.more-transparent"));
    const bool playerIcon = mpHost->experimentEnabled(qsl("experiment.3d-player-icon"));

    const float roomSize = 2.0f / scale;
    const float roomHeight = 2.0f / scale / zFlattening;
    const bool round = style.roundRooms(mpHost->mBubbleMode);
    const GeometryManager::InstanceShape roomShape = round ? GeometryManager::InstanceShape::Cylinder : GeometryManager::InstanceShape::Box;
    const float symbolSize = round ? roomSize * scmRoundRoomInset : roomSize;
    // As on the 2D map, a border of thickness 1 is this much of the room's width, and grows outward
    const float borderUnit = mpHost->mRoomBorderSize > 0.0 ? roomSize / static_cast<float>(mpHost->mRoomBorderSize) : 0.0f;
    const QVector3D screenRight = mCameraController.screenRight();
    const QVector3D screenUp = mCameraController.screenUp();
    const auto [groundRight, groundUp] = GeometryManager::groundAxes(screenRight, screenUp);

    // As on the 2D map: room IDs in place of symbols, bold, sized so that the area's longest fits
    // The terminal style writes a room's ID in its cell with its other characters
    const bool showRoomIds = mpHost->mShowRoomID && !terminal;
    const bool terminalIds = mpHost->mShowRoomID && terminal;
    QFont idFont = style.roomIdFont(mpMap->mMapSymbolFont);
    float idTexel = 0.0f;
    QString idFontKey;
    std::optional<QFontMetricsF> idMetrics;
    if (showRoomIds) {
        const int maxRoomId = mSceneMaxRoomId;
        idFont.setBold(true);
        idFont.setStyleStrategy(QFont::StyleStrategy(QFont::PreferNoShaping | QFont::PreferAntialias | QFont::PreferOutline));
        idFont.setPixelSize(scmTextTexelsPerRoom);
        idFontKey = idFont.key();
        idMetrics.emplace(imageFontMetrics(idFont));
        const qreal widest = idMetrics->horizontalAdvance(QString(QString::number(maxRoomId).size(), QLatin1Char('8')));
        idTexel = 0.9f * symbolSize / static_cast<float>(qMax(widest, idMetrics->height()));
    }
    // Before any of this frame's textures is asked for, as only those in it and the last frame's are kept from eviction
    mRoomTexturesKept = mRoomTexturesInUse;
    mRoomTexturesInUse.clear();
    // Before any room's own, so that a view short of room for textures still washes every room
    if (style.washReach > 0.0f) {
        for (int variant = 0; variant < MapDecals::scmWashVariants; ++variant) {
            washTexture(variant);
        }
    }
    // A digit's texture and size by its color and character. Made before any room's other textures, so
    // that a view short of room for textures keeps its IDs whole
    QHash<std::pair<QRgb, char16_t>, std::pair<GLuint, QSize>> digitTextures;
    if (showRoomIds) {
        QList<QColor> idColors{QColor(Qt::black), QColor(Qt::white)};
        // A style that sets its own text color uses it whatever the room's color, so any room's stands for all
        if (const QColor styleIdColor = style.roomIdColor(Qt::black); !idColors.contains(styleIdColor)) {
            idColors.append(styleIdColor);
        }
        for (const QColor& idColor : idColors) {
            for (char16_t digit = u'0'; digit <= u'9'; ++digit) {
                const QString text(QChar{digit});
                QSize size;
                const GLuint texture = textTexture(qsl("digit|%1|%2|%3").arg(idColor.name(), idFontKey, text), text, idFont, *idMetrics, idColor, size);
                digitTextures.insert({idColor.rgba(), digit}, {texture, size});
            }
        }
    }

    const bool showRoomNames = mpMap->getRoomNamesShown() && !pArea->gridMode;
    QFont nameFont = style.labelFont(mpMap->mMapSymbolFont);
    bool namesGivenFont = false;
    if (showRoomNames) {
        // Only a font that is set: QFont::fromString() warns about an empty one, every frame
        const QString nameFontString = mpMap->mUserData.value(ROOM_UI_NAMEFONT);
        if (QFont font; !nameFontString.isEmpty() && font.fromString(nameFontString)) {
            nameFont = font;
            namesGivenFont = true;
        }
        nameFont.setItalic(!namesGivenFont && style.labelItalic);
        nameFont.setUnderline(false);
        nameFont.setOverline(false);
        nameFont.setStrikeOut(false);
        nameFont.setBold(namesGivenFont || !style.roomNameColor.isValid() || style.roomNameBold);
        nameFont.setStyleStrategy(QFont::StyleStrategy(QFont::PreferNoShaping | QFont::PreferAntialias | QFont::PreferOutline));
        nameFont.setPointSizeF(scmTextTexelsPerRoom / 2.0);
    }
    const QVector4D nameTint = labelTint(style);
    struct RoomName
    {
        // On the map, where a name lying on it is centered, or the top middle of one standing up
        QVector3D center;
        QColor color;
        QString name;
        QVector4D tint;
        RoomDecals* decals;
        int roomId;
        GeometryManager::NamePriority priority;
    };
    const TRoom* playerRoom = mpMap->mpRoomDB->getRoom(playerRoomId);
    const std::optional<QVector3D> playerSpot = playerRoom && playerRoom->getArea() == mAID ? std::optional<QVector3D>(QVector3D(playerRoom->x(), playerRoom->y(), playerRoom->z())) : std::nullopt;
    QList<RoomName> roomNames;
    const float textTexel = roomSize / scmTextTexelsPerRoom;
    const float nameTexel = textTexel * (namesGivenFont ? 1.0f : style.roomNameScale);
    struct RoomIdText
    {
        int roomId = 0;
        bool onViewedLevel = false;
        QVector3D center;
        QList<std::pair<GLuint, QSize>> digits;
        int width = 0;
        int height = 0;
        QVector4D tint;
        RoomDecals* decals = nullptr;
    };
    QList<RoomIdText> roomIdTexts;
    mRoomIdsDrawn.clear();
    struct RoomSymbol
    {
        int roomId = 0;
        QString symbol;
        QColor color;
        QVector3D center;
        QVector4D tint;
        RoomDecals* decals = nullptr;
    };
    // By symbol and color, as finding one's texture means building its key; a texture this frame uses is not dropped
    QHash<std::pair<QString, QRgb>, GLuint> symbolTextures;
    const auto queueSymbol = [this, symbolSize, &screenRight, &screenUp, &symbolTextures](const RoomSymbol& roomSymbol) {
        auto found = symbolTextures.constFind({roomSymbol.symbol, roomSymbol.color.rgba()});
        if (found == symbolTextures.cend()) {
            found = symbolTextures.insert({roomSymbol.symbol, roomSymbol.color.rgba()}, symbolTexture(roomSymbol.symbol, roomSymbol.color));
        }
        if (const GLuint texture = *found) {
            GeometryData& batch = roomSymbol.decals->symbols[texture];
            batch.textureId = texture;
            GeometryManager::appendGroundQuad(batch, roomSymbol.center, symbolSize, screenRight, screenUp, roomSymbol.tint);
        }
    };
    // As on the 2D map, a room shows its symbol where its ID is not drawn
    QList<RoomSymbol> symbolsInPlaceOfIds;

    // Made before any symbol, so a view short of room for textures still shows where the player is
    GLuint playerRoomTexture = 0;
    GLuint playerRoomFillTexture = 0;
    const bool playerPill = style.playerMarker == MapStyle::PlayerMarker::Pill;
    if (playerPill && pArea->getAreaRooms().contains(playerRoomId)) {
        const QColor bullseyeColor = style.exitColor(contrast);
        playerRoomTexture = imageTexture(qsl("bullseye|%1").arg(bullseyeColor.name(QColor::HexArgb)), [bullseyeColor] {
            return MapDecals::bullseye(bullseyeColor, scmRoomTextureSize);
        });
    }
    if (!terminal && !playerPill && !pulse && !seal && !token && pArea->getAreaRooms().contains(playerRoomId)) {
        // The strong highlight is the original style over a translucent red room
        const int style = mpHost->mMapStrongHighlight ? 0 : mpMap->mPlayerRoomStyle;
        const bool themed = mapStyle().themesPlayerMarker(mpMap->mPlayerRoomStyle, mpHost->mMapStrongHighlight);
        if (themed && mapStyle().playerRing == MapStyle::PlayerRing::Thin) {
            const QColor ringColor = playerMarkerColor();
            playerRoomTexture = discTexture(qsl("playerThin|%1").arg(ringColor.name(QColor::HexArgb)), MapDecals::thinPlayerRingStops(ringColor));
        } else if (themed && mapStyle().playerRing == MapStyle::PlayerRing::Crosshair) {
            const QColor markColor = playerMarkerColor();
            playerRoomTexture = imageTexture(qsl("playerCrosshair|%1").arg(markColor.name(QColor::HexArgb)), [markColor] {
                return MapDecals::registrationMark(markColor, scmRoomTextureSize);
            });
        } else {
            const QString key = qsl("player|%1|%2|%3|%4")
                                        .arg(QString::number(style),
                                             QString::number(mpMap->mPlayerRoomInnerDiameterPercentage),
                                             mpMap->mPlayerRoomInnerColor.name(QColor::HexArgb),
                                             mpMap->mPlayerRoomOuterColor.name(QColor::HexArgb));
            playerRoomTexture = discTexture(key, RoomAppearance::playerRoomStops(style, mpMap->mPlayerRoomInnerDiameterPercentage, mpMap->mPlayerRoomInnerColor, mpMap->mPlayerRoomOuterColor));
        }
        if (mpHost->mMapStrongHighlight) {
            const QColor fill = RoomAppearance::strongHighlightFillColor();
            playerRoomFillTexture = round ? discTexture(qsl("disc|%1").arg(fill.name(QColor::HexArgb)), {{0.0, fill}, {1.0, fill}}) : squareTexture(fill);
        }
    }

    QVector<CubeInstanceData> roomInstances;
    // The player's room, stamped over the others
    QVector<CubeInstanceData> sealInstances;
    // By InstanceShape: the pieces of the token standing on the player's room, and those of the diorama's kits
    using ShapeInstances = std::array<QVector<CubeInstanceData>, 5>;
    ShapeInstances tokenInstances;
    ShapeInstances kitInstances;
    // Drawn after the viewed level's decals, so that the rooms they stand in front of show through them
    ShapeInstances seenThroughInstances;
    QVector<CubeInstanceData> waterInstances;
    const bool kits = style.environmentKits;
    const QHash<int, DioramaLayout::Piece> noPieces;
    const QHash<int, DioramaLayout::Piece>& pieces = kits ? dioramaPieces(*pArea) : noPieces;
    if (!kits) {
        // So that a diorama chosen again starts settled rather than from the fade it was left in
        mPieceOpacity.clear();
        mPieceFadeArea = -1;
    }
    const QHash<int, float> pieceOpacity = kits ? pieceOpacities(*pArea, pieces, playerRoomId) : QHash<int, float>();
    // Where the board is cut away for water to lie below it
    QSet<std::pair<int, int>> waterCells;
    QVector<CubeInstanceData> borderInstances;
    QVector<CubeInstanceData> outlineInstances;
    const bool inkOutlines = style.edges == MapStyle::Edges::InkOutlines;
    const bool stationRings = style.edges == MapStyle::Edges::StationRings;
    const QColor ink = style.exitColor(contrast);
    // By level, drawn with that level's rooms
    QHash<int, QVector<InkOutline>> roomOutlines;
    // MapStyle::ringColor() by environment color, as finding one takes a search
    QHash<QRgb, QColor> ringColors;
    // What is on the opaque rooms, by level, drawn with the see-through rooms of its level
    QMap<int, RoomDecals> opaqueDecals;
    // Rooms and borders drawn see-through, with what is on them, by level: drawn after the opaque rooms
    struct SeeThroughLevel
    {
        QVector<CubeInstanceData> cubes;
        // Drawn as glowing edges, added onto what is under them
        QVector<CubeInstanceData> wires;
        // Filled with light, added onto what is under them before the edges
        QVector<CubeInstanceData> glows;
        // Soft shadows on the ground under the level's blocks, and on the player's room under its token
        QVector<CubeInstanceData> shadows;
        QVector<CubeInstanceData> tokenShadows;
        // Round soft patches on the ground: the shadows of trees
        QVector<CubeInstanceData> patches;
        RoomDecals decals;
    };
    QMap<int, SeeThroughLevel> seeThroughLevels;
    // A room's characters, drawn once the glyph atlas holds all of them
    struct TerminalCell
    {
        int roomId = 0;
        // The room's character, or its ID written out
        QString text;
        bool id = false;
        QVector3D center;
        QVector4D color;
        // In reverse video: the cell filled with color, the text in reverseColor
        bool reverse = false;
        QVector4D reverseColor;
        bool hovered = false;
        RoomDecals* decals = nullptr;
        // For a symbol, the character the room would have without it
        QString plain;
        // A line under the character in this color; no alpha for none
        QVector4D underline;
    };
    QList<TerminalCell> terminalCells;
    // The cells rooms are in, as doubled map coordinates, and their levels: no exit's character goes over one
    QSet<std::pair<std::pair<qint64, qint64>, int>> roomCells;
    const QSet<int> emptySelection;
    const QSet<int>& selection = mp2DMap ? mp2DMap->mMultiSelectionSet : emptySelection;
    const GLuint selectionTextureId = selection.isEmpty() ? 0 : selectionTexture(round);
    const int hoveredBefore = mHoveredRoomId;
    GLuint sheenTexture = 0;
    GLuint shadowTexture = 0;
    if (style.shadedBlocks) {
        sheenTexture = imageTexture(qsl("sheen|%1").arg(round), [round] {
            return MapDecals::blockSheen(round, scmRoomTextureSize);
        });
        shadowTexture = imageTexture(qsl("shadow|%1").arg(round), [round] {
            return MapDecals::blockShadow(round, scmRoomTextureSize);
        });
    }
    // A decal lying flat on the map, its image's first row to the north whichever way the view faces
    const auto appendMapQuad = [](GeometryData& batch, const QVector3D& center, const float size, const QVector4D& tint) {
        GeometryManager::appendQuad(batch, center - QVector3D(size / 2.0f, size / 2.0f, 0.0f), QVector3D(size, 0.0f, 0.0f), QVector3D(0.0f, size, 0.0f), tint);
    };
    // Too small on screen, a mark would only smudge the room
    const bool environmentMarks = style.environmentMarks && !terminal && !showRoomIds && roomSize / mCameraController.worldUnitsPerPixel(mCameraController.getTarget()) >= scmEnvironmentMarkPixels;
    const QHash<int, EnvironmentKit::Kit> namedKits = groundGlyphs || environmentMarks ? EnvironmentKit::stored(mpMap->mUserData) : QHash<int, EnvironmentKit::Kit>();
    const QColor markInk = style.exitColor(contrast);
    QHash<int, GLuint> markTextures;
    mHoveredRoomId = roomUnderPointer();
    // The rooms drawn past the area's edge were queued before this, with the hover as it was
    if (mHoveredRoomId != hoveredBefore && (stitchedRoom(hoveredBefore) || stitchedRoom(mHoveredRoomId))) {
        update();
    }

    // A diorama's piece for a room, in its color; level is the one its ground is on
    const auto queueKitPiece = [&](const int roomId, const int level, const float x, const float y, const float lift, const DioramaLayout::Piece& piece, const QVector4D& tint) {
        const float opacity = pieceOpacity.value(roomId, 1.0f);
        const auto block = [x, y, opacity](const float bottom, const float top, const float halfX, const float halfY, const QVector3D& color, const float dx = 0.0f, const float dy = 0.0f) {
            QMatrix4x4 transform;
            transform.translate(x + dx, y + dy, (bottom + top) / 2.0f);
            transform.scale(halfX, halfY, (top - bottom) / 2.0f);
            return CubeInstanceData(transform, color.x(), color.y(), color.z(), opacity);
        };
        // A forest's grass hides nothing, so stays solid under its trees
        const auto shape = [&kitInstances, &seenThroughInstances, opacity](const GeometryManager::InstanceShape instanceShape, const bool ground = false) -> QVector<CubeInstanceData>& {
            return (opacity < 1.0f && !ground ? seenThroughInstances : kitInstances).at(static_cast<size_t>(instanceShape));
        };
        const QVector3D color = tint.toVector3D();
        const float bottom = lift + piece.bottom;
        const float top = lift + piece.top;
        const float peak = lift + piece.peak;
        const float half = piece.halfWidth;
        switch (piece.kit) {
        case EnvironmentKit::Kit::Water:
            waterInstances.append(block(bottom, top, half, half, color));
            break;
        case EnvironmentKit::Kit::Road:
            shape(GeometryManager::InstanceShape::Box).append(block(bottom, top, half, half, color));
            break;
        case EnvironmentKit::Kit::Forest: {
            CubeInstanceData grass = block(bottom, top, half, half, color);
            grass.color[3] = 1.0f;
            shape(GeometryManager::InstanceShape::Box, true).append(grass);
            // Seeded by the room, so that its trees stay where they are from one frame and one session to the next
            quint32 seed = static_cast<quint32>(roomId);
            seed = (seed ^ (seed >> 16)) * 0x7feb352dU;
            seed = (seed ^ (seed >> 15)) * 0x846ca68bU;
            seed ^= seed >> 16;
            const int trees = 1 + static_cast<int>(seed % 3);
            const QVector3D crown = color * MapStyle::scmCrownDarkening;
            const QVector3D trunk(MapStyle::scmTrunkColor.redF(), MapStyle::scmTrunkColor.greenF(), MapStyle::scmTrunkColor.blueF());
            for (int tree = 0; tree < trees; ++tree) {
                const quint32 bits = seed >> (4 + 8 * tree);
                const QPointF spot = scmTreeSpots.at(trees - 1).at(tree);
                const float dx = static_cast<float>(spot.x()) + (static_cast<float>(bits & 0xfU) / 15.0f - 0.5f) * 0.06f;
                const float dy = static_cast<float>(spot.y()) + (static_cast<float>((bits >> 4) & 0xfU) / 15.0f - 0.5f) * 0.06f;
                const float height = (peak - top - scmTrunkHeight) * (tree == 0 ? 1.0f : 0.8f + 0.2f * static_cast<float>((bits >> 2) & 0x3U) / 3.0f);
                const float radius = scmCrownRadius * (0.85f + 0.15f * height / (peak - top - scmTrunkHeight));
                shape(GeometryManager::InstanceShape::Cylinder).append(block(top, top + scmTrunkHeight, scmTrunkRadius, scmTrunkRadius, trunk, dx, dy));
                shape(GeometryManager::InstanceShape::Cone).append(block(top + scmTrunkHeight, top + scmTrunkHeight + height, radius, radius, crown, dx, dy));
                QMatrix4x4 shadow;
                const float offset = 0.4f * radius;
                shadow.translate(x + dx + offset, y + dy - offset, top + scmModelShadowLift);
                shadow.scale(1.4f * radius, 1.4f * radius, scmModelShadowLift);
                seeThroughLevels[level].patches.append(CubeInstanceData(shadow, scmModelShadowColor.x(), scmModelShadowColor.y(), scmModelShadowColor.z(), 0.6f * scmModelShadowStrength * opacity));
            }
            break;
        }
        case EnvironmentKit::Kit::Building: {
            const QVector3D plaster(MapStyle::scmPlaster.redF(), MapStyle::scmPlaster.greenF(), MapStyle::scmPlaster.blueF());
            shape(GeometryManager::InstanceShape::Box).append(block(bottom, top, half, half, color + (plaster - color) * MapStyle::scmToPlaster));
            if (peak > top) {
                shape(GeometryManager::InstanceShape::Pyramid).append(block(top, peak, half * scmEaves, half * scmEaves, color));
            }
            break;
        }
        case EnvironmentKit::Kit::Plain:
            shape(GeometryManager::InstanceShape::Box).append(block(bottom, top, half, half, color));
            break;
        }
    };

    // A room well outside the view, or behind the camera, costs nothing: nothing of it could show. Its reach takes
    // in a long name under it, its shadow and a tall piece on it, so that a room partly in view is drawn whole; beyond
    // is how much further, along the map, the room draws anything
    const QRectF viewBounds = QRectF(rect()).adjusted(-100.0, -100.0, 100.0, 100.0);
    const auto outOfView = [this, &viewBounds, roomSize](const QVector3D& center, const float beyond = 0.0f) {
        const std::optional<QPointF> pixel = mCameraController.pixelForPoint(center);
        if (!pixel) {
            return true;
        }
        const auto reach = static_cast<qreal>((16.0f * roomSize + beyond) / mCameraController.worldUnitsPerPixel(center));
        return !viewBounds.adjusted(-reach, -reach, reach, reach).contains(*pixel);
    };

    const bool keptRooms = roomsKeptInScene(style);
    // The kept scene draws every room as it was made; these are drawn apart, as they change from frame to frame
    QSet<int> drawnApart;
    for (const int roomId : {mHoveredRoomId, playerRoomId}) {
        if (keptRooms && roomId && mScene.contains(roomId)) {
            drawnApart.insert(roomId);
        }
    }
    std::array<QVector<CubeInstanceData>, RetainedMapScene::scmLayerCount> apartCubes;
    QMap<int, QVector<CubeInstanceData>> apartSeeThroughCubes;
    for (const int roomId : std::as_const(drawnApart)) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        addRoomCubes(*pR, roomId == mHoveredRoomId, roomId == playerRoomId && !playerRoomTexture, [&](const RetainedMapScene::Layer layer, const CubeInstanceData& cube) {
            (layer == RetainedMapScene::Layer::SeeThroughCubes ? apartSeeThroughCubes[pR->z()] : apartCubes[static_cast<int>(layer)]).append(cube);
        });
    }

    std::optional<QFontMetricsF> roomNameMetrics;
    float nameReachPerCharacter = 0.0f;
    float nameReach = 0.0f;
    if (showRoomNames) {
        roomNameMetrics.emplace(imageFontMetrics(nameFont));
        nameReachPerCharacter = static_cast<float>(roomNameMetrics->maxWidth()) * nameTexel;
        nameReach = roomSize + static_cast<float>(roomNameMetrics->height() + 1.0) * nameTexel;
    }
    // Text partly beyond the view by up to this many pixels still keeps other text from overlapping it
    constexpr qreal textMargin = 100.0;
    QList<RetainedMapScene::DecalRoom> decalRooms;
    if (keptRooms) {
        decalRooms = mScene.decalRooms(textMargin, nameReachPerCharacter, nameReach, selection, {playerRoomId});
    } else {
        // Drawn room by room, each culled by itself
        for (const int roomId : pArea->getAreaRooms()) {
            if (mScene.contains(roomId)) {
                decalRooms.append({roomId, true});
            }
        }
    }
    for (const RetainedMapScene::DecalRoom& decalRoom : decalRooms) {
        const int currentRoomId = decalRoom.id;
        TRoom* pR = mpMap->mpRoomDB->getRoom(currentRoomId);
        if (!pR) {
            continue;
        }

        auto rx = static_cast<float>(pR->x());
        auto ry = static_cast<float>(pR->y());
        const bool showThisRoomName = showRoomNames && RoomAppearance::nameShown(*pR);
        const QPointF nameOffset = showThisRoomName ? RoomAppearance::nameOffset(pR->userData.value(ROOM_UI_NAMEPOS)) : QPointF();
        const float highlightReach = pR->highlight ? pR->highlightRadius * style.highlightScale / 2.0f : 0.0f;
        if (!keptRooms && outOfView(QVector3D(rx, ry, static_cast<float>(pR->z())), qMax(static_cast<float>(std::hypot(nameOffset.x(), nameOffset.y())), highlightReach))) {
            continue;
        }
        const bool hovered = currentRoomId == mHoveredRoomId;
        const DioramaLayout::Piece* piece = nullptr;
        if (const auto found = pieces.constFind(currentRoomId); found != pieces.cend()) {
            // Only the viewed level is built as a diorama, and any building that rises from it
            if (found->storeys > 1 || (pR->z() == mMapCenterZ && found->kit != EnvironmentKit::Kit::Plain)) {
                piece = &*found;
            }
        }
        const bool storey = piece && piece->storeys > 1;
        // A character stays in its cell, and a storey in its building
        const float lift = hovered && !terminal && !storey ? roomHeight : 0.0f;
        const float rz = static_cast<float>(pR->z()) + lift;

        const RoomAppearance::Look look = RoomAppearance::look(*mpMap, *mpHost, *pR, playerRoomId, mMapCenterZ);
        const GeometryManager::LevelFade fade = GeometryManager::levelFade(look.levelOffset, moreTransparent);

        const QColor fadeTarget = fadeTargetOf(pR->z());
        // Too small on screen for anything but a highlight, the selection and the player's marker to show
        const bool detailed = decalRoom.detailed;

        const QColor roomColor = style.roomColor(look.color);
        QVector4D roomTint = GeometryManager::fadedColor(roomColor, fade, fadeTarget);
        if (look.playerRoom && !playerRoomTexture && !terminal && !token) {
            // Without its marker the player's room is drawn solid, so it still stands out
            const QColor playerColor = style.playerRoomColor();
            roomTint = QVector4D(playerColor.redF(), playerColor.greenF(), playerColor.blueF(), 1.0f);
        }
        if (storey) {
            roomTint = QVector4D(roomColor.redF(), roomColor.greenF(), roomColor.blueF(), 1.0f);
        }
        // Outlined, a room off the viewed level has no fill, so its level's decals go with the see-through ones
        const bool unfilled = terminal || wireframes || (inkOutlines && !look.onViewedLevel() && !(look.playerRoom && !playerRoomTexture));
        // An ink sketch's other levels are hatched or only dashed, which the levels under them show through
        const bool seeThrough = roomTint.w() < 1.0f || unfilled || (inkLozenges && !look.onViewedLevel());
        QVector<CubeInstanceData>& instances = seeThrough ? seeThroughLevels[pR->z()].cubes : roomInstances;
        RoomDecals& decals = seeThrough ? seeThroughLevels[pR->z()].decals : opaqueDecals[pR->z()];
        const float pieceHalf = piece ? piece->halfWidth : roomSize / 2.0f;
        const float pieceHalfHeight = piece ? (piece->top - piece->bottom) / 2.0f : roomHeight / 2.0f;
        const float pieceMiddle = piece ? lift + (piece->bottom + piece->top) / 2.0f : rz;
        // An outline is a lower, wider block, so that its top shows only as a rim around the room
        const auto outline = [&](const float width, const QVector4D& tint, const float height = 0.6f) {
            QMatrix4x4 outlineTransform;
            outlineTransform.translate(rx, ry, pieceMiddle);
            outlineTransform.scale(pieceHalf + width, pieceHalf + width, height * pieceHalfHeight);
            return CubeInstanceData(outlineTransform, tint.x(), tint.y(), tint.z(), tint.w());
        };

        const bool bordered = (mpHost->mMapperShowRoomBorders || pR->mBorderColor.isValid() || pR->mBorderThickness > 0) && !pArea->gridMode;
        const bool interchange = stationRings && style.interchangeExits > 0 && RoomAppearance::exitCount(*pR) >= style.interchangeExits;
        const float top = piece ? lift + piece->top : rz + roomHeight / 2.0f;
        // In steps of a quarter of a doubling, so that turning or panning the view seldom changes an outline and
        // its triangles can be kept
        const auto outlinePixel = [&]() {
            return std::exp2(std::ceil(std::log2(mCameraController.worldUnitsPerPixel(QVector3D(rx, ry, top))) * 4.0f) / 4.0f);
        };
        // An outline stands in for a border, as a block around a room with no fill would hide it: a room's own border
        // color and thickness show, but not the profile's border color, which every room has and would drown the outlines
        const float thickness = pR->mBorderThickness > 0 ? static_cast<float>(pR->mBorderThickness) * borderUnit : 0.0f;
        if (inkOutlines) {
            const QColor lineColor = pR->mBorderColor.isValid() ? pR->mBorderColor : ink;
            const float pixel = outlinePixel();
            const float lineWidth = qMax(roomSize * style.inkOutlineWidth, pixel);
            const float width = qMax(lineWidth * (hovered ? 2.5f : 1.0f), thickness);
            // Any wider than the plain line grows outward, as a border does, so as not to cover the room
            const float half = roomSize / 2.0f + (width - lineWidth) / 2.0f;
            const bool dashed = !look.onViewedLevel() && !hovered;
            roomOutlines[pR->z()].append(
                    {currentRoomId, rx, ry, top, half, width, dashed ? static_cast<float>(roomSize * scmInkDash) : 0.0f, GeometryManager::fadedColor(lineColor, fade, fadeTarget)});
        } else if (stationRings) {
            QColor ringColor = pR->mBorderColor.isValid() ? pR->mBorderColor : ink;
            if (!pR->mBorderColor.isValid() && !interchange && !(style.inkRimsOnLines && RoomAppearance::onEnvironmentLine(*mpMap, *pR))) {
                auto found = ringColors.find(look.color.rgba());
                if (found == ringColors.end()) {
                    found = ringColors.insert(look.color.rgba(), style.ringColor(look.color, mpHost->mBgColor_2));
                }
                ringColor = *found;
            }
            // No wider than half the station, so that far out it fills the station rather than turning inside out
            const float ring = qMin(qMax(roomSize * (interchange ? scmInterchangeRing : style.stationRing) * (hovered ? 1.6f : 1.0f), outlinePixel()), roomSize / 2.0f);
            const float width = qMax(ring, thickness);
            // Just inside the station's edge, unless a thick border reaches past it
            const float half = roomSize / 2.0f - ring / 2.0f + (width - ring) / 2.0f;
            roomOutlines[pR->z()].append({currentRoomId, rx, ry, top, half, width, 0.0f, GeometryManager::fadedColor(ringColor, fade, fadeTarget)});
        } else if (hovered && !terminal && !wireframes && !keptRooms) {
            // Taller than a border, so that it shows over one; in ink, a wash around the room rather than a darker blot
            // Mixed toward the paper rather than see-through, as it is drawn with the opaque rooms and would hide the levels below
            const QColor hoverColor = inkLozenges ? QColor::fromRgbF(background.redF() + (contrast.redF() - background.redF()) * scmHoverWash,
                                                                     background.greenF() + (contrast.greenF() - background.greenF()) * scmHoverWash,
                                                                     background.blueF() + (contrast.blueF() - background.blueF()) * scmHoverWash)
                                                  : contrast;
            outlineInstances.append(outline(roomSize * (inkLozenges ? scmHoverWashReach : scmHoverOutline), QVector4D(hoverColor.redF(), hoverColor.greenF(), hoverColor.blueF(), 1.0f), 0.75f));
        } else if (!keptRooms && !inkLozenges && !bordered && !pArea->gridMode && look.onViewedLevel() && !seeThrough) {
            // Halfway from the room's color to the one that stands out on the background, or for a base to the background itself
            const QColor rimTarget = style.edges == MapStyle::Edges::ViewedLevelBase ? background : contrast;
            outlineInstances.append(outline(roomSize * scmLevelOutline, GeometryManager::fadedColor(roomColor, {.towardBackground = 0.5f, .opacity = 1.0f}, rimTarget)));
        }
        // A seal stands in for the room's border as for its fill: the paper is to show through the frame cut in it.
        // A diorama's pieces meet their neighbours, as the board's tiles do
        // A sketch's line is its border: only a room's own border shows, under it on the viewed level
        const bool ownBorder = pR->mBorderColor.isValid() || pR->mBorderThickness > 0;
        if (!keptRooms && bordered && !piece && !inkOutlines && !stationRings && !terminal && !wireframes && !(seal && look.playerRoom) && (!inkLozenges || (ownBorder && look.onViewedLevel()))) {
            const float borderWidth = (pR->mBorderThickness > 0 ? pR->mBorderThickness : 1) * borderUnit;
            const QColor borderColor = pR->mBorderColor.isValid() ? pR->mBorderColor : style.roomBorderColor(mpHost->mRoomBorderColor, roomColor, background);
            const QVector4D borderTint = GeometryManager::fadedColor(borderColor, fade, fadeTarget);
            // In ink, a see-through level's cubes are lozenges: a border is a blot whatever its alpha
            (borderTint.w() < 1.0f && !inkLozenges ? seeThroughLevels[pR->z()].cubes : borderInstances).append(outline(borderWidth, borderTint));
        }

        QMatrix4x4 transform;
        transform.translate(rx, ry, rz);
        transform.scale(1.0f / scale, 1.0f / scale, 1.0f / scale / zFlattening);
        if (piece) {
            queueKitPiece(currentRoomId, pR->z() - piece->storey, rx, ry, lift, *piece, roomTint);
            if (piece->kit == EnvironmentKit::Kit::Water && !hovered) {
                waterCells.insert({pR->x(), pR->y()});
            }
        } else if (!unfilled && !keptRooms) {
            (seal && look.playerRoom ? sealInstances : instances).append(CubeInstanceData(transform, roomTint.x(), roomTint.y(), roomTint.z(), roomTint.w()));
        }
        // Flat tiles lie on the ground, and a building's upper storeys stand on its lowest
        const bool castsShadow = !piece || ((piece->kit == EnvironmentKit::Kit::Building || piece->kit == EnvironmentKit::Kit::Plain) && piece->storey == 0);
        if (modelBlocks && castsShadow) {
            // Cast away from the light, on the ground the room stands on even while it is lifted, and wider and fainter
            // the higher it is lifted; a tall building's falls further
            const float ground = static_cast<float>(pR->z()) - roomHeight / 2.0f;
            const float tallness = piece ? qMax(0.0f, piece->peak - piece->bottom + (piece->top - piece->bottom) * static_cast<float>(piece->storeys - 1) - roomHeight) : 0.0f;
            const float reach = scmModelShadowReach * (1.0f + lift / roomHeight * 0.3f);
            const float offset = scmModelShadowOffset * roomSize + 0.5f * lift + qMin(scmModelShadowTallReach * tallness, roomSize);
            QMatrix4x4 shadowTransform;
            shadowTransform.translate(rx + offset, ry - offset, ground + scmModelShadowLift);
            shadowTransform.scale(reach / scale, reach / scale, scmModelShadowLift);
            const float strength = scmModelShadowStrength * roomTint.w() * pieceOpacity.value(currentRoomId, 1.0f) / (1.0f + lift / roomHeight);
            seeThroughLevels[pR->z()].shadows.append(CubeInstanceData(shadowTransform, scmModelShadowColor.x(), scmModelShadowColor.y(), scmModelShadowColor.z(), strength));
        }
        if (modelBlocks && token && look.playerRoom) {
            // A pawn standing on the room: on a building's roof, or inside on the floor of a storey with another above
            float stand = top;
            if (piece && piece->kit == EnvironmentKit::Kit::Building) {
                stand = lift + (piece->storey < piece->storeys - 1 ? piece->bottom : piece->peak);
            }
            const float half = roomSize / 2.0f;
            const QColor tokenColor = style.playerRoomColor();
            for (const TokenPiece& part : scmTokenPieces) {
                QMatrix4x4 partTransform;
                partTransform.translate(rx, ry, stand + (part.bottom + part.height / 2.0f) * half);
                partTransform.scale(part.radius * half, part.radius * half, part.height * half / 2.0f);
                tokenInstances.at(static_cast<size_t>(part.shape)).append(CubeInstanceData(partTransform, tokenColor.redF(), tokenColor.greenF(), tokenColor.blueF(), 1.0f));
            }
            const float tall = (scmTokenPieces.back().bottom + scmTokenPieces.back().height) * half;
            QMatrix4x4 tokenShadow;
            const float tokenOffset = 0.15f * tall;
            tokenShadow.translate(rx + tokenOffset, ry - tokenOffset, stand + scmModelShadowLift);
            tokenShadow.scale(scmTokenShadowReach * half, scmTokenShadowReach * half, scmModelShadowLift);
            seeThroughLevels[pR->z()].tokenShadows.append(CubeInstanceData(tokenShadow, scmModelShadowColor.x(), scmModelShadowColor.y(), scmModelShadowColor.z(), scmModelShadowStrength));
        }
        if (wireframes) {
            const QColor wireColor = style.wireColor(bordered ? pR->mBorderColor : QColor(), roomColor);
            QVector4D wireTint =
                    look.playerRoom ? roomTint
                                    : (look.onViewedLevel() ? GeometryManager::fadedColor(wireColor, fade, fadeTarget) : otherLevelColor(style, wireColor, fade, fadeTarget, look.levelOffset > 0));
            if (hovered) {
                wireTint = QVector4D(wireTint.toVector3D() * 0.5f + QVector3D(0.5f, 0.5f, 0.5f), wireTint.w());
            }
            QVector<CubeInstanceData>& wires = seeThroughLevels[pR->z()].wires;
            wires.append(CubeInstanceData(transform, wireTint.x(), wireTint.y(), wireTint.z(), wireTint.w()));
            if (look.playerRoom) {
                seeThroughLevels[pR->z()].glows.append(CubeInstanceData(transform, wireTint.x(), wireTint.y(), wireTint.z(), scmPlayerGlow));
            }
            if (look.playerRoom && pulseSpread >= 0.0f && pulseSpread < 1.0f) {
                const float spread = 1.0f + 1.5f * pulseSpread;
                QMatrix4x4 pulseTransform;
                pulseTransform.translate(rx, ry, rz);
                pulseTransform.scale(spread / scale, spread / scale, 1.0f / scale / zFlattening);
                wires.append(CubeInstanceData(pulseTransform, wireTint.x(), wireTint.y(), wireTint.z(), 0.9f * (1.0f - pulseSpread) * (1.0f - pulseSpread)));
            }
        }

        // On a building, over its roof
        const QVector3D roomTop(rx, ry, piece ? lift + piece->peak : rz + roomHeight / 2.0f);
        const QVector3D roomFoot(rx, ry, static_cast<float>(pR->z()) - roomHeight / 2.0f);
        const QVector4D groundTint = GeometryManager::fadedDecalTint(fade);
        // What is on a piece seen through fades with it
        QVector4D decalTint = groundTint;
        decalTint.setW(groundTint.w() * pieceOpacity.value(currentRoomId, 1.0f));

        if (sheenTexture) {
            decals.sheen.textureId = sheenTexture;
            appendMapQuad(decals.sheen, roomTop, roomSize, decalTint);
        }
        if (shadowTexture) {
            decals.shadows.textureId = shadowTexture;
            appendMapQuad(decals.shadows, roomFoot + QVector3D(roomSize * 0.3f, -roomSize * 0.3f, 0.0f), roomSize * 1.5f, decalTint);
        }

        if (selectionTextureId && selection.contains(currentRoomId)) {
            decals.selection.textureId = selectionTextureId;
            GeometryManager::appendGroundQuad(decals.selection, roomTop, roomSize, screenRight, screenUp, decalTint);
        }

        if (terminal) {
            // Only the viewed level's IDs, as on the 2D map: another level's, in the same cell, would run into them
            const bool showId = terminalIds && look.onViewedLevel();
            std::optional<EnvironmentKit::Kit> ground;
            if (groundGlyphs) {
                ground = EnvironmentKit::forDefinedEnvironment(namedKits, *mpMap, pR->environment, look.color);
            }
            const bool asciiGround = ground && !groundGlyphShown(groundFont, RoomAppearance::groundGlyph(*ground, pArea->gridMode));
            const QString text = showId ? QString::number(currentRoomId) : RoomAppearance::terminalGlyph(*pR, look, pArea->gridMode, ground, asciiGround);
            const bool symbol = !showId && !look.symbol.isEmpty();
            QColor textColor = symbol ? style.symbolColor(look.symbolColor, roomColor) : style.roomIdColor(roomColor);
            // The highlight fills the cell, so the character goes in reverse video on it
            const bool cellHighlighted = look.highlighted && MapDecals::highlightFillsRoom(style.highlightShape);
            if (cellHighlighted) {
                textColor = ExitAppearance::contrastColor(style.highlightColorFor(look.highlightColor, look.highlightCenterColor));
            }
            TerminalCell cell{currentRoomId, text, showId, roomTop, GeometryManager::fadedColor(textColor, fade, fadeTarget), look.playerRoom, {}, hovered, &decals};
            if (look.playerRoom) {
                cell.color = GeometryManager::fadedColor(roomColor, fade, fadeTarget);
                cell.reverseColor = GeometryManager::fadedColor(ExitAppearance::contrastColor(roomColor), fade, fadeTarget);
            } else if (symbol) {
                RoomAppearance::Look plainLook = look;
                plainLook.symbol.clear();
                cell.plain = RoomAppearance::terminalGlyph(*pR, plainLook, pArea->gridMode, ground, asciiGround);
                if (groundGlyphs) {
                    cell.underline = GeometryManager::fadedColor(cellHighlighted ? textColor : roomColor, fade, fadeTarget);
                }
            }
            terminalCells.append(cell);
            roomCells.insert({{qRound64(pR->x() * 2.0), qRound64(pR->y() * 2.0)}, pR->z()});
        } else if (detailed && !look.symbol.isEmpty()) {
            const RoomSymbol roomSymbol{currentRoomId, look.symbol, style.symbolColor(look.symbolColor, roomColor), roomTop, decalTint, &decals};
            if (showRoomIds) {
                symbolsInPlaceOfIds.append(roomSymbol);
            } else {
                queueSymbol(roomSymbol);
            }
        } else if (detailed && environmentMarks && look.onViewedLevel() && !look.playerRoom) {
            auto mark = markTextures.find(pR->environment);
            if (mark == markTextures.end()) {
                GLuint texture = 0;
                if (const std::optional<EnvironmentKit::Kit> kit = EnvironmentKit::forDefinedEnvironment(namedKits, *mpMap, pR->environment, look.color); kit && MapDecals::environmentMarked(*kit)) {
                    const EnvironmentKit::Kit kind = *kit;
                    texture = imageTexture(qsl("mark|%1|%2").arg(QString::number(static_cast<int>(kind)), markInk.name(QColor::HexArgb)), [kind, markInk] {
                        return MapDecals::environmentMark(kind, markInk, scmRoomTextureSize);
                    });
                }
                mark = markTextures.insert(pR->environment, texture);
            }
            if (*mark) {
                GeometryData& batch = decals.symbols[*mark];
                batch.textureId = *mark;
                GeometryManager::appendGroundQuad(batch, roomTop, symbolSize * 0.8f, screenRight, screenUp, decalTint);
            }
        }

        if (look.highlighted) {
            const MapStyle::HighlightShape shape = style.highlightShape;
            const bool disc = shape == MapStyle::HighlightShape::Disc;
            const QColor color = disc ? style.highlightColorFor(look.highlightColor) : style.highlightColorFor(look.highlightColor, look.highlightCenterColor);
            const QColor centerColor = disc ? look.highlightCenterColor : color;
            const bool onGround = MapDecals::highlightOnGround(shape);
            // A diorama's ground is what the room's piece lies on: its paving, grass or water, or for a block or a
            // building the board, under a building however many storeys up the room is
            QVector3D ground = roomFoot;
            RoomDecals* groundDecals = &decals;
            if (piece && onGround) {
                const bool flat = piece->kit == EnvironmentKit::Kit::Road || piece->kit == EnvironmentKit::Kit::Forest || piece->kit == EnvironmentKit::Kit::Water;
                const int board = pR->z() - piece->storey;
                ground.setZ(flat ? lift + piece->top : static_cast<float>(board) - DioramaLayout::groundBelowLevel(roomHeight));
                if (board != pR->z()) {
                    groundDecals = &opaqueDecals[board];
                }
            }
            const QVector3D at = onGround ? ground : roomTop;
            // highlightRadius is in rooms' spacing, which is one unit here
            const auto size = static_cast<float>(MapDecals::highlightSize(shape, look.highlightRadius, style.highlightScale, roomSize));
            qreal lineWidth = MapDecals::scmOutlineWidth;
            if (shape == MapStyle::HighlightShape::Outline) {
                // Shortest across the room, as the view tilts the ground away
                const auto across = [this, &at](const QVector3D& half) -> std::optional<qreal> {
                    const std::optional<QPointF> from = mCameraController.pixelForPoint(at - half);
                    const std::optional<QPointF> to = mCameraController.pixelForPoint(at + half);
                    return from && to ? std::optional<qreal>(QLineF(*from, *to).length()) : std::nullopt;
                };
                const std::optional<qreal> wide = across(QVector3D(0.5f, 0.0f, 0.0f));
                const std::optional<qreal> deep = across(QVector3D(0.0f, 0.5f, 0.0f));
                if (wide && deep) {
                    lineWidth = MapDecals::outlineWidth(qMin(*wide, *deep) * size * devicePixelRatioF());
                }
            }
            const QString key =
                    qsl("highlight|%1|%2|%3|%4|%5")
                            .arg(QString::number(static_cast<int>(shape)), color.name(QColor::HexArgb), centerColor.name(QColor::HexArgb), QString::number(round), QString::number(lineWidth));
            if (const GLuint texture = imageTexture(key, [shape, color, centerColor, round, lineWidth] {
                    return MapDecals::highlight(shape, color, centerColor, round, scmRoomTextureSize, lineWidth);
                })) {
                GeometryData& batch = (onGround ? groundDecals->ground : decals.highlights)[texture];
                batch.textureId = texture;
                appendMapQuad(batch, at, size, onGround ? groundTint : decalTint);
            }
        }

        if (detailed && showRoomIds) {
            const QColor idColor = style.roomIdColor(roomColor);
            const QString number = QString::number(currentRoomId);
            RoomIdText idText{currentRoomId, look.onViewedLevel(), roomTop, {}, 0, 0, decalTint, &decals};
            bool whole = true;
            for (const QChar digit : number) {
                const std::pair<GLuint, QSize> found = digitTextures.value({idColor.rgba(), digit.unicode()});
                whole = whole && found.first;
                idText.digits.append(found);
                idText.width += found.second.width();
                idText.height = qMax(idText.height, found.second.height());
            }
            // None rather than a number with digits missing, which would read as another room's
            if (whole) {
                roomIdTexts.append(idText);
            }
        }

        // Only the viewed level's, as only the 2D map's are
        if (detailed && showThisRoomName && look.onViewedLevel()) {
            // One room's size below the room on screen, or standing up just under its front edge, then moved by its
            // offset along the map, in rooms' spacing, y downward
            const QVector3D shift(static_cast<float>(nameOffset.x()), -static_cast<float>(nameOffset.y()), 0.0f);
            const QVector3D center = style.uprightNames ? roomFoot - groundUp * (roomSize / 2.0f) + shift : roomTop - groundUp * roomSize + shift;
            GeometryManager::NamePriority priority;
            const float playerDistance = playerSpot ? (QVector3D(pR->x(), pR->y(), pR->z()) - *playerSpot).length() : std::numeric_limits<float>::max();
            if (look.playerRoom) {
                priority.rank = 0;
            } else if (look.highlighted) {
                priority.rank = 1;
            } else if (playerDistance <= scmNamesRoundPlayer) {
                priority.rank = 2;
                priority.playerDistance = playerDistance;
            }
            roomNames.append({center, style.roomNameColorFor(pR->userData.value(ROOM_UI_NAMECOLOR), background), pR->name, groundTint * nameTint, &decals, pR->getId(), priority});
        }

        // A terminal's room is only its character, and a wireframe has no fill, so their markers stand out from the background instead
        // A terminal's own markers only where it needs them, its special exit dot wherever no custom line stands in for
        // it, on the corner of its character's square
        const GLuint markerTexture = !detailed ? 0
                                               : (terminal ? exitMarkerTexture(*pR, background, false, pArea->gridMode, terminalMarkersNeeded(*pR))
                                                           : exitMarkerTexture(*pR, wireframes ? background : roomColor, round, pArea->gridMode));
        if (markerTexture) {
            GeometryData& batch = decals.markers[markerTexture];
            batch.textureId = markerTexture;
            GeometryManager::appendGroundQuad(batch, roomTop, roomSize, screenRight, screenUp, decalTint);
        }

        if (look.playerRoom) {
            if (playerRoomFillTexture) {
                decals.playerFill.textureId = playerRoomFillTexture;
                GeometryManager::appendGroundQuad(decals.playerFill, roomTop, roomSize, screenRight, screenUp, decalTint);
            }
            if (playerRoomTexture) {
                decals.player.textureId = playerRoomTexture;
                // A bullseye is the station's own size, whatever the profile's marker is
                const float radius = playerPill ? roomSize / 2.0f : static_cast<float>(RoomAppearance::playerRoomRadius(mpMap->mPlayerRoomOuterDiameterPercentage, roomSize + 2.0f * borderUnit));
                GeometryManager::appendGroundQuad(decals.player, roomTop, 2.0f * radius, screenRight, screenUp, decalTint);
            }

            if (playerIcon) {
                GeometryData playerIcon = mGeometryManager.generatePlayerIconGeometry(mPlayerIconScale, mPlayerIconRotationX, mPlayerIconRotationY, mPlayerIconRotationZ);
                if (!playerIcon.isEmpty()) {
                    // Create modified geometry positioned slightly above the current room
                    GeometryData positionedIcon = playerIcon;

                    // Position above the room using the adjustable height
                    for (int i = 2; i < positionedIcon.vertices.size(); i += 3) {
                        positionedIcon.vertices[i] += (rz + mPlayerIconHeight);
                    }
                    for (int i = 0; i < positionedIcon.vertices.size(); i += 3) {
                        positionedIcon.vertices[i] += rx;
                        positionedIcon.vertices[i + 1] += ry;
                    }

                    // Use textured rendering for the player icon
                    auto command = std::make_unique<RenderTexturedTrianglesCommand>(
                            positionedIcon, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix());
                    mRenderCommandQueue.addCommand(std::move(command));
                }
            }
        }
    }

    const QMatrix4x4 viewModel = mCameraController.getViewMatrix() * mCameraController.getModelMatrix();
    const QRectF textBounds = QRectF(rect()).adjusted(-100.0, -100.0, 100.0, 100.0);
    // Where text lying flat on the map shows on screen. An invalid rectangle, for text partly behind the camera or
    // off screen, is never kept; text nearly edge on can span millions of pixels, so each is cut down to about the view
    const auto screenRect = [this, &textBounds](const QVector3D& corner, const QVector3D& across, const QVector3D& upward) {
        qreal left = std::numeric_limits<qreal>::max();
        qreal top = std::numeric_limits<qreal>::max();
        qreal right = std::numeric_limits<qreal>::lowest();
        qreal bottom = std::numeric_limits<qreal>::lowest();
        for (const QVector3D& point : {corner, corner + across, corner + upward, corner + across + upward}) {
            const std::optional<QPointF> pixel = mCameraController.pixelForPoint(point);
            if (!pixel) {
                return QRectF();
            }
            left = qMin(left, pixel->x());
            top = qMin(top, pixel->y());
            right = qMax(right, pixel->x());
            bottom = qMax(bottom, pixel->y());
        }
        const QRectF rect(QPointF(left, top), QPointF(right, bottom));
        return rect.intersects(textBounds) ? rect.intersected(textBounds) : QRectF();
    };

    if (!roomIdTexts.isEmpty()) {
        // The viewed level's first, the only ones the 2D map shows, then nearest first, so where IDs overlap the one in front is kept
        std::stable_sort(roomIdTexts.begin(), roomIdTexts.end(), [&viewModel](const RoomIdText& a, const RoomIdText& b) {
            if (a.onViewedLevel != b.onViewedLevel) {
                return a.onViewedLevel;
            }
            return viewModel.map(a.center).z() > viewModel.map(b.center).z();
        });
        QList<QRectF> idRects;
        idRects.reserve(roomIdTexts.size());
        for (const RoomIdText& idText : std::as_const(roomIdTexts)) {
            const QVector3D across = groundRight * (idText.width * idTexel);
            const QVector3D upward = groundUp * (idText.height * idTexel);
            idRects.append(screenRect(idText.center - across / 2.0f - upward / 2.0f, across, upward));
        }
        for (const qsizetype index : GeometryManager::declutteredRects(idRects, scmMinimumTextPixels)) {
            const RoomIdText& idText = roomIdTexts.at(index);
            QVector3D corner = idText.center - groundRight * (idText.width * idTexel / 2.0f);
            for (const auto& [texture, size] : idText.digits) {
                const QVector3D across = groundRight * (size.width() * idTexel);
                const QVector3D upward = groundUp * (size.height() * idTexel);
                GeometryData& batch = idText.decals->text[texture];
                batch.textureId = texture;
                GeometryManager::appendQuad(batch, corner - upward / 2.0f, across, upward, idText.tint);
                corner += across;
            }
            mRoomIdsDrawn.insert(idText.roomId);
        }
    }
    for (const RoomSymbol& roomSymbol : std::as_const(symbolsInPlaceOfIds)) {
        if (!mRoomIdsDrawn.contains(roomSymbol.roomId)) {
            queueSymbol(roomSymbol);
        }
    }

    if (terminal) {
        // Every character goes into the atlas before it is drawn, so that it is drawn once for the frame
        const QFont glyphFont = terminalGlyphFont(style);
        QSet<QString> needed;
        const auto fillAtlas = [&]() {
            bool whole = true;
            const auto add = [&](const QString& text) {
                needed.insert(text);
                whole = glyphAtlasCell(text) >= 0 && whole;
            };
            for (const TerminalCell& cell : std::as_const(terminalCells)) {
                if (cell.id) {
                    for (const QChar digit : cell.text) {
                        add(QString(digit));
                    }
                } else {
                    add(cell.text);
                }
            }
            return whole;
        };
        // Full of symbols from other views, it starts again with this one's; not when this view alone fills it, which
        // starting again would not help
        if (!fillAtlas() && std::any_of(mGlyphAtlasCells.cbegin() + scmGlyphAtlasPreloaded, mGlyphAtlasCells.cend(), [&needed](const QString& text) {
                return !needed.contains(text);
            })) {
            mGlyphAtlasCells.clear();
            mGlyphAtlasIndex.clear();
            // Its cells hold other characters now, whatever their number
            mGlyphAtlasDrawnCells = -1;
            fillAtlas();
        }
        const qsizetype blockCell = glyphAtlasCell(scmGlyphBlock);
        const auto appendGlyph =
                [&](GeometryData& batch, const GLuint texture, const QVector3D& center, const qsizetype atlasCell, const float size, const QVector4D& color, const bool filled = false) {
                    if (atlasCell < 0) {
                        return;
                    }
                    batch.textureId = texture;
                    GeometryManager::appendQuad(batch, center - (groundRight + groundUp) * (size / 2.0f), groundRight * size, groundUp * size, color, glyphAtlasRect(atlasCell, filled));
                };
        if (const GLuint texture = glyphAtlasTexture(glyphFont)) {
            // A digit's advance across its atlas cell, so that a room's ID can be set across its own cell
            QFont digitFont = glyphFont;
            digitFont.setPixelSize(scmGlyphCellTexels - 2 * scmGlyphCellInset);
            const float digitAdvance = static_cast<float>(imageFontMetrics(digitFont).horizontalAdvance(QLatin1Char('8')) / scmGlyphCellTexels);
            for (const TerminalCell& cell : std::as_const(terminalCells)) {
                GeometryData& batch = cell.decals->glyphs;
                if (cell.reverse) {
                    appendGlyph(batch, texture, cell.center, blockCell, scmGlyphCell, cell.color, true);
                } else if (cell.hovered) {
                    appendGlyph(batch, texture, cell.center, blockCell, scmGlyphCell, QVector4D(contrast.redF(), contrast.greenF(), contrast.blueF(), scmGlyphHoverOpacity * cell.color.w()), true);
                }
                const QVector4D textColor = cell.reverse ? cell.reverseColor : cell.color;
                if (!cell.id) {
                    qsizetype atlasCell = glyphAtlasCell(cell.text, false);
                    const bool symbolShown = atlasCell >= 0;
                    // A view of more symbols than the atlas holds shows the rest as plain rooms, rather than as nothing
                    if (atlasCell < 0 && !cell.plain.isEmpty()) {
                        atlasCell = glyphAtlasCell(cell.plain, false);
                    }
                    appendGlyph(batch, texture, cell.center, atlasCell, scmGlyphSize, textColor);
                    if (symbolShown && cell.underline.w() > 0.0f && blockCell >= 0) {
                        const QVector3D corner = cell.center - groundRight * (scmGlyphCell * scmGlyphUnderlineWidth / 2.0f) - groundUp * (scmGlyphCell / 2.0f);
                        GeometryManager::appendQuad(batch,
                                                    corner,
                                                    groundRight * (scmGlyphCell * scmGlyphUnderlineWidth),
                                                    groundUp * (scmGlyphCell * scmGlyphUnderlineHeight),
                                                    cell.underline,
                                                    glyphAtlasRect(blockCell, true));
                    }
                    continue;
                }
                // Narrowed so that the whole ID is no wider than one character, however many digits it has
                const float size = qMin(scmGlyphSize, scmGlyphSize / (digitAdvance * static_cast<float>(cell.text.size())));
                const float advance = size * digitAdvance;
                QVector3D center = cell.center - groundRight * (advance * static_cast<float>(cell.text.size() - 1) / 2.0f);
                for (const QChar digit : cell.text) {
                    appendGlyph(batch, texture, center, glyphAtlasCell(QString(digit), false), size, textColor);
                    center += groundRight * advance;
                }
                mRoomIdsDrawn.insert(cell.roomId);
            }
            for (const ExitScene::Glyph& glyph : std::as_const(mExitGlyphs)) {
                if (!levelShown(glyph.level) || outOfView(glyph.at) || roomCells.contains({{qRound64(glyph.at.x() * 2.0), qRound64(glyph.at.y() * 2.0)}, glyph.level})) {
                    continue;
                }
                QChar character = glyph.character;
                if (character.isNull()) {
                    // As the line runs on screen, which turns with the view
                    const qreal degrees = qRadiansToDegrees(std::atan2(QVector3D::dotProduct(glyph.along, groundUp), QVector3D::dotProduct(glyph.along, groundRight)));
                    character = RoomAppearance::terminalLineGlyph(degrees);
                }
                const GeometryManager::LevelFade fade = exitFade(glyph.level - mMapCenterZ, moreTransparent, wireframes);
                const QVector3D center(glyph.at.x(), glyph.at.y(), glyph.at.z() + roomHeight / 2.0f);
                const QVector4D glyphTint = glyph.level == mMapCenterZ ? GeometryManager::fadedColor(glyph.color, fade, fadeTargetOf(glyph.level))
                                                                       : otherLevelColor(style, glyph.color, fade, fadeTargetOf(glyph.level), glyph.level > mMapCenterZ);
                appendGlyph(seeThroughLevels[glyph.level].decals.glyphs, texture, center, glyphAtlasCell(QString(character), false), scmGlyphSize, glyphTint);
            }
        }
    }

    // Names come after every symbol and marker, so that a view short of room for textures loses names first. Those
    // standing up or haloed are drawn over the viewed level, as a printed map's lettering is, so that neither its lines
    // nor the ground a standing name would reach into cut through them
    const bool namesLast = style.uprightNames || style.nameHalos;
    RoomDecals lastNames;
    if (!roomNames.isEmpty()) {
        const QString nameFontKey = nameFont.key();
        const QFontMetricsF& nameMetrics = *roomNameMetrics;
        for (RoomName& roomName : roomNames) {
            roomName.priority.cameraDistance = -viewModel.map(roomName.center).z();
        }
        std::stable_sort(roomNames.begin(), roomNames.end(), [](const RoomName& a, const RoomName& b) {
            return GeometryManager::outranks(a.priority, b.priority);
        });
        const QColor backgroundHalo = style.labelHalos || style.nameHalos ? background : QColor();
        const auto haloFor = [&style, &backgroundHalo](const QColor& color) {
            const QColor halo = style.roomNameHaloFor(color);
            return halo.isValid() ? halo : backgroundHalo;
        };
        const bool upright = style.uprightNames;
        // A name standing up hangs this far, as a part of a room's size, below the room it names
        constexpr float uprightGap = 0.08f;
        // Where a name of this many texels is drawn: its bottom-left corner and its edges
        const auto nameQuad = [&](const RoomName& roomName, const QSizeF& texels, const float texel) {
            const auto width = static_cast<float>(texels.width()) * texel;
            const auto height = static_cast<float>(texels.height()) * texel;
            if (!upright) {
                const QVector3D across = groundRight * width;
                const QVector3D upward = groundUp * height;
                return std::array<QVector3D, 3>{roomName.center - across / 2.0f - upward / 2.0f, across, upward};
            }
            const QVector3D top = roomName.center - screenUp * (uprightGap * roomSize);
            const QVector3D across = screenRight * width;
            const QVector3D upward = screenUp * height;
            const QVector3D corner = top - across / 2.0f - upward;
            return std::array<QVector3D, 3>{corner, across, upward};
        };
        const qreal spaceWidth = nameMetrics.horizontalAdvance(QLatin1Char(' '));
        QList<QRectF> nameRects;
        nameRects.reserve(roomNames.size());
        QList<int> sharpness;
        sharpness.reserve(roomNames.size());
        for (const RoomName& roomName : std::as_const(roomNames)) {
            // A halo covers what it overlaps as the text does
            const int nameHaloWidth = textHaloWidth(nameMetrics, haloFor(roomName.color).isValid(), style.softNameHalos);
            const QSizeF size(qMax(1, qCeil(style.roomNameSpan(nameMetrics.horizontalAdvance(roomName.name), spaceWidth))) + 2 * nameHaloWidth,
                              qMax(1, qCeil(nameMetrics.height())) + 2 * nameHaloWidth);
            const auto [corner, across, upward] = nameQuad(roomName, size, nameTexel);
            const QRectF rect = screenRect(corner, across, upward);
            nameRects.append(rect);
            // Up the text, not across the box round it, which a name lying on a turned map makes taller than the text
            qreal pixelsPerTexel = 0.0;
            if (rect.isValid()) {
                const std::optional<QPointF> foot = mCameraController.pixelForPoint(corner);
                const std::optional<QPointF> head = mCameraController.pixelForPoint(corner + upward);
                if (foot && head) {
                    pixelsPerTexel = QLineF(*foot, *head).length() / size.height();
                }
            }
            sharpness.append(GeometryManager::textSharpness(pixelsPerTexel, devicePixelRatioF(), size.width(), mMaxTextureSize));
        }
        // By sharpness, less one: the font a name is drawn in, its metrics and its key, made when first needed
        struct DrawnFont
        {
            QFont font;
            std::optional<QFontMetricsF> metrics;
            QString key;
        };
        std::array<DrawnFont, 3> drawnFonts;
        const auto drawnFont = [&](const int times) -> const DrawnFont& {
            DrawnFont& drawn = drawnFonts.at(times - 1);
            if (!drawn.metrics) {
                drawn.font = nameFont;
                drawn.font.setPointSizeF(nameFont.pointSizeF() * times);
                drawn.metrics = times == 1 ? nameMetrics : imageFontMetrics(drawn.font);
                drawn.key = times == 1 ? nameFontKey : drawn.font.key();
            }
            return drawn;
        };

        const QList<qsizetype> kept = GeometryManager::declutteredRects(nameRects, scmMinimumTextPixels);
        const QSet<qsizetype> winners(kept.cbegin(), kept.cend());
        // No more than a frame's worth, so that the first frame after the view was left still starts each fade
        const qint64 elapsed = mNameFadeClock.isValid() ? qMin(mNameFadeClock.restart(), qint64{33}) : 0;
        if (!mNameFadeClock.isValid()) {
            mNameFadeClock.start();
        }
        // An area jumped to shows its names at once
        const bool snap = mNameFadeArea != mAID;
        mNameFadeArea = mAID;
        QHash<int, float> opacities;
        bool settled = true;
        QList<std::pair<qsizetype, float>> shown;
        for (qsizetype index = 0; index < roomNames.size(); ++index) {
            const RoomName& roomName = roomNames.at(index);
            if (!nameRects.at(index).isValid() || nameRects.at(index).height() < scmMinimumTextPixels) {
                continue;
            }
            const float target = winners.contains(index) ? 1.0f : 0.0f;
            const auto previous = mNameOpacity.constFind(roomName.roomId);
            const float opacity = snap || previous == mNameOpacity.cend() ? target : GeometryManager::steppedOpacity(*previous, target, elapsed, mNameFadeMilliseconds);
            settled = settled && opacity == target;
            opacities.insert(roomName.roomId, opacity);
            if (opacity > 0.0f) {
                shown.append({index, opacity});
            }
        }
        mNameOpacity = opacities;
        if (!settled) {
            // Not restarted by each frame, which would put it off for as long as frames come quicker than it
            if (!mNameFadeTimer->isActive()) {
                mNameFadeTimer->start();
            }
        }

        for (const auto& [index, opacity] : std::as_const(shown)) {
            const RoomName& roomName = roomNames.at(index);
            const int times = sharpness.at(index);
            const DrawnFont& drawn = drawnFont(times);
            QSize size;
            QString key = qsl("name|%1|%2|%3").arg(roomName.color.name(QColor::HexArgb), drawn.key, roomName.name);
            const QColor halo = haloFor(roomName.color);
            if (halo.isValid()) {
                key.append(qsl("|halo|%1").arg(halo.name(QColor::HexArgb)));
                if (style.softNameHalos) {
                    key.append(qsl("|soft"));
                }
            }
            if (const GLuint texture = textTexture(key, roomName.name, drawn.font, *drawn.metrics, roomName.color, size, halo, style.softNameHalos)) {
                const auto [corner, across, upward] = nameQuad(roomName, size, nameTexel / static_cast<float>(times));
                QVector4D tint = roomName.tint;
                tint.setW(tint.w() * opacity);
                GeometryData& batch = (namesLast ? lastNames : *roomName.decals).text[texture];
                batch.textureId = texture;
                GeometryManager::appendQuad(batch, corner, across, upward, tint);
            }
        }
    }

    // The kept scene's runs of a layer in view, then the blocks drawn apart from it
    const auto queueCubes = [&](const RetainedMapScene::Layer layer, const QList<InstanceRun>& runs, const QVector<CubeInstanceData>& apart, const RenderCommand::Shading shading) {
        if (!runs.isEmpty() || !apart.isEmpty()) {
            mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
                    mScene.instances(layer), runs, apart, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), shading, roomShape));
        }
    };
    if (kits && !mScene.levelExtents().isEmpty()) {
        QRectF extent;
        for (const QRectF& levelExtent : mScene.levelExtents()) {
            extent = extent.united(levelExtent);
        }
        const FlatLines board = boardMesh(extent, static_cast<float>(mMapCenterZ) - DioramaLayout::groundBelowLevel(roomHeight), roomHeight, waterCells);
        mRenderCommandQueue.addCommand(std::make_unique<RenderTrianglesCommand>(
                board.vertices, board.colors, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
    }
    const auto queueShapes = [this](const ShapeInstances& instances, const bool edges = false) {
        for (size_t shape = 0; shape < instances.size(); ++shape) {
            if (!instances.at(shape).isEmpty()) {
                auto command = std::make_unique<RenderInstancedCubesCommand>(instances.at(shape),
                                                                             mCameraController.getProjectionMatrix(),
                                                                             mCameraController.getViewMatrix(),
                                                                             mCameraController.getModelMatrix(),
                                                                             RenderCommand::Shading::ModelBlock,
                                                                             static_cast<GeometryManager::InstanceShape>(shape));
                command->setEdges(edges);
                mRenderCommandQueue.addCommand(std::move(command));
            }
        }
    };
    queueShapes(kitInstances);
    if (!waterInstances.isEmpty()) {
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(waterInstances,
                                                                                     mCameraController.getProjectionMatrix(),
                                                                                     mCameraController.getViewMatrix(),
                                                                                     mCameraController.getModelMatrix(),
                                                                                     RenderCommand::Shading::ModelWater,
                                                                                     GeometryManager::InstanceShape::Box));
    }
    queueCubes(
            RetainedMapScene::Layer::Borders, mScene.runs(RetainedMapScene::Layer::Borders, std::nullopt, drawnApart), apartCubes.at(static_cast<int>(RetainedMapScene::Layer::Borders)), roomShading);
    queueCubes(RetainedMapScene::Layer::Outlines,
               mScene.runs(RetainedMapScene::Layer::Outlines, std::nullopt, drawnApart),
               apartCubes.at(static_cast<int>(RetainedMapScene::Layer::Outlines)),
               RenderCommand::Shading::Unlit);
    queueCubes(RetainedMapScene::Layer::Rooms, mScene.runs(RetainedMapScene::Layer::Rooms, std::nullopt, drawnApart), apartCubes.at(static_cast<int>(RetainedMapScene::Layer::Rooms)), roomShading);
    if (!borderInstances.isEmpty()) {
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(borderInstances,
                                                                                     mCameraController.getProjectionMatrix(),
                                                                                     mCameraController.getViewMatrix(),
                                                                                     mCameraController.getModelMatrix(),
                                                                                     inkLozenges ? RenderCommand::Shading::InkBlot : roomShading,
                                                                                     roomShape));
    }
    if (!outlineInstances.isEmpty()) {
        const RenderCommand::Shading outlineShading = inkLozenges ? RenderCommand::Shading::InkBlot : RenderCommand::Shading::Unlit;
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
                outlineInstances, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), outlineShading, roomShape));
    }
    if (!roomInstances.isEmpty()) {
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
                roomInstances, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), roomShading, roomShape));
    }
    if (!sealInstances.isEmpty()) {
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
                sealInstances, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Seal, roomShape));
    }
    queueShapes(tokenInstances);

    // In the 2D map's order: outside grid mode a highlight is drawn over the symbol, in grid mode under it;
    // then the ID and name, the exit markers and the player's ring. Drawn on what is already there without
    // writing depth, as a set of rooms' decals do not hide each other
    const auto queueDecals = [this, pArea](const RoomDecals& decals) {
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_POLYGON_OFFSET));
        const auto queue = [this](const GeometryData& batch) {
            if (!batch.isEmpty()) {
                mRenderCommandQueue.addCommand(std::make_unique<RenderTexturedTrianglesCommand>(
                        batch, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
            }
        };
        queue(decals.shadows);
        for (const GeometryData& batch : decals.ground) {
            queue(batch);
        }
        queue(decals.sheen);
        // The selection shades the room itself, as the 2D map's does, so it is under everything drawn on it
        queue(decals.selection);
        const QHash<GLuint, GeometryData>& lower = pArea->gridMode ? decals.highlights : decals.symbols;
        const QHash<GLuint, GeometryData>& upper = pArea->gridMode ? decals.symbols : decals.highlights;
        for (const QHash<GLuint, GeometryData>* layer : {&lower, &upper}) {
            for (const GeometryData& batch : *layer) {
                queue(batch);
            }
        }
        queue(decals.glyphs);
        for (const QHash<GLuint, GeometryData>* layer : {&decals.text, &decals.markers}) {
            for (const GeometryData& batch : *layer) {
                queue(batch);
            }
        }
        queue(decals.playerFill);
        queue(decals.player);
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_POLYGON_OFFSET));
    };

    QColor plateColor = contrast;
    plateColor.setAlphaF(scmFloorPlateOpacity);
    const auto queuePlate = [&](const int level) {
        const auto extent = mScene.levelExtents().constFind(level);
        if (extent == mScene.levelExtents().cend() || !style.floorPlates) {
            return;
        }
        const QVector4D tint = GeometryManager::fadedColor(plateColor, GeometryManager::levelFade(level - mMapCenterZ, moreTransparent), fadeTargetOf(level));
        // Under a model's blocks, where they stand
        const float plateZ = static_cast<float>(level) - (modelBlocks ? roomHeight / 2.0f : roomHeight);
        QVector<float> vertices;
        QVector<float> colors;
        for (const QPointF& corner : {extent->topLeft(), extent->topRight(), extent->bottomRight(), extent->topLeft(), extent->bottomRight(), extent->bottomLeft()}) {
            vertices << static_cast<float>(corner.x()) << static_cast<float>(corner.y()) << plateZ;
            colors << tint.x() << tint.y() << tint.z() << tint.w();
        }
        mRenderCommandQueue.addCommand(std::make_unique<RenderTrianglesCommand>(
                vertices, colors, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
    };

    // Everything from here on is drawn over what is behind it, so it does not write depth unless it says so
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));

    QHash<int, InkOutlineLevel> inkLevels;
    for (auto outlines = roomOutlines.cbegin(); outlines != roomOutlines.cend(); ++outlines) {
        const InkOutlineLevel previous = mInkOutlines.value(outlines.key());
        if (previous.outlines == outlines.value() && previous.round == round) {
            inkLevels.insert(outlines.key(), previous);
            continue;
        }
        // A room's outline is found by its room, as which rooms are in view changes with the camera
        const bool reusable = previous.round == round;
        InkOutlineLevel& level = inkLevels[outlines.key()];
        level.outlines = outlines.value();
        level.round = round;
        level.indexOfRoom.reserve(level.outlines.size());
        FlatLines lines;
        for (int index = 0; index < level.outlines.size(); ++index) {
            const InkOutline& outline = level.outlines.at(index);
            level.indexOfRoom.insert(outline.roomId, index);
            const int previousIndex = reusable ? previous.indexOfRoom.value(outline.roomId, -1) : -1;
            if (previousIndex >= 0 && previous.outlines.at(previousIndex) == outline) {
                const int from = previousIndex > 0 ? previous.ends.at(previousIndex - 1) : 0;
                const int to = previous.ends.at(previousIndex);
                lines.vertices.append(previous.vertices.sliced(from, to - from));
                lines.colors.append(previous.colors.sliced(from / 3 * 4, (to - from) / 3 * 4));
            } else {
                const qreal half = outline.half;
                QList<QPointF> corners;
                if (round) {
                    for (int i = 0; i < GeometryManager::scmCylinderSegments; ++i) {
                        const qreal angle = 2.0 * std::numbers::pi * i / GeometryManager::scmCylinderSegments;
                        corners.append(QPointF(outline.x + half * std::cos(angle), outline.y + half * std::sin(angle)));
                    }
                } else {
                    corners = {QPointF(outline.x - half, outline.y - half),
                               QPointF(outline.x + half, outline.y - half),
                               QPointF(outline.x + half, outline.y + half),
                               QPointF(outline.x - half, outline.y + half)};
                }
                appendFlatOutline(lines, corners, outline.top, outline.width, outline.color, outline.dashLength);
            }
            level.ends.append(static_cast<int>(lines.vertices.size()));
        }
        level.vertices = lines.vertices;
        level.colors = lines.colors;
    }
    mInkOutlines = inkLevels;

    // From the lowest level up, as each blends over the ones under it: its faint floor, its see-through exits, rooms
    // and borders, what is on its rooms, then its labels shown on top. Every level's labels come before the next
    // level up lays its depth, which would cut them out where it covers them
    QList<int> levels = mScene.levelExtents().keys() + mSeeThroughExits.keys() + seeThroughLevels.keys() + opaqueDecals.keys() + mInkOutlines.keys();
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
    qint64 unlabeledFrom = std::numeric_limits<int>::lowest();
    // Drawn after the tilt-shift blurs the frame, so that what is to be read stays sharp; with depth writes off, as
    // they are here
    const bool sharpText = style.postEffects.testFlag(MapStyle::PostEffect::TiltShift);
    bool depthSaved = false;
    const auto deferText = [&](const bool deferring) {
        if (!sharpText) {
            return;
        }
        // Hidden only by what is drawn before it, as it would be undeferred, not by the levels above or the faded
        // pieces drawn after it
        if (deferring && !depthSaved) {
            depthSaved = true;
            mRenderCommandQueue.addCommand(std::make_unique<DepthSnapshotCommand>(&mDepthSnapshot, true));
            mRenderCommandQueue.setDeferring(true);
            mRenderCommandQueue.addCommand(std::make_unique<DepthSnapshotCommand>(&mDepthSnapshot, false));
        }
        mRenderCommandQueue.setDeferring(deferring);
        if (deferring) {
            mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
        }
    };
    // The viewed level's names and highlights lying on it, taken from its decals to be drawn sharp
    QList<RoomDecals> viewedText;
    if (sharpText) {
        for (RoomDecals* decals :
             {opaqueDecals.contains(mMapCenterZ) ? &opaqueDecals[mMapCenterZ] : nullptr, seeThroughLevels.contains(mMapCenterZ) ? &seeThroughLevels[mMapCenterZ].decals : nullptr}) {
            if (!decals || (decals->text.isEmpty() && decals->ground.isEmpty())) {
                continue;
            }
            RoomDecals text;
            text.text = std::exchange(decals->text, {});
            text.ground = std::exchange(decals->ground, {});
            viewedText.append(text);
        }
    }
    // Over the viewed level's names, as a see-through level's rooms are drawn: depth first, so that each pixel blends
    // just the nearest face. Blurred with the rest, but after the names' depth is saved, so that they show through
    bool viewedLevelTopQueued = false;
    const auto queueViewedLevelTop = [&]() {
        if (viewedLevelTopQueued) {
            return;
        }
        viewedLevelTopQueued = true;
        deferText(true);
        for (const RoomDecals& text : std::as_const(viewedText)) {
            queueDecals(text);
        }
        deferText(false);
        if (std::all_of(seenThroughInstances.cbegin(), seenThroughInstances.cend(), [](const QVector<CubeInstanceData>& instances) {
                return instances.isEmpty();
            })) {
            return;
        }
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_COLOR_WRITE));
        queueShapes(seenThroughInstances);
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_COLOR_WRITE));
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DEPTH_FUNC_LEQUAL));
        queueShapes(seenThroughInstances, true);
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DEPTH_FUNC_LESS));
    };
    // The viewed level's names standing up or haloed, after everything else on it and over its rooms in front of them,
    // but under its labels shown on top, as on the 2D map
    bool namesQueued = false;
    const auto queueNames = [&]() {
        namesQueued = true;
        if (lastNames.text.isEmpty()) {
            return;
        }
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_TEST));
        queueDecals(lastNames);
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_TEST));
    };
    const auto queueOnTopLabels = [&](const qint64 lowest, const qint64 highest) {
        if (!namesQueued && lowest <= mMapCenterZ && mMapCenterZ <= highest) {
            if (lowest < mMapCenterZ) {
                renderLabels(true, static_cast<int>(lowest), mMapCenterZ - 1);
            }
            deferText(true);
            queueNames();
            renderLabels(true, mMapCenterZ, static_cast<int>(highest));
            deferText(false);
        } else {
            renderLabels(true, static_cast<int>(lowest), static_cast<int>(highest));
        }
    };
    // The viewed level's washes go over the levels below, which would otherwise show through them unwashed
    bool washed = false;
    for (const int level : std::as_const(levels)) {
        // Those on levels with nothing else shown, under this one
        if (level > unlabeledFrom) {
            queueOnTopLabels(unlabeledFrom, level - 1);
        }
        if (!washed && level >= mMapCenterZ) {
            queueWashes();
            washed = true;
        }
        queuePlate(level);
        const auto seeThrough = seeThroughLevels.constFind(level);
        // On the ground under the level's blocks and paths, both drawn already where they hide it
        if (seeThrough != seeThroughLevels.cend() && !seeThrough->shadows.isEmpty()) {
            mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(seeThrough->shadows,
                                                                                         mCameraController.getProjectionMatrix(),
                                                                                         mCameraController.getViewMatrix(),
                                                                                         mCameraController.getModelMatrix(),
                                                                                         RenderCommand::Shading::ModelShadow,
                                                                                         roomShape));
        }
        if (seeThrough != seeThroughLevels.cend() && !seeThrough->patches.isEmpty()) {
            mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(seeThrough->patches,
                                                                                         mCameraController.getProjectionMatrix(),
                                                                                         mCameraController.getViewMatrix(),
                                                                                         mCameraController.getModelMatrix(),
                                                                                         RenderCommand::Shading::ModelShadow,
                                                                                         GeometryManager::InstanceShape::Cylinder));
        }
        if (const auto exits = mSeeThroughExits.constFind(level); exits != mSeeThroughExits.cend()) {
            if (wireframes) {
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ADDITIVE_BLEND));
            }
            if (!exits->bars.isEmpty()) {
                mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(mScene.instances(RetainedMapScene::Layer::SeeThroughExitBars),
                                                                                             exits->bars,
                                                                                             QVector<CubeInstanceData>(),
                                                                                             mCameraController.getProjectionMatrix(),
                                                                                             mCameraController.getViewMatrix(),
                                                                                             mCameraController.getModelMatrix(),
                                                                                             exitShading()));
            }
            if (!exits->strokes.isEmpty()) {
                mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(mScene.instances(RetainedMapScene::Layer::SeeThroughExitStrokes),
                                                                                             exits->strokes,
                                                                                             QVector<CubeInstanceData>(),
                                                                                             mCameraController.getProjectionMatrix(),
                                                                                             mCameraController.getViewMatrix(),
                                                                                             mCameraController.getModelMatrix(),
                                                                                             RenderCommand::Shading::InkStroke));
            }
            if (!exits->vertices.isEmpty()) {
                // Arrowheads and dots lie on the lines' tops
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_POLYGON_OFFSET));
                mRenderCommandQueue.addCommand(std::make_unique<RenderTrianglesCommand>(
                        exits->vertices, exits->colors, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_POLYGON_OFFSET));
            }
            if (wireframes) {
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ALPHA_BLEND));
            }
        }
        const QVector<CubeInstanceData> apartSeeThrough = apartSeeThroughCubes.value(level);
        const QList<InstanceRun> seeThroughRuns = mScene.runs(RetainedMapScene::Layer::SeeThroughCubes, level, drawnApart);
        if (!seeThroughRuns.isEmpty() || !apartSeeThrough.isEmpty()) {
            // Depth first, then color only where that depth is: each pixel blends just the nearest face, not
            // a block's far faces too, nor a border's top through the room on it
            mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
            mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_COLOR_WRITE));
            queueCubes(RetainedMapScene::Layer::SeeThroughCubes, seeThroughRuns, apartSeeThrough, roomShading);
            mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_COLOR_WRITE));
            mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
            mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DEPTH_FUNC_LEQUAL));
            queueCubes(RetainedMapScene::Layer::SeeThroughCubes, seeThroughRuns, apartSeeThrough, roomShading);
            mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DEPTH_FUNC_LESS));
        }
        if (seeThrough != seeThroughLevels.cend()) {
            RenderCommand::Shading levelShading = roomShading;
            if (inkLozenges && level != mMapCenterZ) {
                levelShading = level > mMapCenterZ ? RenderCommand::Shading::InkHatched : RenderCommand::Shading::InkDashed;
            }
            if (!seeThrough->cubes.isEmpty()) {
                // Depth first, then color only where that depth is: each pixel blends just the nearest face, not
                // a block's far faces too, nor a border's top through the room on it
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_COLOR_WRITE));
                mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
                        seeThrough->cubes, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), levelShading, roomShape));
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_COLOR_WRITE));
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DEPTH_FUNC_LEQUAL));
                mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
                        seeThrough->cubes, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), levelShading, roomShape));
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DEPTH_FUNC_LESS));
            }
            // On the player's room's top, after it as a see-through room's paint would blend over the shadow
            if (!seeThrough->tokenShadows.isEmpty()) {
                mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(seeThrough->tokenShadows,
                                                                                             mCameraController.getProjectionMatrix(),
                                                                                             mCameraController.getViewMatrix(),
                                                                                             mCameraController.getModelMatrix(),
                                                                                             RenderCommand::Shading::ModelShadow,
                                                                                             GeometryManager::InstanceShape::Cylinder));
            }
            if (!seeThrough->wires.isEmpty()) {
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ADDITIVE_BLEND));
                if (!seeThrough->glows.isEmpty()) {
                    mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(seeThrough->glows,
                                                                                                 mCameraController.getProjectionMatrix(),
                                                                                                 mCameraController.getViewMatrix(),
                                                                                                 mCameraController.getModelMatrix(),
                                                                                                 RenderCommand::Shading::Unlit,
                                                                                                 roomShape));
                }
                mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(seeThrough->wires,
                                                                                             mCameraController.getProjectionMatrix(),
                                                                                             mCameraController.getViewMatrix(),
                                                                                             mCameraController.getModelMatrix(),
                                                                                             RenderCommand::Shading::Wireframe,
                                                                                             roomShape));
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ALPHA_BLEND));
            }
        }
        if (const auto lines = mInkOutlines.constFind(level); lines != mInkOutlines.cend()) {
            mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_POLYGON_OFFSET));
            mRenderCommandQueue.addCommand(std::make_unique<RenderTrianglesCommand>(
                    lines->vertices, lines->colors, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
            mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_POLYGON_OFFSET));
        }
        if (const auto decals = opaqueDecals.constFind(level); decals != opaqueDecals.cend()) {
            queueDecals(*decals);
        }
        if (seeThrough != seeThroughLevels.cend()) {
            queueDecals(seeThrough->decals);
        }
        if (level == mMapCenterZ) {
            queueViewedLevelTop();
        }
        queueOnTopLabels(level, level);
        unlabeledFrom = qint64{level} + 1;
    }
    if (!washed) {
        queueWashes();
    }
    queueViewedLevelTop();
    if (unlabeledFrom <= std::numeric_limits<int>::max()) {
        queueOnTopLabels(unlabeledFrom, std::numeric_limits<int>::max());
    }
    if (!namesQueued) {
        deferText(true);
        queueNames();
        deferText(false);
    }
    // Faintly, where anything stands between the pawn and the camera, so it is not lost inside a building
    if (std::any_of(tokenInstances.cbegin(), tokenInstances.cend(), [](const QVector<CubeInstanceData>& instances) {
            return !instances.isEmpty();
        })) {
        ShapeInstances ghosts = tokenInstances;
        for (QVector<CubeInstanceData>& instances : ghosts) {
            for (CubeInstanceData& instance : instances) {
                instance.color[3] = scmTokenGhost;
            }
        }
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DEPTH_FUNC_GREATER));
        queueShapes(ghosts);
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DEPTH_FUNC_LESS));
    }
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
    if (sharpText) {
        deferText(true);
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
        deferText(false);
    }
    mSeeThroughExits.clear();
}

ExitScene::Options ModernGLWidget::exitSceneOptions() const
{
    const float roomSize = 2.0f / scale;
    const float roomHeight = roomSize / zFlattening;
    ExitScene::Options options;
    options.areaId = mAID;
    options.centerZ = mMapCenterZ;
    const MapStyle& style = mapStyle();
    // Other levels stand on platforms rather than in place, and their exits with them
    options.levelsAbove = style.levelPlatforms ? 0 : mShowTopLevels;
    options.levelsBelow = style.levelPlatforms ? 0 : mShowBottomLevels;
    // As on the 2D map, the exit size setting is how many line widths make a room's width
    options.lineWidth = roomSize / static_cast<float>(qMax(0.1, mpHost->mLineSize)) * style.exitWidthFactor;
    // A model's paths lie low on the ground between its blocks; a diorama's are inlaid in its board, under its paving
    if (style.environmentKits) {
        options.lineHeight = scmDioramaPathHeight * roomHeight;
    } else {
        options.lineHeight = style.edges == MapStyle::Edges::ModelBlocks ? qMin(options.lineWidth / 2.0f, 0.25f * roomHeight) : qMin(options.lineWidth, 0.8f * roomHeight);
    }
    options.inOutStubs = mpHost->experimentEnabled(qsl("experiment.render-in-out-exits"));
    options.largeAreaExitArrows = mpHost->getLargeAreaExitArrows();
    options.exitColor = style.exitColor(mpHost->mFgColor_2);
    options.doorSwings = style.doors == MapStyle::Doors::Swings;
    options.doorBars = style.doors == MapStyle::Doors::Bars;
    options.environmentLines = style.environmentLines;
    options.mixedLineColor = style.mixedLineColor;
    options.glyphs = style.glyphs == MapStyle::Glyphs::Terminal;
    options.roomSize = roomSize;
    options.roundRooms = style.roundRooms(mpHost->mBubbleMode);
    options.dashedStairs = style.dashedStairs;
    options.background = backgroundColor();
    return options;
}

RenderCommand::Shading ModernGLWidget::exitShading() const
{
    switch (mapStyle().edges) {
    case MapStyle::Edges::GlowingWireframes:
        return RenderCommand::Shading::Wireframe;
    case MapStyle::Edges::ModelBlocks:
        return RenderCommand::Shading::ModelPath;
    case MapStyle::Edges::InkLozenges:
    case MapStyle::Edges::ViewedLevelRim:
    case MapStyle::Edges::InkOutlines:
    case MapStyle::Edges::StationRings:
    case MapStyle::Edges::ViewedLevelBase:
        return RenderCommand::Shading::Unlit;
    }
    return RenderCommand::Shading::Unlit;
}

float ModernGLWidget::exitSink(const ExitScene::Options& options) const
{
    if (mapStyle().edges != MapStyle::Edges::ModelBlocks) {
        return 0.0f;
    }
    // From the middle of the room's height, where ExitScene centers a line, to the ground, less half the line's height
    return (2.0f / scale / zFlattening - options.lineHeight) / 2.0f;
}

QColor ModernGLWidget::levelFadeTarget(const int z) const
{
    // Added onto what is under it, light faded toward a level's color would glow in that color rather than dim; and ink
    // thinned with water pales toward the paper rather than taking on a color
    if (!mudlet::self() || !mudlet::self()->drawUpperLowerLevels() || mapStyle().edges == MapStyle::Edges::GlowingWireframes || mapStyle().palette == MapStyle::Palette::Wash) {
        return backgroundColor();
    }
    return GeometryManager::levelFadeTarget(z - mMapCenterZ,
                                            backgroundColor(),
                                            GeometryManager::calmedLevelColor(mpHost->mUpperLevelColor, Host::scmDefaultUpperLevelColor),
                                            GeometryManager::calmedLevelColor(mpHost->mLowerLevelColor, Host::scmDefaultLowerLevelColor));
}

void ModernGLWidget::applyStyleGeometry()
{
    const MapStyle& style = mapStyle();
    scale = style.roomScale;
    zFlattening = style.roomFlattening;
}

void ModernGLWidget::stopPulse()
{
    // The constructor applies the style before it makes the timer
    if (mPulseTimer) {
        mPulseTimer->stop();
    }
    mPulseStartedAt.reset();
}

void ModernGLWidget::applyStyle()
{
    // Before any repaint, as picking a room reads them too
    applyStyleGeometry();
    if (mapStyle().playerMarker != MapStyle::PlayerMarker::Pulse) {
        stopPulse();
    }
    applyStacking();
}

void ModernGLWidget::applyStacking()
{
    // Only an opaque view may tell Qt that it paints over everything behind it; a failure's message is a child, which
    // Qt draws under a view stacked on top
    const bool translucent = backgroundColor().alpha() < 255 && mFailureMessage.isEmpty();
    setAttribute(Qt::WA_OpaquePaintEvent, !translucent);
    setAttribute(Qt::WA_AlwaysStackOnTop, translucent);
    // Qt asks for the window, not only this widget, to be repainted when stacking on top changes
    window()->update();
    update();
}

const MapStyle& ModernGLWidget::mapStyle() const
{
    return mpHost ? mpHost->mapStylePreset() : MapStyle::findOrDefault(MapStyle::defaultId());
}

QColor ModernGLWidget::backgroundColor() const
{
    return mapStyle().backgroundColor(mpHost->mBgColor_2);
}

void ModernGLWidget::queueBackdrop()
{
    const bool paper = mapStyle().postEffects.testFlag(MapStyle::PostEffect::PaperGrain);
    const bool sky = mapStyle().postEffects.testFlag(MapStyle::PostEffect::Sky);
    if (!paper && !sky) {
        return;
    }
    // Over the whole view, given in clip space, behind everything
    const QColor backdrop = backgroundColor();
    QVector<float> vertices;
    QVector<float> colors;
    for (const QPointF& corner : {QPointF(-1.0, -1.0), QPointF(1.0, -1.0), QPointF(1.0, 1.0), QPointF(-1.0, -1.0), QPointF(1.0, 1.0), QPointF(-1.0, 1.0)}) {
        vertices << static_cast<float>(corner.x()) << static_cast<float>(corner.y()) << 0.0f;
        const QColor color = sky ? (corner.y() > 0.0 ? MapStyle::scmSkyTop : MapStyle::scmSkyFoot) : backdrop;
        colors << color.redF() << color.greenF() << color.blueF() << color.alphaF();
    }
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_TEST));
    mRenderCommandQueue.addCommand(
            std::make_unique<RenderTrianglesCommand>(vertices, colors, QMatrix4x4(), QMatrix4x4(), QMatrix4x4(), paper ? RenderCommand::Shading::Paper : RenderCommand::Shading::Sky));
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_TEST));
}

QColor ModernGLWidget::playerMarkerColor() const
{
    const MapStyle& style = mapStyle();
    if (style.playerColor.isValid() && style.themesPlayerMarker(mpMap->mPlayerRoomStyle, mpHost->mMapStrongHighlight)) {
        return style.playerColor;
    }
    return RoomAppearance::playerBeaconColor(mpHost->mMapStrongHighlight ? 0 : mpMap->mPlayerRoomStyle, mpMap->mPlayerRoomOuterColor);
}

void ModernGLWidget::queueWashes()
{
    const MapStyle& style = mapStyle();
    TArea* pArea = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getArea(mAID) : nullptr;
    if (style.washReach <= 0.0f || !pArea) {
        return;
    }
    const float roomHeight = 2.0f / scale / zFlattening;
    const float size = style.washReach * 2.0f / scale;
    QHash<int, QVector4D> tints;
    std::array<GeometryData, MapDecals::scmWashVariants> batches;
    for (const int roomId : pArea->getAreaRooms()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (!pR || pR->isHidden() || pR->z() != mMapCenterZ) {
            continue;
        }
        auto tint = tints.find(pR->environment);
        if (tint == tints.end()) {
            const QColor wash = style.washColor(RoomAppearance::environmentColor(*mpMap, *mpHost, pR->environment));
            tint = tints.insert(pR->environment, QVector4D(wash.redF(), wash.greenF(), wash.blueF(), wash.alphaF()));
        }
        // Each room's own variant and quarter turn, so that neighbors' edges do not repeat and nothing moves between frames
        const quint32 hash = static_cast<quint32>(roomId) * 2654435761u;
        const int variant = static_cast<int>((hash >> 24u) % MapDecals::scmWashVariants);
        const int turn = static_cast<int>((hash >> 16u) % 4u);
        const QVector3D across = turn % 2 ? QVector3D(0.0f, turn == 1 ? size : -size, 0.0f) : QVector3D(turn == 0 ? size : -size, 0.0f, 0.0f);
        const QVector3D upward(-across.y(), across.x(), 0.0f);
        const QVector3D center(static_cast<float>(pR->x()), static_cast<float>(pR->y()), static_cast<float>(pR->z()) - roomHeight / 2.0f);
        GeometryManager::appendQuad(batches[variant], center - (across + upward) / 2.0f, across, upward, *tint);
    }
    // Within renderRooms()' levels, which write no depth: a wash's clear margin would cut holes in what comes after it
    for (int variant = 0; variant < MapDecals::scmWashVariants; ++variant) {
        GeometryData& batch = batches[variant];
        if (batch.isEmpty()) {
            continue;
        }
        batch.textureId = washTexture(variant);
        if (batch.textureId) {
            mRenderCommandQueue.addCommand(std::make_unique<RenderTexturedTrianglesCommand>(
                    batch, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
        }
    }
}

GLuint ModernGLWidget::washTexture(const int variant)
{
    return imageTexture(qsl("wash|%1").arg(variant), [variant] {
        return MapDecals::wash(variant, scmRoomTextureSize);
    });
}

void ModernGLWidget::queueGrid()
{
    if (!mpHost || !mpMap || !mpMap->mpRoomDB || !mpMap->mpRoomDB->getArea(mAID)) {
        return;
    }
    const QColor styleGridColor = mapStyle().gridColor;
    const bool styleGrid = styleGridColor.isValid();
    if (!styleGrid && (!mpHost->mMapperShowGrid || mpHost->mMapGridColor.alpha() == 0)) {
        return;
    }
    const float roomHeight = 2.0f / scale / zFlattening;
    // At the rooms' bottoms, so they stand on it
    const float gridZ = static_cast<float>(mMapCenterZ) - roomHeight / 2.0f;
    const QVector3D target = mCameraController.getTarget();
    const QPointF center(target.x(), target.y());
    // Roughly where the fog ends, past which the grid would be mostly noise. The fog is measured in eye distances,
    // and the camera's own distance is not in map units
    const qreal eyeDistance = mCameraController.rayThroughPixel(QPointF(width() / 2.0, height() / 2.0)).first.distanceToPoint(target);
    const qreal reach = eyeDistance * scmFogEnd;
    // Not QRectF::united(), which drops empty rectangles such as points
    QPointF lowest = center;
    QPointF highest = center;
    const qreal w = width();
    const qreal h = height();
    for (const QPointF& pixel : {QPointF(0.0, 0.0), QPointF(w / 2.0, 0.0), QPointF(w, 0.0), QPointF(w, h / 2.0), QPointF(w, h), QPointF(w / 2.0, h), QPointF(0.0, h), QPointF(0.0, h / 2.0)}) {
        const auto [origin, direction] = mCameraController.rayThroughPixel(pixel);
        QPointF reached;
        const float distance = std::abs(direction.z()) < 1e-6f ? -1.0f : (gridZ - origin.z()) / direction.z();
        if (distance > 0.0f) {
            const QVector3D point = origin + direction * distance;
            reached = QPointF(point.x(), point.y());
        } else {
            // Above the horizon: as far as the grid shows, that way
            reached = center + QPointF(direction.x(), direction.y()) * reach;
        }
        QLineF toReached(center, reached);
        if (toReached.length() > reach) {
            toReached.setLength(reach);
        }
        lowest = QPointF(qMin(lowest.x(), toReached.p2().x()), qMin(lowest.y(), toReached.p2().y()));
        highest = QPointF(qMax(highest.x(), toReached.p2().x()), qMax(highest.y(), toReached.p2().y()));
    }
    // The style's own grid runs between the rooms, as on squared drafting paper, so that rooms sit in its cells
    const QPointF gridOffset = styleGrid ? QPointF(0.5, 0.5) : QPointF();
    QList<QLineF> lines = GeometryManager::gridLines(QRectF(lowest - gridOffset, highest - gridOffset));
    if (lines.isEmpty()) {
        return;
    }

    const float pixel = mCameraController.worldUnitsPerPixel(QVector3D(target.x(), target.y(), gridZ));
    // As on the 2D map, a line size of 50 is a room spacing (one map unit) wide; never thinner than a pixel where the view looks
    const float lineWidth = styleGrid ? pixel : qMax(static_cast<float>(mpHost->mMapGridLineSize) / 50.0f, pixel);
    const QColor color = styleGrid ? styleGridColor : mpHost->mMapGridColor;
    QColor majorColor = color;
    majorColor.setAlphaF(qMin(1.0f, color.alphaF() * 2.5f));
    QVector<float> vertices;
    QVector<float> colors;
    vertices.reserve(lines.size() * 18);
    colors.reserve(lines.size() * 24);
    for (QLineF& line : lines) {
        line.translate(gridOffset);
        // Every fifth of the style's lines, counted from the map's origin, is stronger
        const qreal at = line.dx() == 0.0 ? line.x1() - gridOffset.x() : line.y1() - gridOffset.y();
        const QColor& lineColor = styleGrid && qRound64(at) % 5 == 0 ? majorColor : color;
        const QPointF side = QPointF(-line.dy(), line.dx()) * (lineWidth / 2.0 / line.length());
        const QPointF a = line.p1() + side;
        const QPointF b = line.p2() + side;
        const QPointF c = line.p2() - side;
        const QPointF d = line.p1() - side;
        for (const QPointF& corner : {a, b, c, a, c, d}) {
            vertices << static_cast<float>(corner.x()) << static_cast<float>(corner.y()) << gridZ;
            colors << lineColor.redF() << lineColor.greenF() << lineColor.blueF() << lineColor.alphaF();
        }
    }
    // Writing no depth, so what is drawn after it, nearer or further, paints over it as on the 2D map
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
    mRenderCommandQueue.addCommand(std::make_unique<RenderTrianglesCommand>(
            vertices, colors, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
}

void ModernGLWidget::renderConnections()
{
    mSeeThroughExits.clear();
    mExitGlyphs.clear();
    refreshScene();
    if (!mpMap || !mpMap->mpRoomDB || !mpHost || !mScene.hasExits()) {
        return;
    }

    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_TEST));
    const auto queueRuns = [this](const RetainedMapScene::Layer layer, const QList<InstanceRun>& runs, const RenderCommand::Shading shading) {
        if (!runs.isEmpty()) {
            mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(mScene.instances(layer),
                                                                                         runs,
                                                                                         QVector<CubeInstanceData>(),
                                                                                         mCameraController.getProjectionMatrix(),
                                                                                         mCameraController.getViewMatrix(),
                                                                                         mCameraController.getModelMatrix(),
                                                                                         shading));
        }
    };
    queueRuns(RetainedMapScene::Layer::ExitBars, mScene.runs(RetainedMapScene::Layer::ExitBars, std::nullopt, {}), exitShading());
    queueRuns(RetainedMapScene::Layer::ExitStrokes, mScene.runs(RetainedMapScene::Layer::ExitStrokes, std::nullopt, {}), RenderCommand::Shading::InkStroke);
    QVector<float> vertices;
    QVector<float> colors;
    mScene.appendTriangles(false, std::nullopt, vertices, colors);
    if (!vertices.isEmpty()) {
        // Arrowheads and dots lie on the lines' tops
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_POLYGON_OFFSET));
        mRenderCommandQueue.addCommand(std::make_unique<RenderTrianglesCommand>(
                vertices, colors, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_POLYGON_OFFSET));
    }
    // Every level with see-through exits, even those out of view, so that the levels' labels are drawn in the same order
    for (const int level : mScene.seeThroughExitLevels()) {
        LevelExitRuns& exits = mSeeThroughExits[level];
        exits.bars = mScene.runs(RetainedMapScene::Layer::SeeThroughExitBars, level, {});
        exits.strokes = mScene.runs(RetainedMapScene::Layer::SeeThroughExitStrokes, level, {});
        mScene.appendTriangles(true, level, exits.vertices, exits.colors);
    }
}


void ModernGLWidget::buildExitGeometry(const ExitScene::Scene& scene, const ExitScene::Options& options, const bool moreTransparent)
{
    ++mExitGeometryBuilds;
    mExitGeometry.bars.clear();
    mExitGeometry.strokes.clear();
    mExitGeometry.vertices.clear();
    mExitGeometry.colors.clear();
    mExitGeometry.seeThrough.clear();
    mExitGeometry.barLevels.clear();
    mExitGeometry.strokeLevels.clear();
    mExitGeometry.triangleLevels.clear();
    mExitGeometry.distant.clear();
    QMap<int, LevelExits>& seeThroughExits = mExitGeometry.seeThrough;
    // Glowing exits are added onto what is under them with their level's rooms, as they would cover it drawn solid
    const bool glowing = mapStyle().edges == MapStyle::Edges::GlowingWireframes;
    const MapStyle& style = mapStyle();
    QHash<int, QColor> fadeTargets;
    const auto faded = [&](const QColor& color, const int level) {
        auto fadeTarget = fadeTargets.constFind(level);
        if (fadeTarget == fadeTargets.cend()) {
            fadeTarget = fadeTargets.insert(level, levelFadeTarget(level));
        }
        // A custom line's own color, added onto the dark background, could leave nothing to see
        const QColor drawn = glowing ? style.wireColor(color, color) : color;
        if (level == mMapCenterZ) {
            return GeometryManager::fadedColor(drawn, GeometryManager::levelFade(0, moreTransparent), *fadeTarget);
        }
        return otherLevelColor(style, drawn, exitFade(level - mMapCenterZ, moreTransparent, glowing), *fadeTarget, level > mMapCenterZ);
    };

    const QVector3D sink(0.0f, 0.0f, exitSink(options));
    const float roomHeight = 2.0f / scale / zFlattening;
    // A flat or slanting line lies on the ground. An upright one, as a shaft or a custom line's last piece to another
    // level is, starts there but rises out of the block, or the block would all but swallow a shaft. Its dashes are
    // already cut, so it is pressed down evenly over the block's height: each keeps over half its length and their order
    const auto sunk = [&sink, roomHeight](const QVector3D& point, const int level, const bool upright) {
        return upright ? point - sink * qMax(0.0f, 1.0f - std::abs(point.z() - static_cast<float>(level)) / roomHeight) : point - sink;
    };
    // A tall building's storeys stand closer than their levels, so the shafts between them would rise out of its roof
    // Each building's x,y and the levels from its foot to its top storey
    QHash<std::pair<float, float>, std::pair<int, int>> towers;
    if (style.environmentKits) {
        if (const TArea* pArea = mpMap->mpRoomDB->getArea(mAID)) {
            const QHash<int, DioramaLayout::Piece>& pieces = dioramaPieces(*pArea);
            for (auto piece = pieces.constBegin(); piece != pieces.constEnd(); ++piece) {
                if (piece->storeys > 1) {
                    if (const TRoom* pRoom = mpMap->mpRoomDB->getRoom(piece.key())) {
                        const int foot = pRoom->z() - piece->storey;
                        towers.insert({static_cast<float>(pRoom->x()), static_cast<float>(pRoom->y())}, {foot, foot + piece->storeys - 1});
                    }
                }
            }
        }
    }
    const bool inkLozenges = style.edges == MapStyle::Edges::InkLozenges;
    const bool pavedPaths = style.environmentKits && style.pavedPathStrength > 0.0f;
    const float pavedPathHeight = 0.01f * roomHeight;
    QVector<CubeInstanceData>& bars = mExitGeometry.bars;
    QVector<CubeInstanceData>& strokes = mExitGeometry.strokes;
    bars.reserve(scene.segments.size());
    for (const ExitScene::Segment& segment : scene.segments) {
        QVector4D tint = faded(segment.color, segment.level);
        if (glowing) {
            tint.setW(tint.w() * scmGlowingExitStrength);
        }
        const bool upright = (segment.to - segment.from).toVector2D().lengthSquared() < 1e-8f;
        if (upright && !towers.isEmpty()) {
            // Only the shafts between its own storeys: one down out of its foot, or below it, still shows
            const auto tower = towers.constFind({segment.from.x(), segment.from.y()});
            const auto inside = [&tower](const float z) {
                return z > tower->first - 0.25f && z < tower->second + 0.25f;
            };
            if (tower != towers.cend() && inside(segment.from.z()) && inside(segment.to.z())) {
                continue;
            }
        }
        const CubeInstanceData bar(GeometryManager::barTransform(sunk(segment.from, segment.level, upright), sunk(segment.to, segment.level, upright), segment.width, segment.height),
                                   tint.x(),
                                   tint.y(),
                                   tint.z(),
                                   tint.w());
        // Not on a line sloping to another level, which leaves the paving
        if (pavedPaths && segment.level == mMapCenterZ && qAbs(segment.to.z() - segment.from.z()) < 1e-4f) {
            // Thinner than the path, and just over the thickest tile, so that it shows over any of them; from the ground,
            // which sunk() puts a line's height below its middle, whatever this segment's own height
            const QVector3D raise(0.0f, 0.0f, DioramaLayout::flatTileTop(roomHeight) + (pavedPathHeight - options.lineHeight) / 2.0f);
            seeThroughExits[segment.level].bars.append(CubeInstanceData(
                    GeometryManager::barTransform(sunk(segment.from, segment.level, false) + raise, sunk(segment.to, segment.level, false) + raise, segment.width * scmPavedPathWidth, pavedPathHeight),
                    tint.x(),
                    tint.y(),
                    tint.z(),
                    tint.w() * style.pavedPathStrength));
        }
        // Not drawn into the depth buffer, or it would cut its shape out of the levels below drawn after it
        const bool seeThrough = glowing || tint.w() < 1.0f;
        // Only a whole line tapers well: a door, a dash or a custom line's piece would thin out at one end
        if (inkLozenges && segment.stroke) {
            if (seeThrough) {
                seeThroughExits[segment.level].strokes.append(bar);
            } else {
                strokes.append(bar);
                mExitGeometry.strokeLevels.append(segment.level);
            }
        } else {
            if (seeThrough) {
                seeThroughExits[segment.level].bars.append(bar);
            } else {
                bars.append(bar);
                mExitGeometry.barLevels.append(segment.level);
            }
        }
    }

    QVector<float>& vertices = mExitGeometry.vertices;
    QVector<float>& colors = mExitGeometry.colors;
    vertices.reserve(scene.triangles.size() * 9);
    colors.reserve(scene.triangles.size() * 12);
    for (const ExitScene::Triangle& triangle : scene.triangles) {
        const QVector4D tint = faded(triangle.color, triangle.level);
        LevelExits* seeThrough = glowing || tint.w() < 1.0f ? &seeThroughExits[triangle.level] : nullptr;
        // An upright arrowhead, as on a line straight up, stays with the line's middle, which is not sunk
        const QVector3D normal = QVector3D::crossProduct(triangle.b - triangle.a, triangle.c - triangle.a);
        const QVector3D drop = std::abs(normal.z()) < 0.01f * normal.length() ? QVector3D() : sink;
        for (const QVector3D& corner : {triangle.a - drop, triangle.b - drop, triangle.c - drop}) {
            (seeThrough ? seeThrough->vertices : vertices) << corner.x() << corner.y() << corner.z();
            (seeThrough ? seeThrough->colors : colors) << tint.x() << tint.y() << tint.z() << tint.w();
        }
        if (seeThrough) {
            seeThrough->distant.append(triangle.distant);
        } else {
            mExitGeometry.triangleLevels.append(triangle.level);
            mExitGeometry.distant.append(triangle.distant);
        }
    }
}

namespace {
// The colors environments 1 to 16 are drawn in
std::array<QColor, 16> mapperHostColors(const Host& host)
{
    return {host.mRed_2,
            host.mGreen_2,
            host.mYellow_2,
            host.mBlue_2,
            host.mMagenta_2,
            host.mCyan_2,
            host.mWhite_2,
            host.mBlack_2,
            host.mLightRed_2,
            host.mLightGreen_2,
            host.mLightYellow_2,
            host.mLightBlue_2,
            host.mLightMagenta_2,
            host.mLightCyan_2,
            host.mLightWhite_2,
            host.mLightBlack_2};
}
} // namespace

ModernGLWidget::SceneInputs ModernGLWidget::sceneInputs() const
{
    SceneInputs inputs;
    inputs.areaId = mAID;
    inputs.mapRevision = mpMap->mapRevision();
    inputs.exitsRevision = mpMap->mpRoomDB->exitsRevision();
    if (const TArea* pArea = mpMap->mpRoomDB->getArea(mAID)) {
        inputs.roomsVersion = pArea->getRoomsVersion();
        inputs.gridMode = pArea->gridMode;
    }
    inputs.appearanceRevision = mpMap->appearanceRevision();
    inputs.centerZ = mMapCenterZ;
    inputs.levelsAbove = mShowTopLevels;
    inputs.levelsBelow = mShowBottomLevels;
    inputs.scale = scale;
    inputs.zFlattening = zFlattening;
    inputs.showBorders = mpHost->mMapperShowRoomBorders;
    inputs.borderSize = mpHost->mRoomBorderSize;
    inputs.lineSize = mpHost->mLineSize;
    inputs.moreTransparent = mpHost->experimentEnabled(qsl("experiment.rendering.more-transparent"));
    inputs.drawUpperLowerLevels = mudlet::self() && mudlet::self()->drawUpperLowerLevels();
    inputs.inOutStubs = mpHost->experimentEnabled(qsl("experiment.render-in-out-exits"));
    inputs.largeAreaExitArrows = mpHost->getLargeAreaExitArrows();
    inputs.specialExitMarkers = mpHost->mMapperShowSpecialExitMarkers;
    inputs.borderColor = mpHost->mRoomBorderColor;
    inputs.background = backgroundColor();
    inputs.foreground = mpHost->mFgColor_2;
    inputs.upperLevelColor = mpHost->mUpperLevelColor;
    inputs.lowerLevelColor = mpHost->mLowerLevelColor;
    inputs.hostColors = mapperHostColors(*mpHost);
    inputs.envColors = mpMap->mEnvColors;
    inputs.customEnvColors = mpMap->mCustomEnvColors;
    inputs.styleId = mapStyle().id;
    inputs.exitGeometryBuilds = mExitGeometryBuilds;
    return inputs;
}

void ModernGLWidget::refreshScene()
{
    if (!mpMap || !mpMap->mpRoomDB || !mpHost) {
        return;
    }
    const ExitScene::Options options = exitSceneOptions();
    const ExitScene::Scene& exits = exitScene(options);
    if (exits.solidDashRoomId && !mSolidDashWarned) {
        mSolidDashWarned = true;
        qWarning().nospace() << "ModernGLWidget: room " << exits.solidDashRoomId
                             << "'s dotted or dashed exit line is drawn solid, as its pattern would repeat too many times along it: the line is very long or the exit lines very thin";
    }
    mExitGlyphs = exits.glyphs;
    const bool moreTransparent = mpHost->experimentEnabled(qsl("experiment.rendering.more-transparent"));
    const MapStyle& style = mapStyle();
    const ExitGeometry::Inputs exitInputs{mExitSceneBuilds,
                                          style.id,
                                          moreTransparent,
                                          mudlet::self() && mudlet::self()->drawUpperLowerLevels(),
                                          mpHost->mUpperLevelColor,
                                          mpHost->mLowerLevelColor,
                                          mShowTopLevels,
                                          mShowBottomLevels};
    if (!mExitGeometry.valid || !(mExitGeometry.inputs == exitInputs)) {
        buildExitGeometry(exits, options, moreTransparent);
        mExitGeometry.inputs = exitInputs;
        mExitGeometry.valid = true;
    }

    const SceneInputs inputs = sceneInputs();
    if (mSceneInputs != inputs) {
        mSceneInputs = inputs;
        mScene.clear();
        mSceneMaxRoomId = 0;
        if (const TArea* pArea = mpMap->mpRoomDB->getArea(mAID)) {
            const auto addBars = [this](const RetainedMapScene::Layer layer, const QVector<CubeInstanceData>& bars, const QVector<int>& levels, const std::optional<int> level) {
                for (qsizetype index = 0; index < bars.size(); ++index) {
                    const CubeInstanceData& bar = bars.at(index);
                    mScene.addInstance(layer, 0, level.value_or(levels.value(index)), bar.transform.column(3).toVector2D().toPointF(), bar);
                }
            };
            const auto addTriangles = [this](const bool seeThrough,
                                             const QVector<float>& vertices,
                                             const QVector<float>& colors,
                                             const QVector<int>& levels,
                                             const QVector<bool>& distant,
                                             const std::optional<int> level) {
                for (qsizetype index = 0; index * 9 < vertices.size(); ++index) {
                    const auto corner = [&vertices, index](const int which) {
                        const qsizetype at = index * 9 + which * 3;
                        return QVector3D(vertices.at(at), vertices.at(at + 1), vertices.at(at + 2));
                    };
                    const qsizetype color = index * 12;
                    const QVector4D tint(colors.at(color), colors.at(color + 1), colors.at(color + 2), colors.at(color + 3));
                    mScene.addTriangle(seeThrough, level.value_or(levels.value(index)), corner(0), corner(1), corner(2), tint, distant.value(index));
                }
            };
            addBars(RetainedMapScene::Layer::ExitBars, mExitGeometry.bars, mExitGeometry.barLevels, std::nullopt);
            addBars(RetainedMapScene::Layer::ExitStrokes, mExitGeometry.strokes, mExitGeometry.strokeLevels, std::nullopt);
            addTriangles(false, mExitGeometry.vertices, mExitGeometry.colors, mExitGeometry.triangleLevels, mExitGeometry.distant, std::nullopt);
            for (auto level = mExitGeometry.seeThrough.cbegin(); level != mExitGeometry.seeThrough.cend(); ++level) {
                addBars(RetainedMapScene::Layer::SeeThroughExitBars, level->bars, {}, level.key());
                addBars(RetainedMapScene::Layer::SeeThroughExitStrokes, level->strokes, {}, level.key());
                addTriangles(true, level->vertices, level->colors, {}, level->distant, level.key());
            }

            const float roomSize = 2.0f / scale;
            const bool keptRooms = roomsKeptInScene(style);
            for (const int roomId : pArea->getAreaRooms()) {
                mSceneMaxRoomId = qMax(mSceneMaxRoomId, roomId);
                const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
                if (!pR || pR->isHidden() || !levelShown(pR->z())) {
                    continue;
                }
                const QPointF anchor(pR->x(), pR->y());
                if (keptRooms) {
                    addRoomCubes(*pR, false, false, [&](const RetainedMapScene::Layer layer, const CubeInstanceData& cube) {
                        mScene.addInstance(layer, roomId, pR->z(), anchor, cube);
                    });
                }
                RetainedMapScene::Room room;
                room.id = roomId;
                room.center = QVector3D(pR->x(), pR->y(), pR->z());
                room.decalReach = qMax(roomSize, pR->highlight ? pR->highlightRadius * style.highlightScale : 0.0f);
                room.nameLength = static_cast<int>(pR->name.size());
                const QPointF nameOffset = RoomAppearance::nameOffset(pR->userData.value(ROOM_UI_NAMEPOS));
                room.nameOffset = static_cast<float>(std::abs(nameOffset.x()) + std::abs(nameOffset.y()));
                room.highlighted = pR->highlight;
                mScene.addRoom(room);
            }
        }
        mScene.finish();
    }
    mScene.cull(sceneView());
}

RetainedMapScene::View ModernGLWidget::sceneView() const
{
    RetainedMapScene::View view;
    view.eye = mCameraController.getViewMatrix() * mCameraController.getModelMatrix();
    view.projection = mCameraController.getProjectionMatrix() * view.eye;
    view.viewport = size();
    const QVector3D target = mCameraController.getTarget();
    const float targetDepth = -view.eye.map(target).z();
    // With no depth to measure by, every tile counts as near
    view.unitsPerPixelPerDepth = targetDepth > 1e-4f ? mCameraController.worldUnitsPerPixel(target) / targetDepth : 0.0f;
    view.roomSize = 2.0f / scale;
    view.detailPixels = mDetailPixels;
    return view;
}

void ModernGLWidget::addRoomCubes(const TRoom& room, const bool hovered, const bool solidPlayer, const std::function<void(RetainedMapScene::Layer, const CubeInstanceData&)>& add) const
{
    const TArea* pArea = mpMap->mpRoomDB->getArea(mAID);
    const bool gridMode = pArea && pArea->gridMode;
    const bool moreTransparent = mpHost->experimentEnabled(qsl("experiment.rendering.more-transparent"));
    const MapStyle& style = mapStyle();
    const QColor background = backgroundColor();
    const QColor contrast = ExitAppearance::contrastColor(background);
    const float roomSize = 2.0f / scale;
    const float roomHeight = 2.0f / scale / zFlattening;
    // As on the 2D map, a border of thickness 1 is this much of the room's width, and grows outward
    const float borderUnit = mpHost->mRoomBorderSize > 0.0 ? roomSize / static_cast<float>(mpHost->mRoomBorderSize) : 0.0f;

    const auto rx = static_cast<float>(room.x());
    const auto ry = static_cast<float>(room.y());
    const auto rz = static_cast<float>(room.z()) + (hovered ? roomHeight : 0.0f);
    const GeometryManager::LevelFade fade = GeometryManager::levelFade(room.z() - mMapCenterZ, moreTransparent);
    const QColor fadeTarget = levelFadeTarget(room.z());
    const QColor roomColor = style.roomColor(RoomAppearance::environmentColor(*mpMap, *mpHost, room.environment));
    QVector4D roomTint = GeometryManager::fadedColor(roomColor, fade, fadeTarget);
    if (solidPlayer) {
        // Without its marker the player's room is drawn solid, so it still stands out
        const QColor playerColor = style.playerRoomColor();
        roomTint = QVector4D(playerColor.redF(), playerColor.greenF(), playerColor.blueF(), 1.0f);
    }
    const bool seeThrough = roomTint.w() < 1.0f;
    // An outline is a lower, wider block, so that its top shows only as a rim around the room
    const auto outline = [&](const float width, const QVector4D& tint, const float height = 0.6f) {
        const float spread = (roomSize + 2.0f * width) / roomSize;
        QMatrix4x4 outlineTransform;
        outlineTransform.translate(rx, ry, rz);
        outlineTransform.scale(spread / scale, spread / scale, height / scale / zFlattening);
        return CubeInstanceData(outlineTransform, tint.x(), tint.y(), tint.z(), tint.w());
    };

    const bool bordered = (mpHost->mMapperShowRoomBorders || room.mBorderColor.isValid() || room.mBorderThickness > 0) && !gridMode;
    if (hovered) {
        // Taller than a border, so that it shows over one
        add(RetainedMapScene::Layer::Outlines, outline(roomSize * scmHoverOutline, QVector4D(contrast.redF(), contrast.greenF(), contrast.blueF(), 1.0f), 0.75f));
    } else if (!bordered && !gridMode && room.z() == mMapCenterZ && !seeThrough) {
        // Halfway from the room's color to the one that stands out on the background, or for a base to the background itself
        const QColor rimTarget = style.edges == MapStyle::Edges::ViewedLevelBase ? background : contrast;
        add(RetainedMapScene::Layer::Outlines, outline(roomSize * scmLevelOutline, GeometryManager::fadedColor(roomColor, {.towardBackground = 0.5f, .opacity = 1.0f}, rimTarget)));
    }
    if (bordered) {
        const float borderWidth = (room.mBorderThickness > 0 ? room.mBorderThickness : 1) * borderUnit;
        const QColor borderColor = room.mBorderColor.isValid() ? room.mBorderColor : style.roomBorderColor(mpHost->mRoomBorderColor, roomColor, background);
        const QVector4D borderTint = GeometryManager::fadedColor(borderColor, fade, fadeTarget);
        add(borderTint.w() < 1.0f ? RetainedMapScene::Layer::SeeThroughCubes : RetainedMapScene::Layer::Borders, outline(borderWidth, borderTint));
    }

    QMatrix4x4 transform;
    transform.translate(rx, ry, rz);
    transform.scale(1.0f / scale, 1.0f / scale, 1.0f / scale / zFlattening);
    add(seeThrough ? RetainedMapScene::Layer::SeeThroughCubes : RetainedMapScene::Layer::Rooms, CubeInstanceData(transform, roomTint.x(), roomTint.y(), roomTint.z(), roomTint.w()));
}

void ModernGLWidget::renderCube(float x, float y, float z, float size, float r, float g, float b, float a)
{
    // Create render command and queue it
    auto command = std::make_unique<RenderCubeCommand>(x, y, z, size, r, g, b, a, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix());
    mRenderCommandQueue.addCommand(std::move(command));
}

void ModernGLWidget::shiftCamera(float verticalAngle, float horizontalAngle, float rotationAngle)
{
    mCameraController.shiftPerspective(verticalAngle, horizontalAngle, rotationAngle);
    emitCameraControls();
    update();
}

bool ModernGLWidget::cameraFixedByGridMode() const
{
    if (!mpMap || !mpMap->mpRoomDB) {
        return false;
    }
    const TArea* pArea = mpMap->mpRoomDB->getArea(areaShownNext());
    return pArea && pArea->gridMode;
}

int ModernGLWidget::areaShownNext() const
{
    // The next paint moves a view that follows the player to the player's area
    if (mpMap && mpMap->mpRoomDB && followingPlayer()) {
        if (const TRoom* pPlayerRoom = mpMap->mpRoomDB->getRoom(mpMap->mRoomIdHash.value(mpMap->mProfileName))) {
            return pPlayerRoom->getArea();
        }
    }
    return mAID;
}

void ModernGLWidget::setCameraDistance(float r)
{
    stopFlight();
    mZoomHandover.reset();
    mCameraController.setScale(r);
    mDistanceRequested = true;
    mFrameWhenShown = false;
    emitCameraControls();
    update();
}

void ModernGLWidget::setCameraPosition(float r, float theta, float phi)
{
    stopFlight();
    mZoomHandover.reset();
    mCameraController.setPosition(r, theta, phi);
    mDistanceRequested = true;
    // Set for the area on view, so it is that area's camera now even before a paint
    mFramePending = false;
    mFrameWhenShown = false;
    emitCameraControls();
    update();
}

namespace {
// The scale slider runs 0 to 1000, from farthest to closest, evenly on a log scale
constexpr int scmScaleSliderSteps = 1000;
// The tilt slider runs -100 (low, toward the horizon) to 100 (looking straight down)
constexpr float scmTiltPerSliderStep = (CameraController::scmMaxTilt - CameraController::scmMinTilt) / 200.0f;
constexpr float scmTiltAtSliderCenter = (CameraController::scmMaxTilt + CameraController::scmMinTilt) / 2.0f;

float distanceForScaleSlider(int value)
{
    const float fraction = static_cast<float>(value) / scmScaleSliderSteps;
    return CameraController::scmMaxDistance * std::pow(CameraController::scmMinDistance / CameraController::scmMaxDistance, fraction);
}

int scaleSliderForDistance(float distance)
{
    return qRound(scmScaleSliderSteps * std::log(distance / CameraController::scmMaxDistance) / std::log(CameraController::scmMinDistance / CameraController::scmMaxDistance));
}

float tiltForSlider(int value)
{
    return scmTiltAtSliderCenter - scmTiltPerSliderStep * static_cast<float>(value);
}

int sliderForTilt(float tilt)
{
    return qRound((scmTiltAtSliderCenter - tilt) / scmTiltPerSliderStep);
}

// Into -180 to 180, the middle of the sliders' range
int sliderForAngle(float degrees)
{
    return qRound(std::remainder(degrees, 360.0f));
}
} // namespace

void ModernGLWidget::emitCameraControls()
{
    const QVector3D position = mCameraController.getPosition();
    emit cameraControlsChanged(scaleSliderForDistance(mCameraController.getScale()),
                               sliderForTilt(position.y()),
                               sliderForAngle(mCameraController.getRoll()),
                               sliderForAngle(position.z() - CameraController::scmNorthUpAzimuth));
}

void ModernGLWidget::setOrientationKeepingRoll(float theta, float phi)
{
    mCameraController.setOrientation(theta, phi, mCameraController.getRoll());
}

void ModernGLWidget::frameArea()
{
    mFramePending = false;
    if (!mpMap || !mpMap->mpRoomDB) {
        return;
    }
    frameRooms(mpMap->mpRoomDB->get2DMapZoom(mAID), roomsAloneDistance(mAID));
}

void ModernGLWidget::settleCamera()
{
    if (!restoreCamera(true)) {
        frameArea();
    }
}

// The same span of rooms the 2D map shows at this zoom, no further out than furthest
void ModernGLWidget::frameRooms(const qreal zoom, const float furthest)
{
    const float aspectRatio = height() > 0 ? static_cast<float>(width()) / static_cast<float>(height()) : 1.0f;
    mCameraController.setScale(std::min(CameraController::distanceToShow(static_cast<float>(zoom), aspectRatio), furthest));
    // Framed by the area's own size, which the zoom levels must then go by too
    mZoomHandover.reset();
    emitCameraControls();
}

void ModernGLWidget::applyMapZoom(const qreal zoom, const int areaId)
{
    // So that the area is framed for this zoom when it is next shown
    if (mSavedCameras.remove(areaId)) {
        writeSavedCameras();
    }
    if (areaId != mAID) {
        return;
    }
    stopFlight();
    frameRooms(zoom, roomsAloneDistance(mAID));
    mFrameWhenShown = !isVisible();
    mDistanceRequested = false;
    update();
}

// Implement slot methods (same interface as original)
void ModernGLWidget::slot_showAllLevels()
{
    mShowTopLevels = 999999;
    mShowBottomLevels = 999999;
    update();
}

void ModernGLWidget::slot_shiftDown()
{
    mShiftMode = true;
    mCameraController.translateTargetBackward();
    update();
}

void ModernGLWidget::slot_shiftUp()
{
    mShiftMode = true;
    mCameraController.translateTargetForward();
    update();
}

void ModernGLWidget::slot_shiftLeft()
{
    mShiftMode = true;
    mCameraController.translateTargetLeft();
    update();
}

void ModernGLWidget::slot_shiftRight()
{
    mShiftMode = true;
    mCameraController.translateTargetRight();
    update();
}

void ModernGLWidget::slot_shiftZup()
{
    mShiftMode = true;
    // Not the camera target: each paint sets that from the view center
    ++mMapCenterZ;
    update();
}

void ModernGLWidget::slot_shiftZdown()
{
    mShiftMode = true;
    // Not the camera target: each paint sets that from the view center
    --mMapCenterZ;
    update();
}

void ModernGLWidget::slot_singleLevelView()
{
    mShowTopLevels = 0;
    mShowBottomLevels = 0;
    update();
}

void ModernGLWidget::slot_showMoreUpperLevels()
{
    mShowTopLevels += 1;
    update();
}

void ModernGLWidget::slot_showLessUpperLevels()
{
    mShowTopLevels--;
    if (mShowTopLevels < 0) {
        mShowTopLevels = 0;
    }
    update();
}

void ModernGLWidget::slot_showMoreLowerLevels()
{
    mShowBottomLevels++;
    update();
}

void ModernGLWidget::slot_showLessLowerLevels()
{
    mShowBottomLevels--;
    if (mShowBottomLevels < 0) {
        mShowBottomLevels = 0;
    }
    update();
}

void ModernGLWidget::slot_defaultView()
{
    mCameraController.setDefaultView();
    is2DView = false;
    emitCameraControls();
    update();
}

void ModernGLWidget::slot_sideView()
{
    mCameraController.setSideView();
    is2DView = false;
    emitCameraControls();
    update();
}

void ModernGLWidget::slot_topView()
{
    mCameraController.setTopView();
    is2DView = true;
    emitCameraControls();
    update();
}

void ModernGLWidget::slot_setScale(int value)
{
    stopFlight();
    mCameraController.setScale(distanceForScaleSlider(value));
    mFrameWhenShown = false;
    update();
}

void ModernGLWidget::slot_setCameraPositionX(int value)
{
    setOrientationKeepingRoll(tiltForSlider(value), mCameraController.getPosition().z());
    is2DView = false;
    update();
}

void ModernGLWidget::slot_setCameraPositionY(int value)
{
    const QVector3D position = mCameraController.getPosition();
    mCameraController.setOrientation(position.y(), position.z(), static_cast<float>(value));
    is2DView = false;
    update();
}

void ModernGLWidget::slot_setCameraPositionZ(int value)
{
    setOrientationKeepingRoll(mCameraController.getPosition().y(), CameraController::scmNorthUpAzimuth + static_cast<float>(value));
    is2DView = false;
    update();
}

void ModernGLWidget::slot_shiftCameraDown()
{
    const QVector3D position = mCameraController.getPosition();
    setOrientationKeepingRoll(position.y() + 3.0f, position.z());
    is2DView = false;
    emitCameraControls();
    update();
}

void ModernGLWidget::slot_shiftCameraUp()
{
    const QVector3D position = mCameraController.getPosition();
    setOrientationKeepingRoll(position.y() - 3.0f, position.z());
    is2DView = false;
    emitCameraControls();
    update();
}

void ModernGLWidget::slot_shiftCameraLeft()
{
    turnCamera(-3.0f);
}

void ModernGLWidget::slot_shiftCameraRight()
{
    turnCamera(3.0f);
}

void ModernGLWidget::turnCamera(const float degrees)
{
    const QVector3D position = mCameraController.getPosition();
    setOrientationKeepingRoll(position.y(), position.z() + degrees);
    is2DView = false;
    emitCameraControls();
    update();
}

void ModernGLWidget::setViewCenter(int areaId, int xPos, int yPos, int zPos)
{
    mShiftMode = true;
    // Hold this view until the player moves on, as the 2D map does
    mRID = mpMap ? mpMap->mRoomIdHash.value(mpMap->mProfileName) : 0;
    mPreviousRID = mRID;

    if (areaId != mAID) {
        jumpTo(areaId, xPos, yPos, zPos);
    } else {
        startSmoothTransition(areaId, xPos, yPos, zPos);
    }
}

void ModernGLWidget::syncView(int areaId, int x, int y, int z, int roomId)
{
    mShiftMode = true;
    mRID = roomId;
    mPreviousRID = roomId;
    jumpTo(areaId, x, y, z);
}

bool ModernGLWidget::followingPlayer() const
{
    if (mSecondaryView) {
        return false;
    }
    if (!mShiftMode || !mpMap) {
        return true;
    }
    // The area it was taken to was deleted, and paintGL() would only re-present that area's last frame
    if (mpMap->mpRoomDB && !mpMap->mpRoomDB->getArea(mAID)) {
        return true;
    }
    // Not while rooms are dragged, as they follow the pointer across the map and would go along with the view
    return !mMovingRooms && (mRID != mpMap->mRoomIdHash.value(mpMap->mProfileName) || mpMap->mNewMove);
}

void ModernGLWidget::followPlayer()
{
    if (mSecondaryView) {
        // Its map window goes to the player's room when asked, but stays there as the player moves on
        const TRoom* pRoom = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getRoom(mpMap->mRoomIdHash.value(mpMap->mProfileName)) : nullptr;
        if (pRoom) {
            setViewCenter(pRoom->getArea(), pRoom->x(), pRoom->y(), pRoom->z());
        }
        return;
    }
    mShiftMode = false;
    update();
}

void ModernGLWidget::setSecondaryView(const bool secondary)
{
    mSecondaryView = secondary;
    if (secondary) {
        mShiftMode = true;
    }
}

void ModernGLWidget::holdView()
{
    // Held as a view moved by hand is, so it does not chase the player's room if that is among those moved
    mShiftMode = true;
    mRID = mpMap ? mpMap->mRoomIdHash.value(mpMap->mProfileName) : 0;
    mPreviousRID = mRID;
}

void ModernGLWidget::jumpTo(int areaId, int x, int y, int z)
{
    stopSmoothTransition();
    if (areaId != mAID) {
        saveCamera();
        mAID = areaId;
        mZoomHandover.reset();
        const TArea* pArea = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getArea(areaId) : nullptr;
        mFramePending = !restoreCamera(pArea && pArea->gridMode);
        mFrameWhenShown = !isVisible();
        // As the 2D map does on changing area, so that room actions never reach rooms out of sight
        if (mp2DMap) {
            mp2DMap->pruneRoomSelectionToArea(areaId);
        }
    }
    mAID = areaId;
    mMapCenterX = x;
    mMapCenterY = y;
    mMapCenterZ = z;
    mViewCenterOffset = QPointF();
    mCameraController.setTarget(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
    update();
}

void ModernGLWidget::wheelEvent(QWheelEvent* e)
{
    const float steps = CameraController::wheelZoomSteps(e->angleDelta().y(), e->modifiers().testFlag(Qt::ControlModifier), mudlet::self()->invertMapZoom());
    e->accept();
    if (qFuzzyIsNull(steps)) {
        return;
    }
    zoomBySteps(steps, e->position().toPoint());
}

void ModernGLWidget::zoomBySteps(const float steps, const std::optional<QPoint> at)
{
    stopFlight();
    if (steps > 0.0f) {
        zoomIntoAreaAt(at.value_or(QPoint(width() / 2, height() / 2)));
    }
    const std::optional<QPointF> before = at ? mapPointOnLevel(*at, mMapCenterZ) : std::nullopt;
    mCameraController.zoomBy(steps);
    const std::optional<QPointF> after = before ? mapPointOnLevel(*at, mMapCenterZ) : std::nullopt;
    // About the center the point moves only by rounding, which must not stop the view following the player
    if (after && QLineF(*before, *after).length() > 1e-3) {
        const QVector3D target = mCameraController.getTarget();
        stopSmoothTransition();
        holdView();
        centerViewOn(target + QVector3D(static_cast<float>(before->x() - after->x()), static_cast<float>(before->y() - after->y()), 0.0f));
    }
    settleZoomHandover();
    mFrameWhenShown = false;
    emitCameraControls();
    update();
}

void ModernGLWidget::zoomIntoAreaAt(const QPoint& position)
{
    // Not with rooms or the view being dragged, which go by the area shown
    if (mMovingRooms || mRectangleSelecting || mPanMode || !mpMap || !mpMap->mpRoomDB) {
        return;
    }
    updateMatrices();
    if (!zoomWeights().areasPicked()) {
        return;
    }
    // Over empty space, the nearest area, but not one so far off that it is out of sight
    const int areaId = areaAt(position, static_cast<float>(std::min(width(), height())) / 2.0f);
    const MapAtlas::Area* pTo = mAtlas.area(areaId);
    const TArea* pArea = pTo ? mpMap->mpRoomDB->getArea(areaId) : nullptr;
    const std::optional<QPointF> under = mapPointOnLevel(position, mMapCenterZ);
    if (!pArea || areaId == mAID || !under) {
        return;
    }
    const MapAtlas::Area* pFrom = mAtlas.area(mAID);
    // The old area's coordinates to the new one's
    const QPointF shift = (pFrom ? pFrom->offset : QPointF()) - pTo->offset;
    const QVector3D target = mCameraController.getTarget();
    stopSmoothTransition();
    const QPointF pointed = *under + shift;
    // On the level of its room nearest what is under the point
    int level = pTo->landingLevel;
    qreal nearest = std::numeric_limits<qreal>::max();
    for (const int roomId : pArea->getAreaRooms()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (!pR || pR->isHidden()) {
            continue;
        }
        const QPointF apart = QPointF(pR->x(), pR->y()) - pointed;
        if (const qreal squared = QPointF::dotProduct(apart, apart); squared < nearest) {
            nearest = squared;
            level = pR->z();
        }
    }
    const float fromRadius = shownRadius();
    if (mp2DMap) {
        mp2DMap->pruneRoomSelectionToArea(areaId);
    }
    mAID = areaId;
    mZoomHandover.reset();
    const float distance = mCameraController.getScale();
    const float span = MapAtlas::handoverSpan(fromRadius, static_cast<float>(TAreaGraph::radiusOf(*pArea)), distance / CameraController::scmMinDistance);
    if (fromRadius > 0.0f && span > 1.0f) {
        mZoomHandover = ZoomHandover{fromRadius, distance, span};
    }
    mFramePending = false;
    mFrameWhenShown = false;
    holdView();
    centerViewOn(QVector3D(target.x() + static_cast<float>(shift.x()), target.y() + static_cast<float>(shift.y()), static_cast<float>(level)));
    emit areaFlownInto(areaId);
}

void ModernGLWidget::centerViewOn(const QVector3D& point)
{
    // Rooms may sit at the ends of the int range
    const auto nearestRoom = [](const float coordinate) {
        return static_cast<int>(std::clamp<qint64>(qRound64(coordinate), std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
    };
    mMapCenterX = nearestRoom(point.x());
    mMapCenterY = nearestRoom(point.y());
    mMapCenterZ = nearestRoom(point.z());
    mViewCenterOffset = QPointF(point.x() - static_cast<qreal>(mMapCenterX), point.y() - static_cast<qreal>(mMapCenterY));
    // updateMatrices() leaves the target alone mid-drag
    mCameraController.setTarget(point.x(), point.y(), static_cast<float>(mMapCenterZ));
    updateMatrices();
}

void ModernGLWidget::settleZoomHandover()
{
    if (mZoomHandover && mZoomHandover->atDistance / mCameraController.getScale() >= mZoomHandover->span) {
        mZoomHandover.reset();
    }
}

bool ModernGLWidget::levelInRange(const int z) const
{
    const int levelsAbove = z - mMapCenterZ;
    return levelsAbove >= 0 ? levelsAbove <= mShowTopLevels : -levelsAbove <= mShowBottomLevels;
}

bool ModernGLWidget::levelShown(const int z) const
{
    return levelInRange(z) && (z == mMapCenterZ || !mapStyle().levelPlatforms);
}

namespace {
// Where a ray first meets an axis-aligned box, as a distance along it, by the slab method
std::optional<float> rayHitsBox(const QVector3D& origin, const QVector3D& direction, const QVector3D& lowCorner, const QVector3D& highCorner)
{
    float nearest = 0.0f;
    float farthest = std::numeric_limits<float>::max();
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-9f) {
            if (origin[axis] < lowCorner[axis] || origin[axis] > highCorner[axis]) {
                return std::nullopt;
            }
            continue;
        }
        float entry = (lowCorner[axis] - origin[axis]) / direction[axis];
        float exit = (highCorner[axis] - origin[axis]) / direction[axis];
        if (entry > exit) {
            std::swap(entry, exit);
        }
        nearest = qMax(nearest, entry);
        farthest = qMin(farthest, exit);
        if (nearest > farthest) {
            return std::nullopt;
        }
    }
    return nearest;
}

// Where a ray first meets an upright cylinder, as a distance along it
std::optional<float> rayHitsCylinder(const QVector3D& origin, const QVector3D& direction, const QVector3D& center, const float radius, const float halfHeight)
{
    const float low = center.z() - halfHeight;
    const float high = center.z() + halfHeight;
    const auto withinHeight = [&](const float distance) {
        const float z = origin.z() + direction.z() * distance;
        return distance >= 0.0f && z >= low && z <= high;
    };
    const auto withinRadius = [&](const float distance) {
        const QVector3D point = origin + direction * distance - center;
        return distance >= 0.0f && point.x() * point.x() + point.y() * point.y() <= radius * radius;
    };
    std::optional<float> nearest;
    const auto consider = [&nearest](const float distance) {
        if (!nearest || distance < *nearest) {
            nearest = distance;
        }
    };
    if (std::abs(direction.z()) > 1e-9f) {
        for (const float capZ : {low, high}) {
            const float distance = (capZ - origin.z()) / direction.z();
            if (withinRadius(distance)) {
                consider(distance);
            }
        }
    }
    // The side: where the ray's path across the map comes within radius of the axis
    const float dx = direction.x();
    const float dy = direction.y();
    const float ox = origin.x() - center.x();
    const float oy = origin.y() - center.y();
    const float a = dx * dx + dy * dy;
    if (a > 1e-12f) {
        const float b = 2.0f * (ox * dx + oy * dy);
        const float c = ox * ox + oy * oy - radius * radius;
        const float discriminant = b * b - 4.0f * a * c;
        if (discriminant >= 0.0f) {
            const float root = std::sqrt(discriminant);
            for (const float distance : {(-b - root) / (2.0f * a), (-b + root) / (2.0f * a)}) {
                if (withinHeight(distance)) {
                    consider(distance);
                }
            }
        }
    }
    if (!nearest && withinRadius(0.0f) && withinHeight(0.0f)) {
        nearest = 0.0f;
    }
    return nearest;
}

// A room seen nearly edge on is a sliver, so one whose center is this close to the pointer counts as hit
constexpr qreal scmPickSlopPixels = 6.0;
} // namespace

const QHash<int, DioramaLayout::Piece>& ModernGLWidget::dioramaPieces(const TArea& area)
{
    DioramaPiecesCache& cache = mDioramaPiecesCache;
    const MapStyle& style = mapStyle();
    if (cache.valid && cache.mapRevision == mpMap->revision() && cache.areaId == mAID && cache.centerZ == mMapCenterZ && cache.levelsAbove == mShowTopLevels && cache.levelsBelow == mShowBottomLevels
        && cache.styleId == style.id) {
        return cache.pieces;
    }
    QList<DioramaLayout::Place> places;
    QHash<int, EnvironmentKit::Kit> kits;
    for (const int roomId : area.getAreaRooms()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (!pR || pR->isHidden() || !levelShown(pR->z())) {
            continue;
        }
        auto kit = kits.constFind(pR->environment);
        if (kit == kits.cend()) {
            kit = kits.insert(pR->environment, EnvironmentKit::forEnvironment(*mpMap, *mpHost, pR->environment).first);
        }
        places.append({roomId, pR->x(), pR->y(), pR->z(), *kit});
    }
    cache.pieces = DioramaLayout::layout(places, mMapCenterZ, 2.0f / scale, 2.0f / scale / zFlattening);
    cache.valid = true;
    cache.mapRevision = mpMap->revision();
    cache.areaId = mAID;
    cache.centerZ = mMapCenterZ;
    cache.levelsAbove = mShowTopLevels;
    cache.levelsBelow = mShowBottomLevels;
    cache.styleId = style.id;
    ++mDioramaLayouts;
    return cache.pieces;
}

const ExitScene::Scene& ModernGLWidget::exitScene(const ExitScene::Options& options)
{
    ExitSceneCache& cache = mExitSceneCache;
    if (!cache.valid || cache.mapRevision != mpMap->revision() || !(cache.options == options)) {
        cache.scene = ExitScene::build(*mpMap, *mpHost, options);
        cache.valid = true;
        cache.mapRevision = mpMap->revision();
        cache.options = options;
        ++mExitSceneBuilds;
    }
    return cache.scene;
}

QHash<int, float> ModernGLWidget::pieceOpacities(const TArea& area, const QHash<int, DioramaLayout::Piece>& pieces, const int playerRoomId)
{
    const float roomSize = 2.0f / scale;
    const float roomHeight = roomSize / zFlattening;
    // The map is shrunk and turned on its way to the camera, so distances are taken from where it puts each point
    const QMatrix4x4 toEye = mCameraController.getViewMatrix() * mCameraController.getModelMatrix();
    struct Box
    {
        QRectF onScreen;
        float distance = 0.0f;
        std::pair<int, int> cell;
    };
    // None where a corner is behind the camera
    const auto box = [this, &toEye](const float x, const float y, const float half, const float bottom, const float top) -> std::optional<Box> {
        qreal left = std::numeric_limits<qreal>::max();
        qreal right = std::numeric_limits<qreal>::lowest();
        qreal upper = std::numeric_limits<qreal>::max();
        qreal lower = std::numeric_limits<qreal>::lowest();
        for (const float dx : {-half, half}) {
            for (const float dy : {-half, half}) {
                for (const float z : {bottom, top}) {
                    const std::optional<QPointF> pixel = mCameraController.pixelForPoint(QVector3D(x + dx, y + dy, z));
                    if (!pixel) {
                        return std::nullopt;
                    }
                    left = qMin(left, pixel->x());
                    right = qMax(right, pixel->x());
                    upper = qMin(upper, pixel->y());
                    lower = qMax(lower, pixel->y());
                }
            }
        }
        return Box{QRectF(QPointF(left, upper), QPointF(right, lower)), toEye.map(QVector3D(x, y, (bottom + top) / 2.0f)).length(), {}};
    };

    QList<Box> targets;
    for (const int roomId : area.getAreaRooms()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (!pR || pR->isHidden() || (roomId != playerRoomId && !pR->highlight)) {
            continue;
        }
        const auto piece = pieces.constFind(roomId);
        // An upper storey of a building that rises from the viewed level is on it too, and its highlight on the board
        const bool storey = piece != pieces.cend() && piece->storeys > 1 && piece->storey > 0;
        if ((storey ? pR->z() - piece->storey : pR->z()) != mMapCenterZ) {
            continue;
        }
        const float ground =
                storey ? static_cast<float>(mMapCenterZ) - DioramaLayout::groundBelowLevel(roomHeight) : (piece != pieces.cend() ? piece->bottom : static_cast<float>(pR->z()) - roomHeight / 2.0f);
        const float roof = piece != pieces.cend() ? piece->top : static_cast<float>(pR->z()) + roomHeight / 2.0f;
        // A highlight lies on the ground round the room, and the player's token stands on its top
        const float bottom = pR->highlight ? ground : roof;
        const float top = roomId == playerRoomId ? roof + roomSize : roof;
        if (std::optional<Box> target = box(static_cast<float>(pR->x()), static_cast<float>(pR->y()), 0.5f, bottom, top)) {
            target->cell = {pR->x(), pR->y()};
            targets.append(*target);
        }
    }

    // A building is seen through whole, all its storeys, where any of them hides a room
    QSet<std::pair<int, int>> hidingCells;
    QHash<int, std::pair<int, int>> tallPieces;
    for (auto it = pieces.cbegin(); it != pieces.cend(); ++it) {
        const DioramaLayout::Piece& piece = it.value();
        if (piece.kit == EnvironmentKit::Kit::Water || piece.kit == EnvironmentKit::Kit::Road) {
            continue;
        }
        const TRoom* pR = mpMap->mpRoomDB->getRoom(it.key());
        if (!pR || (piece.storeys == 1 && (pR->z() != mMapCenterZ || piece.kit == EnvironmentKit::Kit::Plain))) {
            continue;
        }
        const std::pair<int, int> cell{pR->x(), pR->y()};
        tallPieces.insert(it.key(), cell);
        if (targets.isEmpty() || hidingCells.contains(cell)) {
            continue;
        }
        const std::optional<Box> standing = box(static_cast<float>(pR->x()), static_cast<float>(pR->y()), piece.halfWidth * scmEaves, piece.bottom, piece.peak);
        // Never to show a room its own building hides, as its roof stands over it
        if (standing && std::any_of(targets.cbegin(), targets.cend(), [&standing, &cell](const Box& target) {
                return target.cell != cell && DioramaLayout::hides(standing->onScreen, standing->distance, target.onScreen, target.distance);
            })) {
            hidingCells.insert(cell);
        }
    }

    // No more than a frame's worth, so that the first frame after the view was left still starts each fade
    const qint64 elapsed = mPieceFadeClock.isValid() ? qMin(mPieceFadeClock.restart(), qint64{33}) : 0;
    if (!mPieceFadeClock.isValid()) {
        mPieceFadeClock.start();
    }
    const bool snap = mPieceFadeArea != mAID;
    mPieceFadeArea = mAID;
    QHash<int, float> opacities;
    bool settled = true;
    for (auto it = tallPieces.cbegin(); it != tallPieces.cend(); ++it) {
        const float target = hidingCells.contains(it.value()) ? scmSeenThroughOpacity : 1.0f;
        const float previous = mPieceOpacity.value(it.key(), 1.0f);
        const float opacity = snap ? target : GeometryManager::steppedOpacity(previous, target, elapsed, mPieceFadeMilliseconds);
        settled = settled && opacity == target;
        if (opacity < 1.0f) {
            opacities.insert(it.key(), opacity);
        }
    }
    mPieceOpacity = opacities;
    if (!settled && !mNameFadeTimer->isActive()) {
        mNameFadeTimer->start();
    }
    return opacities;
}

int ModernGLWidget::roomAt(const QPoint& position, const bool orNear, const std::optional<int> onLevel)
{
    if (!mpMap || !mpMap->mpRoomDB) {
        return 0;
    }
    const TArea* pArea = mpMap->mpRoomDB->getArea(mAID);
    if (!pArea) {
        return 0;
    }

    updateMatrices();
    // Zoomed out this far, a click picks an area instead, see areaAt()
    if (zoomWeights().areasPicked()) {
        return 0;
    }
    const auto [origin, direction] = mCameraController.rayThroughPixel(QPointF(position));
    const QVector3D halfSize(1.0f / scale, 1.0f / scale, 1.0f / scale / zFlattening);
    const bool round = mpHost && mapStyle().roundRooms(mpHost->mBubbleMode);
    // The terminal style leaves a hovered room's character in its cell
    const bool raisesHovered = mapStyle().glyphs != MapStyle::Glyphs::Terminal;
    const QHash<int, DioramaLayout::Piece> pieces = mpHost && mapStyle().environmentKits ? dioramaPieces(*pArea) : QHash<int, DioramaLayout::Piece>();
    int hitRoom = 0;
    float hitDistance = std::numeric_limits<float>::max();
    int nearRoom = 0;
    qreal nearPixels = scmPickSlopPixels;
    for (const int roomId : pArea->getAreaRooms()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (!pR || pR->isHidden() || !levelShown(pR->z())) {
            continue;
        }
        // As renderRooms() builds it: a diorama's piece on the viewed level, or a storey of a building rising from it,
        // which belongs to the viewed level as its foot does
        const DioramaLayout::Piece* piece = nullptr;
        if (const auto found = pieces.constFind(roomId); found != pieces.cend()) {
            if (found->storeys > 1 || (pR->z() == mMapCenterZ && found->kit != EnvironmentKit::Kit::Plain)) {
                piece = &*found;
            }
        }
        const bool storey = piece && piece->storeys > 1;
        if (onLevel && pR->z() != *onLevel && !(storey && *onLevel == mMapCenterZ)) {
            continue;
        }
        // The room hovered over is drawn raised by its height. It is hit where it rests too, or the pointer on
        // its near side, which the raised room leaves bare, would drop and raise it again on every frame
        const float lift = roomId == mHoveredRoomId && raisesHovered && !storey ? 2.0f * halfSize.z() : 0.0f;
        const QVector3D center(static_cast<float>(pR->x()), static_cast<float>(pR->y()), static_cast<float>(pR->z()) + lift);
        QVector3D bottom = center - halfSize - QVector3D(0.0f, 0.0f, lift);
        QVector3D top = center + halfSize;
        if (piece) {
            const QVector3D half(piece->halfWidth, piece->halfWidth, 0.0f);
            bottom = QVector3D(center.x(), center.y(), piece->bottom) - half;
            top = QVector3D(center.x(), center.y(), lift + piece->peak) + half;
        }
        const std::optional<float> distance =
                round && !piece ? rayHitsCylinder(origin, direction, (bottom + top) / 2.0f, halfSize.x(), (top.z() - bottom.z()) / 2.0f) : rayHitsBox(origin, direction, bottom, top);
        if (distance) {
            if (*distance < hitDistance) {
                hitDistance = *distance;
                hitRoom = roomId;
            }
        } else if (orNear && !hitRoom) {
            if (const std::optional<QPointF> pixel = mCameraController.pixelForPoint(center)) {
                const qreal pixels = QLineF(*pixel, QPointF(position)).length();
                if (pixels < nearPixels) {
                    nearPixels = pixels;
                    nearRoom = roomId;
                }
            }
        }
    }
    return hitRoom ? hitRoom : nearRoom;
}

int ModernGLWidget::areaExitAt(const QPoint& position)
{
    if (!mpMap || !mpMap->mpRoomDB || !mpHost || !mpMap->mpRoomDB->getArea(mAID)) {
        return 0;
    }
    updateMatrices();
    if (zoomWeights().areasPicked()) {
        return 0;
    }
    const QPointF pointer(position);
    int nearestExit = 0;
    qreal nearestPixels = std::numeric_limits<qreal>::max();
    ExitScene::Options options = exitSceneOptions();
    options.areaExitsOnly = true;
    // Only the viewed level's, as only those are offered on the 2D map
    options.levelsAbove = 0;
    options.levelsBelow = 0;
    // Where the arrow is drawn
    const QVector3D sink(0.0f, 0.0f, exitSink(options));
    for (const ExitScene::AreaExit& areaExit : ExitScene::build(*mpMap, *mpHost, options).areaExits) {
        const std::optional<QPointF> from = mCameraController.pixelForPoint(areaExit.from - sink);
        const std::optional<QPointF> to = mCameraController.pixelForPoint(areaExit.to - sink);
        if (!from || !to) {
            continue;
        }
        // A third of a room spacing either side of the arrow, from its room's center to its tip, but never less
        // than the slop for a room. The 2D map takes a square of that size around one point a room out
        const qreal reach = qMax(scmPickSlopPixels, 1.0 / (3.0 * mCameraController.worldUnitsPerPixel(areaExit.to - sink)));
        const QPointF along = *to - *from;
        const qreal lengthSquared = QPointF::dotProduct(along, along);
        const qreal t = lengthSquared > 0.0 ? std::clamp(QPointF::dotProduct(pointer - *from, along) / lengthSquared, 0.0, 1.0) : 0.0;
        const qreal pixels = QLineF(pointer, *from + along * t).length();
        if (pixels <= reach && pixels < nearestPixels) {
            nearestPixels = pixels;
            nearestExit = areaExit.destinationId;
        }
    }
    return nearestExit;
}

int ModernGLWidget::roomPickedAt(const QPoint& position, const bool orNear, const bool areaExits, const bool neighbours)
{
    if (const int viewedRoom = roomAt(position, false, mMapCenterZ)) {
        return viewedRoom;
    }
    if (areaExits) {
        // A room on another level, and a room only near the pointer, lose to the arrow
        if (const int exitDestination = areaExitAt(position)) {
            return exitDestination;
        }
    }
    if (neighbours) {
        if (const int stitchedRoom = stitchedRoomAt(position)) {
            return stitchedRoom;
        }
    }
    return roomAt(position, orNear);
}

float ModernGLWidget::roomPixels() const
{
    const float unitsPerPixel = mCameraController.worldUnitsPerPixel(mCameraController.getTarget());
    return unitsPerPixel > 0.0f ? 1.0f / unitsPerPixel : std::numeric_limits<float>::max();
}

float ModernGLWidget::shownRadius() const
{
    const TArea* pArea = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getArea(mAID) : nullptr;
    if (!pArea || pArea->getAreaRooms().isEmpty()) {
        return 0.0f;
    }
    const auto radius = static_cast<float>(TAreaGraph::radiusOf(*pArea));
    if (mZoomHandover) {
        return MapAtlas::handoverRadius(mZoomHandover->fromRadius, radius, mZoomHandover->atDistance / mCameraController.getScale(), mZoomHandover->span);
    }
    if (!mFlight || mFlight->fromRadius <= 0.0f) {
        return radius;
    }
    // Evenly in scale through the flight, so the areas' sizes do not swap at once as it sets off
    const auto progress = static_cast<float>(QEasingCurve(QEasingCurve::InOutCubic).valueForProgress(mFlight->progress));
    return mFlight->fromRadius * std::pow(radius / mFlight->fromRadius, progress);
}

MapAtlas::Weights ModernGLWidget::zoomWeights()
{
    static_assert(MapAtlas::scmRoomsAloneDistance >= CameraController::scmMaxDistance);
    const float pixels = roomPixels();
    const float distance = mCameraController.getScale();
    const float radius = shownRadius();
    const int shorterSide = std::min(width(), height());
    const float share = radius > 0.0f && shorterSide > 0 ? 2.0f * radius * pixels / static_cast<float>(shorterSide) : std::numeric_limits<float>::infinity();
    const MapAtlas::Weights furthest = mFlight ? mFlight->fromWeights : MapAtlas::Weights{1.0f, 1.0f};
    // Not made until first needed, as laying out the area graph can store its positions in the map
    if (std::min(MapAtlas::footprintFor(pixels, distance, share), furthest.footprint) <= 0.0f) {
        return {};
    }
    refreshAtlas();
    if (mAtlas.areas().isEmpty()) {
        return {};
    }
    const MapAtlas::Weights weights = MapAtlas::weightsFor(pixels, pixels * mAtlas.typicalRadius(), distance, mAtlas.area(mAID) ? share : std::numeric_limits<float>::infinity());
    return {std::min(weights.footprint, furthest.footprint), std::min(weights.world, furthest.world)};
}

float ModernGLWidget::roomsAloneDistance(const int areaId) const
{
    const TArea* pArea = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getArea(areaId) : nullptr;
    if (!pArea || pArea->getAreaRooms().isEmpty() || width() <= 0 || height() <= 0) {
        return CameraController::scmMaxDistance;
    }
    const float aspectRatio = static_cast<float>(width()) / static_cast<float>(height());
    const float across = MapAtlas::roomsAloneAcross(static_cast<float>(TAreaGraph::radiusOf(*pArea)), static_cast<float>(std::min(width(), height())));
    // A hair inside, so that rounding never leaves a trace of the footprints over the rooms
    return CameraController::distanceToShow(across * 0.99f, aspectRatio);
}

void ModernGLWidget::refreshAtlas()
{
    TAreaGraph* pGraph = mpMap && mpMap->mpRoomDB && mpHost ? mpMap->areaGraph() : nullptr;
    if (!pGraph) {
        mAtlas.clear();
        mAtlasInputs.reset();
        return;
    }
    pGraph->refresh();
    AtlasInputs inputs;
    inputs.mapRevision = mpMap->mapRevision();
    inputs.appearanceRevision = mpMap->appearanceRevision();
    inputs.exitsRevision = mpMap->mpRoomDB->exitsRevision();
    inputs.mapGeneration = mpMap->mpRoomDB->mapGeneration();
    for (const TArea* pArea : mpMap->mpRoomDB->getAreaMap()) {
        inputs.roomsVersions = inputs.roomsVersions * 31 + pArea->getRoomsVersion();
    }
    inputs.layout = mpMap->mUserData.value(TAreaGraph::cLayoutUserDataKey);
    inputs.foreground = mpHost->mFgColor_2;
    inputs.hostColors = mapperHostColors(*mpHost);
    inputs.envColors = mpMap->mEnvColors;
    inputs.customEnvColors = mpMap->mCustomEnvColors;
    if (mAtlasInputs == inputs) {
        return;
    }
    mAtlasInputs = inputs;
    mAtlas.build(
            *mpMap,
            [this](const int environment) {
                return RoomAppearance::environmentColor(*mpMap, *mpHost, environment);
            },
            mpHost->mFgColor_2);
}

float ModernGLWidget::atlasLevel() const
{
    // At the rooms' bottoms, as the grid is; a flight shows its destination level at once, but the camera climbs to it
    const float level = mFlight ? mCurrentAnimationZ : static_cast<float>(mMapCenterZ);
    return level - 1.0f / scale / zFlattening;
}

QMatrix4x4 ModernGLWidget::atlasModelMatrix() const
{
    const MapAtlas::Area* pShown = mAtlas.area(mAID);
    const QPointF offset = pShown ? pShown->offset : QPointF();
    QMatrix4x4 model;
    model.translate(static_cast<float>(-offset.x()), static_cast<float>(-offset.y()), atlasLevel());
    return model;
}

void ModernGLWidget::queueAtlas(const MapAtlas::Weights& weights)
{
    const QMatrix4x4 model = atlasModelMatrix();
    const auto queueLayer = [&](const QVector<float>& vertices, const QVector<float>& colors, const float opacity) {
        if (opacity <= 0.0f || vertices.isEmpty()) {
            return;
        }
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::BLEND_BY_OPACITY, opacity));
        mRenderCommandQueue.addCommand(
                std::make_unique<RenderTrianglesCommand>(vertices, colors, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), model, RenderCommand::Shading::Unlit));
    };
    // Kept on the GPU only while drawn
    const auto queueRetainedLayer = [&](const std::shared_ptr<RetainedTriangles>& retained, const QVector<float>& vertices, const QVector<float>& colors, const float opacity) {
        if (opacity <= 0.0f || vertices.isEmpty()) {
            retained->release();
            return;
        }
        retained->setTriangles(vertices, colors);
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::BLEND_BY_OPACITY, opacity));
        mRenderCommandQueue.addCommand(
                std::make_unique<RenderTrianglesCommand>(retained, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), model, RenderCommand::Shading::Unlit));
    };
    // Flat on one plane, each layer over the last and over the rooms it fades in on
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_TEST));
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
    const float footprintOpacity = weights.footprint * (1.0f - weights.world);
    queueRetainedLayer(mAtlasFootprints, mAtlas.footprintVertices(), mAtlas.footprintColors(), footprintOpacity);
    const float unitsPerPixel = mCameraController.worldUnitsPerPixel(mCameraController.getTarget());
    if (!mRoute.rooms().isEmpty() && footprintOpacity > 0.0f) {
        QVector<float> routeVertices;
        QVector<float> routeColors;
        appendRouteOnFootprints(unitsPerPixel, routeVertices, routeColors);
        queueLayer(routeVertices, routeColors, footprintOpacity);
    }
    const float worldOpacity = weights.footprint * weights.world;
    queueRetainedLayer(mAtlasWorld, mAtlas.worldVertices(), mAtlas.worldColors(), worldOpacity);
    QVector<float> ringVertices;
    QVector<float> ringColors;
    mAtlas.appendRing(mAID, ExitAppearance::contrastColor(mpHost->mBgColor_2), ringVertices, ringColors);
    queueLayer(ringVertices, ringColors, worldOpacity);
    if (!mRoute.rooms().isEmpty() && worldOpacity > 0.0f) {
        QVector<float> routeVertices;
        QVector<float> routeColors;
        appendRouteOnWorld(unitsPerPixel, routeVertices, routeColors);
        queueLayer(routeVertices, routeColors, worldOpacity);
    }
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::BLEND_BY_SOURCE_ALPHA));
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_TEST));
}

QList<ModernGLWidget::AtlasLabel> ModernGLWidget::atlasLabels(const MapAtlas::Weights& weights)
{
    QList<AtlasLabel> labels;
    if (weights.footprint <= 0.0f) {
        mAtlasLabelBounds = {};
        return labels;
    }
    QList<const MapAtlas::Area*> areas;
    for (const MapAtlas::Area& area : mAtlas.areas()) {
        areas.append(&area);
    }
    // The area shown first, then those on the route, then the larger ones, which keep their names where the names would overlap
    const QHash<int, int>& routeSteps = mRoute.stepsByArea();
    std::stable_sort(areas.begin(), areas.end(), [this, &routeSteps](const MapAtlas::Area* a, const MapAtlas::Area* b) {
        if ((a->id == mAID) != (b->id == mAID)) {
            return a->id == mAID;
        }
        if (routeSteps.contains(a->id) != routeSteps.contains(b->id)) {
            return routeSteps.contains(a->id);
        }
        return a->roomCount > b->roomCount;
    });
    const MapAtlas::Area* pShown = mAtlas.area(mAID);
    const QPointF shownOffset = pShown ? pShown->offset : QPointF();
    const float level = atlasLevel();
    if (font() != mAtlasLabelFont) {
        mAtlasLabelFont = font();
        mAtlasLabelBounds = {};
        mAtlasLabelSheet = {};
    }
    QFont boldFont = font();
    boldFont.setBold(true);
    const std::array<QFontMetricsF, 2> metrics{QFontMetricsF(font()), QFontMetricsF(boldFont)};
    // Only the names measured this time are kept, so that one whose route steps changed does not linger
    std::array<QHash<QString, QRectF>, 2> bounds;
    const QRectF view(0.0, 0.0, width(), height());
    QList<AtlasLabel> candidates;
    QList<QRectF> rects;
    for (const MapAtlas::Area* pArea : std::as_const(areas)) {
        const QPointF middle = pArea->center - shownOffset;
        const std::optional<QPointF> pixel = mCameraController.pixelForPoint(QVector3D(static_cast<float>(middle.x()), static_cast<float>(middle.y()), level));
        if (!pixel) {
            continue;
        }
        AtlasLabel label;
        label.shownArea = pArea->id == mAID;
        //: Name shown on the 3D map's world view for an area that has no name, %1 is the area's number
        label.text = pArea->name.isEmpty() ? tr("Area %1").arg(pArea->id) : pArea->name;
        if (const auto steps = routeSteps.constFind(pArea->id); steps != routeSteps.cend()) {
            //: Name of an area on the 3D map's world view that the planned route passes through, %1 is the area's name and %n how many steps the route takes in it
            label.text = tr("%1 (%n step(s))", nullptr, *steps).arg(label.text);
        }
        const int style = label.shownArea ? 1 : 0;
        auto measured = bounds[style].constFind(label.text);
        if (measured == bounds[style].cend()) {
            const auto known = mAtlasLabelBounds[style].constFind(label.text);
            measured = bounds[style].insert(label.text, known != mAtlasLabelBounds[style].cend() ? *known : metrics[style].boundingRect(label.text));
        }
        label.rect = *measured;
        label.rect.moveCenter(*pixel);
        if (!view.intersects(label.rect)) {
            continue;
        }
        candidates.append(label);
        rects.append(label.rect);
    }
    mAtlasLabelBounds = std::move(bounds);
    for (const qsizetype index : GeometryManager::declutteredRects(rects, 0.0)) {
        labels.append(candidates.at(index));
    }
    return labels;
}

namespace {
// A halo of the background around each name keeps it readable over the areas' colors and the links
constexpr qreal scmLabelHaloWidth = 3.0;
// How far the halo reaches past a name's outline, with its antialiasing
constexpr qreal scmLabelHaloReach = scmLabelHaloWidth / 2.0 + 0.5;
} // namespace

void ModernGLWidget::paintAtlasLabelSheet(const QList<AtlasLabel>& labels, const qreal pixelRatio)
{
    // A pixel between names, so that filtering at the edge of one never picks up the next
    constexpr int spacing = 1;
    QFont boldFont = font();
    boldFont.setBold(true);
    const std::array<QFont, 2> fonts{font(), boldFont};
    std::array<QHash<QString, QRect>, 2> places;
    QList<const AtlasLabel*> names;
    // Centered on the name's bounds, as it is placed; empty for a name copied from the old sheet
    QList<QPainterPath> outlines;
    int widest = 0;
    int total = 0;
    for (const AtlasLabel& label : labels) {
        const int style = label.shownArea ? 1 : 0;
        if (places[style].contains(label.text)) {
            continue;
        }
        QRect slot;
        QPainterPath outline;
        if (const auto drawn = mAtlasLabelSheet.places[style].constFind(label.text); drawn != mAtlasLabelSheet.places[style].cend()) {
            slot.setSize(drawn->size());
        } else {
            const QRectF bounds = mAtlasLabelBounds[style].value(label.text);
            outline.addText(-bounds.center(), fonts[style], label.text);
            // Bounds from CoreText and DirectWrite go by advances and ascent, so glyphs can reach past them
            const QRectF reach = outline.boundingRect();
            const qreal halfWidth = std::max({bounds.width() / 2.0, -reach.left(), reach.right()}) + scmLabelHaloReach;
            const qreal halfHeight = std::max({bounds.height() / 2.0, -reach.top(), reach.bottom()}) + scmLabelHaloReach;
            slot.setSize(QSize(qCeil(2.0 * halfWidth * pixelRatio), qCeil(2.0 * halfHeight * pixelRatio)));
        }
        places[style].insert(label.text, slot);
        names.append(&label);
        outlines.append(outline);
        widest = std::max(widest, slot.width());
        total += slot.width() + spacing;
    }
    const int sheetWidth = std::max(widest, std::min(total, 1024));
    QPoint at;
    int rowHeight = 0;
    for (const AtlasLabel* pLabel : std::as_const(names)) {
        QRect& slot = places[pLabel->shownArea ? 1 : 0][pLabel->text];
        if (at.x() + slot.width() > sheetWidth) {
            at = QPoint(0, at.y() + rowHeight + spacing);
            rowHeight = 0;
        }
        slot.moveTopLeft(at);
        at.rx() += slot.width() + spacing;
        rowHeight = std::max(rowHeight, slot.height());
    }

    QImage sheet(sheetWidth, at.y() + rowHeight, QImage::Format_ARGB32_Premultiplied);
    if (sheet.isNull()) {
        mAtlasLabelSheet = {};
        return;
    }
    sheet.fill(Qt::transparent);
    const QColor background = mpHost->mBgColor_2;
    const QPen halo(background, scmLabelHaloWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    const QColor fill = ExitAppearance::contrastColor(background);
    QPainter painter(&sheet);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    for (qsizetype index = 0; index < names.size(); ++index) {
        const AtlasLabel* pLabel = names.at(index);
        const int style = pLabel->shownArea ? 1 : 0;
        const QRect slot = places[style].value(pLabel->text);
        if (const auto drawn = mAtlasLabelSheet.places[style].constFind(pLabel->text); drawn != mAtlasLabelSheet.places[style].cend()) {
            painter.drawImage(slot.topLeft(), mAtlasLabelSheet.image, *drawn);
            continue;
        }
        painter.save();
        painter.translate(QRectF(slot).center());
        painter.scale(pixelRatio, pixelRatio);
        painter.strokePath(outlines.at(index), halo);
        painter.fillPath(outlines.at(index), fill);
        painter.restore();
    }
    painter.end();
    // A QImage keeps the raster engine that painted it until destroyed; copy() sheds it
    mAtlasLabelSheet = {sheet.copy(), std::move(places)};
}

void ModernGLWidget::paintAtlasLabels(QPainter& painter)
{
    const QList<AtlasLabel> labels = atlasLabels(mZoomWeights);
    const qreal pixelRatio = painter.device() ? painter.device()->devicePixelRatio() : devicePixelRatioF();
    if (mpHost->mBgColor_2 != mAtlasLabelBackground || pixelRatio != mAtlasLabelPixelRatio) {
        mAtlasLabelBackground = mpHost->mBgColor_2;
        mAtlasLabelPixelRatio = pixelRatio;
        mAtlasLabelSheet = {};
    }
    if (labels.isEmpty()) {
        mAtlasLabelSheet = {};
        return;
    }
    // Redrawn for a missing name, or once names gone from view are over half of it
    const bool lacking = std::any_of(labels.cbegin(), labels.cend(), [this](const AtlasLabel& label) {
        return !mAtlasLabelSheet.places[label.shownArea ? 1 : 0].contains(label.text);
    });
    if (lacking || mAtlasLabelSheet.places[0].size() + mAtlasLabelSheet.places[1].size() > 2 * labels.size()) {
        paintAtlasLabelSheet(labels, pixelRatio);
        if (mAtlasLabelSheet.image.isNull()) {
            return;
        }
    }
    painter.save();
    painter.setOpacity(mZoomWeights.footprint);
    for (const AtlasLabel& label : labels) {
        const QRect slot = mAtlasLabelSheet.places[label.shownArea ? 1 : 0].value(label.text);
        // On whole device pixels, as the name was drawn into the sheet
        const QPointF topLeft = label.rect.center() * pixelRatio - QPointF(slot.width(), slot.height()) / 2.0;
        const QRectF target(QPointF(std::round(topLeft.x()), std::round(topLeft.y())) / pixelRatio, QSizeF(slot.size()) / pixelRatio);
        painter.drawImage(target, mAtlasLabelSheet.image, slot);
    }
    painter.restore();
}

int ModernGLWidget::areaAt(const QPoint& position)
{
    return areaAt(position, static_cast<float>(scmPickSlopPixels));
}

int ModernGLWidget::areaAt(const QPoint& position, const float slopPixels)
{
    if (!mpMap || !mpMap->mpRoomDB) {
        return 0;
    }
    updateMatrices();
    const MapAtlas::Weights weights = zoomWeights();
    if (!weights.areasPicked()) {
        return 0;
    }
    const auto [origin, direction] = mCameraController.rayThroughPixel(QPointF(position));
    if (std::abs(direction.z()) < 1e-6f) {
        return 0;
    }
    const float along = (atlasLevel() - origin.z()) / direction.z();
    if (along <= 0.0f) {
        return 0;
    }
    const QVector3D point = origin + direction * along;
    const MapAtlas::Area* pShown = mAtlas.area(mAID);
    const QPointF inWorld = QPointF(point.x(), point.y()) + (pShown ? pShown->offset : QPointF());
    const float slop = slopPixels * mCameraController.worldUnitsPerPixel(point);
    return mAtlas.areaAt(inWorld, weights.nodesPicked(), slop);
}

void ModernGLWidget::flyToArea(const int areaId, const int landingRoomId)
{
    if (!mpMap || !mpMap->mpRoomDB) {
        return;
    }
    refreshAtlas();
    const MapAtlas::Area* pTo = mAtlas.area(areaId);
    const TRoom* pLanding = landingRoomId ? mpMap->mpRoomDB->getRoom(landingRoomId) : nullptr;
    if (pLanding && pLanding->getArea() != areaId) {
        pLanding = nullptr;
    }
    if (!pTo && !pLanding) {
        return;
    }
    const MapAtlas::Area* pFrom = mAtlas.area(mAID);
    const QVector3D target = mCameraController.getTarget();
    Flight flight;
    flight.fromDistance = mCameraController.getScale();
    if (pTo) {
        // The flight is in the new area's coordinates from the start, where the old area's rooms lie by this much
        const QPointF shift = (pFrom ? pFrom->offset : QPointF()) - pTo->offset;
        flight.from = QVector3D(target.x() + static_cast<float>(shift.x()), target.y() + static_cast<float>(shift.y()), target.z());
        flight.to = QVector3D(static_cast<float>(pTo->landing.x()), static_cast<float>(pTo->landing.y()), static_cast<float>(pTo->landingLevel));
        flight.toDistance = arrivalDistance(areaId);
    }
    if (pLanding) {
        flight.to = QVector3D(static_cast<float>(pLanding->x()), static_cast<float>(pLanding->y()), static_cast<float>(pLanding->z()));
        flight.toDistance = flight.fromDistance;
        if (!pTo) {
            flight.from = flight.to;
        }
        // Through an exit shown on this area's edge, as though its room lay beside the room it leads to, so
        // the flight is a short glide across the exit rather than across the world
        if (mStitch.areaId() == mAID) {
            for (const MapStitch::Portal& portal : mStitch.portals()) {
                if (portal.toRoomId != landingRoomId) {
                    continue;
                }
                const QVector3D unit = TMap::scmUnitVectors.value(portal.direction);
                const auto spacing = static_cast<float>(mStitch.spacing());
                const QVector3D beside = portal.from + QVector3D(unit.x() * spacing, -unit.y() * spacing, unit.z());
                flight.from = target + (flight.to - beside);
                break;
            }
        }
        // Looking at rooms rather than the whole world, so worth coming back to
        saveCamera();
    }
    startFlight(areaId, flight);
}

void ModernGLWidget::startFlight(const int areaId, Flight flight)
{
    flight.fromRadius = shownRadius();
    flight.fromWeights = zoomWeights();
    // Down where the area's rooms show, however small it is
    flight.toDistance = std::min(flight.toDistance, roomsAloneDistance(areaId));
    stopSmoothTransition();
    if (areaId != mAID && mp2DMap) {
        mp2DMap->pruneRoomSelectionToArea(areaId);
    }
    mAID = areaId;
    mZoomHandover.reset();
    mMapCenterX = qRound(flight.to.x());
    mMapCenterY = qRound(flight.to.y());
    mMapCenterZ = qRound(flight.to.z());
    mViewCenterOffset = QPointF();
    mFramePending = false;
    mFrameWhenShown = false;
    holdView();
    mCurrentAnimationX = flight.from.x();
    mCurrentAnimationY = flight.from.y();
    mCurrentAnimationZ = flight.from.z();
    mCameraController.setTarget(flight.from.x(), flight.from.y(), flight.from.z());
    mFlight = flight;
    mCameraSmoothAnimating = true;
    mCameraAnimationTimer->start();
    emit areaFlownInto(areaId);
    update();
}

float ModernGLWidget::arrivalDistance(const int areaId) const
{
    const auto saved = mSavedCameras.constFind(areaId);
    if (saved != mSavedCameras.cend()) {
        return saved->distance;
    }
    const float aspectRatio = height() > 0 ? static_cast<float>(width()) / static_cast<float>(height()) : 1.0f;
    return CameraController::distanceToShow(static_cast<float>(mpMap->mpRoomDB->get2DMapZoom(areaId)), aspectRatio);
}

void ModernGLWidget::flyToPoint(const int areaId, const QVector3D& point, const float distance)
{
    refreshAtlas();
    const MapAtlas::Area* pFrom = mAtlas.area(mAID);
    const MapAtlas::Area* pTo = mAtlas.area(areaId);
    const QVector3D target = mCameraController.getTarget();
    Flight flight;
    flight.to = point;
    flight.fromDistance = mCameraController.getScale();
    flight.toDistance = std::min(flight.fromDistance, distance);
    if (areaId == mAID) {
        flight.from = target;
    } else if (pFrom && pTo) {
        // From the same place in the world, in the new area's coordinates, as flyToArea() starts
        const QPointF shift = pFrom->offset - pTo->offset;
        flight.from = QVector3D(target.x() + static_cast<float>(shift.x()), target.y() + static_cast<float>(shift.y()), target.z());
    } else {
        flight.from = point;
    }
    saveCamera();
    startFlight(areaId, flight);
}

void ModernGLWidget::openSearch()
{
    if (!mpSearchPanel) {
        mpSearchPanel = new MapSearchPanel(this);
        connect(mpSearchPanel, &MapSearchPanel::queryChanged, this, &ModernGLWidget::runSearch);
        connect(mpSearchPanel, &MapSearchPanel::resultChosen, this, &ModernGLWidget::chooseSearchResult);
        connect(mpSearchPanel, &MapSearchPanel::contextMenuRequested, this, &ModernGLWidget::showSearchResultMenu);
        connect(mpSearchPanel, &MapSearchPanel::closed, this, [this]() {
            setFocus(Qt::OtherFocusReason);
        });
        mpSearchPanel->setRoutable([this](const int row) {
            return row >= 0 && row < mSearchResults.size() && routableSearchResult(mSearchResults.at(row));
        });
    }
    // The map, or the area shown, may have changed since it was last open
    runSearch();
    mpSearchPanel->open();
}

void ModernGLWidget::runSearch()
{
    if (!mpSearchPanel || !mpMap) {
        return;
    }
    mSearch.refresh(*mpMap);
    qsizetype total = 0;
    mSearchResults = mSearch.find(mpSearchPanel->text(), mAID, mpSearchPanel->labelsIncluded(), MapSearch::scmMaxResults, &total);
    QList<MapSearchPanel::Row> rows;
    rows.reserve(mSearchResults.size());
    for (const MapSearch::Result& result : mSearchResults) {
        MapSearchPanel::Row row;
        row.kind = result.kind;
        row.title = result.name;
        row.spoken = searchResultLine(result);
        switch (result.kind) {
        case MapSearch::Kind::Area:
            if (const TArea* pArea = mpMap->mpRoomDB ? mpMap->mpRoomDB->getArea(result.id) : nullptr) {
                //: Second line of an area found by the search over the 3D map: how many rooms it has
                row.detail = tr("%n room(s)", nullptr, static_cast<int>(pArea->getAreaRooms().size()));
            }
            break;
        case MapSearch::Kind::Label:
            row.detail = areaName(result.areaId);
            break;
        case MapSearch::Kind::Room:
            if (result.name.isEmpty()) {
                //: First line of a room found by the search over the 3D map that has no name; %1 is its number
                row.title = tr("Room %1").arg(result.id);
                row.detail = areaName(result.areaId);
            } else {
                //: Second line of a room found by the search over the 3D map; %1 is the area it is in and %2 its number
                row.detail = tr("%1 · room %2").arg(areaName(result.areaId), QString::number(result.id));
            }
            if (const TRoom* pRoom = mpMap->mpRoomDB ? mpMap->mpRoomDB->getRoom(result.id) : nullptr; pRoom && mpHost) {
                row.chip = RoomAppearance::environmentColor(*mpMap, *mpHost, pRoom->environment);
            }
            break;
        }
        rows.append(row);
    }
    mpSearchPanel->setResults(rows, total);
    placeSearchPanel();
}

QString ModernGLWidget::searchResultLine(const MapSearch::Result& result) const
{
    switch (result.kind) {
    case MapSearch::Kind::Area:
        //: A place found by the search over the 3D map that is an area; %1 is its name
        return tr("%1 (area)").arg(result.name);
    case MapSearch::Kind::Label:
        //: A place found by the search over the 3D map that is a map label; %1 is its text and %2 the area it is in
        return tr("Label \"%1\" in %2").arg(result.name, areaName(result.areaId));
    case MapSearch::Kind::Room:
        break;
    }
    if (result.name.isEmpty()) {
        //: A room found by the search over the 3D map, by its number, that has no name; %1 is its number and %2 the area it is in
        return tr("Room %1 in %2").arg(QString::number(result.id), areaName(result.areaId));
    }
    //: A room found by the search over the 3D map; %1 is its name, %2 the area it is in and %3 its number
    return tr("%1 in %2 (room %3)").arg(result.name, areaName(result.areaId), QString::number(result.id));
}

void ModernGLWidget::placeSearchPanel()
{
    if (!mpSearchPanel) {
        return;
    }
    // From the view's edge to the card's, the panel's shadow lying in between
    constexpr int margin = 12 - MapSearchPanel::scmShadowMargin;
    const int panelWidth = std::max(0, std::min(mpSearchPanel->preferredWidth(), width() - 2 * margin));
    // Taller than its size hint when narrow, for the hint under the heading wraps onto more lines
    const int wantedHeight = mpSearchPanel->hasHeightForWidth() ? mpSearchPanel->heightForWidth(panelWidth) : mpSearchPanel->sizeHint().height();
    const int panelHeight = std::max(0, std::min(wantedHeight, height() * 2 / 3));
    mpSearchPanel->setGeometry(width() - margin - panelWidth, margin, panelWidth, panelHeight);
}

void ModernGLWidget::chooseSearchResult(const int row, const bool planRoute)
{
    if (row < 0 || row >= mSearchResults.size() || !mpMap) {
        return;
    }
    // A copy, as the list may be made again below
    const MapSearch::Result result = mSearchResults.at(row);
    if (!planRoute) {
        goToSearchResult(result);
    } else if (routableSearchResult(result)) {
        if (result.kind == MapSearch::Kind::Room) {
            planRouteToRoom(result.id);
        } else {
            planRouteToArea(result.id);
        }
    }
    // Places taken off the map since it was listed go from the list too
    if (mSearch.stale(*mpMap)) {
        runSearch();
    }
}

bool ModernGLWidget::routableSearchResult(const MapSearch::Result& result) const
{
    if (!mpMap || !mpMap->mpRoomDB) {
        return false;
    }
    // Not to where the player is, which would only drop the route planned already, as the view's own menu does
    const TRoom* pPlayerRoom = mpMap->mpRoomDB->getRoom(mpMap->mRoomIdHash.value(mpMap->mProfileName));
    switch (result.kind) {
    case MapSearch::Kind::Room:
        return mpMap->mpRoomDB->getRoom(result.id) && (!pPlayerRoom || pPlayerRoom->getId() != result.id);
    case MapSearch::Kind::Area:
        return mpMap->mpRoomDB->getArea(result.id) && (!pPlayerRoom || pPlayerRoom->getArea() != result.id);
    case MapSearch::Kind::Label:
        break;
    }
    return false;
}

void ModernGLWidget::showSearchResultMenu(const int row, const QPoint& globalPosition)
{
    if (row < 0 || row >= mSearchResults.size()) {
        return;
    }
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    //: Context menu item on a place found by the search over the 3D map: flies the view there
    connect(menu->addAction(tr("Go there")), &QAction::triggered, this, [this, row]() {
        chooseSearchResult(row, false);
    });
    if (routableSearchResult(mSearchResults.at(row))) {
        //: Context menu item on a room or area found by the search over the 3D map: shows the route from the player's room to it, at every zoom
        connect(menu->addAction(tr("Plan route here")), &QAction::triggered, this, [this, row]() {
            chooseSearchResult(row, true);
        });
    }
    menu->popup(globalPosition);
}

// Only with the keys the view's own, from Tab: after a click they go on to the command line, whose Ctrl+F searches
// the console, and a Key the profile binds to it runs instead wherever the keys are
bool ModernGLWidget::searchKeyed(const QKeyEvent* event) const
{
    return mKeysNavigate && event->matches(QKeySequence::Find) && !(mpHost && mpHost->getKeyUnit()->wouldMatch(static_cast<Qt::Key>(event->key()), event->modifiers()));
}

void ModernGLWidget::goToSearchResult(const MapSearch::Result& result)
{
    mSearchMarkedRoomId = 0;
    mSearchMarkTimer->stop();
    if (!mpMap || !mpMap->mpRoomDB) {
        return;
    }
    switch (result.kind) {
    case MapSearch::Kind::Area:
        if (mpMap->mpRoomDB->getArea(result.id)) {
            flyToArea(result.id);
        }
        return;
    case MapSearch::Kind::Room:
        if (const TRoom* pRoom = mpMap->mpRoomDB->getRoom(result.id); pRoom && !pRoom->isHidden()) {
            const int areaId = pRoom->getArea();
            flyToPoint(areaId, QVector3D(static_cast<float>(pRoom->x()), static_cast<float>(pRoom->y()), static_cast<float>(pRoom->z())), arrivalDistance(areaId));
            mSearchMarkedRoomId = result.id;
            mSearchMarkTime.start();
            mSearchMarkTimer->start();
        }
        return;
    case MapSearch::Kind::Label:
        if (const TArea* pArea = mpMap->mpRoomDB->getArea(result.areaId); pArea && pArea->mMapLabels.contains(result.id)) {
            const TMapLabel& label = pArea->mMapLabels[result.id];
            // pos is its top-left corner
            const QVector3D middle(static_cast<float>(label.pos.x() + std::abs(label.size.width()) / 2.0),
                                   static_cast<float>(label.pos.y() - std::abs(label.size.height()) / 2.0),
                                   static_cast<float>(GeometryManager::labelLevel(label.pos.z()).value_or(0)));
            flyToPoint(result.areaId, middle, arrivalDistance(result.areaId));
        }
        return;
    }
}

void ModernGLWidget::queueSearchMark()
{
    if (!mSearchMarkedRoomId || !mpMap || !mpMap->mpRoomDB || !mpHost) {
        return;
    }
    const TRoom* pRoom = mpMap->mpRoomDB->getRoom(mSearchMarkedRoomId);
    const qint64 elapsed = mSearchMarkTime.elapsed();
    if (!pRoom || pRoom->getArea() != mAID || pRoom->isHidden() || !levelShown(pRoom->z()) || elapsed >= scmSearchMarkMilliseconds) {
        return;
    }
    const float fade = std::min(1.0f, static_cast<float>(scmSearchMarkMilliseconds - elapsed) / static_cast<float>(scmSearchMarkFadeMilliseconds));
    const float roomSize = 2.0f / scale;
    const float roomHeight = roomSize / zFlattening;
    const float thickness = roomHeight / 3.0f;
    const float lineWidth = roomSize * 0.18f;
    const float haloWidth = roomSize * 0.12f;
    // A square around the room, breathing in and out so that it catches the eye
    const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(elapsed) / 1000.0f * 2.0f * std::numbers::pi_v<float> * 1.25f);
    const float reach = roomSize * (0.75f + 0.25f * pulse);
    const float lift = mSearchMarkedRoomId == mHoveredRoomId ? roomHeight : 0.0f;
    const QVector3D at(static_cast<float>(pRoom->x()), static_cast<float>(pRoom->y()), static_cast<float>(pRoom->z()) + lift + roomHeight / 2.0f + thickness / 2.0f);
    const QColor color = mpHost->mLightCyan_2;
    const QColor halo = routeHaloColor();
    const std::array<QVector3D, 4> corners{at + QVector3D(-reach, -reach, 0.0f), at + QVector3D(reach, -reach, 0.0f), at + QVector3D(reach, reach, 0.0f), at + QVector3D(-reach, reach, 0.0f)};
    QVector<CubeInstanceData> haloBars;
    QVector<CubeInstanceData> markBars;
    for (int side = 0; side < 4; ++side) {
        const QVector3D along = (corners[(side + 1) % 4] - corners[side]).normalized() * (lineWidth / 2.0f);
        const QVector3D from = corners[side] - along;
        const QVector3D to = corners[(side + 1) % 4] + along;
        haloBars.append(CubeInstanceData(GeometryManager::barTransform(from, to, lineWidth + haloWidth, thickness), halo.redF(), halo.greenF(), halo.blueF(), fade));
        markBars.append(CubeInstanceData(GeometryManager::barTransform(from, to, lineWidth, thickness), color.redF(), color.greenF(), color.blueF(), fade));
    }
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
    for (const QVector<CubeInstanceData>* bars : {&haloBars, &markBars}) {
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
                *bars, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
    }
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
}

void ModernGLWidget::stopFlight()
{
    if (!mFlight) {
        return;
    }
    closeInOnRooms();
    stopSmoothTransition();
    // Held where it got to rather than jumping on to where it was going
    mMapCenterX = qRound(mCurrentAnimationX);
    mMapCenterY = qRound(mCurrentAnimationY);
    mMapCenterZ = qRound(mCurrentAnimationZ);
}

void ModernGLWidget::closeInOnRooms()
{
    // Without the flight's hold on the zoom levels, a small area's rooms would give way to the world at once
    if (!mFlight || mFlight->fromWeights.footprint > 0.0f) {
        return;
    }
    const float distance = roomsAloneDistance(mAID);
    if (mCameraController.getScale() > distance) {
        mCameraController.setScale(distance);
        emitCameraControls();
    }
}

QString ModernGLWidget::planRouteToRoom(const int roomId)
{
    mRoute.setDestinationRoom(roomId);
    return reportRoute();
}

QString ModernGLWidget::planRouteToArea(const int areaId)
{
    mRoute.setDestinationArea(areaId);
    return reportRoute();
}

void ModernGLWidget::clearRoute()
{
    if (!mRoute.hasDestination()) {
        return;
    }
    mRoute.clear();
    update();
}

QString ModernGLWidget::reportRoute()
{
    if (mpMap) {
        findRoute();
    }
    QString message;
    switch (mRoute.status()) {
    case MapRoute::Status::Found:
    case MapRoute::Status::Busy:
        break;
    case MapRoute::Status::Unreachable:
        //: Message when no route can be planned on the 3D map, %1 is the room or area the route was to
        message = tr("Mapper: Cannot find a route from here to %1 using known exits.").arg(routeDestinationName());
        break;
    case MapRoute::Status::Arrived:
        //: Message when a route is planned on the 3D map to the room, or the area, the player is already in
        message = tr("Mapper: You are already there.");
        break;
    case MapRoute::Status::NoPlayerRoom:
        //: Message when a route is planned on the 3D map while the room the player is in is not known
        message = tr("Mapper: Cannot plan a route, as where you are on the map is not known.");
        break;
    case MapRoute::Status::NoDestination:
    case MapRoute::Status::NoSuchDestination:
        //: Message when a route is planned on the 3D map to a room or area that is not in the map
        message = tr("Mapper: Cannot plan a route to a place that is not on the map.");
        break;
    }
    // Kept while unreachable, as a move or a new exit may yet open a way there
    if (mRoute.status() != MapRoute::Status::Found && mRoute.status() != MapRoute::Status::Unreachable && mRoute.status() != MapRoute::Status::Busy) {
        mRoute.clear();
    }
    if (!message.isEmpty()) {
        if (TMainConsole* console = mpHost ? mpHost->mainConsoleView() : nullptr) {
            console->printSystemMessage(qsl("%1\n").arg(message));
        }
    }
    update();
    return message;
}

void ModernGLWidget::scheduleRouteRefresh()
{
    if (!mpMap->mMapGraphNeedsUpdate || !mRouteGraphBuilt.isValid()) {
        mRouteRefreshTimer->start(0ms);
    } else if (!mRouteRefreshTimer->isActive()) {
        // Rebuilding the path graph takes seconds on a large map, and a mapping script edits the map on every move,
        // so the next rebuild waits five times as long as the last took
        const qint64 intervalMs = std::max<qint64>(1000, 5 * mRouteGraphBuildMs);
        const qint64 waitMs = std::max<qint64>(0, intervalMs - mRouteGraphBuilt.elapsed());
        mRouteRefreshTimer->start(std::chrono::milliseconds(waitMs));
    }
}

bool ModernGLWidget::findRoute()
{
    const bool graphNeedsUpdate = mpMap->mMapGraphNeedsUpdate;
    QElapsedTimer finding;
    finding.start();
    const bool changed = mRoute.refresh(*mpMap);
    if (graphNeedsUpdate && !mpMap->mMapGraphNeedsUpdate) {
        mRouteGraphBuildMs = finding.elapsed();
        mRouteGraphBuilt.start();
    }
    return changed;
}

void ModernGLWidget::refreshRoute()
{
    if (!mpMap || !findRoute()) {
        return;
    }
    if (mRoute.status() == MapRoute::Status::Arrived || mRoute.status() == MapRoute::Status::NoSuchDestination) {
        mRoute.clear();
    }
    if (mRoute.status() == MapRoute::Status::Busy) {
        // Retried soon, as nothing may paint to find it stale again
        mRouteRefreshTimer->start(100ms);
        return;
    }
    update();
}

QColor ModernGLWidget::routeColor() const
{
    return mpHost ? mpHost->mLightYellow_2 : QColor(Qt::yellow);
}

QColor ModernGLWidget::routeHaloColor() const
{
    return mpHost ? mpHost->mBgColor_2 : QColor(Qt::black);
}

void ModernGLWidget::queueRouteInRooms()
{
    const QList<int>& rooms = mRoute.rooms();
    if (rooms.isEmpty() || !mpMap || !mpMap->mpRoomDB || !mpHost) {
        return;
    }
    const float roomSize = 2.0f / scale;
    const float roomHeight = roomSize / zFlattening;
    const float thickness = roomHeight / 4.0f;
    const float lineWidth = roomSize * 0.2f;
    const float haloWidth = roomSize * 0.12f;
    const QColor color = routeColor();
    const QColor halo = routeHaloColor();
    QVector<CubeInstanceData> haloBars;
    QVector<CubeInstanceData> routeBars;
    const auto addBar = [&](const QVector3D& from, const QVector3D& to, const float width) {
        haloBars.append(CubeInstanceData(GeometryManager::barTransform(from, to, width + haloWidth, thickness), halo.redF(), halo.greenF(), halo.blueF(), 1.0f));
        routeBars.append(CubeInstanceData(GeometryManager::barTransform(from, to, width, thickness), color.redF(), color.greenF(), color.blueF(), 1.0f));
    };
    // On the room's top, as its symbol is
    const auto shownAt = [&](const int roomId) -> std::optional<QVector3D> {
        const float lift = roomId == mHoveredRoomId ? roomHeight : 0.0f;
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (!pR || pR->getArea() != mAID || pR->isHidden() || !levelShown(pR->z())) {
            // On into a neighboring area, as far as its rooms are drawn past this one's edge
            if (const MapStitch::Room* pStitched = stitchedRoom(roomId)) {
                return pStitched->at + QVector3D(0.0f, 0.0f, lift + roomHeight / 2.0f + thickness / 2.0f);
            }
            return std::nullopt;
        }
        return QVector3D(static_cast<float>(pR->x()), static_cast<float>(pR->y()), static_cast<float>(pR->z()) + lift + roomHeight / 2.0f + thickness / 2.0f);
    };
    std::optional<QVector3D> previous;
    for (qsizetype i = 0; i < rooms.size(); ++i) {
        const std::optional<QVector3D> at = shownAt(rooms.at(i));
        if (at && previous) {
            // From the edge of one room to the edge of the next, as an exit line is drawn, unless they are stacked
            const QVector2D across = QVector2D(at->x() - previous->x(), at->y() - previous->y());
            const float length = across.length();
            const QVector3D trim = length > roomSize ? QVector3D(across / length * (roomSize / 2.0f), 0.0f) : QVector3D();
            addBar(*previous + trim, *at - trim, lineWidth);
        }
        if (at) {
            // A frame around the room, twice as thick around the room the route goes to
            const float frameWidth = i + 1 == rooms.size() ? lineWidth : lineWidth / 2.0f;
            const float reach = roomSize / 2.0f + frameWidth / 2.0f;
            const std::array<QVector3D, 4> corners{
                    *at + QVector3D(-reach, -reach, 0.0f), *at + QVector3D(reach, -reach, 0.0f), *at + QVector3D(reach, reach, 0.0f), *at + QVector3D(-reach, reach, 0.0f)};
            for (int side = 0; side < 4; ++side) {
                const QVector3D along = (corners[(side + 1) % 4] - corners[side]).normalized() * (frameWidth / 2.0f);
                addBar(corners[side] - along, corners[(side + 1) % 4] + along, frameWidth);
            }
        }
        previous = at;
    }
    if (routeBars.isEmpty()) {
        return;
    }
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
    for (const QVector<CubeInstanceData>* bars : {&haloBars, &routeBars}) {
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
                *bars, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
    }
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
}

void ModernGLWidget::appendRouteOnFootprints(const float unitsPerPixel, QVector<float>& vertices, QVector<float>& colors) const
{
    const QList<int>& rooms = mRoute.rooms();
    QList<QPointF> points;
    points.reserve(rooms.size());
    for (const int roomId : rooms) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        const MapAtlas::Area* pArea = pR ? mAtlas.area(pR->getArea()) : nullptr;
        if (pArea) {
            points.append(QPointF(pR->x(), pR->y()) + pArea->offset);
        }
    }
    const QColor color = routeColor();
    const QColor halo = routeHaloColor();
    for (const auto& [lineColor, width] : {std::pair{halo, 6.0f}, std::pair{color, 3.0f}}) {
        for (auto it = mRoute.stepsByArea().cbegin(); it != mRoute.stepsByArea().cend(); ++it) {
            mAtlas.appendOutline(it.key(), width * unitsPerPixel, lineColor, vertices, colors);
        }
        for (qsizetype i = 1; i < points.size(); ++i) {
            MapAtlas::appendBand(points.at(i - 1), points.at(i), width * unitsPerPixel, lineColor, vertices, colors);
        }
    }
}

void ModernGLWidget::appendRouteOnWorld(const float unitsPerPixel, QVector<float>& vertices, QVector<float>& colors) const
{
    const QList<MapRoute::AreaRun>& runs = mRoute.areaRuns();
    const QColor color = routeColor();
    const QColor halo = routeHaloColor();
    for (qsizetype i = 1; i < runs.size(); ++i) {
        const int from = runs.at(i - 1).areaId;
        const int to = runs.at(i).areaId;
        const float width = qMax(mAtlas.linkWidth(from, to) * 1.5f, 4.0f * unitsPerPixel);
        mAtlas.appendLink(from, to, width + 2.0f * unitsPerPixel, halo, vertices, colors);
        mAtlas.appendLink(from, to, width, color, vertices, colors);
    }
    // Outside the ring marking the area shown
    for (auto it = mRoute.stepsByArea().cbegin(); it != mRoute.stepsByArea().cend(); ++it) {
        mAtlas.appendRing(it.key(), 1.22f, 1.5f, color, vertices, colors);
    }
}

QString ModernGLWidget::routeDestinationName() const
{
    if (const int roomId = mRoute.destinationRoomId()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        //: The room a route planned on the 3D map goes to, when the room has no name; %1 is its number
        return pR && !pR->name.isEmpty() ? pR->name : tr("room %1").arg(roomId);
    }
    return areaName(mRoute.destinationAreaId());
}

QString ModernGLWidget::areaName(const int areaId) const
{
    const QString name = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getAreaNamesMap().value(areaId) : QString();
    //: An area on the 3D map, such as one a route goes to or one an exit leads into, when the area has no name; %1 is its number
    return name.isEmpty() ? tr("Area %1").arg(areaId) : name;
}

void ModernGLWidget::paintRouteStatus(QPainter& painter)
{
    if (!mRoute.hasDestination() || !mpMap || !mpMap->mpRoomDB || !mpHost) {
        return;
    }
    const QString destination = routeDestinationName();
    QString text;
    switch (mRoute.status()) {
    case MapRoute::Status::Found:
        //: Shown on the 3D map while a planned route is drawn; %1 is the room or area it goes to and %n how many steps it takes
        text = tr("Route to %1: %n step(s)", nullptr, mRoute.steps()).arg(destination);
        break;
    case MapRoute::Status::Unreachable:
        //: Shown on the 3D map while no route can be found to where one was planned to; %1 is the room or area
        text = tr("No route from here to %1").arg(destination);
        break;
    case MapRoute::Status::NoPlayerRoom:
        //: Shown on the 3D map while a route is planned but where the player is on the map is not known; %1 is the room or area
        text = tr("Route to %1: where you are is not known").arg(destination);
        break;
    default:
        return;
    }
    const QColor background = mpHost->mBgColor_2;
    QPainterPath path;
    const QFontMetricsF metrics(font());
    path.addText(QPointF(10.0, height() - statusLineRect().height() - 10.0 - metrics.descent()), font(), text);
    painter.save();
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    painter.strokePath(path, QPen(background, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.fillPath(path, mRoute.status() == MapRoute::Status::Found ? routeColor() : ExitAppearance::contrastColor(background));
    painter.restore();
}

QString ModernGLWidget::roomToolTip(const int roomId) const
{
    const TRoom* pR = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getRoom(roomId) : nullptr;
    if (!pR) {
        return QString();
    }
    QStringList lines;
    if (!pR->name.isEmpty()) {
        lines << qsl("<b>%1</b>").arg(pR->name.toHtmlEscaped());
    }
    //: Tooltip over a room in the 3D map view, %1 is the room's ID number
    lines << tr("Room ID: %1").arg(roomId);
    const QString areaName = mpMap->mpRoomDB->getAreaNamesMap().value(pR->getArea());
    if (!areaName.isEmpty()) {
        //: Tooltip over a room in the 3D map view, %1 is the name of the area the room is in
        lines << tr("Area: %1").arg(areaName.toHtmlEscaped());
    }
    return qsl("<p style='white-space:pre'>%1</p>").arg(lines.join(qsl("<br>")));
}

void ModernGLWidget::setCompanion2DMap(T2DMap* map)
{
    mp2DMap = map;
}

void ModernGLWidget::selectRoom(const int roomId, const Qt::KeyboardModifiers modifiers)
{
    if (!mp2DMap) {
        return;
    }
    mp2DMap->selectRoomFromOtherView(roomId, modifiers);
    update();
}

bool ModernGLWidget::editingMap() const
{
    return mp2DMap && !mp2DMap->mMapViewOnly;
}

namespace {
// Toward the horizon each pixel spans ever more of a level, so beyond this many times the camera's distance from the
// view center a drag would throw rooms far off the map
constexpr float scmMaxDragReach = 10.0f;
} // namespace

std::optional<QPointF> ModernGLWidget::mapPointOnLevel(const QPoint& position, const int z)
{
    updateMatrices();
    const auto [origin, direction] = mCameraController.rayThroughPixel(QPointF(position));
    if (std::abs(direction.z()) < 1e-6f) {
        return std::nullopt;
    }
    const float distance = (static_cast<float>(z) - origin.z()) / direction.z();
    if (distance < 0.0f || distance > scmMaxDragReach * (mCameraController.getTarget() - origin).length()) {
        return std::nullopt;
    }
    const QVector3D point = origin + direction * distance;
    return QPointF(point.x(), point.y());
}

QSet<int> ModernGLWidget::roomsInRectangle(const QRect& rectangle, const bool allLevels)
{
    QSet<int> rooms;
    const TArea* pArea = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getArea(mAID) : nullptr;
    if (!pArea) {
        return rooms;
    }
    updateMatrices();
    const QRectF bounds(rectangle.normalized());
    const QVector3D halfSize(1.0f / scale, 1.0f / scale, 1.0f / scale / zFlattening);
    const bool round = mpHost && mapStyle().roundRooms(mpHost->mBubbleMode);
    // The corners of a round room's drawn rim, top and bottom, which must all be inside, as its edges run between them
    constexpr int scmRimPoints = GeometryManager::scmCylinderSegments;
    for (const int roomId : pArea->getAreaRooms()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (!pR || pR->isHidden() || !levelShown(pR->z()) || (!allLevels && pR->z() != mMapCenterZ)) {
            continue;
        }
        const QVector3D center(static_cast<float>(pR->x()), static_cast<float>(pR->y()), static_cast<float>(pR->z()));
        // As on the 2D map, only a room the rectangle covers whole is picked
        bool inside = true;
        for (int corner = 0; corner < 8 && inside; ++corner) {
            const QVector3D offset((corner & 1) ? halfSize.x() : -halfSize.x(), (corner & 2) ? halfSize.y() : -halfSize.y(), (corner & 4) ? halfSize.z() : -halfSize.z());
            const std::optional<QPointF> pixel = mCameraController.pixelForPoint(center + offset);
            inside = pixel && bounds.contains(*pixel);
        }
        // A round room can be whole inside even where its box's corners are not
        if (!inside && round) {
            inside = true;
            for (int step = 0; step < scmRimPoints * 2 && inside; ++step) {
                const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(step % scmRimPoints) / static_cast<float>(scmRimPoints);
                const QVector3D offset(halfSize.x() * std::cos(angle), halfSize.y() * std::sin(angle), step < scmRimPoints ? -halfSize.z() : halfSize.z());
                const std::optional<QPointF> pixel = mCameraController.pixelForPoint(center + offset);
                inside = pixel && bounds.contains(*pixel);
            }
        }
        if (inside) {
            rooms.insert(roomId);
        }
    }
    return rooms;
}

void ModernGLWidget::startRoomMove(const int roomId)
{
    const TRoom* pRoom = mpMap->mpRoomDB->getRoom(roomId);
    if (!pRoom) {
        return;
    }
    mp2DMap->selectRoomsToMove({roomId}, roomId);
    mp2DMap->updateSelectionWidget();
    mMovingRooms = true;
    mRoomsMoved = false;
    mRoomMoveLastPoint = QPointF(pRoom->x(), pRoom->y());
    mRoomMoveLevel = pRoom->z();
    holdView();
    update();
}

void ModernGLWidget::endEditGesture()
{
    if (mRectangleSelecting && mp2DMap) {
        mp2DMap->endRectangleSelection();
    }
    // The other views showing the area redraw only on this
    if (std::exchange(mRoomsMoved, false) && mpHost && mpMap) {
        mpMap->updateArea(mAID);
    }
    mMovingRooms = false;
    mRectangleSelecting = false;
    mSelectionRectangle = QRect();
}

void ModernGLWidget::endLostPress()
{
    endPan();
    const bool rectangleShown = mRectangleSelecting;
    endEditGesture();
    if (rectangleShown) {
        update();
    }
    mClickPending = false;
    if (std::exchange(mPressEventButton, Qt::NoButton) != Qt::NoButton) {
        // Queued, as a script handling it could delete this view
        QTimer::singleShot(0, this, &ModernGLWidget::raiseMousePressEvent);
    }
}

void ModernGLWidget::raiseMousePressEventMidPress()
{
    const QWidget* popup = QApplication::activePopupWidget();
    const Qt::MouseButtons held = QGuiApplication::mouseButtons();
    raiseMousePressEvent();
    // A script handling it may open a popup or a dialog, which takes the release, and no Leave reaches this view
    // while the popup is open or once the button is up
    if (QApplication::activePopupWidget() != popup || (held & ~QGuiApplication::mouseButtons()) != Qt::MouseButtons()) {
        endLostPress();
    }
}

void ModernGLWidget::raisePendingMousePressEvent()
{
    if (std::exchange(mPressEventButton, Qt::NoButton) != Qt::NoButton) {
        raiseMousePressEvent();
    }
}

TCommandLine* ModernGLWidget::commandLine() const
{
    TMainConsole* console = mpHost ? mpHost->mainConsoleView() : nullptr;
    return console ? console->mpCommandLine.data() : nullptr;
}

void ModernGLWidget::raiseMousePressEvent()
{
    if (!mpHost) {
        return;
    }
    TEvent mousePressedEvent{};
    mousePressedEvent.mArgumentList.append(QLatin1String("sysMapWindowMousePressed"));
    mousePressedEvent.mArgumentTypeList.append(ARGUMENT_TYPE_STRING);
    mpHost->raiseEventWithOldName(mousePressedEvent);
}

void ModernGLWidget::mousePressEvent(QMouseEvent* event)
{
    mudlet::self()->activateProfile(mpHost);
    if (!mpMap || !mpMap->mpRoomDB) {
        return;
    }

    // Announced before this one, as with the 2D map, which announces each press as it comes
    raisePendingMousePressEvent();
    // A script handling it may have hidden the view, whose hideEvent() has ended this press too
    if (!isVisible()) {
        return;
    }
    mKeysNavigate = false;
    mPressPosition = event->position().toPoint();
    mPointerPosition = mPressPosition;
    mPointerInView = true;
    mPointerButtons = event->buttons();
    mClickPending = false;
    // A release that went elsewhere, such as to a menu opened mid-drag, must not leave the last drag running
    endEditGesture();
    if (event->button() == Qt::LeftButton && compassRect().contains(mPressPosition)) {
        stopFlight();
        turnNorthUp();
        return;
    }
    updateMatrices();
    // Zoomed out to the areas, a click flies into one rather than starting an edit
    const bool pickingAreas = zoomWeights().areasPicked();
    // As on the 2D map in editing mode: a drag from a room moves the selection and one from empty space,
    // or with Ctrl or Shift, draws a selection rectangle; Alt keeps the viewing mode's drags to pan and orbit
    const bool editPress = event->button() == Qt::LeftButton && editingMap() && !event->modifiers().testFlag(Qt::AltModifier) && !pickingAreas;
    // An edit press stops a flight itself, after picking what was under the pointer before the stop snapped the view
    if (!editPress) {
        stopFlight();
    }
    if (editPress) {
        // Picked before a glide stops, as stopping it snaps the view to whole grid steps away from what was seen.
        // Only a room right under the pointer is picked up, so a drag beside rooms seen small draws a rectangle
        const int roomId = roomPickedAt(mPressPosition, false);
        const bool moveRoom = roomId && !(event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier));
        const int rectangleRoomId = roomId ? roomId : roomPickedAt(mPressPosition);
        const TRoom* pRoom = moveRoom ? mpMap->mpRoomDB->getRoom(roomId) : nullptr;
        QPointF snap;
        if (mCameraSmoothAnimating) {
            const std::optional<QPointF> seenAt = pRoom ? mapPointOnLevel(mPressPosition, pRoom->z()) : std::nullopt;
            // Stopped where it is and held there, so neither a drag nor a glide after the player moves it on
            closeInOnRooms();
            stopSmoothTransition();
            mMapCenterX = qRound(mCurrentAnimationX);
            mMapCenterY = qRound(mCurrentAnimationY);
            mMapCenterZ = qRound(mCurrentAnimationZ);
            holdView();
            const std::optional<QPointF> stoppedAt = pRoom ? mapPointOnLevel(mPressPosition, pRoom->z()) : std::nullopt;
            if (seenAt && stoppedAt) {
                snap = *stoppedAt - *seenAt;
            }
        }
        if (moveRoom) {
            startRoomMove(roomId);
            // The pointer keeps its place on the room, though the view stopping on a whole step moved under it
            mRoomMoveLastPoint += snap;
        } else {
            mp2DMap->beginRectangleSelection(rectangleRoomId, event->modifiers());
            mRectangleSelecting = true;
            mRectangleDragged = false;
            mSelectionRectangle = QRect(mPressPosition, QSize());
            update();
        }
        raiseMousePressEventMidPress();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        // A plain click on a room selects it at once, as on the 2D map; anything else waits for the release, as a
        // drag from empty space pans and a Ctrl or Shift drag orbits. So does one on a neighboring area's room
        // or exit preview, which goes there on the release
        const bool plain = event->modifiers() == Qt::NoModifier;
        const int roomId = plain && portalAt(mPressPosition) < 0 ? roomPickedAt(mPressPosition, true, false, true) : 0;
        if (roomId && !stitchedRoom(roomId)) {
            selectRoom(roomId, event->modifiers());
        } else {
            mClickPending = true;
        }
    }

    if (event->button() == Qt::LeftButton) { // translation on xy-plane
        auto eventPos = event->position().toPoint();
        const int x = eventPos.x();
        const int y = height() - eventPos.y(); // the opengl origin is at bottom left
        mPanMode = true;
        mPanXStart = x;
        mPanYStart = y;
    }

    // The 2D map raises this after the press has changed the selection, so a script handling it reads the new one;
    // here a right-click selects with the menu, on the release
    if (mClickPending || event->button() == Qt::RightButton) {
        mPressEventButton = event->button();
    } else {
        raiseMousePressEventMidPress();
    }
}

void ModernGLWidget::mouseMoveEvent(QMouseEvent* event)
{
    if (!mpMap || !mpMap->mpRoomDB) {
        return;
    }
    mPointerPosition = event->position().toPoint();
    mPointerInView = true;
    mPointerButtons = event->buttons();
    QRectF openRect;
    for (const PortalCard& card : portalCards()) {
        if (card.open) {
            openRect = card.rect;
        }
    }
    if (openRect != mOpenPortalRect) {
        mOpenPortalRect = openRect;
        update();
    }
    setHoveredRoom(roomUnderPointer());
    if (mClickPending && (event->position().toPoint() - mPressPosition).manhattanLength() >= QApplication::startDragDistance()) {
        mClickPending = false;
        if (mPressEventButton == Qt::LeftButton) {
            mPressEventButton = Qt::NoButton;
            raiseMousePressEventMidPress();
        }
    }
    if ((mMovingRooms || mRectangleSelecting) && !event->buttons().testFlag(Qt::LeftButton)) {
        endEditGesture();
        update();
    }
    // The release went elsewhere; with mouse tracking on, a move with no button down would pan on
    if (mPanMode && !event->buttons().testFlag(Qt::LeftButton)) {
        endPan();
    }
    if (mMovingRooms) {
        // As RoomMoveDragHandler: the rooms follow the pointer in whole grid steps
        if (const std::optional<QPointF> point = mapPointOnLevel(event->position().toPoint(), mRoomMoveLevel)) {
            const int dx = qRound(point->x() - mRoomMoveLastPoint.x());
            const int dy = qRound(point->y() - mRoomMoveLastPoint.y());
            if ((dx || dy) && mp2DMap) {
                mRoomMoveLastPoint += QPointF(dx, dy);
                mp2DMap->moveSelectedRoomsBy(dx, dy);
                mRoomsMoved = true;
                update();
            }
        }
        return;
    }
    if (mRectangleSelecting) {
        mSelectionRectangle = QRect(mPressPosition, event->position().toPoint()).normalized();
        if (!mRectangleDragged && (event->position().toPoint() - mPressPosition).manhattanLength() >= QApplication::startDragDistance()) {
            mRectangleDragged = true;
        }
        // Until it is a drag, a Ctrl or Shift click keeps the room it picked
        if (mRectangleDragged && mp2DMap) {
            mp2DMap->applyRectangleSelection(roomsInRectangle(mSelectionRectangle, event->modifiers().testFlag(Qt::ShiftModifier)), event->modifiers());
        }
        update();
        return;
    }
    if (mPanMode) {
        auto eventPos = event->position();
        auto x = static_cast<float>(eventPos.x());
        auto y = static_cast<float>(height()) - static_cast<float>(eventPos.y()); // the opengl origin is at bottom left
        if ((mPanXStart - x) > 1.0f) {
            if (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) {
                slot_shiftCameraRight();
            } else {
                slot_shiftLeft();
            }
            mPanXStart = x;
        } else if ((mPanXStart - x) < -1.0f) {
            if (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) {
                slot_shiftCameraLeft();
            } else {
                slot_shiftRight();
            }
            mPanXStart = x;
        }
        if ((mPanYStart - y) > 1.0f) {
            if (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) {
                slot_shiftCameraUp();
            } else {
                slot_shiftUp();
            }
            mPanYStart = y;
        } else if ((mPanYStart - y) < -1.0f) {
            if (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) {
                slot_shiftCameraDown();
            } else {
                slot_shiftDown();
            }
            mPanYStart = y;
        }
    }
    QOpenGLWidget::mouseMoveEvent(event);
}

void ModernGLWidget::endPan()
{
    if (!std::exchange(mPanMode, false)) {
        return;
    }
    mCameraController.snapTargetToGrid();
    const QVector3D newCenter = mCameraController.getTarget();
    mMapCenterX = static_cast<int>(newCenter.x());
    mMapCenterY = static_cast<int>(newCenter.y());
    mMapCenterZ = static_cast<int>(newCenter.z());
    mViewCenterOffset = QPointF();
    update();
}

void ModernGLWidget::mouseReleaseEvent(QMouseEvent* event)
{
    mPointerButtons = event->buttons();
    if (event->button() == Qt::LeftButton && (mMovingRooms || mRectangleSelecting)) {
        endEditGesture();
        QOpenGLWidget::mouseReleaseEvent(event);
        update();
        return;
    }
    endPan();
    if (event->button() == Qt::LeftButton && mClickPending) {
        mClickPending = false;
        const QPoint position = event->position().toPoint();
        const bool plain = event->modifiers() == Qt::NoModifier;
        const qsizetype portal = plain ? portalAt(position) : -1;
        if (const int areaId = plain ? areaAt(position) : 0) {
            flyToArea(areaId);
        } else if (portal >= 0) {
            const MapStitch::Portal& through = mStitch.portals().at(portal);
            flyToArea(through.toAreaId, through.toRoomId);
        } else if (const int roomId = roomPickedAt(position, true, false, plain); stitchedRoom(roomId)) {
            enterStitchedRoom(roomId);
        } else {
            selectRoom(roomId, event->modifiers());
        }
    } else if (event->button() == Qt::RightButton && mpMap && mpMap->mpRoomDB) {
        showContextMenu(event->position().toPoint());
    }
    if (event->button() == mPressEventButton) {
        raisePendingMousePressEvent();
    }
    QOpenGLWidget::mouseReleaseEvent(event);
    update();
}

void ModernGLWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
    // Qt sends this in place of the second press, and the release after it must not select again
    mClickPending = false;
    if (event->button() == Qt::LeftButton && compassRect().contains(event->position().toPoint())) {
        turnNorthUp();
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton || !mp2DMap || !mpMap || !mpMap->mpRoomDB) {
        QOpenGLWidget::mouseDoubleClickEvent(event);
        return;
    }
    // The first click of the two already flew to where the preview leads
    if (portalAt(event->position().toPoint()) >= 0) {
        event->accept();
        return;
    }
    if (const int roomId = destinationAt(event->position().toPoint())) {
        mp2DMap->initiateSpeedWalk(mpMap->mRoomIdHash.value(mpMap->mProfileName), roomId);
        update();
    }
    event->accept();
}

void ModernGLWidget::showContextMenu(const QPoint& position)
{
    if (!mp2DMap) {
        return;
    }
    // A neighboring area's room drawn past this area's edge, or one an exit preview shows, is not offered for
    // editing, as the 2D map shows this area; it can be gone to, or planned a route to
    const qsizetype portal = portalAt(position);
    const int pickedId = portal >= 0 ? 0 : roomPickedAt(position, true, false, true);
    const bool elsewhere = portal >= 0 || stitchedRoom(pickedId);
    const int roomId = elsewhere ? 0 : pickedId;
    const int elsewhereRoomId = portal >= 0 ? mStitch.portals().at(portal).toRoomId : (elsewhere ? pickedId : 0);
    const TRoom* pElsewhere = elsewhereRoomId ? mpMap->mpRoomDB->getRoom(elsewhereRoomId) : nullptr;
    RoomContextMenuHandler handler(*mp2DMap);
    QMenu* menu = handler.menuForOtherView(roomId, this);
    if (!menu) {
        return;
    }
    //: 3D map view context menu item: shows the room clicked on, or else the middle of the view, on the 2D map
    auto* editIn2D = new QAction(tr("Edit in 2D"), menu);
    connect(editIn2D, &QAction::triggered, this, [this, roomId]() {
        emit editIn2DRequested(roomId);
    });
    //: 3D map view context menu item: centers and zooms the view to show the whole area
    auto* fitAreaAction = new QAction(tr("Fit area"), menu);
    connect(fitAreaAction, &QAction::triggered, this, &ModernGLWidget::fitArea);
    QAction* firstAction = menu->actions().value(0);
    if (pElsewhere) {
        const int elsewhereAreaId = pElsewhere->getArea();
        //: 3D map view context menu item, on a room of a neighboring area or a preview of one: moves the view into that area, at that room; %1 is the area's name
        auto* goThere = new QAction(tr("Go to %1").arg(areaName(elsewhereAreaId)), menu);
        connect(goThere, &QAction::triggered, this, [this, elsewhereRoomId, elsewhereAreaId]() {
            if (stitchedRoom(elsewhereRoomId)) {
                enterStitchedRoom(elsewhereRoomId);
            } else {
                flyToArea(elsewhereAreaId, elsewhereRoomId);
            }
        });
        menu->insertAction(firstAction, goThere);
    }
    menu->insertAction(firstAction, editIn2D);
    menu->insertAction(firstAction, fitAreaAction);
    //: 3D map view context menu item: opens a search box that finds rooms, areas and labels in every area of the map
    auto* searchAction = new QAction(tr("Search the map..."), menu);
    connect(searchAction, &QAction::triggered, this, &ModernGLWidget::openSearch);
    menu->insertAction(firstAction, searchAction);
    if (mpMap->mpRoomDB && !mpMap->mpRoomDB->isEmpty()) {
        // Not to where the player is, which would only drop the route planned already
        const int playerRoomId = mpMap->mRoomIdHash.value(mpMap->mProfileName);
        const TRoom* pPlayerRoom = mpMap->mpRoomDB->getRoom(playerRoomId);
        const int routeRoomId = roomId ? roomId : (pElsewhere ? elsewhereRoomId : 0);
        const int areaId = routeRoomId ? 0 : areaAt(position);
        if (routeRoomId && routeRoomId != playerRoomId) {
            //: 3D map view context menu item: shows the route from the player's room to the room clicked on, at every zoom
            auto* planRoute = new QAction(tr("Plan route here"), menu);
            connect(planRoute, &QAction::triggered, this, [this, routeRoomId]() {
                planRouteToRoom(routeRoomId);
            });
            menu->insertAction(firstAction, planRoute);
        } else if (areaId && (!pPlayerRoom || pPlayerRoom->getArea() != areaId)) {
            //: 3D map view context menu item, zoomed out to the areas: shows the route from the player's room to the nearest room of the area clicked on
            auto* planRoute = new QAction(tr("Plan route to this area"), menu);
            connect(planRoute, &QAction::triggered, this, [this, areaId]() {
                planRouteToArea(areaId);
            });
            menu->insertAction(firstAction, planRoute);
        }
        if (mRoute.hasDestination()) {
            //: 3D map view context menu item: stops showing the route planned with "Plan route here"
            auto* clearRouteAction = new QAction(tr("Clear route"), menu);
            connect(clearRouteAction, &QAction::triggered, this, &ModernGLWidget::clearRoute);
            menu->insertAction(firstAction, clearRouteAction);
        }
    }
    if (firstAction) {
        menu->insertSeparator(firstAction);
    }
    connect(menu, &QObject::destroyed, this, qOverload<>(&QWidget::update));
    update();
    menu->popup(mapToGlobal(position));
}

void ModernGLWidget::leaveEvent(QEvent* event)
{
    // A press still on here with no button down lost its release to wherever the grab went, such as a popup; a
    // Leave while the button is held, mid-drag, must not end the drag
    if (QGuiApplication::mouseButtons() == Qt::NoButton) {
        endLostPress();
    }
    mPointerInView = false;
    mPointerButtons = Qt::NoButton;
    if (!std::exchange(mOpenPortalRect, QRectF()).isNull()) {
        update();
    }
    setHoveredRoom(0);
    QOpenGLWidget::leaveEvent(event);
}

int ModernGLWidget::roomUnderPointer()
{
    if (!mPointerInView || mPointerButtons != Qt::NoButton || compassRect().contains(mPointerPosition) || portalAt(mPointerPosition) >= 0) {
        return 0;
    }
    return roomPickedAt(mPointerPosition, true, false, true);
}

void ModernGLWidget::setHoveredRoom(const int roomId)
{
    if (roomId == mHoveredRoomId) {
        return;
    }
    mHoveredRoomId = roomId;
    update();
}

void ModernGLWidget::fitArea()
{
    const TArea* pArea = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getArea(mAID) : nullptr;
    if (!pArea) {
        return;
    }
    QRectF extent;
    // Each room's cell on its own level, as the levels shown above and below stand out from the viewed one
    QVector<QVector3D> corners;
    for (const int roomId : pArea->getAreaRooms()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (pR && !pR->isHidden() && levelShown(pR->z())) {
            const QRectF cell(pR->x() - 0.5, pR->y() - 0.5, 1.0, 1.0);
            extent = extent.united(cell);
            for (const QPointF& corner : {cell.topLeft(), cell.topRight(), cell.bottomLeft(), cell.bottomRight()}) {
                corners.append(QVector3D(static_cast<float>(corner.x()), static_cast<float>(corner.y()), static_cast<float>(pR->z())));
            }
        }
    }
    if (extent.isEmpty()) {
        return;
    }
    const int centerX = qRound(extent.center().x());
    const int centerY = qRound(extent.center().y());
    const QVector3D target(static_cast<float>(centerX), static_cast<float>(centerY), static_cast<float>(mMapCenterZ));
    CameraController camera = mCameraController;
    camera.setTarget(target.x(), target.y(), target.z());
    camera.setViewportSize(width(), height());
    const auto fits = [&](const float distance) {
        camera.setScale(distance);
        camera.updateMatrices();
        for (const QVector3D& corner : std::as_const(corners)) {
            const std::optional<QPointF> pixel = camera.pixelForPoint(corner);
            if (!pixel || std::abs(pixel->x() - width() / 2.0) > 0.45 * width() || std::abs(pixel->y() - height() / 2.0) > 0.45 * height()) {
                return false;
            }
        }
        return true;
    };
    // Searched for, as a level near the camera grows on screen faster than the distance shrinks it, so
    // scaling the distance by how far the box overflows can swing ever wider instead of settling
    float closest = CameraController::scmMinDistance;
    float distance = CameraController::scmMaxDistance;
    if (width() <= 0 || height() <= 0) {
        distance = CameraController::distanceToFit(static_cast<float>(extent.width()), static_cast<float>(extent.height()), 1.0f);
    } else if (fits(closest)) {
        distance = closest;
    } else {
        for (int pass = 0; pass < 32 && distance - closest > 1e-4f; ++pass) {
            const float middle = (closest + distance) / 2.0f;
            (fits(middle) ? distance : closest) = middle;
        }
    }
    mCameraController.setScale(distance);
    mFrameWhenShown = false;
    mDistanceRequested = true;
    setViewCenter(mAID, centerX, centerY, mMapCenterZ);
    emitCameraControls();
    update();
}

QRect ModernGLWidget::compassRect() const
{
    if (cameraFixedByGridMode()) {
        return QRect();
    }
    constexpr int diameter = 44;
    constexpr int margin = 12;
    // A view too small to spare the room for it has none
    if (width() < 3 * diameter || height() < 3 * diameter) {
        return QRect();
    }
    return QRect(width() - margin - diameter, height() - statusLineRect().height() - margin - diameter, diameter, diameter);
}

namespace {
QFont statusLineFont(const MapStyle& style)
{
    QFont font(style.labelFontFamily);
    font.setStyleHint(QFont::Monospace);
    font.setPixelSize(14);
    return font;
}
} // namespace

QRect ModernGLWidget::statusLineRect() const
{
    if (!mapStyle().statusLine) {
        return QRect();
    }
    const int lineHeight = QFontMetrics(statusLineFont(mapStyle())).height() + 4;
    return QRect(0, height() - lineHeight, width(), lineHeight);
}

QList<ModernGLWidget::StatusLinePart> ModernGLWidget::statusLineParts() const
{
    QList<StatusLinePart> parts;
    if (!mpMap || !mpMap->mpRoomDB || !mpHost) {
        return parts;
    }
    const MapStyle& style = mapStyle();
    const QColor dim = style.ink.isValid() ? style.ink : ExitAppearance::contrastColor(backgroundColor());
    // Lifted as the rooms are, so that a profile's dark ANSI colors still show on the dark band
    const QColor bright = style.roomColor(mpHost->mLightWhite_2);
    if (const QString areaName = mpMap->mpRoomDB->getAreaNamesMap().value(mAID); !areaName.isEmpty()) {
        parts.append({qsl("["), dim});
        parts.append({areaName, style.roomColor(mpHost->mLightCyan_2)});
        parts.append({qsl("]  "), dim});
    }
    const int playerRoomId = mpMap->mRoomIdHash.value(mpMap->mProfileName);
    if (const TRoom* pR = mpMap->mpRoomDB->getRoom(playerRoomId); pR && pR->getArea() == mAID) {
        parts.append({qsl("@ %1 ").arg(playerRoomId), bright});
        parts.append({qsl("(%1,%2,%3)  ").arg(QString::number(pR->x()), QString::number(pR->y()), QString::number(pR->z())), dim});
        QStringList exits;
        for (const int direction : {DIR_NORTH, DIR_NORTHEAST, DIR_EAST, DIR_SOUTHEAST, DIR_SOUTH, DIR_SOUTHWEST, DIR_WEST, DIR_NORTHWEST, DIR_IN, DIR_OUT}) {
            if (pR->getExit(direction) > 0) {
                exits.append(TRoom::dirCodeToShortString(direction));
            }
        }
        const QMap<QString, int>& specialExits = pR->getSpecialExits();
        for (auto it = specialExits.cbegin(); it != specialExits.cend(); ++it) {
            if (it.value() > 0) {
                // Quoted where it has spaces, so its words do not read as exits of their own
                exits.append(it.key().contains(QLatin1Char(' ')) ? qsl("\"%1\"").arg(it.key()) : it.key());
            }
        }
        if (!exits.isEmpty()) {
            //: The terminal map style's status line, before the list of directions (n e s w...) out of the player's room
            parts.append({tr("exits:") + QLatin1Char(' '), dim});
            parts.append({exits.join(QLatin1Char(' ')) + qsl("  "), bright});
        }
        // As the map shows a staircase up < and down >, each with where it leads
        for (const auto& [direction, stair] : {std::pair{DIR_UP, QLatin1Char('<')}, std::pair{DIR_DOWN, QLatin1Char('>')}}) {
            const int destinationId = pR->getExit(direction);
            if (destinationId <= 0) {
                continue;
            }
            const TRoom* pDestination = mpMap->mpRoomDB->getRoom(destinationId);
            parts.append({QString(stair) + QLatin1Char(' '), bright});
            parts.append({(pDestination && !pDestination->name.isEmpty() ? pDestination->name : QString::number(destinationId)) + qsl("  "), dim});
        }
    }
    if (const TRoom* pR = mpMap->mpRoomDB->getRoom(mHoveredRoomId); pR && mHoveredRoomId != playerRoomId) {
        //: The terminal map style's status line: the room under the mouse pointer - its ID, then its name if it has one
        parts.append({tr("cursor: room %1 %2").arg(QString::number(mHoveredRoomId), pR->name).trimmed() + QLatin1Char(' '), dim});
    }
    return parts;
}

void ModernGLWidget::paintStatusLine(QPainter& painter)
{
    const QRect area = statusLineRect();
    if (area.isEmpty()) {
        return;
    }
    const QList<StatusLinePart> parts = statusLineParts();
    const QColor ink = mapStyle().ink.isValid() ? mapStyle().ink : ExitAppearance::contrastColor(backgroundColor());
    // A shade lighter than the screen, as a terminal program's status bar
    const QColor screen = backgroundColor();
    const QColor band =
            QColor::fromRgbF(screen.redF() + (ink.redF() - screen.redF()) * 0.15f, screen.greenF() + (ink.greenF() - screen.greenF()) * 0.15f, screen.blueF() + (ink.blueF() - screen.blueF()) * 0.15f);
    painter.save();
    painter.fillRect(area, band);
    painter.setFont(statusLineFont(mapStyle()));
    const QFontMetrics metrics(painter.font());
    const QRect text = area.adjusted(8, 0, -8, 0);
    int x = text.left();
    for (const StatusLinePart& part : parts) {
        const int room = text.right() - x;
        const QString shown = metrics.elidedText(part.text, Qt::ElideRight, room);
        painter.setPen(part.color);
        painter.drawText(QRect(x, text.top(), room, text.height()), Qt::AlignLeft | Qt::AlignVCenter, shown);
        x += metrics.horizontalAdvance(shown);
        if (shown != part.text) {
            break;
        }
    }
    // A terminal's cursor, waiting at the end of the line
    const int cursorWidth = metrics.horizontalAdvance(QLatin1Char('M'));
    if (x + cursorWidth <= text.right()) {
        painter.fillRect(QRect(x, text.top() + 3, cursorWidth, text.height() - 6), mapStyle().roomColor(mpHost->mLightGreen_2));
    }
    painter.restore();
}

namespace {
QString signedLevel(const int level)
{
    return level > 0 ? qsl("+%1").arg(level) : QString::number(level);
}
} // namespace

void ModernGLWidget::paintScannerOverlay(QPainter& painter, const int top)
{
    if (!mapStyle().scannerOverlay || !mpMap || !mpMap->mpRoomDB) {
        return;
    }
    const TArea* pArea = mpMap->mpRoomDB->getArea(mAID);
    if (!pArea) {
        return;
    }
    const QColor panel = mapStyle().infoBackgroundColor(mpHost->mMapInfoBg);
    // A profile's own info box color may be light, where the style's glowing ink would not read
    const bool ownPanel = panel.isValid() && panel == mpHost->mMapInfoBg && panel.alpha() > 127;
    const QColor ink = mapStyle().ink.isValid() ? mapStyle().ink : ExitAppearance::contrastColor(backgroundColor());
    const QColor text = ownPanel ? ExitAppearance::contrastColor(panel) : ink.lighter(115);
    QColor dimText = text;
    dimText.setAlphaF(0.65f);
    QColor bracket = text;
    bracket.setAlphaF(0.45f);
    constexpr int margin = 12;
    constexpr int leg = 18;
    // The top legs fall in the map info box's 10px top padding, above its text
    constexpr int bracketInset = 4;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(bracket, 1.5));
    const QRectF frame = QRectF(rect()).adjusted(bracketInset, bracketInset, -bracketInset, -bracketInset);
    for (const QPointF& corner : {frame.topLeft(), frame.topRight(), frame.bottomLeft(), frame.bottomRight()}) {
        // Each leg runs from the corner toward the middle
        const qreal across = corner.x() < frame.center().x() ? leg : -leg;
        const qreal down = corner.y() < frame.center().y() ? leg : -leg;
        painter.drawPolyline(QPolygonF({corner + QPointF(across, 0.0), corner, corner + QPointF(0.0, down)}));
    }

    QFont font(mapStyle().labelFontFamily);
    font.setStyleHint(QFont::Monospace);
    font.setPixelSize(11);
    font.setWeight(QFont::Medium);
    font.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);
    painter.setFont(font);
    const QFontMetrics metrics(font);
    const int left = margin + 8;
    const int textWidth = width() - 2 * left;
    int baseline = top + margin + 12;
    const QString areaName = mpMap->mpRoomDB->getAreaNamesMap().value(mAID);
    //: The 3D map's readout in the Hologram style, styled as a scanner's display, naming the area shown, which follows; keep it short
    const QString scan = metrics.elidedText(tr("SCAN // %1").arg(areaName.toUpper()), Qt::ElideRight, textWidth);
    //: The 3D map's readout in the Hologram style, below the area's name: the level being viewed (%1), the area's lowest and highest levels (%2 and %3, as -1 and +3) and how many rooms it has
    const QString levels = metrics.elidedText(
            tr("Z %1   LEVELS %2 … %3   %n ROOM(S)", nullptr, static_cast<int>(pArea->getAreaRooms().size())).arg(signedLevel(mMapCenterZ), signedLevel(pArea->min_z), signedLevel(pArea->max_z)),
            Qt::ElideRight,
            textWidth);
    // So that it reads over a crowded map
    if (panel.isValid()) {
        constexpr int pad = 4;
        const int panelWidth = std::max(metrics.horizontalAdvance(scan), metrics.horizontalAdvance(levels)) + 2 * pad;
        const int panelHeight = 2 * metrics.lineSpacing() + 4 + 2 * pad;
        painter.fillRect(QRect(left - pad, baseline - metrics.ascent() - pad, panelWidth, panelHeight), panel);
    }
    painter.setPen(text);
    painter.drawText(left, baseline, scan);
    baseline += metrics.lineSpacing() + 4;
    painter.setPen(dimText);
    painter.drawText(left, baseline, levels);
    painter.restore();
}

void ModernGLWidget::turnNorthUp()
{
    const QVector3D position = mCameraController.getPosition();
    mCameraController.setOrientation(position.y(), CameraController::scmNorthUpAzimuth, 0.0f);
    emitCameraControls();
    update();
}

void ModernGLWidget::paintCompass(QPainter& painter)
{
    const QRect area = compassRect();
    if (area.isEmpty()) {
        return;
    }
    // North as the screen shows it, from the view's center
    const QVector3D target = mCameraController.getTarget();
    const std::optional<QPointF> from = mCameraController.pixelForPoint(target);
    const std::optional<QPointF> to = mCameraController.pixelForPoint(target + QVector3D(0.0f, 1.0f, 0.0f));
    QLineF north(QPointF(), QPointF(0.0, -1.0));
    if (from && to && QLineF(*from, *to).length() > 1e-3) {
        north = QLineF(*from, *to);
    }
    const qreal angle = QLineF(QPointF(), QPointF(0.0, -1.0)).angleTo(north);

    const MapStyle& style = mapStyle();
    const QColor contrast = ExitAppearance::contrastColor(backgroundColor());
    QColor face = backgroundColor();
    face.setAlpha(200);
    if (style.compassFace.isValid()) {
        face = style.compassFace;
    }
    const QColor rim = style.compassRim.isValid() ? style.compassRim : contrast;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(QRectF(area).center());
    const qreal radius = area.width() / 2.0;
    if (style.compass == MapStyle::Compass::Arrow) {
        // The N stays upright beyond the arrow's head, wherever that points
        const QLineF toNorth = QLineF::fromPolar(radius * 0.55, 90.0 + angle);
        const QPointF head = toNorth.p2();
        const QPointF tail = -head;
        const QLineF barb = QLineF::fromPolar(radius * 0.3, 90.0 + angle + 180.0);
        QPainterPath arrow(tail);
        arrow.lineTo(head);
        for (const qreal spread : {-25.0, 25.0}) {
            QLineF side = barb;
            side.setAngle(barb.angle() + spread);
            arrow.moveTo(head);
            arrow.lineTo(head + side.p2());
        }
        QFont font = style.labelFont(QFont());
        font.setItalic(true);
        font.setBold(false);
        font.setPixelSize(qRound(radius * 0.6));
        const QPointF letter = QLineF::fromPolar(radius * 0.85, 90.0 + angle).p2();
        const QRectF letterBox = QFontMetricsF(font).tightBoundingRect(qsl("N"));
        QPainterPath north;
        north.addText(letter - letterBox.center(), font, qsl("N"));
        // Haloed in the paper, so that they read over a busy map
        QColor halo = backgroundColor();
        halo.setAlpha(200);
        painter.setBrush(Qt::NoBrush);
        painter.strokePath(arrow, QPen(halo, 4.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.strokePath(north, QPen(halo, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.strokePath(arrow, QPen(rim, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.fillPath(north, rim);
        painter.restore();
        return;
    }
    painter.setPen(QPen(rim, 1.5));
    painter.setBrush(face);
    painter.drawEllipse(QPointF(), radius, radius);
    // QLineF angles run counterclockwise, QPainter's rotation clockwise
    painter.rotate(-angle);
    const qreal needle = radius * 0.7;
    const qreal halfWidth = radius * 0.22;
    painter.setPen(Qt::NoPen);
    painter.setBrush(style.compassNeedle.isValid() ? style.compassNeedle : QColor(220, 40, 40));
    painter.drawPolygon(QPolygonF({QPointF(0.0, -needle), QPointF(halfWidth, 0.0), QPointF(-halfWidth, 0.0)}));
    painter.setBrush(rim);
    painter.drawPolygon(QPolygonF({QPointF(0.0, needle), QPointF(halfWidth, 0.0), QPointF(-halfWidth, 0.0)}));
    painter.restore();
}

void ModernGLWidget::paintScaleBar(QPainter& painter)
{
    const MapStyle& style = mapStyle();
    if (!style.scaleBar || cameraFixedByGridMode()) {
        return;
    }
    const QVector3D target = mCameraController.getTarget();
    const std::optional<QPointF> from = mCameraController.pixelForPoint(target);
    // Across the screen, as a map axis foreshortens once the view is tilted and turned
    const std::optional<QPointF> to = mCameraController.pixelForPoint(target + mCameraController.screenRight());
    if (!from || !to) {
        return;
    }
    const qreal pixelsPerRoom = QLineF(*from, *to).length();
    const int rooms = MapDecals::scaleBarRooms(pixelsPerRoom, 60.0, 240.0);
    constexpr int margin = 16;
    const qreal length = rooms * pixelsPerRoom;
    if (!rooms || length + 2 * margin > width() / 2.0) {
        return;
    }
    const QColor ink = style.exitColor(ExitAppearance::contrastColor(backgroundColor()));
    QFont font = sheetFont();
    font.setItalic(style.labelItalic);
    const QFontMetrics metrics(font);
    const qreal y = height() - statusLineRect().height() - margin;
    const qreal left = margin;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath bar(QPointF(left, y));
    bar.lineTo(left + length, y);
    for (const qreal x : {left, left + length}) {
        bar.moveTo(x, y - 5.0);
        bar.lineTo(x, y + 1.0);
    }
    //: Above the 3D map's scale bar, how many rooms' spacing the bar spans
    const QString text = tr("%n rooms", nullptr, rooms);
    QPainterPath label;
    label.addText(QPointF(left, y - 8.0 - metrics.descent()), font, text);
    // Haloed in the paper, so that it reads over a busy map
    QColor halo = backgroundColor();
    halo.setAlpha(200);
    painter.strokePath(bar, QPen(halo, 4.0, Qt::SolidLine, Qt::RoundCap));
    painter.strokePath(label, QPen(halo, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.strokePath(bar, QPen(ink, 1.4, Qt::SolidLine, Qt::RoundCap));
    painter.fillPath(label, ink);
    painter.restore();
}

void ModernGLWidget::paintVignette(QPainter& painter)
{
    if (!mapStyle().postEffects.testFlag(MapStyle::PostEffect::Vignette)) {
        return;
    }
    const QRectF view = rect();
    const qreal reach = std::hypot(view.width(), view.height()) / 2.0;
    QRadialGradient gradient(view.center(), reach);
    QColor edge = mapStyle().ink.isValid() ? mapStyle().ink : QColor(Qt::black);
    edge.setAlpha(0);
    gradient.setColorAt(0.55, edge);
    edge.setAlpha(46);
    gradient.setColorAt(1.0, edge);
    painter.fillRect(view, gradient);
}

void ModernGLWidget::paintPlayerNote(QPainter& painter)
{
    const MapStyle& style = mapStyle();
    if (!style.playerNote) {
        return;
    }
    const TRoom* pR = mpMap->mpRoomDB->getRoom(mpMap->mRoomIdHash.value(mpMap->mProfileName));
    if (!pR || pR->isHidden() || pR->getArea() != mAID || !levelShown(pR->z())) {
        return;
    }
    const float roomSize = 2.0f / scale;
    const QVector3D roomTop(static_cast<float>(pR->x()), static_cast<float>(pR->y()), static_cast<float>(pR->z()) + 1.0f / scale / zFlattening);
    const std::optional<QPointF> center = mCameraController.pixelForPoint(roomTop);
    const std::optional<QPointF> rim = mCameraController.pixelForPoint(roomTop + mCameraController.screenRight() * (roomSize / 2.0f));
    if (!center || !rim) {
        return;
    }
    QFont font = sheetFont();
    font.setItalic(style.labelItalic);
    font.setPixelSize(15);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal reach = QLineF(*center, *rim).length();
    //: Written beside the player's room on the 3D map in styles drawn as a sketch
    const QString note = tr("you are here");
    const QPointF at = *center + QPointF(reach + 6.0, -reach - 2.0);
    // Haloed in the paper, so that it reads over the lines and washes it lies on
    QPainterPath path;
    path.addText(at, font, note);
    QColor halo = backgroundColor();
    halo.setAlpha(220);
    painter.strokePath(path, QPen(halo, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.fillPath(path, style.playerRoomColor());
    painter.restore();
}

QFont ModernGLWidget::sheetFont() const
{
    QFont font = mapStyle().labelFont(mpMap->mMapSymbolFont);
    font.setBold(false);
    font.setItalic(false);
    font.setPixelSize(12);
    return font;
}

QRect ModernGLWidget::paintTitleBlock(QPainter& painter, const TArea& area, const int top)
{
    const MapStyle& style = mapStyle();
    if (!style.titleBlock) {
        return QRect();
    }
    const QFont font = sheetFont();
    const QFontMetrics metrics(font);
    constexpr int padding = 8;
    constexpr int margin = 12;
    const QString levelLine = MapDecals::titleLevelLine(mMapCenterZ, area.zLevels);
    const QRect compass = compassRect();
    const int right = compass.isEmpty() ? width() - margin : compass.left() - margin;
    const int rowHeight = metrics.height() + padding;
    const int widest = right - margin;
    const QString areaName = metrics.elidedText(mpMap->mpRoomDB->getAreaNamesMap().value(mAID), Qt::ElideRight, widest - 2 * padding);
    const int blockWidth = qMax(metrics.horizontalAdvance(areaName), metrics.horizontalAdvance(levelLine)) + 2 * padding;
    // A view too small to spare the room for it has none
    const QRect block(right - blockWidth, height() - margin - 2 * rowHeight, blockWidth, 2 * rowHeight);
    if (blockWidth > widest || 2 * rowHeight > height() / 3 || block.top() < top) {
        return QRect();
    }
    const QColor ink = style.exitColor(mpHost->mFgColor_2);
    QColor paper = backgroundColor();
    paper.setAlpha(220);
    painter.save();
    painter.setFont(font);
    painter.setPen(QPen(ink, 1.0));
    painter.setBrush(paper);
    painter.drawRect(block);
    painter.drawLine(block.left(), block.top() + rowHeight, block.right(), block.top() + rowHeight);
    const QRect nameRow(block.left() + padding, block.top(), block.width() - 2 * padding, rowHeight);
    painter.drawText(nameRow, Qt::AlignLeft | Qt::AlignVCenter, areaName);
    painter.drawText(nameRow.translated(0, rowHeight), Qt::AlignLeft | Qt::AlignVCenter, levelLine);
    painter.restore();
    return block;
}

void ModernGLWidget::paintLevelCallouts(QPainter& painter, const TArea& area, const int top, const QRect& titleBlock)
{
    const MapStyle& style = mapStyle();
    if (!style.levelCallouts || cameraFixedByGridMode()) {
        return;
    }
    const QRectF view = QRectF(rect()).adjusted(0.0, top, 0.0, 0.0);
    const QRect compass = compassRect();
    const QMatrix4x4 toClip = mCameraController.getProjectionMatrix() * mCameraController.getViewMatrix() * mCameraController.getModelMatrix();
    // Each shown level's room furthest right on screen, among those not under what is painted over the map
    struct Level
    {
        std::optional<QPointF> rightmost;
        int rooms = 0;
    };
    QMap<int, Level> levels;
    for (const int roomId : area.getAreaRooms()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (!pR || pR->isHidden() || !levelShown(pR->z())) {
            continue;
        }
        Level& level = levels[pR->z()];
        ++level.rooms;
        const QVector4D clip = toClip * QVector4D(static_cast<float>(pR->x()), static_cast<float>(pR->y()), static_cast<float>(pR->z()), 1.0f);
        if (clip.w() <= 0.0f) {
            continue;
        }
        const QPointF pixel((clip.x() / clip.w() + 1.0f) / 2.0f * static_cast<float>(width()), (1.0f - clip.y() / clip.w()) / 2.0f * static_cast<float>(height()));
        if ((!level.rightmost || pixel.x() > level.rightmost->x()) && view.contains(pixel) && !QRectF(compass).contains(pixel) && !QRectF(titleBlock).contains(pixel)) {
            level.rightmost = pixel;
        }
    }
    // The callouts stand clear of the level shown, where they can
    qreal rightmost = 0.0;
    if (const auto viewed = levels.constFind(mMapCenterZ); viewed != levels.cend()) {
        if (viewed->rightmost) {
            rightmost = viewed->rightmost->x();
        }
        levels.erase(viewed);
    }
    QList<int> pointedAt;
    for (auto level = levels.cbegin(); level != levels.cend(); ++level) {
        if (level->rightmost) {
            pointedAt.append(level.key());
        }
    }
    if (pointedAt.isEmpty()) {
        return;
    }

    const QFont font = sheetFont();
    const QFontMetrics metrics(font);
    constexpr int margin = 12;
    constexpr int gap = 28;
    const qreal lineHeight = metrics.height() + 4;
    const qreal highest = top + margin + lineHeight / 2.0;
    const qreal lowest = (titleBlock.isEmpty() ? (compass.isEmpty() ? height() : compass.top()) : titleBlock.top()) - margin - lineHeight / 2.0;
    // As many as the view has room for, and no more than can be told apart, the furthest from the shown level left out
    constexpr int mostCallouts = 8;
    const int fit = lowest < highest ? 0 : static_cast<int>((lowest - highest) / lineHeight) + 1;
    const QList<int> named = MapDecals::calloutLevels(pointedAt, mMapCenterZ, qMin(mostCallouts, fit));
    if (named.isEmpty()) {
        return;
    }

    struct Callout
    {
        QPointF anchor;
        QString text;
    };
    QList<Callout> callouts;
    int widestText = 0;
    QList<qreal> wanted;
    for (const int z : named) {
        const Level& level = levels.value(z);
        callouts.append({*level.rightmost, MapDecals::levelCallout(z, level.rooms)});
        widestText = qMax(widestText, metrics.horizontalAdvance(callouts.constLast().text));
        rightmost = qMax(rightmost, level.rightmost->x());
        wanted.append(level.rightmost->y());
    }
    const qreal textLeft = qMin(rightmost + gap, static_cast<qreal>(width() - margin - widestText));
    const QList<qreal> placed = MapDecals::spreadCallouts(wanted, lineHeight, highest, lowest);

    const QColor ink = style.exitColor(mpHost->mFgColor_2);
    QColor leader = ink;
    leader.setAlpha(170);
    QColor paper = backgroundColor();
    paper.setAlpha(200);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(font);
    for (qsizetype i = 0; i < callouts.size(); ++i) {
        const Callout& callout = callouts.at(i);
        const QPointF end(textLeft - 6.0, placed.at(i));
        // Dashed, so that a leader running over the map does not read as an exit. None from a room the callouts,
        // pushed against the view's edge, already stand over
        if (callout.anchor.x() < end.x()) {
            painter.setPen(QPen(leader, 1.0, Qt::DashLine));
            painter.drawLine(callout.anchor, end);
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(ink);
        painter.drawEllipse(callout.anchor, 2.5, 2.5);
        const QRectF textRect(textLeft - 2.0, end.y() - lineHeight / 2.0, metrics.horizontalAdvance(callout.text) + 4.0, lineHeight);
        painter.setBrush(paper);
        painter.drawRect(textRect);
        painter.setPen(ink);
        painter.drawText(textRect, Qt::AlignCenter, callout.text);
    }
    painter.restore();
}

QList<ModernGLWidget::LegendEntry> ModernGLWidget::lineLegend(const TArea& area) const
{
    const MapStyle& style = mapStyle();
    if (!style.lineLegend || !style.environmentLines) {
        return {};
    }
    // Lines by environment, counted from each end
    QHash<int, int> lines;
    bool mixed = false;
    std::array<bool, 4> doors{};
    for (const int roomId : area.getAreaRooms()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (!pR || pR->isHidden() || pR->z() != mMapCenterZ) {
            continue;
        }
        // Doors as ExitScene draws them, on the room's drawn compass exits and stubs
        const auto door = [pR, &doors](const int direction) {
            const int status = pR->doors.value(TRoom::dirCodeToShortString(direction));
            if (status > 0 && status < static_cast<int>(doors.size())) {
                doors[status] = true;
            }
        };
        for (int direction = DIR_NORTH; direction <= DIR_SOUTHWEST; ++direction) {
            if (pR->exitStubs.contains(direction)) {
                door(direction);
            }
            const TRoom* pTo = RoomAppearance::drawnExit(*mpMap, *pR, direction);
            if (!pTo) {
                continue;
            }
            door(direction);
            if (pTo->getArea() != mAID || pTo->z() != mMapCenterZ) {
                continue;
            }
            if (pTo->environment == pR->environment) {
                ++lines[pR->environment];
            } else {
                mixed = true;
            }
        }
    }

    // Kinds of ground, with nothing for an environment the map does not define
    struct Ground
    {
        std::optional<EnvironmentKit::Kit> kit;
        int lines = 0;
        int environment = 0;
        int mostLines = 0;
        QColor color;
    };
    QList<Ground> grounds;
    const QHash<int, EnvironmentKit::Kit> named = EnvironmentKit::stored(mpMap->mUserData);
    for (auto it = lines.cbegin(); it != lines.cend(); ++it) {
        const QColor environmentColor = RoomAppearance::environmentColor(*mpMap, *mpHost, it.key());
        const std::optional<EnvironmentKit::Kit> kit = EnvironmentKit::forDefinedEnvironment(named, *mpMap, it.key(), environmentColor);
        auto ground = std::find_if(grounds.begin(), grounds.end(), [&kit](const Ground& candidate) {
            return candidate.kit == kit;
        });
        if (ground == grounds.end()) {
            grounds.append({kit});
            ground = std::prev(grounds.end());
        }
        ground->lines += it.value();
        // The same one whichever order the hash lists them in
        if (it.value() > ground->mostLines || (it.value() == ground->mostLines && it.key() < ground->environment)) {
            ground->mostLines = it.value();
            ground->environment = it.key();
            ground->color = style.ringColor(environmentColor, mpHost->mBgColor_2);
        }
    }
    std::sort(grounds.begin(), grounds.end(), [](const Ground& a, const Ground& b) {
        return a.lines != b.lines ? a.lines > b.lines : a.environment < b.environment;
    });

    QList<LegendEntry> entries;
    for (const Ground& ground : std::as_const(grounds)) {
        QString text;
        switch (ground.kit.value_or(EnvironmentKit::Kit::Plain)) {
        case EnvironmentKit::Kit::Plain:
            text = ground.kit
                           //: In the legend of the 3D map's transit style, the lines between rooms on open ground, such as fields or plains
                           ? tr("open ground")
                           //: In the legend of the 3D map's transit style, the lines between rooms whose environment the map does not define
                           : tr("other");
            break;
        case EnvironmentKit::Kit::Water:
            //: In the legend of the 3D map's transit style, the lines between rooms on water
            text = tr("water");
            break;
        case EnvironmentKit::Kit::Road:
            //: In the legend of the 3D map's transit style, the lines between rooms on a road or street
            text = tr("road");
            break;
        case EnvironmentKit::Kit::Forest:
            //: In the legend of the 3D map's transit style, the lines between rooms in a forest
            text = tr("forest");
            break;
        case EnvironmentKit::Kit::Building:
            //: In the legend of the 3D map's transit style, the lines between rooms inside a building
            text = tr("building");
            break;
        }
        entries.append({text, ground.color});
    }
    if (mixed) {
        //: In the legend of the 3D map's transit style, the gray lines between rooms of two different environments
        entries.append({tr("mixed"), style.mixedLineColor.isValid() ? style.mixedLineColor : style.exitColor(mpHost->mFgColor_2)});
    }
    const QStringList doorNames{QString(),
                                //: In the legend of the 3D map's transit style, the bar across a line for an open door
                                tr("open door"),
                                //: In the legend of the 3D map's transit style, the bar across a line for a closed door
                                tr("closed door"),
                                //: In the legend of the 3D map's transit style, the bar across a line for a locked door
                                tr("locked door")};
    for (int status = 1; status < static_cast<int>(doors.size()); ++status) {
        if (doors[status]) {
            entries.append({doorNames.at(status), ExitAppearance::doorColor(status), status});
        }
    }
    return entries;
}

namespace {
constexpr int scmLegendMargin = 12;
constexpr int scmLegendPadding = 8;
constexpr int scmLegendSwatch = 24;

int widestText(const QStringList& texts, const QFontMetrics& metrics)
{
    int widest = 0;
    for (const QString& text : texts) {
        widest = qMax(widest, metrics.horizontalAdvance(text));
    }
    return widest;
}
} // namespace

QRect ModernGLWidget::lineLegendRect(const TArea& area, const int top) const
{
    return lineLegendRect(lineLegend(area), top);
}

QRect ModernGLWidget::lineLegendRect(const QList<LegendEntry>& entries, const int top) const
{
    QStringList texts;
    for (const LegendEntry& entry : entries) {
        texts.append(entry.text);
    }
    if (texts.isEmpty()) {
        return QRect();
    }
    const QFontMetrics metrics(sheetFont());
    const int rowHeight = metrics.height() + 4;
    const QRect box(scmLegendMargin, top + scmLegendMargin, 3 * scmLegendPadding + scmLegendSwatch + widestText(texts, metrics), 2 * scmLegendPadding + rowHeight * static_cast<int>(texts.size()));
    // A view too small to spare the room for it has none
    if (box.right() > width() / 2 || box.bottom() > height() - scmLegendMargin) {
        return QRect();
    }
    return box;
}

void ModernGLWidget::paintLineLegend(QPainter& painter, const TArea& area, const int top)
{
    const QList<LegendEntry> entries = lineLegend(area);
    const QRect box = lineLegendRect(entries, top);
    if (box.isEmpty()) {
        return;
    }
    const MapStyle& style = mapStyle();
    const QFont font = sheetFont();
    const QFontMetrics metrics(font);
    constexpr int padding = scmLegendPadding;
    constexpr int swatch = scmLegendSwatch;
    const int rowHeight = metrics.height() + 4;
    const int widest = box.width() - 3 * padding - swatch;
    const QColor ink = style.exitColor(mpHost->mFgColor_2);
    const QColor mixedLine = style.mixedLineColor.isValid() ? style.mixedLineColor : ink;
    QColor paper = backgroundColor();
    paper.setAlpha(215);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(font);
    painter.setPen(Qt::NoPen);
    painter.setBrush(paper);
    painter.drawRoundedRect(box, 6, 6);
    for (qsizetype i = 0; i < entries.size(); ++i) {
        const LegendEntry& entry = entries.at(i);
        const qreal middle = box.top() + padding + rowHeight * (i + 0.5);
        const QPointF from(box.left() + padding, middle);
        const QPointF to(from.x() + swatch, middle);
        painter.setPen(QPen(entry.doorStatus ? mixedLine : entry.color, 5.0, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(from, to);
        if (entry.doorStatus) {
            const QPointF center = (from + to) / 2.0;
            painter.setPen(QPen(entry.color, 3.0, Qt::SolidLine, Qt::FlatCap));
            painter.drawLine(center - QPointF(0.0, 6.0), center + QPointF(0.0, 6.0));
        }
        painter.setPen(ink);
        painter.drawText(QRectF(to.x() + padding, middle - rowHeight / 2.0, widest + 1, rowHeight), Qt::AlignLeft | Qt::AlignVCenter, entry.text);
    }
    painter.restore();
}

std::pair<ModernGLWidget::PlatformShaft, ModernGLWidget::PlatformShaft> ModernGLWidget::levelPlatforms(const TArea& area, const int top) const
{
    std::pair<PlatformShaft, PlatformShaft> shafts;
    const MapStyle& style = mapStyle();
    if (!style.levelPlatforms) {
        return shafts;
    }
    struct Level
    {
        int rooms = 0;
        QHash<int, int> environments;
    };
    QMap<int, Level> levels;
    // On the viewed level and the view, the stairs up and down nearest the view's middle
    struct Stair
    {
        int roomId = 0;
        QPointF pixel;
        qreal distance = std::numeric_limits<qreal>::max();
    };
    Stair up;
    Stair down;
    const QPointF middle(width() / 2.0, height() / 2.0);
    const QRectF view = QRectF(rect()).adjusted(0.0, top, 0.0, 0.0);
    const float roomSize = 2.0f / scale;
    const float roomHeight = roomSize / zFlattening;
    // The player's level has a platform even past the levels shown, as nothing else would show where the player is
    const TRoom* pPlayerRoom = mpMap->mpRoomDB->getRoom(mpMap->mRoomIdHash.value(mpMap->mProfileName));
    const std::optional<int> playerLevel =
            pPlayerRoom && pPlayerRoom->getArea() == mAID && !pPlayerRoom->isHidden() && pPlayerRoom->z() != mMapCenterZ ? std::optional<int>(pPlayerRoom->z()) : std::nullopt;
    // The viewed level's stations in the view, as circles on the screen, for the platforms to stand clear of
    QList<QRectF> stations;
    for (const int roomId : area.getAreaRooms()) {
        const TRoom* pR = mpMap->mpRoomDB->getRoom(roomId);
        if (!pR || pR->isHidden() || (!levelInRange(pR->z()) && pR->z() != playerLevel)) {
            continue;
        }
        if (pR->z() != mMapCenterZ) {
            Level& level = levels[pR->z()];
            ++level.rooms;
            ++level.environments[pR->environment];
            continue;
        }
        const QVector3D roomTop(static_cast<float>(pR->x()), static_cast<float>(pR->y()), static_cast<float>(pR->z()) + roomHeight / 2.0f);
        const std::optional<QPointF> center = mCameraController.pixelForPoint(roomTop);
        const std::optional<QPointF> rim = mCameraController.pixelForPoint(roomTop + mCameraController.screenRight() * (roomSize / 2.0f));
        if (!center || !rim || !view.contains(*center)) {
            continue;
        }
        const qreal radius = QLineF(*center, *rim).length();
        stations.append(QRectF(*center - QPointF(radius, radius), QSizeF(2.0 * radius, 2.0 * radius)));
        for (const int direction : {DIR_UP, DIR_DOWN}) {
            const TRoom* pTo = mpMap->mpRoomDB->getRoom(pR->getExit(direction));
            if (!pTo || pTo->getArea() != mAID || pTo->isHidden() || pTo->z() == mMapCenterZ || (pTo->z() > mMapCenterZ) != (direction == DIR_UP)) {
                continue;
            }
            Stair& stair = direction == DIR_UP ? up : down;
            const qreal distance = QLineF(*center, middle).length();
            if (distance < stair.distance || (distance == stair.distance && roomId < stair.roomId)) {
                stair = {roomId, *center, distance};
            }
        }
    }
    if (levels.isEmpty()) {
        return shafts;
    }

    // The rooms a stair reaches, the first on each level, going on up or down from each
    const auto reached = [this](const int fromRoomId, const int direction) {
        QHash<int, QString> names;
        QSet<int> seen{fromRoomId};
        const TRoom* pR = mpMap->mpRoomDB->getRoom(fromRoomId);
        while (pR) {
            const int next = pR->getExit(direction);
            if (next <= 0 || seen.contains(next)) {
                break;
            }
            seen.insert(next);
            pR = mpMap->mpRoomDB->getRoom(next);
            if (!pR || pR->getArea() != mAID) {
                break;
            }
            if (!names.contains(pR->z())) {
                names.insert(pR->z(), pR->name);
            }
        }
        return names;
    };

    QFont font = sheetFont();
    font.setBold(true);
    const QFontMetrics metrics(font);
    constexpr int margin = 12;
    constexpr int pillHeight = 26;
    constexpr int spacing = 38;
    constexpr int mostPlatforms = 8;
    QList<int> named = MapDecals::calloutLevels(levels.keys(), mMapCenterZ, mostPlatforms);
    if (playerLevel && !named.contains(*playerLevel)) {
        // In place of the farthest; named runs from the highest level down
        if (std::abs(named.constFirst() - mMapCenterZ) > std::abs(named.constLast() - mMapCenterZ)) {
            named.removeFirst();
        } else {
            named.removeLast();
        }
        named.append(*playerLevel);
        std::sort(named.begin(), named.end(), std::greater<int>());
    }
    const qreal highest = top + margin + pillHeight / 2.0;
    const qreal lowest = (compassRect().isEmpty() ? height() - statusLineRect().height() : compassRect().top()) - margin - pillHeight / 2.0;
    const QRectF legend = lineLegendRect(area, top);

    for (const bool above : {true, false}) {
        PlatformShaft& shaft = above ? shafts.first : shafts.second;
        const Stair& stair = above ? up : down;
        QList<int> side;
        for (const int z : named) {
            if ((z > mMapCenterZ) == above) {
                side.append(z);
            }
        }
        if (side.isEmpty()) {
            continue;
        }
        // A stair with no room past it for a platform is left out, so that none is drawn behind its stair
        if (stair.roomId && (above ? stair.pixel.y() - highest : lowest - stair.pixel.y()) >= spacing / 2.0) {
            shaft.stair = stair.pixel;
        }
        const qreal stairY = shaft.stair ? shaft.stair->y() : (highest + lowest) / 2.0;
        // As many as fit on their side of the stair, the farthest left out but for the player's
        const int fit = qMax(1, static_cast<int>(((above ? stairY - highest : lowest - stairY) - spacing / 2.0) / spacing) + 1);
        while (side.size() > fit) {
            qsizetype farthest = above ? 0 : side.size() - 1;
            if (side.at(farthest) == playerLevel) {
                farthest += above ? 1 : -1;
            }
            side.removeAt(farthest);
        }
        const QHash<int, QString> names = shaft.stair ? reached(stair.roomId, above ? DIR_UP : DIR_DOWN) : QHash<int, QString>();
        int widestLabel = 0;
        int widestPill = 0;
        for (const int z : std::as_const(side)) {
            const Level& level = levels.value(z);
            LevelPlatform platform;
            platform.level = z;
            platform.rooms = level.rooms;
            platform.label = MapDecals::levelName(z);
            if (const QString name = names.value(z); !name.isEmpty()) {
                platform.label = qsl("%1 %2").arg(platform.label, metrics.elidedText(name, Qt::ElideRight, 120));
            }
            int environment = 0;
            int most = 0;
            for (auto it = level.environments.cbegin(); it != level.environments.cend(); ++it) {
                if (it.value() > most || (it.value() == most && it.key() < environment)) {
                    most = it.value();
                    environment = it.key();
                }
            }
            platform.lineColor = style.ringColor(RoomAppearance::environmentColor(*mpMap, *mpHost, environment), mpHost->mBgColor_2);
            platform.stations = qMin(level.rooms, scmPlatformStations);
            if (level.rooms > scmPlatformStations) {
                platform.moreWidth = metrics.horizontalAdvance(qsl("+%1").arg(level.rooms - scmPlatformStations)) + 6.0;
            }
            widestPill = qMax(widestPill, qCeil(2 * pillHeight + (platform.stations - 1) * scmPlatformStationGap + platform.moreWidth));
            widestLabel = qMax(widestLabel, metrics.horizontalAdvance(platform.label));
            shaft.platforms.append(platform);
        }
        widestPill = qMax(widestPill, 3 * pillHeight);
        // Over the stair where the view has room for the pills and their names, else as near it as it has
        const qreal leftmost = margin + widestLabel + 8 + widestPill / 2.0;
        const qreal rightmost = width() - margin - widestPill / 2.0;
        const qreal wantedX = shaft.stair ? shaft.stair->x() : rightmost;
        shaft.x = rightmost < leftmost ? rightmost : std::clamp(wantedX, leftmost, rightmost);
        const qreal count = static_cast<qreal>(shaft.platforms.size());
        // Up against the top or the bottom of the view, unless the map leaves room past its stations nearer the stair
        qreal anchor = above ? highest + count * spacing : lowest - count * spacing;
        if (shaft.stair) {
            const qreal left = shaft.x - widestPill / 2.0 - 8.0 - widestLabel;
            const qreal right = shaft.x + widestPill / 2.0;
            qreal clear = stairY;
            for (const QRectF& station : std::as_const(stations)) {
                if (station.right() >= left && station.left() <= right) {
                    clear = above ? qMin(clear, station.top()) : qMax(clear, station.bottom());
                }
            }
            const qreal beyond = above ? clear - 4.0 + spacing / 2.0 : clear + 4.0 - spacing / 2.0;
            if ((above ? beyond - highest : lowest - beyond) >= count * spacing) {
                anchor = beyond;
            }
        }
        const QList<qreal> placed = MapDecals::stackPlatforms(static_cast<int>(shaft.platforms.size()), anchor, above ? -spacing : spacing, highest, lowest);
        // Moved right of the legend where a platform or its name would lie over it, and the view has the room
        const qreal labelReach = 8.0 + widestLabel + 5.0;
        const bool overLegend = std::any_of(placed.cbegin(), placed.cend(), [&](const qreal y) {
            return QRectF(shaft.x - widestPill / 2.0 - labelReach, y - pillHeight / 2.0, widestPill + labelReach, pillHeight).intersects(legend);
        });
        if (const qreal pastLegend = legend.right() + margin + labelReach + widestPill / 2.0; overLegend && pastLegend <= rightmost) {
            shaft.x = qMax(shaft.x, pastLegend);
        }
        for (qsizetype i = 0; i < shaft.platforms.size(); ++i) {
            shaft.platforms[i].pill = QRectF(shaft.x - widestPill / 2.0, placed.at(i) - pillHeight / 2.0, widestPill, pillHeight);
        }
    }
    return shafts;
}

QPointF ModernGLWidget::LevelPlatform::station(const int index) const
{
    const qreal firstX = pill.center().x() - moreWidth / 2.0 - (stations - 1) * scmPlatformStationGap / 2.0;
    return {firstX + index * scmPlatformStationGap, pill.center().y()};
}

void ModernGLWidget::paintLevelPlatforms(QPainter& painter, const std::pair<PlatformShaft, PlatformShaft>& shafts)
{
    const auto& [above, below] = shafts;
    if (above.platforms.isEmpty() && below.platforms.isEmpty()) {
        return;
    }
    const MapStyle& style = mapStyle();
    const QColor ink = style.exitColor(mpHost->mFgColor_2);
    QFont font = sheetFont();
    font.setBold(true);
    const QFontMetrics metrics(font);
    QColor paper = backgroundColor();
    paper.setAlpha(245);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(font);
    for (const PlatformShaft* shaft : {&above, &below}) {
        if (shaft->platforms.isEmpty()) {
            continue;
        }
        const bool rising = shaft == &above;
        const QRectF nearest = rising ? shaft->platforms.constLast().pill : shaft->platforms.constFirst().pill;
        const QRectF farthest = rising ? shaft->platforms.constFirst().pill : shaft->platforms.constLast().pill;
        QPolygonF line;
        if (shaft->stair) {
            line << *shaft->stair << QPointF(shaft->x, shaft->stair->y() + (rising ? -1.0 : 1.0) * qMin(std::abs(nearest.center().y() - shaft->stair->y()), 8.0));
        }
        line << QPointF(shaft->x, nearest.center().y()) << QPointF(shaft->x, farthest.center().y());
        painter.setPen(QPen(ink, 2.5, Qt::DotLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawPolyline(line);

        for (const LevelPlatform& platform : shaft->platforms) {
            const QRectF& pill = platform.pill;
            painter.setPen(QPen(QColor(200, 200, 200), 1.5));
            painter.setBrush(Qt::white);
            painter.drawRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);
            if (platform.stations > 1) {
                painter.setPen(QPen(platform.lineColor, 4.0, Qt::SolidLine, Qt::RoundCap));
                painter.drawLine(platform.station(0), platform.station(platform.stations - 1));
            }
            painter.setPen(QPen(ink, 2.0));
            painter.setBrush(Qt::white);
            for (int i = 0; i < platform.stations; ++i) {
                painter.drawEllipse(platform.station(i), scmPlatformStationRadius, scmPlatformStationRadius);
            }
            if (platform.moreWidth > 0.0) {
                painter.setPen(QColor(120, 120, 120));
                painter.drawText(QRectF(pill.right() - pill.height() / 2.0 - platform.moreWidth, pill.top(), platform.moreWidth, pill.height()),
                                 Qt::AlignRight | Qt::AlignVCenter,
                                 qsl("+%1").arg(platform.rooms - platform.stations));
            }
            const qreal labelWidth = metrics.horizontalAdvance(platform.label) + 1.0;
            const QRectF labelRect(pill.left() - 8.0 - labelWidth, pill.top(), labelWidth, pill.height());
            painter.setPen(Qt::NoPen);
            painter.setBrush(paper);
            painter.drawRoundedRect(labelRect.adjusted(-5.0, 3.0, 5.0, -3.0), 4.0, 4.0);
            painter.setPen(ink);
            painter.drawText(labelRect, Qt::AlignRight | Qt::AlignVCenter, platform.label);
        }
    }
    painter.restore();
}

void ModernGLWidget::paintPlayerPill(QPainter& painter, const int top, const std::pair<PlatformShaft, PlatformShaft>& shafts)
{
    if (mapStyle().playerMarker != MapStyle::PlayerMarker::Pill || !mpMap || !mpMap->mpRoomDB) {
        return;
    }
    const TRoom* pR = mpMap->mpRoomDB->getRoom(mpMap->mRoomIdHash.value(mpMap->mProfileName));
    if (!pR || pR->getArea() != mAID || pR->isHidden()) {
        return;
    }
    std::optional<QPointF> station;
    qreal radius = scmPlatformStationRadius;
    if (levelShown(pR->z())) {
        const float roomSize = 2.0f / scale;
        const QVector3D roomTop(static_cast<float>(pR->x()), static_cast<float>(pR->y()), static_cast<float>(pR->z()) + roomSize / zFlattening / 2.0f);
        station = mCameraController.pixelForPoint(roomTop);
        const std::optional<QPointF> rim = mCameraController.pixelForPoint(roomTop + mCameraController.screenRight() * (roomSize / 2.0f));
        if (!station || !rim) {
            return;
        }
        radius = QLineF(*station, *rim).length();
    } else {
        for (const PlatformShaft* shaft : {&shafts.first, &shafts.second}) {
            for (const LevelPlatform& platform : shaft->platforms) {
                if (platform.level == pR->z() && platform.stations > 0) {
                    station = platform.station(0);
                }
            }
        }
    }
    if (!station || !QRectF(rect()).contains(*station)) {
        return;
    }
    QFont font = sheetFont();
    font.setBold(true);
    const QFontMetrics metrics(font);
    //: Written on the pill that points out the player's room on the 3D map in the transit style, as "you are here" on a metro map; keep it to a few letters
    const QString text = tr("YOU");
    const QSizeF size(metrics.horizontalAdvance(text) + 16.0, metrics.height() + 6.0);
    const qreal lowestX = size.width() / 2.0 + 4.0;
    const qreal highestX = width() - size.width() / 2.0 - 4.0;
    const qreal lowestY = top + size.height() / 2.0 + 4.0;
    const qreal highestY = height() - size.height() / 2.0 - 4.0;
    if (highestX < lowestX || highestY < lowestY) {
        return;
    }
    // Up and to the left of the station, as far again as the station is wide, and kept in the view
    QPointF center = *station - QPointF(radius + 14.0 + size.width() / 2.0, radius + 12.0 + size.height() / 2.0);
    center.setX(std::clamp(center.x(), lowestX, highestX));
    center.setY(std::clamp(center.y(), lowestY, highestY));
    const QRectF pill(center - QPointF(size.width() / 2.0, size.height() / 2.0), size);
    const QColor ink = mapStyle().exitColor(mpHost->mFgColor_2);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    if (!levelShown(pR->z())) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(ink);
        painter.drawEllipse(*station, radius * 0.5, radius * 0.5);
    }
    const QLineF toStation(center, *station);
    if (toStation.length() > radius + 2.0) {
        painter.setPen(QPen(ink, 2.0, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QLineF(center, toStation.pointAt(1.0 - (radius + 2.0) / toStation.length())));
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink);
    painter.drawRoundedRect(pill, 5.0, 5.0);
    painter.setFont(font);
    painter.setPen(ExitAppearance::contrastColor(ink));
    painter.drawText(pill, Qt::AlignCenter, text);
    painter.restore();
}

void ModernGLWidget::renderPlayerBeacon()
{
    // A text screen has no depth to raise a column in: its @ is the player; and a pill, a seal or a token marks the player in its stead
    if (!mpMap || !mpMap->mpRoomDB || !mpHost || mapStyle().glyphs == MapStyle::Glyphs::Terminal || mapStyle().playerMarker == MapStyle::PlayerMarker::Pill
        || mapStyle().playerMarker == MapStyle::PlayerMarker::Seal || mapStyle().playerMarker == MapStyle::PlayerMarker::Token) {
        return;
    }
    const TRoom* pR = mpMap->mpRoomDB->getRoom(mpMap->mRoomIdHash.value(mpMap->mProfileName));
    if (!pR || pR->getArea() != mAID || pR->isHidden() || !levelShown(pR->z())) {
        return;
    }
    // Kept where the profile's own marker is drawn in place of the style's
    if (!mapStyle().playerBeacon && mapStyle().themesPlayerMarker(mpMap->mPlayerRoomStyle, mpHost->mMapStrongHighlight)) {
        return;
    }
    const float roomSize = 2.0f / scale;
    const float roomHeight = roomSize / zFlattening;
    const QVector3D base(static_cast<float>(pR->x()), static_cast<float>(pR->y()), static_cast<float>(pR->z()) + roomHeight / 2.0f);
    if (mapStyle().playerMarker == MapStyle::PlayerMarker::Pulse) {
        renderPlayerDiamond(base, roomSize);
        return;
    }
    const bool glowing = mapStyle().edges == MapStyle::Edges::GlowingWireframes;
    const QColor color = glowing ? mapStyle().playerRoomColor() : playerMarkerColor();
    const float width = roomSize * 0.3f;
    // Fading as it rises, past the level above
    constexpr int segments = 8;
    constexpr float columnHeight = 1.4f;
    const auto column = [&](const float opacity) {
        QVector<CubeInstanceData> bars;
        for (int i = 0; i < segments; ++i) {
            const QVector3D from = base + QVector3D(0.0f, 0.0f, columnHeight * i / segments);
            const QVector3D to = base + QVector3D(0.0f, 0.0f, columnHeight * (i + 1) / segments);
            const float alpha = opacity * (1.0f - static_cast<float>(i) / segments);
            bars.append(CubeInstanceData(GeometryManager::barTransform(from, to, width, width), color.redF(), color.greenF(), color.blueF(), alpha));
        }
        return bars;
    };
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
    if (glowing) {
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ADDITIVE_BLEND));
    }
    mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
            column(0.8f), mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
    if (glowing) {
        // Nothing glowing writes depth to hide the column, and a second one added on would only wash it out
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ALPHA_BLEND));
    } else {
        // Again, faintly, through whatever hides it: the floors above, most often
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_TEST));
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
                column(0.3f), mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
    }
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_TEST));
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
}

void ModernGLWidget::renderPlayerDiamond(const QVector3D& roomTop, const float roomSize)
{
    const QColor color = mapStyle().playerRoomColor();
    const float half = roomSize * scmDiamondHalfWidth;
    const QVector3D bottom = roomTop + QVector3D(0.0f, 0.0f, roomSize * scmDiamondRise);
    const QVector3D middle = bottom + QVector3D(0.0f, 0.0f, half * scmDiamondHalfHeight);
    const QVector3D top = middle + QVector3D(0.0f, 0.0f, half * scmDiamondHalfHeight);
    const std::array<QVector3D, 4> corners{middle + QVector3D(half, 0.0f, 0.0f), middle + QVector3D(0.0f, half, 0.0f), middle - QVector3D(half, 0.0f, 0.0f), middle - QVector3D(0.0f, half, 0.0f)};
    // Lines of a few pixels whatever the zoom, a bright core over a wider, fainter glow
    const float pixel = mCameraController.worldUnitsPerPixel(middle);
    QVector<CubeInstanceData> lines;
    const auto line = [&](const QVector3D& from, const QVector3D& to, const float opacity) {
        for (const auto& [pixels, alpha] : {std::pair{scmDiamondGlowPixels, scmDiamondGlow * opacity}, std::pair{scmDiamondLinePixels, opacity}}) {
            const float width = pixels * pixel;
            lines.append(CubeInstanceData(GeometryManager::barTransform(from, to, width, width), color.redF(), color.greenF(), color.blueF(), alpha));
        }
    };
    line(roomTop, bottom, scmDiamondStemOpacity);
    for (size_t i = 0; i < corners.size(); ++i) {
        line(corners.at(i), corners.at((i + 1) % corners.size()), 1.0f);
        line(corners.at(i), top, 1.0f);
        line(corners.at(i), bottom, 1.0f);
    }
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ADDITIVE_BLEND));
    mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
            lines, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ALPHA_BLEND));
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
}

void ModernGLWidget::panByRooms(const int right, const int up)
{
    // A step of about a sixth of what the view shows from top to bottom, along the screen's axes laid on the map
    const int step = qMax(1, qRound(mCameraController.getScale() * 2.0f));
    const auto [groundRight, groundUp] = GeometryManager::groundAxes(mCameraController.screenRight(), mCameraController.screenUp());
    const QVector3D offset = (groundRight * static_cast<float>(right) + groundUp * static_cast<float>(up)) * static_cast<float>(step);
    // Rooms may sit at the ends of the int range, where the sum would wrap to the far side of the map
    const auto shifted = [](const int coordinate, const float by) {
        const qint64 sum = static_cast<qint64>(coordinate) + qRound64(by);
        return static_cast<int>(std::clamp<qint64>(sum, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
    };
    setViewCenter(mAID, shifted(mMapCenterX, offset.x()), shifted(mMapCenterY, offset.y()), mMapCenterZ);
}

namespace {
// Focus that a window switch, a menu or the menu bar took away comes back with the same reason
bool focusReturnsWithReason(const Qt::FocusReason reason)
{
    return reason == Qt::ActiveWindowFocusReason || reason == Qt::PopupFocusReason || reason == Qt::MenuBarFocusReason;
}
} // namespace

void ModernGLWidget::focusInEvent(QFocusEvent* event)
{
    // After a click the keys typed next are a command, as with the 2D map, which never takes focus
    if (!focusReturnsWithReason(event->reason())) {
        mKeysNavigate = event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason;
    }
    QOpenGLWidget::focusInEvent(event);
}

void ModernGLWidget::focusOutEvent(QFocusEvent* event)
{
    if (!focusReturnsWithReason(event->reason())) {
        mKeysNavigate = false;
    }
    QOpenGLWidget::focusOutEvent(event);
}

namespace {
constexpr float scmKeyTurnDegrees = 15.0f;
} // namespace

bool ModernGLWidget::navigationEnabledFor(const QKeyEvent* event) const
{
    // Shift is needed for + on many layouts; keypad keys are left to key bindings on the command line
    Qt::KeyboardModifiers otherModifiers = Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier | Qt::KeypadModifier;
#if defined(Q_OS_MACOS)
    // Where Qt marks every arrow key as on the keypad
    if (event->key() >= Qt::Key_Left && event->key() <= Qt::Key_Down) {
        otherModifiers &= ~Qt::KeypadModifier;
    }
#endif
    return mKeysNavigate && mpMap && mpMap->mpRoomDB && !(event->modifiers() & otherModifiers);
}

void ModernGLWidget::keyPressEvent(QKeyEvent* event)
{
    if (searchKeyed(event)) {
        openSearch();
        return;
    }
    // A modifier pressed on its own waits for the key it goes with, such as Shift+Tab or the Shift for +; handed on
    // first, it would take focus to the command line ahead of that key
    if (mKeysNavigate) {
        switch (event->key()) {
        case Qt::Key_Shift:
        case Qt::Key_Control:
        case Qt::Key_Alt:
        case Qt::Key_AltGr:
        case Qt::Key_Meta:
            return;
        default:
            break;
        }
    }
    if (navigationEnabledFor(event)) {
        switch (event->key()) {
        case Qt::Key_Left:
        case Qt::Key_A:
            panByRooms(-1, 0);
            return;
        case Qt::Key_Right:
        case Qt::Key_D:
            panByRooms(1, 0);
            return;
        case Qt::Key_Up:
        case Qt::Key_W:
            panByRooms(0, 1);
            return;
        case Qt::Key_Down:
        case Qt::Key_S:
            panByRooms(0, -1);
            return;
        case Qt::Key_Plus:
        case Qt::Key_Equal:
            zoomBySteps(1.0f);
            return;
        case Qt::Key_Minus:
            zoomBySteps(-1.0f);
            return;
        case Qt::Key_Home:
            followPlayer();
            return;
        case Qt::Key_F:
            fitArea();
            return;
        case Qt::Key_Q:
            turnCamera(-scmKeyTurnDegrees);
            return;
        case Qt::Key_E:
            turnCamera(scmKeyTurnDegrees);
            return;
        case Qt::Key_PageUp:
            slot_shiftZup();
            return;
        case Qt::Key_PageDown:
            slot_shiftZdown();
            return;
        default:
            break;
        }
    }

    if (TCommandLine* pCommandLine = commandLine()) {
        const bool keepNativeDelivery = event->spontaneous() && MacArrowKey::canAddKeypadModifier(*event) && !pCommandLine->focusProxy() && pCommandLine->claimsShortcutOverride(event, true);
        // A floating map is a window of its own, and focus in an inactive window waits for it to be activated
        pCommandLine->activateWindow();
        pCommandLine->setFocus(Qt::OtherFocusReason);
        if (keepNativeDelivery) {
            // sendEvent() would make the press synthetic, causing Qt to probe the shortcut again without the native key code.
            qApp->notify(pCommandLine, event);
        } else {
            QCoreApplication::sendEvent(pCommandLine, event);
        }
        // Or one the command line left would reach the map around this view, which hands it over again
        event->accept();
        return;
    }
    QOpenGLWidget::keyPressEvent(event);
}

void ModernGLWidget::slot_setPlayerIconHeight(int value)
{
    mPlayerIconHeight = static_cast<float>(value) / 100.0f; // Convert slider value to units (-2.0 to +5.0)
#ifdef DEBUG_PLAYER_ICON_CONTROLS
    qDebug() << "Player Icon - Height:" << mPlayerIconHeight << "RotX:" << mPlayerIconRotationX << "RotY:" << mPlayerIconRotationY << "RotZ:" << mPlayerIconRotationZ << "Scale:" << mPlayerIconScale;
#endif
    update();
}

void ModernGLWidget::slot_setPlayerIconRotationX(int angle)
{
    mPlayerIconRotationX = static_cast<float>(angle);
#ifdef DEBUG_PLAYER_ICON_CONTROLS
    qDebug() << "Player Icon - Height:" << mPlayerIconHeight << "RotX:" << mPlayerIconRotationX << "RotY:" << mPlayerIconRotationY << "RotZ:" << mPlayerIconRotationZ << "Scale:" << mPlayerIconScale;
#endif
    update();
}

void ModernGLWidget::slot_setPlayerIconRotationY(int angle)
{
    mPlayerIconRotationY = static_cast<float>(angle);
#ifdef DEBUG_PLAYER_ICON_CONTROLS
    qDebug() << "Player Icon - Height:" << mPlayerIconHeight << "RotX:" << mPlayerIconRotationX << "RotY:" << mPlayerIconRotationY << "RotZ:" << mPlayerIconRotationZ << "Scale:" << mPlayerIconScale;
#endif
    update();
}

void ModernGLWidget::slot_setPlayerIconRotationZ(int angle)
{
    mPlayerIconRotationZ = static_cast<float>(angle);
#ifdef DEBUG_PLAYER_ICON_CONTROLS
    qDebug() << "Player Icon - Height:" << mPlayerIconHeight << "RotX:" << mPlayerIconRotationX << "RotY:" << mPlayerIconRotationY << "RotZ:" << mPlayerIconRotationZ << "Scale:" << mPlayerIconScale;
#endif
    update();
}

void ModernGLWidget::slot_setPlayerIconScale(int value)
{
    mPlayerIconScale = static_cast<float>(value) / 10000.0f; // Convert slider value to scale (0.001 to 0.02)
#ifdef DEBUG_PLAYER_ICON_CONTROLS
    qDebug() << "Player Icon - Height:" << mPlayerIconHeight << "RotX:" << mPlayerIconRotationX << "RotY:" << mPlayerIconRotationY << "RotZ:" << mPlayerIconRotationZ << "Scale:" << mPlayerIconScale;
#endif
    update();
}

void ModernGLWidget::slot_resetPlayerIcon()
{
    mPlayerIconHeight = 0.51f;
    mPlayerIconRotationX = 1.0f;
    mPlayerIconRotationY = -56.0f;
    mPlayerIconRotationZ = 20.0f;
    mPlayerIconScale = 0.0055f;

#ifdef DEBUG_PLAYER_ICON_CONTROLS
    qDebug() << "Player Icon RESET - Height:" << mPlayerIconHeight << "RotX:" << mPlayerIconRotationX << "RotY:" << mPlayerIconRotationY << "RotZ:" << mPlayerIconRotationZ
             << "Scale:" << mPlayerIconScale;
#endif

    // Reset the slider values to their defaults (need to emit signals to update UI)
    // Convert back to slider values
    emit resetPlayerIconSliders(static_cast<int>(mPlayerIconHeight * 100.0f),   // height: 51
                                static_cast<int>(mPlayerIconRotationX),         // rotX: 1
                                static_cast<int>(mPlayerIconRotationY),         // rotY: -56
                                static_cast<int>(mPlayerIconRotationZ),         // rotZ: 20
                                static_cast<int>(mPlayerIconScale * 10000.0f)); // scale: 55

    update();
}

void ModernGLWidget::queueScene()
{
    queueBackdrop();
    if (mpMap && mRoute.stale(*mpMap)) {
        scheduleRouteRefresh();
    }
    // Here as well, for the zooms that do not go by steps
    settleZoomHandover();
    mZoomWeights = zoomWeights();
    if (mZoomWeights.roomsShown()) {
        // First, as on the 2D map, where the other levels, the labels and everything else paint over it
        queueGrid();
        renderConnections();
        queueStitchedAreas();
        // Labels beneath the rooms come before them without writing depth, so that the translucent rooms
        // of other levels show over them rather than cutting holes in them
        renderLabels(false, std::numeric_limits<int>::lowest(), std::numeric_limits<int>::max());
        renderRooms();
        queueRouteInRooms();
        queueSearchMark();
        renderPlayerBeacon();
    }
    if (mZoomWeights.footprint > 0.0f) {
        queueAtlas(mZoomWeights);
    } else {
        mAtlasFootprints->release();
        mAtlasWorld->release();
    }
}

void ModernGLWidget::renderLabels(const bool onTop, const int lowestLevel, const int highestLevel)
{
    if (!mpMap || !mpMap->mpRoomDB) {
        return;
    }

    TArea* pArea = mpMap->mpRoomDB->getArea(mAID);
    const QColor halo = mapStyle().labelHalos ? backgroundColor() : QColor();
    if (!halo.isValid()) {
        mHaloedLabels.clear();
    } else {
        mHaloedLabels.removeIf([this, pArea](const auto& entry) {
            return entry.key().first != mAID || !pArea || !pArea->mMapLabels.contains(entry.key().second);
        });
    }
    if (!pArea || pArea->mMapLabels.isEmpty()) {
        return;
    }
    // Other areas' are kept for going back to them; those and deleted labels go once there are many more than this area has
    if (mThemedLabels.size() > std::max<qsizetype>(scmThemedLabelsKept, 2 * pArea->mMapLabels.size())) {
        mThemedLabels.removeIf([this, pArea](const auto& entry) {
            return entry.key().first != mAID || !pArea->mMapLabels.contains(entry.key().second);
        });
    }

    const float roomHeight = 2.0f / scale / zFlattening;
    const bool moreTransparent = mpHost->experimentEnabled(qsl("experiment.rendering.more-transparent"));
    const MapStyle& style = mapStyle();
    const QVector3D screenRight = mCameraController.screenRight();
    const QVector3D screenUp = mCameraController.screenUp();
    const QVector4D styleTint = labelTint(mapStyle());
    const QVector4D highlightTint(1.0f, 0.65f, 0.0f, 1.0f);
    // Turned around while the top of the screen faces south, so that it never reads upside down
    const bool turned = GeometryManager::groundAxes(screenRight, screenUp).second.y() < 0.0f;
    // Those on top are queued by renderRooms(), which has turned depth writes off by then
    if (onTop) {
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_POLYGON_OFFSET));
    } else {
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_WRITE));
    }

    const bool sharpLabels = style.postEffects.testFlag(MapStyle::PostEffect::TiltShift);
    for (auto it = pArea->mMapLabels.constBegin(); it != pArea->mMapLabels.constEnd(); ++it) {
        const TMapLabel& label = it.value();
        if (label.showOnTop != onTop || label.pix.isNull()) {
            continue;
        }

        const std::optional<int> level = GeometryManager::labelLevel(label.pos.z());
        if (!level || *level < lowestLevel || *level > highestLevel) {
            continue;
        }
        const qint64 levelsAbove = qint64{*level} - mMapCenterZ;
        if (levelsAbove > mShowTopLevels || -levelsAbove > mShowBottomLevels || (levelsAbove != 0 && style.levelPlatforms)) {
            continue;
        }

        const auto x = static_cast<float>(label.pos.x());
        const auto y = static_cast<float>(label.pos.y());
        const float z = static_cast<float>(label.pos.z()) + (onTop ? roomHeight / 2.0f : -roomHeight / 2.0f);
        // A label lying on the map can be shown many times larger than its picture
        qreal pixelsPerTexel = 1.0;
        const QSize canvas = label.pix.size();
        if (style.themedMapLabels && !label.noScaling && !canvas.isEmpty()) {
            const std::optional<QPointF> corner = mCameraController.pixelForPoint(QVector3D(x, y, z));
            const std::optional<QPointF> across = mCameraController.pixelForPoint(QVector3D(x + std::abs(static_cast<float>(label.size.width())), y, z));
            const std::optional<QPointF> down = mCameraController.pixelForPoint(QVector3D(x, y - std::abs(static_cast<float>(label.size.height())), z));
            if (corner && across && down) {
                pixelsPerTexel = qMax(QLineF(*corner, *across).length() / canvas.width(), QLineF(*corner, *down).length() / canvas.height());
            }
        }
        // Only in a style that draws its labels after its blur; elsewhere a label is as it always was
        const int sharpness = sharpLabels ? GeometryManager::labelSharpness(pixelsPerTexel, devicePixelRatioF(), canvas, scmMaxLabelHalo, mMaxTextureSize, scmMaxSharpLabelTexels) : 1;
        const QPixmap* themed = themedLabel(it.key(), label, style, sharpness);
        const QPixmap& pixmap = themed ? *themed : label.pix;
        // Halo and all, as wide as the label is with it
        QPointF margin;
        GLuint textureId = 0;
        // Only around text, which lines would otherwise run through: a picture would grow a band over what is round it,
        // and an opaque box already hides them
        const int boxAlpha = themed && !MapDecals::keepsLabelBox(label) ? 0 : label.bgColor.alpha();
        if (halo.isValid() && !label.text.isEmpty() && boxAlpha < 255) {
            const HaloedLabel& haloed = haloedLabel(it.key(), pixmap, halo, boxAlpha);
            margin = haloed.margin;
            textureId = mLabelTextureCache.getTexture(mAID, it.key(), haloed.pixmap);
        } else {
            textureId = mLabelTextureCache.getTexture(mAID, it.key(), pixmap);
        }
        if (textureId == 0) {
            continue;
        }

        // pos is the top-left corner, on the map's plane: on the rooms' tops if shown on top of them, else beneath them
        if (label.noScaling) {
            // Its own size in pixels whatever the zoom, as on the 2D map, so it faces the screen
            const QVector3D corner(x, y, z);
            const float worldPerPixel = mCameraController.worldUnitsPerPixel(corner);
            const QSizeF pixels = pixmap.deviceIndependentSize();
            const auto labelWidth = static_cast<float>(pixels.width()) * worldPerPixel;
            const auto labelHeight = static_cast<float>(pixels.height()) * worldPerPixel;
            const QVector3D center = corner + screenRight * (labelWidth / 2.0f) - screenUp * (labelHeight / 2.0f);
            const auto width = labelWidth * static_cast<float>(1.0 + 2.0 * margin.x());
            const auto height = labelHeight * static_cast<float>(1.0 + 2.0 * margin.y());
            if (onTop) {
                // Standing up off the map, it would pass through the rooms it is meant to be over
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_DEPTH_TEST));
            }
            mRenderCommandQueue.addCommand(std::make_unique<RenderLabelCommand>(center.x(),
                                                                                center.y(),
                                                                                center.z(),
                                                                                width,
                                                                                height,
                                                                                textureId,
                                                                                screenRight,
                                                                                screenUp,
                                                                                label.highlight ? highlightTint : styleTint,
                                                                                mCameraController.getProjectionMatrix(),
                                                                                mCameraController.getViewMatrix(),
                                                                                mCameraController.getModelMatrix()));
            if (onTop) {
                mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_TEST));
            }
            continue;
        }

        const float marginX = static_cast<float>(margin.x() * std::abs(label.size.width()));
        const float marginY = static_cast<float>(margin.y() * std::abs(label.size.height()));
        const float width = std::abs(static_cast<float>(label.size.width())) + 2.0f * marginX;
        const float height = std::abs(static_cast<float>(label.size.height())) + 2.0f * marginY;
        QVector4D tint = GeometryManager::fadedDecalTint(GeometryManager::levelFade(static_cast<int>(levelsAbove), moreTransparent));
        if (label.highlight) {
            tint = QVector4D(highlightTint.toVector3D(), tint.w());
        } else {
            tint *= styleTint;
        }
        GeometryData geometry;
        geometry.textureId = textureId;
        GeometryManager::appendLabelQuad(geometry, QVector3D(x - marginX, y + marginY, z), width, height, turned, tint);
        mRenderCommandQueue.addCommand(std::make_unique<RenderTexturedTrianglesCommand>(
                geometry, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
    }

    if (onTop) {
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_POLYGON_OFFSET));
    } else {
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_WRITE));
    }
}

const QPixmap* ModernGLWidget::themedLabel(const int labelId, const TMapLabel& label, const MapStyle& style, const int sharpness)
{
    if (!style.themedMapLabels) {
        mThemedLabels.clear();
        return nullptr;
    }
    ThemedLabel& themed = mThemedLabels[{mAID, labelId}];
    if (themed.sourceKey != label.pix.cacheKey() || themed.styleId != style.id || themed.sharpness != sharpness) {
        const QImage image = MapDecals::themedLabel(label, style, sharpness);
        themed.sourceKey = label.pix.cacheKey();
        themed.styleId = style.id;
        themed.sharpness = sharpness;
        themed.pixmap = image.isNull() ? QPixmap() : QPixmap::fromImage(image);
    }
    return themed.pixmap.isNull() ? nullptr : &themed.pixmap;
}

void ModernGLWidget::startSmoothTransition(int targetAID, int targetX, int targetY, int targetZ)
{
    // Glides on from wherever a flight got to, as the flight would otherwise keep the camera
    closeInOnRooms();
    mFlight.reset();
    // Set up animation parameters
    mTargetAID = targetAID;
    mTargetMapCenterX = static_cast<float>(targetX);
    mTargetMapCenterY = static_cast<float>(targetY);
    mTargetMapCenterZ = static_cast<float>(targetZ);

    // Store current position as start position
    if (mCameraSmoothAnimating) {
        mStartMapCenterX = mCurrentAnimationX;
        mStartMapCenterY = mCurrentAnimationY;
        mStartMapCenterZ = mCurrentAnimationZ;
    } else {
        mStartMapCenterX = static_cast<float>(mMapCenterX + mViewCenterOffset.x());
        mStartMapCenterY = static_cast<float>(mMapCenterY + mViewCenterOffset.y());
        mStartMapCenterZ = static_cast<float>(mMapCenterZ);
    }
    mViewCenterOffset = QPointF();

    // Initialize current animation position
    mCurrentAnimationX = mStartMapCenterX;
    mCurrentAnimationY = mStartMapCenterY;
    mCurrentAnimationZ = mStartMapCenterZ;

    // update map's actual position
    mMapCenterX = targetX;
    mMapCenterY = targetY;
    mMapCenterZ = targetZ;

    // Reset animation progress
    mAnimationProgress = 0.0;

    // Set animation flag to prevent interference
    mCameraSmoothAnimating = true;

    // Start animation timer
    mCameraAnimationTimer->start();
}

void ModernGLWidget::stopSmoothTransition()
{
    mCameraAnimationTimer->stop();
    mCameraSmoothAnimating = false;
    mFlight.reset();
}

void ModernGLWidget::onCameraAnimationTick()
{
    if (mFlight) {
        flightTick();
        return;
    }
    // Update animation progress
    mAnimationProgress += static_cast<qreal>(mCameraAnimationTimer->interval()) / mAnimationDuration;


    if (mAnimationProgress >= 1.0) {
        // Animation complete - set final position and stop
        mAnimationProgress = 1.0;
        mCameraAnimationTimer->stop();

        mAID = mTargetAID;
        mCameraController.setTarget(static_cast<int>(mTargetMapCenterX), static_cast<int>(mTargetMapCenterY), static_cast<int>(mTargetMapCenterZ));

        // Set final floating-point position
        mCurrentAnimationX = mTargetMapCenterX;
        mCurrentAnimationY = mTargetMapCenterY;
        mCurrentAnimationZ = mTargetMapCenterZ;

        // Clear animation flag to resume normal camera tracking
        mCameraSmoothAnimating = false;

    } else {
        // Interpolate between start and target positions using floating-point
        qreal easedProgress = mEasingCurve.valueForProgress(mAnimationProgress);

        mCurrentAnimationX = mStartMapCenterX + (mTargetMapCenterX - mStartMapCenterX) * easedProgress;
        mCurrentAnimationY = mStartMapCenterY + (mTargetMapCenterY - mStartMapCenterY) * easedProgress;
        mCurrentAnimationZ = mStartMapCenterZ + (mTargetMapCenterZ - mStartMapCenterZ) * easedProgress;
    }

    // Update camera controller with current floating-point position
    mCameraController.setTarget(mCurrentAnimationX, mCurrentAnimationY, mCurrentAnimationZ);

    // Trigger a repaint
    update();
}

namespace {
constexpr qreal scmFlightMilliseconds = 1000.0;
// A flight glides across the map until this far through, and zooms in from this far on
constexpr qreal scmFlightGlideEnd = 0.62;
constexpr qreal scmFlightZoomStart = 0.3;
} // namespace

void ModernGLWidget::flightTick()
{
    Flight& flight = *mFlight;
    flight.progress = qMin(1.0, flight.progress + static_cast<qreal>(mCameraAnimationTimer->interval()) / scmFlightMilliseconds);
    const QEasingCurve curve(QEasingCurve::InOutCubic);
    const auto glide = static_cast<float>(curve.valueForProgress(qMin(1.0, flight.progress / scmFlightGlideEnd)));
    const auto zoom = static_cast<float>(curve.valueForProgress(std::clamp((flight.progress - scmFlightZoomStart) / (1.0 - scmFlightZoomStart), 0.0, 1.0)));
    const bool landed = flight.progress >= 1.0;
    const QVector3D at = landed ? flight.to : flight.from + (flight.to - flight.from) * glide;
    mCurrentAnimationX = at.x();
    mCurrentAnimationY = at.y();
    mCurrentAnimationZ = at.z();
    mCameraController.setTarget(at.x(), at.y(), at.z());
    // Evenly in scale, which zooming by steps is too
    mCameraController.setScale(landed ? flight.toDistance : flight.fromDistance * std::pow(flight.toDistance / flight.fromDistance, zoom));
    if (landed) {
        stopSmoothTransition();
    }
    emitCameraControls();
    update();
}

namespace {
// How a neighboring area's rooms and exits are muted, so they read as beyond the area shown
constexpr float scmStitchedSaturation = 0.45f;
constexpr float scmStitchedTowardBackground = 0.55f;
// Exit previews are shown only while rooms are at least this many pixels apart, so they never crowd out the map
constexpr float scmPortalRoomPixels = 10.0f;
constexpr qreal scmPortalThumbnailPixels = 44.0;
constexpr qreal scmPortalPadding = 4.0;
constexpr qreal scmPortalGapPixels = 12.0;
constexpr qreal scmPortalNamePixels = 150.0;

QVector4D stitchedTint(const QColor& color, const QColor& background)
{
    const QColor hsl = color.toHsl();
    const QColor muted = QColor::fromHslF(qMax(0.0f, hsl.hslHueF()), hsl.hslSaturationF() * scmStitchedSaturation, hsl.lightnessF());
    return GeometryManager::fadedColor(muted, {scmStitchedTowardBackground, 1.0f}, background);
}

// One step that way on the map, where north is +y
QVector3D mapStep(const int direction)
{
    const QVector3D unit = TMap::scmUnitVectors.value(direction);
    return QVector3D(unit.x(), -unit.y(), unit.z());
}
} // namespace

const MapStitch::Room* ModernGLWidget::stitchedRoom(const int roomId) const
{
    return mStitch.areaId() == mAID ? mStitch.room(roomId) : nullptr;
}

void ModernGLWidget::refreshStitch()
{
    const TArea* pArea = mpHost && mpHost->mMapperStitchAreas && mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getArea(mAID) : nullptr;
    if (!pArea) {
        if (mStitchInputs) {
            mStitchInputs.reset();
            mStitch.clear();
            mStitchScene.clear();
            mStitchScene.finish();
        }
        return;
    }
    StitchInputs inputs;
    inputs.areaId = mAID;
    inputs.level = mMapCenterZ;
    inputs.mapRevision = mpMap->mapRevision();
    inputs.appearanceRevision = mpMap->appearanceRevision();
    inputs.exitsRevision = mpMap->mpRoomDB->exitsRevision();
    inputs.mapGeneration = mpMap->mpRoomDB->mapGeneration();
    for (const TArea* pEachArea : mpMap->mpRoomDB->getAreaMap()) {
        if (!pEachArea) {
            continue;
        }
        inputs.roomsVersions = inputs.roomsVersions * 31 + pEachArea->getRoomsVersion();
    }
    inputs.scale = scale;
    inputs.zFlattening = zFlattening;
    inputs.lineSize = mpHost->mLineSize;
    inputs.inOutStubs = mpHost->experimentEnabled(qsl("experiment.render-in-out-exits"));
    inputs.largeAreaExitArrows = mpHost->getLargeAreaExitArrows();
    inputs.background = mpHost->mBgColor_2;
    inputs.foreground = mpHost->mFgColor_2;
    inputs.hostColors = mapperHostColors(*mpHost);
    inputs.envColors = mpMap->mEnvColors;
    inputs.customEnvColors = mpMap->mCustomEnvColors;
    if (mStitchInputs == inputs) {
        return;
    }
    mStitchInputs = inputs;
    mStitch.build(*mpMap, mAID, mMapCenterZ, [this](const int environment) {
        return RoomAppearance::environmentColor(*mpMap, *mpHost, environment);
    });
    mStitchScene.clear();
    const QColor background = mpHost->mBgColor_2;
    const float roomSize = 2.0f / scale;
    // The grid cells each neighbor's kept rooms sit on: an exit is drawn when it touches one and no cell of a
    // room the margin left out, so none hang into rooms that are not drawn while stubs out of the area stay
    const int spacing = mStitch.spacing();
    const auto square = [spacing](const float x, const float y) {
        return QPoint(static_cast<int>(std::lround(x / static_cast<float>(spacing))), static_cast<int>(std::lround(y / static_cast<float>(spacing))));
    };
    QHash<int, QSet<QPoint>> nearRooms;
    QSet<int> keptRooms;
    for (const MapStitch::Room& room : mStitch.rooms()) {
        QMatrix4x4 transform;
        transform.translate(room.at);
        transform.scale(1.0f / scale, 1.0f / scale, 1.0f / scale / zFlattening);
        const QVector4D tint = stitchedTint(room.color, background);
        mStitchScene.addInstance(RetainedMapScene::Layer::Rooms, room.id, mMapCenterZ, room.at.toPointF(), CubeInstanceData(transform, tint.x(), tint.y(), tint.z(), tint.w()));
        RetainedMapScene::Room sceneRoom;
        sceneRoom.id = room.id;
        sceneRoom.center = room.at;
        sceneRoom.decalReach = roomSize;
        mStitchScene.addRoom(sceneRoom);
        nearRooms[room.areaId].insert(square(room.at.x(), room.at.y()));
        keptRooms.insert(room.id);
    }
    QSet<QPoint> shownCells;
    for (const int roomId : pArea->getAreaRooms()) {
        const TRoom* pRoom = mpMap->mpRoomDB->getRoom(roomId);
        if (pRoom && !pRoom->isHidden() && pRoom->z() == mMapCenterZ) {
            shownCells.insert(square(static_cast<float>(pRoom->x()), static_cast<float>(pRoom->y())));
        }
    }
    for (const MapStitch::Neighbour& neighbour : mStitch.neighbours()) {
        const auto found = nearRooms.constFind(neighbour.areaId);
        if (neighbour.placement != MapStitch::Placement::Stitched || found == nearRooms.cend()) {
            continue;
        }
        const QSet<QPoint>& keptCells = *found;
        const QVector3D shift = neighbour.offset.vector();
        // The cells of the shown area's own rooms too, so a neighbor's arrows back into it are left to the area's own
        QSet<QPoint> left = shownCells;
        if (const TArea* pNeighbourArea = mpMap->mpRoomDB->getArea(neighbour.areaId)) {
            for (const int roomId : pNeighbourArea->getAreaRooms()) {
                const TRoom* pRoom = mpMap->mpRoomDB->getRoom(roomId);
                if (pRoom && !pRoom->isHidden() && pRoom->z() + neighbour.offset.z == mMapCenterZ) {
                    const QPoint at = square(static_cast<float>(pRoom->x() + neighbour.offset.x), static_cast<float>(pRoom->y() + neighbour.offset.y));
                    if (!keptCells.contains(at)) {
                        left.insert(at);
                    }
                }
            }
        }
        // An exit between two kept rooms is kept whole, though its middle crosses empty cells
        const auto nearOnly = [&](std::initializer_list<QVector3D> points, const int roomId, const int toRoomId) {
            bool touches = keptRooms.contains(roomId) && keptRooms.contains(toRoomId);
            for (const QVector3D& point : points) {
                const QPoint at = square(point.x(), point.y());
                if (left.contains(at)) {
                    return false;
                }
                touches = touches || keptCells.contains(at);
            }
            return touches;
        };
        ExitScene::Options options = exitSceneOptions();
        options.areaId = neighbour.areaId;
        options.centerZ = mMapCenterZ - neighbour.offset.z;
        options.levelsAbove = 0;
        options.levelsBelow = 0;
        const ExitScene::Scene exits = ExitScene::build(*mpMap, *mpHost, options);
        for (const ExitScene::Segment& segment : exits.segments) {
            const QVector3D from = segment.from + shift;
            const QVector3D to = segment.to + shift;
            if (!nearOnly({from, to}, segment.roomId, segment.toRoomId)) {
                continue;
            }
            const QVector4D tint = stitchedTint(segment.color, background);
            const CubeInstanceData bar(GeometryManager::barTransform(from, to, segment.width, segment.height), tint.x(), tint.y(), tint.z(), tint.w());
            mStitchScene.addInstance(RetainedMapScene::Layer::ExitBars, 0, mMapCenterZ, ((from + to) / 2.0f).toPointF(), bar);
        }
        for (const ExitScene::Triangle& triangle : exits.triangles) {
            const QVector3D a = triangle.a + shift;
            const QVector3D b = triangle.b + shift;
            const QVector3D c = triangle.c + shift;
            if (nearOnly({a, b, c}, triangle.roomId, triangle.toRoomId)) {
                mStitchScene.addTriangle(false, mMapCenterZ, a, b, c, stitchedTint(triangle.color, background), triangle.distant);
            }
        }
    }
    mStitchScene.finish();
}

void ModernGLWidget::queueStitchedAreas()
{
    refreshStitch();
    if (mStitch.rooms().isEmpty()) {
        return;
    }
    mStitchScene.cull(sceneView());
    mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_DEPTH_TEST));
    const QList<InstanceRun> bars = mStitchScene.runs(RetainedMapScene::Layer::ExitBars, std::nullopt, {});
    if (!bars.isEmpty()) {
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(mStitchScene.instances(RetainedMapScene::Layer::ExitBars),
                                                                                     bars,
                                                                                     QVector<CubeInstanceData>(),
                                                                                     mCameraController.getProjectionMatrix(),
                                                                                     mCameraController.getViewMatrix(),
                                                                                     mCameraController.getModelMatrix(),
                                                                                     RenderCommand::Shading::Unlit));
    }
    QVector<float> vertices;
    QVector<float> colors;
    mStitchScene.appendTriangles(false, std::nullopt, vertices, colors);
    if (!vertices.isEmpty()) {
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::ENABLE_POLYGON_OFFSET));
        mRenderCommandQueue.addCommand(std::make_unique<RenderTrianglesCommand>(
                vertices, colors, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit));
        mRenderCommandQueue.addCommand(std::make_unique<GLStateCommand>(GLStateCommand::DISABLE_POLYGON_OFFSET));
    }

    const GeometryManager::InstanceShape roomShape = mpHost->mBubbleMode ? GeometryManager::InstanceShape::Cylinder : GeometryManager::InstanceShape::Box;
    QSet<int> hovered;
    QVector<CubeInstanceData> hoveredRoom;
    QVector<CubeInstanceData> hoveredOutline;
    if (const MapStitch::Room* pHovered = stitchedRoom(mHoveredRoomId)) {
        // Raised and outlined as a room of the area shown is
        hovered.insert(pHovered->id);
        const float roomSize = 2.0f / scale;
        const float roomHeight = roomSize / zFlattening;
        const QVector3D at = pHovered->at + QVector3D(0.0f, 0.0f, roomHeight);
        QMatrix4x4 transform;
        transform.translate(at);
        transform.scale(1.0f / scale, 1.0f / scale, 1.0f / scale / zFlattening);
        const QVector4D tint = stitchedTint(pHovered->color, mpHost->mBgColor_2);
        hoveredRoom.append(CubeInstanceData(transform, tint.x(), tint.y(), tint.z(), tint.w()));
        const float spread = 1.0f + 2.0f * scmHoverOutline;
        QMatrix4x4 outlineTransform;
        outlineTransform.translate(at);
        outlineTransform.scale(spread / scale, spread / scale, 0.75f / scale / zFlattening);
        const QColor contrast = ExitAppearance::contrastColor(mpHost->mBgColor_2);
        hoveredOutline.append(CubeInstanceData(outlineTransform, contrast.redF(), contrast.greenF(), contrast.blueF(), 1.0f));
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(
                hoveredOutline, mCameraController.getProjectionMatrix(), mCameraController.getViewMatrix(), mCameraController.getModelMatrix(), RenderCommand::Shading::Unlit, roomShape));
    }
    const QList<InstanceRun> rooms = mStitchScene.runs(RetainedMapScene::Layer::Rooms, std::nullopt, hovered);
    if (!rooms.isEmpty() || !hoveredRoom.isEmpty()) {
        mRenderCommandQueue.addCommand(std::make_unique<RenderInstancedCubesCommand>(mStitchScene.instances(RetainedMapScene::Layer::Rooms),
                                                                                     rooms,
                                                                                     hoveredRoom,
                                                                                     mCameraController.getProjectionMatrix(),
                                                                                     mCameraController.getViewMatrix(),
                                                                                     mCameraController.getModelMatrix(),
                                                                                     RenderCommand::Shading::Lit,
                                                                                     roomShape));
    }
}

int ModernGLWidget::stitchedRoomAt(const QPoint& position)
{
    if (!mpMap || !mpMap->mpRoomDB || !mpHost) {
        return 0;
    }
    updateMatrices();
    if (zoomWeights().areasPicked()) {
        return 0;
    }
    refreshStitch();
    if (mStitch.rooms().isEmpty()) {
        return 0;
    }
    const auto [origin, direction] = mCameraController.rayThroughPixel(QPointF(position));
    const QVector3D halfSize(1.0f / scale, 1.0f / scale, 1.0f / scale / zFlattening);
    const bool round = mpHost->mBubbleMode;
    int hitRoom = 0;
    float hitDistance = std::numeric_limits<float>::max();
    for (const MapStitch::Room& room : mStitch.rooms()) {
        // Hit where it rests as well as where it is raised to when hovered, as roomAt() does
        const float lift = room.id == mHoveredRoomId ? 2.0f * halfSize.z() : 0.0f;
        const QVector3D bottom = room.at - halfSize;
        const QVector3D top = room.at + halfSize + QVector3D(0.0f, 0.0f, lift);
        const std::optional<float> distance =
                round ? rayHitsCylinder(origin, direction, (bottom + top) / 2.0f, halfSize.x(), (top.z() - bottom.z()) / 2.0f) : rayHitsBox(origin, direction, bottom, top);
        if (distance && *distance < hitDistance) {
            hitDistance = *distance;
            hitRoom = room.id;
        }
    }
    return hitRoom;
}

void ModernGLWidget::enterStitchedRoom(const int roomId)
{
    const TRoom* pR = mpMap && mpMap->mpRoomDB ? mpMap->mpRoomDB->getRoom(roomId) : nullptr;
    if (!pR) {
        return;
    }
    const MapStitch::Room* pStitched = stitchedRoom(roomId);
    const MapStitch::Neighbour* pNeighbour = pStitched ? mStitch.neighbour(pStitched->areaId) : nullptr;
    if (!pNeighbour) {
        flyToArea(pR->getArea(), roomId);
        return;
    }
    // In the neighbor's coordinates from the start, so the view glides over to the room as if both were one area
    Flight flight;
    flight.from = mCameraController.getTarget() - pNeighbour->offset.vector();
    flight.to = QVector3D(static_cast<float>(pR->x()), static_cast<float>(pR->y()), static_cast<float>(pR->z()));
    flight.fromDistance = mCameraController.getScale();
    flight.toDistance = flight.fromDistance;
    saveCamera();
    startFlight(pR->getArea(), flight);
}

QList<ModernGLWidget::PortalCard> ModernGLWidget::portalCards()
{
    QList<PortalCard> cards;
    if (!mpHost || !mZoomWeights.roomsShown() || mZoomWeights.footprint > 0.0f) {
        return cards;
    }
    refreshStitch();
    if (mStitch.portals().isEmpty() || mStitch.areaId() != mAID || roomPixels() < scmPortalRoomPixels) {
        return cards;
    }
    const QFontMetricsF metrics(font());
    const float arrowScale = mpHost->getLargeAreaExitArrows() ? 2.0f : 1.0f;
    const QRectF viewRect = rect().toRectF();
    QList<QRectF> rects;
    for (qsizetype i = 0; i < mStitch.portals().size(); ++i) {
        const MapStitch::Portal& portal = mStitch.portals().at(i);
        const std::optional<QPointF> room = mCameraController.pixelForPoint(portal.from);
        const std::optional<QPointF> tip = mCameraController.pixelForPoint(portal.from + mapStep(portal.direction) * arrowScale);
        if (!room || !tip) {
            continue;
        }
        // Out along the exit, or above or below the room for an exit up or down seen from overhead
        QPointF away = *tip - *room;
        const qreal length = std::hypot(away.x(), away.y());
        if (length < 1.0) {
            away = QPointF(0.0, portal.direction == DIR_DOWN ? 1.0 : -1.0);
        } else {
            away /= length;
        }
        const auto placed = [&](const qreal width, const qreal height) {
            const qreal reach = scmPortalGapPixels + std::abs(away.x()) * width / 2.0 + std::abs(away.y()) * height / 2.0;
            const QPointF center = *tip + away * reach;
            return QRectF(center - QPointF(width / 2.0, height / 2.0), QSizeF(width, height));
        };
        const QString name = metrics.elidedText(areaName(portal.toAreaId), Qt::ElideRight, scmPortalNamePixels);
        const qreal nameWidth = metrics.horizontalAdvance(name) + 2.0 * scmPortalPadding;
        const QRectF nameRect = placed(nameWidth, metrics.height() + 2.0 * scmPortalPadding);
        if (!viewRect.intersects(nameRect)) {
            continue;
        }
        PortalCard card;
        card.rect = nameRect;
        card.nameRect = nameRect;
        // Grown from the name away from the exit, flipped only when that keeps it in view, over the exit only if nothing else does
        const QSizeF openSize(qMax(scmPortalThumbnailPixels + 2.0 * scmPortalPadding, nameWidth), scmPortalThumbnailPixels + metrics.height() + 3.0 * scmPortalPadding);
        const auto grown = [&nameRect, &openSize](const bool rightward, const bool downward) {
            QRectF grownRect(QPointF(), openSize);
            if (rightward) {
                grownRect.moveLeft(nameRect.left());
            } else {
                grownRect.moveRight(nameRect.right());
            }
            if (downward) {
                grownRect.moveTop(nameRect.top());
            } else {
                grownRect.moveBottom(nameRect.bottom());
            }
            return grownRect;
        };
        const bool rightward = tip->x() <= nameRect.center().x();
        const bool downward = tip->y() <= nameRect.center().y();
        card.openRect = grown(rightward, downward);
        for (const bool overTheExit : {false, true}) {
            if (viewRect.contains(card.openRect)) {
                break;
            }
            for (const auto& [right, down] : {std::pair{rightward, !downward}, std::pair{!rightward, downward}, std::pair{!rightward, !downward}}) {
                if (const QRectF other = grown(right, down); viewRect.contains(other) && (overTheExit || !other.contains(*tip))) {
                    card.openRect = other;
                    break;
                }
            }
        }
        card.anchor = *tip;
        card.portal = i;
        card.name = name;
        cards.append(card);
        rects.append(nameRect);
    }
    QList<PortalCard> kept;
    for (const qsizetype index : GeometryManager::declutteredRects(rects, 0.0)) {
        kept.append(cards.at(index));
    }
    if (!mPointerInView) {
        return kept;
    }
    // Kept open while the pointer moves from its name onto its rooms, until the view moves it
    auto open = std::find_if(kept.begin(), kept.end(), [this](const PortalCard& card) {
        return card.openRect == mOpenPortalRect && card.openRect.contains(mPointerPosition);
    });
    if (open == kept.end()) {
        open = std::find_if(kept.begin(), kept.end(), [this](const PortalCard& card) {
            return card.nameRect.contains(mPointerPosition);
        });
    }
    if (open != kept.end()) {
        open->open = true;
        open->rect = open->openRect;
    }
    return kept;
}

void ModernGLWidget::paintPortals(QPainter& painter)
{
    QList<PortalCard> cards = portalCards();
    // Mouse moves keep open what was last drawn open, which may have opened by its name since the view moved
    mOpenPortalRect = QRectF();
    for (const PortalCard& card : std::as_const(cards)) {
        if (card.open) {
            mOpenPortalRect = card.rect;
        }
    }
    if (cards.isEmpty()) {
        return;
    }
    // The open one over the names it may cover
    std::stable_partition(cards.begin(), cards.end(), [](const PortalCard& card) {
        return !card.open;
    });
    const QColor background = mpHost->mBgColor_2;
    const QColor contrast = ExitAppearance::contrastColor(background);
    QColor fill = background;
    const qreal cell = scmPortalThumbnailPixels / (2 * MapStitch::scmPreviewSteps + 1);
    painter.save();
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    for (const PortalCard& card : cards) {
        const QPointF edge(std::clamp(card.anchor.x(), card.rect.left(), card.rect.right()), std::clamp(card.anchor.y(), card.rect.top(), card.rect.bottom()));
        painter.setPen(QPen(contrast, 1.0));
        painter.drawLine(card.anchor, edge);
        // Closed, the rooms under the name still show through
        fill.setAlpha(card.open ? 230 : 160);
        painter.setBrush(fill);
        painter.drawRoundedRect(card.rect, 4.0, 4.0);
        if (card.open) {
            // North up, whichever way the view faces, as the area's name reads across it
            const qreal top = card.nameRect.top() > card.rect.top() ? card.rect.top() + scmPortalPadding : card.nameRect.bottom();
            const QRectF thumbnail(card.rect.center().x() - scmPortalThumbnailPixels / 2.0, top, scmPortalThumbnailPixels, scmPortalThumbnailPixels);
            for (const MapStitch::PreviewRoom& room : mStitch.portals().at(card.portal).preview) {
                const QPointF center = thumbnail.center() + QPointF(room.at.x() * cell, -room.at.y() * cell);
                const QRectF square(center - QPointF(cell * 0.4, cell * 0.4), QSizeF(cell * 0.8, cell * 0.8));
                painter.setPen(room.target ? QPen(contrast, 1.5) : QPen(Qt::NoPen));
                painter.setBrush(room.color);
                painter.drawRect(square);
            }
        }
        painter.setPen(contrast);
        painter.drawText(card.nameRect, Qt::AlignCenter, card.name);
    }
    painter.restore();
}

qsizetype ModernGLWidget::portalAt(const QPoint& position)
{
    const QList<PortalCard> cards = portalCards();
    const QPointF point(position);
    // The open one first, as it is drawn over the others
    auto found = std::find_if(cards.cbegin(), cards.cend(), [&point](const PortalCard& card) {
        return card.open && card.rect.contains(point);
    });
    if (found == cards.cend()) {
        found = std::find_if(cards.cbegin(), cards.cend(), [&point](const PortalCard& card) {
            return card.rect.contains(point);
        });
    }
    return found != cards.cend() ? found->portal : -1;
}

QString ModernGLWidget::portalToolTip(const qsizetype portal) const
{
    const MapStitch::Portal& through = mStitch.portals().at(portal);
    //: Tooltip over a preview of a neighboring area on the 3D map, shown where an exit leads into it; %1 is the area's name
    return qsl("<p style='white-space:pre'>%1</p>").arg(tr("<b>%1</b><br>Click to go there").arg(areaName(through.toAreaId).toHtmlEscaped()));
}

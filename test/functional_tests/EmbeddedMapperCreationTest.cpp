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

/*
 * Covers TMainConsole::createMapper() - the embedded mapper behind Lua
 * createMapper() and Geyser.Mapper{embedded = true} - on both sides of its
 * already-loaded-map branch, and that the main toolbar map action leaves an
 * embedded mapper in charge of TMap::mpMapper instead of building a
 * competing main window dock over it.
 *
 * An embedded mapper and the dockable map widget are mutually exclusive, and an
 * embedded one cannot be undone once made, so the busted suite cannot go here
 * and each test method needs a mudlet of its own.
 */

#include <QApplication>
#include <QDialog>
#include <QDockWidget>
#include <QFileInfo>
#include <QLabel>
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <QPointer>
#include <QRhiWidget>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>
#include <QtTest/QtTest>

#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "TMainConsole.h"
#include "TMap.h"
#include "TRoomDB.h"
#include "TelnetServerStub.h"
#include "dlgConnectionProfiles.h"
#include "dlgMapper.h"
#if defined(INCLUDE_3DMAPPER)
#include "glwidget_integration.h"
#endif
#include "mudlet.h"

#include "GroupedTest.h"

class EmbeddedMapperCreationTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("Embedded-Mapper-Test-Host");
    QString mPort;
    const QString mLocalhost = qsl("localhost");
    const QString mFirstAreaName = qsl("AAArea");
    const QString mPlayerAreaName = qsl("QAArea");

    // Core code reaches the mapper through TMap::mapViewFrontend(), which TMap keeps
    // beside mapper() rather than deriving from it, so it has to follow every handoff.
    bool frontendFollowsMapper() const
    {
        dlgMapper* pMapper = mpHost->mpMap->mapper();
        return mpHost->mpMap->mapViewFrontend() == (pMapper ? static_cast<TMapViewFrontend*>(pMapper) : nullptr);
    }

    // Qt's own test for quitting once the last window closes, which emits lastWindowClosed only inside exec()
    static bool aWindowStillHoldsTheApplicationOpen()
    {
        const auto topLevels = QApplication::topLevelWidgets();
        for (QWidget* pTopLevel : topLevels) {
            QWindow* pHandle = pTopLevel->windowHandle();
            if (pTopLevel->isVisible() && pTopLevel->testAttribute(Qt::WA_QuitOnClose) && pTopLevel->windowType() != Qt::ToolTip && pHandle && !pHandle->transientParent()) {
                return true;
            }
        }
        return false;
    }

    // showFailure() logs each failure it shows, so this still holds one whose label initializeGL hid again
    static inline QStringList smModernViewWarnings;
    static inline QtMessageHandler smPreviousMessageHandler = nullptr;
    static void recordModernViewWarnings(QtMsgType type, const QMessageLogContext& context, const QString& message)
    {
        if (type == QtWarningMsg && message.startsWith(qsl("ModernGLWidget: "))) {
            smModernViewWarnings.append(message);
        }
        smPreviousMessageHandler(type, context, message);
    }
    [[nodiscard]] static auto recordModernViewWarningsForThisScope()
    {
        smModernViewWarnings.clear();
        smPreviousMessageHandler = qInstallMessageHandler(recordModernViewWarnings);
        return qScopeGuard([] {
            qInstallMessageHandler(smPreviousMessageHandler);
        });
    }
    static inline const QString smFalseFailure = qsl("could not create an OpenGL 3.3 context");
    // A driver may give the modern 3D view a working context it still rightly refuses
    static QString rightfulRefusal(QOpenGLWidget* pView)
    {
        const QSurfaceFormat format = pView->context()->format();
        if (format.version() < qMakePair(3, 3)) {
            return qsl("the modern 3D view got OpenGL %1.%2 and rightly refused it, so a false context failure goes unchecked here").arg(format.majorVersion()).arg(format.minorVersion());
        }
        if (!smModernViewWarnings.filter(qsl("could not compile its shaders")).isEmpty()) {
            return qsl("this driver rejected the modern 3D view's shaders, so a false context failure goes unchecked here");
        }
        return {};
    }
    static QByteArray warningsSoFar() { return smModernViewWarnings.isEmpty() ? QByteArrayLiteral("no warnings") : smModernViewWarnings.join(u'\n').toUtf8(); }

public:
    // Mirrors src/main.cpp, which shares GL contexts application-wide only on FreeBSD; with sharing,
    // Qt never resets a 3D view's context when it is shown
    static void initMain()
    {
#if defined(Q_OS_FREEBSD) && defined(INCLUDE_3DMAPPER)
        QApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
#endif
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
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        deleteProfileDirectory();

        mpHost = TestProfile::create(mHostname, mLocalhost, mPort);
        if (!mpHost) {
            QFAIL("No active host available for the test.");
        }

        if (!TestProfile::waitForConnection(mpHost)) {
            QFAIL("Could not connect with the host.");
        }

        QVERIFY(mpHost->mainConsoleView());
        watchMapEvents();
    }

    void cleanup()
    {
        delete mpServer;
        mpServer = nullptr;
        mpHost = nullptr;
        delete mudlet::self();
        deleteProfileDirectory();
    }

    void test_createMapperWithALoadedMap()
    {
        TMap* pMap = mpHost->mpMap.data();
        TRoomDB* pRoomDB = pMap->mpRoomDB.get();

        // the player's area has to sort after the one the dlgMapper constructor's own fill leaves selected
        QVERIFY(pRoomDB->addArea(mFirstAreaName) > 0);
        const int playerAreaId = pRoomDB->addArea(mPlayerAreaName);
        QVERIFY(playerAreaId > 0);
        QVERIFY(pMap->addRoom(1));
        QVERIFY(pMap->setRoomArea(1, playerAreaId));
        pMap->mRoomIdHash[pMap->mProfileName] = 1;
        pMap->setDefaultAreaShown(false);
        QVERIFY2(!pRoomDB->isEmpty(), "the map has to be non-empty for this to be the returning-user path");

        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        QVERIFY(mpHost->mainConsoleView()->mpMapper);

        QVERIFY2(mapOpenEventCountIs(1), "createMapper() did not raise mapOpenEvent exactly once for an already-loaded map");
        QVERIFY2(mapEventsAre(qsl("mapOpenEvent,sysMapWindowOpened")), "createMapper() raised sysMapLoaded for a map that was already loaded");

        auto* pComboBox = mpHost->mainConsoleView()->mpMapper->comboBox_showArea;
        QCOMPARE(pComboBox->count(), 2); // the hidden default area is still in the constructor's fill
        QCOMPARE(pComboBox->currentText(), mPlayerAreaName);

        // Geyser.Mapper re-runs createMapper() on every reposition
        auto [recreated, recreateMessage] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(recreated, qPrintable(recreateMessage));
        QVERIFY2(mapOpenEventCountIs(1), "a repeat createMapper() raised mapOpenEvent again");
    }

    // A map dock still open as the main window goes must go with its profile:
    // hidden any later, it emits visibilityChanged after mudlet's members are
    // gone, which is heap corruption, or a use-after-free under ASan (#11020)
    void test_theMainWindowCanBeDestroyedWithItsMapDockOpen()
    {
        mudlet::self()->slot_showMapperDialog();
        qApp->processEvents();
        QDockWidget* pDock = mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(mHostname));
        QVERIFY2(pDock, "slot_showMapperDialog() created no map dock, so this case covers nothing");
        QVERIFY2(pDock->isVisible(), "a hidden dock emits nothing when the window closes, so this case would cover nothing");
        const QPointer<Host> host = mpHost;
        bool hostOutlivedDock = false;
        connect(pDock, &QObject::destroyed, this, [&host, &hostOutlivedDock] {
            hostOutlivedDock = !host.isNull();
        });

        mpHost = nullptr;
        delete mudlet::self();
        QVERIFY2(hostOutlivedDock, "the map dock outlived its profile, so went after the main window's members");
    }

    // Qt only hands native children to a top-level it recreates, so any other child window
    // must be relinked to the window it belongs to, and to no other
    void test_aRecreatedWindowTakesBackItsOrphanedDialogs()
    {
        mudlet::self()->show();
        mudlet::self()->slot_showMapperDialog();
        QDockWidget* pDock = mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(mHostname));
        QVERIFY2(pDock, "slot_showMapperDialog() created no map dock, so this case covers nothing");
        pDock->setFloating(true);
        qApp->processEvents();
        auto* pMainDialog = new QDialog(mudlet::self());
        auto* pMapDialog = new QDialog(pDock->widget());
        pMainDialog->show();
        pMapDialog->show();
        qApp->processEvents();
        QVERIFY2(pDock->windowHandle() && pDock->windowHandle() != mudlet::self()->windowHandle(), "the map dock is not a window of its own, so this case covers nothing");
        QCOMPARE(pMapDialog->windowHandle()->transientParent(), pDock->windowHandle());
        pMainDialog->windowHandle()->setTransientParent(nullptr);
        pMapDialog->windowHandle()->setTransientParent(nullptr);

        QEvent mainWinIdChange(QEvent::WinIdChange);
        QCoreApplication::sendEvent(mudlet::self(), &mainWinIdChange);
        QCOMPARE(pMainDialog->windowHandle()->transientParent(), mudlet::self()->windowHandle());
        QVERIFY2(pMapDialog->windowHandle()->transientParent() != mudlet::self()->windowHandle(), "a dialog was linked to the main window rather than to the floating map it belongs to");
        QCOMPARE(pMapDialog->windowHandle()->transientParent(), pDock->windowHandle());

        pMapDialog->windowHandle()->setTransientParent(nullptr);
        QEvent dockWinIdChange(QEvent::WinIdChange);
        QCoreApplication::sendEvent(pDock, &dockWinIdChange);
        QCOMPARE(pMapDialog->windowHandle()->transientParent(), pDock->windowHandle());
    }

    // Redocking destroys the floating map's window and creates none in its place, so Qt itself
    // never relinks the dialogs that were transient for it
    void test_redockingTheMapHandsItsDialogsToTheMainWindow()
    {
        mudlet::self()->show();
        mudlet::self()->slot_showMapperDialog();
        QDockWidget* pDock = mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(mHostname));
        QVERIFY2(pDock, "slot_showMapperDialog() created no map dock, so this case covers nothing");
        pDock->setFloating(true);
        qApp->processEvents();
        auto* pDialog = new QDialog(pDock->widget());
        pDialog->show();
        qApp->processEvents();
        QCOMPARE(pDialog->windowHandle()->transientParent(), pDock->windowHandle());

        pDock->setFloating(false);
        qApp->processEvents();
        QCOMPARE(pDialog->windowHandle()->transientParent(), mudlet::self()->windowHandle());
    }

    // Qt 6.12 passes over a floating dock to the main window when a dialog in it is shown; the
    // dialog's transient parent is set to the main window by hand here to stand in for that
    void test_aDialogShownFromAFloatingMapBelongsToTheMap()
    {
        mudlet::self()->show();
        mudlet::self()->slot_showMapperDialog();
        QDockWidget* pDock = mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(mHostname));
        QVERIFY2(pDock, "slot_showMapperDialog() created no map dock, so this case covers nothing");
        pDock->setFloating(true);
        qApp->processEvents();
        auto* pDialog = new QDialog(pDock->widget());
        pDialog->show();
        qApp->processEvents();
        pDialog->hide();
        pDialog->windowHandle()->setTransientParent(mudlet::self()->windowHandle());

        pDialog->show();
        qApp->processEvents();
        QCOMPARE(pDialog->windowHandle()->transientParent(), pDock->windowHandle());
    }

    // Whatever route leaves a dialog without a transient parent, closing the main window must still quit
    void test_closingTheMainWindowQuitsPastADialogThatLostItsWindow()
    {
        mudlet::self()->show();
        QPointer<QDialog> pDialog = new QDialog(mudlet::self());
        pDialog->show();
        qApp->processEvents();
        pDialog->windowHandle()->setTransientParent(nullptr);

        QVERIFY(mudlet::self()->close());
        mpHost = nullptr;
        QVERIFY2(pDialog && pDialog->isVisible(), "the dialog was gone before the main window closed, so this case covers nothing");
        QVERIFY2(!aWindowStillHoldsTheApplicationOpen(), "a dialog that lost its window would keep Mudlet from quitting");
    }

#if defined(INCLUDE_3DMAPPER)
    // The first GL view parented into a window makes Qt recreate it; a dialog open across that
    // must keep its transient parent, or it keeps Mudlet running after the main window closes
    void test_aDialogKeepsItsWindowWhenA3DViewFirstShowsInAFloatingMap()
    {
        mudlet::self()->show();
        mudlet::self()->slot_showMapperDialog();
        QDockWidget* pDock = mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(mHostname));
        QVERIFY2(pDock, "slot_showMapperDialog() created no map dock, so this case covers nothing");
        pDock->setFloating(true);
        qApp->processEvents();
        auto* pDialog = new QDialog(pDock->widget());
        pDialog->show();
        qApp->processEvents();
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(setConfig('experiment.3dmap.modernmapper', true))")));
        QPointer<QWindow> pWindowBefore = pDock->windowHandle();
        QVERIFY(pWindowBefore);
        QCOMPARE(pDialog->windowHandle()->transientParent(), pWindowBefore.data());

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(setConfig('show3dMapView', true))")));
        qApp->processEvents();
        if (pWindowBefore && pDock->windowHandle() == pWindowBefore) {
            QSKIP("Qt did not recreate the floating map's window for the GL view here, so there is nothing to relink");
        }
        QVERIFY2(pDialog->windowHandle()->transientParent(), "the dialog lost its window when the floating map was recreated");
        QCOMPARE(pDialog->windowHandle()->transientParent(), pDock->windowHandle());
    }

    // Floating the map leaves a dialog opened over it transient for the main window, so when
    // the main window is recreated the dialog must go to the window it is in now
    void test_aDialogOpenedBeforeTheMapFloatedKeepsAWindowWhenTheMainWindowIsRecreated()
    {
        mudlet::self()->show();
        mudlet::self()->slot_showMapperDialog();
        QDockWidget* pDock = mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(mHostname));
        QVERIFY2(pDock, "slot_showMapperDialog() created no map dock, so this case covers nothing");
        qApp->processEvents();
        auto* pDialog = new QDialog(pDock->widget());
        pDialog->show();
        qApp->processEvents();
        QCOMPARE(pDialog->windowHandle()->transientParent(), mudlet::self()->windowHandle());
        pDock->setFloating(true);
        qApp->processEvents();
        QPointer<QWindow> pMainWindowBefore = mudlet::self()->windowHandle();
        QVERIFY(pMainWindowBefore);

        // Qt recreates the window inside setParent(); shown, this unguarded view would leak a context without GL
        auto* pGLView = new QOpenGLWidget();
        pGLView->setParent(mudlet::self());
        delete pGLView;
        if (pMainWindowBefore && mudlet::self()->windowHandle() == pMainWindowBefore) {
            QSKIP("Qt did not recreate the main window for the GL view here, so there is nothing to relink");
        }
        QVERIFY2(pDialog->windowHandle()->transientParent(), "the dialog lost its window when the main window was recreated");
        QCOMPARE(pDialog->windowHandle()->transientParent(), pDock->windowHandle());
    }

    // The context-retry guard must not hold back the first attempt: with GL the view keeps a
    // working context, and without it the failure is reported and the context never asked again
    void test_each3DViewAsksForOneContext()
    {
        mudlet::self()->show();
        mudlet::self()->slot_showMapperDialog();
        QDockWidget* pDock = mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(mHostname));
        QVERIFY2(pDock && pDock->widget(), "slot_showMapperDialog() created no map dock, so this case covers nothing");
        const auto stopRecording = recordModernViewWarningsForThisScope();
        for (const bool modern : {false, true}) {
            QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(setConfig('experiment.3dmap.modernmapper', %1))\n"
                                                                             "assert(setConfig('show3dMapView', true))")
                                                                                 .arg(modern ? qsl("true") : qsl("false"))));
            qApp->processEvents();
            auto* pView = pDock->widget()->findChild<QOpenGLWidget*>(qsl("glWidget"));
            QVERIFY2(pView && pView->inherits(modern ? "ModernGLWidget" : "GLWidget"), "the expected renderer did not make the 3D view, so this case covers nothing");
            QVERIFY2(pView->isVisible() && !pView->size().isEmpty(), "the 3D view was never laid out, so this case covers nothing");
            QTRY_VERIFY2(pView->context(), "the 3D view never asked for a context");
            QPointer<QOpenGLContext> pFirstContext = pView->context();
            const bool valid = pView->isValid();
            if (modern && !valid) {
                QTRY_VERIFY2(pView->findChild<QLabel*>() && pView->findChild<QLabel*>()->isVisible(), "the modern 3D view did not say it could not create a context");
                QVERIFY2(smModernViewWarnings.size() == 1 && smModernViewWarnings.constFirst().contains(smFalseFailure), warningsSoFar().constData());
            } else if (modern) {
                qApp->processEvents();
                if (const QString refusal = rightfulRefusal(pView); !refusal.isEmpty()) {
                    QSKIP(qPrintable(refusal));
                }
                QVERIFY2(smModernViewWarnings.isEmpty(), warningsSoFar().constData());
            }

            pView->resize(pView->size() + QSize(10, 10));
            pView->hide();
            pView->show();
            pView->repaint();
            qApp->processEvents();
            if (valid) {
                // Qt itself may rebuild a context that has not been composed yet when the view is shown again
                QVERIFY2(pView->context() && pView->isValid(), "the 3D view was left without a working context");
                QVERIFY2(smModernViewWarnings.isEmpty(), warningsSoFar().constData());
            } else {
                QVERIFY2(pView->context() == pFirstContext, "the 3D view asked again for a context it could not create");
                QVERIFY(!pView->isValid());
                if (modern) {
                    QVERIFY2(smModernViewWarnings.size() == 1 && smModernViewWarnings.constFirst().contains(smFalseFailure), warningsSoFar().constData());
                }
            }
        }
    }

    // Geyser hides an embedded map by shrinking it to nothing; a view with no size has not asked
    // for a context yet, so it must not say one failed
    void test_aZeroSize3DViewReportsNoContextFailure()
    {
        mudlet::self()->show();
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(setConfig('experiment.3dmap.modernmapper', true))")));
        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 10, 10, 0, 0);
        QVERIFY2(created, qPrintable(message));
        const auto stopRecording = recordModernViewWarningsForThisScope();
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(setConfig('show3dMapView', true))")));
        qApp->processEvents();
        auto* pView = mpHost->mpMap->mapper()->findChild<QOpenGLWidget*>(qsl("glWidget"));
        QVERIFY2(pView && pView->inherits("ModernGLWidget"), "the modern renderer did not make the 3D view, so this case covers nothing");
        QVERIFY2(pView->isVisible() && pView->size().isEmpty() && !pView->context(), "the 3D view had a size or a context, so this case covers nothing");
        QVERIFY2(smModernViewWarnings.isEmpty(), "a 3D view with no size said it could not get a context it never asked for");

        auto [resized, resizeMessage] = mpHost->mainConsoleView()->createMapper(QString(), 10, 10, 400, 300);
        QVERIFY2(resized, qPrintable(resizeMessage));
        QTRY_VERIFY2(pView->context(), "the 3D view asked for no context once it had a size");
        if (pView->isValid()) {
            qApp->processEvents();
            if (const QString refusal = rightfulRefusal(pView); !refusal.isEmpty()) {
                QSKIP(qPrintable(refusal));
            }
            QVERIFY2(smModernViewWarnings.isEmpty(), warningsSoFar().constData());
        } else {
            QTRY_VERIFY2(pView->findChild<QLabel*>() && pView->findChild<QLabel*>()->isVisible(), "the 3D view did not say it could not create a context once it had a size");
            QVERIFY2(smModernViewWarnings.size() == 1 && smModernViewWarnings.constFirst().contains(smFalseFailure), warningsSoFar().constData());
        }
    }

    // The 3D view has a minimum size, so in a map smaller than that it reaches under the controls
    void test_theControlsStayOverThe3DViewInASmallMap()
    {
        mudlet::self()->show();
        for (const bool modern : {false, true}) {
            QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(setConfig('experiment.3dmap.modernmapper', %1))").arg(modern ? qsl("true") : qsl("false"))));
            auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 10, 10, 300, 60);
            QVERIFY2(created, qPrintable(message));
            QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(setConfig('show3dMapView', true))")));
            qApp->processEvents();
            dlgMapper* pMapper = mpHost->mpMap->mapper();
            auto* pView = pMapper->findChild<QOpenGLWidget*>(qsl("glWidget"));
            QVERIFY2(pView && pView->inherits(modern ? "ModernGLWidget" : "GLWidget"), "the expected renderer did not make the 3D view, so this case covers nothing");
            const QPoint button = pMapper->toolButton_togglePanel->geometry().center();
            QVERIFY2(pView->geometry().contains(button), "the 3D view did not reach under the controls, so this case covers nothing");
            QVERIFY2(pMapper->childAt(button) == pMapper->toolButton_togglePanel, "the 3D view covers the button that toggles the controls");
        }
    }

    // Qt gives an OpenGL view no context at all in a window composed with another graphics API. A Null
    // QRhiWidget makes the window compose that way, standing in for the Direct3D, Metal or Vulkan that
    // QT_WIDGETS_RHI forces; platforms with no QRhi, such as offscreen, ignore it
    void test_a3DViewInAWindowNotDrawnWithOpenGLSaysSo()
    {
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(setConfig('experiment.3dmap.modernmapper', true))")));
        QWidget window;
        auto* pLayout = new QVBoxLayout(&window);
        auto* pOtherApi = new QRhiWidget();
        pOtherApi->setApi(QRhiWidget::Api::Null);
        pLayout->addWidget(pOtherApi);
        QOpenGLWidget* pSized = GLWidgetFactory::createGLWidget(mpHost->mpMap.data(), mpHost);
        QOpenGLWidget* pHidden = GLWidgetFactory::createGLWidget(mpHost->mpMap.data(), mpHost);
        QVERIFY2(pSized && pSized->inherits("ModernGLWidget") && pHidden && pHidden->inherits("ModernGLWidget"), "the modern renderer did not make the 3D views, so this case covers nothing");
        pLayout->addWidget(pSized);
        // As Geyser hides an embedded map
        pHidden->setFixedSize(0, 0);
        pLayout->addWidget(pHidden);
        window.resize(400, 600);
        const auto stopRecording = recordModernViewWarningsForThisScope();
        window.show();
        const auto noticeShowing = [](QOpenGLWidget* pView) {
            return pView->findChild<QLabel*>() && pView->findChild<QLabel*>()->isVisible();
        };
        QTRY_VERIFY2(pSized->context() || noticeShowing(pSized), "a 3D view shown with a size got no context and showed no notice");
        if (pSized->context()) {
            QSKIP("this platform composed the window without a QRhi, so the 3D view got a context and this case goes unchecked here");
        }
        QVERIFY2(!pSized->size().isEmpty(), "the 3D view had no size, so this case covers nothing");
        QVERIFY2(smModernViewWarnings.size() == 1 && smModernViewWarnings.filter(smFalseFailure).isEmpty(), warningsSoFar().constData());
        // Qt refuses the classic 3D view in this window too
        const QString classicAdvice = qsl("href=\"settings\"");
        QVERIFY2(!pSized->findChild<QLabel*>()->text().contains(classicAdvice), qPrintable(pSized->findChild<QLabel*>()->text()));

        // Lets the deferred show checks run, as the notice above may have come from the resize that showing sends first
        qApp->processEvents();
        QVERIFY2(pHidden->isVisible() && pHidden->size().isEmpty() && !noticeShowing(pHidden), "a 3D view with no size said it could not get a context it never asked for");
        // Values Qt ignores, so a QRhiWidget, not the environment, is what drew this window without OpenGL
        QVERIFY2(qEnvironmentVariableIsEmpty("QT_WIDGETS_RHI") && qEnvironmentVariableIsEmpty("QT_WIDGETS_RHI_BACKEND"), "the environment already sets a QRhi variable, so this case covers nothing");
        qputenv("QT_WIDGETS_RHI", QByteArrayLiteral("0"));
        qputenv("QT_WIDGETS_RHI_BACKEND", QByteArrayLiteral("vulkan"));
        const auto unsetIgnored = qScopeGuard([] {
            qunsetenv("QT_WIDGETS_RHI");
            qunsetenv("QT_WIDGETS_RHI_BACKEND");
        });
        pHidden->setFixedSize(400, 300);
        QTRY_VERIFY2(noticeShowing(pHidden), "a 3D view given a size got no context and showed no notice");
        QVERIFY2(!pHidden->context() && smModernViewWarnings.size() == 2, warningsSoFar().constData());
        const QString notice = pHidden->findChild<QLabel*>()->text();
        QVERIFY2(!notice.contains(qsl("QT_WIDGETS_RHI")) && !notice.contains(classicAdvice), qPrintable(notice));
    }

    // The notice blames only a variable Qt acted on; Qt reads its own copy at startup, so this reaches only the notice
    void test_theNoticeNamesOnlyTheVariablesQtHonours()
    {
        const QList<QByteArray> names{QByteArrayLiteral("QT_WIDGETS_RHI"), QByteArrayLiteral("QT_WIDGETS_RHI_BACKEND"), QByteArrayLiteral("QT_WIDGETS_HIGHDPI_DOWNSCALE")};
        for (const QByteArray& name : names) {
            QVERIFY2(qEnvironmentVariableIsEmpty(name.constData()), "the environment already sets a QRhi variable, so this case covers nothing");
        }
        const auto unsetAll = qScopeGuard([&names] {
            for (const QByteArray& name : names) {
                qunsetenv(name.constData());
            }
        });
        const auto forcing = [&names](const QList<const char*>& values) {
            for (qsizetype i = 0; i < names.size(); ++i) {
                if (values.at(i)) {
                    qputenv(names.at(i).constData(), QByteArray(values.at(i)));
                } else {
                    qunsetenv(names.at(i).constData());
                }
            }
            return ModernGLWidget::rhiForcingVariables();
        };
        QCOMPARE(forcing({"0", "vulkan", "0"}), QStringList());
        QCOMPARE(forcing({nullptr, "vulkan", nullptr}), QStringList());
        QCOMPARE(forcing({"1", "opengl", nullptr}), QStringList());
#if QT_CONFIG(vulkan)
        QCOMPARE(forcing({"1", "vulkan", nullptr}), (QStringList{qsl("QT_WIDGETS_RHI"), qsl("QT_WIDGETS_RHI_BACKEND")}));
        QCOMPARE(forcing({nullptr, "vulkan", "1"}), (QStringList{qsl("QT_WIDGETS_HIGHDPI_DOWNSCALE"), qsl("QT_WIDGETS_RHI_BACKEND")}));
#endif
#if defined(Q_OS_WIN) || QT_CONFIG(metal)
        QCOMPARE(forcing({"1", nullptr, nullptr}), QStringList{qsl("QT_WIDGETS_RHI")});
#else
        // Elsewhere Qt composes with OpenGL unless told otherwise
        QCOMPARE(forcing({"1", nullptr, nullptr}), QStringList());
#endif
    }

    // Replacing a 3D view in the same event-loop turn that inserted it must not let the show
    // its layout queued map the old widget as a window of its own
    void test_replacingThe3DViewLeavesNoStrayWindow()
    {
        mudlet::self()->slot_showMapperDialog();
        qApp->processEvents();
        QDockWidget* pDock = mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(mHostname));
        QVERIFY2(pDock && pDock->widget(), "slot_showMapperDialog() created no map dock, so this case covers nothing");
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(setConfig('show3dMapView', true))\n"
                                                                         "assert(getConfig('show3dMapView'))")));
        QPointer<QOpenGLWidget> pOldView = pDock->widget()->findChild<QOpenGLWidget*>(qsl("glWidget"));
        QVERIFY2(pOldView && pOldView->inherits("GLWidget"), "the classic renderer did not make the 3D view, so this case covers nothing");
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(setConfig('experiment.3dmap.modernmapper', true))\n"
                                                                         "assert(getConfig('show3dMapView'))")));
        auto* pNewView = pDock->widget()->findChild<QOpenGLWidget*>(qsl("glWidget"));
        QVERIFY2(pNewView && pNewView != pOldView && pNewView->inherits("ModernGLWidget"), "switching renderers did not replace the 3D view, so this case covers nothing");

        qApp->processEvents();
        QVERIFY2(pOldView, "the replaced 3D view was deleted inside processEvents(), so whether it was shown went unchecked");
        QVERIFY2(!pOldView->isVisible(), "a replaced 3D view came back as a window of its own");
    }
#endif

    // An embedded mapper stops redrawing once the toolbar's own map dock has
    // been opened and closed again. slot_showMapperDialog() repoints
    // TMap::mpMapper at the mapper it puts in that dock, and on hide restores
    // it only from mpConsole->mpDockableMapWidget - which is never where
    // createMapper() put the embedded one, so the restore matches nothing and
    // the QPointer is left null once the dock's own mapper dies with it. What
    // the player sees is rooms being created and never drawn until the profile
    // is reloaded.
    void test_theEmbeddedMapperSurvivesTheToolbarMapDockClosing()
    {
        // The toolbar refuses to build a dock over an existing embedded
        // mapper, so the dock has to predate it. createMapper() then closes
        // that dock for good, and the button shows and hides the embedded
        // mapper rather than leaving the profile with two maps.
        mudlet::self()->show();
        mudlet::self()->slot_showMapperDialog();
        const QString mapKey = qsl("map_%1").arg(mHostname);
        QPointer<QDockWidget> pDock = mudlet::self()->getMainWindowDockWidget(mapKey);
        QVERIFY2(pDock, "the toolbar action created no map dock, so this case covers nothing");
        QPointer<QWidget> pDockMapper = pDock->widget();
        QCOMPARE(mpHost->mpMap->mapper(), qobject_cast<dlgMapper*>(pDockMapper.data()));

        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        dlgMapper* pEmbedded = mpHost->mainConsoleView()->mpMapper.data();
        QVERIFY2(pEmbedded, "createMapper() left no embedded mapper to lose");
        QCOMPARE(mpHost->mpMap->mapper(), pEmbedded);
        QVERIFY2(!mudlet::self()->getMainWindowDockWidget(mapKey), "the toolbar's map dock is still there beside the embedded mapper");

        // deleteLater() posts a DeferredDelete that processEvents() will not deliver at loop level 0
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(pDock.isNull(), "the toolbar's map dock was forgotten rather than destroyed");
        QVERIFY2(pDockMapper.isNull(), "the toolbar's map dock's own mapper outlived it");
        QVERIFY2(mpHost->mpMap->mapper(), "closing the toolbar map dock left the map with no mapper at all, so nothing redraws it");
        QCOMPARE(mpHost->mpMap->mapper(), pEmbedded);
        QVERIFY2(frontendFollowsMapper(), "the map went back to the embedded mapper but core code still drives the dock's");

        qApp->processEvents();
        QVERIFY2(mpHost->mapperShown(), "the embedded mapper is not on screen, so the button below cannot be seen to hide it");
        mudlet::self()->slot_showMapperDialog();
        QVERIFY2(!mpHost->mapperShown(), "the toolbar map action did not hide the embedded mapper");
        mudlet::self()->slot_showMapperDialog();
        QVERIFY2(mpHost->mapperShown(), "the toolbar map action did not show the embedded mapper again");
        QVERIFY2(!mudlet::self()->getMainWindowDockWidget(mapKey), "the toolbar map action built its map dock again over the embedded mapper");
        QCOMPARE(mpHost->mpMap->mapper(), pEmbedded);
    }

    // A map widget that was opened and closed again used to refuse createMapper()
    // for the rest of the session, while Host::mapWidgetGeometry(), behind the
    // Lua getMapWidgetGeometry(), reported no map window at all: two answers to
    // the same question, with no Lua call that released the slot. A closed map
    // widget is not on screen, so the embedded mapper takes the slot and the
    // dock goes with it.
    void test_createMapperTakesOverFromAClosedMapWidget()
    {
        auto [opened, openMessage] = mpHost->openMapWidget(QString(), -1, -1, -1, -1);
        QVERIFY2(opened, qPrintable(openMessage));
        QVERIFY(mpHost->mainConsoleView()->mpDockableMapWidget);
        QVERIFY2(mpHost->mapWidgetGeometry().has_value(), "the map widget did not come up, so closing it below proves nothing");

        auto [closed, closeMessage] = mpHost->closeMapWidget();
        QVERIFY2(closed, qPrintable(closeMessage));
        QVERIFY2(!mpHost->mapWidgetGeometry().has_value(), "closeMapWidget() left the map widget on screen");
        QPointer<QDockWidget> pDock = mpHost->mainConsoleView()->mpDockableMapWidget;
        QPointer<QWidget> pDockMapper = pDock->widget();

        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        QVERIFY(mpHost->mainConsoleView()->mpMapper);
        // the embedded mapper is what draws the map now, not the dock's own one
        QCOMPARE(mpHost->mpMap->mapper(), mpHost->mainConsoleView()->mpMapper.data());

        // gone rather than merely hidden behind the embedded mapper - only the raw
        // pointer tells those two apart, the getter below reads the same "not on
        // screen" either way and would have passed before this was fixed
        QVERIFY(!mpHost->mainConsoleView()->mpDockableMapWidget);
        QVERIFY(!mpHost->mapWidgetGeometry().has_value());
        auto [reopened, reopenMessage] = mpHost->openMapWidget(QString(), -1, -1, -1, -1);
        QVERIFY2(!reopened, "openMapWidget() built a second map over the embedded mapper");
        QCOMPARE(reopenMessage, qsl("cannot create map widget. Do you already use an embedded mapper?"));
        auto [closedAgain, closeAgainMessage] = mpHost->closeMapWidget();
        QVERIFY(!closedAgain);
        QCOMPARE(closeAgainMessage, qsl("no map widget found to close"));
        QCOMPARE(mpHost->mpMap->mapper(), mpHost->mainConsoleView()->mpMapper.data());

        // openMapWidget() raised one and the mapper that replaced its widget raises
        // another, which is what tells a mapper package to set itself up again
        QVERIFY2(mapOpenEventCountIs(2), "the takeover did not raise mapOpenEvent for the mapper it put in the map widget's place");

        // deleteLater() posts a DeferredDelete that processEvents() will not deliver
        // at loop level 0, so forgetting the pointer and actually destroying the
        // widget are only told apart by sending that event by hand
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(pDock.isNull(), "the map widget was forgotten rather than destroyed, so it is still parented on the main window");
        QVERIFY2(pDockMapper.isNull(), "the map widget's own mapper outlived the dock that owned it");
        QVERIFY2(mpHost->mpMap->mapper(), "the map widget's death took the map's mapper with it");
        QCOMPARE(mpHost->mpMap->mapper(), mpHost->mainConsoleView()->mpMapper.data());
        QVERIFY2(frontendFollowsMapper(), "core code still drives the dead map widget's mapper");
    }

    // The profile's own map dock is hidden rather than destroyed when the main
    // toolbar hands the map to a main window dock of its own, and that dock, not
    // the hidden one, is then what draws the map. createMapper() takes the hidden
    // dock away and the embedded mapper takes the map over - the same thing it
    // already did for a profile that never had a dock of its own, which
    // test_theEmbeddedMapperSurvivesTheToolbarMapDockClosing above pins - rather
    // than refusing because a map is on screen somewhere. Pinned because the
    // refusal is now keyed on the profile's own dock alone.
    void test_createMapperTakesOverADockHiddenByTheToolbarMapAction()
    {
        auto [opened, openMessage] = mpHost->openMapWidget(QString(), -1, -1, -1, -1);
        QVERIFY2(opened, qPrintable(openMessage));
        dlgMapper* pOwnDockMapper = mpHost->mpMap->mapper();
        QVERIFY(pOwnDockMapper);

        mudlet::self()->slot_showMapperDialog();
        qApp->processEvents();
        QVERIFY2(mudlet::self()->findChild<QDockWidget*>(qsl("dockMap_%1_main").arg(mHostname)), "the toolbar action built no main window map dock, so this covers nothing");
        QVERIFY2(mpHost->mainConsoleView()->mpDockableMapWidget, "the toolbar action destroyed the profile's own map dock rather than hiding it");
        QVERIFY2(!mpHost->mapWidgetGeometry().has_value(), "the toolbar action left the profile's own map dock on screen");
        QVERIFY2(mpHost->mpMap->mapper() != pOwnDockMapper, "the main window dock did not take the map over, so this covers nothing");

        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        QVERIFY(!mpHost->mainConsoleView()->mpDockableMapWidget);
        QVERIFY(mpHost->mainConsoleView()->mpMapper);
        QCOMPARE(mpHost->mpMap->mapper(), mpHost->mainConsoleView()->mpMapper.data());
        QVERIFY2(!mudlet::self()->getMainWindowDockWidget(qsl("map_%1").arg(mHostname)), "the main window map dock is still there beside the embedded mapper");

        // and the map button, which toggles the embedded mapper now, leaves the
        // map with it rather than with either dock that is now gone
        mudlet::self()->slot_showMapperDialog();
        qApp->processEvents();
        QVERIFY2(mpHost->mpMap->mapper(), "the map button left the map with no mapper at all");
        QCOMPARE(mpHost->mpMap->mapper(), mpHost->mainConsoleView()->mpMapper.data());
    }

    // Companion guard to the above rather than a guard for the bug: a fix that
    // dropped the check instead of narrowing it to an on-screen map widget would
    // let a profile hold two mappers, only one of which the map is drawn through.
    void test_createMapperStillRefusesAnOpenMapWidget()
    {
        auto [opened, openMessage] = mpHost->openMapWidget(QString(), -1, -1, -1, -1);
        QVERIFY2(opened, qPrintable(openMessage));
        QVERIFY2(mpHost->mapWidgetGeometry().has_value(), "the map widget did not come up, so this covers nothing");
        dlgMapper* pDockMapper = mpHost->mpMap->mapper();
        QVERIFY(pDockMapper);

        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(!created, "createMapper() built an embedded mapper over a map widget that was on screen");
        QCOMPARE(message, qsl("cannot create mapper. Do you already use a map window?"));
        QVERIFY2(!mpHost->mainConsoleView()->mpMapper, "the refused call left an embedded mapper behind");
        QVERIFY(mpHost->mainConsoleView()->mpDockableMapWidget);
        QCOMPARE(mpHost->mpMap->mapper(), pDockMapper);
        QVERIFY2(mapOpenEventCountIs(1), "the refused createMapper() raised a mapOpenEvent of its own");
    }


    // TMainConsole::mapWidget(), which Host::mapWidgetGeometry() below answers
    // through, reads the dock's own hidden state rather than its visibility, so a
    // main window that is not on screen - minimised to the system tray - must not
    // make the map widget count as closed. Reading it the other way round would
    // destroy the map widget of anyone whose script ran while minimised.
    void test_createMapperStillRefusesAMapWidgetWhileTheMainWindowIsHidden()
    {
        mudlet::self()->show();
        auto [opened, openMessage] = mpHost->openMapWidget(QString(), -1, -1, -1, -1);
        QVERIFY2(opened, qPrintable(openMessage));
        mudlet::self()->hide();
        qApp->processEvents();

        QVERIFY2(!mpHost->mainConsoleView()->mpDockableMapWidget->isVisible(), "the map widget stayed visible with the main window hidden, so this covers nothing");
        QVERIFY2(mpHost->mapWidgetGeometry().has_value(), "a main window that is merely not on screen made the map widget itself count as closed");

        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(!created, "createMapper() took away the map widget of a profile whose main window was only minimised");
        QCOMPARE(message, qsl("cannot create mapper. Do you already use a map window?"));
        QVERIFY(mpHost->mainConsoleView()->mpDockableMapWidget);
        QVERIFY2(!mpHost->mainConsoleView()->mpMapper, "the refused call left an embedded mapper behind");
    }

    // TMap::mpMapper is what the map is painted through, and a window that
    // borrowed it can die without handing it back. A repeat createMapper() - which
    // Geyser.Mapper makes on every reposition - has to take the map back rather
    // than leave rooms being created and never drawn.
    void test_createMapperTakesTheMapBackWhenNothingIsDrawingIt()
    {
        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        dlgMapper* pEmbedded = mpHost->mainConsoleView()->mpMapper.data();
        QVERIFY(pEmbedded);

        mpHost->mpMap->setMapper(nullptr);
        QVERIFY2(!mpHost->mpMap->mapViewFrontend(), "clearing the map's mapper left core code a mapper to drive");

        auto [again, againMessage] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(again, qPrintable(againMessage));
        QVERIFY2(mpHost->mpMap->mapper(), "a repeat createMapper() left the map with no mapper at all");
        QCOMPARE(mpHost->mpMap->mapper(), pEmbedded);
        QVERIFY2(frontendFollowsMapper(), "the embedded mapper took the map back but core code was not given it");
        QVERIFY2(mapOpenEventCountIs(1), "taking the map back raised a second mapOpenEvent");
    }

    // The frontend pointer is a plain pointer beside the QPointer, so it is only
    // safe while TMap answers null for it once the mapper it names is gone.
    void test_mapViewFrontendIsNullOnceTheMapperIsDestroyed()
    {
        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        dlgMapper* pEmbedded = mpHost->mainConsoleView()->mpMapper.data();
        QVERIFY(pEmbedded);
        QCOMPARE(mpHost->mpMap->mapViewFrontend(), static_cast<TMapViewFrontend*>(pEmbedded));

        delete pEmbedded;

        QVERIFY(!mpHost->mpMap->mapper());
        QVERIFY2(!mpHost->mpMap->mapViewFrontend(), "TMap still hands core code the mapper that was just destroyed");
    }

    // The two halves of the takeover only meet when the profile holds an embedded
    // mapper and a map widget at once, which it can: with TMap::mpMapper left null
    // by a window that died holding it, the toolbar map action builds the profile a
    // map widget again even though the embedded mapper is still there. Closing that
    // widget and creating the mapper again has to leave the embedded one drawing the
    // map - without the explicit null, TMap::mpMapper would still point at the
    // widget's mapper, so nothing would hand the map back and the map would stop
    // being drawn as soon as the event loop ran the deferred delete.
    void test_createMapperTakesOverAMapWidgetThatWasDrawingTheMap()
    {
        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        dlgMapper* pEmbedded = mpHost->mainConsoleView()->mpMapper.data();
        QVERIFY(pEmbedded);

        mpHost->mpMap->setMapper(nullptr);
        mudlet::self()->slot_showMapperDialog();
        QVERIFY2(mpHost->mainConsoleView()->mpDockableMapWidget, "no map widget was built, so this covers nothing");
        QPointer<QWidget> pDockMapper = mpHost->mainConsoleView()->mpDockableMapWidget->widget();
        QCOMPARE(mpHost->mpMap->mapper(), qobject_cast<dlgMapper*>(pDockMapper.data()));
        mpHost->mainConsoleView()->mpDockableMapWidget->hide();

        auto [again, againMessage] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(again, qPrintable(againMessage));
        QCOMPARE(mpHost->mpMap->mapper(), pEmbedded);

        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(pDockMapper.isNull(), "the map widget was forgotten rather than destroyed");
        QVERIFY2(mpHost->mpMap->mapper(), "the map widget's death took the map's mapper with it");
        QCOMPARE(mpHost->mpMap->mapper(), pEmbedded);
    }

    void test_createMapperWithNoMapToLoad()
    {
        QVERIFY2(mpHost->mpMap->mpRoomDB->isEmpty(), "a freshly created profile was expected to have no rooms");

        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        QVERIFY(mpHost->mainConsoleView()->mpMapper);

        QVERIFY2(mapOpenEventCountIs(1), "createMapper() did not raise mapOpenEvent exactly once for a first-run profile");
        QVERIFY2(mapEventsAre(qsl("mapOpenEvent,sysMapWindowOpened")), "createMapper() raised sysMapLoaded with no map file to load");
    }

    // The map the profile saved last, loaded because nothing was in memory: sysMapLoaded comes once the map
    // is in place, before the window opening is announced
    void test_createMapperLoadsTheSavedMap()
    {
        TMap* pMap = mpHost->mpMap.data();
        QVERIFY(pMap->mpRoomDB->addArea(mPlayerAreaName) > 0);
        QVERIFY(pMap->addRoom(1));
        QVERIFY(mpHost->saveMapFile(QString()));
        pMap->mapClear();
        QVERIFY(pMap->mpRoomDB->isEmpty());

        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        QVERIFY2(pMap->mpRoomDB->getRoom(1), "createMapper() did not load the profile's saved map");
        QVERIFY2(mapEventsAre(qsl("sysMapLoaded,mapOpenEvent,sysMapWindowOpened")), "createMapper() did not raise sysMapLoaded once, before the window events");
    }

    // The same for the map widget, which loads through Host::loadMapForNewMapper() before its dock is shown;
    // sysMapLoaded waits for the dock, so a handler finds the map on screen
    void test_openMapWidgetLoadsTheSavedMap()
    {
        TMap* pMap = mpHost->mpMap.data();
        QVERIFY(pMap->addRoom(1));
        QVERIFY(mpHost->saveMapFile(QString()));
        pMap->mapClear();
        QVERIFY(pMap->mpRoomDB->isEmpty());
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("registerAnonymousEventHandler('sysMapLoaded', function() mapWidgetShownOnLoad = getMapWidgetGeometry() ~= nil end)")));

        auto [opened, message] = mpHost->openMapWidget(QString(), -1, -1, -1, -1);
        QVERIFY2(opened, qPrintable(message));
        QVERIFY2(pMap->mpRoomDB->getRoom(1), "openMapWidget() did not load the profile's saved map");
        QVERIFY2(mapEventsAre(qsl("sysMapLoaded,mapOpenEvent,sysMapWindowOpened")), "openMapWidget() did not raise sysMapLoaded once, before the window events");
        QVERIFY2(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(mapWidgetShownOnLoad == true)")), "sysMapLoaded fired before the map widget was on screen");
    }

    // The main toolbar map button runs mudlet::slot_showMapperDialog(). With a
    // script-embedded mapper alive it must not build the per-profile main
    // window dock: that dock takes over TMap::mpMapper - the only widget map
    // updates are painted through - and the embedded mapper then only repaints
    // on direct interaction, even after the dock is closed again.
    void test_toolbarMapActionLeavesEmbeddedMapperInCharge()
    {
        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        QVERIFY(mpHost->mainConsoleView()->mpMapper);
        QCOMPARE(mpHost->mpMap->mapper(), mpHost->mainConsoleView()->mpMapper.data());

        mudlet::self()->slot_showMapperDialog();

        QVERIFY2(!mudlet::self()->findChild<QDockWidget*>(qsl("dockMap_%1_main").arg(mHostname)), "the toolbar map action built a competing main window map dock over an embedded mapper");
        QCOMPARE(mpHost->mpMap->mapper(), mpHost->mainConsoleView()->mpMapper.data());
        QVERIFY2(mapOpenEventCountIs(1), "the toolbar map action raised mapOpenEvent over an existing embedded mapper");
    }

    // A script cannot destroy the embedded mapper widget, so deleting the
    // Geyser.Mapper that put it on screen has to shrink it out of sight, and the
    // next Geyser.Mapper has to be able to bring it back.
    void test_deletingAnEmbeddedGeyserMapperTakesTheMapOffTheScreen()
    {
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("__mapper = Geyser.Mapper:new({name = 'emcDeleted', x = 20, y = 30, width = 300, height = 200})")));
        const QPointer<dlgMapper> pMapper = mpHost->mainConsoleView()->mpMapper;
        QVERIFY2(pMapper, "Geyser.Mapper made no embedded mapper, so deleting it proves nothing");
        QVERIFY2(pMapper->geometry() == QRect(20, 30, 300, 200), "the embedded mapper is not where Geyser.Mapper put it, so this covers nothing");

        QVERIFY2(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("__mapper:delete()")), "deleting an embedded Geyser.Mapper raised a Lua error");
        QVERIFY2(pMapper, "deleting the Geyser.Mapper destroyed the embedded mapper widget, which the next one needs");
        QVERIFY2(pMapper->size() == QSize(0, 0),
                 qPrintable(qsl("the map is still on screen at %1x%2 after the Geyser.Mapper that put it there was deleted").arg(pMapper->width()).arg(pMapper->height())));

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("__mapper = Geyser.Mapper:new({name = 'emcAgain', x = 40, y = 50, width = 250, height = 150})")));
        QCOMPARE(mpHost->mainConsoleView()->mpMapper.data(), pMapper.data());
        QVERIFY2(pMapper->geometry() == QRect(40, 50, 250, 150), "a new Geyser.Mapper did not bring the map back after the last one was deleted");
    }

    // Geyser.Container:delete() deletes a user window's children before the
    // window itself, so the mapper is hidden while its window is still there,
    // and the widget goes with the window once the deferred delete runs.
    void test_deletingAUserWindowWithAnEmbeddedMapperInIt()
    {
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("__window = Geyser.UserWindow:new({name = 'emcWindow', x = 20, y = 20, width = 400, height = 300})\n"
                                                                         "__mapper = Geyser.Mapper:new({name = 'emcInWindow', x = 0, y = 0, width = '100%', height = '100%'}, __window)")));
        const QPointer<dlgMapper> pMapper = mpHost->mainConsoleView()->mpMapper;
        QVERIFY2(pMapper, "Geyser.Mapper made no embedded mapper in the user window, so deleting the window proves nothing");
        QVERIFY2(!pMapper->size().isEmpty(), "the embedded mapper in the user window has no size, so this covers nothing");

        QVERIFY2(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("__window:delete()")), "deleting a user window with an embedded mapper in it raised a Lua error");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(!mpHost->mainConsoleView()->mpMapper, "the embedded mapper outlived the user window it was in");
        QVERIFY2(!mpHost->mpMap->mapper(), "the map still names a mapper after the only one went with its user window");
        QVERIFY2(frontendFollowsMapper(), "core code still drives the embedded mapper that went with its user window");
    }

    // A Geyser.Mapper refused while the map window was on screen never placed the
    // embedded mapper. Deleting it after that window was closed must not make an
    // embedded mapper nobody asked for, which would also take the map window away.
    void test_deletingAGeyserMapperThatWasRefusedLeavesTheMapWindowAlone()
    {
        auto [opened, openMessage] = mpHost->openMapWidget(QString(), -1, -1, -1, -1);
        QVERIFY2(opened, qPrintable(openMessage));
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("__mapper = Geyser.Mapper:new({name = 'emcRefused', x = 20, y = 30, width = 300, height = 200})")));
        QVERIFY2(!mpHost->mainConsoleView()->mpMapper, "Geyser.Mapper made an embedded mapper over an open map window, so this covers nothing");

        auto [closed, closeMessage] = mpHost->closeMapWidget();
        QVERIFY2(closed, qPrintable(closeMessage));
        QVERIFY2(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("__mapper:delete()")), "deleting a refused Geyser.Mapper raised a Lua error");

        QVERIFY2(mpHost->mainConsoleView()->mpDockableMapWidget, "deleting a Geyser.Mapper that never placed the embedded mapper took the closed map window away");
        QVERIFY2(!mpHost->mainConsoleView()->mpMapper, "deleting a Geyser.Mapper that never placed the embedded mapper made one");
    }

    // The Toolbox map entry's label is recomputed as the menu opens so that it
    // says what the next activation will do. The update slot is driven
    // directly here - opening the real menu needs a user.
    void test_showMapMenuLabelSaysWhatTheNextActivationDoes()
    {
        mudlet::self()->slot_updateShowMapActionText();
        QCOMPARE(mudlet::self()->dactionShowMap->text(), mudlet::tr("Show map"));

        mudlet::self()->show();
        auto [created, message] = mpHost->mainConsoleView()->createMapper(QString(), 0, 0, 300, 300);
        QVERIFY2(created, qPrintable(message));
        qApp->processEvents();
        QVERIFY2(mpHost->mapperShown(), "the embedded mapper did not come up on screen, so the Hide map branch cannot be exercised");
        mudlet::self()->slot_updateShowMapActionText();
        QCOMPARE(mudlet::self()->dactionShowMap->text(), mudlet::tr("Hide map"));

        // What the menu entry itself runs - with a mapper alive this toggles it away
        mudlet::self()->slot_mapper();
        mudlet::self()->slot_updateShowMapActionText();
        QCOMPARE(mudlet::self()->dactionShowMap->text(), mudlet::tr("Show map"));
    }

private:
    void watchMapEvents()
    {
        mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("mapEventsSeen = {}\n"
                                                                 "for _, name in ipairs({'mapOpenEvent', 'sysMapWindowOpened', 'sysMapLoaded'}) do\n"
                                                                 "  registerAnonymousEventHandler(name, function(event) mapEventsSeen[#mapEventsSeen + 1] = event end)\n"
                                                                 "end"));
    }

    // Each opening raises the old name and then, straight after it, the new one
    bool mapOpenEventCountIs(const int expected) const
    {
        return mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("local opened = 0\n"
                                                                        "for i, event in ipairs(mapEventsSeen) do\n"
                                                                        "  if event == 'mapOpenEvent' then\n"
                                                                        "    assert(mapEventsSeen[i + 1] == 'sysMapWindowOpened')\n"
                                                                        "    opened = opened + 1\n"
                                                                        "  elseif event == 'sysMapWindowOpened' then\n"
                                                                        "    assert(mapEventsSeen[i - 1] == 'mapOpenEvent')\n"
                                                                        "  end\n"
                                                                        "end\n"
                                                                        "assert(opened == %1)")
                                                                            .arg(expected));
    }

    bool mapEventsAre(const QString& expected) const { return mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("assert(table.concat(mapEventsSeen, ',') == '%1')").arg(expected)); }

    void deleteProfileDirectory() const { TestProfile::removeProfileDirectory(mHostname); }
};

#include "EmbeddedMapperCreationTest.moc"
MUDLET_GROUPED_TEST_MAIN(EmbeddedMapperCreationTest)

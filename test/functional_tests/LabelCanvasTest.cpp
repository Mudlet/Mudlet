/***************************************************************************
 *   Copyright (C) 2026 by NeoPinoKommt - tommikop@hotmail.com             *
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
 * Covers the in-RAM QImage canvas layer on TLabel: allocation, image loading,
 * tile blitting, camera pan/zoom, label-to-canvas coordinate conversion,
 * PNG export, and cleanup via resetBackgroundImage().
 *
 * Run with: ctest -R LabelCanvasTest -V
 */

#include <QPainter>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <chrono>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TLabel.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TelnetServerStub.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class LabelCanvasTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QTemporaryDir mFixtureDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("LabelCanvas-Test-Host");
    QString mPort;
    const QString mLocalhost = qsl("localhost");
    QString mTilesetPath;
    QString mSavedPngPath;
    QString mBrokenImagePath;

    static constexpr QRect backdropArea{0, 0, 200, 200};
    static QColor backdropColour() { return QColor(255, 0, 255); }

    void runLua(const QString& script) { QVERIFY2(mpHost->getLuaInterpreter()->compileAndExecuteScript(script), qPrintable(script)); }

    QColor paintedColour(const QPoint& logical)
    {
        QTest::qWait(50ms);
        const QImage shot = mpHost->mainConsoleView()->mpMainFrame->grab(backdropArea).toImage();
        return shot.pixelColor((QPointF(logical) * shot.devicePixelRatio()).toPoint());
    }

    TLabel* target() const { return mpHost->mainConsoleView()->labelWidget(qsl("canvasTarget")); }

    void createTarget(int width, int height)
    {
        runLua(qsl("createLabel('canvasTarget', 0, 0, %1, %2, 1)").arg(width).arg(height));
        QVERIFY(target());
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        QVERIFY(mFixtureDir.isValid());
        mTilesetPath = qsl("%1/tileset.png").arg(mFixtureDir.path());
        mSavedPngPath = qsl("%1/saved_canvas.png").arg(mFixtureDir.path());
        mBrokenImagePath = qsl("%1/not_an_image.png").arg(mFixtureDir.path());

        // 16x8 tileset: left 8x8 tile is red, right 8x8 tile is blue
        QImage tileset(16, 8, QImage::Format_ARGB32);
        tileset.fill(Qt::transparent);
        QPainter p(&tileset);
        p.fillRect(0, 0, 8, 8, QColor(255, 0, 0));
        p.fillRect(8, 0, 8, 8, QColor(0, 0, 255));
        p.end();
        QVERIFY(tileset.save(mTilesetPath, "PNG"));

        QFile broken(mBrokenImagePath);
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("invalid image bytes");
        broken.close();

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);

        QDir(MudletApp::getMudletPath(enums::profileHomePath, mHostname)).removeRecursively();

        mpHost = TestProfile::create(mHostname, mLocalhost, mPort);
        if (!mpHost) {
            QFAIL("No active host available for the test.");
        }
        if (!TestProfile::waitForConnection(mpHost)) {
            QFAIL("Could not connect with the host.");
        }

        mudlet::self()->resize(1200, 800);
        QTest::qWait(100ms);
    }

    void cleanupTestCase()
    {
        delete mpServer;
        mpServer = nullptr;
        mpHost = nullptr;
        if (mudlet::self()) {
            const QString path = MudletApp::getMudletPath(enums::profileHomePath, mHostname);
            delete mudlet::self();
            QDir(path).removeRecursively();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init()
    {
        QVERIFY(mpHost);
        QVERIFY(mpHost->mainConsoleView());
        runLua(qsl("createLabel('canvasBackdrop', 0, 0, %1, %2, 1)").arg(backdropArea.width()).arg(backdropArea.height()));
        runLua(qsl("setBackgroundColor('canvasBackdrop', %1, %2, %3, 255)").arg(backdropColour().red()).arg(backdropColour().green()).arg(backdropColour().blue()));
        QCOMPARE(paintedColour(QPoint(10, 10)), backdropColour());
    }

    void cleanup()
    {
        for (const auto& name : {qsl("canvasTarget"), qsl("canvasBackdrop")}) {
            mpHost->deleteLabel(name);
        }
    }

    void test_blankCanvasAllocationAndDimensions()
    {
        createTarget(100, 100);
        TLabel* pLabel = target();
        QVERIFY(pLabel);
        QVERIFY(!pLabel->hasCanvas());

        runLua(qsl("assert(setLabelCanvas('canvasTarget', 64, 32) == true)"));
        QVERIFY(pLabel->hasCanvas());
        QCOMPARE(pLabel->canvasSize(), QSize(64, 32));
        QVERIFY(pLabel->showsImage());
    }

    void test_blitTileAndPixelRendering()
    {
        createTarget(100, 100);
        runLua(qsl("setBackgroundColor('canvasTarget', 0, 0, 0, 0)"));
        runLua(qsl("assert(setLabelCanvas('canvasTarget', 16, 16) == true)"));

        // Blit red tile (0,0,8,8) at top-left (0,0) and blue tile (8,0,8,8) at bottom-right (8,8)
        runLua(qsl("assert(blitLabelTile('canvasTarget', 0, 0, [[%1]], 0, 0, 8, 8) == true)").arg(mTilesetPath));
        runLua(qsl("assert(blitLabelTile('canvasTarget', 8, 8, [[%1]], 8, 0, 8, 8) == true)").arg(mTilesetPath));

        // 16x16 canvas stretched to 100x100 label: (25, 25) is red quadrant, (75, 75) is blue quadrant
        QCOMPARE(paintedColour(QPoint(25, 25)), QColor(255, 0, 0));
        QCOMPARE(paintedColour(QPoint(75, 75)), QColor(0, 0, 255));
        // Unpainted top-right quadrant stays transparent, showing magenta backdrop
        QCOMPARE(paintedColour(QPoint(75, 25)), backdropColour());
    }

    void test_cameraViewPanAndZoom()
    {
        createTarget(100, 100);
        runLua(qsl("assert(setLabelCanvas('canvasTarget', 32, 32) == true)"));
        runLua(qsl("assert(blitLabelTile('canvasTarget', 0, 0, [[%1]], 0, 0, 8, 8) == true)").arg(mTilesetPath));
        runLua(qsl("assert(blitLabelTile('canvasTarget', 16, 16, [[%1]], 8, 0, 8, 8) == true)").arg(mTilesetPath));

        // Center camera on (4, 4) at 4x zoom -> entire 100x100 label views 25x25 around (4, 4), which is inside the red 8x8 tile
        runLua(qsl("assert(setLabelCanvasView('canvasTarget', 4, 4, 4.0) == true)"));
        QCOMPARE(paintedColour(QPoint(50, 50)), QColor(255, 0, 0));

        // Pan camera to (20, 20) at 4x zoom -> center is now inside the blue tile at (16..23, 16..23)
        runLua(qsl("assert(setLabelCanvasView('canvasTarget', 20, 20, 4.0) == true)"));
        QCOMPARE(paintedColour(QPoint(50, 50)), QColor(0, 0, 255));
    }

    void test_labelToCanvasCoordinateMapping()
    {
        createTarget(100, 100);
        runLua(qsl("assert(setLabelCanvas('canvasTarget', 200, 100) == true)"));

        // Full-canvas mode (no camera view set): label (50, 50) -> canvas (100, 50)
        runLua(qsl("local cx, cy = getLabelCanvasCoord('canvasTarget', 50, 50); assert(math.abs(cx - 100) < 0.01 and math.abs(cy - 50) < 0.01)"));

        // Camera view mode centered at (40, 20) with 2x zoom:
        // Label center (50, 50) -> (40, 20); label top-left (0, 0) -> (40 - 25, 20 - 25) = (15, -5)
        runLua(qsl("assert(setLabelCanvasView('canvasTarget', 40, 20, 2.0) == true)"));
        runLua(qsl("local cx, cy = getLabelCanvasCoord('canvasTarget', 50, 50); assert(math.abs(cx - 40) < 0.01 and math.abs(cy - 20) < 0.01)"));
        runLua(qsl("local cx, cy = getLabelCanvasCoord('canvasTarget', 0, 0); assert(math.abs(cx - 15) < 0.01 and math.abs(cy - (-5)) < 0.01)"));
    }

    void test_saveAndReloadCanvasPng()
    {
        createTarget(100, 100);
        runLua(qsl("assert(setLabelCanvas('canvasTarget', 16, 8) == true)"));
        runLua(qsl("assert(blitLabelTile('canvasTarget', 0, 0, [[%1]], 0, 0, 8, 8) == true)").arg(mTilesetPath));
        runLua(qsl("assert(blitLabelTile('canvasTarget', 8, 0, [[%1]], 8, 0, 8, 8) == true)").arg(mTilesetPath));

        runLua(qsl("assert(saveLabelCanvas('canvasTarget', [[%1]]) == true)").arg(mSavedPngPath));
        QVERIFY(QFile::exists(mSavedPngPath));

        // Load the exported PNG into a fresh canvas label and verify dimensions and pixel colors
        mpHost->deleteLabel(qsl("canvasTarget"));
        createTarget(100, 100);
        runLua(qsl("assert(setLabelCanvas('canvasTarget', [[%1]]) == true)").arg(mSavedPngPath));

        TLabel* pLabel = target();
        QVERIFY(pLabel);
        QCOMPARE(pLabel->canvasSize(), QSize(16, 8));
        QCOMPARE(paintedColour(QPoint(25, 50)), QColor(255, 0, 0));
        QCOMPARE(paintedColour(QPoint(75, 50)), QColor(0, 0, 255));
    }

    void test_resetBackgroundImageClearsCanvas()
    {
        createTarget(100, 100);
        runLua(qsl("setBackgroundColor('canvasTarget', 0, 0, 0, 0)"));
        runLua(qsl("assert(setLabelCanvas('canvasTarget', 16, 16) == true)"));
        runLua(qsl("assert(blitLabelTile('canvasTarget', 0, 0, [[%1]], 0, 0, 8, 8) == true)").arg(mTilesetPath));
        QCOMPARE(paintedColour(QPoint(25, 25)), QColor(255, 0, 0));

        runLua(qsl("resetBackgroundImage('canvasTarget')"));

        TLabel* pLabel = target();
        QVERIFY(pLabel);
        QVERIFY(!pLabel->hasCanvas());
        QCOMPARE(paintedColour(QPoint(25, 25)), backdropColour());
    }

    void test_invalidArgumentsReturnNilAndError()
    {
        createTarget(100, 100);
        runLua(qsl("local ok, err = setLabelCanvas('missingLabel', 16, 16); assert(ok == nil and type(err) == 'string')"));
        runLua(qsl("local ok, err = setLabelCanvas('canvasTarget', 0, 16); assert(ok == nil and type(err) == 'string')"));
        runLua(qsl("local ok, err = setLabelCanvas('canvasTarget', [[%1]]); assert(ok == nil and type(err) == 'string')").arg(mBrokenImagePath));
        runLua(qsl("local ok, err = blitLabelTile('canvasTarget', 0, 0, [[%1]], 0, 0, 8, 8); assert(ok == nil and type(err) == 'string')").arg(mTilesetPath));
        runLua(qsl("local ok, err = setLabelCanvasView('canvasTarget', 0, 0, 1.0); assert(ok == nil and type(err) == 'string')"));
        runLua(qsl("local ok, err = getLabelCanvasCoord('canvasTarget', 10, 10); assert(ok == nil and type(err) == 'string')"));
        runLua(qsl("local ok, err = saveLabelCanvas('canvasTarget', [[%1]]); assert(ok == nil and type(err) == 'string')").arg(mSavedPngPath));
    }
};

#include "LabelCanvasTest.moc"
MUDLET_GROUPED_TEST_MAIN(LabelCanvasTest)

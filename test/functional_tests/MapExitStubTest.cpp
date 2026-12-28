/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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
 * The 2D mapper paints rooms over the exit lines, stubs included, so a stub
 * only shows where it reaches past its room and the border around it. Those
 * grow with the room size setting, and a room next door covers whatever of
 * the stub reaches it. Each painting case here checks that the rooms were
 * painted, that at least as much of the stub as its end dot covers still
 * shows, and that it shows along the stub's direction, at least half a cell
 * out. One more case checks that a refused stub is reported in the Errors
 * console.
 *
 * Why not a spec: the only evidence is pixels, and the area image export a
 * script can ask for draws no stubs; nor can a script read the Errors console.
 *
 * Run with: ctest -R MapExitStubTest -V
 */

#include <QPixmap>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <algorithm>
#include <cmath>
#include <numbers>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "T2DMap.h"
#include "TArea.h"
#include "TMap.h"
#include "TRoom.h"
#include "TRoomDB.h"
#include "TelnetServerStub.h"
#include "dlgMapper.h"
#include "mudlet.h"

#include "GroupedTest.h"

class MapExitStubTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mProfileName = qsl("MapExitStub-Test");
    const QString mLocalhost = qsl("localhost");
    QString mPort;

    static constexpr int kWidgetWidth = 600;
    static constexpr int kWidgetHeight = 400;
    // Eighty pixels a room, so the stub's dot is sixteen across
    static constexpr double kZoom = 5.0;
    static constexpr int kStubRoomId = 1;
    static constexpr int kNeighbourRoomId = 2;
    // Parked off screen, so its highlight cannot cover the stub
    static constexpr int kPlayerRoomId = 999;
    static constexpr int kPlayerRoomY = 1000;
    // Ids above 255 take their colour from mCustomEnvColors
    static constexpr int kEnvRoom = 501;
    static constexpr int kEnvNeighbour = 502;

    static QColor exitColour() { return QColor(0, 255, 128); }
    static QColor roomColour() { return QColor(255, 128, 0); }
    static QColor neighbourColour() { return QColor(64, 64, 255); }

    // Antialiasing is off, so everything is painted in its own colour
    static bool coloured(const QColor& pixel, const QColor& colour)
    {
        return qAbs(pixel.red() - colour.red()) <= 8 && qAbs(pixel.green() - colour.green()) <= 8 && qAbs(pixel.blue() - colour.blue()) <= 8;
    }

    void deleteProfileDirectory() const
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, mProfileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

    TMap* map() const { return mpHost->mpMap.data(); }

    bool addRoomAt(const int id, const int areaId, const int x, const int y, const int environment = kEnvRoom) const
    {
        if (!map()->addRoom(id) || !map()->setRoomArea(id, areaId) || !map()->setRoomCoordinates(id, x, y, 0)) {
            return false;
        }
        map()->mpRoomDB->getRoom(id)->environment = environment;
        return true;
    }

    QString saveFrame(const QImage& frame, const QString& label) const
    {
        const QString framePath = qsl("%1/MapExitStubTest-%2.png").arg(QDir::tempPath(), label);
        return frame.save(framePath) ? framePath : qsl("(could not be saved to %1)").arg(framePath);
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

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        QVERIFY2(mpServer->serverPort() != 0, "the telnet stub did not start listening");
        mPort = QString::number(mpServer->serverPort());

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        mudlet::self()->mSkipDefaultPackageInstall = true;
        deleteProfileDirectory();

        mpHost = TestProfile::create(mProfileName, mLocalhost, mPort);
        QVERIFY(mpHost);
        QVERIFY2(TestProfile::waitForConnection(mpHost), "could not connect to the telnet stub");
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        if (mudlet::self()) {
            deleteProfileDirectory();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void test_aStubsDotShowsPastItsRoom_data()
    {
        QTest::addColumn<double>("roomSize");
        QTest::addColumn<int>("direction");
        QTest::addColumn<bool>("bordersShown");
        QTest::addColumn<int>("roomBorderThickness");
        QTest::addColumn<bool>("roomBorderColour");
        QTest::addColumn<bool>("round");
        // A room in the next cell along the stub, which is painted over whatever of the stub reaches it
        QTest::addColumn<bool>("neighbour");
        // Small rooms leave the stub at its half cell
        QTest::addColumn<bool>("halfCellLong");

        QTest::newRow("size 3, east") << 0.3 << int(DIR_EAST) << true << 0 << false << false << false << true;
        QTest::newRow("default size, east") << 0.5 << int(DIR_EAST) << true << 0 << false << false << false << true;
        QTest::newRow("size 8, east") << 0.8 << int(DIR_EAST) << true << 0 << false << false << false << false;
        QTest::newRow("size 9, north") << 0.9 << int(DIR_NORTH) << true << 0 << false << false << false << false;
        QTest::newRow("size 10, west") << 1.0 << int(DIR_WEST) << true << 0 << false << false << false << false;
        QTest::newRow("size 11, south") << 1.1 << int(DIR_SOUTH) << true << 0 << false << false << false << false;
        QTest::newRow("size 9, northeast") << 0.9 << int(DIR_NORTHEAST) << true << 0 << false << false << false << false;
        QTest::newRow("size 10, southwest") << 1.0 << int(DIR_SOUTHWEST) << true << 0 << false << false << false << false;
        QTest::newRow("size 10, borders off") << 1.0 << int(DIR_EAST) << false << 0 << false << false << false << false;
        QTest::newRow("size 8, thick room border") << 0.8 << int(DIR_EAST) << true << 4 << false << false << false << false;
        // A room's own border is drawn even with borders turned off
        QTest::newRow("size 8, borders off, thick room border") << 0.8 << int(DIR_SOUTH) << false << 4 << false << false << false << false;
        QTest::newRow("size 10, borders off, room border colour") << 1.0 << int(DIR_NORTH) << false << 0 << true << false << false << false;
        QTest::newRow("size 10, round rooms") << 1.0 << int(DIR_EAST) << true << 0 << false << true << false << false;
        QTest::newRow("size 11, round rooms, northwest") << 1.1 << int(DIR_NORTHWEST) << true << 0 << false << true << false << false;
        QTest::newRow("size 9, round rooms, thick room border, northeast") << 0.9 << int(DIR_NORTHEAST) << true << 4 << false << true << false << false;
        // The gap between the two rooms only just holds the dot
        QTest::newRow("size 7, room next door") << 0.7 << int(DIR_EAST) << true << 0 << false << false << true << false;
        QTest::newRow("size 8, borders off, room next door") << 0.8 << int(DIR_EAST) << false << 0 << false << false << true << false;
        QTest::newRow("size 10, round rooms, room next door northeast") << 1.0 << int(DIR_NORTHEAST) << true << 0 << false << true << true << false;
    }

    void test_aStubsDotShowsPastItsRoom()
    {
        QFETCH(double, roomSize);
        QFETCH(int, direction);
        QFETCH(bool, bordersShown);
        QFETCH(int, roomBorderThickness);
        QFETCH(bool, roomBorderColour);
        QFETCH(bool, round);
        QFETCH(bool, neighbour);
        QFETCH(bool, halfCellLong);

        TMap* pMap = map();
        pMap->mapClear();
        pMap->mCustomEnvColors[kEnvRoom] = roomColour();
        pMap->mCustomEnvColors[kEnvNeighbour] = neighbourColour();
        const int areaId = pMap->mpRoomDB->addArea(qsl("Stub Area"));
        QVERIFY(areaId > 0);
        QVERIFY(addRoomAt(kPlayerRoomId, areaId, 0, kPlayerRoomY));
        QVERIFY(addRoomAt(kStubRoomId, areaId, 0, 0));
        if (neighbour) {
            const QVector3D step = TMap::scmUnitVectors.value(direction);
            // scmUnitVectors points north at -y, the drawing direction, but room coordinates have north at +y
            QVERIFY(addRoomAt(kNeighbourRoomId, areaId, qRound(step.x()), -qRound(step.y()), kEnvNeighbour));
        }
        TRoom* pRoom = pMap->mpRoomDB->getRoom(kStubRoomId);
        pRoom->setExitStub(direction, true);
        QVERIFY(pRoom->exitStubs.contains(direction));
        pRoom->mBorderThickness = roomBorderThickness;
        pRoom->mBorderColor = roomBorderColour ? QColor(Qt::white) : QColor();
        pMap->mRoomIdHash[pMap->mProfileName] = kPlayerRoomId;
        pMap->mNewMove = false;
        pMap->setDefaultAreaShown(false);

        mpHost->mRoomSize = roomSize;
        mpHost->mRoomBorderSize = 10.0;
        // A hairline stub, so the pixels counted are the dot's rather than the line's
        mpHost->mLineSize = 100.0;
        mpHost->mMapperUseAntiAlias = false;
        mpHost->mMapperShowGrid = false;
        mpHost->mMapperShowRoomBorders = bordersShown;
        mpHost->mRoomBorderColor = QColor(Qt::white);
        mpHost->mMapperCenterSmallAreas = false;
        mpHost->mBgColor_2 = QColor(Qt::black);
        mpHost->mFgColor_2 = exitColour();
        mpHost->mMapInfoContributors.clear();

        if (!pMap->mapper()) {
            mpHost->showHideOrCreateMapper(false);
        }
        QVERIFY(pMap->mapper());
        T2DMap* p2dMap = pMap->mapper()->mp2dMap;
        QVERIFY(p2dMap);
        p2dMap->init();
        p2dMap->resize(kWidgetWidth, kWidgetHeight);
        // paintEvent() re-centres on the player unless the player's room, mRoomID and mShiftMode all agree
        p2dMap->mRoomID = kPlayerRoomId;
        p2dMap->mShiftMode = true;
        p2dMap->mPick = false;
        p2dMap->mAreaID = areaId;
        p2dMap->mMapCenterX = 0;
        p2dMap->mMapCenterY = 0;
        p2dMap->mMapCenterZ = 0;
        p2dMap->mMultiSelectionSet.clear();
        p2dMap->mShowRoomID = false;
        p2dMap->mBubbleMode = round;
        pMap->mpRoomDB->getArea(areaId)->set2DMapZoom(kZoom);

        QPixmap target(kWidgetWidth, kWidgetHeight);
        target.fill(Qt::black);
        p2dMap->render(&target, QPoint(), QRegion(), QWidget::DrawWindowBackground);
        p2dMap->mBubbleMode = false;
        const QImage frame = target.toImage();

        const double cell = p2dMap->mRoomWidth;
        QCOMPARE(cell, kWidgetHeight / kZoom);

        // Rooms are painted over the stub, so every pixel left in its colour is a pixel of it that shows
        int stubPixelsShown = 0;
        QPointF stubSum;
        int roomPixels = 0;
        QPointF roomSum;
        int neighbourPixels = 0;
        for (int y = 0; y < frame.height(); ++y) {
            for (int x = 0; x < frame.width(); ++x) {
                const QColor pixel = frame.pixelColor(x, y);
                if (coloured(pixel, exitColour())) {
                    ++stubPixelsShown;
                    stubSum += QPointF(x, y);
                } else if (coloured(pixel, roomColour())) {
                    ++roomPixels;
                    roomSum += QPointF(x, y);
                } else if (coloured(pixel, neighbourColour())) {
                    ++neighbourPixels;
                }
            }
        }
        const QString frameTag = QString::fromLatin1(QTest::currentDataTag());

        // Otherwise the whole stub would show however long it was
        const double fill = roomSize * cell;
        const int wholeRoom = static_cast<int>(0.9 * (round ? std::numbers::pi * fill * fill / 4.0 : fill * fill));
        if (roomPixels < wholeRoom || (neighbour && neighbourPixels < wholeRoom)) {
            QFAIL(qPrintable(qsl("the rooms were not painted: %1 and %2 pixels of them show, short of %3 each - the frame is at %4")
                                     .arg(QString::number(roomPixels), QString::number(neighbourPixels), QString::number(wholeRoom), saveFrame(frame, frameTag))));
        }

        // The dot on the stub's end is a fifth of a room across
        const double dotRadius = 0.1 * cell;
        const int wholeDot = static_cast<int>(0.9 * std::numbers::pi * dotRadius * dotRadius);
        if (stubPixelsShown < wholeDot) {
            QFAIL(qPrintable(qsl("only %1 pixels of the stub show, short of the %2 its end dot covers - the frame is at %3")
                                     .arg(QString::number(stubPixelsShown), QString::number(wholeDot), saveFrame(frame, frameTag))));
        }

        // Nearly all of what shows is the dot, so where it shows is where the dot is
        const QPointF dot = stubSum / stubPixelsShown - roomSum / roomPixels;
        const QVector3D step = TMap::scmUnitVectors.value(direction);
        const double stepLength = std::hypot(step.x(), step.y());
        const double reach = (dot.x() * step.x() + dot.y() * step.y()) / stepLength;
        const double offAxis = std::abs(dot.x() * step.y() - dot.y() * step.x()) / stepLength;
        const double halfCell = 0.5 * cell * stepLength;
        constexpr double tolerance = 3.0;
        if (offAxis > tolerance || reach < halfCell - tolerance || (halfCellLong && reach > halfCell + tolerance)) {
            QFAIL(qPrintable(qsl("the stub's dot shows %1 pixels out and %2 off its direction, where half a cell is %3 - the frame is at %4")
                                     .arg(QString::number(reach, 'f', 1), QString::number(offAxis, 'f', 1), QString::number(halfCell, 'f', 1), saveFrame(frame, frameTag))));
        }
    }

    void test_aStubsDotSitsOnItsLine_data()
    {
        QTest::addColumn<double>("zoom");
        QTest::addColumn<double>("pixelRatio");
        QTest::addColumn<bool>("antialias");
        QTest::addColumn<int>("direction");
        // One cell east of the centre, so with a fractional cell the room's centre is off the pixel grid too
        QTest::addColumn<int>("roomX");
        // Where the map sits in what it is painted into, as a window has it beside other widgets
        QTest::addColumn<int>("mapLeft");

        QTest::newRow("antialiased, whole cells") << 5.0 << 1.0 << true << int(DIR_EAST) << 0 << 0;
        QTest::newRow("antialiased, fractional cells") << 5.3 << 1.0 << true << int(DIR_EAST) << 1 << 0;
        QTest::newRow("antialiased, fractional cells, northeast") << 5.3 << 1.0 << true << int(DIR_NORTHEAST) << 1 << 0;
        QTest::newRow("antialiased, fractional cells, 2x") << 5.3 << 2.0 << true << int(DIR_EAST) << 1 << 0;
        QTest::newRow("antialiased, fractional cells, 1.5x, south") << 4.7 << 1.5 << true << int(DIR_SOUTH) << 1 << 0;
        QTest::newRow("antialiased, fractional cells, 1.5x, southwest") << 4.7 << 1.5 << true << int(DIR_SOUTHWEST) << 1 << 0;
        QTest::newRow("aliased, fractional cells, 2x, northwest") << 5.3 << 2.0 << false << int(DIR_NORTHWEST) << 1 << 0;
        QTest::newRow("antialiased, fractional cells, 1.5x, right of the window") << 4.7 << 1.5 << true << int(DIR_EAST) << 1 << 2 * kWidgetWidth;
    }

    // The dot is drawn once and stamped at each stub's end, so it must land on the end at any cell size and pixel
    // ratio, and nothing of the stub may show anywhere but along it
    void test_aStubsDotSitsOnItsLine()
    {
        QFETCH(double, zoom);
        QFETCH(double, pixelRatio);
        QFETCH(bool, antialias);
        QFETCH(int, direction);
        QFETCH(int, roomX);
        QFETCH(int, mapLeft);

        TMap* pMap = map();
        pMap->mapClear();
        pMap->mCustomEnvColors[kEnvRoom] = roomColour();
        const int areaId = pMap->mpRoomDB->addArea(qsl("Stub Dot Area"));
        QVERIFY(areaId > 0);
        QVERIFY(addRoomAt(kPlayerRoomId, areaId, 0, kPlayerRoomY));
        QVERIFY(addRoomAt(kStubRoomId, areaId, roomX, 0));
        TRoom* pRoom = pMap->mpRoomDB->getRoom(kStubRoomId);
        pRoom->setExitStub(direction, true);
        QVERIFY(pRoom->exitStubs.contains(direction));
        pRoom->mBorderThickness = 0;
        pRoom->mBorderColor = QColor();
        pMap->mRoomIdHash[pMap->mProfileName] = kPlayerRoomId;
        pMap->mNewMove = false;
        pMap->setDefaultAreaShown(false);

        // A small room, so the stub keeps its half cell and its line shows between the room and the dot
        mpHost->mRoomSize = 0.3;
        mpHost->mRoomBorderSize = 10.0;
        mpHost->mLineSize = 100.0;
        mpHost->mMapperUseAntiAlias = antialias;
        mpHost->mMapperShowGrid = false;
        mpHost->mMapperShowRoomBorders = false;
        mpHost->mMapperCenterSmallAreas = false;
        mpHost->mBgColor_2 = QColor(Qt::black);
        mpHost->mFgColor_2 = exitColour();
        mpHost->mMapInfoContributors.clear();

        if (!pMap->mapper()) {
            mpHost->showHideOrCreateMapper(false);
        }
        QVERIFY(pMap->mapper());
        T2DMap* p2dMap = pMap->mapper()->mp2dMap;
        QVERIFY(p2dMap);
        p2dMap->init();
        p2dMap->resize(kWidgetWidth, kWidgetHeight);
        p2dMap->mRoomID = kPlayerRoomId;
        p2dMap->mShiftMode = true;
        p2dMap->mPick = false;
        p2dMap->mAreaID = areaId;
        p2dMap->mMapCenterX = 0;
        p2dMap->mMapCenterY = 0;
        p2dMap->mMapCenterZ = 0;
        p2dMap->mMultiSelectionSet.clear();
        p2dMap->mShowRoomID = false;
        p2dMap->mBubbleMode = false;
        pMap->mpRoomDB->getArea(areaId)->set2DMapZoom(zoom);

        QPixmap target(QSize(mapLeft + kWidgetWidth, kWidgetHeight) * pixelRatio);
        target.setDevicePixelRatio(pixelRatio);
        target.fill(Qt::black);
        p2dMap->render(&target, QPoint(mapLeft, 0), QRegion(), QWidget::DrawWindowBackground);
        const QImage frame = target.toImage().copy(QRectF(QPointF(mapLeft, 0.0) * pixelRatio, QSizeF(kWidgetWidth, kWidgetHeight) * pixelRatio).toRect());
        const QString frameTag = QString::fromLatin1(QTest::currentDataTag());

        const double cell = p2dMap->mRoomWidth;
        // The cell is a float
        QVERIFY(qAbs(cell - kWidgetHeight / zoom) < 1e-3);
        QVERIFY2(!frameTag.contains(qsl("fractional")) || std::abs(cell - std::round(cell)) > 0.05, "a fractional row drew whole cells");

        // In logical pixels. The room is the only orange; the stub is the only colour with no red in it, and how
        // much of it a pixel holds is its green, as it is blended over black
        QPointF roomSum;
        int roomPixels = 0;
        QVector<std::pair<QPointF, double>> stubPixels;
        for (int y = 0; y < frame.height(); ++y) {
            for (int x = 0; x < frame.width(); ++x) {
                const QColor pixel = frame.pixelColor(x, y);
                const QPointF at = QPointF(x + 0.5, y + 0.5) / pixelRatio;
                if (pixel.red() > 200 && qAbs(pixel.green() - 128) < 40 && pixel.blue() < 40) {
                    roomSum += at;
                    ++roomPixels;
                } else if (pixel.red() < 40 && pixel.green() > 24) {
                    stubPixels.append({at, pixel.green() / 255.0});
                }
            }
        }
        if (roomPixels == 0 || stubPixels.isEmpty()) {
            QFAIL(qPrintable(
                    qsl("%1 pixels of the room and %2 of the stub show - the frame is at %3").arg(QString::number(roomPixels), QString::number(stubPixels.size()), saveFrame(frame, frameTag))));
        }

        const QPointF centre = roomSum / roomPixels;
        const QVector3D step = TMap::scmUnitVectors.value(direction);
        const QPointF unit = QPointF(step.x(), step.y()) / std::hypot(step.x(), step.y());
        const QPointF normal(-unit.y(), unit.x());
        const double halfCell = 0.5 * cell * std::hypot(step.x(), step.y());
        const QPointF end = centre + QPointF(step.x(), step.y()) * 0.5 * cell;
        const double dotRadius = 0.1 * cell;

        // The dot is round and the line runs through its middle, so across the line the stub balances on it;
        // along it, the dot's far edge is where the stub stops
        double weight = 0.0;
        double across = 0.0;
        double farthest = 0.0;
        double strayDistance = 0.0;
        QPointF stray;
        for (const auto& [at, w] : std::as_const(stubPixels)) {
            const QPointF d = at - centre;
            const double along = QPointF::dotProduct(d, unit);
            const double side = QPointF::dotProduct(d, normal);
            weight += w;
            across += w * side;
            if (w > 0.5) {
                farthest = std::max(farthest, along);
            }
            // Whatever is further from the line than the dot's edge, or past the dot, is not the stub
            const double off = std::max(std::abs(side) - dotRadius, along - (halfCell + dotRadius));
            if (w > 0.25 && off > strayDistance) {
                strayDistance = off;
                stray = at;
            }
        }
        across /= weight;

        constexpr double tolerance = 1.5;
        if (strayDistance > tolerance) {
            QFAIL(qPrintable(qsl("the stub shows at (%1, %2), %3 pixels from where it runs - the frame is at %4")
                                     .arg(QString::number(stray.x(), 'f', 1), QString::number(stray.y(), 'f', 1), QString::number(strayDistance, 'f', 1), saveFrame(frame, frameTag))));
        }
        if (std::abs(across) > 0.5 || std::abs(farthest - (halfCell + dotRadius)) > tolerance) {
            QFAIL(qPrintable(qsl("the dot ends %1 pixels out and leans %2 off the line, where the stub ends at (%3, %4) and its dot %5 out - the frame is at %6")
                                     .arg(QString::number(farthest, 'f', 2),
                                          QString::number(across, 'f', 2),
                                          QString::number(end.x(), 'f', 1),
                                          QString::number(end.y(), 'f', 1),
                                          QString::number(halfCell + dotRadius, 'f', 2),
                                          saveFrame(frame, frameTag))));
        }
    }

    // A room's custom line paints it from wherever it is, so its stub is gathered too: from a billion cells away
    // the dot's place fits no int, and a debug build asserts on rounding it
    void test_aFarRoomsStubIsLeftOut()
    {
        TMap* pMap = map();
        pMap->mapClear();
        pMap->mCustomEnvColors[kEnvRoom] = roomColour();
        const int areaId = pMap->mpRoomDB->addArea(qsl("Far Stub Area"));
        QVERIFY(areaId > 0);
        QVERIFY(addRoomAt(kPlayerRoomId, areaId, 0, kPlayerRoomY));
        QVERIFY(addRoomAt(kStubRoomId, areaId, 0, 0));
        constexpr int farRoomId = 3;
        constexpr int farX = 1'000'000'000;
        QVERIFY(addRoomAt(farRoomId, areaId, farX, 0));
        TRoom* pFarRoom = pMap->mpRoomDB->getRoom(farRoomId);
        pFarRoom->setExitStub(DIR_EAST, true);
        QVERIFY(pFarRoom->exitStubs.contains(DIR_EAST));
        pFarRoom->customLines[qsl("w")] = QList<QPointF>{QPointF(1.0, 0.5), QPointF(0.5, 0.5)};
        pFarRoom->customLinesColor[qsl("w")] = QColor(Qt::white);
        pFarRoom->customLinesStyle[qsl("w")] = Qt::SolidLine;
        pFarRoom->customLinesArrow[qsl("w")] = false;
        pFarRoom->calcRoomDimensions();
        pMap->mRoomIdHash[pMap->mProfileName] = kPlayerRoomId;
        pMap->mNewMove = false;
        pMap->setDefaultAreaShown(false);

        mpHost->mRoomSize = 0.5;
        mpHost->mLineSize = 100.0;
        mpHost->mMapperUseAntiAlias = true;
        mpHost->mMapperShowGrid = false;
        mpHost->mMapperCenterSmallAreas = false;
        mpHost->mBgColor_2 = QColor(Qt::black);
        mpHost->mFgColor_2 = exitColour();
        mpHost->mMapInfoContributors.clear();

        if (!pMap->mapper()) {
            mpHost->showHideOrCreateMapper(false);
        }
        QVERIFY(pMap->mapper());
        T2DMap* p2dMap = pMap->mapper()->mp2dMap;
        QVERIFY(p2dMap);
        p2dMap->init();
        p2dMap->resize(kWidgetWidth, kWidgetHeight);
        p2dMap->mRoomID = kPlayerRoomId;
        p2dMap->mShiftMode = true;
        p2dMap->mPick = false;
        p2dMap->mAreaID = areaId;
        p2dMap->mMapCenterX = 0;
        p2dMap->mMapCenterY = 0;
        p2dMap->mMapCenterZ = 0;
        p2dMap->mMultiSelectionSet.clear();
        p2dMap->mShowRoomID = false;
        p2dMap->mBubbleMode = false;
        pMap->mpRoomDB->getArea(areaId)->set2DMapZoom(kZoom);

        QPixmap target(QSize(kWidgetWidth, kWidgetHeight));
        target.fill(Qt::black);
        p2dMap->render(&target, QPoint(), QRegion(), QWidget::DrawWindowBackground);
        const QImage frame = target.toImage();

        int roomPixels = 0;
        int linePixels = 0;
        int stubPixels = 0;
        for (int y = 0; y < frame.height(); ++y) {
            for (int x = 0; x < frame.width(); ++x) {
                const QColor pixel = frame.pixelColor(x, y);
                if (pixel.red() > 200 && qAbs(pixel.green() - 128) < 40 && pixel.blue() < 40) {
                    ++roomPixels;
                } else if (pixel.red() > 40 && qAbs(pixel.red() - pixel.green()) < 8 && qAbs(pixel.green() - pixel.blue()) < 8) {
                    // The custom line is white, grey where it is thin
                    ++linePixels;
                } else if (pixel.red() < 40 && pixel.green() > pixel.blue() + 16) {
                    ++stubPixels;
                }
            }
        }
        const QString frameTag = qsl("far room");
        QVERIFY2(roomPixels > 0, qPrintable(qsl("the room in view was not painted - the frame is at %1").arg(saveFrame(frame, frameTag))));
        QVERIFY2(linePixels > 0, qPrintable(qsl("the far room's custom line did not reach the view, so its stub was never gathered - the frame is at %1").arg(saveFrame(frame, frameTag))));
        QVERIFY2(stubPixels == 0, qPrintable(qsl("%1 pixels of a stub a billion cells away show - the frame is at %2").arg(QString::number(stubPixels), saveFrame(frame, frameTag))));
    }

    void test_aRefusedStubIsReportedInTheErrorsConsole()
    {
        QSignalSpy printed(mpHost, &Host::signal_errorConsolePrint);
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl(R"(
            local area = addAreaName("refusedStubArea")
            local a = createRoomID()
            addRoom(a)
            setRoomArea(a, area)
            local b = createRoomID()
            addRoom(b)
            setRoomArea(b, area)
            setExit(a, b, "east")
            setExitStub(a, "east", true)
            deleteRoom(a)
            deleteRoom(b)
            deleteArea(area)
        )")));

        const bool reported = std::any_of(printed.cbegin(), printed.cend(), [](const QList<QVariant>& arguments) {
            return arguments.at(0).toString().contains(qsl("Cannot set exit stub"));
        });
        QVERIFY2(reported, "a stub refused because an exit is there printed nothing in the Errors console");
    }
};

#include "MapExitStubTest.moc"
MUDLET_GROUPED_TEST_MAIN(MapExitStubTest)
